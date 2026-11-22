#include "gp.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

static int cell(gp_raster* r, int x, int y, double dy, double area) {
    int status = gp_reserve((void**)&r->cells, &r->cap, r->n + 1, sizeof *r->cells);
    if (status) return status;
    r->cells[r->n++] = (gp_cell){x, y, llround(dy), llround(area)};
    return GP_OK;
}

// Integrate a directed edge in one pixel row, splitting at column boundaries.
static int row_edge(gp_raster* r, int y, double x0, double y0, double x1, double y1, int left, int right) {
    if (y0 == y1) return GP_OK;
    double sign = 1;
    if (x0 > x1) {
        double t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        sign = -1;
    }
    double dx = x1 - x0, dy = y1 - y0;
    if (x0 < left * 256.0) {
        double end = fmin(x1, left * 256.0), t = dx ? (end - x0) / dx : 1;
        int status = cell(r, left - 1, y, sign * (llround(y0 + dy * t) - llround(y0)), 0);
        if (status) return status;
    }
    double a = fmax(x0, left * 256.0), end = fmin(x1, right * 256.0);
    if (a > end || a >= right * 256.0 || end < left * 256.0) return GP_OK;
    if (!dx) {
        int x = (int)floor(a / 256);
        return cell(r, x, y, sign * (llround(y1) - llround(y0)), sign * 2 * (a - x * 256.0) * dy);
    }
    double ya = y0 + (a - x0) * dy / dx;
    while (a < end) {
        int x = (int)floor(a / 256);
        double b = fmin(end, (x + 1) * 256.0), yb = y0 + (b - x0) * dy / dx;
        int status = cell(r, x, y, sign * (llround(yb) - llround(ya)), sign * (a + b - 2 * x * 256.0) * (yb - ya));
        if (status) return status;
        a = b;
        ya = yb;
    }
    return GP_OK;
}
static int aa_edge(gp_raster* r, gp_point a, gp_point b, int left, int top, int right, int bottom) {
    double x0 = round((a.x + 0.5) * 256), y0 = round((a.y + 0.5) * 256);
    double x1 = round((b.x + 0.5) * 256), y1 = round((b.y + 0.5) * 256);
    if (y0 == y1) return GP_OK;
    double sign = 1;
    if (y0 > y1) {
        double t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        sign = -1;
    }
    double start = fmax(y0, top * 256.0), end = fmin(y1, bottom * 256.0);
    for (double y = start; y < end;) {
        int row = (int)floor(y / 256);
        double next = fmin(end, (row + 1) * 256.0);
        double xa = x0 + (x1 - x0) * (y - y0) / (y1 - y0), xb = x0 + (x1 - x0) * (next - y0) / (y1 - y0);
        int status =
            sign > 0 ? row_edge(r, row, xa, y, xb, next, left, right) : row_edge(r, row, xb, next, xa, y, left, right);
        if (status) return status;
        y = next;
    }
    return GP_OK;
}
static int cell_compare(const gp_cell* x, const gp_cell* y) {
    if (x->y != y->y) return (x->y > y->y) - (x->y < y->y);
    return (x->x > y->x) - (x->x < y->x);
}
static void sift(gp_cell* cells, size_t root, size_t n) {
    while (root < n / 2) {
        size_t child = root * 2 + 1;
        if (child + 1 < n && cell_compare(cells + child, cells + child + 1) < 0) ++child;
        if (cell_compare(cells + root, cells + child) >= 0) break;
        gp_cell t = cells[root];
        cells[root] = cells[child];
        cells[child] = t;
        root = child;
    }
}
static void sort_cells(gp_cell* cells, size_t n) {
    for (size_t i = n / 2; i; --i)
        sift(cells, i - 1, n);
    for (size_t i = n; i > 1; --i) {
        gp_cell t = cells[0];
        cells[0] = cells[i - 1];
        cells[i - 1] = t;
        sift(cells, 0, i - 1);
    }
}
static unsigned coverage(int64_t area, int fill) {
    uint64_t a = area < 0 ? (uint64_t)-area : (uint64_t)area;
    if (!fill) {
        a %= 262144;
        if (a > 131072) a = 262144 - a;
    }
    if (a >= 131072) return 255;
    return (a * 255 + 65536) / 131072;
}
static int alias_edge(gp_raster* r, gp_point a, gp_point b, int left, int top, int right, int bottom) {
    double x0 = a.x + 0.5, y0 = a.y + 0.5, x1 = b.x + 0.5, y1 = b.y + 0.5;
    int sign = 1;
    if (y0 > y1) {
        double t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        sign = -1;
    }
    if (y0 == y1) return GP_OK;
    int first = (int)fmax(top, ceil(y0 - 0.5)), last = (int)fmin(bottom, ceil(y1 - 0.5));
    for (int y = first; y < last; ++y) {
        double at = x0 + (x1 - x0) * (y + 0.5 - y0) / (y1 - y0);
        if (at > right) continue;
        int x = (int)fmax(left - 1, ceil(at - 0.5));
        int status = cell(r, x, y, sign, 0);
        if (status) return status;
    }
    return GP_OK;
}
int gp_rasterize(gp_raster* r, const gp_path* p, int aa, int left, int top, int right, int bottom, gp_span span,
                 void* user) {
    if (left >= right || top >= bottom || !p->n) return GP_OK;
    r->n = 0;
    int status = gp_reserve((void**)&r->coverage, &r->width, (size_t)(right - left), 1);
    if (status) return status;
    size_t start = 0;
    for (size_t i = 0; i < p->n; ++i) {
        if (!(p->v[i].type & 7)) start = i;
        int close = (i + 1 == p->n || !(p->v[i + 1].type & 7) || (p->v[i].type & 128));
        gp_point a = p->v[i].p, b = p->v[close ? start : i + 1].p;
        if (!gp_finite(a) || !gp_finite(b) || fabsf(a.x) > 8000000 || fabsf(a.y) > 8000000 || fabsf(b.x) > 8000000 ||
            fabsf(b.y) > 8000000)
            return GP_INVALID;
        status = aa ? aa_edge(r, a, b, left, top, right, bottom) : alias_edge(r, a, b, left, top, right, bottom);
        if (status) return status;
    }
    if (!r->n) return GP_OK;
    sort_cells(r->cells, r->n);
    size_t i = 0;
    while (i < r->n) {
        int y = r->cells[i].y, x = left;
        int64_t cover = 0;
        memset(r->coverage, 0, right - left);
        while (i < r->n && r->cells[i].y == y) {
            int cx = r->cells[i].x;
            int64_t c = 0, area = 0;
            while (i < r->n && r->cells[i].y == y && r->cells[i].x == cx) {
                c += r->cells[i].cover;
                area += r->cells[i].area;
                ++i;
            }
            int stop = cx < right ? cx : right;
            unsigned cov = aa ? coverage(cover * 512, p->fill) : ((p->fill ? cover != 0 : (cover & 1) != 0) ? 255 : 0);
            if (stop > x) memset(r->coverage + x - left, cov, stop - x);
            cover += c;
            if (cx >= left && cx < right) {
                r->coverage[cx - left] =
                    aa ? coverage(cover * 512 - area, p->fill) : ((p->fill ? cover != 0 : (cover & 1) != 0) ? 255 : 0);
            }
            x = cx >= left ? cx + 1 : left;
        }
        if (x < right) {
            unsigned cov = aa ? coverage(cover * 512, p->fill) : ((p->fill ? cover != 0 : (cover & 1) != 0) ? 255 : 0);
            memset(r->coverage + x - left, cov, right - x);
        }
        int first = 0, last = right - left;
        while (first < last && !r->coverage[first])
            ++first;
        while (last > first && !r->coverage[last - 1])
            --last;
        if (first < last) span(user, y, left + first, last - first, r->coverage + first);
    }
    return GP_OK;
}
void gp_raster_free(gp_raster* r) {
    free(r->cells);
    free(r->coverage);
    memset(r, 0, sizeof *r);
}

static pthread_once_t reciprocal_once = PTHREAD_ONCE_INIT;
static uint32_t reciprocal[256];
static void make_reciprocal(void) {
    for (unsigned i = 1; i < 256; ++i)
        reciprocal[i] = ((UINT32_C(255) << 24) + i / 2) / i;
}
static unsigned mul255(unsigned x, unsigned y) {
    unsigned a = x * y + 128;
    return (a + (a >> 8)) >> 8;
}
static unsigned unpremul(unsigned c, unsigned a) {
    unsigned v = ((uint64_t)c * reciprocal[a] + (1 << 23)) >> 24;
    return v > 255 ? 255 : v;
}
#ifdef __ARM_NEON
static uint8x8_t neon_mul(uint8x8_t a, uint8x8_t b) {
    uint16x8_t v = vmlal_u8(vdupq_n_u16(128), a, b);
    return vshrn_n_u16(vaddq_u16(v, vshrq_n_u16(v, 8)), 8);
}
#endif
static uint32_t blend_pixel(const gp_graphics* g, uint32_t dst, unsigned c, const unsigned* src) {
    unsigned da = g->image->format == GP_RGB ? 255 : dst >> 24, sa = mul255(src[3], c);
    unsigned remain = g->compositing ? 255 - c : 255 - sa;
    unsigned oa = sa + mul255(da, remain), out = 0;
    for (int k = 0; k < 3; ++k) {
        unsigned d = (dst >> (k * 8)) & 255;
        if (g->image->format != GP_PARGB) d = mul255(d, da);
        unsigned v = mul255(src[k], c) + mul255(d, remain);
        if (g->image->format != GP_PARGB) v = unpremul(v, oa);
        if (v > 255) v = 255;
        out |= v << (k * 8);
    }
    return out | ((g->image->format == GP_RGB ? 255 : oa) << 24);
}
void gp_color_span(gp_graphics* g, int y, int x, int len, const unsigned char* cov, const uint32_t* colors) {
    uint32_t* dst = (uint32_t*)(g->image->pixels + (ptrdiff_t)y * g->image->stride) + x;
    pthread_once(&reciprocal_once, make_reciprocal);
#ifdef __ARM_NEON
    if (g->image->format == GP_PARGB && !g->compositing) {
        for (; len >= 8; len -= 8, dst += 8, cov += 8, colors += 8) {
            uint8x8_t coverage = vld1_u8(cov);
            if (!vget_lane_u64(vreinterpret_u64_u8(coverage), 0)) continue;
            uint8x8x4_t src = vld4_u8((const uint8_t*)colors);
            uint8x8_t alpha = neon_mul(src.val[3], coverage);
            uint8x8x4_t d = vld4_u8((const uint8_t*)dst);
            for (int k = 0; k < 4; ++k)
                d.val[k] = vqadd_u8(neon_mul(src.val[k], coverage), neon_mul(d.val[k], vmvn_u8(alpha)));
            vst4_u8((uint8_t*)dst, d);
        }
    }
#endif
    for (int i = 0; i < len; ++i) {
        if (!cov[i]) continue;
        uint32_t color = colors[i];
        unsigned src[] = {color & 255, (color >> 8) & 255, (color >> 16) & 255, color >> 24};
        if (!src[3] && !g->compositing) continue;
        dst[i] = blend_pixel(g, dst[i], cov[i], src);
    }
}
void gp_solid_span(void* user, int y, int x, int len, const unsigned char* cov) {
    gp_paint* paint = user;
    gp_graphics* g = paint->graphics;
    gp_bitmap* image = g->image;
    uint32_t* dst = (uint32_t*)(image->pixels + (ptrdiff_t)y * image->stride) + x;
    uint32_t color = paint->brush->color;
    unsigned a = color >> 24, src[4];
    if (!a && !g->compositing) return;
    for (int k = 0; k < 3; ++k)
        src[k] = mul255((color >> (k * 8)) & 255, a);
    src[3] = a;
    pthread_once(&reciprocal_once, make_reciprocal);
#ifdef __ARM_NEON
    if (image->format == GP_PARGB && !g->compositing) {
        for (; len >= 8; len -= 8, dst += 8, cov += 8) {
            uint8x8_t coverage = vld1_u8(cov);
            if (!vget_lane_u64(vreinterpret_u64_u8(coverage), 0)) continue;
            uint8x8_t alpha = neon_mul(vdup_n_u8(a), coverage);
            uint8x8x4_t d = vld4_u8((const uint8_t*)dst);
            for (int k = 0; k < 4; ++k)
                d.val[k] = vqadd_u8(neon_mul(vdup_n_u8(src[k]), coverage), neon_mul(d.val[k], vmvn_u8(alpha)));
            vst4_u8((uint8_t*)dst, d);
        }
    }
#endif
    for (int i = 0; i < len; ++i) {
        unsigned c = cov[i];
        if (!c) continue;
        if (g->compositing && c == 255) {
            if (image->format == GP_PARGB)
                dst[i] = (a << 24) | (src[2] << 16) | (src[1] << 8) | src[0];
            else
                dst[i] = image->format == GP_RGB ? color | 0xff000000 : color;
            continue;
        }
        dst[i] = blend_pixel(g, dst[i], c, src);
    }
}
