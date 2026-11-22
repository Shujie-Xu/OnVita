// Workloads shaped like what plugin DLLs do in their hot loops. Built twice: natively, and as an
// x86 blob run by the interpreter. No library calls, no writable globals.
#include <stdint.h>

// Alpha blend, as in layer compositing and software sprite drawing.
static uint32_t blend(uint32_t* dst, const uint32_t* src, int n, int passes) {
    uint32_t sum = 0;
    for (int p = 0; p < passes; ++p)
        for (int i = 0; i < n; ++i) {
            uint32_t s = src[i], d = dst[i], a = s >> 24;
            uint32_t rb = (d & 0xff00ff) + ((((s & 0xff00ff) - (d & 0xff00ff)) * a) >> 8);
            uint32_t g = (d & 0x00ff00) + ((((s & 0x00ff00) - (d & 0x00ff00)) * a) >> 8);
            dst[i] = (rb & 0xff00ff) | (g & 0x00ff00) | 0xff000000;
            sum += dst[i];
        }
    return sum;
}

// Affine textured span fill with bilinear filtering, as in a software mesh renderer.
static uint32_t affine(uint32_t* dst, const uint32_t* tex, int n, int passes) {
    uint32_t sum = 0;  // tex is 256x256, dst is n pixels wide
    for (int p = 0; p < passes; ++p) {
        float u = 3.25f + p, v = 7.5f, du = 0.731f, dv = 0.213f;
        for (int i = 0; i < n; ++i, u += du, v += dv) {
            int iu = (int)u, iv = (int)v;
            float fu = u - iu, fv = v - iv;
            const uint32_t* t = tex + ((iv & 254) << 8) + (iu & 254);
            uint32_t out = 0;
            for (int c = 0; c < 32; c += 8) {
                float top = ((t[0] >> c) & 255) * (1 - fu) + ((t[1] >> c) & 255) * fu;
                float bottom = ((t[256] >> c) & 255) * (1 - fu) + ((t[257] >> c) & 255) * fu;
                out |= (uint32_t)(int)(top * (1 - fv) + bottom * fv) << c;
            }
            dst[i] = out;
            sum += out;
        }
    }
    return sum;
}

// Cascaded biquad filters over 16-bit stereo audio, as in a DSP effect plugin.
static uint32_t biquad(int16_t* pcm, int frames, int passes) {
    uint32_t sum = 0;
    for (int p = 0; p < passes; ++p) {
        float z[2][2][2] = {{{0}}};
        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < 2; ++ch) {
                float x = pcm[2 * i + ch];
                for (int s = 0; s < 2; ++s) {
                    float y = 0.2929f * x + z[ch][s][0];
                    z[ch][s][0] = 0.5858f * x - 0.0001f * y + z[ch][s][1];
                    z[ch][s][1] = 0.2929f * x - 0.1716f * y;
                    x = y;
                }
                int o = (int)x;
                o = o > 32767 ? 32767 : o < -32768 ? -32768 : o;
                pcm[2 * i + ch] = (int16_t)o;
                sum += (uint32_t)o;
            }
    }
    return sum;
}

// Windowed transform by table multiply-accumulate, as in an audio codec's synthesis stage.
static uint32_t synthesis(float* work, int n, int passes) {
    uint32_t sum = 0;  // work holds n inputs, n*? is avoided: the window is the first 64 inputs
    for (int p = 0; p < passes; ++p)
        for (int i = 0; i + 64 <= n; i += 32) {
            float acc = 0;
            for (int k = 0; k < 64; ++k) acc += work[i + k] * work[k];
            sum += (uint32_t)(int)acc;
        }
    return sum;
}

uint32_t k_run(int which, void* a, void* b, int n, int passes) {
    switch (which) {
        case 0: return blend(a, b, n, passes);
        case 1: return affine(a, b, n, passes);
        case 2: return biquad(a, n, passes);
        default: return synthesis(a, n, passes);
    }
}
