#include "gp.h"

static const gp_region infinite_region = {.kind = GP_REGION, .infinite = 1};
static const gp_rect infinite_bounds = {-4194304, -4194304, 8388608, 8388608};
static void region_free(gp_region* r) {
    if (!r) return;
    free(r->rects);
    free(r);
}
static gp_region* region_copy(const gp_region* src) {
    if (!src) src = &infinite_region;
    gp_region* r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->kind = GP_REGION;
    r->infinite = src->infinite;
    if (src->n) {
        r->rects = malloc(src->n * sizeof *r->rects);
        if (!r->rects) {
            free(r);
            return NULL;
        }
        memcpy(r->rects, src->rects, src->n * sizeof *r->rects);
        r->n = r->cap = src->n;
    }
    return r;
}
static int region_append(gp_region* r, gp_rect rect) {
    int status = gp_reserve((void**)&r->rects, &r->cap, r->n + 1, sizeof *r->rects);
    if (!status) r->rects[r->n++] = rect;
    return status;
}
static void merge_band(gp_region* r, size_t start, size_t* previous) {
    size_t n = r->n - start, p = *previous;
    int same = n && start - p == n;
    for (size_t i = 0; same && i < n; ++i) {
        gp_rect a = r->rects[p + i], b = r->rects[start + i];
        same = a.x == b.x && a.w == b.w && a.y + a.h == b.y;
    }
    if (same) {
        for (size_t i = 0; i < n; ++i)
            r->rects[p + i].h += r->rects[start + i].h;
        r->n = start;
    } else
        *previous = start;
}
static int combine(int a, int b, unsigned mode) {
    switch (mode) {
    case 0:
        return b;
    case 1:
        return a && b;
    case 2:
        return a || b;
    case 3:
        return a != b;
    case 4:
        return a && !b;
    default:
        return b && !a;
    }
}
typedef struct {
    float x;
    int a, b;
} region_event;
static int float_compare(const void* a, const void* b) {
    float x = *(const float*)a, y = *(const float*)b;
    return (x > y) - (x < y);
}
static int event_compare(const void* a, const void* b) {
    return float_compare(&((const region_event*)a)->x, &((const region_event*)b)->x);
}
static int region_combine(gp_region* out, const gp_region* a, const gp_region* b, unsigned mode) {
    if (!a) a = &infinite_region;
    if (!b) b = &infinite_region;
    if (!mode) {
        gp_region* copy = region_copy(b);
        if (!copy) return GP_OOM;
        free(out->rects);
        *out = *copy;
        free(copy);
        return GP_OK;
    }
    gp_region result = {.kind = GP_REGION, .infinite = combine(a->infinite, b->infinite, mode)};
    size_t count = a->n + b->n, previous = 0;
    if (count > SIZE_MAX / 2 / sizeof(region_event)) return GP_OOM;
    float* ys = count ? malloc(count * 2 * sizeof *ys) : NULL;
    region_event* events = count ? malloc(count * 2 * sizeof *events) : NULL;
    if (count && (!ys || !events)) {
        free(ys);
        free(events);
        return GP_OOM;
    }
    size_t ny = 0;
    for (int k = 0; k < 2; ++k) {
        const gp_region* r = k ? b : a;
        for (size_t i = 0; i < r->n; ++i) {
            ys[ny++] = r->rects[i].y;
            ys[ny++] = r->rects[i].y + r->rects[i].h;
        }
    }
    if (ny) qsort(ys, ny, sizeof *ys, float_compare);
    int status = GP_OK;
    for (size_t y = 0; y + 1 < ny && !status; ++y) {
        if (ys[y] == ys[y + 1]) continue;
        size_t ne = 0, start = result.n;
        for (int k = 0; k < 2; ++k) {
            const gp_region* r = k ? b : a;
            for (size_t i = 0; i < r->n; ++i) {
                gp_rect rect = r->rects[i];
                if (rect.y > ys[y] || rect.y + rect.h <= ys[y]) continue;
                events[ne++] = (region_event){rect.x, !k, k};
                events[ne++] = (region_event){rect.x + rect.w, -!k, -k};
            }
        }
        if (ne) qsort(events, ne, sizeof *events, event_compare);
        int ca = 0, cb = 0, inside = 0;
        float left = 0;
        for (size_t i = 0; i < ne;) {
            float x = events[i].x;
            do {
                ca += events[i].a;
                cb += events[i].b;
                ++i;
            } while (i < ne && events[i].x == x);
            int next = combine(a->infinite != (ca != 0), b->infinite != (cb != 0), mode) != result.infinite;
            if (!inside && next) left = x;
            if (inside && !next) status = region_append(&result, (gp_rect){left, ys[y], x - left, ys[y + 1] - ys[y]});
            inside = next;
            if (status) break;
        }
        merge_band(&result, start, &previous);
    }
    free(ys);
    free(events);
    if (status) {
        free(result.rects);
        return status;
    }
    free(out->rects);
    *out = result;
    return GP_OK;
}
static gp_rect integer_rect(const int32_t* p) {
    double x = p[0], y = p[1], w = p[2], h = p[3];
    if (w < 0) {
        x += w;
        w = -w;
    }
    if (h < 0) {
        y += h;
        h = -h;
    }
    return (gp_rect){x, y, w, h};
}
int gp_region_set_rects(gp_region* region, const gp_rect* rects, size_t count) {
    gp_region result = {.kind = GP_REGION};
    for (size_t i = 0; i < count; ++i) {
        if (rects[i].w <= 0 || rects[i].h <= 0) continue;
        gp_region one = {.kind = GP_REGION, .rects = (gp_rect*)&rects[i], .n = 1};
        int status = region_combine(&result, &result, &one, 2);
        if (status) {
            free(result.rects);
            return status;
        }
    }
    free(region->rects);
    *region = result;
    return GP_OK;
}
static float scan_edge(float x) {
    return ceilf(floorf(x * 16 + 0.5f) / 16);
}
typedef struct {
    gp_region* region;
    int status;
    size_t previous;
} scan_builder;
static void scan_span(void* user, int y, int x, int len, const unsigned char* coverage) {
    scan_builder* builder = user;
    if (builder->status) return;
    size_t start = builder->region->n;
    for (int i = 0; i < len;) {
        if (!coverage[i]) {
            ++i;
            continue;
        }
        int first = i++;
        while (i < len && coverage[i])
            ++i;
        builder->status = region_append(builder->region, (gp_rect){x + first, y, i - first, 1});
        if (builder->status) return;
    }
    merge_band(builder->region, start, &builder->previous);
}
static int region_transform(const gp_region* src, const gp_matrix* matrix, gp_region* out, int width, int height) {
    out->kind = GP_REGION;
    out->infinite = src->infinite;
    gp_matrix identity = gp_identity();
    int integral = 1;
    for (size_t i = 0; i < src->n && integral; ++i) {
        gp_rect r = src->rects[i];
        integral = r.x == floorf(r.x) && r.y == floorf(r.y) && r.w == floorf(r.w) && r.h == floorf(r.h);
    }
    if (integral && !memcmp(matrix->m, identity.m, sizeof identity.m)) {
        int status = gp_reserve((void**)&out->rects, &out->cap, src->n, sizeof *out->rects);
        if (status) return status;
        if (src->n) memcpy(out->rects, src->rects, src->n * sizeof *out->rects);
        out->n = src->n;
        return GP_OK;
    }
    int axis = (!matrix->m[1] && !matrix->m[2]) || (!matrix->m[0] && !matrix->m[3]);
    if (axis) {
        for (size_t i = 0; i < src->n; ++i) {
            gp_rect r = src->rects[i];
            gp_point p = gp_transform(matrix, (gp_point){r.x, r.y});
            gp_point q = gp_transform(matrix, (gp_point){r.x + r.w, r.y + r.h});
            if (!gp_finite(p) || !gp_finite(q)) return GP_INVALID;
            float x = scan_edge(fminf(p.x, q.x)), y = scan_edge(fminf(p.y, q.y));
            r = (gp_rect){x, y, scan_edge(fmaxf(p.x, q.x)) - x, scan_edge(fmaxf(p.y, q.y)) - y};
            if (r.w <= 0 || r.h <= 0) continue;
            gp_region one = {.kind = GP_REGION, .rects = &r, .n = 1};
            int baseline = out->infinite;
            out->infinite = 0;
            int status = region_combine(out, out, &one, 2);
            out->infinite = baseline;
            if (status) return status;
        }
        return GP_OK;
    }
    gp_path path = {.kind = GP_PATH, .fill = 1};
    int status = gp_reserve((void**)&path.v, &path.cap, src->n * 4, sizeof *path.v);
    if (status) return status;
    float left = width >= 0 ? 0 : 4194304, top = height >= 0 ? 0 : 4194304;
    float right = width >= 0 ? width : -4194304, bottom = height >= 0 ? height : -4194304;
    for (size_t i = 0; i < src->n; ++i) {
        gp_rect r = src->rects[i];
        gp_point p[] = {{r.x, r.y}, {r.x + r.w, r.y}, {r.x + r.w, r.y + r.h}, {r.x, r.y + r.h}};
        for (int k = 0; k < 4; ++k) {
            p[k] = gp_transform(matrix, p[k]);
            if (!gp_finite(p[k])) {
                free(path.v);
                return GP_INVALID;
            }
            if (width < 0) {
                left = fminf(left, p[k].x);
                right = fmaxf(right, p[k].x);
            }
            if (height < 0) {
                top = fminf(top, p[k].y);
                bottom = fmaxf(bottom, p[k].y);
            }
            path.v[path.n++] = (gp_vertex){p[k], k == 0 ? 0 : k == 3 ? 0x81 : 1};
        }
    }
    if (left < -4194304 || right > 4194304 || top < -4194304 || bottom > 4194304) {
        free(path.v);
        return GP_INVALID;
    }
    gp_raster raster = {0};
    scan_builder builder = {.region = out};
    status =
        gp_rasterize(&raster, &path, 0, floorf(left), floorf(top), ceilf(right), ceilf(bottom), scan_span, &builder);
    gp_raster_free(&raster);
    free(path.v);
    return status ? status : builder.status;
}
static int region_scans(const gp_region* src, const gp_matrix* matrix, gp_region* out) {
    int status = region_transform(src, matrix, out, -1, -1);
    if (!status && out->infinite) {
        gp_rect bounds = infinite_bounds;
        gp_region universe = {.kind = GP_REGION, .rects = &bounds, .n = 1};
        out->infinite = 0;
        status = region_combine(out, &universe, out, 4);
    }
    return status;
}
FN(GdipCreateRegion) {
    if (!P(0)) return GP_INVALID;
    gp_region* r = region_copy(NULL);
    *(gp_region**)P(0) = r;
    return r ? GP_OK : GP_OOM;
}
FN(GdipCreateRegionRectI) {
    if (!P(0) || !P(1)) return GP_INVALID;
    gp_region* r = calloc(1, sizeof *r);
    if (!r) return GP_OOM;
    r->kind = GP_REGION;
    gp_rect rect = integer_rect(P(0));
    int status = rect.w && rect.h ? region_append(r, rect) : GP_OK;
    if (status) {
        region_free(r);
        return status;
    }
    *(gp_region**)P(1) = r;
    return GP_OK;
}
FN(GdipCombineRegionRectI) {
    if (!gp_is(P(0), GP_REGION) || !P(1) || A(2) > 5) return GP_INVALID;
    gp_rect rect = integer_rect(P(1));
    gp_region other = {.kind = GP_REGION, .rects = &rect, .n = rect.w && rect.h ? 1 : 0};
    return region_combine(P(0), P(0), &other, A(2));
}
FN(GdipDeleteRegion) {
    if (!gp_is(P(0), GP_REGION)) return GP_INVALID;
    region_free(P(0));
    return GP_OK;
}
FN(GdipGetRegionBounds) {
    const gp_region* r = P(0);
    if (!gp_is(r, GP_REGION) || !gp_is(P(1), GP_GRAPHICS) || !P(2)) return GP_INVALID;
    gp_rect bounds = {0};
    if (r->infinite)
        bounds = infinite_bounds;
    else if (r->n) {
        bounds = r->rects[0];
        float right = bounds.x + bounds.w, bottom = bounds.y + bounds.h;
        for (size_t i = 1; i < r->n; ++i) {
            gp_rect p = r->rects[i];
            bounds.x = fminf(bounds.x, p.x);
            bounds.y = fminf(bounds.y, p.y);
            right = fmaxf(right, p.x + p.w);
            bottom = fmaxf(bottom, p.y + p.h);
        }
        bounds.w = right - bounds.x;
        bounds.h = bottom - bounds.y;
    }
    *(gp_rect*)P(2) = bounds;
    return GP_OK;
}
static int get_scans(uint32_t* args, int count_only) {
    unsigned matrix_arg = count_only ? 2 : 3;
    if (!gp_is(P(0), GP_REGION) || !P(count_only ? 1 : 2) || !gp_is(P(matrix_arg), GP_MATRIX)) return GP_INVALID;
    gp_region scans = {0};
    int status = region_scans(P(0), P(matrix_arg), &scans);
    if (!status) {
        *(uint32_t*)P(count_only ? 1 : 2) = scans.n;
        if (!count_only && P(1) && scans.n) memcpy(P(1), scans.rects, scans.n * sizeof *scans.rects);
    }
    free(scans.rects);
    return status;
}
FN(GdipGetRegionScansCount) {
    return get_scans(args, 1);
}
FN(GdipGetRegionScans) {
    return get_scans(args, 0);
}

gp_matrix gp_graphics_matrix(const gp_graphics* g) {
    gp_matrix matrix = g->world;
    gp_multiply(&matrix, &g->base, 1);
    return matrix;
}
FN(GdipSetClipRegion) {
    gp_graphics* g = P(0);
    if (!gp_is(g, GP_GRAPHICS) || !gp_is(P(1), GP_REGION) || A(2) > 5) return GP_INVALID;
    gp_matrix matrix = gp_graphics_matrix(g);
    gp_region transformed = {0};
    gp_region* clip = calloc(1, sizeof *clip);
    if (!clip) return GP_OOM;
    int status = region_transform(P(1), &matrix, &transformed, g->image->width, g->image->height);
    if (!status) status = region_combine(clip, g->clip, &transformed, A(2));
    if (!status && g->outer_clip) status = region_combine(clip, clip, g->outer_clip, 1);
    free(transformed.rects);
    if (status) {
        region_free(clip);
        return status;
    }
    region_free(g->clip);
    g->clip = clip;
    return GP_OK;
}
void gp_clip_span(void* user, int y, int x, int len, const unsigned char* coverage) {
    gp_paint* paint = user;
    const gp_region* r = paint->graphics->clip;
    if (!r || (r->infinite && !r->n)) {
        paint->brush->span(user, y, x, len, coverage);
        return;
    }
    int end = x + len;
    if (r->n == 1 && !r->infinite) {
        gp_rect rect = r->rects[0];
        if (y < rect.y || y >= rect.y + rect.h) return;
        int left = fminf(end, fmaxf(x, rect.x)), right = fmaxf(x, fminf(end, rect.x + rect.w));
        if (left < right) paint->brush->span(user, y, left, right - left, coverage + left - x);
        return;
    }
    size_t lo = 0, hi = r->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (r->rects[mid].y + r->rects[mid].h <= y)
            lo = mid + 1;
        else
            hi = mid;
    }
    int cursor = x;
    for (size_t i = lo; i < r->n && r->rects[i].y <= y; ++i) {
        gp_rect rect = r->rects[i];
        int left = fminf(end, fmaxf(x, rect.x)), right = fmaxf(x, fminf(end, rect.x + rect.w));
        if (left >= right) continue;
        if (r->infinite) {
            if (cursor < left) paint->brush->span(user, y, cursor, left - cursor, coverage + cursor - x);
            cursor = right;
        } else
            paint->brush->span(user, y, left, right - left, coverage + left - x);
    }
    if (r->infinite && cursor < end) paint->brush->span(user, y, cursor, end - cursor, coverage + cursor - x);
}
struct gp_container {
    gp_container* previous;
    uint32_t id;
    gp_matrix world, base;
    gp_region *clip, *outer_clip;
    int smoothing, compositing, text_hint;
};
static uint32_t container_id;
FN(GdipBeginContainer2) {
    gp_graphics* g = P(0);
    if (!gp_is(g, GP_GRAPHICS) || !P(1)) return GP_INVALID;
    gp_container* c = malloc(sizeof *c);
    gp_region* clip = g->clip ? region_copy(g->clip) : NULL;
    if (!c || (g->clip && !clip)) {
        free(c);
        region_free(clip);
        return GP_OOM;
    }
    *c = (gp_container){g->containers, __atomic_add_fetch(&container_id, 1, __ATOMIC_RELAXED),
                        g->world,      g->base,
                        g->clip,       g->outer_clip,
                        g->smoothing,  g->compositing,
                        g->text_hint};
    g->base = gp_graphics_matrix(g);
    g->world = gp_identity();
    g->outer_clip = g->clip;
    g->clip = clip;
    g->smoothing = g->compositing = g->text_hint = 0;
    g->containers = c;
    *(uint32_t*)P(1) = c->id;
    return GP_OK;
}
static void container_pop(gp_graphics* g) {
    gp_container* c = g->containers;
    region_free(g->clip);
    g->clip = c->clip;
    g->outer_clip = c->outer_clip;
    g->world = c->world;
    g->base = c->base;
    g->smoothing = c->smoothing;
    g->compositing = c->compositing;
    g->text_hint = c->text_hint;
    g->containers = c->previous;
    free(c);
}
FN(GdipEndContainer) {
    gp_graphics* g = P(0);
    if (!gp_is(g, GP_GRAPHICS)) return GP_INVALID;
    gp_container* c = g->containers;
    while (c && c->id != A(1))
        c = c->previous;
    if (c) {
        gp_container* stop = c->previous;
        do {
            container_pop(g);
        } while (g->containers != stop);
    }
    return GP_OK;
}
void gp_graphics_state_free(gp_graphics* g) {
    while (g->containers)
        container_pop(g);
    region_free(g->clip);
}
FN(GdipSetTextRenderingHint) {
    if (!gp_is(P(0), GP_GRAPHICS) || A(1) > 5) return GP_INVALID;
    ((gp_graphics*)P(0))->text_hint = A(1);
    return GP_OK;
}
xp_win_api gp_graphics_api[] = {
    API(GdipCreateRegion, 1),    API(GdipCreateRegionRectI, 2),    API(GdipCombineRegionRectI, 3),
    API(GdipGetRegionBounds, 3), API(GdipGetRegionScansCount, 3),  API(GdipGetRegionScans, 4),
    API(GdipDeleteRegion, 1),    API(GdipSetClipRegion, 3),        API(GdipBeginContainer2, 2),
    API(GdipEndContainer, 2),    API(GdipSetTextRenderingHint, 2), END};
