#include "../src/gdiplus/gp.h"
#include "gdiplus_digest.h"
#include <time.h>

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
static void bench_span(void* user, int y, int x, int len, const unsigned char* cov) {
    (void)y;
    (void)x;
    uint64_t* sum = user;
    for (int i = 0; i < len; ++i)
        *sum += cov[i];
}
static int benchmark(void) {
    gp_vertex v[] = {{{12.25, 10.25}, 0}, {{940.75, 30.25}, 1}, {{920.25, 520.5}, 1}, {{32.5, 530.5}, 129}};
    gp_path p = {.kind = GP_PATH, .v = v, .n = 4};
    gp_raster r = {0};
    uint64_t sum = 0, ref = 0;
    double t = seconds();
    for (int i = 0; i < 20; ++i)
        if (gp_rasterize(&r, &p, 1, 0, 0, 960, 544, bench_span, &sum)) return 1;
    double raster = (seconds() - t) / 20;
    t = seconds();
    for (int y = 0; y < 544; ++y)
        for (int x = 0; x < 960; ++x)
            ref += reference(&p, x, y, 1);
    printf("960x544 fill: cell %.6f s, naive 16x16 %.6f s; coverage sums %llu / %llu\n", raster, seconds() - t,
           (unsigned long long)(sum / 20), (unsigned long long)ref);
    gp_raster_free(&r);
    return 0;
}
static int color_near(uint32_t a, uint32_t b, unsigned tolerance) {
    for (int k = 0; k < 4; ++k)
        if ((unsigned)abs((int)((a >> (8 * k)) & 255) - (int)((b >> (8 * k)) & 255)) > tolerance) return 0;
    return 1;
}
static int compositor_checks(void) {
    uint32_t pixels[16];
    unsigned char cov[16] = {0, 1, 16, 32, 64, 96, 127, 128, 160, 192, 224, 240, 250, 254, 255, 255};
    const int formats[] = {GP_ARGB, GP_PARGB, GP_RGB};
    for (int f = 0; f < 3; ++f)
        for (int copy = 0; copy < 2; ++copy) {
            uint32_t dest = f == 0 ? 0x80604020 : f == 1 ? 0x80302010 : 0xff604020;
            uint32_t color = f == 2 ? 0xff4080c0 : 0x804080c0;
            for (int i = 0; i < 16; ++i)
                pixels[i] = dest;
            gp_bitmap image = {.kind = GP_BITMAP,
                               .width = 16,
                               .height = 1,
                               .stride = 64,
                               .format = formats[f],
                               .pixels = (unsigned char*)pixels};
            gp_graphics g = {.kind = GP_GRAPHICS, .image = &image, .compositing = copy};
            gp_brush brush = {.kind = GP_SOLID, .color = color, .span = gp_solid_span};
            gp_paint paint = {.graphics = &g, .brush = &brush};
            gp_solid_span(&paint, 0, 0, 16, cov);
            for (int i = 0; i < 16; ++i) {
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
    if (raster_checks() || compositor_checks()) return 1;
    xp_init();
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
