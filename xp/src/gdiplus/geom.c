#include "gp.h"

int gp_reserve(void** data, size_t* cap, size_t count, size_t size) {
    if (count <= *cap) return GP_OK;
    if (count > SIZE_MAX / size) return GP_OOM;
    size_t n = *cap ? *cap : 32;
    while (n < count) {
        if (n > SIZE_MAX / 2 / size) {
            n = count;
            break;
        }
        n *= 2;
    }
    void* p = realloc(*data, n * size);
    if (!p) return GP_OOM;
    *data = p;
    *cap = n;
    return GP_OK;
}

gp_point gp_transform(const gp_matrix* m, gp_point p) {
    return (gp_point){p.x * m->m[0] + p.y * m->m[2] + m->m[4], p.x * m->m[1] + p.y * m->m[3] + m->m[5]};
}
void gp_multiply(gp_matrix* a, const gp_matrix* b, int order) {
    gp_matrix l = order ? *a : *b, r = order ? *b : *a;
    *a = (gp_matrix){GP_MATRIX,
                     {l.m[0] * r.m[0] + l.m[1] * r.m[2], l.m[0] * r.m[1] + l.m[1] * r.m[3],
                      l.m[2] * r.m[0] + l.m[3] * r.m[2], l.m[2] * r.m[1] + l.m[3] * r.m[3],
                      l.m[4] * r.m[0] + l.m[5] * r.m[2] + r.m[4], l.m[4] * r.m[1] + l.m[5] * r.m[3] + r.m[5]}};
}
int gp_inverse(gp_matrix* m) {
    const float* a = m->m;
    double d = (double)a[0] * a[3] - (double)a[1] * a[2];
    if (!isfinite(d) || d == 0) return GP_INVALID;
    gp_matrix r = {GP_MATRIX, {a[3] / d, -a[1] / d, -a[2] / d, a[0] / d, 0, 0}};
    r.m[4] = -a[4] * r.m[0] - a[5] * r.m[2];
    r.m[5] = -a[4] * r.m[1] - a[5] * r.m[3];
    for (int i = 0; i < 6; ++i)
        if (!isfinite(r.m[i])) return GP_INVALID;
    *m = r;
    return GP_OK;
}
static int matrix_values(const float* m) {
    for (int i = 0; i < 6; ++i)
        if (!isfinite(m[i])) return 0;
    return 1;
}
static int matrix_new(const gp_matrix* m, gp_matrix** out) {
    if (!out || !matrix_values(m->m)) return GP_INVALID;
    *out = malloc(sizeof **out);
    if (!*out) return GP_OOM;
    **out = *m;
    return GP_OK;
}
FN(GdipCreateMatrix) {
    gp_matrix m = gp_identity();
    return matrix_new(&m, P(0));
}
FN(GdipCreateMatrix2) {
    gp_matrix m = {GP_MATRIX, {F(0), F(1), F(2), F(3), F(4), F(5)}};
    return matrix_new(&m, P(6));
}
FN(GdipCreateMatrix3) {
    const gp_rect* r = P(0);
    const gp_point* p = P(1);
    if (!r || !p || !r->w || !r->h) return GP_INVALID;
    gp_matrix m = {
        GP_MATRIX,
        {(p[1].x - p[0].x) / r->w, (p[1].y - p[0].y) / r->w, (p[2].x - p[0].x) / r->h, (p[2].y - p[0].y) / r->h, 0, 0}};
    m.m[4] = p[0].x - r->x * m.m[0] - r->y * m.m[2];
    m.m[5] = p[0].y - r->x * m.m[1] - r->y * m.m[3];
    return matrix_new(&m, P(2));
}
FN(GdipDeleteMatrix) {
    if (!gp_is(P(0), GP_MATRIX)) return GP_INVALID;
    free(P(0));
    return GP_OK;
}
FN(GdipGetMatrixElements) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1)) return GP_INVALID;
    memcpy(P(1), ((gp_matrix*)P(0))->m, 24);
    return GP_OK;
}
FN(GdipSetMatrixElements) {
    gp_matrix m = {GP_MATRIX, {F(1), F(2), F(3), F(4), F(5), F(6)}};
    if (!gp_is(P(0), GP_MATRIX) || !matrix_values(m.m)) return GP_INVALID;
    *(gp_matrix*)P(0) = m;
    return GP_OK;
}
FN(GdipMultiplyMatrix) {
    if (!gp_is(P(0), GP_MATRIX) || !gp_is(P(1), GP_MATRIX) || A(2) > 1) return GP_INVALID;
    gp_multiply(P(0), P(1), A(2));
    return GP_OK;
}
FN(GdipInvertMatrix) {
    return gp_is(P(0), GP_MATRIX) ? gp_inverse(P(0)) : GP_INVALID;
}
FN(GdipIsMatrixInvertible) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1)) return GP_INVALID;
    gp_matrix m = *(gp_matrix*)P(0);
    *(int*)P(1) = gp_inverse(&m) == GP_OK;
    return GP_OK;
}
FN(GdipIsMatrixEqual) {
    if (!gp_is(P(0), GP_MATRIX) || !gp_is(P(1), GP_MATRIX) || !P(2)) return GP_INVALID;
    const float* a = ((gp_matrix*)P(0))->m;
    const float* b = ((gp_matrix*)P(1))->m;
    int equal = 1;
    for (int i = 0; i < 6; ++i)
        if (a[i] != b[i]) equal = 0;
    *(int*)P(2) = equal;
    return GP_OK;
}
FN(GdipIsMatrixIdentity) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1)) return GP_INVALID;
    gp_matrix m = gp_identity();
    const float* a = ((gp_matrix*)P(0))->m;
    int equal = 1;
    for (int i = 0; i < 6; ++i)
        if (a[i] != m.m[i]) equal = 0;
    *(int*)P(1) = equal;
    return GP_OK;
}
static int matrix_apply(uint32_t* args, gp_matrix m, int order) {
    if (!gp_is(P(0), GP_MATRIX) || order < 0 || order > 1 || !matrix_values(m.m)) return GP_INVALID;
    gp_multiply(P(0), &m, order);
    return GP_OK;
}
FN(GdipTranslateMatrix) {
    gp_matrix m = gp_identity();
    m.m[4] = F(1);
    m.m[5] = F(2);
    return matrix_apply(args, m, A(3));
}
FN(GdipScaleMatrix) {
    gp_matrix m = gp_identity();
    m.m[0] = F(1);
    m.m[3] = F(2);
    return matrix_apply(args, m, A(3));
}
FN(GdipShearMatrix) {
    gp_matrix m = gp_identity();
    m.m[2] = F(1);
    m.m[1] = F(2);
    return matrix_apply(args, m, A(3));
}
FN(GdipRotateMatrix) {
    float a = F(1) * (3.14159265358979323846 / 180);
    gp_matrix m = {GP_MATRIX, {cosf(a), sinf(a), -sinf(a), cosf(a), 0, 0}};
    return matrix_apply(args, m, A(2));
}
FN(GdipTransformMatrixPoints) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1) || (int)A(2) <= 0) return GP_INVALID;
    gp_point* p = P(1);
    for (unsigned i = 0; i < A(2); ++i)
        p[i] = gp_transform(P(0), p[i]);
    return GP_OK;
}

static int path_room(gp_path* p, size_t n) {
    return gp_reserve((void**)&p->v, &p->cap, p->n + n, sizeof *p->v);
}
static void vertex(gp_path* p, gp_point v, int type) {
    p->v[p->n++] = (gp_vertex){v, type};
}
static void begin(gp_path* p, gp_point v) {
    if (!p->n || p->start || (p->v[p->n - 1].type & 128))
        vertex(p, v, 0);
    else if (p->v[p->n - 1].p.x != v.x || p->v[p->n - 1].p.y != v.y)
        vertex(p, v, 1);
    p->start = 0;
}
static void close_path(gp_path* p) {
    if (p->n) p->v[p->n - 1].type |= 128;
    p->start = 1;
}
static int points_valid(const gp_point* p, int n) {
    if (!p || n <= 0) return 0;
    for (int i = 0; i < n; ++i)
        if (!gp_finite(p[i])) return 0;
    return 1;
}
static int add_points(gp_path* p, const gp_point* v, int n, int cubic, int closed) {
    if (!gp_is(p, GP_PATH) || !points_valid(v, n) || n < 2 || (cubic && (n < 4 || (n - 1) % 3))) return GP_INVALID;
    int status = path_room(p, n);
    if (status) return status;
    if (closed) p->start = 1;
    begin(p, v[0]);
    for (int i = 1; i < n; ++i)
        vertex(p, v[i], cubic ? 3 : 1);
    if (closed) close_path(p);
    return GP_OK;
}
FN(GdipCreatePath) {
    if (!P(1) || A(0) > 1) return GP_INVALID;
    gp_path* p = calloc(1, sizeof *p);
    if (!p) return GP_OOM;
    p->kind = GP_PATH;
    p->fill = A(0);
    *(gp_path**)P(1) = p;
    return GP_OK;
}
FN(GdipDeletePath) {
    if (!gp_is(P(0), GP_PATH)) return GP_INVALID;
    gp_path* p = P(0);
    free(p->v);
    free(p);
    return GP_OK;
}
FN(GdipStartPathFigure) {
    if (!gp_is(P(0), GP_PATH)) return GP_INVALID;
    ((gp_path*)P(0))->start = 1;
    return GP_OK;
}
FN(GdipClosePathFigure) {
    if (!gp_is(P(0), GP_PATH)) return GP_INVALID;
    close_path(P(0));
    return GP_OK;
}
FN(GdipAddPathLine) {
    gp_point v[] = {{F(1), F(2)}, {F(3), F(4)}};
    return add_points(P(0), v, 2, 0, 0);
}
FN(GdipAddPathLine2) {
    return add_points(P(0), P(1), A(2), 0, 0);
}
FN(GdipAddPathBezier) {
    gp_point v[] = {{F(1), F(2)}, {F(3), F(4)}, {F(5), F(6)}, {F(7), F(8)}};
    return add_points(P(0), v, 4, 1, 0);
}
FN(GdipAddPathBeziers) {
    return add_points(P(0), P(1), A(2), 1, 0);
}
FN(GdipAddPathPolygon) {
    if ((int)A(2) < 3) return GP_INVALID;
    return add_points(P(0), P(1), A(2), 0, 1);
}
static int rectangle(gp_path* p, gp_rect r) {
    gp_point v[] = {{r.x, r.y}, {r.x + r.w, r.y}, {r.x + r.w, r.y + r.h}, {r.x, r.y + r.h}};
    return add_points(p, v, 4, 0, 1);
}
FN(GdipAddPathRectangle) {
    return rectangle(P(0), (gp_rect){F(1), F(2), F(3), F(4)});
}
FN(GdipAddPathRectangles) {
    gp_path* p = P(0);
    const gp_rect* r = P(1);
    if (!gp_is(p, GP_PATH) || !r || (int)A(2) <= 0) return GP_INVALID;
    for (unsigned i = 0; i < A(2); ++i) {
        if (!isfinite(r[i].x) || !isfinite(r[i].y) || !isfinite(r[i].w) || !isfinite(r[i].h)) return GP_INVALID;
    }
    int status = path_room(p, (size_t)A(2) * 4);
    if (status) return status;
    for (unsigned i = 0; i < A(2); ++i)
        rectangle(p, r[i]);
    return GP_OK;
}
static int arc(gp_path* p, gp_rect r, float start, float sweep, int pie) {
    if (!gp_is(p, GP_PATH) || !isfinite(start) || !isfinite(sweep) || !isfinite(r.x) || !isfinite(r.y) ||
        !isfinite(r.w) || !isfinite(r.h) || r.w <= 0 || r.h <= 0)
        return GP_INVALID;
    sweep = fmaxf(-360, fminf(360, sweep));
    int count = (int)ceilf(fabsf(sweep) / 90);
    if (!count) return GP_OK;
    int status = path_room(p, 3 * count + 2);
    if (status) return status;
    double a = fmod(start, 360) * 3.14159265358979323846 / 180, da = sweep * 3.14159265358979323846 / 180 / count;
    double cx = r.x + r.w / 2, cy = r.y + r.h / 2, rx = r.w / 2, ry = r.h / 2;
    if (pie) {
        p->start = 1;
        begin(p, (gp_point){cx, cy});
    }
    begin(p, (gp_point){cx + rx * cos(a), cy + ry * sin(a)});
    for (int i = 0; i < count; ++i) {
        double b = a + da, k = 4.0 / 3 * tan(da / 4);
        vertex(p, (gp_point){cx + rx * (cos(a) - k * sin(a)), cy + ry * (sin(a) + k * cos(a))}, 3);
        vertex(p, (gp_point){cx + rx * (cos(b) + k * sin(b)), cy + ry * (sin(b) - k * cos(b))}, 3);
        vertex(p, (gp_point){cx + rx * cos(b), cy + ry * sin(b)}, 3);
        a = b;
    }
    if (pie) close_path(p);
    return GP_OK;
}
FN(GdipAddPathArc) {
    return arc(P(0), (gp_rect){F(1), F(2), F(3), F(4)}, F(5), F(6), 0);
}
FN(GdipAddPathPie) {
    return arc(P(0), (gp_rect){F(1), F(2), F(3), F(4)}, F(5), F(6), 1);
}
FN(GdipAddPathEllipse) {
    if (!gp_is(P(0), GP_PATH)) return GP_INVALID;
    gp_path* p = P(0);
    int old = p->start;
    p->start = 1;
    int status = arc(p, (gp_rect){F(1), F(2), F(3), F(4)}, 0, 360, 0);
    if (!status)
        close_path(p);
    else
        p->start = old;
    return status;
}
static int curve(gp_path* p, const gp_point* v, int n, int offset, int segments, float tension, int closed) {
    if (!gp_is(p, GP_PATH) || !points_valid(v, n) || n < (closed ? 3 : 2) || !isfinite(tension) || offset < 0 ||
        segments < 1 || offset >= n - 1 || (!closed && segments > n - 1 - offset))
        return GP_INVALID;
    int status = path_room(p, (size_t)segments * 3 + 1);
    if (status) return status;
    if (closed) p->start = 1;
    begin(p, v[offset]);
    for (int k = offset; k < offset + segments; ++k) {
        int i = k % n, j = (k + 1) % n;
        gp_point prev = v[i ? i - 1 : closed ? n - 1 : 0], next = v[j + 1 < n ? j + 1 : closed ? 0 : n - 1];
        gp_point a = {v[i].x + (v[j].x - prev.x) * tension / 3, v[i].y + (v[j].y - prev.y) * tension / 3};
        gp_point b = {v[j].x - (next.x - v[i].x) * tension / 3, v[j].y - (next.y - v[i].y) * tension / 3};
        vertex(p, a, 3);
        vertex(p, b, 3);
        vertex(p, v[j], 3);
    }
    if (closed) close_path(p);
    return GP_OK;
}
FN(GdipAddPathCurve) {
    return curve(P(0), P(1), A(2), 0, (int)A(2) - 1, 0.5f, 0);
}
FN(GdipAddPathCurve2) {
    return curve(P(0), P(1), A(2), 0, (int)A(2) - 1, F(3), 0);
}
FN(GdipAddPathCurve3) {
    return curve(P(0), P(1), A(2), A(3), A(4), F(5), 0);
}
FN(GdipAddPathClosedCurve) {
    return curve(P(0), P(1), A(2), 0, A(2), 0.5f, 1);
}
FN(GdipAddPathClosedCurve2) {
    return curve(P(0), P(1), A(2), 0, A(2), F(3), 1);
}
FN(GdipAddPathPath) {
    gp_path* p = P(0);
    const gp_path* q = P(1);
    if (!gp_is(p, GP_PATH) || !gp_is(q, GP_PATH)) return GP_INVALID;
    size_t n = q->n;
    if (!n) return GP_OK;
    int status = path_room(p, n);
    if (status) return status;
    size_t at = p->n;
    memmove(p->v + at, q->v, n * sizeof *q->v);
    if (A(2) && at && !p->start && !(p->v[at - 1].type & 128)) p->v[at].type = (p->v[at].type & 128) | 1;
    p->n += n;
    p->start = (p->v[p->n - 1].type & 128) != 0;
    return GP_OK;
}

static gp_point midpoint(gp_point a, gp_point b) {
    return (gp_point){(a.x + b.x) / 2, (a.y + b.y) / 2};
}
static int flatten_cubic(gp_path* p, gp_point a, gp_point b, gp_point c, gp_point d, int depth) {
    double dx = d.x - a.x, dy = d.y - a.y, length = dx * dx + dy * dy;
    double e1 = fabs((b.x - a.x) * dy - (b.y - a.y) * dx), e2 = fabs((c.x - a.x) * dy - (c.y - a.y) * dx);
    double excess =
        hypot(b.x - a.x, b.y - a.y) + hypot(c.x - b.x, c.y - b.y) + hypot(d.x - c.x, d.y - c.y) - sqrt(length);
    if (depth == 20 || (fmax(e1, e2) * fmax(e1, e2) <= 0.0625 * length && excess <= 0.25)) {
        int status = path_room(p, 1);
        if (status) return status;
        vertex(p, d, 1);
        return GP_OK;
    }
    gp_point ab = midpoint(a, b), bc = midpoint(b, c), cd = midpoint(c, d), abc = midpoint(ab, bc),
             bcd = midpoint(bc, cd), m = midpoint(abc, bcd);
    int status = flatten_cubic(p, a, ab, abc, m, depth + 1);
    return status ? status : flatten_cubic(p, m, bcd, cd, d, depth + 1);
}
int gp_flatten(const gp_path* p, const gp_matrix* matrix, gp_path* flat) {
    flat->n = 0;
    flat->fill = p->fill;
    gp_point last = {0, 0};
    for (size_t i = 0; i < p->n; ++i) {
        gp_point v = gp_transform(matrix, p->v[i].p);
        int type = p->v[i].type;
        if (!gp_finite(v) || fabsf(v.x) > 8000000 || fabsf(v.y) > 8000000) return GP_INVALID;
        int status;
        if ((type & 7) == 3) {
            if (i + 2 >= p->n) return GP_INVALID;
            gp_point c = gp_transform(matrix, p->v[i + 1].p), d = gp_transform(matrix, p->v[i + 2].p);
            if (!gp_finite(c) || !gp_finite(d) || fabsf(c.x) > 8000000 || fabsf(c.y) > 8000000 ||
                fabsf(d.x) > 8000000 || fabsf(d.y) > 8000000)
                return GP_INVALID;
            status = flatten_cubic(flat, last, v, c, d, 0);
            i += 2;
            type = p->v[i].type;
            last = d;
        } else {
            status = path_room(flat, 1);
            if (!status) vertex(flat, v, type & 7);
            last = v;
        }
        if (status) return status;
        if (type & 128) flat->v[flat->n - 1].type |= 128;
    }
    return GP_OK;
}
static double cubic_value(double a, double b, double c, double d, double t) {
    double u = 1 - t;
    return u * u * u * a + 3 * u * u * t * b + 3 * u * t * t * c + t * t * t * d;
}
static void cubic_bounds(double a, double b, double c, double d, double* lo, double* hi) {
    double qa = -a + 3 * b - 3 * c + d, qb = 2 * (a - 2 * b + c), qc = b - a;
    double roots[2];
    int n = 0;
    if (fabs(qa) < 1e-20) {
        if (qb) roots[n++] = -qc / qb;
    } else {
        double disc = qb * qb - 4 * qa * qc;
        if (disc >= 0) {
            roots[n++] = (-qb + sqrt(disc)) / (2 * qa);
            roots[n++] = (-qb - sqrt(disc)) / (2 * qa);
        }
    }
    *lo = fmin(*lo, d);
    *hi = fmax(*hi, d);
    for (int i = 0; i < n; ++i)
        if (roots[i] > 0 && roots[i] < 1) {
            double v = cubic_value(a, b, c, d, roots[i]);
            *lo = fmin(*lo, v);
            *hi = fmax(*hi, v);
        }
}
FN(GdipGetPathWorldBounds) {
    gp_path* p = P(0);
    gp_rect* out = P(1);
    gp_matrix identity = gp_identity();
    if (!gp_is(p, GP_PATH) || !out || (P(2) && !gp_is(P(2), GP_MATRIX)) || (P(3) && !gp_is(P(3), GP_PEN)))
        return GP_INVALID;
    const gp_matrix* m = P(2) ? P(2) : &identity;
    *out = (gp_rect){0};
    if (!p->n) return GP_OK;
    if (P(3)) {
        gp_path outline = {0};
        gp_stroke scratch = {0};
        int status = gp_widen(p, P(3), m, &outline, &scratch);
        if (!status && outline.n) {
            float x0 = outline.v[0].p.x, x1 = x0, y0 = outline.v[0].p.y, y1 = y0;
            for (size_t i = 1; i < outline.n; ++i) {
                gp_point v = outline.v[i].p;
                x0 = fminf(x0, v.x);
                x1 = fmaxf(x1, v.x);
                y0 = fminf(y0, v.y);
                y1 = fmaxf(y1, v.y);
            }
            *out = (gp_rect){x0, y0, x1 - x0, y1 - y0};
        }
        free(outline.v);
        gp_stroke_free(&scratch);
        return status;
    }
    gp_point last = gp_transform(m, p->v[0].p);
    double x0 = last.x, x1 = last.x, y0 = last.y, y1 = last.y;
    for (size_t i = 1; i < p->n; ++i) {
        gp_point a = gp_transform(m, p->v[i].p);
        if ((p->v[i].type & 7) == 3 && i + 2 < p->n) {
            gp_point b = gp_transform(m, p->v[i + 1].p), c = gp_transform(m, p->v[i + 2].p);
            cubic_bounds(last.x, a.x, b.x, c.x, &x0, &x1);
            cubic_bounds(last.y, a.y, b.y, c.y, &y0, &y1);
            last = c;
            i += 2;
        } else {
            x0 = fmin(x0, a.x);
            x1 = fmax(x1, a.x);
            y0 = fmin(y0, a.y);
            y1 = fmax(y1, a.y);
            last = a;
        }
    }
    *out = (gp_rect){x0, y0, x1 - x0, y1 - y0};
    return GP_OK;
}

#define TRY(call)                                                                                                      \
    do {                                                                                                               \
        int status = (call);                                                                                           \
        if (status) return status;                                                                                     \
    } while (0)

static int pen_new(gp_brush brush, float width, int unit, gp_pen** out) {
    if (!out || !isfinite(width) || width < 0 || unit < 0 || unit > 6) return GP_INVALID;
    gp_pen* p = calloc(1, sizeof *p);
    if (!p) return GP_OOM;
    p->kind = GP_PEN;
    int status = gp_brush_clone(&p->brush, &brush);
    if (status) {
        free(p);
        return status;
    }
    p->width = width;
    p->miter = 10;
    p->unit = unit;
    *out = p;
    return GP_OK;
}
FN(GdipCreatePen1) {
    return pen_new((gp_brush){.kind = GP_SOLID, .color = A(0), .span = gp_solid_span}, F(1), A(2), P(3));
}
FN(GdipCreatePen2) {
    if (!gp_brush_valid(P(0))) return GP_INVALID;
    return pen_new(*(gp_brush*)P(0), F(1), A(2), P(3));
}
static int copy_array(float** dest, const float* src, int n) {
    float* data = n ? malloc((size_t)n * sizeof *data) : NULL;
    if (n && !data) return GP_OOM;
    if (n) memcpy(data, src, (size_t)n * sizeof *data);
    free(*dest);
    *dest = data;
    return GP_OK;
}
FN(GdipClonePen) {
    if (!gp_is(P(0), GP_PEN) || !P(1)) return GP_INVALID;
    gp_pen* src = P(0);
    gp_pen* p = malloc(sizeof *p);
    if (!p) return GP_OOM;
    *p = *src;
    p->dashes = p->compound = NULL;
    memset(&p->brush, 0, sizeof p->brush);
    int status = gp_brush_clone(&p->brush, &src->brush);
    if (!status) status = copy_array(&p->dashes, src->dashes, src->dash_count);
    if (!status) status = copy_array(&p->compound, src->compound, src->compound_count);
    if (status) {
        free(p->dashes);
        gp_brush_release(&p->brush);
        free(p);
        return status;
    }
    *(gp_pen**)P(1) = p;
    return GP_OK;
}
FN(GdipDeletePen) {
    if (!gp_is(P(0), GP_PEN)) return GP_INVALID;
    gp_pen* p = P(0);
    gp_brush_release(&p->brush);
    free(p->dashes);
    free(p->compound);
    free(p);
    return GP_OK;
}
static int cap_valid(unsigned cap) {
    return cap <= 3 || (cap >= 16 && cap <= 20) || cap == 255;
}
FN(GdipSetPenWidth) {
    if (!gp_is(P(0), GP_PEN) || !isfinite(F(1)) || F(1) < 0) return GP_INVALID;
    ((gp_pen*)P(0))->width = F(1);
    return GP_OK;
}
FN(GdipSetPenMiterLimit) {
    if (!gp_is(P(0), GP_PEN) || !isfinite(F(1))) return GP_INVALID;
    ((gp_pen*)P(0))->miter = fmaxf(1, F(1));
    return GP_OK;
}
FN(GdipSetPenDashOffset) {
    if (!gp_is(P(0), GP_PEN) || !isfinite(F(1))) return GP_INVALID;
    ((gp_pen*)P(0))->offset = F(1);
    return GP_OK;
}
FN(GdipSetPenStartCap) {
    if (!gp_is(P(0), GP_PEN) || !cap_valid(A(1))) return GP_INVALID;
    ((gp_pen*)P(0))->start_cap = A(1);
    return GP_OK;
}
FN(GdipSetPenEndCap) {
    if (!gp_is(P(0), GP_PEN) || !cap_valid(A(1))) return GP_INVALID;
    ((gp_pen*)P(0))->end_cap = A(1);
    return GP_OK;
}
FN(GdipSetPenLineJoin) {
    if (!gp_is(P(0), GP_PEN) || A(1) > 3) return GP_INVALID;
    ((gp_pen*)P(0))->join = A(1);
    return GP_OK;
}
FN(GdipSetPenMode) {
    if (!gp_is(P(0), GP_PEN) || A(1) > 1) return GP_INVALID;
    ((gp_pen*)P(0))->inset = A(1);
    return GP_OK;
}
FN(GdipSetPenDashStyle) {
    if (!gp_is(P(0), GP_PEN) || A(1) > 5) return GP_INVALID;
    ((gp_pen*)P(0))->dash_style = A(1);
    return GP_OK;
}
FN(GdipSetPenDashCap197819) {
    if (!gp_is(P(0), GP_PEN) || (A(1) != 0 && A(1) != 2 && A(1) != 3)) return GP_INVALID;
    ((gp_pen*)P(0))->dash_cap = A(1);
    return GP_OK;
}
FN(GdipSetPenDashArray) {
    gp_pen* p = P(0);
    const float* v = P(1);
    int n = A(2);
    if (!gp_is(p, GP_PEN) || !v || n <= 0 || (size_t)n > SIZE_MAX / sizeof *v) return GP_INVALID;
    for (int i = 0; i < n; ++i)
        if (!isfinite(v[i]) || v[i] <= 0) return GP_INVALID;
    TRY(copy_array(&p->dashes, v, n));
    p->dash_count = n;
    p->dash_style = 5;
    return GP_OK;
}
FN(GdipSetPenCompoundArray) {
    gp_pen* p = P(0);
    const float* v = P(1);
    int n = A(2);
    if (!gp_is(p, GP_PEN) || !v || n < 2 || n % 2 || (size_t)n > SIZE_MAX / sizeof *v) return GP_INVALID;
    for (int i = 0; i < n; ++i)
        if (!isfinite(v[i]) || v[i] < 0 || v[i] > 1 || (i && v[i] <= v[i - 1])) return GP_INVALID;
    TRY(copy_array(&p->compound, v, n));
    p->compound_count = n;
    return GP_OK;
}
FN(GdipCreateAdjustableArrowCap) {
    if (!P(3) || !isfinite(F(0)) || !isfinite(F(1)) || F(0) <= 0 || F(1) <= 0) return GP_INVALID;
    gp_arrow* cap = malloc(sizeof *cap);
    if (!cap) return GP_OOM;
    *cap = (gp_arrow){GP_ARROW, F(0), F(1), 0, !!A(2)};
    *(gp_arrow**)P(3) = cap;
    return GP_OK;
}
FN(GdipSetAdjustableArrowCapMiddleInset) {
    if (!gp_is(P(0), GP_ARROW) || !isfinite(F(1))) return GP_INVALID;
    ((gp_arrow*)P(0))->inset = F(1);
    return GP_OK;
}
FN(GdipDeleteCustomLineCap) {
    if (!gp_is(P(0), GP_ARROW)) return GP_INVALID;
    free(P(0));
    return GP_OK;
}
static int custom_cap(gp_pen* pen, const gp_arrow* cap, int start) {
    if (!gp_is(pen, GP_PEN) || !gp_is(cap, GP_ARROW)) return GP_INVALID;
    if (start) {
        pen->start_arrow = *cap;
        pen->start_cap = 255;
    } else {
        pen->end_arrow = *cap;
        pen->end_cap = 255;
    }
    return GP_OK;
}
FN(GdipSetPenCustomStartCap) {
    return custom_cap(P(0), P(1), 1);
}
FN(GdipSetPenCustomEndCap) {
    return custom_cap(P(0), P(1), 0);
}

static gp_point add(gp_point a, gp_point b) {
    return (gp_point){a.x + b.x, a.y + b.y};
}
static gp_point sub(gp_point a, gp_point b) {
    return (gp_point){a.x - b.x, a.y - b.y};
}
static gp_point times(gp_point a, double t) {
    return (gp_point){a.x * t, a.y * t};
}
static double cross(gp_point a, gp_point b) {
    return (double)a.x * b.y - (double)a.y * b.x;
}
static double dot(gp_point a, gp_point b) {
    return (double)a.x * b.x + (double)a.y * b.y;
}
static double length(gp_point a) {
    return hypot(a.x, a.y);
}
static gp_point direction(gp_point a, gp_point b) {
    gp_point d = sub(b, a);
    return times(d, 1 / length(d));
}
static gp_point normal(gp_point d) {
    return (gp_point){-d.y, d.x};
}
static int emit(gp_path* out, gp_point p) {
    if (!gp_finite(p)) return GP_INVALID;
    TRY(path_room(out, 1));
    vertex(out, p, out->n && !out->start ? 1 : 0);
    out->start = 0;
    return GP_OK;
}
static double matrix_scale(const gp_matrix* m) {
    double a = dot((gp_point){m->m[0], m->m[1]}, (gp_point){m->m[0], m->m[1]});
    double b = dot((gp_point){m->m[2], m->m[3]}, (gp_point){m->m[2], m->m[3]});
    double c = m->m[0] * (double)m->m[2] + m->m[1] * (double)m->m[3];
    return sqrt((a + b + hypot(a - b, 2 * c)) / 2);
}
static double pen_width(const gp_pen* p) {
    static const double units[] = {1, 1, 1, 96.0 / 72, 96, 96.0 / 300, 96.0 / 25.4};
    return p->width * units[p->unit];
}
static double segment_width(double width, gp_point dir, const gp_matrix* m) {
    double tangent = hypot(dir.x * m->m[0] + dir.y * m->m[2], dir.x * m->m[1] + dir.y * m->m[3]);
    double scale = tangent ? fabs((double)m->m[0] * m->m[3] - (double)m->m[1] * m->m[2]) / tangent : 0;
    return scale > 0 ? fmax(width, 1 / scale) : width;
}
static int round_join(gp_path* out, gp_point center, gp_point a, gp_point b, double angle, double scale) {
    double radius = fmax(length(a), length(b));
    double step = radius * scale > 0.25 ? 2 * acos(fmax(-1, 1 - 0.25 / (radius * scale))) : 3.141592653589793;
    size_t n = (size_t)fmax(1, ceil(fabs(angle) / fmax(step, 1e-6)));
    TRY(path_room(out, n));
    double start = atan2(a.y, a.x);
    for (size_t i = 1; i <= n; ++i) {
        double t = (double)i / n, r = length(a) * (1 - t) + length(b) * t;
        TRY(emit(out, add(center, (gp_point){r * cos(start + angle * t), r * sin(start + angle * t)})));
    }
    return GP_OK;
}
static int stroke_join(gp_path* out, gp_point p, gp_point before, gp_point after, double d0, double d1,
                       const gp_pen* pen, double scale) {
    gp_point a = add(p, times(normal(before), d0)), b = add(p, times(normal(after), d1));
    double turn = cross(before, after);
    TRY(emit(out, a));
    if (fabs(turn) < 1e-7) {
        if (dot(before, after) < 0 && pen->join == 2)
            return round_join(out, p, sub(a, p), sub(b, p), -3.141592653589793, scale);
        return emit(out, b);
    }
    if (turn * (d0 + d1) >= 0) {
        TRY(emit(out, p));
        return emit(out, b);
    }
    if (pen->join == 2) return round_join(out, p, sub(a, p), sub(b, p), atan2(turn, dot(before, after)), scale);
    gp_point m = add(a, times(before, cross(sub(b, a), after) / turn));
    double limit = fmax(fabs(d0), fabs(d1)) * pen->miter;
    if (pen->join != 1 && length(sub(m, p)) <= limit)
        TRY(emit(out, m));
    else if (pen->join == 3) {
        gp_point bisector = direction(p, m);
        double denom = dot(before, bisector);
        if (fabs(denom) > 1e-12) TRY(emit(out, add(a, times(before, (limit - dot(sub(a, p), bisector)) / denom))));
        denom = dot(after, bisector);
        if (fabs(denom) > 1e-12) TRY(emit(out, add(b, times(after, (limit - dot(sub(b, p), bisector)) / denom))));
    }
    return emit(out, b);
}
static int side(gp_path* out, const gp_vertex* v, size_t n, int closed, double fraction, double width,
                const gp_pen* pen, const gp_matrix* m) {
    out->n = 0;
    out->start = 1;
    for (size_t i = 0; i < n; ++i) {
        gp_point p = v[i].p;
        gp_point before = direction(v[i ? i - 1 : closed ? n - 1 : 0].p, i || closed ? p : v[1].p);
        gp_point after = direction(i + 1 < n || closed ? p : v[n - 2].p, v[i + 1 < n ? i + 1 : closed ? 0 : n - 1].p);
        double d0 = segment_width(width, before, m) * fraction, d1 = segment_width(width, after, m) * fraction;
        if (!closed && !i)
            TRY(emit(out, add(p, times(normal(after), d1))));
        else if (!closed && i == n - 1)
            TRY(emit(out, add(p, times(normal(before), d0))));
        else
            TRY(stroke_join(out, p, before, after, d0, d1, pen, matrix_scale(m)));
    }
    return GP_OK;
}
static int end_cap(gp_path* out, gp_point first, gp_point last, gp_point outward, int cap, double scale) {
    gp_point center = midpoint(first, last), across = times(sub(first, last), 0.5);
    double radius = length(across);
    if (cap == 1) {
        TRY(emit(out, add(first, times(outward, radius))));
        TRY(emit(out, add(last, times(outward, radius))));
    } else if (cap == 2) {
        int n =
            (int)fmax(2, ceil(3.141592653589793 / (radius * scale > 0.25 ? 2 * acos(1 - 0.25 / (radius * scale)) : 1)));
        for (int i = 1; i < n; ++i) {
            double a = i * 3.141592653589793 / n;
            TRY(emit(out, add(center, add(times(across, cos(a)), times(outward, radius * sin(a))))));
        }
    } else if (cap == 3)
        TRY(emit(out, add(center, times(outward, radius))));
    return emit(out, last);
}
static int contour(gp_path* out, const gp_point* v, size_t n) {
    double area = 0;
    for (size_t i = 0; i < n; ++i)
        area += cross(v[i], v[(i + 1) % n]);
    out->start = 1;
    for (size_t i = 0; i < n; ++i)
        TRY(emit(out, v[area > 0 ? n - 1 - i : i]));
    close_path(out);
    return GP_OK;
}
static gp_point cap_point(gp_point p, gp_point dir, double x, double y, double width) {
    return add(p, times(add(times(dir, x), times(normal(dir), y)), width));
}
static int anchor(gp_path* out, gp_point p, gp_point dir, double width, int cap, const gp_arrow* arrow,
                  const gp_pen* pen, double scale, gp_stroke* s) {
    gp_point v[4];
    if (cap == 255 && arrow->kind == GP_ARROW) {
        if (arrow->filled && arrow->inset >= arrow->height) return GP_OK;
        v[0] = cap_point(p, dir, -arrow->height, arrow->width / 2, width);
        v[1] = p;
        v[2] = cap_point(p, dir, -arrow->height, -arrow->width / 2, width);
        v[3] = cap_point(p, dir, -arrow->height + arrow->inset, 0, width);
        if (arrow->filled) return contour(out, v, 4);
        // An unfilled adjustable arrow is an open chevron, independent of middle inset.
        gp_vertex line[3] = {{v[0], 0}, {v[1], 1}, {v[2], 1}};
        gp_pen edge = *pen;
        edge.join = 0;
        gp_matrix identity = gp_identity();
        identity.m[0] = identity.m[3] = scale;
        int status = side(&s->left, line, 3, 0, 0.5, width, &edge, &identity);
        if (!status) status = side(&s->right, line, 3, 0, -0.5, width, &edge, &identity);
        out->start = 1;
        for (size_t i = 0; !status && i < s->left.n; ++i)
            status = emit(out, s->left.v[i].p);
        for (size_t i = s->right.n; !status && i; --i)
            status = emit(out, s->right.v[i - 1].p);
        close_path(out);
        return status;
    }
    if (cap == 18) {
        int n =
            (int)fmax(8, ceil(6.283185307179586 / (width * scale > 0.25 ? 2 * acos(1 - 0.25 / (width * scale)) : 1)));
        out->start = 1;
        for (int i = 0; i < n; ++i) {
            double a = -i * 6.283185307179586 / n;
            TRY(emit(out, cap_point(p, dir, cos(a), sin(a), width)));
        }
        close_path(out);
        return GP_OK;
    }
    if (cap == 17) {
        v[0] = cap_point(p, dir, -0.5, -0.5, width);
        v[1] = cap_point(p, dir, 0.5, -0.5, width);
        v[2] = cap_point(p, dir, 0.5, 0.5, width);
        v[3] = cap_point(p, dir, -0.5, 0.5, width);
    } else if (cap == 19) {
        v[0] = cap_point(p, dir, -1, 0, width);
        v[1] = cap_point(p, dir, 0, 1, width);
        v[2] = cap_point(p, dir, 1, 0, width);
        v[3] = cap_point(p, dir, 0, -1, width);
    } else if (cap == 20) {
        v[0] = p;
        v[1] = cap_point(p, dir, -2, 1, width);
        v[2] = cap_point(p, dir, -2, -1, width);
        return contour(out, v, 3);
    } else
        return GP_OK;
    return contour(out, v, 4);
}
static int stroke_run(gp_path* out, const gp_vertex* v, size_t n, int closed, const gp_pen* pen, const gp_matrix* m,
                      gp_stroke* s, int start_cap, int endcap) {
    if (n < 2) return GP_OK;
    gp_point first = v[0].p, last = v[n - 1].p;
    gp_point start = direction(v[1].p, first), end = direction(v[n - 2].p, last);
    double width = pen_width(pen), area = 0;
    for (size_t i = 0; i < n; ++i)
        area += cross(v[i].p, v[(i + 1) % n].p);
    if (!closed && (start_cap == 255 || endcap == 255 || start_cap == 20 || endcap == 20)) {
        s->run.n = 0;
        TRY(path_room(&s->run, n));
        memcpy(s->run.v, v, n * sizeof *v);
        s->run.n = n;
        size_t begin = 0;
        double trim = start_cap == 20 ? width
                      : start_cap == 255 && pen->start_arrow.filled
                          ? fmax(0, pen->start_arrow.height - pen->start_arrow.inset) * width
                          : 0;
        while (begin + 1 < n && trim > 0) {
            double distance = length(sub(s->run.v[begin + 1].p, s->run.v[begin].p));
            if (trim < distance) {
                s->run.v[begin].p =
                    add(s->run.v[begin].p, times(direction(s->run.v[begin].p, s->run.v[begin + 1].p), trim));
                break;
            }
            trim -= distance;
            ++begin;
        }
        trim = endcap == 20                             ? width
               : endcap == 255 && pen->end_arrow.filled ? fmax(0, pen->end_arrow.height - pen->end_arrow.inset) * width
                                                        : 0;
        while (n > begin + 1 && trim > 0) {
            double distance = length(sub(s->run.v[n - 1].p, s->run.v[n - 2].p));
            if (trim < distance) {
                s->run.v[n - 1].p =
                    add(s->run.v[n - 1].p, times(direction(s->run.v[n - 1].p, s->run.v[n - 2].p), trim));
                break;
            }
            trim -= distance;
            --n;
        }
        v = s->run.v + begin;
        n -= begin;
    }
    int compounds = pen->compound_count && !(closed && pen->inset) ? pen->compound_count : 2;
    for (int k = 0; n > 1 && k < compounds; k += 2) {
        double left = pen->compound_count && !(closed && pen->inset) ? 0.5 - pen->compound[k] : 0.5;
        double right = pen->compound_count && !(closed && pen->inset) ? 0.5 - pen->compound[k + 1] : -0.5;
        if (closed && pen->inset) {
            left = area > 0 ? 1 : 0;
            right = area > 0 ? 0 : -1;
        }
        TRY(side(&s->left, v, n, closed, left, width, pen, m));
        TRY(side(&s->right, v, n, closed, right, width, pen, m));
        out->start = 1;
        for (size_t i = 0; i < s->left.n; ++i)
            TRY(emit(out, s->left.v[i].p));
        if (closed) {
            close_path(out);
            out->start = 1;
        } else
            TRY(end_cap(out, s->left.v[s->left.n - 1].p, s->right.v[s->right.n - 1].p,
                        direction(v[n - 2].p, v[n - 1].p), endcap, matrix_scale(m)));
        for (size_t i = s->right.n; i; --i)
            TRY(emit(out, s->right.v[i - 1].p));
        if (!closed)
            TRY(end_cap(out, s->right.v[0].p, s->left.v[0].p, direction(v[1].p, v[0].p), start_cap, matrix_scale(m)));
        close_path(out);
    }
    if (!closed) {
        TRY(anchor(out, first, start, segment_width(width, start, m), start_cap, &pen->start_arrow, pen,
                   matrix_scale(m), s));
        TRY(anchor(out, last, end, segment_width(width, end, m), endcap, &pen->end_arrow, pen, matrix_scale(m), s));
    }
    return GP_OK;
}
static int dashed(gp_path* out, const gp_vertex* v, size_t n, int closed, const gp_pen* pen, const gp_matrix* m,
                  gp_stroke* s) {
    static const float patterns[][6] = {{0}, {3, 1}, {1, 1}, {3, 1, 1, 1}, {3, 1, 1, 1, 1, 1}};
    static const int counts[] = {0, 2, 2, 4, 6};
    int count = pen->dash_style == 5 ? pen->dash_count : counts[pen->dash_style];
    if (!count) return stroke_run(out, v, n, closed, pen, m, s, pen->start_cap, pen->end_cap);
    const float* pattern = pen->dash_style == 5 ? pen->dashes : patterns[pen->dash_style];
    double width = fmax(pen_width(pen), 1 / fmax(matrix_scale(m), 1e-12)), total = 0;
    int cycle = count % 2 ? count * 2 : count;
    for (int i = 0; i < cycle; ++i)
        total += pattern[i % count] * width;
    double phase = fmod(-pen->offset * width, total);
    if (phase < 0) phase += total;
    int dash = 0;
    while (phase >= pattern[dash % count] * width) {
        phase -= pattern[dash % count] * width;
        ++dash;
    }
    double remaining = pattern[dash % count] * width - phase;
    s->dash.n = 0;
    s->dash.start = 1;
    for (size_t i = 0; i < n - 1 + !!closed; ++i) {
        gp_point a = v[i].p, b = v[(i + 1) % n].p, d = direction(a, b);
        double distance = length(sub(b, a)), at = 0;
        while (at < distance) {
            double take = fmin(remaining, distance - at);
            if (take <= 0 || at + take == at) return GP_INVALID;
            if (!(dash & 1)) {
                if (s->dash.start) TRY(emit(&s->dash, add(a, times(d, at))));
                TRY(emit(&s->dash, add(a, times(d, at + take))));
            }
            at += take;
            remaining -= take;
            if (remaining <= 1e-8 * width) {
                dash = (dash + 1) % cycle;
                remaining = pattern[dash % count] * width;
                s->dash.start = 1;
            }
        }
    }
    size_t skip = 0, first_end = 1, last_start = 0;
    while (first_end < s->dash.n && s->dash.v[first_end].type)
        ++first_end;
    for (size_t i = 1; i < s->dash.n; ++i)
        if (!s->dash.v[i].type) last_start = i;
    if (closed && s->dash.n && length(sub(s->dash.v[0].p, v[0].p)) < 1e-5 &&
        length(sub(s->dash.v[s->dash.n - 1].p, v[0].p)) < 1e-5) {
        if (!last_start) {
            s->dash.v[s->dash.n - 1].type |= 128;
        } else {
            TRY(path_room(&s->dash, first_end - 1));
            for (size_t i = 1; i < first_end; ++i)
                vertex(&s->dash, s->dash.v[i].p, 1);
            skip = first_end;
        }
    }
    for (size_t start = skip; start < s->dash.n;) {
        size_t end = start + 1;
        while (end < s->dash.n && (s->dash.v[end].type & 7))
            ++end;
        int sc =
            !closed && start == 0 && length(sub(s->dash.v[start].p, v[0].p)) < 1e-5 ? pen->start_cap : pen->dash_cap;
        int ec = !closed && end == s->dash.n && length(sub(s->dash.v[end - 1].p, v[n - 1].p)) < 1e-5 ? pen->end_cap
                                                                                                     : pen->dash_cap;
        int loop = !!(s->dash.v[end - 1].type & 128);
        TRY(stroke_run(out, s->dash.v + start, end - start - loop, loop, pen, m, s, sc, ec));
        start = end;
    }
    return GP_OK;
}
int gp_widen(const gp_path* path, const gp_pen* pen, const gp_matrix* m, gp_path* out, gp_stroke* s) {
    double scale = matrix_scale(m);
    if (!isfinite(scale)) return GP_INVALID;
    scale = fmax(scale, 1e-6);
    gp_matrix flatten = gp_identity();
    flatten.m[0] = flatten.m[3] = scale;
    TRY(gp_flatten(path, &flatten, &s->flat));
    for (size_t i = 0; i < s->flat.n; ++i)
        s->flat.v[i].p = times(s->flat.v[i].p, 1 / scale);
    out->n = 0;
    out->fill = 1;
    for (size_t start = 0; start < s->flat.n;) {
        size_t end = start + 1;
        while (end < s->flat.n && (s->flat.v[end].type & 7))
            ++end;
        size_t count = 0;
        int closed = !!(s->flat.v[end - 1].type & 128);
        for (size_t i = start; i < end; ++i) {
            if (!count || length(sub(s->flat.v[i].p, s->flat.v[start + count - 1].p)) > 1e-7)
                s->flat.v[start + count++] = s->flat.v[i];
        }
        if (closed && count > 1 && length(sub(s->flat.v[start].p, s->flat.v[start + count - 1].p)) < 1e-7) --count;
        if (count > 1) TRY(dashed(out, s->flat.v + start, count, closed, pen, m, s));
        start = end;
    }
    for (size_t i = 0; i < out->n; ++i)
        out->v[i].p = gp_transform(m, out->v[i].p);
    return GP_OK;
}
void gp_stroke_free(gp_stroke* s) {
    free(s->flat.v);
    free(s->left.v);
    free(s->right.v);
    free(s->dash.v);
    free(s->run.v);
    memset(s, 0, sizeof *s);
}

xp_win_api gp_geom_api[] = {API(GdipCreatePen1, 4),
                            API(GdipCreatePen2, 4),
                            API(GdipClonePen, 2),
                            API(GdipDeletePen, 1),
                            API(GdipSetPenWidth, 2),
                            API(GdipSetPenStartCap, 2),
                            API(GdipSetPenEndCap, 2),
                            API(GdipSetPenLineJoin, 2),
                            API(GdipSetPenMiterLimit, 2),
                            API(GdipSetPenMode, 2),
                            API(GdipSetPenDashArray, 3),
                            API(GdipSetPenDashStyle, 2),
                            API(GdipSetPenDashOffset, 2),
                            API(GdipSetPenDashCap197819, 2),
                            API(GdipSetPenCompoundArray, 3),
                            API(GdipCreateAdjustableArrowCap, 4),
                            API(GdipSetAdjustableArrowCapMiddleInset, 2),
                            API(GdipDeleteCustomLineCap, 1),
                            API(GdipSetPenCustomStartCap, 2),
                            API(GdipSetPenCustomEndCap, 2),
                            API(GdipCreateMatrix, 1),
                            API(GdipCreateMatrix2, 7),
                            API(GdipCreateMatrix3, 3),
                            API(GdipDeleteMatrix, 1),
                            API(GdipGetMatrixElements, 2),
                            API(GdipSetMatrixElements, 7),
                            API(GdipMultiplyMatrix, 3),
                            API(GdipInvertMatrix, 1),
                            API(GdipIsMatrixInvertible, 2),
                            API(GdipIsMatrixEqual, 3),
                            API(GdipIsMatrixIdentity, 2),
                            API(GdipTranslateMatrix, 4),
                            API(GdipScaleMatrix, 4),
                            API(GdipShearMatrix, 4),
                            API(GdipRotateMatrix, 3),
                            API(GdipTransformMatrixPoints, 3),
                            API(GdipCreatePath, 2),
                            API(GdipDeletePath, 1),
                            API(GdipStartPathFigure, 1),
                            API(GdipClosePathFigure, 1),
                            API(GdipAddPathLine, 5),
                            API(GdipAddPathLine2, 3),
                            API(GdipAddPathBezier, 9),
                            API(GdipAddPathBeziers, 3),
                            API(GdipAddPathPolygon, 3),
                            API(GdipAddPathRectangle, 5),
                            API(GdipAddPathRectangles, 3),
                            API(GdipAddPathArc, 7),
                            API(GdipAddPathPie, 7),
                            API(GdipAddPathEllipse, 5),
                            API(GdipAddPathCurve, 3),
                            API(GdipAddPathCurve2, 4),
                            API(GdipAddPathCurve3, 6),
                            API(GdipAddPathClosedCurve, 3),
                            API(GdipAddPathClosedCurve2, 4),
                            API(GdipAddPathPath, 3),
                            API(GdipGetPathWorldBounds, 4),
                            END};
