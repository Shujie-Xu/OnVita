#include "gp.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_TGA
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
// stb's no-stdio writer declares an HDR callback without defining it.
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../third_party/stb/stb_image.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../third_party/stb/stb_image_write.h"

typedef struct {
    uint32_t a;
    uint16_t b, c;
    unsigned char d[8];
} gp_guid;
static const gp_guid memory_format = {0xb96b3caa, 0x0728, 0x11d3, {0x9d, 0x7b, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
static const gp_guid quality_guid = {0x1d5be4b5, 0xfa4a, 0x452d, {0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb}};

void gp_bitmap_free(gp_bitmap* b) {
    if (!b) return;
    if (b->owned) free(b->pixels);
    free(b);
}
static gp_bitmap* bitmap_new(int w, int h, int format) {
    if (w <= 0 || h <= 0 || w > INT_MAX / 4 || (size_t)w > SIZE_MAX / 4 / (size_t)h) return NULL;
    gp_bitmap* b = calloc(1, sizeof *b);
    if (!b) return NULL;
    *b = (gp_bitmap){.kind = GP_BITMAP, .width = w, .height = h, .stride = w * 4, .format = format, .owned = 1};
    memcpy(b->raw_format, &memory_format, 16);
    b->pixels = malloc((size_t)w * h * 4);
    if (!b->pixels) {
        free(b);
        return NULL;
    }
    return b;
}
gp_bitmap* gp_bitmap_copy(const gp_bitmap* src) {
    gp_bitmap* b = bitmap_new(src->width, src->height, src->format);
    if (!b) return NULL;
    memcpy(b->raw_format, src->raw_format, 16);
    for (int y = 0; y < b->height; ++y)
        memcpy(b->pixels + (size_t)y * b->stride, src->pixels + (ptrdiff_t)y * src->stride, b->width * 4);
    return b;
}
static unsigned straight(unsigned v, unsigned a) {
    if (!a) return 0;
    v = (v * 255 + a / 2) / a;
    return v > 255 ? 255 : v;
}
uint32_t gp_bitmap_pixel(const gp_bitmap* b, int x, int y) {
    uint32_t v;
    memcpy(&v, b->pixels + (ptrdiff_t)y * b->stride + x * 4, 4);
    if (b->format == GP_RGB) v |= 0xff000000;
    if (b->format == GP_PARGB) {
        unsigned a = v >> 24;
        v = (a << 24) | (straight((v >> 16) & 255, a) << 16) | (straight((v >> 8) & 255, a) << 8) |
            straight(v & 255, a);
    }
    return v;
}
static double sample_wrap(double x, double size, int flip, int clamp) {
    if (clamp) return fmax(0, fmin(size - 1, x));
    double period = floor(x / size), u = x - period * size;
    if (flip && fmod(fabs(period), 2) >= 1) u = size - 1 - u;
    return u;
}
static uint32_t sample_texel(const gp_bitmap* b, int x, int y) {
    uint32_t c;
    memcpy(&c, b->pixels + (ptrdiff_t)y * b->stride + x * 4, 4);
    if (b->format == GP_RGB) c |= 0xff000000;
    if (b->format != GP_PARGB) {
        unsigned a = c >> 24;
        c = (a << 24) | (((((c >> 16) & 255) * a + 127) / 255) << 16) |
            (((((c >> 8) & 255) * a + 127) / 255) << 8) | (((c & 255) * a + 127) / 255);
    }
    return c;
}
static uint32_t sample_pixel(const gp_texture* t, double x, double y) {
    x = t->rect.x + sample_wrap(x, t->rect.w, t->wrap == 1 || t->wrap == 3, t->wrap == 4);
    y = t->rect.y + sample_wrap(y, t->rect.h, t->wrap == 2 || t->wrap == 3, t->wrap == 4);
    const gp_bitmap* b = t->image;
    int ix = fmax(0, fmin(b->width - 1, floor(x)));
    int iy = fmax(0, fmin(b->height - 1, floor(y)));
    return sample_texel(b, ix, iy);
}
uint32_t gp_sample(const gp_texture* t, double x, double y, int nearest) {
    if (!isfinite(x) || !isfinite(y)) return 0;
    if (nearest) return sample_pixel(t, floor(x + 0.5), floor(y + 0.5));
    double ix = floor(x), iy = floor(y), fx = x - ix, fy = y - iy;
    uint32_t c[4] = {sample_pixel(t, ix, iy), sample_pixel(t, ix + 1, iy), sample_pixel(t, ix, iy + 1),
                     sample_pixel(t, ix + 1, iy + 1)};
    uint32_t out = 0;
    for (int k = 0; k < 4; ++k) {
        double a = ((c[0] >> (8 * k)) & 255) * (1 - fx) + ((c[1] >> (8 * k)) & 255) * fx;
        double b = ((c[2] >> (8 * k)) & 255) * (1 - fx) + ((c[3] >> (8 * k)) & 255) * fx;
        out |= (uint32_t)(a * (1 - fy) + b * fy + 0.5) << (8 * k);
    }
    return out;
}
typedef struct {
    int64_t position, step, size, period, origin;
    uint32_t fraction, fraction_step;
    int flip, clamp, limit, exact;
} sample_axis;
static int sample_axis_init(sample_axis* a, double x, double dx, float origin, float size,
                            int flip, int clamp, int limit, int len) {
    const int64_t one = INT64_C(1) << 32;
    if (!isfinite(x) || !isfinite(dx) || fabs(x) > 1e8 || fabs(x + dx * len) > 1e8 ||
        size < 1 || size > 1e8 || fabs(origin) > 1e8)
        return 0;
    *a = (sample_axis){.position = llround(x * one), .step = llround(dx * one),
                      .origin = llround((double)origin * one), .size = llround((double)size * one),
                      .flip = flip, .clamp = clamp, .limit = limit};
    if ((double)a->origin != (double)origin * one) return 0;
    a->exact = (double)a->position == x * one && (double)a->step == dx * one;
    a->fraction = a->position;
    a->fraction_step = a->step;
    a->period = a->size * (flip ? 2 : 1);
    if (!clamp) {
        a->position %= a->period;
        a->step %= a->period;
        if (a->position < 0) a->position += a->period;
        if (a->step < 0) a->step += a->period;
    }
    return 1;
}
static int sample_axis_index(const sample_axis* a, int neighbor) {
    const int64_t one = INT64_C(1) << 32;
    int64_t q = a->position - a->fraction + neighbor * one;
    if (a->clamp) {
        if (q < 0) q = 0;
        if (q > a->size - one) q = a->size - one;
    } else {
        if (q < 0) q += a->period;
        if (q >= a->period) q -= a->period;
        if (a->flip && q >= a->size) q = a->period - one - q;
    }
    int64_t i = (a->origin + q) >> 32;
    return i < 0 ? 0 : i >= a->limit ? a->limit - 1 : i;
}
static void sample_axis_next(sample_axis* a) {
    a->position += a->step;
    if (!a->clamp && a->position >= a->period) a->position -= a->period;
    a->fraction += a->fraction_step;
}
void gp_sample_span(const gp_texture* t, double x, double y, double dx, double dy,
                    int nearest, int len, uint32_t* colors) {
    if (len <= 0) return;
    sample_axis ax, ay;
    double offset = nearest ? 0.5 : 0;
    if (!sample_axis_init(&ax, x + offset, dx, t->rect.x, t->rect.w,
                          t->wrap == 1 || t->wrap == 3, t->wrap == 4, t->image->width, len) ||
        !sample_axis_init(&ay, y + offset, dy, t->rect.y, t->rect.h,
                          t->wrap == 2 || t->wrap == 3, t->wrap == 4, t->image->height, len)) {
        for (int i = 0; i < len; ++i, x += dx, y += dy)
            colors[i] = gp_sample(t, x, y, nearest);
        return;
    }
    for (int i = 0; i < len; ++i, x += dx, y += dy) {
        int x0 = sample_axis_index(&ax, 0), y0 = sample_axis_index(&ay, 0);
        if (nearest || !(ax.fraction | ay.fraction))
            colors[i] = nearest && ((!ax.exact && (ax.fraction < 4096 || ax.fraction > UINT32_MAX - 4096)) ||
                                    (!ay.exact && (ay.fraction < 4096 || ay.fraction > UINT32_MAX - 4096)))
                            ? gp_sample(t, x, y, nearest) : sample_texel(t->image, x0, y0);
        else {
            int x1 = sample_axis_index(&ax, 1), y1 = sample_axis_index(&ay, 1);
            uint32_t c[] = {sample_texel(t->image, x0, y0), sample_texel(t->image, x1, y0),
                            sample_texel(t->image, x0, y1), sample_texel(t->image, x1, y1)};
            unsigned fx = ax.fraction >> 8, fy = ay.fraction >> 8, one = 1 << 24;
            uint32_t color = 0;
            int exact = 0, uncertain = !ax.exact || !ay.exact || (ax.fraction & 255) || (ay.fraction & 255);
            for (int k = 0; k < 4; ++k) {
                unsigned a = ((c[0] >> (8 * k)) & 255) * (one - fx) + ((c[1] >> (8 * k)) & 255) * fx;
                unsigned b = ((c[2] >> (8 * k)) & 255) * (one - fx) + ((c[3] >> (8 * k)) & 255) * fx;
                uint64_t value = (uint64_t)a * (one - fy) + (uint64_t)b * fy + (UINT64_C(1) << 47);
                uint64_t fraction = value & ((UINT64_C(1) << 48) - 1);
                if (uncertain &&
                    (fraction < (UINT64_C(1) << 35) || fraction > (UINT64_C(1) << 48) - (UINT64_C(1) << 35)))
                    exact = 1;
                color |= (uint32_t)(value >> 48) << (8 * k);
            }
            colors[i] = exact ? gp_sample(t, x, y, nearest) : color;
        }
        sample_axis_next(&ax);
        sample_axis_next(&ay);
    }
}
static int stream_call(uint32_t stream, int method, unsigned count, uint32_t* args) {
    uint32_t* table = *(uint32_t**)(uintptr_t)stream;
    uint32_t status;
    return table && table[method] && xp_callv(table[method], &status, count, args) && (int32_t)status >= 0;
}
static int stream_seek(uint32_t stream, unsigned origin, uint64_t* position) {
    uint32_t args[] = {stream, 0, 0, origin, GUEST(position)};
    return stream_call(stream, 5, 5, args);
}
static int stream_read(uint32_t stream, unsigned char** data, int* length) {
    uint32_t stat[18] = {0};
    uint32_t args[] = {stream, GUEST(stat), 1};
    uint64_t size = 0;
    if (stream_call(stream, 12, 3, args))
        memcpy(&size, stat + 2, 8);
    else if (!stream_seek(stream, 2, &size))
        return GP_ERROR;
    if (!size) return GP_UNKNOWN_FORMAT;
    if (size > INT_MAX) return GP_OOM;
    if (!stream_seek(stream, 0, NULL)) return GP_ERROR;
    unsigned char* bytes = malloc(size);
    if (!bytes) return GP_OOM;
    unsigned used = 0;
    while (used < size) {
        uint32_t got = 0;
        uint32_t read_args[] = {stream, GUEST(bytes + used), size - used, GUEST(&got)};
        if (!stream_call(stream, 3, 4, read_args) || got > size - used) {
            free(bytes);
            return GP_ERROR;
        }
        if (!got) break;
        used += got;
    }
    *data = bytes;
    *length = used;
    return GP_OK;
}
FN(GdipLoadImageFromStream) {
    if (!P(0) || !P(1)) return GP_INVALID;
    *(gp_bitmap**)P(1) = NULL;
    unsigned char* bytes = NULL;
    int length = 0, w, h, channels;
    int status = stream_read(A(0), &bytes, &length);
    if (status) return status;
    unsigned char* rgba = stbi_load_from_memory(bytes, length, &w, &h, &channels, 4);
    if (!rgba) {
        free(bytes);
        return GP_UNKNOWN_FORMAT;
    }
    gp_bitmap* b = calloc(1, sizeof *b);
    if (!b) {
        free(bytes);
        stbi_image_free(rgba);
        return GP_OOM;
    }
    *b = (gp_bitmap){
        .kind = GP_BITMAP, .width = w, .height = h, .stride = w * 4, .format = GP_ARGB, .owned = 1, .pixels = rgba};
    gp_guid format = memory_format;
    if (length >= 8 && !memcmp(bytes, "\x89PNG\r\n\x1a\n", 8))
        format.a = 0xb96b3caf;
    else if (length >= 2 && bytes[0] == 0xff && bytes[1] == 0xd8)
        format.a = 0xb96b3cae;
    else if (length >= 2 && !memcmp(bytes, "BM", 2))
        format.a = 0xb96b3cab;
    else if (length >= 6 && (!memcmp(bytes, "GIF87a", 6) || !memcmp(bytes, "GIF89a", 6)))
        format.a = 0xb96b3cb0;
    else
        format.a = 0xb96b3ca9;
    memcpy(b->raw_format, &format, 16);
    free(bytes);
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        unsigned char* p = rgba + i * 4;
        uint32_t argb = ((uint32_t)p[3] << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        memcpy(p, &argb, 4);
    }
    *(gp_bitmap**)P(1) = b;
    return GP_OK;
}
FN(GdipCloneImage) {
    if (!gp_is(P(0), GP_BITMAP) || !P(1)) return GP_INVALID;
    gp_bitmap* b = gp_bitmap_copy(P(0));
    *(gp_bitmap**)P(1) = b;
    return b ? GP_OK : GP_OOM;
}
FN(GdipImageRotateFlip) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP) || A(1) > 7) return GP_INVALID;
    unsigned type = A(1), rotation = type & 3;
    if (!type) return GP_OK;
    int w = rotation & 1 ? b->height : b->width;
    int h = rotation & 1 ? b->width : b->height;
    gp_bitmap* dest = bitmap_new(w, h, b->format);
    if (!dest) return GP_OOM;
    memcpy(dest->raw_format, b->raw_format, 16);
    for (int y = 0; y < b->height; ++y) {
        for (int x = 0; x < b->width; ++x) {
            int dx = x, dy = y;
            if (rotation == 1) {
                dx = b->height - 1 - y;
                dy = x;
            } else if (rotation == 2) {
                dx = b->width - 1 - x;
                dy = b->height - 1 - y;
            } else if (rotation == 3) {
                dx = y;
                dy = b->width - 1 - x;
            }
            if (type & 4) dx = w - 1 - dx;
            memcpy(dest->pixels + (size_t)dy * dest->stride + dx * 4, b->pixels + (ptrdiff_t)y * b->stride + x * 4, 4);
        }
    }
    if (b->owned) free(b->pixels);
    *b = *dest;
    free(dest);
    return GP_OK;
}

typedef struct {
    gp_guid clsid, format;
    uint32_t name, dll, description, extensions, mime, flags, version, count, size, pattern, mask;
} gp_codec;
_Static_assert(sizeof(gp_codec) == 76, "guest ImageCodecInfo layout");
static union {
    gp_codec codec[3];
    unsigned char bytes[1024];
} codecs;
static unsigned codecs_size;
static pthread_once_t codecs_once = PTHREAD_ONCE_INIT;
static uint32_t codec_string(const char* text) {
    uint32_t pointer = GUEST(codecs.bytes + codecs_size);
    uint16_t* wide = (uint16_t*)(codecs.bytes + codecs_size);
    do {
        *wide++ = (unsigned char)*text;
        codecs_size += 2;
    } while (*text++);
    return pointer;
}
static void codecs_init(void) {
    static const char* names[] = {"BMP", "JPEG", "PNG"};
    static const char* extensions[] = {"*.BMP;*.DIB;*.RLE", "*.JPG;*.JPEG;*.JPE;*.JFIF", "*.PNG"};
    static const char* mimes[] = {"image/bmp", "image/jpeg", "image/png"};
    static const unsigned ids[] = {0x557cf400, 0x557cf401, 0x557cf406};
    static const unsigned formats[] = {0xb96b3cab, 0xb96b3cae, 0xb96b3caf};
    static const unsigned char signatures[3][8] = {{'B', 'M'}, {0xff, 0xd8}, {0x89, 'P', 'N', 'G', 13, 10, 26, 10}};
    codecs_size = sizeof codecs.codec;
    for (int i = 0; i < 3; ++i) {
        gp_codec* c = codecs.codec + i;
        c->clsid = (gp_guid){ids[i], 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
        c->format = memory_format;
        c->format.a = formats[i];
        c->name = codec_string(i == 0 ? "Built-in BMP Codec" : i == 1 ? "Built-in JPEG Codec" : "Built-in PNG Codec");
        c->description = codec_string(names[i]);
        c->extensions = codec_string(extensions[i]);
        c->mime = codec_string(mimes[i]);
        c->flags = 0x10007;
        c->version = c->count = 1;
        c->size = i == 2 ? 8 : 2;
        c->pattern = GUEST(codecs.bytes + codecs_size);
        memcpy(codecs.bytes + codecs_size, signatures[i], c->size);
        codecs_size += c->size;
        c->mask = GUEST(codecs.bytes + codecs_size);
        memset(codecs.bytes + codecs_size, 255, c->size);
        codecs_size += c->size;
    }
}
FN(GdipGetImageEncodersSize) {
    if (!P(0) || !P(1)) return GP_INVALID;
    pthread_once(&codecs_once, codecs_init);
    *(uint32_t*)P(0) = 3;
    *(uint32_t*)P(1) = codecs_size;
    return GP_OK;
}
FN(GdipGetImageEncoders) {
    pthread_once(&codecs_once, codecs_init);
    if (A(0) != 3 || A(1) < codecs_size || !P(2)) return GP_INVALID;
    memcpy(P(2), codecs.bytes, codecs_size);
    gp_codec* out = P(2);
    for (int i = 0; i < 3; ++i) {
        uint32_t* field = &out[i].name;
        for (int j = 0; j < 11; ++j) {
            if ((j <= 4 || j >= 9) && field[j]) field[j] += A(2) - GUEST(codecs.bytes);
        }
    }
    return GP_OK;
}
typedef struct {
    int fd, error;
} gp_writer;
static void image_write(void* context, void* bytes, int size) {
    gp_writer* writer = context;
    unsigned char* p = bytes;
    while (size && !writer->error) {
        ssize_t n = write(writer->fd, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0)
            writer->error = 1;
        else {
            p += n;
            size -= n;
        }
    }
}
FN(GdipSaveImageToFile) {
    gp_bitmap* b = P(0);
    if (!gp_is(b, GP_BITMAP) || !P(1) || !P(2)) return GP_INVALID;
    pthread_once(&codecs_once, codecs_init);
    int encoder = 0;
    while (encoder < 3 && memcmp(P(2), &codecs.codec[encoder].clsid, 16))
        ++encoder;
    if (encoder == 3) return GP_UNKNOWN_FORMAT;
    int quality = 75;
    if (P(3)) {
        uint32_t count = *(uint32_t*)P(3);
        if (count > 1024) return GP_INVALID;
        unsigned char* parameter = (unsigned char*)P(3) + 4;
        for (unsigned i = 0; i < count; ++i, parameter += 28) {
            if (memcmp(parameter, &quality_guid, 16)) continue;
            uint32_t* value = (uint32_t*)(parameter + 16);
            if (value[0] != 1 || value[1] != 4 || !value[2]) return GP_INVALID;
            uint32_t q = *(uint32_t*)(uintptr_t)value[2];
            quality = q > 100 ? 100 : q;
        }
    }
    unsigned char* rgba = malloc((size_t)b->width * b->height * 4);
    if (!rgba) return GP_OOM;
    for (int y = 0; y < b->height; ++y) {
        for (int x = 0; x < b->width; ++x) {
            uint32_t c = gp_bitmap_pixel(b, x, y);
            unsigned char* p = rgba + ((size_t)y * b->width + x) * 4;
            p[0] = c >> 16;
            p[1] = c >> 8;
            p[2] = c;
            p[3] = c >> 24;
        }
    }
    char* path = xp_file_path(P(1), 1);
    int fd = path ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    free(path);
    if (fd < 0) {
        free(rgba);
        return GP_WIN32_ERROR;
    }
    gp_writer writer = {fd, 0};
    int ok;
    if (encoder == 0)
        ok = stbi_write_bmp_to_func(image_write, &writer, b->width, b->height, 4, rgba);
    else if (encoder == 1)
        ok = stbi_write_jpg_to_func(image_write, &writer, b->width, b->height, 4, rgba, quality);
    else
        ok = stbi_write_png_to_func(image_write, &writer, b->width, b->height, 4, rgba, b->width * 4);
    if (close(fd)) writer.error = 1;
    free(rgba);
    return ok && !writer.error ? GP_OK : GP_ERROR;
}
FN(GdipRecordMetafileStream) {
    if (P(6)) *(void**)P(6) = NULL;
    return GP_NOT_IMPLEMENTED;
}

xp_win_api gp_image_api[] = {API(GdipLoadImageFromStream, 2),
                             ALIAS(GdipLoadImageFromStreamICM, GdipLoadImageFromStream, 2),
                             API(GdipCloneImage, 2),
                             API(GdipImageRotateFlip, 2),
                             API(GdipGetImageEncodersSize, 2),
                             API(GdipGetImageEncoders, 3),
                             API(GdipSaveImageToFile, 4),
                             API(GdipRecordMetafileStream, 7),
                             END};
