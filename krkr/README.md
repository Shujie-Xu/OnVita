# OnVita Kirikiri engine

This directory is OnVita's Kirikiri engine. It is a modified copy of
[Kirikiri Vita](https://github.com/shoui520/Kirikiri-Vita) at commit
`8497d89ef825e84029ffae6f4aa45cdcc3b0fc9e` (MIT, see `LICENSE`), which builds the
[Kirikiroid2Yuri](https://github.com/YuriSizuku/Kirikiroid2Yuri) Kirikiri engine for the PS Vita. OnVita's changes add
loading of a game's own x86 plugin DLLs through `../xp` (`src/engine/x86/`), reduced-size image
decoding, streamed audio and launching from the OnVita game list.

The engine sources fetched at build time are GPL-3.0, so the built engine and OnVita's changes in this
directory are distributed under GPL-3.0 (see `COPYING`). Files taken from Kirikiri Vita keep their MIT notice.

## Enigma Virtual Box localisations

Keep the packed `.exe` and any `.pck` files beside the game's original files. OnVita
probes executables and packages in that directory and overlays their `%DEFAULT FOLDER%`
files on the game's loose files and XP3 entries, before Yuri's ordinary storage
search. Packages override embedded files; for duplicates at the same level, the
container with the latest EVB build timestamp wins, with filename as a tie-breaker.
The containers are opened read-only. Other virtual roots, package masks, registry
entries, and executable code are not emulated.

When the mounted files include both a top-level `krkrpatch.dll` and files
under `Project/`, OnVita also looks in that patch root without loading the DLL.
Ordinary requests use only the filename: `scn.xp3>scenario/intro.ks` tries
`Project/intro.ks`, not `Project/scenario/intro.ks`. A PIMG resource such as
`psb://system.pimg/title.tlg` instead tries `Project/system/title.tlg`.
ASCII case is folded; other UTF-16 characters are preserved. Patch-root matches
win over ordinary EVB paths. A miss continues the normal search. OnVita also
lists patch basenames on the game's directory and XP3 auto paths so newly added
files are discoverable.

Lookup reference: jszhtian's [Krkrpatch_UPD stream hook](https://github.com/jszhtian/Re_Call/blob/be0af1b32e3abfccbd768a2d731d180bddc76d67/Eden%20Project/game%20tools/Fragment-master/Krkrpatch_UPD/Dll1/TVPHook.cpp)
in the MIT-licensed [Re_Call](https://github.com/jszhtian/Re_Call/blob/be0af1b32e3abfccbd768a2d731d180bddc76d67/LICENSE)
backup. OnVita implements the lookup independently; it does not run the updater.

EVB packages start with `EVB\0`; embedded containers put the same header near the
start of the PE's `.enigma1` section (not the loader in `.enigma2`). The header
precedes a depth-first tree of UTF-16LE names and child counts. EVB 7.80 stores
payloads inline with the file records; the newer layout places them consecutively
after the tree. The reader indexes offsets and sizes without reading payloads into
memory. Stored entries seek directly; compressed entries use an aPLib block table
and decode one block at a time. On the first seek past unvisited blocks, the reader
decodes those blocks to learn their uncompressed offsets.

Format references: [Enigma Virtual Box](https://enigmaprotector.com/en/aboutvb.html)
and its bundled Packaging help, [evbunpack](https://github.com/mos9527/evbunpack)
(file layouts and fixtures), [EVB Extractor](https://github.com/EVBExtractor/evb-extractor)
(inline layout), and [aPLib](https://github.com/snemes/aplib) (bitstream).
The reader was implemented independently. Desktop tests cover synthetic inline,
separate-table, and package layouts. The desktop tool verified stored entries in
evbunpack's x86/x64 fixtures for 7.80, 9.70, 10.70, 10.80 and 11.00, and a 6 MiB
compressed entry in both an x64 executable and a package generated with EVB 11.30
Build 20250428 under Wine. No game files or third-party binaries are included.

To list a sample's paths, offsets, sizes and compression on a desktop, run from
the repository root (C++20 compiler, no engine or SDK dependencies):

```sh
c++ -std=c++20 -O2 -I krkr/include krkr/src/engine/evb_archive.cpp \
  krkr/tests/test_evb.cpp -o krkrvita-evb
./krkrvita-evb "/path/to/localisation.exe"
./krkrvita-evb "/path/to/update.pck"
```

The test executable also accepts `--self-test` or
`--verify CONTAINER ENTRY_PATH ORIGINAL_FILE` to compare a generated entry against its input.

The rest of this file is the upstream README.

## Logs

`ux0:data/krkrvita/engine.log` receives every engine log line, including the KAG
parser's scenario lines, macros and calls, which are logged for every game.
Lines are kept in memory and a background thread appends them to the file every
200 ms; important lines and message boxes are written at once. After a crash the
last 200 ms of ordinary lines can be missing. `boot-status.txt` in the same
directory is still written synchronously, one stage per line.

Desktop check of the sink against stubbed Vita calls: 400,000 lines from two
threads arrived complete and in order in 15 writes. Not measured on a Vita.

## Reduced-resolution bitmaps

A game whose canvas is larger than the 960x544 display stores every bitmap at
`min(960 / width, 544 / height)` of its size (1920x1080: one half, so a
full-screen layer keeps 960x540 pixels). Canvases that fit the display use
scale 1 and create plain upstream textures.

The scale boundary is the software render manager
(`src/engine/vita/logical_texture.inc`, wired in by `cmake/YuriBackend.cmake`).
`tTVPSoftwareTexture2D_logical` reports the logical size to layers, scripts
and plugins and keeps only the physical pixels. `OperateRect`,
`OperateTriangles` and `OperatePerspective` map their logical rectangles and
points onto those pixels, so copy, stretch, affine, operate, fill, colour,
piled copy, transitions, provinces and masks need no per-call code. The scale
follows the canvas: a bitmap made while the canvas had another size (RIDDLE
JOKER creates 34 of them, full-screen layers included, while its primary layer
is 1920x1440 for 0.9 s before it becomes 1920x1080) is reduced again to the
current scale the next time it is used, once, instead of being resampled on
every draw. A reduced bitmap stays reduced if the canvas later fits the
display. An input still stored at another scale than the target is resampled
into a temporary tile of the destination size. Loaded images and JPEGs are
decoded straight to the reduced size, and the window presents the physical
surface. Text is laid out
and rasterised at the physical font size and blended into the physical pixels;
`getTextWidth` and other metrics stay logical.

Direct pixel access (`mainImageBuffer`, `mainImageBufferForWrite`,
`mainImageBufferPitch`, `GetScanLineForRead/Write` used by native and x86
plugins) gets a logical-size shadow expanded from the physical pixels. The
shadow lives until the next render operation on that bitmap, which folds any
writes back with the same box filter and frees it. While it exists the bitmap
costs its full logical size plus the reduced size; a plugin that keeps a
buffer pointer across render operations reads a released shadow. `getMainPixel`
and `setMainPixel` address the physical pixel under the logical point
without a shadow. Asking only for the pitch does not expand one: `drawText`
does that for every target before drawing into the physical pixels, and on a
1920x648 RIDDLE JOKER layer the expansion cost about 70 ms per call, 3 s in
one step. Detail finer than one physical pixel is lost: a pixel set
and read back through the shadow round-trips, but after the next render it
reads the box average of its block.

Verification:

- Desktop (host harness on the generated Vita sources,
  `scripts/run-texture-aliasing-harness.sh` with
  `KRKRVITA_HARNESS_TEST=tests/test_yuri_logical_bitmaps.cpp` and
  `KRKRVITA_HARNESS_FONT` set to a TrueType font): one 1920x1080 scene drawn
  at scale 1 and at 1/2. Compared with the scale-1 frame box-reduced to
  960x540, the scene outside text has PSNR 63.6 dB (mean difference 0.02 per
  channel); the text line differs by design because its glyphs are
  rasterised at 24 px instead of being shrunk from 48 px. The retail layer set
  (6 x 1920x1440, 20 x 1920x648, 2 x 3840x360) needs 42.2 MB instead of
  168.8 MB. With `-O2 -g` on one x86-64 VM over four runs, a composited
  frame took 2.3-3.5 ms instead of 11.4-13.7 ms, and alpha-compositing 20
  message layers 12.7-20.6 ms instead of 52-83 ms.
- `tests/fixtures/logical-bitmaps/startup.tjs` is the same scene as a TJS
  project for the engine; it records its checks in the data directory. It
  needs a Vita build to run.
- Vita: the engine compiles and links with VitaSDK 2026.08.
- PSV, one scenario (RIDDLE JOKER, cold start, New Game, 30 dialogue advances
  3 s apart, default CPU clock), measured with the `-perf=yes` stage timers
  of the `claude/krkr-perf` branch plus a temporary counter of draws between
  bitmaps of different scales; three runs without the change, two with it.
  Those draws went from 665-746 (4.0-4.2 s) to none, all rendering from
  10.8-11.3 s to 8.7-8.8 s, and busy event-loop time from 67.3-68.2 s to
  65.5-65.7 s. Boot to the title and to the first line took as long as before
  (205 s and 71 s). The final screens are identical, also with this branch
  built without the timers. The remaining 2.9 s of resampled copies are
  rectangles whose reduced source and target round to sizes one pixel apart. Memory was not measured: by the sizes involved, each
  1920x1440 layer moved from 17/45 to 1/2 grows from 1.6 MB to 2.8 MB, and
  holds a logical-size shadow (11 MB) while it is reduced again. The host
  harness above was not rerun for this change: built with GCC on macOS it
  crashes in its font stub with or without it.

## Stage timers

Start the engine with `-perf=yes` (one line in the game folder's `krkr_args`)
and `ux0:data/krkrvita/boot-status.txt` gets a line every five seconds:

```text
vita-perf loops=139 presented=73 presses=12 run_ms=2986 run_max_ms=1097 present_ms=166 system=139/2979ms events=139/409ms idle=134/1749ms continuous=15/120ms update=134/621ms image_load=4/0ms archive_read=3/15ms text=68/108ms render=2633/808ms resampled_copy=238/242ms expand=68/19ms reduce=4/1ms
```

`loops` and `presented` count event-loop iterations and presented frames,
`presses` the button presses and touches since start, `run_ms` and
`run_max_ms` the total and the longest `Application::Run`, `present_ms` the
upload and presentation. The other fields are calls/time:

- `system`: the system tick inside `Application::Run`, which delivers events
  and then does housekeeping. Within it, as `TVPDeliverAllEvents` splits them:
  `events` (input, timer and script events), `idle` (idle-priority events),
  `continuous` (per-frame handlers: KAG, transitions, actions) and `update`
  (the windows' layer composition).
- Inside those: `image_load` (Kirikiri graphic loads, decoding and cache hits
  included), `archive_read` (XP3 reads on any thread, audio streams,
  decompression and filters included) and `text` (drawing text into bitmaps).
- On reduced bitmaps: `render` (all render operations), `resampled_copy` (the
  1:1 copies among them whose reduced source and target rectangles differ in
  size), `expand` (a bitmap copied out for direct pixel access) and `reduce`
  (logical pixels filtered down: loaded images and written shadows). A game
  whose canvas fits the display has no reduced bitmaps, so these stay zero.

Nested stages overlap their parents. Without the option each timed stage costs
one branch. The line above is from RIDDLE JOKER on a PSV (444 MHz). Before the
graphic cache below, over its 30 dialogue advances (one run) `system` took 74.4 s: `events` 34.4 s, `idle`
24.2 s, `update` 13.2 s, `continuous` 1.4 s; graphic loads took 14.2 s and text
1.0 s, so about 35 s of event time is script execution and other work in the
handlers.

After each button press or touch the option also writes a line about what the
player sees:

```text
vita-response first_frame_ms=125 settled_ms=3189 frames=34 fps=10.8 longest_gap_ms=1471
```

`first_frame_ms` is the time to the first changed frame, `settled_ms` the time
until frames stop changing for a second (or the next press comes), `frames` and
`fps` the frames and their rate in between, `longest_gap_ms` the longest wait
between two frames. A press is seen at the start of the next loop iteration,
so a long `Application::Run` delays it by up to `run_max_ms` before this clock
starts. The controller is read from the system's last 64 samples (about a
second), so a press released while the engine is busy is still delivered.

When one `Application::Run` takes a quarter second or more, the option also
writes its stage times (`vita-slow run_ms=1184 idle=1079ms ...`). With
`-perf=script` instead of `-perf=yes` each of those lines is followed by the
eight script functions and native members with the most own time in that run
(`vita-slow-tjs own_ms=528 total_ms=535 calls=2 kaglayer.tjs(1) function
loadImages`). A native member is named by its callback's offset from
`TJSCreateNativeClassMethod` (`native method +1234567`): add the offset to that
function's address in the unstripped ELF (`arm-vita-eabi-nm -C`) and look the
sum up with `arm-vita-eabi-addr2line -Cf`. Script timing costs enough to show (with script functions alone,
text played at 6.3 instead of 7.6-7.8 frames per second), so `-perf=yes` leaves
it off and its numbers stay comparable.

The same RIDDLE JOKER scenario (30 presses 3 s apart), two runs each with
`-perf=yes`, before and after the graphic cache, the controller history and
the bitmap fallback below: frames presented in the window went from 831-835 to
946-992; presses that got a `vita-response` line from 21-23 to 28-29 (by
`presses`, at least 29 of 30 were seen); text played at a median 10.8-11.6
instead of 7.6-7.8 frames per second; the longest wait between two frames
after a press fell from a median 1.46 s to 0.94-1.02 s (worst 2.1-2.2 s
instead of 2.9-3.2 s); tap to first line took 27 s instead of 32-33 s. The
first changed frame came slightly later, after a median 153-154 ms instead of
136-140 ms.

## Graphic cache and bitmap memory

Kirikiri sizes its graphic cache from the physical memory it detects. On the
Vita that comes out as none, so an image is decoded again every time a script
loads it. In RIDDLE JOKER the message window frame (`psb://window.pimg/11486.tlg`)
was decoded 45 times in 30 advances, about 280 ms each. With `-gclim=auto` (the
default) the Vita now gets a 16 MiB cache, enabled from the start; scripts can
still lower or disable it with `System.graphicCacheLimit`. The cache stays
under 12 MiB in that scenario, and the frame loads in under a millisecond
after the first time. When a bitmap allocation fails, the engine's compact
event empties the cache before the retry. Screenshots 4 s after each of 12
presses, with and without the cache, show the same lines identically.

Bitmaps of 1 MiB or more go to USER_RW memblocks, smaller ones to the fixed
newlib heap. At VitaSDK's default 128 MiB the heap was nearly full during play
(121-125 MiB used in every run) while the kernel never had less than 80 MiB
free, so the heap is now 160 MiB (the crash below). In two of three runs
with the cache, a bitmap failed in the heap and again after the cache was
emptied (981,640 bytes in the run that traced it); the other logged a script
exception while resizing a layer. A small bitmap that the heap refuses now goes to a memblock as well. The
two runs measured with that change had no failed allocation, so the fallback
itself has not run on the PSV yet.

The same detection puts the Vita in Kirikiri's lowest memory tier, which also
caps every TJS object's member table at one bucket (`TJSObjectHashBitsLimit
= 0`): each member lookup walks a chain through all of the object's members.
Lifting the cap to the desktop default gave every small object a table of empty
slots and ran the heap out (`std::bad_alloc` within 30 advances). Instead the
periodic rehash sizes each table at two to four members per bucket, which
costs about what the chain does, and objects with fewer than four members
keep one bucket. The heap peak over 120 advances stayed within 1 MiB of the
build before.

Measured on the PSV (RIDDLE JOKER, 30 advances 3 s apart, two runs each, PR 47
build first): frames presented 946-992 → 1040-1049; first frame after a press
153 ms → 133 ms (median); longest gap after a press 0.94-1.02 s → 0.90-0.91 s
(median); text frame rate 10.8-11.6 → 11.3-13.1 (median); shadow expansions
about 850 → 23. Over 120 advances (one run each) presses with a gap over 2 s
went from 8 to 4. Screenshots every third press match the PR 47 build through
press 24; the PR 47 run crashed before press 27 (below), so later lines were
not compared.

Long runs on both builds sometimes ended in `C2-12828-1`: the audio decode
thread reads a voice through the XP3 extraction filter, the filter's script
engine for that thread is created on first use, its script raises
`TJS::eTJSScriptError`, and nothing on the thread catches it. Logging the error
on the PSV gave `Insufficient memory` at line 137 of the filter script, with
124 MiB of the 128 MiB heap in use. Each filter engine takes 0.5-0.8 MiB of
heap, and a run creates five or six. With the heap at 160 MiB this build
finished two 120-press runs without a crash, one with `-perf=yes` and one with
`-perf=script`, the setting both crashed 120-press runs used: the heap peaked
at 131 and 126 MiB, no small bitmap spilled into a memblock (ten earlier runs
had), and the kernel kept at least 57 MiB free. In each run at least one large
bitmap found no memblock above the 32 MiB reserve and went into the heap
instead, as the fallback intends. Two clean runs do not prove the crash is
gone; it happened in three of about forty measurement runs before.

The lexer's reserved-word table is shared by every script engine, and TJS's
member lookup moves a member it finds deep in a chain to the front. The filter
engines compile on reader threads while the main thread compiles too, so the
lexer now looks words up without reordering (found by reading the source; not
seen on the PSV).

Glyph metrics (advance and draw rect) are cached in one process-wide table of
2048 entries (120 KiB, outside the heap), keyed by the shared FreeType face,
the character, the face options and the pixel height. Before, only the
bundled MS Gothic face had a per-face cache, `getGlyphDrawRect` had none, and
the rasterizer recreates its face whenever the font name changes, which threw
that cache away. A hit returns what a fresh `FT_Load_Glyph` leaves in the slot,
and the original rounding applies to it; failed loads are not cached. Measured
on the PSV (30 presses, two runs each, PR 48 build first): text frame rate
11.1-11.5 → 12.9-13.5 (median), longest gap after a press 898-959 ms →
825-844 ms (median), presses with a gap over 2 s 1 and 1 → 0 and 0. With the
heap change as well: 12.4-13.4 fps, 809-841 ms, 1 and 0. Screenshots every
third press match the build before these changes except the voice playback
bar.

A KAGEX scenario (`.scn`) is a PSB that `PSBFile` turns into TJS dictionaries
and arrays all at once. RIDDLE JOKER's first one has about 300,000 nodes and
245,000 keys and strings, but only a few thousand distinct ones, since a PSB
stores each once and refers to it by index. `PSBFile` now converts each
distinct key and string to a TJS string once and shares it, and sets members
through the shared string's hash. Measured on the PSV (8 presses, PR 49 build
first): the wait from the first press to the first dialogue 8.1 and 8.0 s →
6.6, 6.6 and 6.3 s; screenshots match except timing and the voice bar. Most of
what remains is building the tree (reading about 0.25 s, parsing 0.6 s,
creating 96,000 dictionaries and arrays about 1.2 s, setting their members
about 1.3 s), which only building it on demand would remove.

Yuri's NEON pixel loops (`visual/ARM/tvpgl_arm.cpp`) load 8 pixels from each
buffer per step and stall on every cache miss, since the PSV's Cortex-A9
does not fetch ahead on its own. The build now prefetches 64 pixels ahead in
the one-source, two-source, transition and in-place loops. Measured on the
PSV with a startup benchmark (one 960x540 buffer, one thread): alpha blend
44 → 12-15 ms, colour copy 22-37 → 12-15 ms, overlay 44 → 14-15 ms, against
8-9 ms for `memcpy`. In RIDDLE JOKER full-screen blends are most of the render
time. Over 30 presses (two runs each, PR 50 build first), render time fell
27.8 and 27.2 s → 21.3 and 20.4 s, the text frame rate rose 13.7 and 13.1 →
15.1 and 14.4 fps (median), and the longest gap after a press fell 849 and
848 ms → 757 and 774 ms (median). Screenshots every third press match the
build before.

A 1:1 copy between reduced bitmaps could still be resampled. A logical span
maps to physical pixels from its own origin, so the source and destination
spans of one copy could differ by a pixel. affineCopy of an untransformed
layer went through points mapped as doubles and truncated. Yuri mapped the
stretch mode scripts ask for, `stFastLinear` (bilinear in Kirikiri), to
OpenCV's `INTER_AREA`, which took 7-25 ms on the PSV for a copy of about
100x100 at such a ratio and 0.56 s for 960x540 to 959x539. Now:
- a single input at the target's scale and of the destination's logical size
  takes the destination's physical size, as several inputs already did;
- two triangles that only move a whole-pixel rectangle take the rectangle
  path;
- `stFastLinear` maps to `INTER_LINEAR`.

Over 30 presses (two runs each, PR 51 build first):
- resampled copies took 8.2 and 7.9 s, now none;
- render time fell 21.3 and 20.4 s → 14.4 and 14.0 s;
- the text frame rate rose 15.1 and 14.4 → 15.8 and 15.7 fps (median);
- the longest gap after a press fell 757 and 774 ms → 738 and 728 ms (median).

Screenshots show the same scenes, with the button bar and text edges
up to a pixel apart (no longer squeezed by a pixel and blurred). From the
24th press on, the dialogue is a line ahead: text finishes sooner, so more of
the presses (3 s apart) advance instead of completing a line.

Script timers now fire on time. The main loop slept out each 60 Hz frame, so
an event posted by the timer thread waited until the next loop. KAG scripts
re-arm one-shot timers from the handler, so each period grew by that wait:
in RIDDLE JOKER a 40 ms animation timer fired every 52 ms (96 times per 5 s,
the screen changing as often). Windows wakes the message loop on
`PostMessage`; now a post from another thread ends the Vita loop's wait the
same way. The 40 ms timer fires 110-113 times per 5 s (25 Hz is its own
limit), and a scene left alone shows 111 frames per 5 s instead of 96. Over 30
presses (two runs each, PR 52 build first):
- frames shown rose 2220 and 2337 → 3052 and 2894;
- the text frame rate rose 15.8 and 15.7 → 18.2 and 18.3 fps (median);
- the longest gap after a press stayed at 738 and 728 → 794 and 726 ms
  (median); it is script and image loading work, not waiting.

Screenshots every third press match the build before.

Each text line draws about 500 small software blits (mostly the dialogue
window, 64x29-pixel tiles at half scale), so per-row overhead outweighs the
pixel work. Every row asked `RenderTaskPool::in_worker_context()`, a
`thread_local` that the Vita toolchain emulates through
`__emutls_get_address`: about 0.8 us per call, against 0.14 us to fetch the
row and 1.3 us to blend 20 pixels (PSV, 10 000 calls). The pool now counts
split draws in a plain atomic and reads the thread flag only while one runs;
single-lane blits, the common case, skip it. Over 30 presses (two runs each,
PR 53 build first):
- render time fell 14.6 and 15.2 → 13.9 and 13.9 s (about 23 ms a press,
  as the per-row measurement predicts);
- the text frame rate rose 18.2 and 18.3 → 19.3 and 19.1 fps (median);
- the longest gap after a press stayed at 794 and 726 → 744 and 694 ms
  (median); rendering is only ~120 ms of it.

Screenshots every third press match the build before.

Games that link PackinOne, a bundle of wamsoft plug-ins, got its scriptsEx
part as x86 code under the dynarec. A per-instruction timer in the TJS VM
showed where each press's pause went: the heaviest KAG text functions ran
only tens of bytecode instructions, and one of them, `Scripts.clone` on a
tag, took 23-42 ms per call (profiling build), several calls per line. After PackinOne loads,
the engine now links the native scriptsEx port (KrKr2-Next), which replaces
those Scripts members; the bundle's `loadDataPack` stays, since the port's
is a stub that returns an empty dictionary (the other members are full ports).
A clone takes 2-2.5 ms in the same profiling build. Over 30
presses (two runs each, PR 54 build first):
- the longest gap after a press fell 744 and 694 → 551 and 548 ms (median);
- presses with a gap over 0.5 s fell 24 and 23 → 16 and 17;
- the per-line `idle` stall fell 610 and 579 → 410 and 448 ms (median);
- the text frame rate rose 19.3 and 19.1 → 20.0 and 20.8 fps (median).

Screenshots every third press show the same scenes; the faster build is
sometimes a line ahead.

Mid-game, the main thread ran at about half the speed it had at boot: a
register-only loop took 395 ms instead of 184 ms on each of the three cores,
at the same 444 MHz clock. VitaSDK's pthread-embedded implements its
cancellable wait (`sem_wait`, which condition variables and barriers use) as
a loop that checks the cancel flag and re-waits with a 500 us timeout, so
every blocked thread woke 2000 times a second. RIDDLE JOKER keeps about 40
threads waiting (the two render workers, OpenAL's playback thread and ~37
unnamed pthreads), each using ~27 ms of CPU a second while idle. Nothing in
the engine calls `pthread_cancel` (libstdc++ only takes its address to detect
threads), so the link now wraps that wait with the library's own
non-cancellable pend: one blocking `sceKernelWaitSema` with the same timeout
and results. In a diagnostic build (one-second sample with the main thread
asleep), waiting threads then used under 7 ms a second (OpenAL playback,
which mixes audio, 84 ms), and the loop took 191 ms mid-game. Over 30 presses (two runs each, PR 55 build first):
- the longest gap after a press fell 551 and 548 → 332 and 328 ms (median);
- presses with a gap over 0.5 s fell 16 and 17 → 5 and 5;
- the text frame rate rose 20.0 and 20.8 → 23.2 and 23.3 fps (median), and
  its minimum 2.6 and 2.9 → 21.9 and 21.7 fps;
- main-thread busy time fell 55.9 and 54.8 → 35.9 and 35.8 s (image loads
  2.5 and 2.5 → 1.3 and 1.3 s, render 14.7 and 14.4 → 10.9 and 10.5 s);
- the first press to dialogue took 12 s instead of 20 and 19 s.

Screenshots every third press show the same scenes; the faster build is
sometimes a line ahead.

On the PSV `std::chrono::steady_clock::now()` goes through newlib's
`clock_gettime` and costs about 6.4 us a call, against 0.7 us for
`sceKernelGetProcessTimeWide` (boot micro-loop, 20000 calls each). A
`-perf=yes` stage timer cost 13 us, and the render stage alone is timed about
2400 times a press, so the timers inflated what they measured. The stage
timers, the `-perf=script` profiler and the x86 runtime's `GetTickCount`,
`QueryPerformanceCounter` and `timeGetTime` now read
`sceKernelGetProcessTimeWide`. Over 30 presses with `-perf=yes` (two runs
each, PR 56 build first):
- the longest gap after a press fell 332 and 328 → 313 and 310 ms (median);
- presses with a gap over 0.5 s fell 5 and 5 → 4 and 4;
- main-thread busy time fell 35.9 and 35.8 → 34.2 and 34.2 s.

Without `-perf` the engine's own clock already used
`sceKernelGetProcessTimeWide`; there the change only affects x86 plug-ins'
time calls.

A new TJS instance shares its class's functions and properties instead of
copying them, but only those the engine recognised as its own (TJS code and
native class members). Functions and properties from plug-ins were copied
into every instance, each copy taking a reference. For an x86 plug-in that
reference crosses into the emulator, about 4.6 us for each AddRef and again
for each Release, and RIDDLE JOKER's x86 plug-ins add members to classes
that are instantiated on every press. Any class member that answers
`instanceof "Function"` or `"Property"` without a bound receiver is now
shared too (`YuriClassMembers.patch`, `test_plugin_members`). Over 30
presses with `-perf=yes` (PR 58 build: two runs; this build: three):
- AddRef calls on x86 objects fell from about 173k to about 65k (counted
  once each with a temporary counter build);
- the longest gap after a press fell 313 and 310 → 280, 294 and 280 ms
  (median);
- main-thread busy time fell 34.2 and 34.2 → 33.5, 33.6 and 33.6 s;
- `idle`-stage time fell 6.97 and 6.99 → 6.47, 6.51 and 6.52 s.

Screenshots every third press match the PR 58 build.

The PSV's memory card reads about 13.6 MB/s whatever the request size (16 MB
read once each in 16 KiB to 4 MiB requests at boot: 11.9 MB/s at 16 KiB,
13.2 at 64 KiB, 13.6 from 256 KiB up; a repeat read is not cached). A
`PSBFile` load reads the whole file, but `psb://` resources kept only their
offset, so opening an image of the file just loaded read it from the card a
second time. RIDDLE JOKER's first event CG, a 3.4 MB `.pimg`, was read whole
and then its 3 MB base layer again (221 ms). The bytes of the last loaded PSB
file that has images, up to 8 MiB, are now held until the next such load,
and its resources are served in place. The resource table is now locked,
since `System.touchImages` opens images on the asynchronous loader's thread.
Over 30 presses with `-perf=yes` (PR 59 build: three runs; this build: two):
- the `.pimg` is read once (temporary per-file read log);
- the frame that loads the CG fell 975, 988 and 975 → 719 and 714 ms; frames
  of 0.6 s or more total 4.22, 4.23 and 4.21 → 3.96 and 3.96 s;
- peak heap use rose 113.9 → 116.6 and 117.2 MB;
- the longest gap after a press is about the same (280, 280, 294 → 303 and
  298 ms, median). The CG load now begins before the following press is seen
  rather than after it (cause not established), so its stall falls into two
  presses' windows: gaps over 0.5 s 4 → 5.

Screenshots every third press match the PR 59 build.

The memory tiers also cut Kirikiri's glyph cache from 1300 characters to 100
(`TVPSetFontCacheForLowMem`). A page of Japanese text with its blurred
shadows needs more than that, so most characters were rasterised again on
each draw. With a temporary timer build over 30 presses, 1321 of 2151 glyph
lookups missed the cache, and rasterising them took 1026 of the 1208 ms spent
drawing text; blending a glyph took 0.03 ms. With the full cache, 643 missed
and drawing text took 486 ms. The Vita now keeps the full cache. The cache
limits the number of glyphs, not their bytes; on a reduced bitmap they are
drawn at its physical size. Over 30 presses with `-perf=yes` (PR 60
build: three runs; this build: two):
- `text`-stage time fell 1198, 1193 and 1196 → 477 and 480 ms;
- the longest gap after a press fell 303, 298 and 301 → 264 and 264 ms
  (median);
- main-thread busy time fell 33.6, 33.4 and 33.4 → 32.6 and 32.5 s;
- peak heap use is unchanged (116.6, 117.2 and 117.5 → 116.4 and 117.6 MiB);
  over 116 presses of a 120-press run (one run each) it was 118.4 → 119.7 MiB.

Both 120-press runs then crashed in the same scene change (press 120 on the
PR 60 build, 118 on this one, which advances the text sooner), with the same
data abort in x86-translated code. That crash predates this change.

Screenshots every third press match the PR 60 build, except the voice-volume
bar at press 18 in one run, likely its animation's timing.

That scene plays `ステルス_倉庫50.amv` (210 frames of 1920x1088 at 15 fps)
through the game's x86 `AlphaMovie.dll`. The DLL holds five decoded frames
of 8.36 MB each, plus a 2 MB buffer it frees after each frame. An x86
plug-in's `malloc` and Win32 heaps were the Vita's fixed newlib heap, already
at about 111 MiB in that scene, so the fifth frame failed and the DLL wrote
through the null pointer (the dumps' THREAD_INFO stop reason is 0x30004, with
the pc in the "x86 translation" memblock; temporary large-allocation logging
showed the frames). A plug-in's allocations of 1 MiB or more now take
memblocks of their own (`xp/src/xp_memory.c`) while the kernel keeps the
32 MiB reserve that large engine bitmaps keep, and fall back to the heap past
that. In a 120-press run with a temporary counter, four frames took memblocks
and the fifth, with the kernel near the reserve, the heap: heap peak 120.6
MiB, kernel free memory down to 36.7 MB, no crash. A run of the final build
also passed press 120 with the same peaks and no new crash dump. A 160-press run of the final build stayed in that scene
to the end (148 presses seen): heap use (121 MiB) and kernel free memory
(37 MB) held steady from press 122 on, with no crash. The movie had not
ended by then, so its frames being freed has not been observed. While it
plays the scene runs at under one frame a second (x86 JPEG decoding).

AlphaMovie.dll is now native (`src/engine/retail/yuri_alphamovie_module.cpp`,
decoder in `src/common/ajpm.cpp`); the game's x86 DLL is no longer loaded.
Three worker threads read and decode frames ahead, at the reduced
resolution the layer's bitmap is stored at (half size here), and copy them
straight into its pixels. Alone, one 1920x1088 frame decodes in about 175 ms
on one core of the PSV. The script plays the movie by time and seeks ahead
when a frame took longer than 1/15 s; at first every such step overshot the
read-ahead and threw away the frames in flight (about five decodes per frame
shown). The read-ahead now follows two thirds of the last step, and a step
that skips frames shows the newest ready frame less than a spacing behind
the requested one. Frames presented in the stealth scene per second of
main-thread time over 160-press runs, one run each: x86 DLL 105 in 138 s
(0.8 fps), first native version 417 in 174 s (2.4 fps), this version 415 in
125 s (3.3 fps). Heap use in the scene is about 133.5 MiB with 70 MB of
kernel memory free. Compositing now limits the scene: about 140 ms of each
frame, of which four full-screen alpha blends take about 55 ms and the
script's 1.2x zoom of the movie layer (a bilinear stretch) about 40 ms,
down from 69 ms with the NEON path added to the software renderer's
bilinear resize (output identical to the scalar loop on the Mac).

On the PSV, reading memory with ARM loads is slow (startup benchmark, 2 MiB,
one thread: about 107 MB/s with or without prefetch), NEON loads with
prefetch reach about 290 MB/s, and three threads about 540 MB/s together.
Writes run at about 460 MB/s. In this scene the four full-screen layers are
almost entirely runs of fully transparent or fully opaque pixels: one is
transparent everywhere, one opaque everywhere, one about 95% transparent.
The NEON `AlphaBlend` and `AlphaBlend_d` now test 32 source pixels at a time
(`src/engine/vita/uniform_blend.inc`): a transparent run leaves the
destination untouched, an opaque one overwrites it unread, and other runs
take Yuri's loop (results byte-identical to it on random data, all
alignments, lengths 0-299). The bilinear resize keeps each source row's
horizontal pass for the next output row. Per frame in the movie scene: the
four blends 55 → 28 ms, the zoom about 40 → 30 ms, the dialog box's blends
unchanged. Over 160 presses (two runs), render time per frame in the movie
123 → 86 ms and 3.3 → 3.9 frames per second; the frames now mostly wait for
the movie decoder.

The read-ahead could freeze the screen: after a forward seek every slot
could hold a frame too far behind to show, so no worker could take the frame
being waited for. Slots are now freed as soon as they fall behind. Before,
every 160-press run froze in the stealth scene (at about press 150, and
about 125 with the faster compositing); both runs after the fix played the
whole scene.

The decoder then decoded about three frames for each one shown (PSV, 82 s
of the scene: 734 decodes, 244 shows, 266 thrown away unfinished). A frame
takes a worker about 345 ms: about 27 ms waiting for the file, 80 ms
reading it (the XP3 filter about 5 ms of that), 238 ms decoding. The
script's `flipUpdate` shows the next frame once per frame time and then
seeks if frames were skipped. Whenever the frame asked for was not on its
way, all decodes in flight were thrown away and the game waited a whole
decode for it, about every third frame. Now each decode aims at where the
movie will be when it is done (the averaged decode time at the movie's
frame rate). A show takes the newest ready frame since the last one shown,
and when none is ready the last frame stays and its number is returned
again (the script skips `flipAssign` only for a negative result). Only the
first frame after opening or a seek back, and the last frame of a movie
that does not loop, are waited for. A Mac model of the scheduling with the
measured timings (scratch, not kept) went from 2.9 to 7.2 movie frames a
second at 1.1 decodes per new frame, and still played every frame when the
decoder keeps up. On the PSV, over the presses of the movie scene in two
160-press runs each: 3.27/3.30 → 6.13/5.82 frames presented per second.

---

# Kirikiri Vita

## Install and play

1. Enable **Unsafe Homebrew** in **Settings → HENkaku Settings**, then install
   the latest `krkrvita-yuri.vpk` with VitaShell. Extended permissions are
   required to access the shader compiler on `ur0:`.
2. Install `libshacccg.suprx` using an installer such as ShaRKBR33D.
3. Create this directory layout on the Vita memory card:

   ```text
   ux0:data/krkrvita/
   ├── msgothic.ttc
   └── games/
       └── My Game/
           ├── data.xp3
           ├── startup.tjs
           └── ...the rest of the original game files
   ```

4. Supply your own `msgothic.ttc` at exactly
   `ux0:data/krkrvita/msgothic.ttc`. The font is required and is not included
   in the VPK.
5. Copy one Kirikiri game directory, unchanged, below `ux0:data/krkrvita/games/`. Keep exactly one game directory there when no `active.ini` profile has been prepared.
6. Launch **Kirikiri Vita** from LiveArea. 

`active.ini` usage example:
```ini
# Kirikiri Vita per-game profile
game_id=Ｇ線上の魔王
game_path=ux0:data/krkrvita/games/Ｇ線上の魔王
display_name=Ｇ線上の魔王
filter_mode=phase1
patch_title=
patch_brand=
patch_commit=archive-only
patch_root=
xp3_filter_path=
filter_origin=phase1-runtime
input_mapping_version=4
analog_deadzone=0.18
cursor_speed=780
touch_enabled=true
bind.circle=key_enter
bind.cross=mouse_right
bind.dpad_down=key_down
bind.dpad_left=key_left
bind.dpad_right=key_right
bind.dpad_up=key_up
bind.front_touch=mouse_absolute
bind.left_stick=mouse_cursor
bind.ltrigger=mouse_left
bind.rtrigger=key_control
bind.select=disabled
bind.square=disabled
bind.start=disabled
bind.triangle=mouse_wheel_up
```

## Controls

- Left stick: move the mouse pointer
- Front touch screen: position the mouse pointer
- L: left click
- Cross: right click
- Circle: Enter
- Triangle: mouse-wheel up
- R: hold Control (skip)
- D-pad: arrow keys

If startup fails, read `ux0:data/krkrvita/error.txt`. Progress diagnostics are
written to `ux0:data/krkrvita/boot-status.txt`.

`FBFSteamPlugin.dll` has offline compatibility support for games such as
SeaBed. Language selection follows the engine locale (currently Japanese on
Vita); Steam login, overlays, achievement synchronization and stat uploads
are unavailable. Initialization and upload calls report that Steam is offline.
