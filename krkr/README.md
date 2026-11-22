# OnVita Kirikiri engine

This directory is OnVita's Kirikiri engine. It is a modified copy of
[Kirikiri Vita](https://github.com/shoui520/Kirikiri-Vita) at commit
`8497d89ef825e84029ffae6f4aa45cdcc3b0fc9e` (MIT, see `LICENSE`), which builds the
[Kirikiroid2Yuri](https://github.com/YuriSizuku/Kirikiroid2Yuri) Kirikiri engine for the PS Vita. OnVita's changes add
loading of a game's own x86 plugin DLLs through `../xp` (`src/engine/x86/`), reduced-size image
decoding, streamed audio and launching from the OnVita game list.

The engine sources fetched at build time are GPL-3.0, so the built engine and OnVita's changes in this
directory are distributed under GPL-3.0 (see `COPYING`). Files taken from Kirikiri Vita keep their MIT notice.

The rest of this file is the upstream README.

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
piled copy, transitions, provinces and masks need no per-call code. An input
stored at another scale than the target is resampled into a temporary tile of
the destination size. Loaded images and JPEGs are decoded straight to the
reduced size, and the window presents the physical surface. Text is laid out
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
without a shadow. Detail finer than one physical pixel is lost: a pixel set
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
- Vita: the engine compiles and links with VitaSDK. It has not been run in
  Vita3K or on hardware with this change; memory and timing on the Vita are
  not measured.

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
