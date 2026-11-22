#include "gp.h"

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
    *b = (gp_brush){GP_SOLID, A(0), gp_solid_span};
    *(gp_brush**)P(1) = b;
    return GP_OK;
}
FN(GdipCloneBrush) {
    if (!gp_is(P(0), GP_SOLID) || !P(1)) return GP_INVALID;
    gp_brush* b = malloc(sizeof *b);
    if (!b) return GP_OOM;
    *b = *(gp_brush*)P(0);
    *(gp_brush**)P(1) = b;
    return GP_OK;
}
FN(GdipDeleteBrush) {
    if (!gp_is(P(0), GP_SOLID)) return GP_INVALID;
    free(P(0));
    return GP_OK;
}
FN(GdipCreateBitmapFromScan0) {
    int w = A(0), h = A(1), stride = A(2), format = A(3);
    if (!P(5) || w <= 0 || h <= 0 || w > INT_MAX / 4 || (format != GP_RGB && format != GP_ARGB && format != GP_PARGB))
        return GP_INVALID;
    if (P(4) && ((stride & 3) || (int64_t)llabs(stride) < (int64_t)w * 4)) return GP_INVALID;
    if ((size_t)w > SIZE_MAX / 4 / (size_t)h) return GP_OOM;
    gp_bitmap* b = calloc(1, sizeof *b);
    if (!b) return GP_OOM;
    *b = (gp_bitmap){GP_BITMAP, w, h, P(4) ? stride : w * 4, format, !P(4), P(4)};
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
    gp_bitmap* b = P(0);
    if (b->owned) free(b->pixels);
    free(b);
    return GP_OK;
}
FN(GdipGetImageGraphicsContext) {
    if (!gp_is(P(0), GP_BITMAP) || !P(1)) return GP_INVALID;
    gp_graphics* g = calloc(1, sizeof *g);
    if (!g) return GP_OOM;
    g->kind = GP_GRAPHICS;
    g->image = P(0);
    g->world = gp_identity();
    *(gp_graphics**)P(1) = g;
    return GP_OK;
}
FN(GdipDeleteGraphics) {
    if (!gp_is(P(0), GP_GRAPHICS)) return GP_INVALID;
    gp_graphics* g = P(0);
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
    gp_paint paint = {g, b};
    return gp_rasterize(&g->raster, &g->flat, g->smoothing == 2 || g->smoothing >= 4, 0, 0, g->image->width,
                        g->image->height, b->span, &paint);
}
FN(GdipDrawPath) {
    gp_graphics* g = P(0);
    gp_pen* pen = P(1);
    gp_path* p = P(2);
    if (!gp_is(g, GP_GRAPHICS) || !gp_is(pen, GP_PEN) || !gp_is(p, GP_PATH)) return GP_INVALID;
    int status = gp_widen(p, pen, &g->world, &g->flat, &g->stroke);
    return status ? status : render_path(g, &pen->brush);
}
FN(GdipFillPath) {
    gp_graphics* g = P(0);
    gp_brush* b = P(1);
    gp_path* p = P(2);
    if (!gp_is(g, GP_GRAPHICS) || !gp_is(b, GP_SOLID) || !gp_is(p, GP_PATH)) return GP_INVALID;
    int status = gp_flatten(p, &g->world, &g->flat);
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
    gp_brush brush = {GP_SOLID, A(1), gp_solid_span};
    gp_paint paint = {g, &brush};
    for (int y = 0; y < g->image->height; ++y)
        gp_solid_span(&paint, y, 0, g->image->width, g->raster.coverage);
    g->compositing = old;
    return GP_OK;
}
static unsigned straight(unsigned v, unsigned a) {
    if (!a) return 0;
    v = (v * 255 + a / 2) / a;
    return v > 255 ? 255 : v;
}
FN(GdipBitmapGetPixel) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP) || !P(3) || A(1) >= (unsigned)b->width || A(2) >= (unsigned)b->height) return GP_INVALID;
    uint32_t v;
    memcpy(&v, b->pixels + (ptrdiff_t)(int)A(2) * b->stride + A(1) * 4, 4);
    if (b->format == GP_RGB) v |= 0xff000000;
    if (b->format == GP_PARGB) {
        unsigned a = v >> 24;
        v = (a << 24) | (straight((v >> 16) & 255, a) << 16) | (straight((v >> 8) & 255, a) << 8) |
            straight(v & 255, a);
    }
    *(uint32_t*)P(3) = v;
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

xp_win_api gp_paint_api[] = {API(GdiplusStartup, 3),
                             API(GdiplusShutdown, 1),
                             API(GdipAlloc, 1),
                             API(GdipFree, 1),
                             API(GdipCreateSolidFill, 2),
                             API(GdipCloneBrush, 2),
                             API(GdipDeleteBrush, 1),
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
