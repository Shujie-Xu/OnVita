#include <windows.h>
#include <gdiplus/gdiplus.h>
#include <gdiplus/gdiplusflat.h>
#include <stdint.h>
#include <string.h>

#define CHECK(call)                                                                                                    \
    do {                                                                                                               \
        if ((call) != Ok) return __LINE__;                                                                             \
    } while (0)
#define EXPECT(test)                                                                                                   \
    do {                                                                                                               \
        if (!(test)) return __LINE__;                                                                                  \
    } while (0)
static const char* names[] = {"rect-aa",
                              "rect-aliased",
                              "ellipse-aa",
                              "beziers-aa",
                              "arc-aa",
                              "curves-aa",
                              "pie-aa",
                              "polygon-aa",
                              "alternate-aa",
                              "winding-aa",
                              "alternate-aliased",
                              "winding-aliased",
                              "transform-aa",
                              "source-over",
                              "source-copy",
                              "pargb-over",
                              "rgb-over",
                              "clip-bounds",
                              "empty",
                              "ellipse-aliased",
                              "beziers-aliased",
                              "arc-aliased",
                              "curves-aliased",
                              "pie-aliased",
                              "polygon-aliased",
                              "rect-default",
                              "rect-highspeed",
                              "rect-highquality",
                              "rect-aa8x8",
                              "pen-flat",
                              "pen-square",
                              "pen-round",
                              "pen-triangle",
                              "pen-anchors",
                              "join-miter",
                              "join-bevel",
                              "join-round",
                              "join-clipped",
                              "miter-limit",
                              "miter-clipped-limit",
                              "dashes",
                              "dash-offset",
                              "dash-round",
                              "dash-triangle",
                              "compound",
                              "arrow-filled",
                              "arrow-hollow",
                              "arrow-inset",
                              "arrow-negative-inset",
                              "arrow-hidden",
                              "inset-clockwise",
                              "inset-counterclockwise",
                              "thin-pens",
                              "transformed-pens",
                              "closed-pen",
                              "curved-pen",
                              "empty-pen",
                              "brush-pen-clone",
                              "closed-dash-seam",
                              "odd-dash-array",
                              "compound-caps"};
__declspec(dllexport) unsigned WINAPI scene_count(void) {
    return sizeof names / sizeof *names;
}
__declspec(dllexport) const char* WINAPI scene_name(unsigned i) {
    return i < scene_count() ? names[i] : NULL;
}

static int stroke_scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    ULONG_PTR token;
    CHECK(GdiplusStartup(&token, &input, NULL));
    GpBitmap* bitmap;
    GpGraphics* g;
    GpPath* path;
    GpPen* pen;
    CHECK(GdipCreateBitmapFromScan0(w, h, stride, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    CHECK(GdipCreatePath(FillModeAlternate, &path));
    CHECK(GdipCreatePen1(0xffff0000, 10, UnitPixel, &pen));
    if (index >= 29 && index <= 32) {
        CHECK(GdipAddPathLine(path, 8, 24, 48, 24));
        CHECK(GdipSetPenStartCap(pen, (GpLineCap)(index - 29)));
        CHECK(GdipSetPenEndCap(pen, (GpLineCap)(index - 29)));
    } else if (index == 33) {
        CHECK(GdipSetPenWidth(pen, 3));
        for (int i = 0; i < 5; ++i) {
            GpPath* line;
            CHECK(GdipCreatePath(FillModeAlternate, &line));
            CHECK(GdipAddPathLine(line, 10, 8 + i * 11, 54, 8 + i * 11));
            CHECK(GdipSetPenStartCap(pen, (GpLineCap)(16 + i)));
            CHECK(GdipSetPenEndCap(pen, (GpLineCap)(16 + i)));
            CHECK(GdipDrawPath(g, pen, line));
            CHECK(GdipDeletePath(line));
        }
    } else if (index >= 34 && index <= 39) {
        GpPointF points[] = {{8, 52}, {32, 9}, {40, 52}};
        CHECK(GdipAddPathLine2(path, points, 3));
        CHECK(GdipSetPenLineJoin(pen, (GpLineJoin)(index <= 37 ? index - 34 : index == 38 ? 0 : 3)));
        CHECK(GdipSetPenMiterLimit(pen, index >= 38 ? 1.5f : 10));
    } else if (index >= 40 && index <= 43) {
        CHECK(GdipSetPenWidth(pen, index == 40 ? 2 : 4));
        int rows = index == 40 ? 6 : 3;
        for (int i = 0; i < rows; ++i) {
            GpPath* line;
            CHECK(GdipCreatePath(FillModeAlternate, &line));
            CHECK(GdipAddPathLine(line, 5, 8 + i * (index == 40 ? 9 : 18), 59, 8 + i * (index == 40 ? 9 : 18)));
            CHECK(GdipSetPenDashStyle(pen, index == 40 ? (GpDashStyle)i : DashStyleDash));
            if (i == 5) {
                REAL pattern[] = {2, 1, 4, 2};
                CHECK(GdipSetPenDashArray(pen, pattern, 4));
            }
            CHECK(GdipSetPenDashOffset(pen, index == 41 ? (float)(i - 1) : 0));
            CHECK(GdipSetPenDashCap197819(pen, index == 42   ? DashCapRound
                                               : index == 43 ? DashCapTriangle
                                                             : DashCapFlat));
            CHECK(GdipDrawPath(g, pen, line));
            CHECK(GdipDeletePath(line));
        }
    } else if (index == 44 || index == 60) {
        REAL compound[] = {0, 0.2f, 0.7f, 1};
        CHECK(GdipSetPenWidth(pen, 14));
        CHECK(GdipSetPenCompoundArray(pen, compound, 4));
        CHECK(GdipAddPathLine(path, 10, 16, 52, 16));
        CHECK(GdipAddPathRectangle(path, 12, 36, 38, 16));
        if (index == 60) {
            CHECK(GdipSetPenStartCap(pen, LineCapRound));
            CHECK(GdipSetPenEndCap(pen, LineCapTriangle));
        }
    } else if (index >= 45 && index <= 49) {
        GpAdjustableArrowCap* arrow;
        CHECK(GdipSetPenWidth(pen, 3));
        CHECK(GdipAddPathLine(path, 12, 32, 52, 32));
        CHECK(GdipCreateAdjustableArrowCap(4, 5, index != 46, &arrow));
        CHECK(GdipSetAdjustableArrowCapMiddleInset(arrow, index == 47 ? 2 : index == 48 ? -2 : index == 49 ? 4 : 0));
        CHECK(GdipSetPenCustomStartCap(pen, (GpCustomLineCap*)arrow));
        CHECK(GdipSetPenCustomEndCap(pen, (GpCustomLineCap*)arrow));
        CHECK(GdipDeleteCustomLineCap((GpCustomLineCap*)arrow));
    } else if (index == 50 || index == 51) {
        GpPointF points[] = {{10, 10}, {54, 10}, {54, 54}, {10, 54}};
        if (index == 51) {
            GpPointF t = points[1];
            points[1] = points[3];
            points[3] = t;
        }
        CHECK(GdipAddPathPolygon(path, points, 4));
        CHECK(GdipSetPenMode(pen, PenAlignmentInset));
    } else if (index == 52) {
        CHECK(GdipSetPenWidth(pen, 0.1f));
        CHECK(GdipAddPathLine(path, 4, 12, 58, 12));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathLine(path, 12, 24, 52, 50));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathLine(path, 4, 28, 4, 58));
    } else if (index == 53) {
        GpMatrix* matrix;
        CHECK(GdipCreateMatrix2(1.5f, 0.25f, 0.4f, 0.5f, 8, 4, &matrix));
        CHECK(GdipSetWorldTransform(g, matrix));
        CHECK(GdipAddPathRectangle(path, 0, 0, 20, 64));
        CHECK(GdipSetPenWidth(pen, 0.2f));
        CHECK(GdipDeleteMatrix(matrix));
    } else if (index == 54 || index == 58) {
        GpPointF points[] = {{10, 12}, {52, 12}, {46, 52}, {18, 48}};
        CHECK(GdipAddPathPolygon(path, points, 4));
        CHECK(GdipSetPenLineJoin(pen, LineJoinRound));
        if (index == 58) {
            CHECK(GdipSetPenWidth(pen, 4));
            CHECK(GdipSetPenDashStyle(pen, DashStyleDash));
            CHECK(GdipSetPenDashOffset(pen, 1));
            CHECK(GdipSetPenDashCap197819(pen, DashCapRound));
        }
    } else if (index == 55) {
        CHECK(GdipSetPenWidth(pen, 5));
        CHECK(GdipAddPathBezier(path, 4, 50, 4, -10, 58, 74, 58, 8));
        CHECK(GdipSetPenStartCap(pen, LineCapRound));
        CHECK(GdipSetPenEndCap(pen, LineCapSquare));
    } else if (index == 57) {
        GpSolidFill* brush;
        GpPen* clone;
        CHECK(GdipDeletePen(pen));
        CHECK(GdipCreateSolidFill(0x8000ff00, &brush));
        CHECK(GdipCreatePen2((GpBrush*)brush, 9, UnitPixel, &pen));
        CHECK(GdipDeleteBrush((GpBrush*)brush));
        REAL compound[] = {0, 0.4f, 0.6f, 1};
        REAL pattern[] = {3, 1};
        CHECK(GdipSetPenCompoundArray(pen, compound, 4));
        CHECK(GdipSetPenDashArray(pen, pattern, 2));
        CHECK(GdipClonePen(pen, &clone));
        CHECK(GdipDeletePen(pen));
        pen = clone;
        CHECK(GdipAddPathRectangle(path, 8, 8, 48, 48));
    } else if (index == 59) {
        REAL pattern[] = {2, 1, 3};
        CHECK(GdipSetPenWidth(pen, 3));
        CHECK(GdipSetPenDashArray(pen, pattern, 3));
        CHECK(GdipSetPenDashOffset(pen, -2.5f));
        CHECK(GdipAddPathLine(path, 4, 20, 58, 20));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathLine(path, 4, 44, 58, 44));
    }
    CHECK(GdipDrawPath(g, pen, path));
    if (index == 29) {
        GpRectF bounds;
        CHECK(GdipGetPathWorldBounds(path, &bounds, NULL, pen));
        EXPECT(bounds.X == 8 && bounds.Y == 19 && bounds.Width == 40 && bounds.Height == 10);
        GpMatrix* matrix;
        CHECK(GdipCreateMatrix2(2, 0, 0, 3, 0, 0, &matrix));
        CHECK(GdipGetPathWorldBounds(path, &bounds, matrix, pen));
        EXPECT(bounds.X == 16 && bounds.Y == 57 && bounds.Width == 80 && bounds.Height == 30);
        CHECK(GdipDeleteMatrix(matrix));
        // A flat 10px line at y=24 has world edges y=19 and y=29, shifted half a raster pixel.
        EXPECT(pixels[18 * w + 24] == 0 && pixels[30 * w + 24] == 0);
        EXPECT(pixels[19 * w + 24] == 0x80ff0000 && pixels[29 * w + 24] == 0x80ff0000);
        EXPECT(pixels[24 * w + 7] == 0 && pixels[24 * w + 49] == 0);
    }
    if (index == 30) {
        GpRectF bounds;
        CHECK(GdipGetPathWorldBounds(path, &bounds, NULL, pen));
        EXPECT(bounds.X == 3 && bounds.Y == 19 && bounds.Width == 50 && bounds.Height == 10);
    }
    if (index == 41) {
        // A positive offset of one width moves the first dash forward by four pixels.
        EXPECT(pixels[44 * w + 6] == 0 && pixels[44 * w + 12] == 0xffff0000);
        EXPECT(pixels[8 * w + 6] == 0xffff0000 && pixels[8 * w + 15] == 0);
    }
    if (index == 50 || index == 51) {
        EXPECT(pixels[8 * w + 32] == 0 && pixels[12 * w + 32] == 0xffff0000);
        EXPECT(pixels[32 * w + 32] == 0);
    }
    if (index == 56)
        for (int i = 0; i < w * h; ++i)
            EXPECT(pixels[i] == 0);
    CHECK(GdipDeletePen(pen));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GdiplusShutdown(token);
    return 0;
}

__declspec(dllexport) int WINAPI scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    if (index >= scene_count()) return __LINE__;
    if (index >= 29) return stroke_scene(index, pixels, w, h, stride);
    unsigned shape = index >= 19 && index <= 24 ? index - 17 : index >= 25 ? 0 : index;
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    ULONG_PTR token = 0;
    CHECK(GdiplusStartup(&token, &input, NULL));
    GpBitmap* bitmap;
    GpGraphics* g;
    GpPath* path;
    GpSolidFill* brush;
    int format = index == 15 ? PixelFormat32bppPARGB : index == 16 ? PixelFormat32bppRGB : PixelFormat32bppARGB;
    CHECK(GdipCreateBitmapFromScan0(w, h, stride, format, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipGraphicsClear(g, index >= 13 && index <= 16 ? 0x800000ff : 0));
    SmoothingMode smoothing = index == 1 || index == 10 || index == 11 || (index >= 19 && index <= 24)
                                  ? SmoothingModeNone
                                  : SmoothingModeAntiAlias;
    if (index >= 25)
        smoothing = index == 25   ? SmoothingModeDefault
                    : index == 26 ? SmoothingModeHighSpeed
                    : index == 27 ? SmoothingModeHighQuality
                                  : SmoothingModeAntiAlias8x8;
    CHECK(GdipSetSmoothingMode(g, smoothing));
    CHECK(GdipCreatePath(index == 9 || index == 11 ? FillModeWinding : FillModeAlternate, &path));
    CHECK(GdipCreateSolidFill(index >= 13 && index <= 16 ? 0x80ff0000 : 0xffff0000, &brush));
    if (shape <= 1 || (index >= 13 && index <= 16)) CHECK(GdipAddPathRectangle(path, 8, 8, 32, 32));
    if (shape == 2) CHECK(GdipAddPathEllipse(path, 5, 8, 49, 43));
    if (shape == 3) {
        GpPointF points[] = {{6, 40}, {3, -10}, {60, 0}, {55, 40}, {40, 20}, {30, 60}, {6, 40}};
        CHECK(GdipAddPathBeziers(path, points, 7));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathBezier(path, 8, 55, 18, 36, 40, 70, 56, 50));
        CHECK(GdipClosePathFigure(path));
    }
    if (shape == 4) {
        CHECK(GdipAddPathArc(path, 5, 5, 50, 45, -35, 275));
        CHECK(GdipAddPathLine(path, 8, 30, 30, 30));
        CHECK(GdipClosePathFigure(path));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathArc(path, 20, 20, 25, 30, 120, -230));
    }
    if (shape == 5) {
        GpPointF points[] = {{3, 28}, {12, 5}, {28, 20}, {43, 3}, {58, 25}};
        CHECK(GdipAddPathCurve(path, points, 5));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathCurve2(path, points, 5, 0.8f));
        CHECK(GdipStartPathFigure(path));
        CHECK(GdipAddPathCurve3(path, points, 5, 1, 2, 0.25f));
        GpPointF lower[] = {{5, 48}, {19, 33}, {35, 57}, {58, 43}};
        CHECK(GdipAddPathClosedCurve(path, lower, 4));
        CHECK(GdipAddPathClosedCurve2(path, lower, 4, 0.1f));
    }
    if (shape == 6) CHECK(GdipAddPathPie(path, 4, 6, 54, 47, 35, 265));
    if (shape == 7) {
        GpPointF points[] = {{4, 4}, {58, 12}, {12, 55}, {44, 3}, {56, 57}, {3, 32}};
        CHECK(GdipAddPathPolygon(path, points, 6));
    }
    if (index >= 8 && index <= 11) {
        GpRectF rects[] = {{4, 4, 48, 48}, {16, 16, 24, 24}};
        CHECK(GdipAddPathRectangles(path, rects, 2));
    }
    if (index == 12) {
        GpMatrix* m;
        CHECK(GdipCreateMatrix(&m));
        CHECK(GdipTranslateMatrix(m, 30, 8, MatrixOrderAppend));
        CHECK(GdipRotateMatrix(m, 30, MatrixOrderPrepend));
        CHECK(GdipScaleMatrix(m, 1.4f, 0.8f, MatrixOrderPrepend));
        CHECK(GdipShearMatrix(m, 0.25f, -0.1f, MatrixOrderPrepend));
        CHECK(GdipSetWorldTransform(g, m));
        CHECK(GdipAddPathRectangle(path, -10, 0, 24, 40));
        CHECK(GdipDeleteMatrix(m));
    }
    if (index == 14) CHECK(GdipSetCompositingMode(g, CompositingModeSourceCopy));
    if (index == 17) {
        GpPath* other;
        CHECK(GdipCreatePath(FillModeAlternate, &other));
        GpPointF points[] = {{-100, -100}, {45, -100}, {45, 20}, {100, 20}, {100, 100}, {-100, 100}};
        CHECK(GdipAddPathLine2(other, points, 6));
        CHECK(GdipAddPathPath(path, other, FALSE));
        CHECK(GdipDeletePath(other));
    }
    CHECK(GdipFillPath(g, (GpBrush*)brush, path));
    ARGB pixel;
    CHECK(GdipBitmapGetPixel(bitmap, 24, 24, &pixel));
    if (index == 0) {
        // None pixel offset puts the top-left corner at (8.5,8.5).
        EXPECT((pixels[8 * w + 8] >> 24) == 64 && (pixels[8 * w + 9] >> 24) == 128);
        EXPECT(pixel == 0xffff0000);
    }
    if (index == 1) EXPECT(pixel == 0xffff0000 && pixels[7 * w + 8] == 0);
    if (index == 8 || index == 10 || index == 18) EXPECT(pixel == 0);
    if (index == 9 || index == 11) EXPECT(pixel == 0xffff0000);
    if (index == 13)
        EXPECT((pixel >> 24) == 192 && ((pixel >> 16) & 255) >= 169 && ((pixel >> 16) & 255) <= 171 &&
               (pixel & 255) >= 84 && (pixel & 255) <= 86);
    if (index == 14) EXPECT(pixel == 0x80ff0000);
    if (index == 25 || index == 26) EXPECT((pixels[8 * w + 8] >> 24) == 255);
    if (index == 27 || index == 28) EXPECT((pixels[8 * w + 8] >> 24) == 64);
    CHECK(GdipDeleteBrush((GpBrush*)brush));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GdiplusShutdown(token);
    return 0;
}

__declspec(dllexport) int WINAPI checks(void) {
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    GdiplusStartupOutput output;
    ULONG_PTR token;
    CHECK(GdiplusStartup(&token, &input, &output));
    EXPECT(token != 0);
    void* mem = GdipAlloc(32);
    EXPECT(mem != NULL);
    GdipFree(mem);
    GpMatrix *a, *b, *c;
    BOOL yes;
    REAL elements[6];
    CHECK(GdipCreateMatrix(&a));
    CHECK(GdipIsMatrixIdentity(a, &yes));
    EXPECT(yes);
    CHECK(GdipCreateMatrix2(2, 0, 0, 3, 4, 5, &b));
    CHECK(GdipMultiplyMatrix(a, b, MatrixOrderAppend));
    CHECK(GdipIsMatrixEqual(a, b, &yes));
    EXPECT(yes);
    CHECK(GdipIsMatrixInvertible(a, &yes));
    EXPECT(yes);
    CHECK(GdipInvertMatrix(a));
    CHECK(GdipMultiplyMatrix(a, b, MatrixOrderAppend));
    CHECK(GdipIsMatrixIdentity(a, &yes));
    EXPECT(yes);
    CHECK(GdipSetMatrixElements(a, 1, 2, 2, 4, 0, 0));
    CHECK(GdipIsMatrixInvertible(a, &yes));
    EXPECT(!yes);
    EXPECT(GdipInvertMatrix(a) == InvalidParameter);
    CHECK(GdipSetMatrixElements(a, 1e-16f, 0, 0, 1e-16f, 0, 0));
    CHECK(GdipIsMatrixInvertible(a, &yes));
    EXPECT(yes);
    CHECK(GdipInvertMatrix(a));
    GpRectF r = {2, 3, 4, 5};
    GpPointF points[] = {{10, 20}, {18, 20}, {10, 35}};
    CHECK(GdipCreateMatrix3(&r, points, &c));
    CHECK(GdipGetMatrixElements(c, elements));
    EXPECT(elements[0] == 2 && elements[3] == 3 && elements[4] == 6 && elements[5] == 11);
    GpPointF p = {2, 3};
    CHECK(GdipTransformMatrixPoints(c, &p, 1));
    EXPECT(p.X == 10 && p.Y == 20);
    CHECK(GdipSetMatrixElements(a, 1, 0, 0, 1, 0, 0));
    CHECK(GdipTranslateMatrix(a, 4, 5, MatrixOrderAppend));
    CHECK(GdipScaleMatrix(a, 2, 3, MatrixOrderAppend));
    p = (GpPointF){1, 1};
    CHECK(GdipTransformMatrixPoints(a, &p, 1));
    EXPECT(p.X == 10 && p.Y == 18);
    CHECK(GdipScaleMatrix(a, 2, 3, MatrixOrderPrepend));
    p = (GpPointF){1, 1};
    CHECK(GdipTransformMatrixPoints(a, &p, 1));
    EXPECT(p.X == 12 && p.Y == 24);
    GpPath* path;
    CHECK(GdipCreatePath(FillModeWinding, &path));
    CHECK(GdipGetPathWorldBounds(path, &r, NULL, NULL));
    EXPECT(r.Width == 0 && r.Height == 0);
    CHECK(GdipAddPathBezier(path, 0, 0, 0, 12, 12, 12, 12, 0));
    CHECK(GdipGetPathWorldBounds(path, &r, NULL, NULL));
    EXPECT(r.X == 0 && r.Width == 12 && r.Height == 9);
    CHECK(GdipGetPathWorldBounds(path, &r, c, NULL));
    EXPECT(r.X == 6 && r.Y == 11 && r.Width == 24 && r.Height == 27);
    CHECK(GdipAddPathPath(path, path, FALSE));
    GpBrush *brush, *clone;
    CHECK(GdipCreateSolidFill(0x80402010, (GpSolidFill**)&brush));
    CHECK(GdipCloneBrush(brush, &clone));
    CHECK(GdipDeleteBrush(brush));
    EXPECT(GdipDeleteBrush((GpBrush*)path) == InvalidParameter);
    GpBitmap* image;
    GpGraphics* g;
    UINT value;
    REAL dpi;
    PixelFormat format;
    ImageType type;
    GpUnit unit;
    CHECK(GdipCreateBitmapFromScan0(4, 3, 0, PixelFormat32bppARGB, NULL, &image));
    CHECK(GdipGetImageWidth((GpImage*)image, &value));
    EXPECT(value == 4);
    CHECK(GdipGetImageHeight((GpImage*)image, &value));
    EXPECT(value == 3);
    CHECK(GdipGetImagePixelFormat((GpImage*)image, &format));
    EXPECT(format == PixelFormat32bppARGB);
    CHECK(GdipGetImageType((GpImage*)image, &type));
    EXPECT(type == ImageTypeBitmap);
    CHECK(GdipGetImageFlags((GpImage*)image, &value));
    EXPECT(value & ImageFlagsHasAlpha);
    CHECK(GdipGetImageHorizontalResolution((GpImage*)image, &dpi));
    EXPECT(dpi == 96);
    CHECK(GdipGetImageVerticalResolution((GpImage*)image, &dpi));
    EXPECT(dpi == 96);
    CHECK(GdipGetImageBounds((GpImage*)image, &r, &unit));
    EXPECT(unit == UnitPixel && r.Width == 4 && r.Height == 3);
    CHECK(GdipGetImageGraphicsContext((GpImage*)image, &g));
    CHECK(GdipMultiplyWorldTransform(g, b, MatrixOrderPrepend));
    CHECK(GdipResetWorldTransform(g));
    CHECK(GdipGraphicsClear(g, 0x80402010));
    ARGB color;
    CHECK(GdipBitmapGetPixel(image, 0, 0, &color));
    EXPECT(color == 0x80402010);
    EXPECT(GdipBitmapGetPixel(image, -1, 0, &color) == InvalidParameter);
    EXPECT(GdipCreateBitmapFromScan0(1, 1, 3, PixelFormat32bppARGB, (BYTE*)&color, &image) == InvalidParameter);
    EXPECT(GdipFillPath(NULL, clone, path) == InvalidParameter);
    EXPECT(GdipAddPathLine2(path, NULL, 0) == InvalidParameter);
    EXPECT(GdipSetSmoothingMode(g, (SmoothingMode)-1) == InvalidParameter);
    EXPECT(GdipSetCompositingMode(g, (CompositingMode)2) == InvalidParameter);
    GpPen* pen;
    GpPen* pen_clone;
    GpAdjustableArrowCap* arrow;
    CHECK(GdipCreatePen2(clone, 2, UnitPixel, &pen));
    REAL dash[] = {2, 1, 3}, compound[] = {0, 0.25f, 0.75f, 1}, bad[] = {1, 0};
    EXPECT(GdipCreatePen1(0, -1, UnitPixel, &pen_clone) == InvalidParameter);
    EXPECT(GdipCreatePen2((GpBrush*)path, 2, UnitPixel, &pen_clone) == InvalidParameter);
    EXPECT(GdipSetPenWidth(pen, -1) == InvalidParameter);
    EXPECT(GdipSetPenDashArray(pen, bad, 2) == InvalidParameter);
    EXPECT(GdipSetPenDashArray(pen, NULL, 0) == InvalidParameter);
    EXPECT(GdipSetPenCompoundArray(pen, compound, 3) == InvalidParameter);
    EXPECT(GdipSetPenCompoundArray(pen, bad, 2) == InvalidParameter);
    EXPECT(GdipSetPenLineJoin(pen, (GpLineJoin)4) == InvalidParameter);
    EXPECT(GdipSetPenDashCap197819(pen, (GpDashCap)1) == InvalidParameter);
    EXPECT(GdipSetPenStartCap(pen, (GpLineCap)9) == InvalidParameter);
    EXPECT(GdipSetPenEndCap(pen, (GpLineCap)9) == InvalidParameter);
    EXPECT(GdipSetPenMode(pen, (GpPenAlignment)2) == InvalidParameter);
    EXPECT(GdipDrawPath(NULL, pen, path) == InvalidParameter);
    EXPECT(GdipGetPathWorldBounds(path, &r, NULL, (GpPen*)clone) == InvalidParameter);
    CHECK(GdipSetPenMiterLimit(pen, 0.5f));
    CHECK(GdipSetPenDashArray(pen, dash, 3));
    CHECK(GdipSetPenCompoundArray(pen, compound, 4));
    CHECK(GdipCreateAdjustableArrowCap(2, 3, TRUE, &arrow));
    CHECK(GdipSetAdjustableArrowCapMiddleInset(arrow, 1));
    CHECK(GdipSetPenCustomEndCap(pen, (GpCustomLineCap*)arrow));
    CHECK(GdipDeleteCustomLineCap((GpCustomLineCap*)arrow));
    CHECK(GdipClonePen(pen, &pen_clone));
    CHECK(GdipDeletePen(pen));
    CHECK(GdipDrawPath(g, pen_clone, path));
    CHECK(GdipDeletePen(pen_clone));
    CHECK(GdipDeleteBrush(clone));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)image));
    // Borrowed negative stride, PARGB conversion and opaque RGB readback.
    uint32_t rows[8] = {0};
    CHECK(GdipCreateBitmapFromScan0(4, 2, -16, PixelFormat32bppPARGB, (BYTE*)(rows + 4), &image));
    CHECK(GdipGetImageGraphicsContext((GpImage*)image, &g));
    CHECK(GdipGraphicsClear(g, 0x80402010));
    EXPECT(rows[0] == 0x80201008 && rows[7] == 0x80201008);
    CHECK(GdipBitmapGetPixel(image, 3, 1, &color));
    EXPECT(color == 0x80402010);
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)image));
    CHECK(GdipCreateBitmapFromScan0(4, 2, 16, PixelFormat32bppRGB, (BYTE*)rows, &image));
    CHECK(GdipBitmapGetPixel(image, 0, 0, &color));
    EXPECT(color == 0xff201008);
    CHECK(GdipDisposeImage((GpImage*)image));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteMatrix(a));
    CHECK(GdipDeleteMatrix(b));
    CHECK(GdipDeleteMatrix(c));
    GdiplusShutdown(token);
    return 0;
}
