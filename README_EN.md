# OnVita

[简体中文](README.md) | **English**

**An ONScripter visual novel engine rebuilt for the PS Vita: smoother reading, responsive buttons and touch, and a game list worth looking at.**

Copy an existing ONScripter game folder to the memory card and play. Nothing is converted and the original files are never modified.

| Game list | Pick your own cover and music |
| --- | --- |
| ![Game list](docs/list.jpg) | ![Cover picker](docs/picker.jpg) |
| **Spoiler warning before the full picture** | **Ambient glow around non-16:9 games** |
| ![Spoiler warning](docs/warn.jpg) | ![Ambient glow](docs/game.jpg) |

Screenshots are from the Vita3K emulator. The games and pictures in them are test material generated for this project. The interface is in Chinese.

## Features

- **Game list.** A PSP-style vertical menu that takes each game's cover and theme music from the game's own files, driven by buttons or touch. You can choose a different cover or track in a picker; the picker shows small blurred pictures and warns about spoilers before showing one in full.
- **Smooth reading.** The engine is compiled with optimisation, runs the CPU and GPU at full clock, and blends on three cores. At most one frame is presented per refresh, so text and input no longer queue behind each other. Voice lines are decoded while they play instead of before.
- **Display.** Games that are not 16:9 can have their borders filled with a soft glow in the colours of the current frame, keep black borders, or stretch to full screen.
- **Compatibility.** Script interpretation, saves and game folders match the PS Vita port of ONScripter-Jh. Supports `0.txt`, `nscript.dat`, `onscript.nt2` and other script formats, SAR/NSA/NS2 archives, GBK and Shift-JIS encodings, and one-byte English text. Installs alongside the official Vita Ons and shares its game folder.
- **Font.** The complete Noto Sans SC is built in, so games without a font still show Chinese and Japanese.

Current version: 0.3, based on ONScripter-jh-PSVita (yuri branch v0.5.1.3, commit `01955d7`). The game list, cover picker, ambient glow and voice decoding have been tried on a real PS Vita. The [Chinese README](README.md) lists every change against upstream and states for each whether it rests on reading the source, a desktop test, or a measurement on the device.

## Install

1. Install `OnVita.vpk` with VitaShell. Get it from [Releases](https://github.com/Shujie-Xu/OnVita/releases).
2. Put each game in its own folder under `ux0:onsemu/` (`uma0:`, `imc0:` and `ur0:` work too). The folder needs a script the engine recognises: `0.txt`, `00.txt`, `nscript.dat`, `nscr_sec.dat`, `nscript.___`, `onscript.nt2` or `onscript.nt3`.
3. Start OnVita from the LiveArea and choose a game.

If the game folder has a `default.ttf`, that font is used; otherwise the built-in one. Saves are written to the game folder. OnVita's title ID is `ONVT00001`.

## Controls

### Game list

| Action | Input |
| --- | --- |
| Start the game | Confirm button, or tap the game twice |
| Game settings | △ |
| Change cover and music | □ |
| OnVita settings | START |
| Page up / down | L / R |
| Scroll | Swipe up or down |

Game settings cover the display (glow / black borders / stretch), text (shadow / outline), script encoding (GBK / Shift-JIS) and touch (front / front and back / off). They are stored in the game folder's `ons_args` file.

### In a game

| Button | Action |
| --- | --- |
| Confirm (○ by default) | Advance, confirm |
| The other of ○ / × | Hold to fast-forward |
| START | Back to the game list, after asking |
| △ | Menu (right click) |
| □ | Auto mode |
| L | Show the whole page at once |
| R | Skip mode |
| SELECT | Text speed |
| ← / → | Mouse wheel up / down, usually backlog / forward |
| Touch | One finger clicks, two fingers right-click, three fingers held fast-forward, swipe is the wheel |

## Build

Requires VitaSDK and these vdpm packages:

```sh
vdpm install sdl2 sdl2_image sdl2_mixer sdl2_ttf luajit libwebp flac mpg123 \
  libvorbis libogg libmikmod libmodplug freetype bzip2 libpng libjpeg-turbo \
  taihen zlib

cmake -S . -B build
make -C build -j vpk          # writes build/OnVita.vpk
```

The engine also builds on a desktop for the regression tests in `test/`; see the Chinese README.

## Credits and licence

OnVita is licensed under **GPL-2.0-or-later**; see [LICENSE](LICENSE).

- The engine (`src/onsjh`) derives from ONScripter (Ogapee), ONScripter-Jh (jh10001) and its PS Vita ports ([wetor](https://github.com/wetor/ONScripter-jh-PSVita), [YuriSizuku](https://github.com/YuriSizuku/psv-OnscripterJH)). Each file's header states GPL-2.0-or-later.
- The game list (`src/onsjh/Launcher.cpp`), the bubble icon and the LiveArea images were written and generated for this project.
- The built-in font is a subset of Noto Sans SC under the SIL Open Font License 1.1; see `licenses/NotoSansSC-OFL.txt`.

OnVita does not include any game. Use it with games you own.
