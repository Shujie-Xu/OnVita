// Memory-backed GDI objects and device contexts for the headless display.
#include "xp_win32.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int32_t type, width, height, stride;
    uint16_t planes, bpp;
    uint32_t bits;
} bitmap_info;
typedef struct {
    bitmap_info bm;
    uint32_t info[10], masks[3], section, offset;
} dib_info;

typedef struct object {
    xp_handle handle;
    unsigned selected;
    struct object* next_shared;
    const void* resource;
    uint32_t resource_size, id;
    union {
        dib_info bitmap;
        uint32_t brush[3];
        uint8_t font[92]; // LOGFONTW
    };
    uint8_t pixels[];
} object;

typedef struct {
    xp_handle handle;
    uint32_t window, thread;
    uint32_t selected[4];
    uint32_t bg_color, text_color, bg_mode;
    int memory;
} dc;

enum { DEFAULT_BITMAP = 0x5f, STOCK_BASE = 0x60, PEN = 0x100, PALETTE };
static const unsigned stock_types[] = {
    XP_BRUSH, XP_BRUSH, XP_BRUSH, XP_BRUSH, XP_BRUSH, XP_BRUSH, PEN, PEN, PEN, 0,
    XP_FONT, XP_FONT, XP_FONT, XP_FONT, XP_FONT, PALETTE, XP_FONT, XP_FONT, XP_BRUSH, PEN
};
static pthread_mutex_t gdi_lock = PTHREAD_MUTEX_INITIALIZER;
static object* shared_bitmaps;

static unsigned stock_type(uint32_t id) {
    if (id == DEFAULT_BITMAP) return XP_BITMAP;
    uint32_t index = id - STOCK_BASE;
    return index < sizeof stock_types / sizeof *stock_types ? stock_types[index] : 0;
}

static void free_object(xp_handle* handle) { free(handle); }

static uint32_t new_object(object* obj, unsigned type) {
    if (!obj) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    uint32_t id = xp_handle_new(&obj->handle, type, free_object);
    if (!id) free(obj);
    return id;
}

static void deselect(uint32_t id) {
    if (!id || stock_type(id)) return;
    object* obj = (object*)xp_handle_get(id, 0);
    if (obj) { --obj->selected; xp_handle_put(&obj->handle); }
}

static void free_dc(xp_handle* handle) {
    dc* d = (dc*)handle;
    for (unsigned i = 0; i < sizeof d->selected / sizeof *d->selected; ++i) deselect(d->selected[i]);
    free(d);
}

static uint32_t new_dc(uint32_t window, int memory) {
    dc* d = calloc(1, sizeof *d);
    if (!d) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    d->window = window;
    d->thread = xp_thread_id();
    d->memory = memory;
    if (memory) d->selected[0] = DEFAULT_BITMAP;
    d->selected[1] = STOCK_BASE; // WHITE_BRUSH
    d->selected[2] = STOCK_BASE + 13; // SYSTEM_FONT
    d->selected[3] = STOCK_BASE + 7; // BLACK_PEN
    d->bg_color = 0xffffff;
    d->bg_mode = 2;
    uint32_t id = xp_handle_new(&d->handle, XP_DC, free_dc);
    if (!id) free(d);
    return id;
}

uint32_t xp_create_dc(uint32_t window) { return new_dc(window, 0); }

static int close_dc(uint32_t id, uint32_t window, int memory) {
    pthread_mutex_lock(&gdi_lock);
    dc* d = (dc*)xp_handle_get(id, XP_DC);
    int ok = d && d->memory == memory && (memory || (d->window == window && d->thread == xp_thread_id()));
    if (ok) xp_handle_close(id, XP_DC);
    if (d) xp_handle_put(&d->handle);
    pthread_mutex_unlock(&gdi_lock);
    return ok;
}
int xp_release_dc(uint32_t id, uint32_t window) { return close_dc(id, window, 0); }
FN(DeleteDC) { return close_dc(A(0), 0, 1); }

static int valid_dc(uint32_t id) {
    pthread_mutex_lock(&gdi_lock);
    xp_handle* h = xp_handle_get(id, XP_DC);
    if (h) xp_handle_put(h);
    pthread_mutex_unlock(&gdi_lock);
    return h != NULL;
}

FN(CreateCompatibleDC) { return !A(0) || valid_dc(A(0)) ? new_dc(0, 1) : 0; }

static uint32_t new_bitmap(int32_t width, int32_t height, uint32_t planes, uint32_t bpp,
                           const void* bits, const uint32_t* dib, uint32_t* pixels, int shared) {
    if (width < 0 || height < 0 || planes > 32 || bpp > 32 || !bpp || !planes)
        return xp_error(WIN_INVALID_PARAMETER, 0);
    if (!width || !height) { width = height = 1; planes = bpp = 1; bits = NULL; }
    unsigned align = dib ? 32 : 16;
    uint64_t stride = (((uint64_t)width * bpp * planes + align - 1) & ~((uint64_t)align - 1)) / 8;
    if (stride > INT32_MAX || (uint64_t)height * stride > SIZE_MAX - sizeof(object))
        return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    size_t bytes = pixels || bits ? stride * height : 0;
    if (shared) {
        for (object* obj = shared_bitmaps; obj; obj = obj->next_shared)
            if (obj->resource == bits && obj->resource_size == bytes &&
                !memcmp(obj->bitmap.info, dib, sizeof obj->bitmap.info) && !memcmp(obj->pixels, bits, bytes))
                return obj->id;
    }
    object* obj = calloc(1, sizeof *obj + bytes);
    if (!obj) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    obj->bitmap.bm = (bitmap_info){0, width, height, stride, planes, bpp, pixels ? GUEST(obj->pixels) : 0};
    if (dib) memcpy(obj->bitmap.info, dib, 40);
    if (bits) memcpy(obj->pixels, bits, bytes);
    uint32_t id = new_object(obj, XP_BITMAP);
    if (id && pixels) *pixels = GUEST(obj->pixels);
    if (id && shared) {
        obj->resource = bits;
        obj->resource_size = bytes;
        obj->id = id;
        obj->next_shared = shared_bitmaps;
        shared_bitmaps = obj;
    }
    return id;
}
FN(CreateBitmap) { return new_bitmap(A(0), A(1), A(2), A(3), P(4), NULL, NULL, 0); }
FN(CreateCompatibleBitmap) {
    pthread_mutex_lock(&gdi_lock);
    dc* d = (dc*)xp_handle_get(A(0), XP_DC);
    dib_info format = {.bm = {.planes = 1, .bpp = 32}};
    if (d && d->memory) {
        if (d->selected[0] == DEFAULT_BITMAP) format.bm.bpp = 1;
        else {
            object* bitmap = (object*)xp_handle_get(d->selected[0], XP_BITMAP);
            if (bitmap) {
                format = bitmap->bitmap;
                xp_handle_put(&bitmap->handle);
            }
        }
    }
    int valid = d != NULL;
    if (d) xp_handle_put(&d->handle);
    pthread_mutex_unlock(&gdi_lock);
    if (!valid) return 0;
    uint32_t pixels, *out = format.bm.bits && A(1) && A(2) ? &pixels : NULL;
    format.info[1] = A(1);
    format.info[2] = (int32_t)format.info[2] < 0 ? 0u - A(2) : A(2);
    format.info[5] = 0;
    uint32_t id = new_bitmap(A(1), A(2), format.bm.planes, format.bm.bpp, NULL, out ? format.info : NULL, out, 0);
    if (id && out && format.info[4] == 3) {
        object* bitmap = (object*)xp_handle_get(id, XP_BITMAP);
        memcpy(bitmap->bitmap.masks, format.masks, sizeof format.masks);
        xp_handle_put(&bitmap->handle);
    }
    return id;
}
FN(CreateDIBSection) {
    const uint32_t* info = P(1);
    uint32_t* pixels = P(3);
    if (pixels) *pixels = 0;
    if (!pixels || !info || info[0] < 40 || info[0] > 124 || (A(0) && !valid_dc(A(0))) ||
        A(2) > 1 || A(4) || (info[4] != 0 && info[4] != 3) || !(int32_t)info[2] || info[2] == 0x80000000)
        return xp_error(WIN_INVALID_PARAMETER, 0);
    int32_t height = info[2];
    uint32_t id = new_bitmap(info[1], height < 0 ? -height : height, info[3] & 0xffff,
                             info[3] >> 16, NULL, info, pixels, 0);
    if (id && info[4] == 3) {
        xp_handle* h = xp_handle_get(id, XP_BITMAP);
        if (h) {
            memcpy(((object*)h)->bitmap.masks, info + 10, 12);
            xp_handle_put(h);
        }
    }
    return id;
}

uint32_t xp_load_bitmap(uint32_t module, uint32_t name, uint32_t flags) {
    uint32_t size;
    const uint8_t* data = xp_resource(module, 2, name, &size);
    if (!data) return 0;
    if (size < 40 || xp_u32(data) < 40 || xp_u32(data) > size || xp_u32(data + 16) != 0)
        return xp_error(WIN_NOT_SUPPORTED, 0);
    uint32_t dib[10];
    memcpy(dib, data, sizeof dib);
    int32_t height = dib[2];
    uint32_t bpp = dib[3] >> 16, planes = dib[3] & 0xffff;
    if (height == INT32_MIN || !height || (int32_t)dib[1] <= 0 || planes != 1 || bpp == 0 || bpp > 32)
        return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t abs_height = height < 0 ? -height : height;
    uint64_t stride = (((uint64_t)dib[1] * bpp + 31) & ~UINT64_C(31)) / 8;
    uint32_t colors = dib[8] ? dib[8] : bpp <= 8 ? 1u << bpp : 0;
    uint64_t offset = (uint64_t)dib[0] + 4ull * colors;
    if (offset > size || stride * abs_height > size - offset) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t pixels, id;
    pthread_mutex_lock(&gdi_lock);
    id = new_bitmap(dib[1], abs_height, planes, bpp, data + offset, dib,
                    flags & 0x2000 ? &pixels : NULL, (flags & 0xa000) == 0x8000);
    pthread_mutex_unlock(&gdi_lock);
    return id;
}

FN(CreateSolidBrush) {
    object* obj = calloc(1, sizeof *obj);
    if (obj) obj->brush[1] = A(0);
    return new_object(obj, XP_BRUSH);
}
FN(CreateFontIndirectW) {
    if (!P(0)) return xp_error(WIN_INVALID_PARAMETER, 0);
    object* obj = calloc(1, sizeof *obj);
    if (obj) memcpy(obj->font, P(0), sizeof obj->font);
    return new_object(obj, XP_FONT);
}
FN(GetStockObject) {
    return A(0) < sizeof stock_types / sizeof *stock_types && stock_types[A(0)] ? STOCK_BASE + A(0) : 0;
}

FN(SelectObject) {
    pthread_mutex_lock(&gdi_lock);
    dc* d = (dc*)xp_handle_get(A(0), XP_DC);
    uint32_t result = 0;
    unsigned type = stock_type(A(1));
    xp_handle* h = type ? NULL : xp_handle_get(A(1), 0);
    if (h) type = h->type;
    int slot = type == XP_BITMAP ? 0 : type == XP_BRUSH ? 1 : type == XP_FONT ? 2 : type == PEN ? 3 : -1;
    if (d && slot >= 0 && (slot || d->memory)) {
        uint32_t old = d->selected[slot];
        if (slot || !h || !((object*)h)->selected || old == A(1)) {
            if (h) ++((object*)h)->selected;
            deselect(old);
            d->selected[slot] = A(1);
            result = old;
        }
    }
    if (h) xp_handle_put(h);
    if (d) xp_handle_put(&d->handle);
    pthread_mutex_unlock(&gdi_lock);
    return result;
}

FN(DeleteObject) {
    if (stock_type(A(0))) return 1;
    pthread_mutex_lock(&gdi_lock);
    xp_handle* h = xp_handle_get(A(0), 0);
    int shared = h && h->type == XP_BITMAP && ((object*)h)->resource;
    int ok = h && h->type >= XP_BITMAP && h->type <= XP_FONT && !((object*)h)->selected;
    if (ok && !shared) xp_handle_close(A(0), h->type);
    if (h) xp_handle_put(h);
    pthread_mutex_unlock(&gdi_lock);
    return shared || ok;
}

FN(GetObjectW) {
    object stock = {0};
    unsigned type = stock_type(A(0));
    xp_handle* h = type ? NULL : xp_handle_get(A(0), 0);
    if (h) type = h->type;
    object* obj = h ? (object*)h : &stock;
    const void* data = NULL;
    uint32_t size = 0;
    if (type == XP_BITMAP) {
        if (!h) stock.bitmap.bm = (bitmap_info){0, 1, 1, 2, 1, 1, 0};
        data = &obj->bitmap;
        size = obj->bitmap.bm.bits && P(2) && A(1) >= sizeof(dib_info) ? sizeof(dib_info) : sizeof(bitmap_info);
    } else if (type == XP_FONT) {
        data = obj->font; size = sizeof obj->font;
    } else if (type == XP_BRUSH) {
        if (!h) {
            static const uint32_t colors[] = {0xffffff, 0xc0c0c0, 0x808080, 0x404040, 0, 0};
            uint32_t index = A(0) - STOCK_BASE;
            stock.brush[0] = index == 5;
            stock.brush[1] = index < 6 ? colors[index] : 0xffffff;
        }
        data = obj->brush; size = sizeof obj->brush;
    }
    if (P(2)) {
        if (A(1) < size) size = 0;
        if (size) memcpy(P(2), data, size);
    }
    if (h) xp_handle_put(h);
    return size;
}

static uint32_t dc_setting(uint32_t id, uint32_t value, unsigned which) {
    pthread_mutex_lock(&gdi_lock);
    dc* d = (dc*)xp_handle_get(id, XP_DC);
    uint32_t old = which == 2 ? 0 : UINT32_MAX;
    if (d) {
        uint32_t* field = which == 0 ? &d->text_color : which == 1 ? &d->bg_color : &d->bg_mode;
        old = *field;
        *field = value;
        xp_handle_put(&d->handle);
    }
    pthread_mutex_unlock(&gdi_lock);
    return old;
}
FN(SetTextColor) { return dc_setting(A(0), A(1), 0); }
FN(SetBkColor) { return dc_setting(A(0), A(1), 1); }
FN(SetBkMode) { return A(1) == 1 || A(1) == 2 ? dc_setting(A(0), A(1), 2) : xp_error(WIN_INVALID_PARAMETER, 0); }

FN(GetDeviceCaps) {
    if (!valid_dc(A(0))) return 0;
    switch (A(1)) {
    case 0: return 0x500;
    case 2: return 1; // DT_RASDISPLAY
    case 4: return 254;
    case 6: return 144;
    case 8: case 118: return 960;
    case 10: case 117: return 544;
    case 12: return 32;
    case 14: case 40: return 1;
    case 24: return UINT32_MAX;
    case 38: return 1; // RC_BITBLT
    case 88: case 90: return 96;
    default: return 0;
    }
}
FN(BitBlt) { return valid_dc(A(0)) && (!A(5) || valid_dc(A(5))); }
uint64_t xp_fill_rect(uint32_t* args, void* user __attribute__((unused))) {
    if (!P(1) || !valid_dc(A(0))) return 0;
    if (A(2) <= 31 || stock_type(A(2)) == XP_BRUSH) return A(2) != 0;
    xp_handle* h = xp_handle_get(A(2), XP_BRUSH);
    if (h) xp_handle_put(h);
    return h != NULL;
}
FN(GetGlyphOutlineW) { return UINT32_MAX; }
FN(GetOutlineTextMetricsW) { return 0; }
FN(AddFontResourceExW) { return xp_error(WIN_NOT_SUPPORTED, 0); }
FN(RemoveFontResourceExW) { return xp_error(WIN_FILE_NOT_FOUND, 0); }
FN(AddFontMemResourceEx) {
    if (!P(0) || !A(1) || !P(3) || A(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    *(uint32_t*)P(3) = 0;
    xp_handle* h = calloc(1, sizeof *h);
    if (!h) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    uint32_t id = xp_handle_new(h, XP_FONT_RESOURCE, free_object);
    if (!id) free(h);
    else *(uint32_t*)P(3) = 1;
    return id;
}
FN(RemoveFontMemResourceEx) { return xp_handle_close(A(0), XP_FONT_RESOURCE); }

xp_win_api xp_gdi_api[] = {
    API(CreateBitmap, 5), API(CreateCompatibleBitmap, 3), API(CreateDIBSection, 6), API(CreateSolidBrush, 1),
    API(CreateFontIndirectW, 1), API(CreateCompatibleDC, 1), API(DeleteDC, 1), API(DeleteObject, 1),
    API(GetStockObject, 1), API(SelectObject, 2), API(GetObjectW, 3), API(GetDeviceCaps, 2), API(BitBlt, 9),
    API(SetBkColor, 2), API(SetBkMode, 2), API(SetTextColor, 2), API(GetGlyphOutlineW, 7), API(GetOutlineTextMetricsW, 3),
    API(AddFontMemResourceEx, 4), API(RemoveFontMemResourceEx, 1), API(AddFontResourceExW, 3), API(RemoveFontResourceExW, 3), END
};
