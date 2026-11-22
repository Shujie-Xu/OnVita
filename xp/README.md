# xp: x86 plugin runtime

Runs the 32-bit Windows DLLs that ship with a Kirikiri game (plugins and decryption modules) inside an
x86 emulator, so the native engine can use them unmodified instead of needing a rewrite per vendor.

| Path | Contents |
| --- | --- |
| `include/xp.h` | The whole public interface. |
| `src/xp_core.c` | Emulator set-up, traps from guest code into host functions, calls into guest code. |
| `src/xp_pe.c` | PE loader: sections, relocations, imports, exports. |
| `src/xp_win32.c` | The Win32 functions plugins import. |
| `src/xp_box86.c` | Settings and hooks the vendored box86 sources expect. |
| `src/vita/` | Vita only: executable memory for translated code, and the Linux bits box86 assumes. |
| `third_party/box86/` | Interpreter and ARM dynarec from box86 (MIT); see its README for the exact subset and patch. |
| `test/` | `bench`: four compute kernels timed natively and as guest code. |

## Building

The target must be 32-bit. On ARM the box86 dynarec is built in; on x86 only the interpreter.

```sh
# x86 desktop (interpreter)
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_FLAGS="-m32 -msse2" -DCMAKE_ASM_FLAGS=-m32
# ARM Linux, run with qemu-arm (dynarec)
ARM="-marm -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
cmake -S . -B build-arm -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm \
      -DCMAKE_C_COMPILER=arm-linux-gnueabihf-gcc -DCMAKE_ASM_COMPILER=arm-linux-gnueabihf-gcc \
      -DCMAKE_C_FLAGS="$ARM" -DCMAKE_ASM_FLAGS="$ARM"
# Vita (dynarec)
cmake -S . -B build-vita -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake \
      -DCMAKE_C_FLAGS="$ARM" -DCMAKE_ASM_FLAGS="$ARM"
```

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
