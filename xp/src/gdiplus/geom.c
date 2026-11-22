#include "gp.h"

int gp_reserve(void** data, size_t* cap, size_t count, size_t size) {
    if (count <= *cap) return GP_OK;
    if (count > SIZE_MAX / size) return GP_OOM;
    size_t n = *cap ? *cap : 32;
    while (n < count) { if (n > SIZE_MAX / 2 / size) { n = count; break; } n *= 2; }
    void* p = realloc(*data, n * size);
    if (!p) return GP_OOM;
    *data = p; *cap = n;
    return GP_OK;
}

gp_point gp_transform(const gp_matrix* m, gp_point p) {
    return (gp_point){p.x*m->m[0] + p.y*m->m[2] + m->m[4], p.x*m->m[1] + p.y*m->m[3] + m->m[5]};
}
void gp_multiply(gp_matrix* a, const gp_matrix* b, int order) {
    gp_matrix l = order ? *a : *b, r = order ? *b : *a;
    *a = (gp_matrix){GP_MATRIX, {
        l.m[0]*r.m[0]+l.m[1]*r.m[2], l.m[0]*r.m[1]+l.m[1]*r.m[3],
        l.m[2]*r.m[0]+l.m[3]*r.m[2], l.m[2]*r.m[1]+l.m[3]*r.m[3],
        l.m[4]*r.m[0]+l.m[5]*r.m[2]+r.m[4], l.m[4]*r.m[1]+l.m[5]*r.m[3]+r.m[5]}};
}
int gp_inverse(gp_matrix* m) {
    const float* a = m->m;
    double d = (double)a[0]*a[3] - (double)a[1]*a[2];
    if (!isfinite(d) || d==0) return GP_INVALID;
    gp_matrix r = {GP_MATRIX, {a[3]/d, -a[1]/d, -a[2]/d, a[0]/d, 0, 0}};
    r.m[4] = -a[4]*r.m[0]-a[5]*r.m[2]; r.m[5] = -a[4]*r.m[1]-a[5]*r.m[3];
    for (int i=0; i<6; ++i) if (!isfinite(r.m[i])) return GP_INVALID;
    *m = r; return GP_OK;
}
static int matrix_values(const float* m) {
    for (int i = 0; i < 6; ++i) if (!isfinite(m[i])) return 0;
    return 1;
}
static int matrix_new(const gp_matrix* m, gp_matrix** out) {
    if (!out || !matrix_values(m->m)) return GP_INVALID;
    *out = malloc(sizeof **out);
    if (!*out) return GP_OOM;
    **out = *m; return GP_OK;
}
FN(GdipCreateMatrix) { gp_matrix m = gp_identity(); return matrix_new(&m, P(0)); }
FN(GdipCreateMatrix2) {
    gp_matrix m = {GP_MATRIX, {F(0), F(1), F(2), F(3), F(4), F(5)}};
    return matrix_new(&m, P(6));
}
FN(GdipCreateMatrix3) {
    const gp_rect* r = P(0); const gp_point* p = P(1);
    if (!r || !p || !r->w || !r->h) return GP_INVALID;
    gp_matrix m = {GP_MATRIX, {(p[1].x-p[0].x)/r->w, (p[1].y-p[0].y)/r->w,
        (p[2].x-p[0].x)/r->h, (p[2].y-p[0].y)/r->h, 0, 0}};
    m.m[4] = p[0].x-r->x*m.m[0]-r->y*m.m[2]; m.m[5] = p[0].y-r->x*m.m[1]-r->y*m.m[3];
    return matrix_new(&m, P(2));
}
FN(GdipDeleteMatrix) { if (!gp_is(P(0), GP_MATRIX)) return GP_INVALID; free(P(0)); return GP_OK; }
FN(GdipGetMatrixElements) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1)) return GP_INVALID;
    memcpy(P(1), ((gp_matrix*)P(0))->m, 24); return GP_OK;
}
FN(GdipSetMatrixElements) {
    gp_matrix m = {GP_MATRIX, {F(1), F(2), F(3), F(4), F(5), F(6)}};
    if (!gp_is(P(0), GP_MATRIX) || !matrix_values(m.m)) return GP_INVALID;
    *(gp_matrix*)P(0) = m; return GP_OK;
}
FN(GdipMultiplyMatrix) {
    if (!gp_is(P(0), GP_MATRIX) || !gp_is(P(1), GP_MATRIX) || A(2)>1) return GP_INVALID;
    gp_multiply(P(0), P(1), A(2)); return GP_OK;
}
FN(GdipInvertMatrix) { return gp_is(P(0), GP_MATRIX) ? gp_inverse(P(0)) : GP_INVALID; }
FN(GdipIsMatrixInvertible) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1)) return GP_INVALID;
    gp_matrix m = *(gp_matrix*)P(0); *(int*)P(1) = gp_inverse(&m) == GP_OK; return GP_OK;
}
FN(GdipIsMatrixEqual) {
    if (!gp_is(P(0), GP_MATRIX) || !gp_is(P(1), GP_MATRIX) || !P(2)) return GP_INVALID;
    const float* a = ((gp_matrix*)P(0))->m; const float* b = ((gp_matrix*)P(1))->m;
    int equal = 1; for (int i = 0; i < 6; ++i) if (a[i] != b[i]) equal = 0;
    *(int*)P(2) = equal; return GP_OK;
}
FN(GdipIsMatrixIdentity) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1)) return GP_INVALID;
    gp_matrix m = gp_identity(); const float* a = ((gp_matrix*)P(0))->m;
    int equal = 1; for (int i = 0; i < 6; ++i) if (a[i] != m.m[i]) equal = 0;
    *(int*)P(1) = equal; return GP_OK;
}
static int matrix_apply(uint32_t* args, gp_matrix m, int order) {
    if (!gp_is(P(0), GP_MATRIX) || order<0 || order>1 || !matrix_values(m.m)) return GP_INVALID;
    gp_multiply(P(0), &m, order); return GP_OK;
}
FN(GdipTranslateMatrix) { gp_matrix m = gp_identity(); m.m[4]=F(1); m.m[5]=F(2); return matrix_apply(args, m, A(3)); }
FN(GdipScaleMatrix) { gp_matrix m = gp_identity(); m.m[0]=F(1); m.m[3]=F(2); return matrix_apply(args, m, A(3)); }
FN(GdipShearMatrix) { gp_matrix m = gp_identity(); m.m[2]=F(1); m.m[1]=F(2); return matrix_apply(args, m, A(3)); }
FN(GdipRotateMatrix) {
    float a = F(1)*(3.14159265358979323846/180);
    gp_matrix m = {GP_MATRIX, {cosf(a), sinf(a), -sinf(a), cosf(a), 0, 0}};
    return matrix_apply(args, m, A(2));
}
FN(GdipTransformMatrixPoints) {
    if (!gp_is(P(0), GP_MATRIX) || !P(1) || (int)A(2)<=0) return GP_INVALID;
    gp_point* p = P(1); for (unsigned i = 0; i < A(2); ++i) p[i] = gp_transform(P(0), p[i]);
    return GP_OK;
}

static int path_room(gp_path* p, size_t n) { return gp_reserve((void**)&p->v, &p->cap, p->n+n, sizeof *p->v); }
static void vertex(gp_path* p, gp_point v, int type) { p->v[p->n++] = (gp_vertex){v, type}; }
static void begin(gp_path* p, gp_point v) {
    if (!p->n || p->start || (p->v[p->n-1].type & 128)) vertex(p, v, 0);
    else if (p->v[p->n-1].p.x != v.x || p->v[p->n-1].p.y != v.y) vertex(p, v, 1);
    p->start = 0;
}
static void close_path(gp_path* p) { if (p->n) p->v[p->n-1].type |= 128; p->start = 1; }
static int points_valid(const gp_point* p, int n) {
    if (!p || n<=0) return 0;
    for (int i = 0; i < n; ++i) if (!gp_finite(p[i])) return 0;
    return 1;
}
static int add_points(gp_path* p, const gp_point* v, int n, int cubic, int closed) {
    if (!gp_is(p, GP_PATH) || !points_valid(v, n) || n<2 || (cubic && (n<4 || (n-1)%3))) return GP_INVALID;
    int status = path_room(p, n); if (status) return status;
    if (closed) p->start = 1;
    begin(p, v[0]); for (int i = 1; i < n; ++i) vertex(p, v[i], cubic ? 3 : 1);
    if (closed) close_path(p);
    return GP_OK;
}
FN(GdipCreatePath) {
    if (!P(1) || A(0)>1) return GP_INVALID;
    gp_path* p = calloc(1, sizeof *p); if (!p) return GP_OOM;
    p->kind = GP_PATH; p->fill = A(0); *(gp_path**)P(1) = p; return GP_OK;
}
FN(GdipDeletePath) {
    if (!gp_is(P(0), GP_PATH)) return GP_INVALID;
    gp_path* p = P(0); free(p->v); free(p); return GP_OK;
}
FN(GdipStartPathFigure) { if (!gp_is(P(0), GP_PATH)) return GP_INVALID; ((gp_path*)P(0))->start=1; return GP_OK; }
FN(GdipClosePathFigure) { if (!gp_is(P(0), GP_PATH)) return GP_INVALID; close_path(P(0)); return GP_OK; }
FN(GdipAddPathLine) { gp_point v[] = {{F(1),F(2)}, {F(3),F(4)}}; return add_points(P(0), v, 2, 0, 0); }
FN(GdipAddPathLine2) { return add_points(P(0), P(1), A(2), 0, 0); }
FN(GdipAddPathBezier) {
    gp_point v[] = {{F(1),F(2)}, {F(3),F(4)}, {F(5),F(6)}, {F(7),F(8)}};
    return add_points(P(0), v, 4, 1, 0);
}
FN(GdipAddPathBeziers) { return add_points(P(0), P(1), A(2), 1, 0); }
FN(GdipAddPathPolygon) { if ((int)A(2)<3) return GP_INVALID; return add_points(P(0), P(1), A(2), 0, 1); }
static int rectangle(gp_path* p, gp_rect r) {
    gp_point v[] = {{r.x,r.y}, {r.x+r.w,r.y}, {r.x+r.w,r.y+r.h}, {r.x,r.y+r.h}};
    return add_points(p, v, 4, 0, 1);
}
FN(GdipAddPathRectangle) { return rectangle(P(0), (gp_rect){F(1),F(2),F(3),F(4)}); }
FN(GdipAddPathRectangles) {
    gp_path* p = P(0); const gp_rect* r = P(1);
    if (!gp_is(p, GP_PATH) || !r || (int)A(2)<=0) return GP_INVALID;
    for (unsigned i=0; i<A(2); ++i) {
        if (!isfinite(r[i].x) || !isfinite(r[i].y) || !isfinite(r[i].w) || !isfinite(r[i].h)) return GP_INVALID;
    }
    int status = path_room(p, (size_t)A(2)*4); if (status) return status;
    for (unsigned i=0; i<A(2); ++i) rectangle(p, r[i]);
    return GP_OK;
}
static int arc(gp_path* p, gp_rect r, float start, float sweep, int pie) {
    if (!gp_is(p, GP_PATH) || !isfinite(start) || !isfinite(sweep) || !isfinite(r.x) || !isfinite(r.y) ||
        !isfinite(r.w) || !isfinite(r.h) || r.w<=0 || r.h<=0) return GP_INVALID;
    sweep = fmaxf(-360, fminf(360, sweep));
    int count = (int)ceilf(fabsf(sweep)/90);
    if (!count) return GP_OK;
    int status = path_room(p, 3*count+2); if (status) return status;
    double a = fmod(start, 360)*3.14159265358979323846/180, da = sweep*3.14159265358979323846/180/count;
    double cx=r.x+r.w/2, cy=r.y+r.h/2, rx=r.w/2, ry=r.h/2;
    if (pie) { p->start=1; begin(p, (gp_point){cx,cy}); }
    begin(p, (gp_point){cx+rx*cos(a),cy+ry*sin(a)});
    for (int i=0; i<count; ++i) {
        double b=a+da, k=4.0/3*tan(da/4);
        vertex(p, (gp_point){cx+rx*(cos(a)-k*sin(a)),cy+ry*(sin(a)+k*cos(a))}, 3);
        vertex(p, (gp_point){cx+rx*(cos(b)+k*sin(b)),cy+ry*(sin(b)-k*cos(b))}, 3);
        vertex(p, (gp_point){cx+rx*cos(b),cy+ry*sin(b)}, 3); a=b;
    }
    if (pie) close_path(p);
    return GP_OK;
}
FN(GdipAddPathArc) { return arc(P(0), (gp_rect){F(1),F(2),F(3),F(4)}, F(5),F(6),0); }
FN(GdipAddPathPie) { return arc(P(0), (gp_rect){F(1),F(2),F(3),F(4)}, F(5),F(6),1); }
FN(GdipAddPathEllipse) {
    if (!gp_is(P(0), GP_PATH)) return GP_INVALID;
    gp_path* p=P(0); int old=p->start; p->start=1;
    int status=arc(p, (gp_rect){F(1),F(2),F(3),F(4)}, 0,360,0);
    if (!status) close_path(p); else p->start=old;
    return status;
}
static int curve(gp_path* p, const gp_point* v, int n, int offset, int segments, float tension, int closed) {
    if (!gp_is(p, GP_PATH) || !points_valid(v,n) || n<(closed ? 3 : 2) || !isfinite(tension) || offset<0 ||
        segments<1 || offset>=n-1 || (!closed && segments>n-1-offset)) return GP_INVALID;
    int status=path_room(p, (size_t)segments*3+1); if (status) return status;
    if (closed) p->start=1;
    begin(p,v[offset]);
    for (int k=offset; k<offset+segments; ++k) {
        int i=k%n, j=(k+1)%n;
        gp_point prev=v[i ? i-1 : closed ? n-1 : 0], next=v[j+1<n ? j+1 : closed ? 0 : n-1];
        gp_point a={v[i].x+(v[j].x-prev.x)*tension/3, v[i].y+(v[j].y-prev.y)*tension/3};
        gp_point b={v[j].x-(next.x-v[i].x)*tension/3, v[j].y-(next.y-v[i].y)*tension/3};
        vertex(p,a,3); vertex(p,b,3); vertex(p,v[j],3);
    }
    if (closed) close_path(p);
    return GP_OK;
}
FN(GdipAddPathCurve) { return curve(P(0),P(1),A(2),0,(int)A(2)-1,0.5f,0); }
FN(GdipAddPathCurve2) { return curve(P(0),P(1),A(2),0,(int)A(2)-1,F(3),0); }
FN(GdipAddPathCurve3) { return curve(P(0),P(1),A(2),A(3),A(4),F(5),0); }
FN(GdipAddPathClosedCurve) { return curve(P(0),P(1),A(2),0,A(2),0.5f,1); }
FN(GdipAddPathClosedCurve2) { return curve(P(0),P(1),A(2),0,A(2),F(3),1); }
FN(GdipAddPathPath) {
    gp_path* p=P(0); const gp_path* q=P(1);
    if (!gp_is(p,GP_PATH) || !gp_is(q,GP_PATH)) return GP_INVALID;
    size_t n=q->n; if (!n) return GP_OK;
    int status=path_room(p,n); if (status) return status;
    size_t at=p->n;
    memmove(p->v+at,q->v,n*sizeof *q->v);
    if (A(2) && at && !p->start && !(p->v[at-1].type&128)) p->v[at].type=(p->v[at].type&128)|1;
    p->n+=n; p->start=(p->v[p->n-1].type&128)!=0; return GP_OK;
}

static gp_point midpoint(gp_point a, gp_point b) { return (gp_point){(a.x+b.x)/2,(a.y+b.y)/2}; }
static int flatten_cubic(gp_path* p, gp_point a, gp_point b, gp_point c, gp_point d, int depth) {
    double dx=d.x-a.x, dy=d.y-a.y, length=dx*dx+dy*dy;
    double e1=fabs((b.x-a.x)*dy-(b.y-a.y)*dx), e2=fabs((c.x-a.x)*dy-(c.y-a.y)*dx);
    double excess=hypot(b.x-a.x,b.y-a.y)+hypot(c.x-b.x,c.y-b.y)+hypot(d.x-c.x,d.y-c.y)-sqrt(length);
    if (depth==20 || (fmax(e1,e2)*fmax(e1,e2)<=0.0625*length && excess<=0.25)) {
        int status=path_room(p,1); if (status) return status; vertex(p,d,1); return GP_OK;
    }
    gp_point ab=midpoint(a,b), bc=midpoint(b,c), cd=midpoint(c,d), abc=midpoint(ab,bc), bcd=midpoint(bc,cd), m=midpoint(abc,bcd);
    int status=flatten_cubic(p,a,ab,abc,m,depth+1);
    return status ? status : flatten_cubic(p,m,bcd,cd,d,depth+1);
}
int gp_flatten(const gp_path* p, const gp_matrix* matrix, gp_path* flat) {
    flat->n=0; flat->fill=p->fill;
    gp_point last={0,0};
    for (size_t i=0; i<p->n; ++i) {
        gp_point v=gp_transform(matrix,p->v[i].p); int type=p->v[i].type;
        if (!gp_finite(v) || fabsf(v.x)>8000000 || fabsf(v.y)>8000000) return GP_INVALID;
        int status;
        if ((type&7)==3) {
            if (i+2>=p->n) return GP_INVALID;
            gp_point c=gp_transform(matrix,p->v[i+1].p), d=gp_transform(matrix,p->v[i+2].p);
            if (!gp_finite(c) || !gp_finite(d) || fabsf(c.x)>8000000 || fabsf(c.y)>8000000 || fabsf(d.x)>8000000 || fabsf(d.y)>8000000) return GP_INVALID;
            status=flatten_cubic(flat,last,v,c,d,0); i+=2; type=p->v[i].type; last=d;
        } else {
            status=path_room(flat,1); if (!status) vertex(flat,v,type&7); last=v;
        }
        if (status) return status;
        if (type&128) flat->v[flat->n-1].type|=128;
    }
    return GP_OK;
}
static double cubic_value(double a, double b, double c, double d, double t) {
    double u=1-t; return u*u*u*a+3*u*u*t*b+3*u*t*t*c+t*t*t*d;
}
static void cubic_bounds(double a, double b, double c, double d, double* lo, double* hi) {
    double qa=-a+3*b-3*c+d, qb=2*(a-2*b+c), qc=b-a;
    double roots[2]; int n=0;
    if (fabs(qa)<1e-20) { if (qb) roots[n++]=-qc/qb; }
    else { double disc=qb*qb-4*qa*qc; if (disc>=0) { roots[n++]=(-qb+sqrt(disc))/(2*qa); roots[n++]=(-qb-sqrt(disc))/(2*qa); } }
    *lo=fmin(*lo,d); *hi=fmax(*hi,d);
    for (int i=0; i<n; ++i) if (roots[i]>0 && roots[i]<1) {
        double v=cubic_value(a,b,c,d,roots[i]); *lo=fmin(*lo,v); *hi=fmax(*hi,v);
    }
}
FN(GdipGetPathWorldBounds) {
    gp_path* p=P(0); gp_rect* out=P(1); gp_matrix identity=gp_identity();
    if (!gp_is(p,GP_PATH) || !out || (P(2) && !gp_is(P(2),GP_MATRIX))) return GP_INVALID;
    const gp_matrix* m=P(2) ? P(2) : &identity;
    *out=(gp_rect){0}; if (!p->n) return GP_OK;
    gp_point last=gp_transform(m,p->v[0].p); double x0=last.x,x1=last.x,y0=last.y,y1=last.y;
    for (size_t i=1; i<p->n; ++i) {
        gp_point a=gp_transform(m,p->v[i].p);
        if ((p->v[i].type&7)==3 && i+2<p->n) {
            gp_point b=gp_transform(m,p->v[i+1].p), c=gp_transform(m,p->v[i+2].p);
            cubic_bounds(last.x,a.x,b.x,c.x,&x0,&x1); cubic_bounds(last.y,a.y,b.y,c.y,&y0,&y1); last=c; i+=2;
        } else { x0=fmin(x0,a.x); x1=fmax(x1,a.x); y0=fmin(y0,a.y); y1=fmax(y1,a.y); last=a; }
    }
    *out=(gp_rect){x0,y0,x1-x0,y1-y0}; return GP_OK;
}

xp_win_api gp_geom_api[] = {
    API(GdipCreateMatrix,1), API(GdipCreateMatrix2,7), API(GdipCreateMatrix3,3), API(GdipDeleteMatrix,1),
    API(GdipGetMatrixElements,2), API(GdipSetMatrixElements,7), API(GdipMultiplyMatrix,3), API(GdipInvertMatrix,1),
    API(GdipIsMatrixInvertible,2), API(GdipIsMatrixEqual,3), API(GdipIsMatrixIdentity,2), API(GdipTranslateMatrix,4),
    API(GdipScaleMatrix,4), API(GdipShearMatrix,4), API(GdipRotateMatrix,3), API(GdipTransformMatrixPoints,3),
    API(GdipCreatePath,2), API(GdipDeletePath,1), API(GdipStartPathFigure,1), API(GdipClosePathFigure,1),
    API(GdipAddPathLine,5), API(GdipAddPathLine2,3), API(GdipAddPathBezier,9), API(GdipAddPathBeziers,3),
    API(GdipAddPathPolygon,3), API(GdipAddPathRectangle,5), API(GdipAddPathRectangles,3), API(GdipAddPathArc,7),
    API(GdipAddPathPie,7), API(GdipAddPathEllipse,5), API(GdipAddPathCurve,3), API(GdipAddPathCurve2,4),
    API(GdipAddPathCurve3,6), API(GdipAddPathClosedCurve,3), API(GdipAddPathClosedCurve2,4), API(GdipAddPathPath,3),
    API(GdipGetPathWorldBounds,4), END
};
