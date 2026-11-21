#!/usr/bin/env python3
"""Run the ONS scenes in test/scenes on the host engine and compare their screenshots.

Each scene is an ONS script that saves screenshots under out/. The SHA-256 of every
screenshot's RGB pixels is compared with test/expected.txt. Every asset is generated here;
scenes that check logic rather than drawing end on a green (pass) or red (fail) screen.

    test/run.py --engine build-host/src/onsjh/onsjh            # compare
    test/run.py --engine ... --update                          # accept new output
    test/run.py --engine ... --keep /tmp/shots sprites         # keep PNGs of one scene
"""
import argparse
import bz2
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont
from PIL import Image

ROOT = Path(__file__).resolve().parent
SCENES = ROOT / "scenes"
EXPECTED = ROOT / "expected.txt"
FONT = ROOT.parent / "asset" / "NotoSansSC-Regular.otf"
TIMEOUT = 30

# How a scene is set up when it is not a plain GBK 0.txt next to loose files. A scene with
# several setups runs once per setup and must draw the same pictures each time.
#   script:   file name the script is stored under, which selects its obfuscation
#   encoding: text encoding of the script
#   archive:  pack the assets into this archive instead of leaving them loose; "a+b" splits them over both
#   font:     "latin" ships a game font that only has ASCII glyphs
#   args:     extra engine arguments
SETUPS = {
    "script": [{"script": name} for name in ("0.txt", "00.txt", "nscript.dat", "nscr_sec.dat", "onscript.nt2")],
    "sjis": [{"encoding": "cp932", "args": ["--enc:sjis"]}],
    "fallback": [{"font": "latin"}],
    "gettag": [{}, {"encoding": "cp932", "args": ["--enc:sjis"]}],
    "sar": [{"archive": "arc.sar"}],
    "archive": [{"archive": "arc.nsa"}, {"archive": "00.ns2"}, {"archive": "arc.sar+arc.nsa"}],
}


def gradient(w, h, f):
    im = Image.new("RGBA", (w, h))
    im.putdata([f(x, y) for y in range(h) for x in range(w)])
    return im


def make_assets(d):
    gradient(640, 480, lambda x, y: (x * 255 // 640, y * 255 // 480, 128, 255)).convert("RGB").save(d / "bg.png")
    gradient(640, 480, lambda x, y: (40, x * 255 // 640, 255 - y * 255 // 480, 255)).convert("RGB").save(d / "bg2.png")
    gradient(800, 600, lambda x, y: (y * 255 // 600, 96, x * 255 // 800, 255)).convert("RGB").save(d / "bg800.png")
    gradient(120, 160, lambda x, y: (255, x * 2 & 255, y * 3 & 255, (x + y) * 255 // 280)).save(d / "sp_alpha.png")
    # ":a" images carry the colour on the left half and the mask on the right half.
    gradient(240, 120, lambda x, y: (x & 255, 200, y * 2 & 255, 255) if x < 120
             else ((x - 120) * 2, (x - 120) * 2, (x - 120) * 2, 255)).convert("RGB").save(d / "sp_mask.bmp")
    # Sprites default to a top-left colour key, so the transparent area uses the key colour.
    key = (0, 255, 0, 0)
    gradient(200, 400, lambda x, y: (220, 120 + y // 4, x, 255)
             if (x - 100) ** 2 + (y - 120) ** 2 < 70 ** 2 or 40 < x < 160 and y > 180 else key).save(d / "tachi.png")
    gradient(100, 100, lambda x, y: (255, x * 2, y * 2, 255)
             if 30 ** 2 < (x - 50) ** 2 + (y - 50) ** 2 < 48 ** 2 else key).save(d / "ring.png")
    gradient(640, 480, lambda x, y: ((x + y) * 255 // 1120,) * 3 + (255,)).convert("L").save(d / "mask.png")
    for name, hz in ("low.wav", 220), ("high.wav", 880):
        with wave.open(str(d / name), "wb") as w:
            w.setparams((1, 2, 22050, 0, "NONE", ""))
            w.writeframes(b"".join(struct.pack("<h", 8000 if i * hz * 2 // 22050 % 2 else -8000)
                                   for i in range(22050 // 4)))
    subprocess.run(["ffmpeg", "-loglevel", "error", "-i", d / "low.wav", d / "tone.ogg"], check=True)


def encode_script(text, name):
    """Obfuscate a script the way the NScripter tools store it under this file name."""
    if name == "nscript.dat":
        return bytes(b ^ 0x84 for b in text)
    if name == "nscr_sec.dat":
        return bytes(b ^ k for b, k in zip(text, bytes([0x79, 0x57, 0x0d, 0x80, 0x04]) * len(text)))
    if name == "onscript.nt2":
        return bytes((b + 1 & 0xff) ^ 0x85 for b in text)
    return text


def lzss_literals(data):
    """An LZSS stream made only of literals: a 1 bit followed by the byte."""
    bits = "".join(f"1{b:08b}" for b in data)
    return int(bits + "0" * (-len(bits) % 8), 2).to_bytes((len(bits) + 7) // 8, "big")


def pack_archive(path, files):
    """Write a SAR, NSA or NS2 archive holding the files, then remove the loose copies."""
    kind = path.suffix
    entries = []
    for i, f in enumerate(files):
        data = f.read_bytes()
        stored, compression = data, 0
        if kind == ".nsa" and f.suffix != ".bmp":
            # Alternate the compressions an NSA archive can carry; BMP would need SPB or NBZ.
            compression = (0, 2)[i % 2]
            stored = lzss_literals(data) if compression else data
        elif kind == ".nsa":
            compression, stored = 4, struct.pack(">I", len(data)) + bz2.compress(data)
        entries.append((f.name.encode(), compression, stored, len(data)))
        f.unlink()
    if kind == ".ns2":
        header = b"".join(b'"' + n + b'"' + struct.pack("<I", len(s)) for n, _, s, _ in entries) + b"e"
        header = struct.pack("<I", len(header) + 4) + header
    else:
        header, offset = b"", 0
        for name, compression, stored, size in entries:
            header += name + b"\0"
            if kind == ".nsa":
                header += bytes([compression])
            header += struct.pack(">II", offset, len(stored))
            if kind == ".nsa":
                header += struct.pack(">I", size)
            offset += len(stored)
        header = struct.pack(">HI", len(entries), len(header) + 6) + header
    path.write_bytes(header + b"".join(s for _, _, s, _ in entries))


def pixel_hash(path):
    im = Image.open(path).convert("RGB")
    return hashlib.sha256(f"{im.size}".encode() + im.tobytes()).hexdigest()


def run_scene(engine, scene, setup, assets, keep, verbose):
    script = setup.get("script", "0.txt")
    name = "@".join([scene.stem, *(setup[k] for k in ("script", "archive") if k in setup)])
    with tempfile.TemporaryDirectory() as tmp:
        game = Path(tmp)
        for f in assets.iterdir():
            os.link(f, game / f.name)
        if setup.get("font") == "latin":
            # A game font without CJK glyphs, as English releases ship.
            subsetter = subset.Subsetter()
            subsetter.populate(unicodes=range(0x20, 0x7f))
            font = TTFont(FONT)
            subsetter.subset(font)
            font.save(game / "default.ttf")
        else:
            (game / "default.ttf").symlink_to(FONT)
        if "archive" in setup:
            files = sorted(f for f in game.iterdir() if not f.is_symlink())
            archives = setup["archive"].split("+")
            for i, archive in enumerate(archives):
                pack_archive(game / archive, files[i::len(archives)])
        text = scene.read_text(encoding="utf-8").encode(setup.get("encoding", "gbk"))
        (game / script).write_bytes(encode_script(text, script))
        (game / "out").mkdir()
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        start = time.monotonic()
        try:
            proc = subprocess.run([engine, "--root", f"{game}/", "--window", *setup.get("args", [])], env=env,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
            failure = f"engine exited with {proc.returncode}" if proc.returncode else None
        except subprocess.TimeoutExpired as e:
            proc, failure = e, f"still running after {TIMEOUT}s"
        elapsed = time.monotonic() - start
        if failure or verbose:
            sys.stdout.write((proc.stdout or b"").decode(errors="replace"))
        if failure:
            raise RuntimeError(f"{name}: {failure}")
        shots = {}
        for shot in sorted((game / "out").iterdir()):
            shots[f"{scene.stem}/{shot.stem}"] = pixel_hash(shot)
            if keep:
                keep.mkdir(parents=True, exist_ok=True)
                Image.open(shot).save(keep / f"{name}-{shot.stem}.png")
        if not shots:
            raise RuntimeError(f"{name}: no screenshots")
        print(f"{name:20} {len(shots)} shots  {elapsed:.2f}s")
        return shots


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", required=True, type=Path)
    ap.add_argument("--update", action="store_true", help="rewrite expected.txt with the new output")
    ap.add_argument("--keep", type=Path, help="save screenshots as PNG into this directory")
    ap.add_argument("--verbose", action="store_true", help="show the engine's output")
    ap.add_argument("scenes", nargs="*", help="scene names (default: all)")
    args = ap.parse_args()

    expected = {}
    if EXPECTED.exists():
        for line in EXPECTED.read_text().splitlines():
            name, digest = line.split()
            expected[name] = digest

    scenes = [SCENES / f"{s}.txt" for s in args.scenes] or sorted(SCENES.glob("*.txt"))
    actual = {}
    with tempfile.TemporaryDirectory() as tmp:
        assets = Path(tmp)
        make_assets(assets)
        for scene in scenes:
            runs = [run_scene(args.engine.resolve(), scene, setup, assets, args.keep, args.verbose)
                    for setup in SETUPS.get(scene.stem, [{}])]
            if any(r != runs[0] for r in runs):
                raise RuntimeError(f"{scene.stem}: setups draw different pictures")
            actual.update(runs[0])

    if args.update:
        ran = {s.stem for s in scenes}
        merged = {k: v for k, v in expected.items() if k.split("/")[0] not in ran}
        merged.update(actual)
        EXPECTED.write_text("".join(f"{k} {v}\n" for k, v in sorted(merged.items())))
        print(f"updated {EXPECTED.name}")
        return 0

    failed = [k for k in actual if expected.get(k) != actual[k]]
    for k in failed:
        print(f"MISMATCH {k}" if k in expected else f"NEW      {k}")
    print(f"{len(actual) - len(failed)}/{len(actual)} screenshots match")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
