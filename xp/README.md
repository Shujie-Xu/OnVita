# xp: x86 plugin runtime

Runs the 32-bit Windows DLLs that ship with a Kirikiri game (plugins and decryption modules) inside an
x86 emulator, so the native engine can use them unmodified instead of needing a rewrite per vendor.

| Path | Contents |
| --- | --- |
| `include/xp.h` | The whole public interface. |
| `src/xp_core.c` | Emulator set-up, traps from guest code into host functions, calls into guest code. |
| `src/xp_pe.c` | PE loader: sections, relocations, imports, exports. |
| `src/xp_win32.c` | System DLL resolution and process services. The other Win32 service tables live in `src/xp_*.c`. |
| `src/xp_box86.c` | Settings and hooks the vendored box86 sources expect. |
| `src/vita/` | Vita only: executable memory for translated code, and the Linux bits box86 assumes. |
| `third_party/box86/` | Interpreter and ARM dynarec from box86 (MIT); see its README for the exact subset and patch. |
| `test/` | Synthetic Win32 DLL fixtures and their runner; `bench`: five compute kernels timed natively and as x87 and SSE2 guest code; `insn`: differential instruction test. |

## Building

The target must be 32-bit. On ARM the box86 dynarec is built in. The x86 target uses the interpreter.
Python 3 generates the code-page and Unicode tables at build time.

```sh
# x86 desktop (interpreter)
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_FLAGS="-m32 -msse2" -DCMAKE_ASM_FLAGS=-m32
# ARM Linux, run with qemu-arm (dynarec)
ARM="-marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
cmake -S . -B build-arm -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm \
      -DCMAKE_C_COMPILER=arm-linux-gnueabihf-gcc -DCMAKE_ASM_COMPILER=arm-linux-gnueabihf-gcc \
      -DCMAKE_C_FLAGS="$ARM" -DCMAKE_ASM_FLAGS="$ARM" \
      -DCMAKE_CROSSCOMPILING_EMULATOR="qemu-arm;-cpu;cortex-a9;-L;/usr/arm-linux-gnueabihf"
# Vita (dynarec)
cmake -S . -B build-vita -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake \
      -DCMAKE_C_FLAGS="$ARM" -DCMAKE_ASM_FLAGS="$ARM"
```

On either Linux target, install i686 MinGW-w64 GCC, G++, and binutils to build the fixtures, then run
`cmake --build build-host` and `ctest --test-dir build-host --output-on-failure` (or use `build-arm`).
The MinGW C fixture links to MSVCRT. The C++ fixture links libstdc++ and libgcc statically.
With clang and lld-link installed, set `-DXP_XWIN_ROOT=/path/to/splat` to also build the Microsoft
x86 `/MT` fixture using the CRT and SDK libraries extracted by xwin. The DLLs are generated locally
from source. `-DXP_BUILD_WIN32_TESTS=OFF` disables fixture builds.

## Win32 compatibility

`xp_load_file` registers a PE DLL, resolves named and ordinal imports from guest DLLs, runs PE TLS
callbacks and `DllMain`, and pins the result. `xp_load` keeps the caller-supplied resolver and leaves
process attach to its caller. Missing static imports get a trap naming the DLL and symbol.

The runtime implements a subset of Win32. The registry is process-local, no Windows UI or console
is attached, and COM class activation reports class-not-registered. The default ANSI and OEM code
pages are 1252 and 437. Code-page conversion also accepts CP932, CP936, and UTF-8. String ordering
and locale data cover a subset of Windows NLS behavior. Vita uses aligned host memory for virtual
allocations. Page protections are reported through the guest API and have limited host enforcement.
The wait APIs support synchronous waits. APC delivery and overlapped file I/O are unavailable.

## Measured overhead

`test/bench` on a PS Vita (default clock, optimised build), guest time over native time.
The kernels are synthetic stand-ins for plugin hot loops, not real plugins.

| Kernel | Interpreter | Dynarec |
| --- | ---: | ---: |
| Alpha blend, 960x544, 4 passes | 36x | 1.5x |
| Bilinear texture fill, 960x544 | 64x | 2.1x |
| Biquad filters, 4 s stereo 48 kHz | 82x | 2.8x |
| Windowed multiply-accumulate | 91x | 2.7x |

Timings under qemu-arm or Vita3K do not predict these.

The SSE2 guest build and the 16-bit PCM mix kernel have not been timed on a Vita yet. Under qemu-arm (relative
only) the SSE2 build of the mix kernel runs about 4x faster than its x87/scalar build, and the whole SSE2 build
1.1-1.3x faster than the x87 build across runs. `bench` checks every guest result against what a real x86 CPU computes
from the same blob; native C is no reference for x87 code because the compiler rounds differently.

## Instruction coverage

`test/insn` runs about 300 snippets (`test/insn.S`) on 1000 random and edge-case states each and compares
registers, flags, memory, x87 and SIMD state with a real x86 CPU, then checks that divide errors, invalid
opcodes, `HLT`, `INT 3` and wild jumps end in `xp_fail`, on two guest threads at once. Snippets passing (x86 interpreter / ARM dynarec):

| Group | int | cmov | x87 | mmx | sse | sse2 | sse3 | ssse3 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Snippets | 83 | 1 | 30 | 45 | 36 | 85 | 11 | 16 |
| Interpreter (x86) | 83 | 1 | 18 | 45 | 34 | 82 | 11 | 16 |
| Dynarec (qemu-arm) | 77 | 1 | 12 | 45 | 30 | 80 | 11 | 15 |

What still differs, by design: x87 values are doubles (80-bit loads/stores, extended exponents, NaN payloads),
non-default rounding modes, exception flags; on ARM also NEON flush-to-zero for single denormals, ARM default
NaNs, `DIVPS` by reciprocal estimate (1-2 ulp), saturating instead of `0x80000000` out-of-range conversions,
flags left by zero-count `CL` shifts (upstream box86 behaviour), and `PMULHRSW` saturation. `cpuid`
reports MMX, SSE, SSE2 and SSE3, whose remaining differences are only the floating-point edge cases above (a
judgement, not a clean pass), and not SSSE3, the one group with an integer result that differs.

## Memory

Measured on ARM Linux by translating every reachable block of two MinGW-built DLLs (SQLite 3.45 and the
stb_image/stb_vorbis decoders, 894 KB of `.text`): 18,269 blocks, 4.6 MB of ARM code per MB of x86 code, 4.4 MB
of jump tables (256 KB per 64 KB guest page with entry points) and 2.4 MB of block metadata per MB.
The static cost is 1.4 MB, mostly the dynarec's pass state (was 7.3 MB before `MAX_INSTS` was lowered).
On Vita translated code comes from the fixed 8 MB block in `src/vita/exec.c`, in 2 MB chunks that are never
returned; blocks dropped by `xp_invalidate_code` or `FlushInstructionCache` are reused inside them. 8 MB holds
about 1.7 MB of executed guest code, far more than the hot paths of a game's plugins, and all guest threads share
it. Budget about 16 MB in total: the 8 MB block plus 8 MB of heap for tables and metadata.
