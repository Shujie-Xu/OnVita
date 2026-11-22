#pragma once
#include "../xp_win32.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <pthread.h>

enum {
    GP_OK,
    GP_ERROR,
    GP_INVALID,
    GP_OOM,
    GP_BUSY,
    GP_BUFFER,
    GP_NOT_IMPLEMENTED,
    GP_WIN32_ERROR,
    GP_WRONG_STATE,
    GP_ABORTED,
    GP_FILE_NOT_FOUND,
    GP_OVERFLOW,
    GP_ACCESS_DENIED,
    GP_UNKNOWN_FORMAT,
    GP_FONT_FAMILY,
    GP_FONT_STYLE,
    GP_NOT_TRUETYPE
};
enum {
    GP_MATRIX = 0x47500001,
    GP_PATH,
    GP_SOLID,
    GP_BITMAP,
    GP_GRAPHICS,
    GP_PEN,
    GP_ARROW,
    GP_HATCH,
    GP_LINE,
    GP_PATH_GRADIENT,
    GP_TEXTURE,
    GP_REGION,
    GP_FONT_COLLECTION,
    GP_FONT_FAMILY_KIND,
    GP_FONT,
    GP_STRING_FORMAT
};
enum { GP_RGB = 0x22009, GP_ARGB = 0x26200a, GP_PARGB = 0xe200b };
typedef struct {
    float x, y;
} gp_point;
typedef struct {
    float x, y, w, h;
} gp_rect;
typedef struct {
    uint32_t kind;
    float m[6];
} gp_matrix;
typedef struct {
    gp_point p;
    unsigned char type;
} gp_vertex;
typedef struct {
    uint32_t kind;
    gp_vertex* v;
    size_t n, cap;
    int fill, start;
} gp_path;
typedef void (*gp_span)(void*, int y, int x, int len, const unsigned char* coverage);
typedef struct {
    uint32_t kind, color;
    gp_span span;
    void* data;
} gp_brush;
enum { GP_LUT = 1024 };
typedef struct {
    double dx, dy, origin;
    gp_point center, focus;
    gp_point* points;
    uint32_t* surround;
    int point_count, wrap, gamma, mode, count, dirty, simple;
    float peak, scale;
    float *positions, *factors;
    uint32_t *colors, end;
    float weights[GP_LUT];
    uint32_t lut[GP_LUT];
} gp_gradient;
typedef struct {
    uint32_t kind;
    float height, width, inset;
    int filled;
} gp_arrow;
typedef struct {
    uint32_t kind;
    gp_brush brush;
    float width, miter, offset;
    int unit, join, start_cap, end_cap, dash_cap, dash_style, inset;
    float *dashes, *compound;
    int dash_count, compound_count;
    gp_arrow start_arrow, end_arrow;
} gp_pen;
typedef struct {
    gp_path flat, left, right, dash, run;
} gp_stroke;
typedef struct {
    uint32_t kind;
    int width, height, stride, format, owned;
    unsigned char* pixels;
    unsigned char raw_format[16];
} gp_bitmap;
typedef struct {
    gp_bitmap* image;
    gp_rect rect;
    int wrap;
} gp_texture;
typedef struct {
    int x, y;
    int64_t cover, area;
} gp_cell;
typedef struct {
    gp_cell* cells;
    size_t n, cap;
    unsigned char* coverage;
    size_t width;
} gp_raster;
typedef struct {
    uint32_t kind;
    gp_rect* rects;
    size_t n, cap;
    int infinite;
} gp_region;
typedef struct gp_container gp_container;
typedef struct gp_face gp_face;
typedef struct {
    uint32_t kind;
    gp_face** faces;
    size_t n, cap;
} gp_font_collection;
struct gp_face {
    unsigned refs;
    xp_font_provider provider;
    void* handle;
    void (*destroy)(void*);
    xp_font_metrics metrics;
    uint16_t** names;
    size_t name_count, name_cap;
    struct {
        uint32_t glyph;
        int valid;
        gp_path path;
    } cache[32];
    unsigned next;
    size_t cached_bytes;
    pthread_mutex_t mutex;
};
gp_face* gp_face_new(const xp_font_provider* provider, void* handle, void (*destroy)(void*));
void gp_face_release(gp_face* face);
int gp_face_add_name(gp_face* face, const uint16_t* name, size_t length);
int gp_font_store_add(gp_font_collection* collection, gp_face* face);
int gp_ft_load(gp_font_collection* collection, const void* bytes, size_t size);
typedef struct {
    uint32_t kind;
    gp_bitmap* image;
    gp_matrix world, base;
    int smoothing, compositing, text_hint;
    gp_region *clip, *outer_clip;
    gp_container* containers;
    gp_path flat;
    gp_raster raster;
    gp_stroke stroke;
} gp_graphics;

static inline int gp_is(const void* p, uint32_t kind) {
    return p && *(const uint32_t*)p == kind;
}
static inline float gp_float(const uint32_t* p) {
    float f;
    memcpy(&f, p, 4);
    return f;
}
#define F(i) gp_float(args + (i))
static inline gp_matrix gp_identity(void) {
    return (gp_matrix){GP_MATRIX, {1, 0, 0, 1, 0, 0}};
}
static inline int gp_finite(gp_point p) {
    return isfinite(p.x) && isfinite(p.y);
}
gp_point gp_transform(const gp_matrix* m, gp_point p);
void gp_multiply(gp_matrix* a, const gp_matrix* b, int order);
int gp_inverse(gp_matrix* m);
int gp_reserve(void** data, size_t* cap, size_t count, size_t size);
int gp_flatten(const gp_path* path, const gp_matrix* matrix, gp_path* flat);
int gp_widen(const gp_path* path, const gp_pen* pen, const gp_matrix* matrix, gp_path* outline, gp_stroke* scratch);
void gp_stroke_free(gp_stroke* scratch);
int gp_rasterize(gp_raster* r, const gp_path* flat, int aa, int left, int top, int right, int bottom, gp_span span,
                 void* user);
void gp_raster_free(gp_raster* r);
void gp_solid_span(void* user, int y, int x, int len, const unsigned char* coverage);
void gp_color_span(gp_graphics* g, int y, int x, int len, const unsigned char* coverage, const uint32_t* colors);
int gp_brush_valid(const gp_brush* brush);
int gp_brush_clone(gp_brush* dest, const gp_brush* source);
void gp_brush_release(gp_brush* brush);
gp_bitmap* gp_bitmap_copy(const gp_bitmap* image);
void gp_bitmap_free(gp_bitmap* image);
uint32_t gp_bitmap_pixel(const gp_bitmap* image, int x, int y);
uint32_t gp_sample(const gp_texture* texture, double x, double y, int nearest);
void gp_sample_span(const gp_texture* texture, double x, double y, double dx, double dy,
                    int nearest, int len, uint32_t* colors);
gp_matrix gp_graphics_matrix(const gp_graphics* graphics);
void gp_graphics_state_free(gp_graphics* graphics);
void gp_clip_span(void* user, int y, int x, int len, const unsigned char* coverage);
int gp_render_path(gp_graphics* graphics, const gp_path* path, const gp_brush* brush, int smoothing);
int gp_region_set_rects(gp_region* region, const gp_rect* rects, size_t count);
typedef struct {
    gp_graphics* graphics;
    const gp_brush* brush;
    gp_matrix inverse;
} gp_paint;
