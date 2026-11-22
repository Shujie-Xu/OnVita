#include "gp.h"
#include <stdio.h>

static gp_font_collection installed = {.kind = GP_FONT_COLLECTION};
static xp_font_provider host_provider;
static int (*font_load)(gp_font_collection*, const void*, size_t) =
#if defined(XP_FREETYPE)
    gp_ft_load;
#else
    NULL;
#endif

typedef struct {
    uint32_t kind;
    gp_face** faces;
    size_t n;
    uint16_t name[32];
    xp_font_provider custom;
} font_family;
typedef struct {
    uint32_t kind;
    gp_face* face;
    float size;
    int style, unit;
} text_font;
typedef struct {
    int first, length;
} character_range;
typedef struct {
    uint32_t kind;
    unsigned count;
    character_range ranges[32];
} string_format;
static string_format generic_default = {.kind = GP_STRING_FORMAT};

static int name_equal(const uint16_t* a, const uint16_t* b) {
    while (*a || *b) {
        unsigned x = xp_case(*a++, 0), y = xp_case(*b++, 0);
        if (x != y) return 0;
    }
    return 1;
}
static void name_copy(uint16_t out[32], const uint16_t* name) {
    unsigned i = 0;
    while (i < 31 && name[i]) {
        out[i] = name[i];
        ++i;
    }
    memset(out + i, 0, (32 - i) * sizeof *out);
}
gp_face* gp_face_new(const xp_font_provider* provider, void* handle, void (*destroy)(void*)) {
    gp_face* face = calloc(1, sizeof *face);
    if (!face) return NULL;
    face->refs = 1;
    face->provider = *provider;
    face->handle = handle;
    face->destroy = destroy;
    if (!provider->metrics(handle, &face->metrics) || face->metrics.units_per_em <= 0 ||
        !isfinite(face->metrics.units_per_em) || !isfinite(face->metrics.ascent) ||
        !isfinite(face->metrics.descent) || !isfinite(face->metrics.line_spacing)) {
        free(face);
        return NULL;
    }
    pthread_mutex_init(&face->mutex, NULL);
    return face;
}
static void face_retain(gp_face* face) { __atomic_add_fetch(&face->refs, 1, __ATOMIC_RELAXED); }
void gp_face_release(gp_face* face) {
    if (__atomic_sub_fetch(&face->refs, 1, __ATOMIC_ACQ_REL)) return;
    for (size_t i = 0; i < face->name_count; ++i)
        free(face->names[i]);
    free(face->names);
    for (unsigned i = 0; i < 32; ++i)
        free(face->cache[i].path.v);
    pthread_mutex_destroy(&face->mutex);
    if (face->destroy) face->destroy(face->handle);
    free(face);
}
int gp_face_add_name(gp_face* face, const uint16_t* name, size_t length) {
    if (!length) return GP_OK;
    uint16_t* copy = calloc(length + 1, sizeof *copy);
    if (!copy) return GP_OOM;
    memcpy(copy, name, length * sizeof *copy);
    for (size_t i = 0; i < face->name_count; ++i) {
        if (name_equal(face->names[i], copy)) {
            free(copy);
            return GP_OK;
        }
    }
    int status = gp_reserve((void**)&face->names, &face->name_cap, face->name_count + 1, sizeof *face->names);
    if (status)
        free(copy);
    else
        face->names[face->name_count++] = copy;
    return status;
}
int gp_font_store_add(gp_font_collection* store, gp_face* face) {
    int status = gp_reserve((void**)&store->faces, &store->cap, store->n + 1, sizeof *store->faces);
    if (!status) store->faces[store->n++] = face;
    return status;
}
void xp_font_set_provider(const xp_font_provider* provider) {
    host_provider = provider && provider->find && provider->family && provider->metrics && provider->glyph &&
                            provider->advance && provider->outline
                        ? *provider
                        : (xp_font_provider){0};
}
static int add_file(gp_font_collection* store, const char* path) {
    if (!font_load) return GP_FONT_FAMILY;
    FILE* file = fopen(path, "rb");
    if (!file) return GP_FILE_NOT_FOUND;
    int status = GP_ERROR;
    if (fseek(file, 0, SEEK_END)) {
        fclose(file);
        return status;
    }
    long length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET)) {
        fclose(file);
        return GP_NOT_TRUETYPE;
    }
    void* bytes = malloc(length);
    if (!bytes) {
        fclose(file);
        return GP_OOM;
    }
    if (fread(bytes, 1, length, file) == (size_t)length) status = font_load(store, bytes, length);
    free(bytes);
    fclose(file);
    return status;
}
int xp_font_add_file(const char* path) {
    if (!path) return 0;
    size_t before = installed.n;
    return add_file(&installed, path) ? 0 : (int)(installed.n - before);
}
static font_family* family_new(gp_font_collection* store, const uint16_t* name, int fallback, int* status) {
    *status = GP_OOM;
    font_family* family = calloc(1, sizeof *family);
    if (!family) return NULL;
    family->kind = GP_FONT_FAMILY_KIND;
    if (store == &installed && host_provider.find) {
        void* handle = host_provider.find(name, 0);
        int substitute = !handle && fallback;
        if (substitute) handle = host_provider.find(NULL, 0);
        if (handle) {
            family->faces = malloc(sizeof *family->faces);
            gp_face* face = gp_face_new(&host_provider, handle, NULL);
            if (!family->faces || !face) {
                free(family->faces);
                if (face) gp_face_release(face);
                free(family);
                return NULL;
            }
            family->faces[family->n++] = face;
            family->custom = host_provider;
            uint16_t first[32] = {0};
            if (host_provider.family) host_provider.family(0, first);
            name_copy(family->name, name && !substitute ? name : first);
            *status = GP_OK;
            return family;
        }
    }
    gp_face* found = NULL;
    for (size_t i = 0; !found && i < store->n; ++i) {
        gp_face* face = store->faces[i];
        for (size_t j = 0; j < face->name_count; ++j) {
            if (!name || name_equal(name, face->names[j])) {
                found = face;
                break;
            }
        }
    }
    if (!found && fallback && store->n) found = store->faces[0];
    if (!found) {
        free(family);
        *status = GP_FONT_FAMILY;
        return NULL;
    }
    family->faces = malloc(store->n * sizeof *family->faces);
    if (!family->faces) {
        free(family);
        return NULL;
    }
    name_copy(family->name, found->names[0]);
    for (size_t i = 0; i < store->n; ++i) {
        if (!name_equal(store->faces[i]->names[0], found->names[0])) continue;
        family->faces[family->n++] = store->faces[i];
        face_retain(store->faces[i]);
    }
    *status = GP_OK;
    return family;
}
static void family_free(font_family* family) {
    for (size_t i = 0; i < family->n; ++i)
        gp_face_release(family->faces[i]);
    free(family->faces);
    free(family);
}
FN(GdipNewInstalledFontCollection) {
    if (!P(0)) return GP_INVALID;
    *(gp_font_collection**)P(0) = &installed;
    return GP_OK;
}
FN(GdipNewPrivateFontCollection) {
    if (!P(0)) return GP_INVALID;
    gp_font_collection* collection = calloc(1, sizeof *collection);
    if (!collection) return GP_OOM;
    collection->kind = GP_FONT_COLLECTION;
    *(gp_font_collection**)P(0) = collection;
    return GP_OK;
}
FN(GdipDeletePrivateFontCollection) {
    gp_font_collection** ptr = P(0);
    if (!ptr || !gp_is(*ptr, GP_FONT_COLLECTION) || *ptr == &installed) return GP_INVALID;
    gp_font_collection* collection = *ptr;
    for (size_t i = 0; i < collection->n; ++i)
        gp_face_release(collection->faces[i]);
    free(collection->faces);
    free(collection);
    *ptr = NULL;
    return GP_OK;
}
FN(GdipPrivateAddFontFile) {
    gp_font_collection* collection = P(0);
    if (!gp_is(collection, GP_FONT_COLLECTION) || collection == &installed || !P(1)) return GP_INVALID;
    char* path = xp_file_path(P(1), 1);
    if (!path) return GP_OOM;
    int status = add_file(collection, path);
    free(path);
    return status;
}
FN(GdipPrivateAddMemoryFont) {
    gp_font_collection* collection = P(0);
    if (!gp_is(collection, GP_FONT_COLLECTION) || collection == &installed || !P(1) || (int32_t)A(2) <= 0)
        return GP_INVALID;
    return font_load ? font_load(collection, P(1), A(2)) : GP_FONT_FAMILY;
}
FN(GdipCreateFontFamilyFromName) {
    gp_font_collection* collection = P(1) ? P(1) : &installed;
    if (!P(0) || !P(2) || !gp_is(collection, GP_FONT_COLLECTION)) return GP_INVALID;
    int status;
    *(font_family**)P(2) = family_new(collection, P(0), collection == &installed, &status);
    return status;
}
FN(GdipCloneFontFamily) {
    font_family* source = P(0);
    if (!gp_is(source, GP_FONT_FAMILY_KIND) || !P(1)) return GP_INVALID;
    font_family* copy = malloc(sizeof *copy);
    if (!copy) return GP_OOM;
    *copy = *source;
    copy->faces = malloc(copy->n * sizeof *copy->faces);
    if (!copy->faces) {
        free(copy);
        return GP_OOM;
    }
    memcpy(copy->faces, source->faces, copy->n * sizeof *copy->faces);
    for (size_t i = 0; i < copy->n; ++i)
        face_retain(copy->faces[i]);
    *(font_family**)P(1) = copy;
    return GP_OK;
}
FN(GdipDeleteFontFamily) {
    if (!gp_is(P(0), GP_FONT_FAMILY_KIND)) return GP_INVALID;
    family_free(P(0));
    return GP_OK;
}
FN(GdipGetFamilyName) {
    if (!gp_is(P(0), GP_FONT_FAMILY_KIND) || !P(1)) return GP_INVALID;
    name_copy(P(1), ((font_family*)P(0))->name);
    return GP_OK;
}
static int family_first(const gp_font_collection* collection, size_t at) {
    for (size_t i = 0; i < at; ++i)
        if (name_equal(collection->faces[i]->names[0], collection->faces[at]->names[0])) return 0;
    return 1;
}
FN(GdipGetFontCollectionFamilyCount) {
    gp_font_collection* collection = P(0);
    if (!gp_is(collection, GP_FONT_COLLECTION) || !P(1)) return GP_INVALID;
    int count = 0;
    if (collection == &installed && host_provider.family) {
        uint16_t name[32];
        while (count < INT_MAX && host_provider.family(count, name))
            ++count;
    } else
        for (size_t i = 0; i < collection->n; ++i)
            count += family_first(collection, i);
    *(int*)P(1) = count;
    return GP_OK;
}
FN(GdipGetFontCollectionFamilyList) {
    gp_font_collection* collection = P(0);
    font_family** out = P(2);
    int wanted = A(1), count = 0;
    if (!gp_is(collection, GP_FONT_COLLECTION) || wanted < 0 || (wanted && !out) || !P(3)) return GP_INVALID;
    for (size_t i = 0; count < wanted; ++i) {
        const uint16_t* name;
        uint16_t custom[32];
        if (collection == &installed && host_provider.family) {
            if (!host_provider.family(i, custom)) break;
            name = custom;
        } else {
            if (i == collection->n) break;
            if (!family_first(collection, i)) continue;
            name = collection->faces[i]->names[0];
        }
        int status;
        out[count] = family_new(collection, name, 0, &status);
        if (!out[count]) {
            while (count)
                family_free(out[--count]);
            return status;
        }
        ++count;
    }
    *(int*)P(3) = count;
    return GP_OK;
}
static int font_init(text_font* font, const font_family* family, float size, unsigned style, unsigned unit) {
    if (!gp_is(family, GP_FONT_FAMILY_KIND) || !isfinite(size) || size <= 0 || style > 15 || unit > 6)
        return GP_INVALID;
    gp_face* face = NULL;
    if (family->custom.find) {
        void* handle = family->custom.find(family->name, style & 3);
        if (handle) {
            for (size_t i = 0; i < family->n; ++i)
                if (family->faces[i]->handle == handle) {
                    face = family->faces[i];
                    face_retain(face);
                    break;
                }
            if (!face) face = gp_face_new(&family->custom, handle, NULL);
        }
    }
    if (!face) {
        size_t best = 0;
        int score = 100;
        for (size_t i = 0; i < family->n; ++i) {
            int bits = (family->faces[i]->metrics.style ^ style) & 3;
            int value = (bits & 1) + ((bits >> 1) & 1);
            if (value < score) {
                best = i;
                score = value;
            }
        }
        face = family->faces[best];
        face_retain(face);
    }
    *font = (text_font){GP_FONT, face, size, style, unit};
    return GP_OK;
}
FN(GdipCreateFont) {
    if (!P(4)) return GP_INVALID;
    text_font value;
    int status = font_init(&value, P(0), F(1), A(2), A(3));
    if (status) return status;
    text_font* font = malloc(sizeof *font);
    if (!font) {
        gp_face_release(value.face);
        return GP_OOM;
    }
    *font = value;
    *(text_font**)P(4) = font;
    return GP_OK;
}
FN(GdipDeleteFont) {
    if (!gp_is(P(0), GP_FONT)) return GP_INVALID;
    text_font* font = P(0);
    gp_face_release(font->face);
    free(font);
    return GP_OK;
}
FN(GdipStringFormatGetGenericDefault) {
    if (!P(0)) return GP_INVALID;
    *(string_format**)P(0) = &generic_default;
    return GP_OK;
}
FN(GdipCloneStringFormat) {
    if (!gp_is(P(0), GP_STRING_FORMAT) || !P(1)) return GP_INVALID;
    string_format* copy = malloc(sizeof *copy);
    if (!copy) return GP_OOM;
    *copy = *(string_format*)P(0);
    *(string_format**)P(1) = copy;
    return GP_OK;
}
FN(GdipDeleteStringFormat) {
    if (!gp_is(P(0), GP_STRING_FORMAT)) return GP_INVALID;
    if (P(0) != &generic_default) free(P(0));
    return GP_OK;
}
FN(GdipSetStringFormatMeasurableCharacterRanges) {
    string_format* format = P(0);
    int count = A(1);
    const character_range* ranges = P(2);
    if (!gp_is(format, GP_STRING_FORMAT) || count < 0 || count > 32 || (count && !ranges)) return GP_INVALID;
    for (int i = 0; i < count; ++i)
        if (ranges[i].first < 0 || ranges[i].length < 0 || ranges[i].first > INT_MAX - ranges[i].length)
            return GP_INVALID;
    if (count) memcpy(format->ranges, ranges, count * sizeof *ranges);
    format->count = count;
    return GP_OK;
}

typedef struct {
    gp_path* path;
    int status;
} outline_builder;
static void outline_vertex(outline_builder* b, gp_point p, int type) {
    if (b->status) return;
    if (!gp_finite(p)) {
        b->status = GP_INVALID;
        return;
    }
    b->status = gp_reserve((void**)&b->path->v, &b->path->cap, b->path->n + 1, sizeof *b->path->v);
    if (!b->status) b->path->v[b->path->n++] = (gp_vertex){p, type};
}
static void emit_move(void* user, float x, float y) { outline_vertex(user, (gp_point){x, y}, 0); }
static void emit_line(void* user, float x, float y) { outline_vertex(user, (gp_point){x, y}, 1); }
static void emit_cubic(void* user, float ax, float ay, float bx, float by, float x, float y) {
    outline_vertex(user, (gp_point){ax, ay}, 3);
    outline_vertex(user, (gp_point){bx, by}, 3);
    outline_vertex(user, (gp_point){x, y}, 3);
}
static void emit_quad(void* user, float ax, float ay, float x, float y) {
    outline_builder* b = user;
    if (!b->path->n) {
        b->status = GP_INVALID;
        return;
    }
    gp_point p = b->path->v[b->path->n - 1].p;
    emit_cubic(user, p.x + (ax - p.x) * (2.0f / 3), p.y + (ay - p.y) * (2.0f / 3), x + (ax - x) * (2.0f / 3),
               y + (ay - y) * (2.0f / 3), x, y);
}
static void emit_close(void* user) {
    outline_builder* b = user;
    if (b->path->n) b->path->v[b->path->n - 1].type |= 128;
}
static const xp_font_outline outline_emit = {emit_move, emit_line, emit_quad, emit_cubic, emit_close};
static int path_append(gp_path* out, const gp_path* src, gp_matrix matrix) {
    int status = gp_reserve((void**)&out->v, &out->cap, out->n + src->n, sizeof *out->v);
    if (status) return status;
    for (size_t i = 0; i < src->n; ++i) {
        gp_vertex v = src->v[i];
        v.p = gp_transform(&matrix, v.p);
        out->v[out->n++] = v;
    }
    out->start = 1;
    return GP_OK;
}
static int glyph_path(gp_face* face, uint32_t glyph, gp_path* out, gp_matrix matrix, int bold) {
    pthread_mutex_lock(&face->mutex);
    gp_path scratch = {.kind = GP_PATH, .fill = 1};
    const gp_path* path = NULL;
    for (unsigned i = 0; i < 32; ++i)
        if (face->cache[i].valid && face->cache[i].glyph == glyph) {
            path = &face->cache[i].path;
            break;
        }
    int status = GP_OK;
    if (!path) {
        outline_builder builder = {&scratch, 0};
        if (!face->provider.outline(face->handle, glyph, &outline_emit, &builder)) status = GP_ERROR;
        if (!status) status = builder.status;
        if (!status && scratch.cap * sizeof *scratch.v <= 262144) {
            unsigned slot = face->next++ % 32;
            size_t bytes = scratch.cap * sizeof *scratch.v;
            for (unsigned j = 0; j < 32; ++j) {
                unsigned i = (slot + j) % 32;
                if (i != slot && face->cached_bytes + bytes <= 262144) break;
                face->cached_bytes -= face->cache[i].path.cap * sizeof *scratch.v;
                free(face->cache[i].path.v);
                memset(&face->cache[i], 0, sizeof face->cache[i]);
            }
            face->cache[slot].glyph = glyph;
            face->cache[slot].valid = 1;
            face->cache[slot].path = scratch;
            face->cached_bytes += bytes;
            memset(&scratch, 0, sizeof scratch);
            path = &face->cache[slot].path;
        } else
            path = &scratch;
    }
    if (!status && !bold) status = path_append(out, path, matrix);
    if (!status && bold && path->n) {
        gp_path widened = {.kind = GP_PATH};
        gp_stroke stroke = {0};
        gp_matrix identity = gp_identity();
        gp_pen pen = {.kind = GP_PEN, .width = face->metrics.units_per_em / 24, .miter = 4, .join = 2};
        status = gp_widen(path, &pen, &identity, &widened, &stroke);
        double area = 0;
        for (size_t start = 0; !status && start < stroke.flat.n;) {
            size_t end = start + 1;
            while (end < stroke.flat.n && (stroke.flat.v[end].type & 7))
                ++end;
            for (size_t i = start; i < end; ++i) {
                gp_point a = stroke.flat.v[i].p, b = stroke.flat.v[i + 1 < end ? i + 1 : start].p;
                area += (double)a.x * b.y - (double)a.y * b.x;
            }
            start = end;
        }
        size_t count = 0;
        unsigned contour = 0;
        for (size_t start = 0; start < widened.n; ++contour) {
            size_t end = start + 1;
            while (end < widened.n && (widened.v[end].type & 7))
                ++end;
            if ((contour & 1) == (area > 0)) {
                if (area > 0)
                    for (size_t i = 0; i < (end - start) / 2; ++i) {
                        gp_point swap = widened.v[start + i].p;
                        widened.v[start + i].p = widened.v[end - 1 - i].p;
                        widened.v[end - 1 - i].p = swap;
                    }
                memmove(widened.v + count, widened.v + start, (end - start) * sizeof *widened.v);
                count += end - start;
            }
            start = end;
        }
        widened.n = count;
        if (!status) status = path_append(out, &widened, matrix);
        free(widened.v);
        gp_stroke_free(&stroke);
    }
    free(scratch.v);
    pthread_mutex_unlock(&face->mutex);
    return status;
}
typedef struct {
    uint32_t codepoint, glyph;
    int first, end, line;
    float advance, x, y;
} layout_glyph;
typedef struct {
    layout_glyph* glyphs;
    size_t n, cap, fitted;
    int units, lines;
    float em, scale, spacing, ascent, padding;
    gp_rect bounds;
} text_layout;
static int text_length(const uint16_t* string, int length) {
    if (length >= 0) return length;
    if (length != -1) return -1;
    size_t n = 0;
    while (string[n] && n < INT_MAX)
        ++n;
    return n > INT_MAX ? -1 : (int)n;
}
static int space(uint32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }
static int break_after(uint32_t c) { return space(c) || c == '-' || (c >= 0x2e80 && c <= 0xd7ff); }
static float font_em(const text_font* font) {
    static const float units[] = {1, 1, 1, 96.0f / 72, 96, 96.0f / 300, 96.0f / 25.4f};
    return font->size * units[font->unit];
}
static int layout_text(text_layout* out, const uint16_t* string, int length, const text_font* font,
                       gp_rect rect) {
    if (!string || !gp_is(font, GP_FONT) || !isfinite(rect.x) || !isfinite(rect.y) || !isfinite(rect.w) ||
        !isfinite(rect.h) || !isfinite(rect.x + rect.w) || !isfinite(rect.y + rect.h) || rect.w < 0 ||
        rect.h < 0)
        return GP_INVALID;
    length = text_length(string, length);
    if (length < 0) return GP_INVALID;
    gp_face* face = font->face;
    out->em = font_em(font);
    out->scale = out->em / face->metrics.units_per_em;
    out->spacing = fmaxf(out->em, face->metrics.line_spacing * out->scale);
    out->ascent = face->metrics.ascent * out->scale;
    out->padding = out->em / 6;
    out->bounds = (gp_rect){rect.x, rect.y, 0, 0};
    if (!isfinite(out->em) || !isfinite(out->spacing)) return GP_INVALID;
    for (int i = 0; i < length;) {
        int first = i;
        uint32_t c = string[i++];
        if (c >= 0xd800 && c <= 0xdbff && i < length && string[i] >= 0xdc00 && string[i] <= 0xdfff)
            c = 0x10000 + ((c - 0xd800) << 10) + string[i++] - 0xdc00;
        else if (c >= 0xd800 && c <= 0xdfff)
            c = 0xfffd;
        if (c == '\r' && i < length && string[i] == '\n') ++i;
        uint32_t glyph = face->provider.glyph(face->handle, c == '\t' ? ' ' : c);
        float advance = c == '\n' || c == '\r' ? 0 : face->provider.advance(face->handle, glyph) * out->scale;
        if (c == '\t') advance *= 4;
        if (!isfinite(advance) || advance < 0) return GP_ERROR;
        int status = gp_reserve((void**)&out->glyphs, &out->cap, out->n + 1, sizeof *out->glyphs);
        if (status) return status;
        out->glyphs[out->n++] = (layout_glyph){c, glyph, first, i, -1, advance, 0, 0};
    }
    float available = rect.w ? fmaxf(0, rect.w - 2 * out->padding) : INFINITY;
    if (rect.w && !available) return GP_OK;
    for (size_t start = 0; start < out->n;) {
        float y = out->lines * out->spacing;
        if (rect.h && y >= rect.h) break;
        size_t end = start, last_break = start;
        float width = 0;
        int newline = 0;
        while (end < out->n) {
            layout_glyph* glyph = &out->glyphs[end];
            if (glyph->codepoint == '\n' || glyph->codepoint == '\r') {
                ++end;
                newline = 1;
                break;
            }
            if (width + glyph->advance > available && end > start) {
                if (last_break > start) end = last_break;
                break;
            }
            width += glyph->advance;
            ++end;
            if (break_after(glyph->codepoint)) last_break = end;
        }
        if (end == start) ++end;
        width = 0;
        float measured = 0;
        for (size_t i = start; i < end; ++i) {
            layout_glyph* glyph = &out->glyphs[i];
            glyph->line = out->lines;
            glyph->x = rect.x + out->padding + width;
            glyph->y = rect.y + y + out->ascent;
            width += glyph->advance;
            if (!space(glyph->codepoint) && glyph->codepoint != '\n' && glyph->codepoint != '\r')
                measured = width;
        }
        out->bounds.w = fmaxf(out->bounds.w, measured + 2 * out->padding);
        ++out->lines;
        out->units = out->glyphs[end - 1].end;
        out->fitted = end;
        start = end;
        if (newline && end == out->n && (!rect.h || out->lines * out->spacing < rect.h)) ++out->lines;
    }
    out->bounds.h = out->lines * out->spacing;
    if (rect.w) out->bounds.w = fminf(rect.w, out->bounds.w);
    if (rect.h) out->bounds.h = fminf(rect.h, out->bounds.h);
    return GP_OK;
}
static int path_rectangle(gp_path* out, gp_rect rect) {
    gp_vertex v[] = {{{rect.x, rect.y}, 0},
                     {{rect.x + rect.w, rect.y}, 1},
                     {{rect.x + rect.w, rect.y + rect.h}, 1},
                     {{rect.x, rect.y + rect.h}, 0x81}};
    gp_path path = {.v = v, .n = 4};
    return path_append(out, &path, gp_identity());
}
static int layout_path(const text_layout* layout, const text_font* font, gp_path* path) {
    gp_face* face = font->face;
    int synthetic = font->style & ~face->metrics.style;
    int status = GP_OK;
    for (size_t i = 0; !status && i < layout->fitted; ++i) {
        const layout_glyph* glyph = &layout->glyphs[i];
        if (space(glyph->codepoint) || glyph->codepoint == '\n' || glyph->codepoint == '\r') continue;
        gp_matrix matrix = {GP_MATRIX,
                            {layout->scale, 0, (synthetic & 2) ? layout->scale * 0.2f : 0, -layout->scale,
                             glyph->x, glyph->y}};
        status = glyph_path(face, glyph->glyph, path, matrix, synthetic & 1);
    }
    if (!(font->style & 12)) return status;
    for (size_t start = 0; !status && start < layout->fitted;) {
        size_t end = start + 1;
        while (end < layout->fitted && layout->glyphs[end].line == layout->glyphs[start].line)
            ++end;
        size_t last = end;
        while (last > start &&
               (space(layout->glyphs[last - 1].codepoint) || !layout->glyphs[last - 1].advance))
            --last;
        if (last > start)
            for (int bit = 4; bit <= 8; bit *= 2) {
                if (!(font->style & bit)) continue;
                const layout_glyph *first = &layout->glyphs[start], *final = &layout->glyphs[last - 1];
                float position =
                    bit == 4 ? face->metrics.underline_position : face->metrics.strikeout_position;
                float thickness =
                    bit == 4 ? face->metrics.underline_thickness : face->metrics.strikeout_thickness;
                thickness = fmaxf(layout->em / 32, thickness * layout->scale);
                status = path_rectangle(path, (gp_rect){first->x,
                                                        first->y - position * layout->scale - thickness / 2,
                                                        final->x + final->advance - first->x, thickness});
            }
        start = end;
    }
    return status;
}
static int clip_path(gp_path* path, gp_rect rect) {
    if (!rect.w && !rect.h) return GP_OK;
    int outside = 0;
    for (size_t i = 0; i < path->n; ++i) {
        gp_point p = path->v[i].p;
        outside |= (rect.w && (p.x < rect.x || p.x > rect.x + rect.w)) ||
                   (rect.h && (p.y < rect.y || p.y > rect.y + rect.h));
    }
    if (!outside) return GP_OK;
    gp_path flat = {.kind = GP_PATH}, clipped = {.kind = GP_PATH, .fill = 1};
    gp_matrix identity = gp_identity();
    int status = gp_flatten(path, &identity, &flat);
    gp_point *a = NULL, *b = NULL;
    size_t acap = 0, bcap = 0;
    for (size_t start = 0; !status && start < flat.n;) {
        size_t end = start + 1;
        while (end < flat.n && (flat.v[end].type & 7))
            ++end;
        size_t n = end - start;
        status = gp_reserve((void**)&a, &acap, n, sizeof *a);
        if (status) break;
        for (size_t i = 0; i < n; ++i)
            a[i] = flat.v[start + i].p;
        for (int side = 0; !status && n && side < 4; ++side) {
            if ((side < 2 && !rect.w) || (side >= 2 && !rect.h)) continue;
            float edge = side == 0   ? rect.x
                         : side == 1 ? rect.x + rect.w
                         : side == 2 ? rect.y
                                     : rect.y + rect.h;
            status = gp_reserve((void**)&b, &bcap, n * 2 + 2, sizeof *b);
            if (status) break;
            size_t count = 0;
            gp_point previous = a[n - 1];
            float pv = side < 2 ? previous.x : previous.y;
            int pin = (side & 1) ? pv <= edge : pv >= edge;
            for (size_t i = 0; i < n; ++i) {
                gp_point current = a[i];
                float cv = side < 2 ? current.x : current.y;
                int cin = (side & 1) ? cv <= edge : cv >= edge;
                if (pin != cin) {
                    float t = (edge - pv) / (cv - pv);
                    b[count++] = (gp_point){previous.x + (current.x - previous.x) * t,
                                            previous.y + (current.y - previous.y) * t};
                }
                if (cin) b[count++] = current;
                previous = current;
                pv = cv;
                pin = cin;
            }
            gp_point* swap = a;
            a = b;
            b = swap;
            size_t capacity = acap;
            acap = bcap;
            bcap = capacity;
            n = count;
        }
        if (!status && n >= 3) {
            outline_builder builder = {&clipped, 0};
            for (size_t i = 0; i < n; ++i)
                outline_vertex(&builder, a[i], i ? 1 : 0);
            emit_close(&builder);
            status = builder.status;
        }
        start = end;
    }
    free(a);
    free(b);
    free(flat.v);
    if (status)
        free(clipped.v);
    else {
        free(path->v);
        *path = clipped;
    }
    return status;
}
static int format_valid(const void* format) { return !format || gp_is(format, GP_STRING_FORMAT); }
FN(GdipMeasureString) {
    if (!gp_is(P(0), GP_GRAPHICS) || !P(4) || !format_valid(P(5)) || !P(6)) return GP_INVALID;
    text_layout layout = {0};
    int status = layout_text(&layout, P(1), A(2), P(3), *(gp_rect*)P(4));
    if (!status) {
        *(gp_rect*)P(6) = layout.bounds;
        if (P(7)) *(int*)P(7) = layout.units;
        if (P(8)) *(int*)P(8) = layout.lines;
    }
    free(layout.glyphs);
    return status;
}
FN(GdipMeasureCharacterRanges) {
    string_format* format = P(5) ? P(5) : &generic_default;
    gp_region** regions = P(7);
    if (!gp_is(P(0), GP_GRAPHICS) || !P(4) || !gp_is(format, GP_STRING_FORMAT) || A(6) != format->count ||
        (format->count && !regions))
        return GP_INVALID;
    for (unsigned i = 0; i < format->count; ++i)
        if (!gp_is(regions[i], GP_REGION)) return GP_INVALID;
    text_layout layout = {0};
    gp_rect rect = *(gp_rect*)P(4);
    int status = layout_text(&layout, P(1), A(2), P(3), rect);
    gp_rect* boxes = layout.fitted ? malloc(layout.fitted * sizeof *boxes) : NULL;
    if (!status && layout.fitted && !boxes) status = GP_OOM;
    for (unsigned r = 0; !status && r < format->count; ++r) {
        size_t n = 0;
        character_range range = format->ranges[r];
        for (size_t i = 0; i < layout.fitted; ++i) {
            layout_glyph glyph = layout.glyphs[i];
            if (glyph.end <= range.first || glyph.first >= range.first + range.length || !glyph.advance)
                continue;
            float right = glyph.x + glyph.advance, bottom = rect.y + (glyph.line + 1) * layout.spacing;
            if (rect.w) right = fminf(right, rect.x + rect.w);
            if (rect.h) bottom = fminf(bottom, rect.y + rect.h);
            boxes[n++] = (gp_rect){glyph.x, rect.y + glyph.line * layout.spacing, right - glyph.x,
                                   bottom - rect.y - glyph.line * layout.spacing};
        }
        status = gp_region_set_rects(regions[r], boxes, n);
    }
    free(boxes);
    free(layout.glyphs);
    return status;
}
FN(GdipAddPathString) {
    if (!gp_is(P(0), GP_PATH) || !P(6) || !format_valid(P(7))) return GP_INVALID;
    text_font font;
    int status = font_init(&font, P(3), F(5), A(4), 2);
    if (status) return status;
    text_layout layout = {0};
    gp_path path = {.kind = GP_PATH, .fill = 1};
    status = layout_text(&layout, P(1), A(2), &font, *(gp_rect*)P(6));
    if (!status) status = layout_path(&layout, &font, &path);
    if (!status) status = clip_path(&path, *(gp_rect*)P(6));
    if (!status) status = path_append(P(0), &path, gp_identity());
    free(path.v);
    free(layout.glyphs);
    gp_face_release(font.face);
    return status;
}
FN(GdipDrawString) {
    gp_graphics* g = P(0);
    if (!gp_is(g, GP_GRAPHICS) || !P(4) || !format_valid(P(5)) || !gp_brush_valid(P(6))) return GP_INVALID;
    text_layout layout = {0};
    gp_path path = {.kind = GP_PATH, .fill = 1};
    int status = layout_text(&layout, P(1), A(2), P(3), *(gp_rect*)P(4));
    if (!status) status = layout_path(&layout, P(3), &path);
    if (!status) status = clip_path(&path, *(gp_rect*)P(4));
    if (!status) status = gp_render_path(g, &path, P(6), g->text_hint == 1 || g->text_hint == 2 ? 0 : 4);
    free(path.v);
    free(layout.glyphs);
    return status;
}
xp_win_api gp_text_api[] = {API(GdipNewInstalledFontCollection, 1),
                            API(GdipNewPrivateFontCollection, 1),
                            API(GdipDeletePrivateFontCollection, 1),
                            API(GdipPrivateAddFontFile, 2),
                            API(GdipPrivateAddMemoryFont, 3),
                            API(GdipCreateFontFamilyFromName, 3),
                            API(GdipCloneFontFamily, 2),
                            API(GdipDeleteFontFamily, 1),
                            API(GdipGetFamilyName, 3),
                            API(GdipGetFontCollectionFamilyCount, 2),
                            API(GdipGetFontCollectionFamilyList, 4),
                            API(GdipCreateFont, 5),
                            API(GdipDeleteFont, 1),
                            API(GdipStringFormatGetGenericDefault, 1),
                            API(GdipCloneStringFormat, 2),
                            API(GdipDeleteStringFormat, 1),
                            API(GdipSetStringFormatMeasurableCharacterRanges, 3),
                            API(GdipMeasureString, 9),
                            API(GdipMeasureCharacterRanges, 8),
                            API(GdipAddPathString, 8),
                            API(GdipDrawString, 7),
                            END};
