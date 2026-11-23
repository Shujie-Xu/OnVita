#include "../src/gdiplus/gp.h"
#include "gdiplus_digest.h"
#include <time.h>

static int scope_checks(void) {
    char names[] =
        "GdipAddPathArc GdipAddPathBezier GdipAddPathBeziers "
        "GdipAddPathClosedCurve GdipAddPathClosedCurve2 GdipAddPathCurve "
        "GdipAddPathCurve2 GdipAddPathCurve3 GdipAddPathEllipse "
        "GdipAddPathLine GdipAddPathLine2 GdipAddPathPath "
        "GdipAddPathPie GdipAddPathPolygon GdipAddPathRectangle "
        "GdipAddPathRectangles GdipAddPathString GdipAlloc "
        "GdipBeginContainer2 GdipBitmapGetPixel GdipCloneBrush "
        "GdipCloneFontFamily GdipCloneImage GdipClonePen "
        "GdipCloneStringFormat GdipClosePathFigure GdipCombineRegionRectI "
        "GdipCreateAdjustableArrowCap GdipCreateBitmapFromScan0 GdipCreateFont "
        "GdipCreateFontFamilyFromName GdipCreateHatchBrush GdipCreateLineBrush "
        "GdipCreateLineBrushFromRect GdipCreateLineBrushFromRectWithAngle GdipCreateMatrix "
        "GdipCreateMatrix2 GdipCreateMatrix3 GdipCreatePath "
        "GdipCreatePathGradient GdipCreatePen1 GdipCreatePen2 "
        "GdipCreateRegion GdipCreateRegionRectI GdipCreateSolidFill "
        "GdipCreateTexture GdipCreateTexture2 GdipDeleteBrush "
        "GdipDeleteCustomLineCap GdipDeleteFont GdipDeleteFontFamily "
        "GdipDeleteGraphics GdipDeleteMatrix GdipDeletePath "
        "GdipDeletePen GdipDeletePrivateFontCollection GdipDeleteRegion "
        "GdipDeleteStringFormat GdipDisposeImage GdipDrawImagePointsRect "
        "GdipDrawImageRect GdipDrawPath GdipDrawString "
        "GdipEndContainer GdipFillPath GdipFree "
        "GdipGetFamilyName GdipGetFontCollectionFamilyCount GdipGetFontCollectionFamilyList "
        "GdipGetImageBounds GdipGetImageEncoders GdipGetImageEncodersSize "
        "GdipGetImageFlags GdipGetImageGraphicsContext GdipGetImageHeight "
        "GdipGetImageHorizontalResolution GdipGetImagePixelFormat GdipGetImageType "
        "GdipGetImageVerticalResolution GdipGetImageWidth GdipGetMatrixElements "
        "GdipGetPathGradientPointCount GdipGetPathWorldBounds GdipGetRegionBounds "
        "GdipGetRegionScans GdipGetRegionScansCount GdipGraphicsClear "
        "GdipImageRotateFlip GdipInvertMatrix GdipIsMatrixEqual "
        "GdipIsMatrixIdentity GdipIsMatrixInvertible GdipLoadImageFromStream "
        "GdipLoadImageFromStreamICM GdipMeasureCharacterRanges GdipMeasureString "
        "GdipMultiplyMatrix GdipMultiplyWorldTransform GdipNewInstalledFontCollection "
        "GdipNewPrivateFontCollection GdipPrivateAddFontFile GdipPrivateAddMemoryFont "
        "GdipRecordMetafileStream GdipResetWorldTransform GdipRotateMatrix "
        "GdipSaveImageToFile GdipScaleMatrix GdipSetAdjustableArrowCapMiddleInset "
        "GdipSetClipRegion GdipSetCompositingMode GdipSetLineBlend "
        "GdipSetLineGammaCorrection GdipSetLineLinearBlend GdipSetLinePresetBlend "
        "GdipSetLineSigmaBlend GdipSetLineWrapMode GdipSetMatrixElements "
        "GdipSetPathGradientBlend GdipSetPathGradientCenterColor GdipSetPathGradientCenterPoint "
        "GdipSetPathGradientFocusScales GdipSetPathGradientGammaCorrection GdipSetPathGradientLinearBlend "
        "GdipSetPathGradientPresetBlend GdipSetPathGradientSigmaBlend GdipSetPathGradientSurroundColorsWithCount "
        "GdipSetPenCompoundArray GdipSetPenCustomEndCap GdipSetPenCustomStartCap "
        "GdipSetPenDashArray GdipSetPenDashCap197819 GdipSetPenDashOffset "
        "GdipSetPenDashStyle GdipSetPenEndCap GdipSetPenLineJoin "
        "GdipSetPenMiterLimit GdipSetPenMode GdipSetPenStartCap "
        "GdipSetPenWidth GdipSetSmoothingMode GdipSetStringFormatMeasurableCharacterRanges "
        "GdipSetTextRenderingHint GdipSetWorldTransform GdipShearMatrix "
        "GdipStartPathFigure GdipStringFormatGetGenericDefault GdipTransformMatrixPoints "
        "GdipTranslateMatrix GdiplusShutdown GdiplusStartup ";
    unsigned total = 0, resolved = 0;
    uint32_t module = xp_system_module("gdiplus");
    for (char* name = strtok(names, " "); name; name = strtok(NULL, " ")) {
        ++total;
        if (xp_system_proc(module, name)) ++resolved;
        else fprintf(stderr, "unresolved GDI+ import: %s\n", name);
    }
    printf("GDI+ scope: %u/%u resolved\n", resolved, total);
    return resolved != total || !xp_system_proc(module, "GdipTranslateMatrix") ||
           xp_system_proc(module, "GdipSetPrivateFontCollection") != 0;
}

static unsigned provider_outlines, provider_bold;
static const uint16_t provider_name[] = {'x', 'p', ' ', 'p', 'r', 'o', 'v', 'i', 'd', 'e', 'r', 0};
static void* provider_find(const uint16_t* name, int style) {
    if (style & 2) return NULL;
    if (name && memcmp(name, provider_name, sizeof provider_name)) return NULL;
    if (style & 1) ++provider_bold;
    return (void*)(uintptr_t)(1 + (style & 1));
}
static int provider_family(unsigned index, uint16_t name[32]) {
    if (index) return 0;
    memset(name, 0, 32 * sizeof *name);
    memcpy(name, provider_name, sizeof provider_name);
    return 1;
}
static int provider_metrics(void* face, xp_font_metrics* out) {
    *out = (xp_font_metrics){1000, 800, 200, 1200, -100, 50, 300, 50, face == (void*)2};
    return 1;
}
static uint32_t provider_glyph(void* face, uint32_t codepoint) {
    (void)face;
    return codepoint == '!' ? 2 : codepoint == '?' ? 3 : codepoint == ' ' ? 0 : codepoint;
}
static float provider_advance(void* face, uint32_t glyph) {
    (void)face;
    return glyph == 3 ? NAN : glyph ? 600 : 300;
}
static int provider_outline(void* face, uint32_t glyph, const xp_font_outline* emit, void* user) {
    (void)face;
    ++provider_outlines;
    if (glyph == 2) return 0;
    if (!glyph) return 1;
    emit->move(user, 0, 0);
    emit->line(user, 600, 0);
    emit->quad(user, 650, 600, 500, 700);
    emit->cubic(user, 400, 800, 100, 800, 0, 700);
    emit->close(user);
    return 1;
}
#ifdef GD_TEXT_FONT
static unsigned font_u16(const unsigned char* p) { return p[0] * 256u + p[1]; }
static uint32_t font_u32(const unsigned char* p) { return (uint32_t)font_u16(p) << 16 | font_u16(p + 2); }
static int localized_font_check(void) {
    FILE* file = fopen(GD_TEXT_FONT, "rb");
    if (!file || fseek(file, 0, SEEK_END)) return 1;
    long size = ftell(file);
    if (size < 12 || fseek(file, 0, SEEK_SET)) return 1;
    unsigned char* bytes = malloc(size);
    if (!bytes) return 1;
    int error = fread(bytes, 1, size, file) != (size_t)size;
    fclose(file);
    if (error) {
        free(bytes);
        return 1;
    }
    unsigned char *record = NULL, *copyright = NULL;
    unsigned copyright_offset = 0;
    for (unsigned i = 0; i < font_u16(bytes + 4) && 12 + (i + 1) * 16 <= (size_t)size; ++i) {
        unsigned char* table = bytes + 12 + i * 16;
        if (memcmp(table, "name", 4)) continue;
        uint32_t offset = font_u32(table + 8), length = font_u32(table + 12);
        if (offset > (size_t)size || length > (size_t)size - offset || length < 6) break;
        unsigned char* names = bytes + offset;
        unsigned start = font_u16(names + 4);
        for (unsigned j = 0; j < font_u16(names + 2) && 6 + (j + 1) * 12 <= length; ++j) {
            unsigned char* entry = names + 6 + j * 12;
            unsigned id = font_u16(entry + 6), at = font_u16(entry + 10);
            if (font_u16(entry) != 3 || start + at + 14 > length) continue;
            if (id == 1) record = entry;
            if (!id && font_u16(entry + 8) >= 14) {
                copyright = names + start + at;
                copyright_offset = at;
            }
        }
    }
    if (!record || !copyright) {
        free(bytes);
        return 1;
    }
    static const uint16_t alias[] = {0xff2d, 0xff33, ' ', 0x30b4, 0x30b7, 0x30c3, 0x30af, 0};
    for (unsigned i = 0; i < 7; ++i) {
        copyright[i * 2] = alias[i] >> 8;
        copyright[i * 2 + 1] = alias[i];
    }
    record[4] = 4;
    record[5] = 0x11;
    record[8] = 0;
    record[9] = 14;
    record[10] = copyright_offset >> 8;
    record[11] = copyright_offset;
    uint32_t status = 1, collection = 0, family = 0;
    error = !xp_call(xp_win32("gdiplus", "GdipNewPrivateFontCollection"), &status, 1, GUEST(&collection)) ||
            status;
    if (!error)
        error = !xp_call(xp_win32("gdiplus", "GdipPrivateAddMemoryFont"), &status, 3, collection,
                         GUEST(bytes), (uint32_t)size) ||
                status;
    free(bytes);
    if (!error)
        error = !xp_call(xp_win32("gdiplus", "GdipCreateFontFamilyFromName"), &status, 3, GUEST(alias),
                         collection, GUEST(&family)) ||
                status;
    uint16_t canonical[32] = {0};
    if (!error)
        error = !xp_call(xp_win32("gdiplus", "GdipGetFamilyName"), &status, 3, family, GUEST(canonical), 0) ||
                status || canonical[0] != 'D';
    if (family) xp_call(xp_win32("gdiplus", "GdipDeleteFontFamily"), &status, 1, family);
    if (collection)
        xp_call(xp_win32("gdiplus", "GdipDeletePrivateFontCollection"), &status, 1, GUEST(&collection));
    if (!error) puts("FreeType localized family alias and private memory copy passed");
    return error;
}
#endif
static void capture(void* user, int y, int x, int len, const unsigned char* cov) {
    unsigned char* pixels = user;
    memcpy(pixels + y * GD_SIZE + x, cov, len);
}
static int inside(const gp_path* p, double x, double y) {
    int winding = 0;
    size_t start = 0;
    for (size_t i = 0; i < p->n; ++i) {
        if (!(p->v[i].type & 7)) start = i;
        int close = i + 1 == p->n || !(p->v[i + 1].type & 7) || (p->v[i].type & 128);
        gp_point a = p->v[i].p, b = p->v[close ? start : i + 1].p;
        double ax = a.x + 0.5, ay = a.y + 0.5, bx = b.x + 0.5, by = b.y + 0.5;
        if ((ay <= y && by > y) || (by <= y && ay > y)) {
            if (ax + (bx - ax) * (y - ay) / (by - ay) > x) winding += by > ay ? 1 : -1;
        }
    }
    return p->fill ? winding != 0 : (winding & 1) != 0;
}
static int reference(const gp_path* p, int x, int y, int aa) {
    if (!aa) return inside(p, x + 0.5, y + 0.5) * 255;
    unsigned count = 0;
    for (int sy = 0; sy < 16; ++sy)
        for (int sx = 0; sx < 16; ++sx)
            count += inside(p, x + (sx + 0.5) / 16, y + (sy + 0.5) / 16);
    return (count * 255 + 128) / 256;
}
static int raster_checks(void) {
    unsigned char pixels[GD_SIZE * GD_SIZE];
    gp_raster raster = {0};
    int worst = 0;
    double total = 0;
    unsigned count = 0;
    for (int scene = 0; scene < 8; ++scene) {
        gp_vertex v[12];
        size_t n = 0;
        if (scene == 0) {
            gp_point rect[] = {{-300, -200}, {80, -200}, {80, 80}, {-300, 80}};
            for (int i = 0; i < 4; ++i)
                v[n++] = (gp_vertex){rect[i], i ? 1 : 0};
        } else {
            for (int i = 0; i < 8; ++i) {
                double angle = i * 6.283185307179586 / 8 + scene * 0.133;
                double radius = (i & 1) ? 11.3 : 17.8;
                v[n++] = (gp_vertex){{16 + radius * cos(angle), 16 + radius * sin(angle)}, i ? 1 : 0};
            }
            if (scene >= 5) {
                gp_point rect[] = {{12, 12}, {20, 12}, {20, 20}, {12, 20}};
                for (int i = 0; i < 4; ++i)
                    v[n++] = (gp_vertex){rect[scene == 7 ? 3 - i : i], i ? 1 : 0};
            }
        }
        gp_path path = {.kind = GP_PATH, .v = v, .n = n};
        for (int fill = 0; fill < 2; ++fill)
            for (int aa = 0; aa < 2; ++aa) {
                path.fill = fill;
                memset(pixels, 0, sizeof pixels);
                int left = scene & 1 ? 5 : 0, top = scene & 1 ? 3 : 0, right = 31, bottom = 30;
                if (gp_rasterize(&raster, &path, aa, left, top, right, bottom, capture, pixels)) return 1;
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 32; ++x) {
                        int expected =
                            x >= left && x < right && y >= top && y < bottom ? reference(&path, x, y, aa) : 0;
                        int error = abs((int)pixels[y * GD_SIZE + x] - expected);
                        if (error > worst) worst = error;
                        total += error;
                        ++count;
                        if (error > (aa ? 20 : 0)) {
                            fprintf(stderr, "raster scene %d fill %d aa %d (%d,%d): %d expected %d\n", scene, fill, aa,
                                    x, y, pixels[y * GD_SIZE + x], expected);
                            gp_raster_free(&raster);
                            return 1;
                        }
                    }
            }
    }
    // Empty, horizontal-only and malformed device geometry.
    gp_path empty = {0};
    if (gp_rasterize(&raster, &empty, 1, 0, 0, 32, 32, capture, pixels)) return 1;
    gp_vertex invalid[] = {{{NAN, 0}, 0}, {{10, 10}, 1}};
    empty.v = invalid;
    empty.n = 2;
    if (gp_rasterize(&raster, &empty, 1, 0, 0, 32, 32, capture, pixels) != GP_INVALID) return 1;
    invalid[0].p = (gp_point){0, 10};
    memset(pixels, 0, sizeof pixels);
    if (gp_rasterize(&raster, &empty, 1, 0, 0, 32, 32, capture, pixels)) return 1;
    for (unsigned i = 0; i < sizeof pixels; ++i)
        if (pixels[i]) return 1;
    gp_raster_free(&raster);
    printf("raster 16x16 reference: max error %d, mean %.3f (%u pixels)\n", worst, total / count, count);
    return total / count > 1;
}
static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
enum { BENCH_WIDTH = 960, BENCH_HEIGHT = 544, BENCH_FRAMES = 20 };
// Per-pixel 4x4 point-in-polygon; cache only ray intersections for each sample row.
static int naive_fill(gp_graphics* graphics, const gp_brush* brush) {
    const gp_path* p = &graphics->flat;
    typedef struct {
        float x;
        int winding;
    } crossing;
    crossing* edges = malloc(4 * p->n * sizeof *edges);
    if (!edges && p->n) return GP_OOM;
    gp_paint paint = {graphics, brush, gp_identity()};
    for (int y = 0; y < BENCH_HEIGHT; ++y) {
        size_t counts[4] = {0};
        for (int sy = 0; sy < 4; ++sy) {
            float sample = y + (sy + 0.5f) / 4;
            size_t start = 0;
            for (size_t i = 0; i < p->n; ++i) {
                if (!(p->v[i].type & 7)) start = i;
                int close = i + 1 == p->n || !(p->v[i + 1].type & 7) || (p->v[i].type & 128);
                gp_point a = p->v[i].p, b = p->v[close ? start : i + 1].p;
                a.x += 0.5f;
                a.y += 0.5f;
                b.x += 0.5f;
                b.y += 0.5f;
                if ((a.y <= sample && b.y > sample) || (b.y <= sample && a.y > sample))
                    edges[sy * p->n + counts[sy]++] =
                        (crossing){a.x + (b.x - a.x) * (sample - a.y) / (b.y - a.y), b.y > a.y ? 1 : -1};
            }
        }
        unsigned char coverage[BENCH_WIDTH];
        for (int x = 0; x < BENCH_WIDTH; ++x) {
            unsigned hits = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx) {
                    float sample = x + (sx + 0.5f) / 4;
                    int winding = 0;
                    for (size_t i = 0; i < counts[sy]; ++i) {
                        crossing edge = edges[sy * p->n + i];
                        if (edge.x > sample) winding += edge.winding;
                    }
                    hits += p->fill ? winding != 0 : (winding & 1) != 0;
                }
            coverage[x] = (hits * 255 + 8) / 16;
        }
        gp_clip_span(&paint, y, 0, BENCH_WIDTH, coverage);
    }
    free(edges);
    return GP_OK;
}
static uint64_t bench_ink(const uint32_t* pixels) {
    uint64_t ink = 0;
    for (int i = 0; i < BENCH_WIDTH * BENCH_HEIGHT; ++i)
        ink += pixels[i] >> 24;
    return ink;
}
static int bench_case(const char* name, gp_graphics* graphics, const gp_path* path,
                      const gp_pen* pen, const gp_brush* brush) {
    gp_path outline = {.kind = GP_PATH};
    gp_matrix identity = gp_identity();
    double times[2];
    uint64_t ink[2];
    int status = GP_OK;
    for (int naive = 0; naive < 2 && !status; ++naive) {
        int frames = naive ? 1 : BENCH_FRAMES;
        double t = seconds();
        for (int i = 0; i < frames && !status; ++i) {
            memset(graphics->image->pixels, 0, BENCH_WIDTH * BENCH_HEIGHT * 4);
            if (pen) status = gp_widen(path, pen, &identity, &outline, &graphics->stroke);
            const gp_path* shape = pen ? &outline : path;
            if (!status && naive) status = gp_flatten(shape, &identity, &graphics->flat);
            if (!status)
                status = naive ? naive_fill(graphics, brush) : gp_render_path(graphics, shape, brush, 4);
        }
        times[naive] = (seconds() - t) / frames;
        ink[naive] = bench_ink((uint32_t*)graphics->image->pixels);
    }
    free(outline.v);
    if (status) return status;
    printf("%-21s %9.3f %10.3f %8.2fx   %7.3f%%\n", name, times[0] * 1000, times[1] * 1000,
           times[1] / times[0], 100.0 * fabs((double)ink[0] - ink[1]) / fmax(ink[0], 1));
    return !ink[0] || !ink[1];
}
static uint32_t float_arg(float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    return bits;
}
static int bench_api(const char* name, unsigned count, uint32_t* args) {
    uint32_t status = GP_ERROR;
    if (!xp_callv(xp_win32("gdiplus", name), &status, count, args) || status) {
        fprintf(stderr, "benchmark setup: %s failed (%u)\n", name, status);
        return 1;
    }
    return 0;
}
static int benchmark(void) {
    xp_init();
    uint32_t* pixels = calloc(BENCH_WIDTH * BENCH_HEIGHT, 4);
    if (!pixels) return 1;
    gp_bitmap image = {.kind = GP_BITMAP, .width = BENCH_WIDTH, .height = BENCH_HEIGHT,
                       .stride = BENCH_WIDTH * 4, .format = GP_PARGB, .pixels = (unsigned char*)pixels};
    gp_graphics graphics = {.kind = GP_GRAPHICS, .image = &image,
                            .world = gp_identity(), .base = gp_identity()};
    gp_brush solid = {.kind = GP_SOLID, .color = 0x804080c0, .span = gp_solid_span};
    gp_pen pen = {.kind = GP_PEN, .width = 1, .unit = 2, .join = 2, .miter = 10};
    gp_vertex curve[] = {{{35, 450}, 0}, {{45, 20}, 3}, {{440, 20}, 3}, {{475, 270}, 3},
                         {{520, 530}, 3}, {{880, 510}, 3}, {{925, 60}, 3},
                         {{850, 70}, 1}, {{775, 180}, 1}, {{870, 260}, 1}, {{720, 440}, 1}};
    gp_vertex polygon[12];
    for (int i = 0; i < 12; ++i) {
        double angle = i * 3.141592653589793 / 6, radius = i & 1 ? 0.45 : 1;
        polygon[i] = (gp_vertex){{480 + cos(angle) * 450 * radius, 272 + sin(angle) * 245 * radius},
                                 i ? 1 : 0};
    }
    polygon[11].type |= 128;
    gp_path bezier = {.kind = GP_PATH, .v = curve, .n = sizeof curve / sizeof *curve, .fill = 1};
    gp_path star = {.kind = GP_PATH, .v = polygon, .n = 12, .fill = 1};
    gp_path *ellipse = NULL, *text = NULL;
    gp_brush *gradient = NULL, *radial = NULL, *texture = NULL;
    uint32_t family = 0, args[8] = {1, GUEST(&ellipse)};
    int error = bench_api("GdipCreatePath", 2, args);
    if (!error) {
        uint32_t ellipse_args[] = {GUEST(ellipse), float_arg(25), float_arg(20), float_arg(910), float_arg(500)};
        error = bench_api("GdipAddPathEllipse", 5, ellipse_args);
    }
    gp_point first = {0, 0}, last = {960, 0};
    uint32_t gradient_args[] = {GUEST(&first), GUEST(&last), 0x804080c0, 0xc0f08020, 0, GUEST(&gradient)};
    if (!error) error = bench_api("GdipCreateLineBrush", 6, gradient_args);
    gp_point boundary[] = {{0, 0}, {960, 0}, {960, 544}, {0, 544}};
    uint32_t path_args[] = {GUEST(boundary), 4, 0, GUEST(&radial)};
    if (!error) error = bench_api("GdipCreatePathGradient", 4, path_args);
    uint32_t texels[64];
    for (unsigned i = 0; i < 64; ++i)
        texels[i] = 0x80000000 | (i * 0x030507 & 0xffffff);
    gp_bitmap tile = {.kind = GP_BITMAP, .width = 8, .height = 8, .stride = 32,
                      .format = GP_ARGB, .pixels = (unsigned char*)texels};
    uint32_t texture_args[] = {GUEST(&tile), 0, GUEST(&texture)};
    if (!error) error = bench_api("GdipCreateTexture", 3, texture_args);
    puts("960x544 PARGB SourceOver AA; milliseconds/frame; cell 20 frames, naive 1 frame");
    puts("Naive: 4x4 point-in-polygon with row-ray caching; identical flatten/stroke/paint, clear included");
    puts("workload                cell ms   naive ms    speedup    alpha-sum delta");
    if (!error) error = bench_case("ellipse fill", &graphics, ellipse, NULL, &solid);
    if (!error) error = bench_case("polygon fill", &graphics, &star, NULL, &solid);
    if (!error) error = bench_case("bezier fill", &graphics, &bezier, NULL, &solid);
    for (int i = 0; i < 3 && !error; ++i) {
        const float widths[] = {1, 3, 12};
        const char* names[] = {"round stroke 1px", "round stroke 3px", "round stroke 12px"};
        pen.width = widths[i];
        error = bench_case(names[i], &graphics, &bezier, &pen, &solid);
    }
    if (!error) error = bench_case("linear-gradient fill", &graphics, ellipse, NULL, gradient);
    if (!error) error = bench_case("path-gradient fill", &graphics, ellipse, NULL, radial);
    if (!error) error = bench_case("texture fill", &graphics, ellipse, NULL, texture);
#ifdef GD_TEXT_FONT
    if (!error && !xp_font_add_file(GD_TEXT_FONT)) error = 1;
    const uint16_t name[] = {'D', 'e', 'j', 'a', 'V', 'u', ' ', 'S', 'a', 'n', 's', 0};
    const uint16_t string[] = {'O', 'u', 't', 'l', 'i', 'n', 'e', 0};
    gp_rect rect = {30, 160, 900, 300};
    uint32_t family_args[] = {GUEST(name), 0, GUEST(&family)};
    if (!error) error = bench_api("GdipCreateFontFamilyFromName", 3, family_args);
    args[1] = GUEST(&text);
    if (!error) error = bench_api("GdipCreatePath", 2, args);
    uint32_t text_args[] = {GUEST(text), GUEST(string), 7, family, 0, float_arg(180), GUEST(&rect), 0};
    if (!error) error = bench_api("GdipAddPathString", 8, text_args);
    if (!error) error = bench_case("text-outline fill", &graphics, text, NULL, &solid);
#else
    puts("text-outline fill skipped: no configure-time font");
#endif
    unsigned char coverage[BENCH_WIDTH];
    for (int x = 0; x < BENCH_WIDTH; ++x)
        coverage[x] = (x * 37) & 255;
    gp_paint paint = {&graphics, &solid, gp_identity()};
    double t = seconds();
    for (int i = 0; i < BENCH_FRAMES; ++i)
        for (int y = 0; y < BENCH_HEIGHT; ++y)
            gp_solid_span(&paint, y, 0, BENCH_WIDTH, coverage);
    printf("PARGB span: %.3f ms/frame (%d frames), alpha sum %llu\n",
           (seconds() - t) * 1000 / BENCH_FRAMES, BENCH_FRAMES, (unsigned long long)bench_ink(pixels));
    if (family) {
        args[0] = family;
        error |= bench_api("GdipDeleteFontFamily", 1, args);
    }
    if (text) {
        args[0] = GUEST(text);
        error |= bench_api("GdipDeletePath", 1, args);
    }
    if (ellipse) {
        args[0] = GUEST(ellipse);
        error |= bench_api("GdipDeletePath", 1, args);
    }
    if (gradient) {
        args[0] = GUEST(gradient);
        error |= bench_api("GdipDeleteBrush", 1, args);
    }
    if (radial) {
        args[0] = GUEST(radial);
        error |= bench_api("GdipDeleteBrush", 1, args);
    }
    if (texture) {
        args[0] = GUEST(texture);
        error |= bench_api("GdipDeleteBrush", 1, args);
    }
    gp_graphics_state_free(&graphics);
    gp_stroke_free(&graphics.stroke);
    gp_raster_free(&graphics.raster);
    free(graphics.flat.v);
    free(pixels);
    return error;
}
static int color_near(uint32_t a, uint32_t b, unsigned tolerance) {
    for (int k = 0; k < 4; ++k)
        if ((unsigned)abs((int)((a >> (8 * k)) & 255) - (int)((b >> (8 * k)) & 255)) > tolerance) return 0;
    return 1;
}
static int sampler_checks(void) {
    uint32_t pixels[64], colors[257];
    for (unsigned i = 0; i < 64; ++i)
        pixels[i] = 0x80000000 | ((i * 0x192b07) & 0xffffff);
    gp_bitmap image = {.kind = GP_BITMAP, .width = 8, .height = 8, .stride = 32,
                       .pixels = (unsigned char*)pixels};
    const int formats[] = {GP_ARGB, GP_PARGB, GP_RGB};
    const gp_rect rects[] = {{0, 0, 8, 8}, {1.5f, 1.25f, 4.5f, 5.25f},
                             {0.125f, 2, 0.5f, 3}, {0.00001f, 0, 4, 4}};
    const double rows[][4] = {{-513.25, 272.5, 0.3125, -0.625}, {32, -16, -1, 0},
                              {2.3, -2.7, 0.137, 1.119}, {-0.50000000001, 0.5, 1, 0},
                              {1e12, -1e12, -1e9, 1e9}, {NAN, 0, 1, 0}};
    gp_sample_span(NULL, 0, 0, 0, 0, 0, 0, NULL);
    unsigned maximum = 0;
    for (int f = 0; f < 3; ++f)
        for (int r = 0; r < 4; ++r)
            for (int wrap = 0; wrap < 5; ++wrap)
                for (int nearest = 0; nearest < 2; ++nearest)
                    for (unsigned row = 0; row < sizeof rows / sizeof *rows; ++row) {
                        image.format = formats[f];
                        gp_texture t = {&image, rects[r], wrap};
                        double x = rows[row][0], y = rows[row][1], dx = rows[row][2], dy = rows[row][3];
                        gp_sample_span(&t, x, y, dx, dy, nearest, 257, colors);
                        for (int i = 0; i < 257; ++i, x += dx, y += dy) {
                            uint32_t reference = gp_sample(&t, x, y, nearest);
                            for (int k = 0; k < 4; ++k) {
                                unsigned delta = abs((int)((colors[i] >> (k * 8)) & 255) -
                                                     (int)((reference >> (k * 8)) & 255));
                                if (delta > maximum) maximum = delta;
                                if (delta > (nearest ? 0u : 1u)) {
                                    fprintf(stderr, "texture span format %x rect %d wrap %d nearest %d row %u pixel %d: "
                                                    "%08x expected %08x\n",
                                            formats[f], r, wrap, nearest, row, i, colors[i], reference);
                                    return 1;
                                }
                            }
                        }
                    }
    printf("texture spans: all formats/wraps, fractional subrects, negative steps, empty/nonfinite/large; max delta %u\n",
           maximum);
    return 0;
}
static int gradient_span_checks(void) {
    uint32_t pixels[257], expected[257];
    unsigned char coverage[257];
    memset(coverage, 255, sizeof coverage);
    gp_bitmap image = {.kind = GP_BITMAP, .width = 257, .height = 1, .stride = sizeof pixels,
                       .format = GP_PARGB, .pixels = (unsigned char*)pixels};
    gp_graphics graphics = {.kind = GP_GRAPHICS, .image = &image, .compositing = 1};
    gp_point first = {8, 8}, last = {56, 56};
    gp_point polygon[] = {{0, 0}, {256, 0}, {256, 64}, {0, 64}};
    unsigned maximum = 0;
    for (int path = 0; path < 2; ++path) {
        gp_brush* brush = NULL;
        uint32_t line_args[] = {GUEST(&first), GUEST(&last), 0x804080c0, 0xc0f08020, 0, GUEST(&brush)};
        uint32_t path_args[] = {GUEST(polygon), 4, 0, GUEST(&brush)};
        if (bench_api(path ? "GdipCreatePathGradient" : "GdipCreateLineBrush",
                      path ? 4 : 6, path ? path_args : line_args))
            return 1;
        gp_gradient* gradient = brush->data;
        for (int wrap = 0; wrap < 4; ++wrap)
            for (int row = 0; row < 8; ++row) {
                memset(pixels, 0, sizeof pixels);
                memset(expected, 0, sizeof expected);
                gradient->wrap = wrap;
                gp_paint paint = {&graphics, brush, gp_identity()};
                paint.inverse.m[0] = row & 1 ? -0.731f : 1;
                paint.inverse.m[1] = row & 1 ? 0.137f : 0;
                paint.inverse.m[4] = row & 1 ? 260 : -3;
                paint.inverse.m[5] = row * 9 - 1;
                brush->span(&paint, 0, 0, 257, coverage);
                if (path) {
                    image.pixels = (unsigned char*)expected;
                    int simple = gradient->simple;
                    gradient->simple = 0;
                    brush->span(&paint, 0, 0, 257, coverage);
                    gradient->simple = simple;
                    image.pixels = (unsigned char*)pixels;
                } else {
                    double t = paint.inverse.m[4] * gradient->dx + paint.inverse.m[5] * gradient->dy +
                               gradient->origin;
                    double dt = paint.inverse.m[0] * gradient->dx + paint.inverse.m[1] * gradient->dy;
                    for (int i = 0; i < 257; ++i, t += dt) {
                        double period = floor(t), u = t - period;
                        if (u > 1 - 1e-7) {
                            u = 0;
                            ++period;
                        }
                        if ((wrap == 1 || wrap == 3) && fmod(fabs(period), 2) >= 1) u = 1 - u;
                        float position = u;
                        expected[i] = gradient->lut[(int)(position * (GP_LUT - 1) + 0.5f)];
                    }
                }
                for (int i = 0; i < 257; ++i)
                    for (int k = 0; k < 4; ++k) {
                        unsigned delta = abs((int)((pixels[i] >> (8 * k)) & 255) -
                                             (int)((expected[i] >> (8 * k)) & 255));
                        if (delta > maximum) maximum = delta;
                        if (delta > 1) {
                            fprintf(stderr, "gradient span path %d wrap %d row %d pixel %d: %08x expected %08x\n",
                                    path, wrap, row, i, pixels[i], expected[i]);
                            gp_brush_release(brush);
                            free(brush);
                            return 1;
                        }
                    }
                brush->span(&paint, 0, 0, 0, coverage);
            }
        gp_brush_release(brush);
        free(brush);
    }
    printf("gradient spans: fixed-step vs scalar, negative/transformed/wrapped/boundary/empty; max delta %u\n", maximum);
    return 0;
}
static int compositor_checks(void) {
    uint32_t pixels[25];
    unsigned char cov[25] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 16, 32, 64, 96, 127, 128,
                             160, 192, 224, 240, 250, 254, 255, 255, 255};
    const int formats[] = {GP_ARGB, GP_PARGB, GP_RGB};
    for (int f = 0; f < 3; ++f)
        for (int copy = 0; copy < 2; ++copy) {
            uint32_t dest = f == 0 ? 0x80604020 : f == 1 ? 0x80302010 : 0xff604020;
            uint32_t color = f == 2 ? 0xff4080c0 : 0x804080c0;
            for (int i = 0; i < 25; ++i)
                pixels[i] = dest;
            gp_bitmap image = {.kind = GP_BITMAP,
                               .width = 25,
                               .height = 1,
                               .stride = sizeof pixels,
                               .format = formats[f],
                               .pixels = (unsigned char*)pixels};
            gp_graphics g = {.kind = GP_GRAPHICS, .image = &image, .compositing = copy};
            gp_brush brush = {.kind = GP_SOLID, .color = color, .span = gp_solid_span};
            gp_paint paint = {.graphics = &g, .brush = &brush};
            gp_solid_span(&paint, 0, 0, 25, cov);
            for (int i = 0; i < 25; ++i) {
                double coverage = cov[i] / 255.0, sa = (color >> 24) / 255.0, da = (dest >> 24) / 255.0;
                double remain = copy ? 1 - coverage : 1 - sa * coverage, alpha = sa * coverage + da * remain;
                uint32_t expected = (unsigned)lround(alpha * 255) << 24;
                for (int k = 0; k < 3; ++k) {
                    double s = ((color >> (k * 8)) & 255) * sa, d = ((dest >> (k * 8)) & 255) * (f == 1 ? 1 : da);
                    double v = s * coverage + d * remain;
                    if (f != 1) v /= alpha;
                    expected |= (unsigned)lround(v) << (k * 8);
                }
                if (!color_near(pixels[i], expected, 3)) {
                    fprintf(stderr, "compositor format %x copy %d coverage %u: %08x expected %08x\n", formats[f], copy,
                            cov[i], pixels[i], expected);
                    return 1;
                }
            }
            uint32_t colors[25], expected[25];
            for (unsigned i = 0; i < 25; ++i) {
                brush.color = (i * 41u << 24) | ((i * 0x192b07u) & 0xffffff);
                unsigned a = brush.color >> 24;
                colors[i] = a << 24;
                for (int k = 0; k < 3; ++k)
                    colors[i] |= ((((brush.color >> (8 * k)) & 255) * a + 127) / 255) << (8 * k);
                pixels[i] = dest;
                gp_color_span(&g, 0, i, 1, cov + i, colors + i);
                expected[i] = pixels[i];
                pixels[i] = dest;
            }
            gp_color_span(&g, 0, 0, 25, cov, colors);
            if (memcmp(pixels, expected, sizeof pixels)) {
                fprintf(stderr, "varying-color compositor format %x copy %d differs from scalar\n", formats[f], copy);
                return 1;
            }
            gp_color_span(&g, 0, 0, 0, NULL, NULL);
        }
    puts("compositor: ARGB/PARGB/RGB, SourceOver/SourceCopy coverage passed");
    return 0;
}
static int compare(FILE* file, const char* name, const uint32_t* pixels) {
    char line[256], word[96];
    unsigned expected, index, tolerance;
    int probes = 0, thumbs = 0;
    while (fgets(line, sizeof line, file)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "scene %95s", word) != 1) return 1;
#ifndef GD_TEXT_CJK_FONT
        if (!strcmp(word, "text-cjk") || !strcmp(word, "text-cjk-wrap")) {
            while (fgets(line, sizeof line, file) && strncmp(line, "cell 15 ", 8)) {
            }
            continue;
        }
#endif
        if (strcmp(name, word)) return 1;
        break;
    }
    if (!strncmp(name, "text-", 5)) {
        int actual[4], wanted[4], delta;
        unsigned cells[16], count = gd_ink(pixels, actual, cells), low, high;
        if (!fgets(line, sizeof line, file) ||
            sscanf(line, "bounds %d %d %d %d %d", &wanted[0], &wanted[1], &wanted[2], &wanted[3], &delta) !=
                5 ||
            delta < 0 || delta > 8)
            return 1;
        for (int i = 0; i < 4; ++i)
            if (abs(actual[i] - wanted[i]) > delta) {
                fprintf(stderr, "%s ink bounds differ: axis %d got %d expected %d +/- %d\n", name, i,
                        actual[i], wanted[i], delta);
                return 1;
            }
        if (!fgets(line, sizeof line, file) || sscanf(line, "ink %u %u", &low, &high) != 2 || count < low ||
            count > high)
            return 1;
        for (unsigned i = 0; i < 16; ++i) {
            if (!fgets(line, sizeof line, file) || sscanf(line, "cell %u %u %u", &index, &low, &high) != 3 ||
                index != i || cells[i] < low || cells[i] > high)
                return 1;
        }
        return 0;
    }
    while (probes < GD_PROBES || thumbs < GD_THUMB * GD_THUMB) {
        if (!fgets(line, sizeof line, file)) return 1;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "%95s %u %x %u", word, &index, &expected, &tolerance) != 4 || tolerance > 8) return 1;
        uint32_t actual;
        if (!strcmp(word, "probe") && index == (unsigned)probes && probes < GD_PROBES) {
            actual = pixels[gd_probes[index][1] * GD_SIZE + gd_probes[index][0]];
            ++probes;
        } else if (!strcmp(word, "thumb") && index == (unsigned)thumbs && thumbs < GD_THUMB * GD_THUMB) {
            actual = gd_mean(pixels, index % GD_THUMB, index / GD_THUMB);
            ++thumbs;
        } else
            return 1;
        if (!color_near(actual, expected, tolerance)) {
            fprintf(stderr, "%s %s %u: %08x expected %08x tolerance %u\n", name, word, index, actual, expected,
                    tolerance);
            return 1;
        }
    }
    return 0;
}
static int dump_scene(const char* dir, unsigned index, const char* name, const uint32_t* pixels) {
    char path[PATH_MAX];
    int n = snprintf(path, sizeof path, "%s/%u_%s.pam", dir, index, name);
    if (n < 0 || (size_t)n >= sizeof path) return 1;
    FILE* file = fopen(path, "wb");
    if (!file) {
        perror(path);
        return 1;
    }
    unsigned char rgba[GD_SIZE * GD_SIZE * 4];
    for (unsigned i = 0; i < GD_SIZE * GD_SIZE; ++i) {
        rgba[i * 4] = pixels[i] >> 16;
        rgba[i * 4 + 1] = pixels[i] >> 8;
        rgba[i * 4 + 2] = pixels[i];
        rgba[i * 4 + 3] = pixels[i] >> 24;
    }
    int failed = fprintf(file, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n",
                         GD_SIZE, GD_SIZE) < 0;
    if (fwrite(rgba, 1, sizeof rgba, file) != sizeof rgba) failed = 1;
    if (fclose(file)) failed = 1;
    if (failed) fprintf(stderr, "failed to write %s\n", path);
    return failed;
}
int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "--bench")) return benchmark();
    int record = 0, valid = argc >= 3;
    const char* dump = NULL;
    for (int i = 3; i < argc && valid; ++i) {
        if (!strcmp(argv[i], "--record") && !record) record = 1;
        else if (!strcmp(argv[i], "--dump") && !dump && i + 1 < argc) dump = argv[++i];
        else valid = 0;
    }
    if (!valid) {
        fprintf(stderr, "usage: %s DLL expectations [--record] [--dump DIR] | --bench\n", argv[0]);
        return 1;
    }
    if (raster_checks() || compositor_checks() || sampler_checks()) return 1;
    xp_init();
    if (scope_checks() || gradient_span_checks()) return 1;
    xp_module module;
    if (!xp_load_file(&module, argv[1])) {
        fprintf(stderr, "load: %s\n", xp_last_failure());
        return 1;
    }
    uint32_t result = 0;
    if (!xp_call(xp_export(&module, "missing_font_checks"), &result, 0) || result) {
        fprintf(stderr, "no-font check failed at line %u\n", result);
        return 1;
    }
    xp_font_provider provider = {provider_find,  provider_family,  provider_metrics,
                                 provider_glyph, provider_advance, provider_outline};
    xp_font_set_provider(&provider);
    if (!xp_call(xp_export(&module, "provider_checks"), &result, 0) || result || provider_outlines != 54 ||
        !provider_bold) {
        fprintf(stderr, "host font provider checks failed at line %u (outlines %u, bold %u)\n", result,
                provider_outlines, provider_bold);
        return 1;
    }
    xp_font_set_provider(NULL);
    puts("host font provider: metrics, lookup, outlines, cache and errors passed");
#ifdef GD_TEXT_FONT
    if (!xp_font_add_file(GD_TEXT_FONT)) {
        fprintf(stderr, "font registration failed: %s\n", GD_TEXT_FONT);
        return 1;
    }
#ifdef GD_TEXT_BOLD_FONT
    if (!xp_font_add_file(GD_TEXT_BOLD_FONT)) return 1;
#endif
#ifdef GD_TEXT_CJK_FONT
    if (!xp_font_add_file(GD_TEXT_CJK_FONT)) return 1;
#endif
    puts("text scenes active: registered configure-time system fonts");
    if (localized_font_check()) return 1;
#endif
    if (!xp_call(xp_export(&module, "checks"), &result, 0) || result) {
        fprintf(stderr, "GDI+ API checks failed at line %u: %s\n", result, xp_last_failure());
        return 1;
    }
    uint32_t count = 0;
    if (!xp_call(xp_export(&module, "scene_count"), &count, 0) || !count || count > 1000) return 1;
    FILE* file = fopen(argv[2], record ? "w" : "r");
    if (!file) {
        perror(argv[2]);
        return 1;
    }
    if (record)
        fputs("# xp-rendered regression thumbnails, NOT a Windows reference.\n"
              "# Semantic probes also asserted in gdiplus_scenes.c: quarter/half AA rect coverage,\n"
              "# fill-rule holes, opaque interiors, SourceOver (192,170,0,85), SourceCopy (128,255,0,0).\n",
              file);
    uint32_t pixels[GD_SIZE * GD_SIZE];
    for (unsigned i = 0; i < count; ++i) {
        uint32_t name = 0;
        if (!xp_call(xp_export(&module, "scene_name"), &name, 1, i) || !name) return 1;
        if (!xp_call(xp_export(&module, "scene"), &result, 5, i, GUEST(pixels), GD_SIZE, GD_SIZE, GD_SIZE * 4) ||
            result) {
            fprintf(stderr, "%s scene failed at line %u: %s\n", (const char*)(uintptr_t)name, result,
                    xp_last_failure());
            return 1;
        }
        if (record)
            gd_digest(file, (const char*)(uintptr_t)name, pixels);
        else if (compare(file, (const char*)(uintptr_t)name, pixels)) {
            fclose(file);
            return 1;
        }
        if (dump && dump_scene(dump, i, (const char*)(uintptr_t)name, pixels)) {
            fclose(file);
            return 1;
        }
    }
    if (fclose(file)) return 1;
    printf("GDI+ API checks and %u scenes %s\n", count, record ? "recorded" : "passed");
    return 0;
}
