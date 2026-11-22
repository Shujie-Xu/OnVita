#include "gp.h"

static void brush_span(void* user, int y, int x, int len, const unsigned char* cov);
int gp_brush_valid(const gp_brush* b) {
    return b && (b->kind == GP_SOLID || b->kind == GP_HATCH || b->kind == GP_LINE || b->kind == GP_PATH_GRADIENT ||
                 b->kind == GP_TEXTURE);
}
void gp_brush_release(gp_brush* b) {
    if (b->kind == GP_TEXTURE && b->data) gp_bitmap_free(((gp_texture*)b->data)->image);
    if (b->data && (b->kind == GP_LINE || b->kind == GP_PATH_GRADIENT)) {
        gp_gradient* g = b->data;
        free(g->points);
        free(g->surround);
        free(g->positions);
        free(g->factors);
        free(g->colors);
    }
    free(b->data);
    b->data = NULL;
}
static void* duplicate(const void* p, size_t n) {
    if (!n) return NULL;
    void* out = malloc(n);
    if (out) memcpy(out, p, n);
    return out;
}
int gp_brush_clone(gp_brush* out, const gp_brush* b) {
    *out = *b;
    if (b->kind == GP_SOLID) return GP_OK;
    if (b->kind == GP_TEXTURE) {
        gp_texture* texture = duplicate(b->data, sizeof *texture);
        out->data = texture;
        if (!texture) return GP_OOM;
        texture->image = gp_bitmap_copy(texture->image);
        if (!texture->image) {
            gp_brush_release(out);
            return GP_OOM;
        }
        return GP_OK;
    }
    size_t size = b->kind == GP_HATCH ? 64 * sizeof(uint32_t) : sizeof(gp_gradient);
    out->data = duplicate(b->data, size);
    if (!out->data) return GP_OOM;
    if (b->kind == GP_HATCH) return GP_OK;
    gp_gradient* dst = out->data;
    const gp_gradient* src = b->data;
    dst->points = duplicate(src->points, src->point_count * sizeof *src->points);
    dst->surround = duplicate(src->surround, src->point_count * sizeof *src->surround);
    dst->positions = duplicate(src->positions, src->count * sizeof(float));
    dst->factors = src->factors ? duplicate(src->factors, src->count * sizeof(float)) : NULL;
    dst->colors = src->colors ? duplicate(src->colors, src->count * sizeof(uint32_t)) : NULL;
    if ((src->point_count && (!dst->points || !dst->surround)) || (src->count && !dst->positions) ||
        (src->factors && !dst->factors) || (src->colors && !dst->colors)) {
        gp_brush_release(out);
        return GP_OOM;
    }
    return GP_OK;
}
static unsigned channel(uint32_t c, int k) {
    return (c >> (k * 8)) & 255;
}
static uint32_t premultiply(uint32_t c) {
    uint32_t out = c & 0xff000000;
    for (int k = 0; k < 3; ++k)
        out |= ((channel(c, k) * (c >> 24) + 127) / 255) << (k * 8);
    return out;
}
static pthread_once_t gamma_once = PTHREAD_ONCE_INIT;
static float linear_light[256];
static unsigned char encoded_light[4097];
static void init_gamma(void) {
    for (int i = 0; i < 256; ++i)
        linear_light[i] = pow(i / 255.0, 2.2);
    for (int i = 0; i <= 4096; ++i)
        encoded_light[i] = lround(pow(i / 4096.0, 1 / 2.2) * 255);
}
static uint32_t mix_color(uint32_t a, uint32_t b, float t, int gamma) {
    uint32_t out = 0;
    for (int k = 0; k < 4; ++k) {
        unsigned x = channel(a, k), y = channel(b, k), v;
        if (gamma && k < 3) {
            float light = linear_light[x] + (linear_light[y] - linear_light[x]) * t;
            v = encoded_light[(int)fmaxf(0, fminf(4096, light * 4096 + 0.5f))];
        } else
            v = lroundf(x + ((float)y - x) * t);
        out |= v << (k * 8);
    }
    return out;
}
// Each predicate describes one repeating 8x8 tile, not a platform bitmap table.
static unsigned hatch_coverage(int style, int x, int y) {
    int down = (x - y) & 7, up = (x + y) & 7;
    if (style >= 6 && style <= 17) {
        static const int percent[] = {5, 10, 20, 25, 30, 40, 50, 60, 70, 75, 80, 90};
        int rank = 0;
        for (int bit = 0; bit < 3; ++bit)
            rank |= (((x >> bit) ^ (y >> bit)) & 1) << (5 - 2 * bit) | ((y >> bit) & 1) << (4 - 2 * bit);
        return rank < (percent[style - 6] * 64 + 50) / 100 ? 255 : 0;
    }
    int on = 0;
    switch (style) {
    case 0:
        on = y == 7;
        break;
    case 1:
        on = x == 7;
        break;
    case 2:
        return down == 0 ? 255 : down == 1 || down == 7 ? 64 : 0;
    case 3:
        return up == 7 ? 255 : up == 0 || up == 6 ? 64 : 0;
    case 4:
        on = x == 7 || y == 7;
        break;
    case 5:
        return down == 0 || up == 7 ? 255 : down == 1 || down == 7 || up == 0 || up == 6 ? 64 : 0;
    case 18:
        on = (down & 3) == 0;
        break;
    case 19:
        on = (up & 3) == 3;
        break;
    case 20:
        on = (down & 3) < 2;
        break;
    case 21:
        on = (up & 3) < 2;
        break;
    case 22:
        on = down < 3;
        break;
    case 23:
        on = up < 3;
        break;
    case 24:
        on = (x & 3) == 3;
        break;
    case 25:
        on = (y & 3) == 3;
        break;
    case 26:
        on = x & 1;
        break;
    case 27:
        on = y & 1;
        break;
    case 28:
        on = (x & 3) >= 2;
        break;
    case 29:
        on = (y & 3) >= 2;
        break;
    case 30:
        on = (down & 3) == 0 && (y & 7) < 4;
        break;
    case 31:
        on = (up & 3) == 3 && (y & 7) < 4;
        break;
    case 32:
        on = (y & 3) == 3 && ((x + y) & 7) < 4;
        break;
    case 33:
        on = (x & 3) == 3 && ((x + y) & 7) < 4;
        break;
    case 34:
        on = x == ((y * 5 + (y >> 1)) & 7);
        break;
    case 35:
        on = ((x + (y / 2) * 3) & 7) < 2 && (y & 3) < 2;
        break;
    case 36:
        on = ((y - abs(x - 4)) & 3) == 0;
        break;
    case 37:
        on = ((y - ((x == 0 || x == 7) ? 0 : x == 1 || x == 6 ? 1 : 2)) & 3) == 0;
        break;
    case 38:
        on = up == 7 || (down == 0 && ((x - y) & 15) == 0);
        break;
    case 39:
        on = (y & 3) == 3 || ((x + (y / 4) * 4) & 7) == 7;
        break;
    case 40:
        on = (down & 3) == 0 || ((up & 3) == 0 && ((x / 4) ^ (y / 4)));
        break;
    case 41:
        on = (x < 4 && y < 4) || ((x & 1) == 0 && (y & 1) == 0);
        break;
    case 42:
        on = (y == 0 && x == 0) || (y == 1 && (x == 1 || x == 7)) || (y == 4 && x == 4) ||
             (y == 5 && (x == 3 || x == 5));
        break;
    case 43:
        on = (x & 1) && (y == 7 || x == 7);
        break;
    case 44:
        on = (y & 1) && ((down & 3) == 0 || (up & 3) == 2);
        break;
    case 45:
        on = up == 7 || (y == 3 && x < 4) || (x == 3 && y < 4);
        break;
    case 46:
        on = (down & 3) < 2 || (up & 3) < 2;
        break;
    case 47:
        on = (x & 3) == 0 || (y & 3) == 0 || ((x & 3) == 1 && (y & 3) == 1);
        break;
    case 48:
        on = (x & 3) == 3 || (y & 3) == 3;
        break;
    case 49:
        on = ((x / 2) ^ (y / 2)) & 1;
        break;
    case 50:
        on = ((x / 4) ^ (y / 4)) & 1;
        break;
    case 51:
        on = down == 0 || up == 0;
        break;
    case 52:
        on = abs(x - 4) + abs(y - 4) <= 3;
        break;
    }
    return on ? 255 : 0;
}
FN(GdipCreateHatchBrush) {
    if (!P(3) || A(0) > 52) return GP_INVALID;
    gp_brush* b = calloc(1, sizeof *b);
    uint32_t* tile = malloc(64 * sizeof *tile);
    if (!b || !tile) {
        free(b);
        free(tile);
        return GP_OOM;
    }
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            tile[y * 8 + x] = premultiply(mix_color(A(2), A(1), hatch_coverage(A(0), x, y) / 255.0f, 0));
    *b = (gp_brush){GP_HATCH, A(1), brush_span, tile};
    *(gp_brush**)P(3) = b;
    return GP_OK;
}
static int gradient_new(uint32_t kind, uint32_t first, uint32_t last, int wrap, gp_brush** out) {
    if (!out || wrap < 0 || wrap > 4 || (kind == GP_LINE && wrap == 4)) return GP_INVALID;
    gp_brush* b = calloc(1, sizeof *b);
    gp_gradient* g = calloc(1, sizeof *g);
    if (!b || !g) {
        free(b);
        free(g);
        return GP_OOM;
    }
    *b = (gp_brush){kind, first, brush_span, g};
    g->end = last;
    g->wrap = wrap;
    g->dirty = 1;
    *out = b;
    return GP_OK;
}
FN(GdipCreateLineBrush) {
    const gp_point *a = P(0), *b = P(1);
    if (!a || !b || !gp_finite(*a) || !gp_finite(*b) || !P(5)) return GP_INVALID;
    double dx = b->x - (double)a->x, dy = b->y - (double)a->y, length2 = dx * dx + dy * dy;
    if (!length2) return GP_OOM;
    gp_brush* brush;
    int status = gradient_new(GP_LINE, A(2), A(3), A(4), &brush);
    if (status) return status;
    gp_gradient* g = brush->data;
    g->dx = dx / length2;
    g->dy = dy / length2;
    g->origin = -(a->x * g->dx + a->y * g->dy);
    *(gp_brush**)P(5) = brush;
    return GP_OK;
}
static int line_rect(const gp_rect* r, uint32_t a, uint32_t b, float angle, int scalable, int wrap, gp_brush** out) {
    if (!r || !out || !isfinite(r->x) || !isfinite(r->y) || !isfinite(r->w) || !isfinite(r->h) || !isfinite(angle))
        return GP_INVALID;
    if (wrap == 4) return GP_INVALID;
    if (!r->w || !r->h) return GP_OOM;
    gp_brush* brush;
    int status = gradient_new(GP_LINE, a, b, wrap, &brush);
    if (status) return status;
    gp_gradient* g = brush->data;
    double rad = fmod(angle, 360) * (3.141592653589793 / 180), c = cos(rad), s = sin(rad);
    double extent = scalable ? fabs(c) + fabs(s) : fabs(r->w * c) + fabs(r->h * s);
    g->dx = c / (extent * (scalable ? r->w : 1));
    g->dy = s / (extent * (scalable ? r->h : 1));
    g->origin = 0.5 - (r->x + r->w / 2) * g->dx - (r->y + r->h / 2) * g->dy;
    *out = brush;
    return GP_OK;
}
FN(GdipCreateLineBrushFromRect) {
    static const float angles[] = {0, 90, 45, 135};
    if (A(3) > 3) return GP_INVALID;
    return line_rect(P(0), A(1), A(2), angles[A(3)], 1, A(4), P(5));
}
FN(GdipCreateLineBrushFromRectWithAngle) {
    return line_rect(P(0), A(1), A(2), F(3), !!A(4), A(5), P(6));
}
FN(GdipCreatePathGradient) {
    const gp_point* points = P(0);
    int n = A(1);
    if (!points || !P(3) || n < 2 || (size_t)n > SIZE_MAX / sizeof *points) return GP_INVALID;
    for (int i = 0; i < n; ++i)
        if (!gp_finite(points[i])) return GP_INVALID;
    gp_brush* b;
    int status = gradient_new(GP_PATH_GRADIENT, 0xff000000, 0xffffffff, A(2), &b);
    if (status) return status;
    gp_gradient* g = b->data;
    g->point_count = n;
    g->points = duplicate(points, n * sizeof *points);
    g->surround = malloc(n * sizeof *g->surround);
    if (!g->points || !g->surround) {
        gp_brush_release(b);
        free(b);
        return GP_OOM;
    }
    double x = 0, y = 0;
    for (int i = 0; i < n; ++i) {
        x += points[i].x;
        y += points[i].y;
        g->surround[i] = 0xffffffff;
    }
    g->center = (gp_point){x / n, y / n};
    *(gp_brush**)P(3) = b;
    return GP_OK;
}
FN(GdipGetPathGradientPointCount) {
    if (!gp_is(P(0), GP_PATH_GRADIENT) || !P(1)) return GP_INVALID;
    *(int*)P(1) = ((gp_gradient*)((gp_brush*)P(0))->data)->point_count;
    return GP_OK;
}
static int set_blend(gp_brush* b, uint32_t kind, const void* values, const float* positions, int n, int preset) {
    if (!gp_is(b, kind) || !values || !positions || n < (preset ? 2 : 1) || (size_t)n > SIZE_MAX / sizeof(float))
        return GP_INVALID;
    if (n > 1 && (positions[0] != 0 || positions[n - 1] != 1)) return GP_INVALID;
    for (int i = 0; i < n; ++i) {
        if (!isfinite(positions[i]) || positions[i] < 0 || positions[i] > 1 || (i && positions[i] < positions[i - 1]))
            return GP_INVALID;
        if (!preset && (!isfinite(((float*)values)[i]) || ((float*)values)[i] < 0 || ((float*)values)[i] > 1))
            return GP_INVALID;
    }
    float* pos = duplicate(positions, n * sizeof(float));
    void* data = duplicate(values, n * sizeof(float));
    if (!pos || !data) {
        free(pos);
        free(data);
        return GP_OOM;
    }
    gp_gradient* g = b->data;
    free(g->positions);
    free(g->factors);
    free(g->colors);
    g->positions = pos;
    g->factors = preset ? NULL : data;
    g->colors = preset ? data : NULL;
    g->count = n;
    g->mode = preset ? 4 : n == 1 ? 0 : 1;
    g->dirty = 1;
    return GP_OK;
}
static int set_shape(gp_brush* b, uint32_t kind, float peak, float scale, int mode) {
    if (!gp_is(b, kind) || !isfinite(peak) || !isfinite(scale) || peak < 0 || peak > 1 || scale < 0 || scale > 1)
        return GP_INVALID;
    gp_gradient* g = b->data;
    g->peak = peak;
    g->scale = scale;
    g->mode = mode;
    g->dirty = 1;
    return GP_OK;
}
static int set_gamma(gp_brush* b, uint32_t kind, int gamma) {
    if (!gp_is(b, kind)) return GP_INVALID;
    gp_gradient* g = b->data;
    g->gamma = !!gamma;
    g->dirty = 1;
    return GP_OK;
}
FN(GdipSetLineBlend) {
    return set_blend(P(0), GP_LINE, P(1), P(2), A(3), 0);
}
FN(GdipSetLinePresetBlend) {
    return set_blend(P(0), GP_LINE, P(1), P(2), A(3), 1);
}
FN(GdipSetLineLinearBlend) {
    return set_shape(P(0), GP_LINE, F(1), F(2), 2);
}
FN(GdipSetLineSigmaBlend) {
    return set_shape(P(0), GP_LINE, F(1), F(2), 3);
}
FN(GdipSetLineGammaCorrection) {
    return set_gamma(P(0), GP_LINE, A(1));
}
FN(GdipSetLineWrapMode) {
    if (!gp_is(P(0), GP_LINE) || A(1) >= 4) return GP_INVALID;
    ((gp_gradient*)((gp_brush*)P(0))->data)->wrap = A(1);
    return GP_OK;
}
FN(GdipSetPathGradientBlend) {
    return set_blend(P(0), GP_PATH_GRADIENT, P(1), P(2), A(3), 0);
}
FN(GdipSetPathGradientPresetBlend) {
    return set_blend(P(0), GP_PATH_GRADIENT, P(1), P(2), A(3), 1);
}
FN(GdipSetPathGradientLinearBlend) {
    return set_shape(P(0), GP_PATH_GRADIENT, F(1), F(2), 2);
}
FN(GdipSetPathGradientSigmaBlend) {
    return set_shape(P(0), GP_PATH_GRADIENT, F(1), F(2), 3);
}
FN(GdipSetPathGradientGammaCorrection) {
    return set_gamma(P(0), GP_PATH_GRADIENT, A(1));
}
FN(GdipSetPathGradientCenterColor) {
    if (!gp_is(P(0), GP_PATH_GRADIENT)) return GP_INVALID;
    ((gp_brush*)P(0))->color = A(1);
    ((gp_gradient*)((gp_brush*)P(0))->data)->dirty = 1;
    return GP_OK;
}
FN(GdipSetPathGradientCenterPoint) {
    if (!gp_is(P(0), GP_PATH_GRADIENT) || !P(1) || !gp_finite(*(gp_point*)P(1))) return GP_INVALID;
    ((gp_gradient*)((gp_brush*)P(0))->data)->center = *(gp_point*)P(1);
    ((gp_gradient*)((gp_brush*)P(0))->data)->dirty = 1;
    return GP_OK;
}
FN(GdipSetPathGradientFocusScales) {
    if (!gp_is(P(0), GP_PATH_GRADIENT) || !isfinite(F(1)) || !isfinite(F(2)) || F(1) < 0 || F(1) > 1 || F(2) < 0 ||
        F(2) > 1)
        return GP_INVALID;
    ((gp_gradient*)((gp_brush*)P(0))->data)->focus = (gp_point){F(1), F(2)};
    return GP_OK;
}
FN(GdipSetPathGradientSurroundColorsWithCount) {
    if (!gp_is(P(0), GP_PATH_GRADIENT) || !P(1) || !P(2)) return GP_INVALID;
    gp_gradient* g = ((gp_brush*)P(0))->data;
    int n = *(int*)P(2);
    if (n < 1 || n > g->point_count) return GP_INVALID;
    const uint32_t* colors = P(1);
    for (int i = 0; i < g->point_count; ++i)
        g->surround[i] = colors[i < n ? i : n - 1];
    g->dirty = 1;
    return GP_OK;
}
static int blend_interval(const gp_gradient* g, float t) {
    int i = 0;
    while (i + 2 < g->count && t > g->positions[i + 1])
        ++i;
    return i;
}
static float interval_fraction(const gp_gradient* g, int i, float t) {
    float width = g->positions[i + 1] - g->positions[i];
    return width > 0 ? (t - g->positions[i]) / width : 1;
}
static void prepare_gradient(const gp_brush* b) {
    gp_gradient* g = b->data;
    if (!g->dirty) return;
    pthread_once(&gamma_once, init_gamma);
    g->simple = b->kind == GP_PATH_GRADIENT && g->point_count >= 3;
    double angle = 0;
    int direction = 0;
    for (int i = 0; g->simple && i < g->point_count; ++i) {
        gp_point a = {g->points[i].x - g->center.x, g->points[i].y - g->center.y};
        gp_point c = {g->points[(i + 1) % g->point_count].x - g->center.x,
                      g->points[(i + 1) % g->point_count].y - g->center.y};
        if (!gp_finite(a) || !gp_finite(c)) {
            g->simple = 0;
            break;
        }
        double cross = (double)a.x * c.y - (double)a.y * c.x;
        int sign = (cross > 0) - (cross < 0);
        if (sign && direction && sign != direction) g->simple = 0;
        if (sign) direction = sign;
        angle += atan2(cross, (double)a.x * c.x + (double)a.y * c.y);
        if (g->mode != 4 && g->surround[i] != g->surround[0]) g->simple = 0;
    }
    if (fabs(fabs(angle) - 6.283185307179586) > 1e-5) g->simple = 0;
    for (int i = 0; i < GP_LUT; ++i) {
        float t = i / (float)(GP_LUT - 1), weight = t;
        if (g->mode == 1) {
            int j = blend_interval(g, t);
            weight = g->factors[j] + (g->factors[j + 1] - g->factors[j]) * interval_fraction(g, j, t);
        } else if (g->mode == 2 || g->mode == 3) {
            float u = t <= g->peak ? (g->peak ? t / g->peak : 1) : (g->peak < 1 ? (1 - t) / (1 - g->peak) : 1);
            // A normalized normal-distribution ramp on each side of the focus.
            weight = g->scale * (g->mode == 2 ? u : (erf((u * 2 - 1) * sqrt(2)) / erf(sqrt(2)) + 1) / 2);
        }
        g->weights[i] = weight;
        uint32_t c;
        if (g->mode == 4) {
            int j = blend_interval(g, t);
            c = mix_color(g->colors[j], g->colors[j + 1], interval_fraction(g, j, t), g->gamma);
        } else if (b->kind == GP_PATH_GRADIENT && g->simple) {
            uint32_t boundary = mix_color(g->surround[0], g->surround[0], 0, g->gamma);
            c = mix_color(boundary, b->color, weight, g->gamma);
        }
        else
            c = mix_color(b->color, g->end, weight, g->gamma);
        g->lut[i] = premultiply(c);
    }
    g->dirty = 0;
}
static int lut_index(float t) {
    return (int)fmaxf(0, fminf(GP_LUT - 1, t * (GP_LUT - 1) + 0.5f));
}
static double cross_point(gp_point a, gp_point b) {
    return (double)a.x * b.y - (double)a.y * b.x;
}
static int path_sector(const gp_gradient* g, gp_point p, float* radius, float* edge) {
    for (int i = 0; i < g->point_count; ++i) {
        gp_point a = {g->points[i].x - g->center.x, g->points[i].y - g->center.y};
        gp_point b = {g->points[(i + 1) % g->point_count].x - g->center.x,
                      g->points[(i + 1) % g->point_count].y - g->center.y};
        double den = cross_point(a, b);
        if (fabs(den) < 1e-12) continue;
        double u = cross_point(p, b) / den, v = cross_point(a, p) / den;
        if (u >= -1e-6 && v >= -1e-6) {
            *radius = u + v;
            *edge = u + v > 1e-12 ? v / (u + v) : 0;
            return i;
        }
    }
    return -1;
}
static int path_contains(const gp_gradient* g, gp_point p) {
    int inside = 0;
    for (int i = 0, j = g->point_count - 1; i < g->point_count; j = i++) {
        gp_point a = g->points[i], b = g->points[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
    }
    return inside;
}
static uint32_t path_color(const gp_brush* b, gp_point p, int* inside) {
    gp_gradient* g = b->data;
    *inside = path_contains(g, p);
    if (!*inside) return 0;
    p.x -= g->center.x;
    p.y -= g->center.y;
    float t, edge;
    int sector = path_sector(g, p, &t, &edge);
    if (sector < 0 || t > 1 + 1e-6f) return 0;
    if (g->focus.x > 0 && g->focus.y > 0) {
        gp_point q = {p.x / g->focus.x, p.y / g->focus.y};
        float inner, unused;
        if (path_sector(g, q, &inner, &unused) >= 0) {
            float focus = inner > 0 ? t / inner : 1;
            t = focus >= 1 ? 0 : fmaxf(0, (t - focus) / (1 - focus));
        }
    }
    // Path blend/preset positions run from the boundary (0) to the center (1).
    int index = lut_index(1 - t);
    if (g->mode == 4) return g->lut[index];
    uint32_t boundary = mix_color(g->surround[sector], g->surround[(sector + 1) % g->point_count], edge, g->gamma);
    return premultiply(mix_color(boundary, b->color, g->weights[index], g->gamma));
}
static unsigned fixed_index(int64_t position) {
    const int64_t one = INT64_C(1) << 48;
    if (position <= 0) return 0;
    if (position >= one) return GP_LUT - 1;
    // Preserve the LUT's float rounding, without float coordinate stepping.
    float t = (uint32_t)(position >> 16) * (1.0f / 4294967296.0f);
    return t * (GP_LUT - 1) + 0.5f;
}
static int path_run(double value, double delta, int n) {
    if (delta < 0 && value + delta * (n - 1) <= 1e-5)
        return ceil((value - 1e-5) / -delta);
    return n;
}
static void path_colors(const gp_paint* paint, double x, double y, int n,
                         uint32_t* colors, unsigned char* coverage) {
    const gp_brush* brush = paint->brush;
    gp_gradient* g = brush->data;
    double dx = paint->inverse.m[0], dy = paint->inverse.m[1];
    for (int i = 0; i < n;) {
        gp_point p = {(float)(x + dx * i) - g->center.x, (float)(y + dy * i) - g->center.y};
        float radius, edge;
        int sector = path_sector(g, p, &radius, &edge);
        gp_point a = {0}, b = {0};
        if (sector >= 0) {
            a = (gp_point){g->points[sector].x - g->center.x, g->points[sector].y - g->center.y};
            b = (gp_point){g->points[(sector + 1) % g->point_count].x - g->center.x,
                           g->points[(sector + 1) % g->point_count].y - g->center.y};
        }
        double denominator = cross_point(a, b);
        double u = sector < 0 ? 0 : cross_point(p, b) / denominator;
        double v = sector < 0 ? 0 : cross_point(a, p) / denominator;
        double r = u + v;
        if (u <= 1e-5 || v <= 1e-5 || fabs(r - 1) <= 1e-5) {
            int inside;
            colors[i] = path_color(brush, (gp_point){x + dx * i, y + dy * i}, &inside);
            if (!inside) coverage[i] = 0;
            ++i;
            continue;
        }
        double du = (dx * b.y - dy * b.x) / denominator;
        double dv = (a.x * dy - a.y * dx) / denominator;
        int run = path_run(u, du, path_run(v, dv, n - i));
        run = path_run(fabs(1 - r), r < 1 ? -du - dv : du + dv, run);
        if (r > 1) {
            memset(coverage + i, 0, run);
            memset(colors + i, 0, run * sizeof *colors);
        } else {
            const int64_t one = INT64_C(1) << 48;
            int64_t position = llround(r * one);
            int64_t step = run > 1 ? llround((du + dv) * one) : 0;
            for (int j = 0; j < run; ++j, position += step) {
                float t = (uint32_t)(position >> 16) * (1.0f / 4294967296.0f);
                colors[i + j] = g->lut[(int)((1 - t) * (GP_LUT - 1) + 0.5f)];
            }
        }
        i += run;
    }
}
static void brush_span(void* user, int y, int x, int len, const unsigned char* cov) {
    gp_paint* p = user;
    const gp_brush* b = p->brush;
    gp_gradient* g = b->data;
    if (b->kind == GP_LINE || b->kind == GP_PATH_GRADIENT) prepare_gradient(b);
    int radial = b->kind == GP_PATH_GRADIENT && g->simple && !(g->focus.x > 0 && g->focus.y > 0);
    gp_point world = gp_transform(&p->inverse, (gp_point){x, y});
    double wx = world.x, wy = world.y;
    double t = b->kind == GP_LINE ? wx * g->dx + wy * g->dy + g->origin : 0;
    double dt = b->kind == GP_LINE ? p->inverse.m[0] * g->dx + p->inverse.m[1] * g->dy : 0;
    const uint64_t one = UINT64_C(1) << 48, mask = one * 2 - 1;
    uint64_t position = 0, step = 0;
    if (b->kind == GP_LINE) {
        position = (uint64_t)llround(fmod(t, 2) * one) & mask;
        step = (uint64_t)llround(fmod(dt, 2) * one) & mask;
    }
    while (len) {
        uint32_t colors[128];
        unsigned char coverage[128];
        int n = len < 128 ? len : 128;
        memcpy(coverage, cov, n);
        if (b->kind == GP_TEXTURE)
            gp_sample_span(b->data, wx, wy, p->inverse.m[0], p->inverse.m[1],
                           p->graphics->smoothing == 1 || p->graphics->smoothing == 3, n, colors);
        else if (radial)
            path_colors(p, wx, wy, n, colors, coverage);
        else {
            for (int i = 0; i < n; ++i) {
                if (b->kind == GP_HATCH)
                    colors[i] = ((uint32_t*)b->data)[(y & 7) * 8 + ((x + i) & 7)];
                else if (b->kind == GP_LINE) {
                    uint64_t fraction = position & (one - 1), period = position;
                    if (fraction > one - 28147498) {
                        fraction = 0;
                        period += one;
                    }
                    if ((g->wrap == 1 || g->wrap == 3) && (period & one)) fraction = one - fraction;
                    colors[i] = g->lut[fixed_index(fraction)];
                    position = (position + step) & mask;
                } else {
                    int inside;
                    colors[i] = path_color(b, (gp_point){wx, wy}, &inside);
                    if (!inside) coverage[i] = 0;
                    wx += p->inverse.m[0];
                    wy += p->inverse.m[1];
                }
            }
        }
        gp_color_span(p->graphics, y, x, n, coverage, colors);
        x += n;
        len -= n;
        cov += n;
        if (b->kind == GP_TEXTURE || radial) {
            wx += p->inverse.m[0] * n;
            wy += p->inverse.m[1] * n;
        }
    }
}

FN(GdiplusStartup) {
    if (!P(0) || !P(1) || *(uint32_t*)P(1) != 1) return GP_INVALID;
    *(uint32_t*)P(0) = 1;
    if (P(2)) memset(P(2), 0, 8);
    return GP_OK;
}
FN(GdiplusShutdown) {
    return 0;
}
FN(GdipAlloc) {
    return GUEST(malloc(A(0)));
}
FN(GdipFree) {
    free(P(0));
    return 0;
}
FN(GdipCreateSolidFill) {
    if (!P(1)) return GP_INVALID;
    gp_brush* b = malloc(sizeof *b);
    if (!b) return GP_OOM;
    *b = (gp_brush){.kind = GP_SOLID, .color = A(0), .span = gp_solid_span};
    *(gp_brush**)P(1) = b;
    return GP_OK;
}
FN(GdipCloneBrush) {
    if (!gp_brush_valid(P(0)) || !P(1)) return GP_INVALID;
    gp_brush* b = malloc(sizeof *b);
    if (!b) return GP_OOM;
    int status = gp_brush_clone(b, P(0));
    if (status) {
        free(b);
        return status;
    }
    *(gp_brush**)P(1) = b;
    return GP_OK;
}
FN(GdipDeleteBrush) {
    if (!gp_brush_valid(P(0))) return GP_INVALID;
    gp_brush_release(P(0));
    free(P(0));
    return GP_OK;
}
static int texture_new(gp_bitmap* image, unsigned wrap, gp_rect rect, gp_brush** out) {
    if (!gp_is(image, GP_BITMAP) || !out || wrap > 4 || !isfinite(rect.x) || !isfinite(rect.y) || !isfinite(rect.w) ||
        !isfinite(rect.h) || rect.x < 0 || rect.y < 0 || rect.w <= 0 || rect.h <= 0 ||
        (double)rect.x + rect.w > image->width || (double)rect.y + rect.h > image->height)
        return GP_INVALID;
    gp_texture texture = {image, rect, wrap};
    gp_brush brush = {.kind = GP_TEXTURE, .span = brush_span, .data = &texture};
    gp_brush* b = malloc(sizeof *b);
    if (!b) return GP_OOM;
    int status = gp_brush_clone(b, &brush);
    if (status) {
        free(b);
        return status;
    }
    *out = b;
    return GP_OK;
}
FN(GdipCreateTexture) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP)) return GP_INVALID;
    return texture_new(b, A(1), (gp_rect){0, 0, b->width, b->height}, P(2));
}
FN(GdipCreateTexture2) {
    return texture_new(P(0), A(1), (gp_rect){F(2), F(3), F(4), F(5)}, P(6));
}
FN(GdipCreateBitmapFromScan0) {
    int w = A(0), h = A(1), stride = A(2), format = A(3);
    if (!P(5) || w <= 0 || h <= 0 || w > INT_MAX / 4 || (format != GP_RGB && format != GP_ARGB && format != GP_PARGB))
        return GP_INVALID;
    if (P(4) && ((stride & 3) || (int64_t)llabs(stride) < (int64_t)w * 4)) return GP_INVALID;
    if ((size_t)w > SIZE_MAX / 4 / (size_t)h) return GP_OOM;
    gp_bitmap* b = calloc(1, sizeof *b);
    if (!b) return GP_OOM;
    *b = (gp_bitmap){
        .kind = GP_BITMAP,
        .width = w,
        .height = h,
        .stride = P(4) ? stride : w * 4,
        .format = format,
        .owned = !P(4),
        .pixels = P(4),
        .raw_format = {0xaa, 0x3c, 0x6b, 0xb9, 0x28, 0x07, 0xd3, 0x11, 0x9d, 0x7b, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    if (b->owned) {
        b->pixels = calloc((size_t)w * h, 4);
        if (!b->pixels) {
            free(b);
            return GP_OOM;
        }
    }
    *(gp_bitmap**)P(5) = b;
    return GP_OK;
}
FN(GdipDisposeImage) {
    if (!gp_is(P(0), GP_BITMAP)) return GP_INVALID;
    gp_bitmap_free(P(0));
    return GP_OK;
}
FN(GdipGetImageGraphicsContext) {
    if (!gp_is(P(0), GP_BITMAP) || !P(1)) return GP_INVALID;
    gp_graphics* g = calloc(1, sizeof *g);
    if (!g) return GP_OOM;
    g->kind = GP_GRAPHICS;
    g->image = P(0);
    g->world = gp_identity();
    g->base = gp_identity();
    *(gp_graphics**)P(1) = g;
    return GP_OK;
}
FN(GdipDeleteGraphics) {
    if (!gp_is(P(0), GP_GRAPHICS)) return GP_INVALID;
    gp_graphics* g = P(0);
    gp_graphics_state_free(g);
    gp_raster_free(&g->raster);
    gp_stroke_free(&g->stroke);
    free(g->flat.v);
    free(g);
    return GP_OK;
}
FN(GdipSetWorldTransform) {
    if (!gp_is(P(0), GP_GRAPHICS) || !gp_is(P(1), GP_MATRIX)) return GP_INVALID;
    ((gp_graphics*)P(0))->world = *(gp_matrix*)P(1);
    return GP_OK;
}
FN(GdipResetWorldTransform) {
    if (!gp_is(P(0), GP_GRAPHICS)) return GP_INVALID;
    ((gp_graphics*)P(0))->world = gp_identity();
    return GP_OK;
}
FN(GdipMultiplyWorldTransform) {
    if (!gp_is(P(0), GP_GRAPHICS) || !gp_is(P(1), GP_MATRIX) || A(2) > 1) return GP_INVALID;
    gp_multiply(&((gp_graphics*)P(0))->world, P(1), A(2));
    return GP_OK;
}
FN(GdipSetSmoothingMode) {
    if (!gp_is(P(0), GP_GRAPHICS) || A(1) > 5) return GP_INVALID;
    ((gp_graphics*)P(0))->smoothing = A(1);
    return GP_OK;
}
FN(GdipSetCompositingMode) {
    if (!gp_is(P(0), GP_GRAPHICS) || A(1) > 1) return GP_INVALID;
    ((gp_graphics*)P(0))->compositing = A(1);
    return GP_OK;
}
static int render_path(gp_graphics* g, const gp_brush* b) {
    gp_paint paint = {.graphics = g, .brush = b, .inverse = gp_graphics_matrix(g)};
    if (b->kind == GP_LINE || b->kind == GP_PATH_GRADIENT || b->kind == GP_TEXTURE) {
        int status = gp_inverse(&paint.inverse);
        if (status) return status;
    }
    return gp_rasterize(&g->raster, &g->flat, g->smoothing == 2 || g->smoothing >= 4, 0, 0, g->image->width,
                        g->image->height, gp_clip_span, &paint);
}
int gp_render_path(gp_graphics* g, const gp_path* path, const gp_brush* brush, int smoothing) {
    gp_matrix matrix = gp_graphics_matrix(g);
    int status = gp_flatten(path, &matrix, &g->flat);
    if (status) return status;
    int saved = g->smoothing;
    g->smoothing = smoothing;
    status = render_path(g, brush);
    g->smoothing = saved;
    return status;
}
FN(GdipDrawPath) {
    gp_graphics* g = P(0);
    gp_pen* pen = P(1);
    gp_path* p = P(2);
    if (!gp_is(g, GP_GRAPHICS) || !gp_is(pen, GP_PEN) || !gp_is(p, GP_PATH)) return GP_INVALID;
    gp_matrix matrix = gp_graphics_matrix(g);
    int status = gp_widen(p, pen, &matrix, &g->flat, &g->stroke);
    return status ? status : render_path(g, &pen->brush);
}
FN(GdipFillPath) {
    gp_graphics* g = P(0);
    gp_brush* b = P(1);
    gp_path* p = P(2);
    if (!gp_is(g, GP_GRAPHICS) || !gp_brush_valid(b) || !gp_is(p, GP_PATH)) return GP_INVALID;
    gp_matrix matrix = gp_graphics_matrix(g);
    int status = gp_flatten(p, &matrix, &g->flat);
    if (status) return status;
    return render_path(g, b);
}
FN(GdipGraphicsClear) {
    gp_graphics* g = P(0);
    if (!gp_is(g, GP_GRAPHICS)) return GP_INVALID;
    int status = gp_reserve((void**)&g->raster.coverage, &g->raster.width, g->image->width, 1);
    if (status) return status;
    memset(g->raster.coverage, 255, g->image->width);
    int old = g->compositing;
    g->compositing = 1;
    gp_brush brush = {.kind = GP_SOLID, .color = A(1), .span = gp_solid_span};
    gp_paint paint = {.graphics = g, .brush = &brush};
    for (int y = 0; y < g->image->height; ++y)
        gp_clip_span(&paint, y, 0, g->image->width, g->raster.coverage);
    g->compositing = old;
    return GP_OK;
}
FN(GdipBitmapGetPixel) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP) || !P(3) || A(1) >= (unsigned)b->width || A(2) >= (unsigned)b->height) return GP_INVALID;
    *(uint32_t*)P(3) = gp_bitmap_pixel(b, A(1), A(2));
    return GP_OK;
}
static int image_info(uint32_t* args, int field) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP) || !P(1)) return GP_INVALID;
    uint32_t value = 0;
    switch (field) {
    case 0:
        value = b->width;
        break;
    case 1:
        value = b->height;
        break;
    case 2:
        value = b->format;
        break;
    case 3:
        value = 1;
        break;
    case 4:
        value = (b->format == GP_RGB ? 0 : 2);
        break;
    case 5: {
        float dpi = 96;
        memcpy(P(1), &dpi, 4);
        return GP_OK;
    }
    }
    *(uint32_t*)P(1) = value;
    return GP_OK;
}
FN(GdipGetImageWidth) {
    return image_info(args, 0);
}
FN(GdipGetImageHeight) {
    return image_info(args, 1);
}
FN(GdipGetImagePixelFormat) {
    return image_info(args, 2);
}
FN(GdipGetImageType) {
    return image_info(args, 3);
}
FN(GdipGetImageFlags) {
    return image_info(args, 4);
}
FN(GdipGetImageHorizontalResolution) {
    return image_info(args, 5);
}
FN(GdipGetImageVerticalResolution) {
    return image_info(args, 5);
}
FN(GdipGetImageBounds) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP) || !P(1) || !P(2)) return GP_INVALID;
    *(gp_rect*)P(1) = (gp_rect){0, 0, b->width, b->height};
    *(int*)P(2) = 2;
    return GP_OK;
}
static int draw_image(gp_graphics* g, gp_bitmap* image, const gp_point* points, gp_rect src) {
    if (!gp_is(g, GP_GRAPHICS) || !gp_is(image, GP_BITMAP) || !points || !gp_finite(points[0]) ||
        !gp_finite(points[1]) || !gp_finite(points[2]) || !isfinite(src.x) || !isfinite(src.y) || !isfinite(src.w) ||
        !isfinite(src.h) || !src.w || !src.h)
        return GP_INVALID;
    gp_matrix map = {GP_MATRIX,
                     {(points[1].x - points[0].x) / src.w, (points[1].y - points[0].y) / src.w,
                      (points[2].x - points[0].x) / src.h, (points[2].y - points[0].y) / src.h, 0, 0}};
    map.m[4] = points[0].x - src.x * map.m[0] - src.y * map.m[2];
    map.m[5] = points[0].y - src.x * map.m[1] - src.y * map.m[3];
    gp_matrix matrix = gp_graphics_matrix(g);
    gp_multiply(&map, &matrix, 1);
    int status = gp_inverse(&map);
    if (status) return status;
    gp_vertex vertices[] = {{points[0], 0},
                            {points[1], 1},
                            {{points[1].x + points[2].x - points[0].x, points[1].y + points[2].y - points[0].y}, 1},
                            {points[2], 0x81}};
    gp_path path = {.kind = GP_PATH, .v = vertices, .n = 4, .fill = 1};
    status = gp_flatten(&path, &matrix, &g->flat);
    if (status) return status;
    gp_bitmap* copy = NULL;
    if (image == g->image || image->pixels == g->image->pixels) {
        copy = gp_bitmap_copy(image);
        if (!copy) return GP_OOM;
        image = copy;
    }
    gp_texture texture = {image, {0, 0, image->width, image->height}, 4};
    gp_brush brush = {.kind = GP_TEXTURE, .span = brush_span, .data = &texture};
    gp_paint paint = {.graphics = g, .brush = &brush, .inverse = map};
    status = gp_rasterize(&g->raster, &g->flat, g->smoothing == 2 || g->smoothing >= 4, 0, 0, g->image->width,
                          g->image->height, gp_clip_span, &paint);
    gp_bitmap_free(copy);
    return status;
}
FN(GdipDrawImageRect) {
    gp_bitmap* image = P(1);
    if (!gp_is(P(0), GP_GRAPHICS) || !gp_is(image, GP_BITMAP)) return GP_INVALID;
    if (!isfinite(F(2)) || !isfinite(F(3)) || !isfinite(F(4)) || !isfinite(F(5))) return GP_INVALID;
    if (!F(4) || !F(5)) return GP_OK;
    gp_point points[] = {{F(2), F(3)}, {F(2) + F(4), F(3)}, {F(2), F(3) + F(5)}};
    return draw_image(P(0), image, points, (gp_rect){0, 0, image->width, image->height});
}
FN(GdipDrawImagePointsRect) {
    if (!gp_is(P(0), GP_GRAPHICS) || !gp_is(P(1), GP_BITMAP) || !P(2) || A(3) != 3 || !A(8) || A(8) > 6)
        return GP_INVALID;
    if (A(8) != 2 || P(9)) return GP_NOT_IMPLEMENTED;
    return draw_image(P(0), P(1), P(2), (gp_rect){F(4), F(5), F(6), F(7)});
}

xp_win_api gp_paint_api[] = {API(GdiplusStartup, 3),
                             API(GdiplusShutdown, 1),
                             API(GdipAlloc, 1),
                             API(GdipFree, 1),
                             API(GdipCreateSolidFill, 2),
                             API(GdipCreateHatchBrush, 4),
                             API(GdipCreateLineBrush, 6),
                             API(GdipCreateLineBrushFromRect, 6),
                             API(GdipCreateLineBrushFromRectWithAngle, 7),
                             API(GdipSetLineBlend, 4),
                             API(GdipSetLineLinearBlend, 3),
                             API(GdipSetLineSigmaBlend, 3),
                             API(GdipSetLinePresetBlend, 4),
                             API(GdipSetLineGammaCorrection, 2),
                             API(GdipSetLineWrapMode, 2),
                             API(GdipCreatePathGradient, 4),
                             API(GdipGetPathGradientPointCount, 2),
                             API(GdipSetPathGradientBlend, 4),
                             API(GdipSetPathGradientLinearBlend, 3),
                             API(GdipSetPathGradientSigmaBlend, 3),
                             API(GdipSetPathGradientPresetBlend, 4),
                             API(GdipSetPathGradientGammaCorrection, 2),
                             API(GdipSetPathGradientCenterColor, 2),
                             API(GdipSetPathGradientCenterPoint, 2),
                             API(GdipSetPathGradientFocusScales, 3),
                             API(GdipSetPathGradientSurroundColorsWithCount, 3),
                             API(GdipCloneBrush, 2),
                             API(GdipDeleteBrush, 1),
                             API(GdipCreateTexture, 3),
                             API(GdipCreateTexture2, 7),
                             API(GdipCreateBitmapFromScan0, 6),
                             API(GdipDisposeImage, 1),
                             API(GdipGetImageGraphicsContext, 2),
                             API(GdipDeleteGraphics, 1),
                             API(GdipSetWorldTransform, 2),
                             API(GdipResetWorldTransform, 1),
                             API(GdipMultiplyWorldTransform, 3),
                             API(GdipSetSmoothingMode, 2),
                             API(GdipSetCompositingMode, 2),
                             API(GdipFillPath, 3),
                             API(GdipDrawPath, 3),
                             API(GdipDrawImageRect, 6),
                             API(GdipDrawImagePointsRect, 12),
                             API(GdipGraphicsClear, 2),
                             API(GdipBitmapGetPixel, 4),
                             API(GdipGetImageWidth, 2),
                             API(GdipGetImageHeight, 2),
                             API(GdipGetImagePixelFormat, 2),
                             API(GdipGetImageType, 2),
                             API(GdipGetImageFlags, 2),
                             API(GdipGetImageHorizontalResolution, 2),
                             API(GdipGetImageVerticalResolution, 2),
                             API(GdipGetImageBounds, 3),
                             END};
