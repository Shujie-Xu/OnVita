#include <windows.h>
#include <gdiplus/gdiplus.h>
#include <gdiplus/gdiplusflat.h>
#include <stdint.h>
#include <string.h>

GpStatus WINGDIPAPI GdipMeasureCharacterRanges(GpGraphics*, const WCHAR*, INT, const GpFont*, const RectF*,
                                               const GpStringFormat*, INT, GpRegion**);

#define CHECK(call)                                                                                                    \
    do {                                                                                                               \
        if ((call) != Ok) return __LINE__;                                                                             \
    } while (0)
#define EXPECT(test)                                                                                                   \
    do {                                                                                                               \
        if (!(test)) return __LINE__;                                                                                  \
    } while (0)
static const BYTE image_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x02, 0x04, 0x03, 0x00, 0x00, 0x00, 0x6f, 0x5a, 0x7b, 0x29, 0x00, 0x00, 0x00, 0x12, 0x50,
    0x4c, 0x54, 0x45, 0xff, 0x00, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00,
    0xff, 0xff, 0x78, 0xfe, 0xb8, 0x7b, 0x00, 0x00, 0x00, 0x01, 0x74, 0x52, 0x4e, 0x53, 0x80, 0xad, 0x5e, 0x5b, 0x46,
    0x00, 0x00, 0x00, 0x0e, 0x49, 0x44, 0x41, 0x54, 0x08, 0xd7, 0x63, 0x10, 0x32, 0x60, 0x70, 0x08, 0x00, 0x00, 0x01,
    0xf0, 0x00, 0xd3, 0x24, 0xa0, 0xe8, 0x77, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
static const BYTE image_jpeg[] = {
    0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,
    0x00, 0xff, 0xdb, 0x00, 0x43, 0x00, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x01, 0x01, 0x01, 0x02, 0x02, 0x02,
    0x02, 0x02, 0x04, 0x03, 0x02, 0x02, 0x02, 0x02, 0x05, 0x04, 0x04, 0x03, 0x04, 0x06, 0x05, 0x06, 0x06, 0x06, 0x05,
    0x06, 0x06, 0x06, 0x07, 0x09, 0x08, 0x06, 0x07, 0x09, 0x07, 0x06, 0x06, 0x08, 0x0b, 0x08, 0x09, 0x0a, 0x0a, 0x0a,
    0x0a, 0x0a, 0x06, 0x08, 0x0b, 0x0c, 0x0b, 0x0a, 0x0c, 0x09, 0x0a, 0x0a, 0x0a, 0xff, 0xdb, 0x00, 0x43, 0x01, 0x02,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x05, 0x03, 0x03, 0x05, 0x0a, 0x07, 0x06, 0x07, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a,
    0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a,
    0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a,
    0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0xff, 0xc0, 0x00, 0x11, 0x08, 0x00, 0x02, 0x00, 0x03, 0x03, 0x01, 0x11, 0x00,
    0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xff, 0xc4, 0x00, 0x14, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0xff, 0xc4, 0x00, 0x1b, 0x10, 0x00, 0x02, 0x03, 0x01, 0x01,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0x01, 0x04, 0x06, 0x05, 0x08, 0x31,
    0xff, 0xc4, 0x00, 0x15, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x08, 0x09, 0xff, 0xc4, 0x00, 0x1d, 0x11, 0x00, 0x03, 0x00, 0x03, 0x00, 0x03, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x12, 0x32, 0xff, 0xda, 0x00,
    0x0c, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3f, 0x00, 0x40, 0x3f, 0xca, 0x3e, 0x5b, 0xd4, 0x68, 0xf4,
    0x7d, 0x2d, 0x37, 0x9a, 0xf0, 0x1d, 0x1b, 0x2a, 0xd8, 0x76, 0xaa, 0x2e, 0xc5, 0xec, 0x75, 0x17, 0x18, 0x57, 0xaf,
    0xd2, 0xb2, 0x84, 0x26, 0x08, 0xd5, 0x33, 0x00, 0xb4, 0xad, 0x6a, 0x01, 0xf8, 0x00, 0xb1, 0x11, 0x88, 0x81, 0x88,
    0x84, 0x2f, 0x83, 0xba, 0x5e, 0x8b, 0x4b, 0xe1, 0x2e, 0x5b, 0x1f, 0x5f, 0x99, 0x58, 0xcd, 0xb5, 0xb8, 0x14, 0x2b,
    0x3a, 0x3a, 0x29, 0xa5, 0xb1, 0x65, 0x6b, 0x50, 0x85, 0x20, 0x17, 0xad, 0x5d, 0xeb, 0x46, 0xfd, 0x3d, 0x1d, 0x9d,
    0x89, 0x66, 0x24, 0xce, 0x0f, 0x76, 0xba, 0xee, 0xb3, 0x9e, 0xf6, 0x5b, 0x71, 0x8b, 0xaa, 0xd8, 0x5f, 0x1e, 0x4d,
    0x2c, 0x0b, 0x14, 0x95, 0x69, 0x35, 0x35, 0xc8, 0xd7, 0x62, 0x5e, 0xf5, 0x2a, 0x8c, 0x01, 0xa5, 0xef, 0x4a, 0x5a,
    0xce, 0x47, 0xd5, 0x2b, 0x47, 0xa3, 0x96, 0x76, 0x62, 0x7f, 0xff, 0xd9};
static const BYTE image_bmp[] = {0x42, 0x4d, 0x4e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00,
                                 0x00, 0x28, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
                                 0x01, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00,
                                 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00,
                                 0x00, 0x00, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00};
static const BYTE image_tga[] = {0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00,
                                 0x02, 0x00, 0x20, 0x28, 0x00, 0x00, 0xff, 0xff, 0x00, 0xff, 0x00, 0xff, 0xff, 0x00,
                                 0x00, 0xff, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0xff, 0x80, 0xff, 0xff, 0x00, 0xff};
static const BYTE image_gif[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0xf0, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x21, 0xf9, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45,
    0x32, 0x2e, 0x30, 0x03, 0x01, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x02,
    0x02, 0x44, 0x01, 0x00, 0x21, 0xf9, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x01, 0x00, 0x80, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3b};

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
                              "compound-caps",
                              "hatch-grid",
                              "hatch-colors",
                              "line-two-point",
                              "line-diagonal",
                              "line-rect-horizontal",
                              "line-rect-vertical",
                              "line-rect-forward",
                              "line-rect-backward",
                              "line-angle-scalable",
                              "line-angle-fixed",
                              "line-blend",
                              "line-linear-blend",
                              "line-sigma-blend",
                              "line-preset",
                              "line-gamma",
                              "line-tile",
                              "line-tile-flip-x",
                              "line-tile-flip-y",
                              "line-tile-flip-xy",
                              "line-rotated",
                              "path-gradient-polygon",
                              "path-gradient-ellipse",
                              "path-gradient-center",
                              "path-gradient-surround",
                              "path-gradient-focus",
                              "path-gradient-blend",
                              "path-gradient-preset",
                              "path-gradient-gamma",
                              "gradient-pen",
                              "hatch-pen",
                              "path-gradient-linear",
                              "path-gradient-sigma",
                              "path-gradient-pen",
                              "image-png",
                              "image-jpeg",
                              "image-bmp",
                              "image-clone",
                              "image-rotate0",
                              "image-rotate90",
                              "image-rotate180",
                              "image-rotate270",
                              "image-flipx",
                              "image-rotate90-flipx",
                              "image-flipy",
                              "image-rotate270-flipx",
                              "image-downscale",
                              "image-parallelogram",
                              "image-nearest",
                              "image-bilinear",
                              "texture-tile",
                              "texture-flipx",
                              "texture-flipy",
                              "texture-flipxy",
                              "texture-clamp",
                              "texture-subrect",
                              "texture-pen",
                              "image-save-reload",
                              "image-gif-first",
                              "image-tga",
                              "image-cropped",
                              "image-world-transform",
                              "region-replace",
                              "region-intersect",
                              "region-union",
                              "region-xor",
                              "region-exclude",
                              "region-complement",
                              "clip-replace",
                              "clip-intersect",
                              "clip-union",
                              "clip-xor",
                              "clip-exclude",
                              "clip-complement",
                              "clip-fill",
                              "clip-stroke",
                              "clip-image",
                              "clip-clear",
                              "clip-rotated",
                              "clip-rotated-xor",
                              "container-transform",
                              "container-clips",
                              "container-end-outer",
                              "region-scans",
#ifdef GD_TEXT_FONT
    "text-default",
    "text-wrap",
    "text-newline",
    "text-unbounded",
#ifdef GD_TEXT_CJK_FONT
    "text-cjk",
#endif
    "text-bold-synthetic",
    "text-italic-synthetic",
    "text-bold-italic",
    "text-underline",
    "text-strikeout",
    "text-gradient",
    "text-path-outline",
    "text-measure",
    "text-ranges",
    "text-private-memory",
    "text-single-bit",
    "text-hint-antialias",
    "text-layout-clip",
    "text-transformed",
    "text-real-bold",
    "text-texture",
    "text-hatch",
    "text-point-units",
#ifdef GD_TEXT_CJK_FONT
    "text-cjk-wrap",
#endif
    "text-private-file",
    "text-empty",
    "text-path-layout-clip",
    "text-clear-type",
#endif
};
__declspec(dllexport) unsigned WINAPI scene_count(void) {
    return sizeof names / sizeof *names;
}
__declspec(dllexport) const char* WINAPI scene_name(unsigned i) {
    return i < scene_count() ? names[i] : NULL;
}

typedef struct {
    const IStreamVtbl* vtable;
    const BYTE* bytes;
    ULONG size, position, chunk;
    int no_stat, fail_read;
} image_stream;
static HRESULT WINAPI image_read(IStream* self, void* out, ULONG count, ULONG* read) {
    image_stream* s = (image_stream*)self;
    if (s->fail_read) return E_FAIL;
    ULONG n = s->size - s->position;
    if (n > count) n = count;
    if (s->chunk && n > s->chunk) n = s->chunk;
    memcpy(out, s->bytes + s->position, n);
    s->position += n;
    if (read) *read = n;
    return n == count ? S_OK : S_FALSE;
}
static HRESULT WINAPI image_seek(IStream* self, LARGE_INTEGER offset, DWORD origin, ULARGE_INTEGER* position) {
    image_stream* s = (image_stream*)self;
    LONGLONG p = offset.QuadPart + (origin == STREAM_SEEK_END ? s->size : origin == STREAM_SEEK_CUR ? s->position : 0);
    if (origin > STREAM_SEEK_END || p < 0 || (ULONGLONG)p > s->size) return E_INVALIDARG;
    s->position = p;
    if (position) position->QuadPart = p;
    return S_OK;
}
static HRESULT WINAPI image_stat(IStream* self, STATSTG* stat, DWORD flags) {
    image_stream* s = (image_stream*)self;
    (void)flags;
    if (s->no_stat) return E_NOTIMPL;
    memset(stat, 0, sizeof *stat);
    stat->type = STGTY_STREAM;
    stat->cbSize.QuadPart = s->size;
    return S_OK;
}
static const IStreamVtbl image_vtable = {.Read = image_read, .Seek = image_seek, .Stat = image_stat};
static image_stream image_memory(const BYTE* bytes, ULONG size) {
    return (image_stream){&image_vtable, bytes, size, 0, 7, 0, 0};
}
static int image_load(unsigned format, GpImage** image) {
    static const BYTE* data[] = {image_png, image_jpeg, image_bmp, image_gif, image_tga};
    static const ULONG sizes[] = {sizeof image_png, sizeof image_jpeg, sizeof image_bmp, sizeof image_gif,
                                  sizeof image_tga};
    image_stream stream = image_memory(data[format], sizes[format]);
    stream.no_stat = format == 1;
    CHECK(GdipLoadImageFromStream((IStream*)&stream, image));
    return 0;
}
static int image_roundtrip(GpImage* image, unsigned codec, GpImage** result) {
    UINT count, size;
    CHECK(GdipGetImageEncodersSize(&count, &size));
    EXPECT(count == 3 && size > count * sizeof(ImageCodecInfo));
    ImageCodecInfo* info = GdipAlloc(size);
    EXPECT(info != NULL);
    CHECK(GdipGetImageEncoders(count, size, info));
    static const DWORD ids[] = {0x557cf400, 0x557cf401, 0x557cf406};
    for (unsigned i = 0; i < count; ++i) {
        EXPECT(sizeof(ImageCodecInfo) == 76 && info[i].Clsid.Data1 == ids[i]);
        EXPECT((BYTE*)info[i].MimeType >= (BYTE*)(info + count) && (BYTE*)info[i].MimeType < (BYTE*)info + size);
        EXPECT(info[i].FilenameExtension && info[i].CodecName && info[i].FormatDescription && info[i].SigCount == 1);
        EXPECT(info[i].SigSize && info[i].SigPattern[0] && info[i].SigMask[0] == 255);
    }
    WCHAR path[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"TEMP", path, MAX_PATH);
    if (!n) {
        path[0] = '/';
        path[1] = 't';
        path[2] = 'm';
        path[3] = 'p';
        n = 4;
    }
    static const WCHAR name[] = L"\\xp-gdiplus-\x56fe.tmp";
    EXPECT(n + sizeof name / sizeof *name < MAX_PATH);
    memcpy(path + n, name, sizeof name);
    ULONG quality = 93;
    EncoderParameters parameters;
    parameters.Count = 1;
    parameters.Parameter[0].Guid = (GUID){0x1d5be4b5, 0xfa4a, 0x452d, {0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb}};
    parameters.Parameter[0].NumberOfValues = 1;
    parameters.Parameter[0].Type = EncoderParameterValueTypeLong;
    parameters.Parameter[0].Value = &quality;
    CHECK(GdipSaveImageToFile(image, path, &info[codec].Clsid, &parameters));
    GdipFree(info);
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    EXPECT(file != INVALID_HANDLE_VALUE);
    BYTE bytes[4096];
    DWORD read;
    EXPECT(ReadFile(file, bytes, sizeof bytes, &read, NULL) && read > 0 && read < sizeof bytes);
    EXPECT(CloseHandle(file));
    EXPECT(DeleteFileW(path));
    image_stream stream = image_memory(bytes, read);
    CHECK(GdipLoadImageFromStreamICM((IStream*)&stream, result));
    return 0;
}
static int image_scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    ULONG_PTR token;
    CHECK(GdiplusStartup(&token, &input, NULL));
    GpBitmap* bitmap;
    GpGraphics* g;
    GpImage* image;
    CHECK(GdipCreateBitmapFromScan0(w, h, stride, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    unsigned format = index == 95 ? 1 : index == 96 ? 2 : index == 118 ? 3 : index == 119 ? 4 : 0;
    int error = image_load(format, &image);
    if (error) return error;
    if (index == 97 || index == 117) {
        GpImage* copy;
        if (index == 97)
            CHECK(GdipCloneImage(image, &copy));
        else {
            error = image_roundtrip(image, 2, &copy);
            if (error) return error;
        }
        CHECK(GdipDisposeImage(image));
        image = copy;
    }
    if (index >= 98 && index <= 105) CHECK(GdipImageRotateFlip(image, (RotateFlipType)(index - 98)));
    if (index >= 110 && index <= 116) {
        GpTexture* texture;
        GpBrush* clone;
        GpPath* path;
        GpMatrix* matrix;
        if (index == 115)
            CHECK(GdipCreateTexture2(image, WrapModeTile, 1, 0, 2, 2, &texture));
        else
            CHECK(GdipCreateTexture(image, index <= 114 ? (GpWrapMode)(index - 110) : WrapModeTile, &texture));
        CHECK(GdipCloneBrush((GpBrush*)texture, &clone));
        CHECK(GdipDeleteBrush((GpBrush*)texture));
        CHECK(GdipCreatePath(FillModeWinding, &path));
        CHECK(GdipCreateMatrix2(6, 0, 0, 6, 8, 8, &matrix));
        CHECK(GdipSetWorldTransform(g, matrix));
        CHECK(GdipDeleteMatrix(matrix));
        if (index == 116) {
            GpPen* pen;
            CHECK(GdipCreatePen2(clone, 2, UnitWorld, &pen));
            CHECK(GdipDeleteBrush(clone));
            CHECK(GdipAddPathLine(path, 0, 1, 7, 6));
            CHECK(GdipDrawPath(g, pen, path));
            CHECK(GdipDeletePen(pen));
        } else {
            CHECK(GdipAddPathRectangle(path, -1, -1, 9, 8));
            CHECK(GdipFillPath(g, clone, path));
            CHECK(GdipDeleteBrush(clone));
        }
        CHECK(GdipDeletePath(path));
    } else if (index == 107 || index == 120) {
        GpPointF points[] = {{15, 7}, {58, 24}, {5, 43}};
        CHECK(GdipDrawImagePointsRect(g, image, points, 3, index == 120 ? 1 : 0, 0, index == 120 ? 2 : 3, 2, UnitPixel,
                                      NULL, NULL, NULL));
    } else if (index == 121) {
        GpMatrix* matrix;
        CHECK(GdipCreateMatrix2(0.8f, 0.3f, -0.2f, 0.8f, 13, 0, &matrix));
        CHECK(GdipSetWorldTransform(g, matrix));
        CHECK(GdipDeleteMatrix(matrix));
        CHECK(GdipDrawImageRect(g, image, 4, 8, 52, 40));
    } else if (index == 106) {
        uint32_t pattern[24 * 16];
        for (unsigned i = 0; i < sizeof pattern / sizeof *pattern; ++i)
            pattern[i] = 0xff000000 | ((i % 24) * 11 << 16) | ((i / 24) * 17 << 8) | (i & 1 ? 255 : 0);
        GpBitmap* large;
        CHECK(GdipCreateBitmapFromScan0(24, 16, 96, PixelFormat32bppARGB, (BYTE*)pattern, &large));
        CHECK(GdipDrawImageRect(g, (GpImage*)large, 5, 5, 12, 8));
        CHECK(GdipDrawImageRect(g, (GpImage*)large, 24, 15, 32, 32));
        CHECK(GdipDisposeImage((GpImage*)large));
    } else {
        if (index == 108) CHECK(GdipSetSmoothingMode(g, SmoothingModeNone));
        UINT iw, ih;
        CHECK(GdipGetImageWidth(image, &iw));
        CHECK(GdipGetImageHeight(image, &ih));
        CHECK(GdipDrawImageRect(g, image, 8, 10, iw * 16, ih * 16));
    }
    CHECK(GdipDisposeImage(image));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GdiplusShutdown(token);
    return 0;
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

static int brush_scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    ULONG_PTR token;
    CHECK(GdiplusStartup(&token, &input, NULL));
    GpBitmap* bitmap;
    GpGraphics* g;
    GpPath* path;
    GpBrush* brush = NULL;
    const REAL positions[] = {0, 0.5f, 1};
    CHECK(GdipCreateBitmapFromScan0(w, h, stride, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    CHECK(GdipCreatePath(FillModeAlternate, &path));
    CHECK(GdipAddPathRectangle(path, 0, 0, 64, 64));
    if (index == 61 || index == 62) {
        for (int style = 0; style < 53; ++style) {
            GpPath* cell;
            GpBrush* hatch;
            ARGB fore = index == 61 ? 0xff000000 : 0xff0000ff, back = index == 61 ? 0xffffffff : 0x40ffff00;
            GpBrush* copy;
            CHECK(GdipCreateHatchBrush(style, fore, back, (GpHatch**)&hatch));
            CHECK(GdipCloneBrush(hatch, &copy));
            CHECK(GdipDeleteBrush(hatch));
            hatch = copy;
            CHECK(GdipCreatePath(FillModeAlternate, &cell));
            CHECK(GdipAddPathRectangle(cell, (style % 8) * 8.0f, (style / 8) * 8.0f, 8, 8));
            CHECK(GdipFillPath(g, hatch, cell));
            CHECK(GdipDeletePath(cell));
            CHECK(GdipDeleteBrush(hatch));
        }
        CHECK(GdipDeletePath(path));
        CHECK(GdipDeleteGraphics(g));
        CHECK(GdipDisposeImage((GpImage*)bitmap));
        GdiplusShutdown(token);
        return 0;
    }
    if (index == 63 || index == 64) {
        GpPointF a = {8, index == 63 ? 32 : 8}, b = {56, index == 63 ? 32 : 56};
        CHECK(GdipCreateLineBrush(&a, &b, 0xffff0000, 0xff0000ff, WrapModeTile, (GpLineGradient**)&brush));
    } else if (index >= 65 && index <= 68) {
        GpRectF rect = {8, 8, 48, 48};
        CHECK(GdipCreateLineBrushFromRect(&rect, 0xffff0000, 0xff0000ff, (LinearGradientMode)(index - 65), WrapModeTile,
                                          (GpLineGradient**)&brush));
    } else if (index == 69 || index == 70) {
        GpRectF rect = {8, 8, 48, 24};
        CHECK(GdipCreateLineBrushFromRectWithAngle(&rect, 0xffff0000, 0xff0000ff, 45, index == 69, WrapModeTile,
                                                   (GpLineGradient**)&brush));
    } else if (index >= 71 && index <= 80) {
        GpPointF a = {8, 32}, b = {56, 32};
        if (index >= 76 && index <= 79) b.X = 40;
        CHECK(GdipCreateLineBrush(&a, &b, 0xffff0000, 0xff0000ff, WrapModeTile, (GpLineGradient**)&brush));
        if (index == 71) {
            const REAL factors[] = {0, 0.9f, 1};
            CHECK(GdipSetLineBlend((GpLineGradient*)brush, factors, positions, 3));
        } else if (index == 72) {
            CHECK(GdipSetLineLinearBlend((GpLineGradient*)brush, 0.25f, 1));
        } else if (index == 73) {
            CHECK(GdipSetLineSigmaBlend((GpLineGradient*)brush, 0.5f, 1));
        } else if (index == 74) {
            const ARGB colors[] = {0xff00ff00, 0xffffff00, 0x80ff00ff};
            CHECK(GdipSetLinePresetBlend((GpLineGradient*)brush, colors, positions, 3));
        } else if (index == 75) {
            CHECK(GdipSetLineGammaCorrection((GpLineGradient*)brush, TRUE));
        } else if (index >= 77 && index <= 79) {
            CHECK(GdipSetLineWrapMode((GpLineGradient*)brush, (GpWrapMode)(index - 76)));
        } else if (index == 80) {
            GpMatrix* matrix;
            CHECK(GdipCreateMatrix(&matrix));
            CHECK(GdipTranslateMatrix(matrix, -32, -32, MatrixOrderAppend));
            CHECK(GdipRotateMatrix(matrix, 30, MatrixOrderAppend));
            CHECK(GdipTranslateMatrix(matrix, 32, 32, MatrixOrderAppend));
            CHECK(GdipSetWorldTransform(g, matrix));
            CHECK(GdipDeleteMatrix(matrix));
        }
    } else if ((index >= 81 && index <= 88) || index == 91 || index == 92) {
        GpPointF points[] = {{32, 6}, {58, 32}, {32, 58}, {6, 32}};
        if (index == 81) {
            points[0] = (GpPointF){4, 4};
            points[1] = (GpPointF){60, 4};
            points[2] = (GpPointF){60, 60};
            points[3] = (GpPointF){4, 20};
        }
        if (index == 82) {
            GpPointF ellipse[] = {{58, 32}, {56, 39}, {50, 45}, {42, 49}, {32, 50}, {22, 49}, {14, 45}, {8, 39},
                                  {6, 32},  {8, 25},  {14, 19}, {22, 15}, {32, 14}, {42, 15}, {50, 19}, {56, 25}};
            CHECK(GdipCreatePathGradient(ellipse, 16, WrapModeClamp, (GpPathGradient**)&brush));
        } else {
            CHECK(GdipCreatePathGradient(points, 4, WrapModeClamp, (GpPathGradient**)&brush));
        }
        INT count = 0;
        CHECK(GdipGetPathGradientPointCount((GpPathGradient*)brush, &count));
        EXPECT(count == (index == 82 ? 16 : 4));
        CHECK(GdipSetPathGradientCenterColor((GpPathGradient*)brush, 0xffffff00));
        if (index == 83) {
            GpPointF center = {20, 20};
            CHECK(GdipSetPathGradientCenterPoint((GpPathGradient*)brush, &center));
        } else if (index == 84) {
            ARGB colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xff000000};
            INT n = 4;
            CHECK(GdipSetPathGradientSurroundColorsWithCount((GpPathGradient*)brush, colors, &n));
            EXPECT(n == 4);
        } else if (index == 85) {
            CHECK(GdipSetPathGradientFocusScales((GpPathGradient*)brush, 0.5f, 0.5f));
        } else if (index == 86) {
            const REAL factors[] = {0, 0.1f, 1};
            CHECK(GdipSetPathGradientBlend((GpPathGradient*)brush, factors, positions, 3));
        } else if (index == 87) {
            const ARGB colors[] = {0xff00ff00, 0xffff0000, 0xff0000ff};
            CHECK(GdipSetPathGradientPresetBlend((GpPathGradient*)brush, colors, positions, 3));
        } else if (index == 88) {
            CHECK(GdipSetPathGradientGammaCorrection((GpPathGradient*)brush, TRUE));
            CHECK(GdipSetCompositingMode(g, CompositingModeSourceCopy));
            CHECK(GdipGraphicsClear(g, 0xff112233));
        } else if (index == 91) {
            CHECK(GdipSetPathGradientLinearBlend((GpPathGradient*)brush, 0.4f, 1));
        } else if (index == 92) {
            CHECK(GdipSetPathGradientSigmaBlend((GpPathGradient*)brush, 0.4f, 1));
        }
    } else {
        GpPen* pen;
        if (index == 89) {
            GpPointF a = {8, 8}, b = {56, 56};
            CHECK(GdipCreateLineBrush(&a, &b, 0xffff0000, 0xff0000ff, WrapModeTile, (GpLineGradient**)&brush));
        } else if (index == 90) {
            CHECK(GdipCreateHatchBrush(HatchStyleDiagonalCross, 0xff008000, 0x40ffffff, (GpHatch**)&brush));
        } else {
            GpPointF boundary[] = {{0, 0}, {64, 0}, {64, 64}, {0, 64}};
            CHECK(GdipCreatePathGradient(boundary, 4, WrapModeClamp, (GpPathGradient**)&brush));
            CHECK(GdipSetPathGradientCenterColor((GpPathGradient*)brush, 0xffff0000));
        }
        CHECK(GdipCreatePen2(brush, 9, UnitPixel, &pen));
        CHECK(GdipDeleteBrush(brush));
        GpPen* copy;
        CHECK(GdipClonePen(pen, &copy));
        CHECK(GdipDeletePen(pen));
        pen = copy;
        CHECK(GdipDeletePath(path));
        CHECK(GdipCreatePath(FillModeAlternate, &path));
        CHECK(GdipAddPathEllipse(path, 10, 10, 44, 44));
        CHECK(GdipDrawPath(g, pen, path));
        CHECK(GdipDeletePen(pen));
        CHECK(GdipDeletePath(path));
        CHECK(GdipDeleteGraphics(g));
        CHECK(GdipDisposeImage((GpImage*)bitmap));
        GdiplusShutdown(token);
        return 0;
    }
    GpBrush* copy;
    CHECK(GdipCloneBrush(brush, &copy));
    CHECK(GdipDeleteBrush(brush));
    brush = copy;
    CHECK(GdipFillPath(g, brush, path));
    if (index == 63) {
        // A 2-point horizontal gradient is constant down each column and averages at its midpoint.
        EXPECT(pixels[10 * w + 32] == pixels[50 * w + 32]);
        unsigned mid = pixels[32 * w + 32];
        EXPECT(abs((int)((mid >> 16) & 255) - 128) <= 3 && abs((int)(mid & 255) - 127) <= 3);
        EXPECT(((pixels[32 * w + 8] >> 16) & 255) > (pixels[32 * w + 8] & 255));
        EXPECT((pixels[32 * w + 55] & 255) > ((pixels[32 * w + 55] >> 16) & 255));
        // Tile wrapping repeats the ramp outside the two points.
        EXPECT(pixels[32 * w + 7] == pixels[32 * w + 55]);
    }
    if (index == 76 || index == 77) {
        // At 1.25 periods, Tile is near red while TileFlipX is near blue.
        unsigned at = pixels[32 * w + 48];
        EXPECT(index == 76 ? ((at >> 16) & 255) > 180 : (at & 255) > 180);
    }
    if (index == 77) {
        EXPECT(((pixels[32 * w + 8] >> 16) & 255) > 250);
        EXPECT((pixels[32 * w + 40] & 255) > 250);
    }
    if (index == 84) {
        EXPECT((pixels[32 * w + 8] >> 24) == 255 && ((pixels[32 * w + 8] >> 8) & 255) < 128);
        EXPECT((pixels[32 * w + 32] & 0xffffff00) == 0xffffff00);
    }
    if (index == 81) {
        EXPECT(pixels[2 * w + 2] == 0);
        // The default center is the arithmetic mean of the four boundary points: (32,22).
        EXPECT(pixels[22 * w + 32] == 0xffffff00);
    }
    if (index == 88) EXPECT(pixels[2 * w + 2] == 0xff112233);
    CHECK(GdipDeleteBrush(brush));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GdiplusShutdown(token);
    return 0;
}

static int region_scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    ULONG_PTR token;
    CHECK(GdiplusStartup(&token, &input, NULL));
    GpBitmap* bitmap;
    GpGraphics* g;
    GpPath* path;
    GpMatrix* matrix;
    GpRegion *a, *b, *infinite;
    GpBrush* brush;
    GpRect ra = {8, 12, 38, 31}, rb = {27, 24, 29, 30};
    CHECK(GdipCreateBitmapFromScan0(w, h, stride, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipCreatePath(FillModeWinding, &path));
    CHECK(GdipCreateMatrix(&matrix));
    CHECK(GdipCreateRegionRectI(&ra, &a));
    CHECK(GdipCreateRegionRectI(&rb, &b));
    CHECK(GdipCreateRegion(&infinite));
    CHECK(GdipGraphicsClear(g, 0xff253142));
    GpPointF start = {0, 0}, end = {w, h};
    CHECK(GdipCreateLineBrush(&start, &end, 0xffffba45, 0xff447bff, WrapModeTileFlipXY, (GpLineGradient**)&brush));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    if (index < 134) {
        if (index < 128) {
            CHECK(GdipCombineRegionRectI(a, &rb, (CombineMode)(index - 122)));
            CHECK(GdipSetClipRegion(g, a, CombineModeReplace));
        } else {
            CHECK(GdipSetClipRegion(g, a, CombineModeReplace));
            CHECK(GdipSetClipRegion(g, b, (CombineMode)(index - 128)));
        }
        CHECK(GdipAddPathRectangle(path, 0, 0, w, h));
        CHECK(GdipFillPath(g, brush, path));
    } else if (index <= 137) {
        CHECK(GdipCombineRegionRectI(a, &rb, CombineModeXor));
        CHECK(GdipSetClipRegion(g, a, CombineModeReplace));
        if (index == 134) {
            CHECK(GdipAddPathEllipse(path, 1.5f, 2.5f, 60, 57.5f));
            CHECK(GdipFillPath(g, brush, path));
        } else if (index == 135) {
            GpPen* pen;
            GpPointF points[] = {{0, 10}, {57.5f, 50}, {2.5f, 47.5f}, {60, 5}};
            CHECK(GdipCreatePen2(brush, 7.5f, UnitWorld, &pen));
            CHECK(GdipSetPenLineJoin(pen, LineJoinRound));
            CHECK(GdipAddPathLine2(path, points, 4));
            CHECK(GdipDrawPath(g, pen, path));
            CHECK(GdipDeletePen(pen));
        } else if (index == 136) {
            GpImage* image;
            int error = image_load(0, &image);
            if (error) return error;
            GpPointF points[] = {{2.5f, 0}, {63, 7.5f}, {-2.5f, 60}};
            CHECK(GdipDrawImagePointsRect(g, image, points, 3, 0, 0, 3, 2, UnitPixel, NULL, NULL, NULL));
            CHECK(GdipDisposeImage(image));
        } else
            CHECK(GdipGraphicsClear(g, 0x6055dd99));
    } else if (index <= 139) {
        GpRect rect = {-20, -14, 40, 28};
        CHECK(GdipCombineRegionRectI(a, &rect, CombineModeReplace));
        CHECK(GdipRotateMatrix(matrix, 32, MatrixOrderAppend));
        CHECK(GdipTranslateMatrix(matrix, 32, 32, MatrixOrderAppend));
        CHECK(GdipSetWorldTransform(g, matrix));
        CHECK(GdipSetClipRegion(g, a, CombineModeReplace));
        if (index == 139) {
            GpRect crossing = {12, 18, 40, 28};
            CHECK(GdipCombineRegionRectI(b, &crossing, CombineModeReplace));
            CHECK(GdipResetWorldTransform(g));
            CHECK(GdipSetClipRegion(g, b, CombineModeXor));
        }
        CHECK(GdipResetWorldTransform(g));
        CHECK(GdipAddPathRectangle(path, 0, 0, w, h));
        CHECK(GdipFillPath(g, brush, path));
    } else if (index <= 142) {
        GraphicsContainer outer, inner;
        CHECK(GdipTranslateMatrix(matrix, 9, 6, MatrixOrderAppend));
        CHECK(GdipSetWorldTransform(g, matrix));
        CHECK(GdipSetClipRegion(g, a, CombineModeReplace));
        CHECK(GdipAddPathRectangle(path, 0, 0, 49, 49));
        CHECK(GdipBeginContainer2(g, &outer));
        if (index == 140) {
            CHECK(GdipSetMatrixElements(matrix, 1, 0, 0, 1, 0, 0));
            CHECK(GdipRotateMatrix(matrix, 25, MatrixOrderAppend));
            CHECK(GdipSetWorldTransform(g, matrix));
            CHECK(GdipFillPath(g, brush, path));
        } else {
            CHECK(GdipSetClipRegion(g, b, CombineModeReplace));
            CHECK(GdipGraphicsClear(g, 0xff3673ab));
        }
        CHECK(GdipBeginContainer2(g, &inner));
        CHECK(GdipSetClipRegion(g, infinite, CombineModeReplace));
        if (index == 142) {
            CHECK(GdipEndContainer(g, outer));
            CHECK(GdipEndContainer(g, inner));
            CHECK(GdipGraphicsClear(g, 0xffefab48));
        } else {
            CHECK(GdipFillPath(g, brush, path));
            CHECK(GdipEndContainer(g, inner));
            CHECK(GdipEndContainer(g, outer));
        }
    } else {
        CHECK(GdipCombineRegionRectI(a, &rb, CombineModeXor));
        CHECK(GdipScaleMatrix(matrix, 0.9f, 0.9f, MatrixOrderAppend));
        UINT count;
        CHECK(GdipGetRegionScansCount(a, &count, matrix));
        GpRectF* scans = malloc(count * sizeof *scans);
        EXPECT(scans != NULL);
        INT actual = 0;
        CHECK(GdipGetRegionScans(a, scans, &actual, matrix));
        for (INT i = 0; i < actual; ++i) {
            GpPath* rect;
            CHECK(GdipCreatePath(FillModeWinding, &rect));
            CHECK(GdipAddPathRectangle(rect, scans[i].X, scans[i].Y, scans[i].Width - 2, scans[i].Height - 2));
            CHECK(GdipFillPath(g, brush, rect));
            CHECK(GdipDeletePath(rect));
        }
        free(scans);
    }
    CHECK(GdipDeleteBrush(brush));
    CHECK(GdipDeleteRegion(a));
    CHECK(GdipDeleteRegion(b));
    CHECK(GdipDeleteRegion(infinite));
    CHECK(GdipDeleteMatrix(matrix));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GdiplusShutdown(token);
    return 0;
}
__declspec(dllexport) int WINAPI missing_font_checks(void) {
    GpFontFamily* family = NULL;
    EXPECT(GdipCreateFontFamilyFromName(L"unregistered", NULL, &family) == FontFamilyNotFound);
    EXPECT(family == NULL);
    return 0;
}
__declspec(dllexport) int WINAPI provider_checks(void) {
    GpFontFamily* family;
    GpFont* font;
    GpBitmap* bitmap;
    GpGraphics* g;
    GpSolidFill* brush;
    uint32_t pixels[32 * 32] = {0};
    CHECK(GdipCreateFontFamilyFromName(L"xp provider", NULL, &family));
    CHECK(GdipCreateFont(family, 10, FontStyleRegular, UnitPixel, &font));
    CHECK(GdipCreateBitmapFromScan0(32, 32, 128, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipCreateSolidFill(0xffffffff, &brush));
    RectF rect = {3, 2, 0, 0}, bounds;
    INT fitted, lines;
    CHECK(GdipMeasureString(g, L"A", -1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(bounds.X == 3 && bounds.Y == 2 && bounds.Width > 9.32f && bounds.Width < 9.35f &&
           bounds.Height == 12);
    EXPECT(fitted == 1 && lines == 1);
    CHECK(GdipDrawString(g, L"A", -1, font, &rect, NULL, (GpBrush*)brush));
    CHECK(GdipDrawString(g, L"A", -1, font, &rect, NULL, (GpBrush*)brush));
    int ink = 0;
    for (int i = 0; i < 32 * 32; ++i)
        ink |= !!pixels[i];
    EXPECT(ink);
    EXPECT(GdipDrawString(g, L"!", -1, font, &rect, NULL, (GpBrush*)brush) == GenericError);
    EXPECT(GdipMeasureString(g, L"?", -1, font, &rect, NULL, &bounds, NULL, NULL) == GenericError);
    CHECK(GdipDrawString(g, L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", -1, font, &rect, NULL,
                         (GpBrush*)brush));
    CHECK(GdipDrawString(g, L"A", -1, font, &rect, NULL, (GpBrush*)brush));
    CHECK(GdipDeleteFont(font));
    CHECK(GdipCreateFont(family, 10, FontStyleBold, UnitPixel, &font));
    CHECK(GdipDeleteFont(font));
    CHECK(GdipDeleteFontFamily(family));
    CHECK(GdipDeleteBrush((GpBrush*)brush));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    return 0;
}
#ifdef GD_TEXT_FONT
#define WIDE_INNER(s) L##s
#define WIDE(s) WIDE_INNER(s)
static int text_private(GpFontFamily** family, int memory) {
    GpFontCollection* collection;
    CHECK(GdipNewPrivateFontCollection(&collection));
    if (memory) {
        HANDLE file =
            CreateFileW(WIDE(GD_TEXT_FONT), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        EXPECT(file != INVALID_HANDLE_VALUE);
        DWORD length = GetFileSize(file, NULL), read;
        BYTE* bytes = HeapAlloc(GetProcessHeap(), 0, length);
        EXPECT(bytes != NULL && ReadFile(file, bytes, length, &read, NULL) && read == length);
        EXPECT(CloseHandle(file));
        CHECK(GdipPrivateAddMemoryFont(collection, bytes, length));
        memset(bytes, 0, length);
        EXPECT(HeapFree(GetProcessHeap(), 0, bytes));
    } else
        CHECK(GdipPrivateAddFontFile(collection, WIDE(GD_TEXT_FONT)));
    CHECK(GdipCreateFontFamilyFromName(L"DejaVu Sans", collection, family));
    CHECK(GdipDeletePrivateFontCollection(&collection));
    EXPECT(collection == NULL);
    return 0;
}
static int text_checks(void) {
    GpFontCollection *installed, *collection;
    GpFontFamily *family, *clone, *families[32];
    INT count, found;
    WCHAR name[32];
    CHECK(GdipNewInstalledFontCollection(&installed));
    CHECK(GdipGetFontCollectionFamilyCount(installed, &count));
    EXPECT(count >= 1 && count < 32);
    CHECK(GdipGetFontCollectionFamilyList(installed, count, families, &found));
    EXPECT(found == count);
    for (int i = 0; i < found; ++i)
        CHECK(GdipDeleteFontFamily(families[i]));
    CHECK(GdipCreateFontFamilyFromName(L"unregistered family", installed, &family));
    CHECK(GdipGetFamilyName(family, name, 0));
    EXPECT(!wcscmp(name, L"DejaVu Sans"));
    CHECK(GdipCloneFontFamily(family, &clone));
    CHECK(GdipDeleteFontFamily(family));
    CHECK(GdipGetFamilyName(clone, name, 0));
    EXPECT(!wcscmp(name, L"DejaVu Sans"));
    CHECK(GdipDeleteFontFamily(clone));
    CHECK(GdipNewPrivateFontCollection(&collection));
    CHECK(GdipGetFontCollectionFamilyCount(collection, &count));
    EXPECT(count == 0);
    CHECK(GdipGetFontCollectionFamilyList(collection, 0, NULL, &found));
    EXPECT(found == 0);
    EXPECT(GdipCreateFontFamilyFromName(L"DejaVu Sans", collection, &family) == FontFamilyNotFound);
    EXPECT(GdipPrivateAddFontFile(collection, L"/xp-font-missing.ttf") == FileNotFound);
    BYTE invalid[16] = {0};
    EXPECT(GdipPrivateAddMemoryFont(collection, invalid, sizeof invalid) == NotTrueTypeFont);
    EXPECT(GdipPrivateAddMemoryFont(collection, NULL, 16) == InvalidParameter);
    EXPECT(GdipPrivateAddMemoryFont(collection, invalid, 0) == InvalidParameter);
    CHECK(GdipDeletePrivateFontCollection(&collection));
    int error = text_private(&family, 1);
    if (error) return error;
    GpFont* font;
    EXPECT(GdipCreateFont(family, 0, 0, UnitPixel, &font) == InvalidParameter);
    EXPECT(GdipCreateFont(family, 12, 0, (Unit)7, &font) == InvalidParameter);
    EXPECT(GdipCreateFont(family, 12, 16, UnitPixel, &font) == InvalidParameter);
    CHECK(GdipCreateFont(family, 12, 0, UnitPixel, &font));
    uint32_t pixels[64 * 64] = {0};
    GpBitmap* bitmap;
    GpGraphics* g;
    GpSolidFill* brush;
    CHECK(GdipCreateBitmapFromScan0(64, 64, 256, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipCreateSolidFill(0xffffffff, &brush));
    GpStringFormat *generic, *format;
    CHECK(GdipStringFormatGetGenericDefault(&generic));
    CHECK(GdipCloneStringFormat(generic, &format));
    CHECK(GdipDeleteStringFormat(generic));
    RectF rect = {2, 3, 0, 0}, bounds, reference;
    INT fitted, lines;
    CHECK(GdipMeasureString(g, L"Ag", -1, font, &rect, generic, &reference, &fitted, &lines));
    EXPECT(fitted == 2 && lines == 1 && reference.Width > 14 && reference.Width < 26 &&
           reference.Height > 12 && reference.Height < 19);
    REAL factors[] = {1, 1, 1, 72.0f / 96, 1.0f / 96, 300.0f / 96, 25.4f / 96};
    for (int unit = 0; unit < 7; ++unit) {
        GpFont* converted;
        CHECK(GdipCreateFont(family, 12 * factors[unit], 0, unit, &converted));
        CHECK(GdipMeasureString(g, L"Ag", -1, converted, &rect, NULL, &bounds, NULL, NULL));
        EXPECT(fabsf(bounds.Width - reference.Width) < 0.01f &&
               fabsf(bounds.Height - reference.Height) < 0.01f);
        CHECK(GdipDeleteFont(converted));
    }
    CHECK(GdipMeasureString(g, L"", -1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(bounds.X == 2 && bounds.Y == 3 && bounds.Width == 0 && bounds.Height == 0 && fitted == 0 &&
           lines == 0);
    CHECK(GdipDrawString(g, L"", 0, font, &rect, NULL, (GpBrush*)brush));
    EXPECT(GdipMeasureString(g, NULL, -1, font, &rect, NULL, &bounds, NULL, NULL) == InvalidParameter);
    EXPECT(GdipMeasureString(g, L"x", -2, font, &rect, NULL, &bounds, NULL, NULL) == InvalidParameter);
    CHECK(GdipMeasureString(g, L"A\r\nB", -1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(fitted == 4 && lines == 2 && fabsf(bounds.Height - reference.Height * 2) < 0.01f);
    CHECK(GdipMeasureString(g,
                            L"A\xd83d\xde00"
                            L"B",
                            -1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(fitted == 4 && lines == 1);
    CHECK(GdipMeasureString(g, L"AB", 1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(fitted == 1 && lines == 1 && bounds.Width < reference.Width);
    rect.Width = 26;
    CHECK(GdipMeasureString(g, L"A A A A", -1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(lines >= 2 && fitted == 7 && bounds.Width <= rect.Width);
    rect.Height = reference.Height;
    CHECK(GdipMeasureString(g, L"A\nB", -1, font, &rect, NULL, &bounds, &fitted, &lines));
    EXPECT(lines == 1 && fitted == 2 && bounds.Height <= rect.Height);
    rect.Width = rect.Height = 0;
    CharacterRange ranges[] = {{0, 1}, {2, 1}, {99, 1}};
    CharacterRange invalid_range = {-1, 2};
    EXPECT(GdipSetStringFormatMeasurableCharacterRanges(format, 33, ranges) == InvalidParameter);
    EXPECT(GdipSetStringFormatMeasurableCharacterRanges(format, 1, &invalid_range) == InvalidParameter);
    CHECK(GdipSetStringFormatMeasurableCharacterRanges(format, 3, ranges));
    GpRegion* regions[3];
    for (int i = 0; i < 3; ++i)
        CHECK(GdipCreateRegion(&regions[i]));
    EXPECT(GdipMeasureCharacterRanges(g, L"A\nB", -1, font, &rect, format, 2, regions) == InvalidParameter);
    CHECK(GdipMeasureCharacterRanges(g, L"A\nB", -1, font, &rect, format, 3, regions));
    CHECK(GdipGetRegionBounds(regions[0], g, &bounds));
    EXPECT(bounds.X > rect.X && bounds.Y == rect.Y && bounds.Width > 0 && bounds.Height == reference.Height);
    CHECK(GdipGetRegionBounds(regions[1], g, &bounds));
    EXPECT(fabsf(bounds.Y - rect.Y - reference.Height) < 0.01f && bounds.Width > 0);
    CHECK(GdipGetRegionBounds(regions[2], g, &bounds));
    EXPECT(bounds.Width == 0 && bounds.Height == 0);
    CHECK(GdipMeasureCharacterRanges(g, L"", 0, font, &rect, format, 3, regions));
    for (int i = 0; i < 3; ++i) {
        CHECK(GdipGetRegionBounds(regions[i], g, &bounds));
        EXPECT(bounds.Width == 0 && bounds.Height == 0);
        CHECK(GdipDeleteRegion(regions[i]));
    }
    GpPath* path;
    CHECK(GdipCreatePath(FillModeAlternate, &path));
    rect = (RectF){3, 4, 12, 8};
    CHECK(GdipAddPathString(path, L"Ag", -1, family, FontStyleBold, 18, &rect, format));
    CHECK(GdipGetPathWorldBounds(path, &bounds, NULL, NULL));
    EXPECT(bounds.X >= rect.X && bounds.Y >= rect.Y &&
           bounds.X + bounds.Width <= rect.X + rect.Width + 0.01f &&
           bounds.Y + bounds.Height <= rect.Y + rect.Height + 0.01f);
    CHECK(GdipAddPathString(path, L"", 0, family, 0, 18, &rect, NULL));
    CHECK(GdipDeletePath(path));
    CHECK(GdipSetStringFormatMeasurableCharacterRanges(format, 0, NULL));
    CHECK(GdipDeleteStringFormat(format));
    CHECK(GdipDeleteFontFamily(family));
    CHECK(GdipDeleteFont(font));
    CHECK(GdipDeleteBrush((GpBrush*)brush));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    return 0;
}
static int text_scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    index -= 144;
#ifndef GD_TEXT_CJK_FONT
    if (index >= 4) ++index;
    if (index >= 23) ++index;
#endif
    GdiplusStartupInput input = {1, NULL, FALSE, FALSE};
    ULONG_PTR token;
    CHECK(GdiplusStartup(&token, &input, NULL));
    GpBitmap* bitmap;
    GpGraphics* g;
    GpFontFamily* family;
    GpFont* font;
    GpStringFormat *generic, *format;
    GpBrush* brush;
    GpPath* path;
    GpPen* pen;
    CHECK(GdipCreateBitmapFromScan0(w, h, stride, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    if ((index >= 5 && index <= 7) || index == 14 || index == 24) {
        int error = text_private(&family, index != 24);
        if (error) return error;
    } else {
        const WCHAR* name = L"DejaVu Sans";
#ifdef GD_TEXT_CJK_FONT
        if (index == 4 || index == 23) name = L"Droid Sans Fallback";
#endif
        CHECK(GdipCreateFontFamilyFromName(name, NULL, &family));
    }
    int style = index == 5 || index == 19 ? FontStyleBold
                : index == 6              ? FontStyleItalic
                : index == 7              ? FontStyleBold | FontStyleItalic
                : index == 8              ? FontStyleUnderline
                : index == 9              ? FontStyleStrikeout
                                          : FontStyleRegular;
    REAL em = index == 1 || index == 2 || index == 12 || index == 13 ? 13 : 22;
    if (index == 4 || index == 23) em = 16;
    CHECK(GdipCreateFont(family, index == 22 ? em * 0.75f : em, style, index == 22 ? UnitPoint : UnitPixel,
                         &font));
    CHECK(GdipStringFormatGetGenericDefault(&generic));
    CHECK(GdipCloneStringFormat(generic, &format));
    CHECK(GdipCreateSolidFill(0xffdf742e, (GpSolidFill**)&brush));
    CHECK(GdipCreatePath(FillModeWinding, &path));
    CHECK(GdipCreatePen1(0xff275782, 1.4f, UnitPixel, &pen));
    RectF rect = {3, 7, 58, 52};
    const WCHAR* string = L"Ag";
    if (index == 1) {
        string = L"one two three four";
        rect.Y = 1;
    }
    if (index == 2) {
        string = L"A\nB\r\nC";
        rect.Y = 1;
    }
    if (index == 3 || index == 22) rect.Width = rect.Height = 0;
    if (index == 4) string = L"\x65e5\x672c\n\x8a9e\x6587";
    if (index == 23) {
        string = L"\x65e5\x672c\x8a9e\x6587\x5b57\x5217";
        rect.Width = 39;
        rect.Y = 1;
    }
    if (index == 25) string = L"";
    if (index == 10) {
        CHECK(GdipDeleteBrush(brush));
        CHECK(GdipCreateLineBrushFromRect(&rect, 0xffff3020, 0xff2050ff, LinearGradientModeHorizontal,
                                          WrapModeTile, (GpLineGradient**)&brush));
    }
    if (index == 20) {
        uint32_t colors[] = {0xff2050ff, 0xffffff20, 0xffffff20, 0xff2050ff};
        GpBitmap* tile;
        CHECK(GdipCreateBitmapFromScan0(2, 2, 8, PixelFormat32bppARGB, (BYTE*)colors, &tile));
        CHECK(GdipDeleteBrush(brush));
        CHECK(GdipCreateTexture((GpImage*)tile, WrapModeTile, (GpTexture**)&brush));
        CHECK(GdipDisposeImage((GpImage*)tile));
    }
    if (index == 21) {
        CHECK(GdipDeleteBrush(brush));
        CHECK(GdipCreateHatchBrush(HatchStyleDiagonalCross, 0xff303030, 0xffffa020, (GpHatch**)&brush));
    }
    if (index == 15) CHECK(GdipSetTextRenderingHint(g, TextRenderingHintSingleBitPerPixel));
    if (index == 16) {
        CHECK(GdipSetSmoothingMode(g, SmoothingModeNone));
        CHECK(GdipSetTextRenderingHint(g, TextRenderingHintAntiAlias));
    }
    if (index == 27) CHECK(GdipSetTextRenderingHint(g, TextRenderingHintClearTypeGridFit));
    if (index == 17 || index == 26) {
        rect.Width = 25;
        rect.Height = 13;
        string = L"Ag wide";
    }
    if (index == 18) {
        GpMatrix* matrix;
        CHECK(GdipCreateMatrix2(0.9f, 0.35f, -0.25f, 1.1f, 13, 0, &matrix));
        CHECK(GdipSetWorldTransform(g, matrix));
        CHECK(GdipDeleteMatrix(matrix));
    }
    if (index == 12 || index == 13) {
        string = L"two words wrap";
        rect.Y = 2;
        RectF measured;
        INT fitted, lines;
        CHECK(GdipMeasureString(g, string, -1, font, &rect, format, &measured, &fitted, &lines));
        EXPECT(lines >= 2 && fitted == 14 && measured.Width <= rect.Width && measured.Height <= rect.Height);
        if (index == 12) {
            CHECK(GdipAddPathRectangle(path, measured.X, measured.Y, measured.Width, measured.Height));
            CHECK(GdipDrawPath(g, pen, path));
        } else {
            CharacterRange ranges[] = {{0, 3}, {4, 5}};
            GpRegion* regions[2];
            CHECK(GdipSetStringFormatMeasurableCharacterRanges(format, 2, ranges));
            for (int i = 0; i < 2; ++i)
                CHECK(GdipCreateRegion(&regions[i]));
            CHECK(GdipMeasureCharacterRanges(g, string, -1, font, &rect, format, 2, regions));
            for (int i = 0; i < 2; ++i) {
                CHECK(GdipGetRegionBounds(regions[i], g, &measured));
                CHECK(GdipAddPathRectangle(path, measured.X, measured.Y, measured.Width, measured.Height));
                CHECK(GdipDeleteRegion(regions[i]));
            }
            CHECK(GdipDrawPath(g, pen, path));
        }
    }
    if (index == 11 || index == 26) {
        CHECK(GdipAddPathString(path, string, -1, family, style, em, &rect, format));
        CHECK(GdipDrawPath(g, pen, path));
        CHECK(GdipFillPath(g, brush, path));
    } else
        CHECK(GdipDrawString(g, string, -1, font, &rect, format, brush));
    if (index == 15)
        for (int i = 0; i < w * h; ++i)
            EXPECT((pixels[i] >> 24) == 0 || (pixels[i] >> 24) == 255);
    if (index == 16 || index == 27) {
        int aa = 0;
        for (int i = 0; i < w * h; ++i)
            aa |= (pixels[i] >> 24) > 0 && (pixels[i] >> 24) < 255;
        EXPECT(aa);
    }
    if (index == 17)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (x < rect.X || x > rect.X + rect.Width || y < rect.Y || y > rect.Y + rect.Height)
                    EXPECT(!pixels[y * w + x]);
    if (index == 25)
        for (int i = 0; i < w * h; ++i)
            EXPECT(!pixels[i]);
    CHECK(GdipDeleteFontFamily(family));
    CHECK(GdipDeleteFont(font));
    CHECK(GdipDeleteStringFormat(format));
    CHECK(GdipDeleteStringFormat(generic));
    CHECK(GdipDeletePen(pen));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteBrush(brush));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GdiplusShutdown(token);
    return 0;
}
#endif
__declspec(dllexport) int WINAPI scene(unsigned index, uint32_t* pixels, int w, int h, int stride) {
    if (index >= scene_count()) return __LINE__;
#ifdef GD_TEXT_FONT
    if (index >= 144) return text_scene(index, pixels, w, h, stride);
#endif
    if (index >= 122) return region_scene(index, pixels, w, h, stride);
    if (index >= 94) return image_scene(index, pixels, w, h, stride);
    if (index >= 61) return brush_scene(index, pixels, w, h, stride);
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

static int image_checks(void) {
    static const uint32_t colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00, 0x80ff00ff, 0xff00ffff};
    GpImage* image;
    for (unsigned format = 0; format < 5; ++format) {
        int error = image_load(format, &image);
        if (error) return error;
        UINT w, h;
        CHECK(GdipGetImageWidth(image, &w));
        CHECK(GdipGetImageHeight(image, &h));
        EXPECT(w == (format == 3 ? 1u : 3u) && h == (format == 3 ? 1u : 2u));
        for (unsigned y = 0; y < h; ++y) {
            for (unsigned x = 0; x < w; ++x) {
                ARGB c;
                CHECK(GdipBitmapGetPixel((GpBitmap*)image, x, y, &c));
                if (format == 1) {
                    uint32_t want = colors[y * 3 + x] | 0xff000000;
                    for (int k = 0; k < 3; ++k) {
                        int delta = ((c >> (k * 8)) & 255) - ((want >> (k * 8)) & 255);
                        EXPECT(delta >= -35 && delta <= 35);
                    }
                } else {
                    uint32_t want = format == 2 ? colors[y * 3 + x] | 0xff000000 : colors[y * 3 + x];
                    EXPECT(c == want);
                }
            }
        }
        CHECK(GdipDisposeImage(image));
    }
    static const BYTE order[8][6] = {{0, 1, 2, 3, 4, 5}, {3, 0, 4, 1, 5, 2}, {5, 4, 3, 2, 1, 0}, {2, 5, 1, 4, 0, 3},
                                     {2, 1, 0, 5, 4, 3}, {0, 3, 1, 4, 2, 5}, {3, 4, 5, 0, 1, 2}, {5, 2, 4, 1, 3, 0}};
    for (unsigned type = 0; type < 8; ++type) {
        uint32_t borrowed[] = {colors[3], colors[4], colors[5], 0x12345678,
                               colors[0], colors[1], colors[2], 0x12345678};
        uint32_t original[8];
        memcpy(original, borrowed, sizeof original);
        GpBitmap* bitmap;
        GpImage* clone;
        ARGB c;
        CHECK(GdipCreateBitmapFromScan0(3, 2, -16, PixelFormat32bppARGB, (BYTE*)(borrowed + 4), &bitmap));
        CHECK(GdipCloneImage((GpImage*)bitmap, &clone));
        borrowed[4] = 0;
        CHECK(GdipBitmapGetPixel((GpBitmap*)clone, 0, 0, &c));
        EXPECT(c == colors[0]);
        borrowed[4] = colors[0];
        CHECK(GdipDisposeImage(clone));
        CHECK(GdipImageRotateFlip((GpImage*)bitmap, (RotateFlipType)type));
        UINT w, h;
        CHECK(GdipGetImageWidth((GpImage*)bitmap, &w));
        CHECK(GdipGetImageHeight((GpImage*)bitmap, &h));
        EXPECT(w == (type & 1 ? 2u : 3u) && h == (type & 1 ? 3u : 2u));
        for (unsigned i = 0; i < 6; ++i) {
            CHECK(GdipBitmapGetPixel(bitmap, i % w, i / w, &c));
            EXPECT(c == colors[order[type][i]]);
        }
        EXPECT(!memcmp(borrowed, original, sizeof borrowed));
        CHECK(GdipDisposeImage((GpImage*)bitmap));
    }
    image_stream stream = image_memory(image_png, 0);
    image = (GpImage*)(uintptr_t)1;
    EXPECT(GdipLoadImageFromStream((IStream*)&stream, &image) == UnknownImageFormat && image == NULL);
    stream = image_memory((const BYTE*)"not an image", 12);
    EXPECT(GdipLoadImageFromStream((IStream*)&stream, &image) == UnknownImageFormat);
    stream = image_memory(image_png, sizeof image_png);
    stream.fail_read = 1;
    EXPECT(GdipLoadImageFromStream((IStream*)&stream, &image) == GenericError);
    EXPECT(GdipLoadImageFromStream(NULL, &image) == InvalidParameter);
    EXPECT(GdipLoadImageFromStream((IStream*)&stream, NULL) == InvalidParameter);
    EXPECT(GdipCloneImage(NULL, &image) == InvalidParameter);
    EXPECT(GdipImageRotateFlip(NULL, RotateNoneFlipX) == InvalidParameter);
    int error = image_load(0, &image);
    if (error) return error;
    EXPECT(GdipImageRotateFlip(image, (RotateFlipType)8) == InvalidParameter);
    for (unsigned codec = 0; codec < 3; ++codec) {
        GpImage* copy;
        error = image_roundtrip(image, codec, &copy);
        if (error) return error;
        if (codec != 1) {
            for (unsigned i = 0; i < 6; ++i) {
                ARGB c;
                CHECK(GdipBitmapGetPixel((GpBitmap*)copy, i % 3, i / 3, &c));
                EXPECT(c == colors[i]);
            }
        }
        CHECK(GdipDisposeImage(copy));
    }
    UINT count, size;
    EXPECT(GdipGetImageEncodersSize(NULL, &size) == InvalidParameter);
    CHECK(GdipGetImageEncodersSize(&count, &size));
    ImageCodecInfo* info = GdipAlloc(size);
    EXPECT(info != NULL);
    EXPECT(GdipGetImageEncoders(count - 1, size, info) == InvalidParameter);
    EXPECT(GdipGetImageEncoders(count, size - 1, info) == InvalidParameter);
    EXPECT(GdipGetImageEncoders(count, size, NULL) == InvalidParameter);
    CHECK(GdipGetImageEncoders(count, size, info));
    GUID unknown = {0};
    EXPECT(GdipSaveImageToFile(image, L"unused", &unknown, NULL) == UnknownImageFormat);
    EXPECT(GdipSaveImageToFile(image, NULL, &info[2].Clsid, NULL) == InvalidParameter);
    EXPECT(GdipSaveImageToFile(image, L"C:\\no-gdiplus-test-directory\\file.png", &info[2].Clsid, NULL) == Win32Error);
    GdipFree(info);
    uint32_t pixels[64] = {0};
    GpBitmap* bitmap;
    GpGraphics* g;
    CHECK(GdipCreateBitmapFromScan0(8, 8, 32, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeNone));
    CHECK(GdipDrawImageRect(g, image, 0, 0, 6, 4));
    EXPECT(pixels[9] == 0x80ff00ff);
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    CHECK(GdipDrawImageRect(g, image, 0, 0, 6, 4));
    EXPECT((pixels[9] >> 24) == 223 && ((pixels[9] >> 16) & 255) == 183 && ((pixels[9] >> 8) & 255) == 146 &&
           (pixels[9] & 255) == 37);
    uint32_t before[64];
    memcpy(before, pixels, sizeof pixels);
    CHECK(GdipDrawImageRect(g, image, 0, 0, 0, 4));
    EXPECT(!memcmp(before, pixels, sizeof pixels));
    EXPECT(GdipDrawImageRect(NULL, image, 0, 0, 6, 4) == InvalidParameter);
    GpPointF points[] = {{0, 0}, {3, 0}, {0, 2}};
    EXPECT(GdipDrawImagePointsRect(g, image, points, 2, 0, 0, 3, 2, UnitPixel, NULL, NULL, NULL) == InvalidParameter);
    EXPECT(GdipDrawImagePointsRect(g, image, points, 3, 0, 0, 3, 2, UnitWorld, NULL, NULL, NULL) == InvalidParameter);
    EXPECT(GdipDrawImagePointsRect(g, image, points, 3, 0, 0, 3, 2, UnitPoint, NULL, NULL, NULL) == NotImplemented);
    EXPECT(GdipDrawImagePointsRect(g, image, points, 3, 0, 0, 3, 2, UnitPixel, (GpImageAttributes*)points, NULL,
                                   NULL) == NotImplemented);
    EXPECT(GdipDrawImagePointsRect(g, image, points, 3, 0, 0, 0, 2, UnitPixel, NULL, NULL, NULL) == InvalidParameter);
    CHECK(
        GdipDrawImagePointsRect(g, image, points, 3, 0, 0, 3, 2, UnitPixel, NULL, (DrawImageAbort)(uintptr_t)1, NULL));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeNone));
    GpPath* path;
    CHECK(GdipCreatePath(FillModeWinding, &path));
    CHECK(GdipAddPathRectangle(path, -1, -1, 10, 10));
    for (int wrap = 0; wrap <= 4; ++wrap) {
        GpTexture* texture;
        CHECK(GdipCreateTexture(image, (GpWrapMode)wrap, &texture));
        CHECK(GdipGraphicsClear(g, 0));
        CHECK(GdipFillPath(g, (GpBrush*)texture, path));
        EXPECT(pixels[3] == (wrap == 1 || wrap == 3 || wrap == 4 ? colors[2] : colors[0]));
        EXPECT(pixels[2 * 8] == (wrap == 2 || wrap == 3 || wrap == 4 ? colors[3] : colors[0]));
        CHECK(GdipDeleteBrush((GpBrush*)texture));
    }
    GpTexture* texture;
    EXPECT(GdipCreateTexture(image, (GpWrapMode)5, &texture) == InvalidParameter);
    EXPECT(GdipCreateTexture2(image, WrapModeTile, 1, 0, 3, 2, &texture) == InvalidParameter);
    EXPECT(GdipCreateTexture2(image, WrapModeTile, 0, 0, 0, 2, &texture) == InvalidParameter);
    CHECK(GdipCreateTexture2(image, WrapModeTile, 1, 0, 2, 2, &texture));
    CHECK(GdipDisposeImage(image));
    GpBrush* clone;
    CHECK(GdipCloneBrush((GpBrush*)texture, &clone));
    CHECK(GdipDeleteBrush((GpBrush*)texture));
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipFillPath(g, clone, path));
    EXPECT(pixels[0] == colors[1] && pixels[9] == colors[5]);
    CHECK(GdipDeleteBrush(clone));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
    GpMetafile* metafile = (GpMetafile*)(uintptr_t)1;
    EXPECT(GdipRecordMetafileStream((IStream*)&stream, NULL, EmfTypeEmfOnly, NULL, MetafileFrameUnitPixel, NULL,
                                    &metafile) == NotImplemented &&
           metafile == NULL);
    return 0;
}
static int region_checks(void) {
    GpMatrix* matrix;
    GpRegion *region, *other, *infinite;
    GpBitmap* bitmap;
    GpGraphics* g;
    GpRect ra = {2, 2, 6, 6}, rb = {5, 5, 6, 6}, zero = {0, 0, 0, 5};
    GpRectF scans[64], bounds;
    UINT count;
    INT actual;
    ARGB pixels[16 * 16], color;
    CHECK(GdipCreateMatrix(&matrix));
    CHECK(GdipCreateRegion(&infinite));
    CHECK(GdipCreateBitmapFromScan0(16, 16, 64, PixelFormat32bppARGB, (BYTE*)pixels, &bitmap));
    CHECK(GdipGetImageGraphicsContext((GpImage*)bitmap, &g));
    EXPECT(GdipCreateRegion(NULL) == InvalidParameter);
    EXPECT(GdipCreateRegionRectI(NULL, &region) == InvalidParameter);
    EXPECT(GdipCreateRegionRectI(&ra, NULL) == InvalidParameter);
    EXPECT(GdipDeleteRegion(NULL) == InvalidParameter);
    EXPECT(GdipGetRegionBounds(NULL, g, &bounds) == InvalidParameter);
    EXPECT(GdipGetRegionBounds(infinite, g, NULL) == InvalidParameter);
    EXPECT(GdipGetRegionScansCount(NULL, &count, matrix) == InvalidParameter);
    EXPECT(GdipGetRegionScansCount(infinite, NULL, matrix) == InvalidParameter);
    EXPECT(GdipGetRegionScansCount(infinite, &count, NULL) == InvalidParameter);
    EXPECT(GdipGetRegionScans(NULL, scans, &actual, matrix) == InvalidParameter);
    EXPECT(GdipGetRegionScans(infinite, scans, NULL, matrix) == InvalidParameter);
    EXPECT(GdipGetRegionScans(infinite, scans, &actual, NULL) == InvalidParameter);
    EXPECT(GdipCombineRegionRectI(infinite, NULL, CombineModeUnion) == InvalidParameter);
    EXPECT(GdipCombineRegionRectI(infinite, &ra, (CombineMode)6) == InvalidParameter);
    EXPECT(GdipSetClipRegion(NULL, infinite, CombineModeReplace) == InvalidParameter);
    EXPECT(GdipSetClipRegion(g, NULL, CombineModeReplace) == InvalidParameter);
    EXPECT(GdipSetClipRegion(g, infinite, (CombineMode)6) == InvalidParameter);
    EXPECT(GdipBeginContainer2(NULL, NULL) == InvalidParameter);
    EXPECT(GdipBeginContainer2(g, NULL) == InvalidParameter);
    EXPECT(GdipEndContainer(NULL, 0) == InvalidParameter);
    CHECK(GdipEndContainer(g, 12345));
    CHECK(GdipGetRegionScansCount(infinite, &count, matrix));
    EXPECT(count == 1);
    CHECK(GdipGetRegionScans(infinite, NULL, &actual, matrix));
    EXPECT(actual == 1);
    CHECK(GdipGetRegionScans(infinite, scans, &actual, matrix));
    EXPECT(scans[0].X == -4194304 && scans[0].Y == -4194304 && scans[0].Width == 8388608 && scans[0].Height == 8388608);
    CHECK(GdipGetRegionBounds(infinite, g, &bounds));
    EXPECT(!memcmp(&bounds, &scans[0], sizeof bounds));
    CHECK(GdipCreateRegionRectI(&zero, &region));
    CHECK(GdipGetRegionScansCount(region, &count, matrix));
    EXPECT(count == 0);
    CHECK(GdipGetRegionBounds(region, g, &bounds));
    EXPECT(bounds.X == 0 && bounds.Y == 0 && bounds.Width == 0 && bounds.Height == 0);
    memset(pixels, 0, sizeof pixels);
    CHECK(GdipSetClipRegion(g, region, CombineModeReplace));
    CHECK(GdipGraphicsClear(g, 0xffffffff));
    EXPECT(pixels[0] == 0 && pixels[255] == 0);
    CHECK(GdipDeleteRegion(region));
    CHECK(GdipCreateRegionRectI(&rb, &other));
    // Integer membership checks independently cover all six operations, including infinite complements.
    for (int baseline = 0; baseline < 2; ++baseline) {
        for (int mode = 0; mode < 6; ++mode) {
            CHECK(GdipCreateRegionRectI(&ra, &region));
            if (baseline) {
                CHECK(GdipDeleteRegion(region));
                CHECK(GdipCreateRegion(&region));
            }
            CHECK(GdipSetClipRegion(g, infinite, CombineModeReplace));
            CHECK(GdipGraphicsClear(g, 0));
            CHECK(GdipSetClipRegion(g, region, CombineModeReplace));
            CHECK(GdipSetClipRegion(g, other, (CombineMode)mode));
            CHECK(GdipGraphicsClear(g, 0xffffffff));
            CHECK(GdipCombineRegionRectI(region, &rb, (CombineMode)mode));
            CHECK(GdipGetRegionScansCount(region, &count, matrix));
            EXPECT(count <= 64);
            actual = 0;
            CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
            EXPECT(actual == (INT)count);
            for (int y = 0; y < 16; ++y) {
                for (int x = 0; x < 16; ++x) {
                    int a = baseline || (x >= 2 && x < 8 && y >= 2 && y < 8);
                    int b = x >= 5 && x < 11 && y >= 5 && y < 11;
                    int expected[] = {b, a && b, a || b, a != b, a && !b, b && !a};
                    int inside = 0;
                    for (INT i = 0; i < actual; ++i) {
                        GpRectF r = scans[i];
                        inside |= x >= r.X && x < r.X + r.Width && y >= r.Y && y < r.Y + r.Height;
                        EXPECT(r.Width > 0 && r.Height > 0);
                        if (i)
                            EXPECT(r.Y > scans[i - 1].Y ||
                                   (r.Y == scans[i - 1].Y && r.X >= scans[i - 1].X + scans[i - 1].Width));
                    }
                    EXPECT(inside == expected[mode]);
                    EXPECT(pixels[y * 16 + x] == (expected[mode] ? 0xffffffff : 0));
                }
            }
            CHECK(GdipDeleteRegion(region));
        }
    }
    CHECK(GdipSetClipRegion(g, infinite, CombineModeReplace));
    // Wine's diagonal five-pixel rectangles stay separate; edge-adjacent full bands merge.
    GpRect first = {0, 0, 5, 5}, second = {5, 5, 5, 5}, bridge = {5, 0, 5, 5};
    CHECK(GdipCreateRegionRectI(&first, &region));
    CHECK(GdipCombineRegionRectI(region, &second, CombineModeUnion));
    actual = 1;
    CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
    EXPECT(actual == 2 && scans[0].X == 0 && scans[0].Y == 0 && scans[0].Width == 5 && scans[0].Height == 5);
    EXPECT(scans[1].X == 5 && scans[1].Y == 5 && scans[1].Width == 5 && scans[1].Height == 5);
    CHECK(GdipCombineRegionRectI(region, &bridge, CombineModeUnion));
    CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
    EXPECT(actual == 2 && scans[0].Width == 10 && scans[0].Height == 5);
    GpRect bottom = {0, 5, 5, 5};
    CHECK(GdipCombineRegionRectI(region, &bottom, CombineModeUnion));
    CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
    EXPECT(actual == 1 && scans[0].X == 0 && scans[0].Y == 0 && scans[0].Width == 10 && scans[0].Height == 10);
    CHECK(GdipCombineRegionRectI(region, &first, CombineModeReplace));
    CHECK(GdipScaleMatrix(matrix, 2, 3, MatrixOrderAppend));
    CHECK(GdipTranslateMatrix(matrix, 10, -4, MatrixOrderAppend));
    CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
    EXPECT(actual == 1 && scans[0].X == 10 && scans[0].Y == -4 && scans[0].Width == 10 && scans[0].Height == 15);
    CHECK(GdipSetWorldTransform(g, matrix));
    CHECK(GdipGetRegionBounds(region, g, &bounds));
    EXPECT(bounds.X == 0 && bounds.Y == 0 && bounds.Width == 5 && bounds.Height == 5);
    CHECK(GdipSetMatrixElements(matrix, -1, 0, 0, -1, 10, 10));
    CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
    EXPECT(actual == 1 && scans[0].X == 5 && scans[0].Y == 5 && scans[0].Width == 5 && scans[0].Height == 5);
    GpRect unit = {0, 0, 1, 1};
    CHECK(GdipCombineRegionRectI(region, &unit, CombineModeReplace));
    static const REAL rounding[][8] = {
        {1.1f, 2.1f, 3.85f, 4.85f, 2, 3, 3, 4},
        {1, 1, 1.5f, 1.5f, 1, 1, 2, 2},
        {1.01f, 1.01f, 1.5f, 1.5f, 1, 1, 2, 2},
        {1.5f, 1.5f, 1.5f, 1.5f, 2, 2, 1, 1}};
    for (unsigned i = 0; i < sizeof rounding / sizeof *rounding; ++i) {
        const REAL* r = rounding[i];
        CHECK(GdipSetMatrixElements(matrix, r[2], 0, 0, r[3], r[0], r[1]));
        CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
        EXPECT(actual == 1 && scans[0].X == r[4] && scans[0].Y == r[5] && scans[0].Width == r[6] && scans[0].Height == r[7]);
    }
    // Rotated clip is fixed in device coordinates, independent of later transforms and smoothing.
    CHECK(GdipResetWorldTransform(g));
    CHECK(GdipGraphicsClear(g, 0));
    GpRect rotated = {-4, -4, 8, 8};
    CHECK(GdipCombineRegionRectI(region, &rotated, CombineModeReplace));
    CHECK(GdipSetMatrixElements(matrix, 1, 0, 0, 1, 0, 0));
    CHECK(GdipRotateMatrix(matrix, 45, MatrixOrderAppend));
    CHECK(GdipTranslateMatrix(matrix, 8, 8, MatrixOrderAppend));
    CHECK(GdipSetWorldTransform(g, matrix));
    CHECK(GdipSetClipRegion(g, region, CombineModeReplace));
    CHECK(GdipResetWorldTransform(g));
    CHECK(GdipSetSmoothingMode(g, SmoothingModeAntiAlias));
    CHECK(GdipGraphicsClear(g, 0x80402010));
    EXPECT(pixels[8 * 16 + 8] == 0x80402010 && pixels[5 * 16 + 8] == 0x80402010);
    EXPECT(pixels[0] == 0 && pixels[1 * 16 + 8] == 0 && pixels[4 * 16 + 4] == 0);
    CHECK(GdipGetRegionScansCount(region, &count, matrix));
    EXPECT(count > 1 && count < 16);
    CHECK(GdipGetRegionScans(region, scans, &actual, matrix));
    EXPECT(actual == (INT)count);
    CHECK(GdipDeleteRegion(region));
    CHECK(GdipDeleteRegion(other));
    CHECK(GdipSetClipRegion(g, infinite, CombineModeReplace));
    CHECK(GdipGraphicsClear(g, 0xffffffff));
    GpPath* path;
    GpBrush* brush;
    CHECK(GdipCreatePath(FillModeWinding, &path));
    CHECK(GdipAddPathRectangle(path, 0, 0, 4, 4));
    CHECK(GdipCreateSolidFill(0x80ff0000, (GpSolidFill**)&brush));
    CHECK(GdipSetCompositingMode(g, CompositingModeSourceCopy));
    CHECK(GdipSetTextRenderingHint(g, TextRenderingHintAntiAlias));
    CHECK(GdipSetMatrixElements(matrix, 1, 0, 0, 1, 4, 3));
    CHECK(GdipSetWorldTransform(g, matrix));
    GraphicsContainer outer, inner;
    CHECK(GdipBeginContainer2(g, &outer));
    CHECK(GdipFillPath(g, brush, path));
    EXPECT(pixels[3 * 16 + 4] == 0xffff7f7f && pixels[2 * 16 + 4] == 0xffffffff);
    CHECK(GdipSetMatrixElements(matrix, 1, 0, 0, 1, 2, 1));
    CHECK(GdipSetWorldTransform(g, matrix));
    CHECK(GdipBeginContainer2(g, &inner));
    CHECK(GdipEndContainer(g, outer));
    CHECK(GdipEndContainer(g, inner));
    CHECK(GdipEndContainer(g, outer));
    CHECK(GdipGraphicsClear(g, 0xffffffff));
    CHECK(GdipFillPath(g, brush, path));
    EXPECT(pixels[4 * 16 + 5] == 0x80ff0000 && pixels[2 * 16 + 4] == 0xffffffff);
    color = pixels[3 * 16 + 4];
    EXPECT((color >> 24) > 128 && (color >> 24) < 255);
    CHECK(GdipResetWorldTransform(g));
    CHECK(GdipCreateRegionRectI(&ra, &region));
    CHECK(GdipSetClipRegion(g, region, CombineModeReplace));
    CHECK(GdipGraphicsClear(g, 0));
    CHECK(GdipBeginContainer2(g, &outer));
    CHECK(GdipSetClipRegion(g, infinite, CombineModeReplace));
    CHECK(GdipGraphicsClear(g, 0xff00ff00));
    EXPECT(pixels[3 * 16 + 3] == 0xff00ff00 && pixels[0] == 0xffffffff);
    CHECK(GdipCreateRegionRectI(&rb, &other));
    CHECK(GdipSetClipRegion(g, other, CombineModeReplace));
    CHECK(GdipBeginContainer2(g, &inner));
    CHECK(GdipSetClipRegion(g, infinite, CombineModeUnion));
    CHECK(GdipGraphicsClear(g, 0xff0000ff));
    EXPECT(pixels[6 * 16 + 6] == 0xff0000ff && pixels[3 * 16 + 3] == 0xff00ff00);
    CHECK(GdipEndContainer(g, outer));
    CHECK(GdipGraphicsClear(g, 0xffaa5500));
    EXPECT(pixels[3 * 16 + 3] == 0xffaa5500 && pixels[9 * 16 + 9] == 0xffffffff);
    CHECK(GdipDeleteRegion(region));
    CHECK(GdipDeleteRegion(other));
    CHECK(GdipDeleteRegion(infinite));
    CHECK(GdipDeleteBrush(brush));
    CHECK(GdipDeletePath(path));
    CHECK(GdipDeleteMatrix(matrix));
    CHECK(GdipBeginContainer2(g, &outer));
    CHECK(GdipBeginContainer2(g, &inner));
    CHECK(GdipDeleteGraphics(g));
    CHECK(GdipDisposeImage((GpImage*)bitmap));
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
    GpBrush* hatch;
    GpBrush* hatch_clone;
    GpBrush* line;
    GpBrush* line_clone;
    GpBrush* gradient;
    GpBrush* gradient_clone;
    GpPointF first = {0, 0}, last = {10, 0}, boundary[] = {{0, 0}, {10, 0}, {0, 10}};
    GpRectF empty = {0, 0, 0, 4};
    CHECK(GdipCreateHatchBrush(HatchStyleCross, 0xff000000, 0xffffffff, (GpHatch**)&hatch));
    EXPECT(GdipCreateHatchBrush(-1, 0, 0, (GpHatch**)&hatch_clone) == InvalidParameter);
    EXPECT(GdipCreateHatchBrush(HatchStyleTotal, 0, 0, (GpHatch**)&hatch_clone) == InvalidParameter);
    EXPECT(GdipCreateHatchBrush(HatchStyleCross, 0, 0, NULL) == InvalidParameter);
    CHECK(GdipCloneBrush(hatch, &hatch_clone));
    CHECK(GdipDeleteBrush(hatch));
    CHECK(GdipDeleteBrush(hatch_clone));
    EXPECT(GdipCreateLineBrush(&first, &first, 0, 0, WrapModeTile, (GpLineGradient**)&line) == OutOfMemory);
    EXPECT(GdipCreateLineBrushFromRect(&empty, 0, 0, LinearGradientModeHorizontal, WrapModeTile,
                                       (GpLineGradient**)&line) == OutOfMemory);
    EXPECT(GdipCreateLineBrushFromRect(&r, 0, 0, LinearGradientModeHorizontal, WrapModeClamp,
                                       (GpLineGradient**)&line) == InvalidParameter);
    CHECK(GdipCreateLineBrush(&first, &last, 0xffff0000, 0xff0000ff, WrapModeTile, (GpLineGradient**)&line));
    CHECK(GdipCloneBrush(line, &line_clone));
    CHECK(GdipDeleteBrush(line));
    EXPECT(GdipSetLineWrapMode((GpLineGradient*)line_clone, WrapModeClamp) == InvalidParameter);
    EXPECT(GdipSetLineBlend((GpLineGradient*)line_clone, NULL, NULL, 0) == InvalidParameter);
    EXPECT(GdipSetLineLinearBlend((GpLineGradient*)line_clone, -1, 1) == InvalidParameter);
    EXPECT(GdipSetLineSigmaBlend((GpLineGradient*)line_clone, 0.5f, 2) == InvalidParameter);
    CHECK(GdipDeleteBrush(line_clone));
    EXPECT(GdipCreatePathGradient(boundary, 0, WrapModeClamp, (GpPathGradient**)&gradient) == InvalidParameter);
    EXPECT(GdipCreatePathGradient(NULL, 3, WrapModeClamp, (GpPathGradient**)&gradient) == InvalidParameter);
    CHECK(GdipCreatePathGradient(boundary, 3, WrapModeClamp, (GpPathGradient**)&gradient));
    CHECK(GdipCloneBrush(gradient, &gradient_clone));
    CHECK(GdipDeleteBrush(gradient));
    EXPECT(GdipSetPathGradientBlend((GpPathGradient*)gradient_clone, NULL, NULL, 0) == InvalidParameter);
    EXPECT(GdipSetPathGradientFocusScales((GpPathGradient*)gradient_clone, 2, 1) == InvalidParameter);
    EXPECT(GdipSetPathGradientCenterPoint((GpPathGradient*)gradient_clone, NULL) == InvalidParameter);
    ARGB colors[] = {0xff000000, 0xffffffff};
    INT count = 4;
    EXPECT(GdipSetPathGradientSurroundColorsWithCount((GpPathGradient*)gradient_clone, colors, &count) ==
           InvalidParameter);
    count = 2;
    CHECK(GdipSetPathGradientSurroundColorsWithCount((GpPathGradient*)gradient_clone, colors, &count));
    EXPECT(count == 2);
    CHECK(GdipDeleteBrush(gradient_clone));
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
    int image_error = image_checks();
    if (image_error) return image_error;
    int region_error = region_checks();
    if (region_error) return region_error;
#ifdef GD_TEXT_FONT
    int text_error = text_checks();
    if (text_error) return text_error;
#endif
    GdiplusShutdown(token);
    return 0;
}
