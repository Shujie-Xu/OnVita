#include "gp.h"
#include <stdio.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_TABLES_H

typedef struct {
    unsigned refs;
    unsigned char bytes[];
} font_data;
typedef struct {
    FT_Face face;
    font_data* data;
} font_face;
static FT_Library library;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void face_destroy(void* handle) {
    font_face* f = handle;
    pthread_mutex_lock(&lock);
    FT_Done_Face(f->face);
    if (!--f->data->refs) free(f->data);
    pthread_mutex_unlock(&lock);
    free(f);
}
static int face_metrics(void* handle, xp_font_metrics* out) {
    FT_Face f = ((font_face*)handle)->face;
    TT_OS2* os2 = FT_Get_Sfnt_Table(f, ft_sfnt_os2);
    float ascent = os2 && os2->usWinAscent ? os2->usWinAscent : f->ascender;
    float descent = os2 ? os2->usWinDescent : -f->descender;
    *out = (xp_font_metrics){f->units_per_EM,
                             ascent,
                             descent,
                             fmaxf(f->height, ascent + descent),
                             f->underline_position,
                             f->underline_thickness,
                             os2 ? os2->yStrikeoutPosition : f->ascender / 3,
                             os2 ? os2->yStrikeoutSize : f->underline_thickness,
                             ((f->style_flags & FT_STYLE_FLAG_BOLD) ? 1 : 0) |
                                 ((f->style_flags & FT_STYLE_FLAG_ITALIC) ? 2 : 0)};
    return f->units_per_EM != 0;
}
static uint32_t face_glyph(void* handle, uint32_t codepoint) {
    pthread_mutex_lock(&lock);
    uint32_t result = FT_Get_Char_Index(((font_face*)handle)->face, codepoint);
    pthread_mutex_unlock(&lock);
    return result;
}
static float face_advance(void* handle, uint32_t glyph) {
    pthread_mutex_lock(&lock);
    FT_Face face = ((font_face*)handle)->face;
    int error = FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
    float result = error ? 0 : face->glyph->advance.x;
    pthread_mutex_unlock(&lock);
    return result;
}
typedef struct {
    const xp_font_outline* emit;
    void* user;
    int open;
} font_emitter;
static int outline_move(const FT_Vector* p, void* user) {
    font_emitter* e = user;
    if (e->open) e->emit->close(e->user);
    e->emit->move(e->user, p->x, p->y);
    e->open = 1;
    return 0;
}
static int outline_line(const FT_Vector* p, void* user) {
    font_emitter* e = user;
    e->emit->line(e->user, p->x, p->y);
    return 0;
}
static int outline_quad(const FT_Vector* a, const FT_Vector* b, void* user) {
    font_emitter* e = user;
    e->emit->quad(e->user, a->x, a->y, b->x, b->y);
    return 0;
}
static int outline_cubic(const FT_Vector* a, const FT_Vector* b, const FT_Vector* c, void* user) {
    font_emitter* e = user;
    e->emit->cubic(e->user, a->x, a->y, b->x, b->y, c->x, c->y);
    return 0;
}
static int face_outline(void* handle, uint32_t glyph, const xp_font_outline* emit, void* user) {
    pthread_mutex_lock(&lock);
    FT_Face face = ((font_face*)handle)->face;
    int error = FT_Load_Glyph(face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP);
    font_emitter emitter = {emit, user, 0};
    FT_Outline_Funcs funcs = {outline_move, outline_line, outline_quad, outline_cubic, 0, 0};
    if (!error && face->glyph->format == FT_GLYPH_FORMAT_OUTLINE)
        error = FT_Outline_Decompose(&face->glyph->outline, &funcs, &emitter);
    else if (!error)
        error = 1;
    if (emitter.open) emit->close(user);
    pthread_mutex_unlock(&lock);
    return !error;
}
static const xp_font_provider provider = {
    .metrics = face_metrics, .glyph = face_glyph, .advance = face_advance, .outline = face_outline};
static int utf8_name(gp_face* out, const char* utf8) {
    uint16_t name[1024];
    size_t n = 0;
    const unsigned char* s = (const unsigned char*)utf8;
    while (s && *s && n + 2 < sizeof name / sizeof *name) {
        uint32_t c = *s++;
        if (c >= 0xc0 && c < 0xe0 && *s) {
            c = (c & 31) << 6 | (*s++ & 63);
        } else if (c >= 0xe0 && c < 0xf0 && s[0] && s[1]) {
            c = (c & 15) << 12 | (s[0] & 63) << 6 | (s[1] & 63);
            s += 2;
        } else if (c >= 0xf0 && c < 0xf8 && s[0] && s[1] && s[2]) {
            c = (c & 7) << 18 | (s[0] & 63) << 12 | (s[1] & 63) << 6 | (s[2] & 63);
            s += 3;
        }
        if (c > 0xffff) {
            c -= 0x10000;
            name[n++] = 0xd800 + (c >> 10);
            c = 0xdc00 + (c & 1023);
        }
        name[n++] = c;
    }
    return gp_face_add_name(out, name, n);
}
static int face_names(gp_face* out, FT_Face face) {
    int status = utf8_name(out, face->family_name);
    if (!status && face->family_name && face->style_name) {
        char full[1024];
        snprintf(full, sizeof full, "%s %s", face->family_name, face->style_name);
        status = utf8_name(out, full);
    }
    uint16_t name[1024];
    for (FT_UInt i = 0; !status && i < FT_Get_Sfnt_Name_Count(face); ++i) {
        FT_SfntName entry;
        if (FT_Get_Sfnt_Name(face, i, &entry) ||
            (entry.name_id != 1 && entry.name_id != 4 && entry.name_id != 16))
            continue;
        size_t n = 0;
        if (entry.platform_id == 0 ||
            (entry.platform_id == 3 && (entry.encoding_id == 1 || entry.encoding_id == 10))) {
            for (FT_UInt j = 0; j + 1 < entry.string_len && n + 1 < sizeof name / sizeof *name; j += 2)
                name[n++] = entry.string[j] * 256 + entry.string[j + 1];
        }
        if (n) status = gp_face_add_name(out, name, n);
    }
    return status;
}
int gp_ft_load(gp_font_collection* collection, const void* bytes, size_t size) {
    if (size > LONG_MAX || size > SIZE_MAX - sizeof(font_data)) return GP_OOM;
    font_data* data = malloc(sizeof *data + size);
    if (!data) return GP_OOM;
    data->refs = 1;
    memcpy(data->bytes, bytes, size);
    pthread_mutex_lock(&lock);
    int error = !library ? FT_Init_FreeType(&library) : 0;
    FT_Face probe = NULL;
    if (!error) error = FT_New_Memory_Face(library, data->bytes, size, -1, &probe);
    long count = probe ? probe->num_faces : 0;
    if (probe) FT_Done_Face(probe);
    pthread_mutex_unlock(&lock);
    int status = error ? GP_NOT_TRUETYPE : GP_OK;
    size_t start = collection->n;
    for (long i = 0; !status && i < count; ++i) {
        font_face* handle = calloc(1, sizeof *handle);
        if (!handle) {
            status = GP_OOM;
            break;
        }
        handle->data = data;
        pthread_mutex_lock(&lock);
        error = FT_New_Memory_Face(library, data->bytes, size, i, &handle->face);
        if (!error) {
            ++data->refs;
            FT_Select_Charmap(handle->face, FT_ENCODING_UNICODE);
        }
        pthread_mutex_unlock(&lock);
        if (error) {
            free(handle);
            status = GP_NOT_TRUETYPE;
            break;
        }
        gp_face* face = gp_face_new(&provider, handle, face_destroy);
        if (!face) {
            face_destroy(handle);
            status = GP_OOM;
            break;
        }
        status = face_names(face, handle->face);
        if (!status && !face->name_count) status = GP_FONT_FAMILY;
        if (!status) status = gp_font_store_add(collection, face);
        if (status) gp_face_release(face);
    }
    if (status)
        while (collection->n > start)
            gp_face_release(collection->faces[--collection->n]);
    pthread_mutex_lock(&lock);
    if (!--data->refs) free(data);
    pthread_mutex_unlock(&lock);
    return status;
}
