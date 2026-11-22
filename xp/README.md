# xp: x86 plugin runtime

Runs the 32-bit Windows DLLs that ship with a Kirikiri game (plugins and decryption modules) inside an
x86 emulator, so the native engine can use them unmodified instead of needing a rewrite per vendor.

| Path | Contents |
| --- | --- |
| `include/xp.h` | Runtime API, retaining the engine's foreign-call ABI. |
| `include/xpk.h`, `src/xpk.cpp` | Host-to-guest interface proxies and callback trampolines. |
| `tools/xpk_generate.py` | SDK interface/callback discovery and typed proxy generation. |
| `src/xp_core.c` | Emulator set-up, traps from guest code into host functions, calls into guest code. |
| `src/xp_pe.c` | PE loader: sections, relocations, imports, exports. |
| `src/xp_win32.c` | System DLL resolution and process services. The other Win32 service tables live in `src/xp_*.c`. |
| `src/xp_box86.c` | Settings and hooks the vendored box86 sources expect. |
| `src/vita/` | Vita only: executable memory for translated code, and the Linux bits box86 assumes. |
| `third_party/box86/` | Interpreter and ARM dynarec from box86 (MIT); see its README for the exact subset and patch. |
| `test/` | Synthetic Win32 DLL fixtures/runner, foreign-call and xpk tests, MSVC plugin/mock host; `bench`: five compute kernels timed natively and as x87 and SSE2 guest code; `insn`: differential instruction test. |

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

### Headless desktop

USER32 keeps windows, classes, menus, input state, and message queues in memory. A window belongs
to its creating guest thread. The owning thread runs its WndProc for synchronous messages, including
cross-thread sends serviced while it pumps its queue. Window timers deliver `WM_TIMER` through
the message queue. The multimedia timer worker handles function and event-set callbacks using the
same monotonic clock. Pending paint is tracked as a bounding rectangle. The virtual display has one
960×544 monitor and 32-bit color.

| Policy | APIs and behavior |
| --- | --- |
| Implemented headlessly | Class registration, window lifecycle and hierarchy, text, long slots, properties, geometry, focus, capture, scroll state, menu and accelerator handles, posted messages, timers, paint invalidation, monitor and device metrics. `MessageBoxA/W` log the text and return the selected default button. |
| Implemented headlessly | PE resource lookup reads the guest module's type, name, and first available language. `LoadStringW`, `LoadCursorW`, `LoadIconA/W` and resource-based `LoadImageW` use these resources. Stock cursors and icons have shared handles. GDI tracks DC selections, colors, bitmap storage, brush and font descriptors, and memory font registrations. `BitBlt` and `FillRect` succeed with valid handles and leave pixels untouched. |
| Implemented headlessly | Registry lookup, mutation, enumeration and metadata use the process-local registry. Advapi32 initializes absolute security descriptors and obtains random bytes from the host. COM provides apartment bookkeeping, task allocation and GUID conversion, including ProgID lookup through the registry. `timeBeginPeriod` and `timeEndPeriod` validate the requested period. |
| Cancelled or unavailable | Modal dialogs return `IDCANCEL` for an existing template. Modeless dialogs return null with `ERROR_CANCELLED`. There is no live dialog for `EndDialog`, `MapDialogRect` or `IsDialogMessageW`. File choosers and popup menus return false with no selection. `CommDlgExtendedError` returns zero. |
| Cancelled or unavailable | Shell browsing, desktop folder and allocator interfaces, PIDL conversion, file info and file icon extraction report failure. `ShellExecuteExW` reports access denied. Display mode changes, screen locking, keyboard translation, hotkeys and device notifications return unavailable or empty results. |
| Cancelled or unavailable | File-based `LoadImageW`, unsupported bitmap formats, non-null region operations, file-based fonts, outline metrics and glyph data return failure. COM class activation reports class-not-registered. Proxy operations, OLE monikers, global-memory streams and the running object table report unavailable interfaces. |
| Aborts loudly | Import calls outside the registered tables still report the DLL and symbol through the missing-import trap. |

The synthetic `xp_win32_window` fixture exercises guest window callbacks and subclassing, queue
waits, timer dispatch and thread initialization, paint validation, menu and DC state, dialog
cancellation, and PE string, cursor and bitmap resources on the ARM and x86 test builds.

### Controllers

`xinput1_1.dll` through `xinput1_4.dll` and `xinput9_1_0.dll` expose their documented named
XInput functions. The host can attach one pad at user index 0 with `xp_set_xinput` and provide
optional vibration. With no connected pad, queries return `ERROR_DEVICE_NOT_CONNECTED`. The
virtual controller reports wired power and no audio endpoints. Keystrokes are generated from
button, trigger, and stick changes observed when the guest polls `XInputGetKeystroke`.

`dinput8.dll!DirectInput8Create` returns an ANSI or Unicode `IDirectInput8` COM interface.
Enumeration succeeds with an empty device list, and opening a device returns
`DIERR_DEVICENOTREG`. Control panel and device configuration calls return `E_NOTIMPL`.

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

## Engine integration

`xp_foreign` retains the owner's `int handler(target, args, result)` ABI: return the number of
stack arguments popped, or -1. `xp_return_real` sets x87 ST0; `xp_is_guest_code` queries the
thread-safe guest-range registry. Calls use per-thread emulator/TLS state and numbered return
traps; failures unwind to the outermost call on that thread. `xp_call`, `xp_callv` and `xp_call_ex`
share one call routine. `xp_call_ex` supplies explicit ECX and an EDX:EAX result for thiscall
virtuals/deleting destructors and 64-bit stream results. Both the ARM dynarec and desktop
interpreter route native targets through the same handler; interpreter checks occur only at entry
and CALL/JMP/RET targets, not per instruction. ARM libraries retain `-marm`.

xpk owns both directions: typed exports, V2Link/exporter, native virtual dispatch and generated
interface/callback proxies, including COM IStream. Register native exports with
`xpk_add_export(signature, function)`, then call `xpk_link(module)` (or pass `xpk_exporter()`
to V2Link). A negative signed V2Link HRESULT is failure; nonnegative results, including
S_FALSE, succeed. `xpk_init()` installs its foreign handler. Exports are compile-time typed `xp_host`
traps; signature lookup happens only at registration/query, not when the export is called.
An engine with extra export types can compile xpk with `XPK_EXPORT_HEADER` defined to its
declarations header (for this engine, `krkrvita/plugin_exports.hpp`); this also instantiates
`XPK_REJECTED` rows. Without that header the standalone mock host keeps those rows rejected.
At initialized interface/callback crossings use
`xpk_to_host(type, value)` and `xpk_to_guest(type, value)` with the signature's type spelling.
Whitespace is ignored; native values pass through and proxies reverse-unwrap. Use `xpk_variant`,
`xpk_closure`, and `xpk_variant_array` for initialized values containing object pointers, with
`into_host=true` on entry to the host and false on entry to the guest. Do not pass constructor,
hidden-return or unwritten output storage to these helpers. Convert outputs only after success.

Generation follows export types, callback typedefs and interface method signatures transitively.
The pinned SDK/engine pair yields **17 interfaces**, including COM IStream, continuous/compact events,
transition providers and handlers, option/image providers and storage listers. The SDK's
`StartTransition` output contract selects a divisible or give-update handler proxy from the
returned update type, only after success. The pinned engine rejects give-update transitions,
but both SDK handler interfaces are supported. Empty SDK declarations for concrete native-class
factory handles resolve to their interface bases, not constructible proxies
of the concrete engine classes. SDK/engine slot differences are matched by method name/signature;
engine-only proxy methods fail loudly. Currently `iTVPScanLineProvider` has four common methods,
four SDK-only scanline methods and two engine-only texture methods. Texture adaptation remains
unsupported; there is no guest-layout native façade in xpk.

Callbacks use process-lifetime runtime host-code trampolines with no fixed slot limit.
Hash maps preserve per-type identity and reverse unwrapping; one typed entry handles each
C++ callback type. A shared assembly entry preserves the host arguments and selects the
trampoline's context in thread-local storage before entering the typed callback.
`xp_host_code` copies host instructions into aligned executable memory, allocated in chunks
under a mutex (separate 1 MiB VM chunks on Vita, leaving the dynarec's block untouched).
Empty input or allocation failure returns null.
The pinned pair provides eight SDK callback typedef spellings (try/finally share a C++ type).
SDK stack signatures are retained, including the one-argument XP3 extraction filter: an extra
trailing engine context is not passed to the old SDK callback. Four graphics callback types are
absent from this pinned SDK and are rejected loudly for guest addresses, rather than passed raw.
Other incompatible callback signatures are likewise unsupported.

Proxy conversion is borrowed: it does not AddRef or adopt the plugin's original storage-media
reference. Forwarded host AddRef/Release pairs track host ownership locally for void/status
Release; the last such Release retires the proxy, even if the plugin retains its own reference.
Count-returning Release retires at guest count zero. Destruct and deleting destructors retire
their proxies. Interfaces without lifetime methods remain borrowed/cached; module-unload teardown
is not implemented. Cache hits remain borrowed and do not acquire references: a borrowed proxy
is valid only while an owner holds a reference, including during concurrent calls.

One reader/writer lock protects the proxy, callback, native-provenance and export registries.
Warm lookups use shared access; registration and retirement use exclusive access. Dispatch
copies its adapter before releasing the lock and never holds it across native or guest calls.
Explicit proxy AddRef/Release accounting is atomic, with retirement re-checked under the lock;
exception state and callback selection are per thread. Callers still own the lifetime and
synchronization of objects, variants, closures and buffers passed concurrently. Registry locking
does not make guest/native object implementations thread-safe or permit concurrent module unload.

An aborted guest call throws on the host. Install `xpk_set_rethrow_hook` to rethrow the engine
marshaller's captured exception before xpk falls back to its generic runtime error. Deleting a
stream proxy cannot throw from its noexcept destructor; call `xpk_rethrow` afterward.
Native exceptions are parked by xpk and retrieved by `xpk_rethrow`; the optional hook handles
additional engine-owned exception parking. Parking keeps the first exception, just as xp keeps
the first abort. Inner boundaries rethrow it without consuming it while `xp_call_depth()` is
nonzero, even if native code catches it. Only the outermost return consumes the exception, so
nested aborts retain the original C++ type/message and the next call starts cleanly.

Native objects cross as raw host pointers, including pointers inside shared variants and closures.
Typed outbound crossings (`to_pointer<I*>`, `xpk_to_guest`, outputs, proxy/callback arguments and
objects inside converted variants/closures) establish native provenance. Proxies unwrap to their
guest pointers before registration; already guest-layout objects also bypass registration (including
aliased shared values converted more than once). At this known-native crossing only, xpk walks Itanium RTTI
from offset-to-top and enumerates generated public interface subobjects, choosing the most derived
generated interface at each address. It precomputes adapters by immutable native vtable identity,
interface and target, bounded by both the native vtable and MSVC slot counts. An adapter invokes
the native virtual method rather than calling the host entry at the guest's MSVC slot index.

Foreign dispatch treats stack `args[0]` and `xp_guest_ecx()` only as integer provenance keys.
Only a stack cdecl/stdcall or ECX thiscall candidate is eligible; exactly one method/source must
match. Unknown receivers, duplicate matching slots and ambiguous sources abort without probing
unknown pointers. There is no numeric pointer heuristic or target-only cache. The warmed path
uses receiver and per-layout target hash lookups, without RTTI, allocation or signature parsing.
Typed re-exposure checks the vtable and replaces stale subobject registrations when it changes;
generated destruction/Destruct and count-returning terminal Release remove the object's records.
Incoming native lookups do not grant provenance. Never-exposed raw pointers discovered only in
shared memory are unsupported and fail clearly: expose a known typed interface first. Destruction
outside the bridge is not observable; native owners must re-expose replacement objects before use.
Interface discovery, proxy/callback creation and layout insertion allocate only on first use;
typed argument enter/leave and warm export/virtual/callback calls need no bridge heap allocation.

## Reproducing the bridge tests

For an existing engine checkout, configure `XPK_ENGINE_SOURCE` to `src/core`. The plugin SDK headers
are fetched at a pinned krkr2 commit by `tools/xpk_sdk.cmake`. No engine sources are vendored.

The standalone integration test fetches Kirikiroid2Yuri
`6e61ce3b81416ceb2be3427a5f0471edefab7151` and krkr2
`dec49af97e174d31059c3ccd7efc700ba3c6b788` with SHA256 verification at build time. It needs Python3,
Clang, lld-link, MinGW Windows headers, and 32-bit C/C++ toolchains:

```sh
cmake -S . -B build-e2e -DXPK_E2E=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_FLAGS="-m32 -msse2" -DCMAKE_CXX_FLAGS="-m32 -msse2" -DCMAKE_ASM_FLAGS=-m32
cmake --build build-e2e --target foreign xpk_test xpk_e2e -j4
build-e2e/test/foreign
build-e2e/xpk_test
build-e2e/xpk_e2e build-e2e/xpk_plugin.dll
python3 test/xpk_generate.py
```

For ARM use the ARM configuration above plus `-DCMAKE_CXX_COMPILER=arm-linux-gnueabihf-g++`,
`-DCMAKE_CXX_FLAGS="$ARM"`, and `-DXPK_E2E=ON`, then prefix each executable with
`qemu-arm -L /usr/arm-linux-gnueabihf`. QEMU validation is not PSV hardware validation.

The mock host uses the production library for exports, exporter/V2Link and native RTTI dispatch.
Tests cover poisoned constructor storage, concrete interface subobjects,
failed CreateNew/callback outputs, storage unregister retirement, new event interfaces,
variants/closures, 10,000 distinct callback trampolines, 64-bit streams and deleting destructors, and exception
hooks. Generator tests compare SDK slots with Clang's MSVC vtable layout dump.

The plugin build first attempts real SDK C++ exceptions. Without an MSVC CRT, missing
`__CxxThrowException`/`__CxxFrameHandler3` symbols trigger the documented throw-to-trap include
shim. Guest C++ exception unwinding is not implemented; native TVPThrowExceptionMessage to host
eTJSError and script try/catch is tested. TJS2 copyright belongs to W.Dee and contributors and
the fetched upstream licenses apply; `test/xpk_tjs.patch` contains standalone build fixes.

Compared with v1, the bridge no longer adds xp_return_pop/xp_return_float/xp_ecx, cached foreign
traps or per-level aborts. Thread state and guest-code range tracking belong to the runtime.
There is no scanline façade or xpk_report target.
