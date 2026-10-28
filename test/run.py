#!/usr/bin/env python3
"""Run the ONS scenes in test/scenes on the host engine and compare their screenshots.

Each scene is an ONS script that saves screenshots under out/. The SHA-256 of every
screenshot's RGB pixels is compared with test/expected.txt.

    test/run.py --engine build-host/src/onsjh/onsjh            # compare
    test/run.py --engine ... --update                          # accept new output
    test/run.py --engine ... --keep /tmp/shots sprites         # keep PNGs of one scene
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent
SCENES = ROOT / "scenes"
EXPECTED = ROOT / "expected.txt"
FONT = ROOT.parent / "asset" / "NotoSansSC-Regular-subset.otf"
TIMEOUT = 30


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
    shutil.copy(FONT, d / "default.ttf")


def pixel_hash(path):
    im = Image.open(path).convert("RGB")
    return hashlib.sha256(f"{im.size}".encode() + im.tobytes()).hexdigest()


def run_scene(engine, scene, assets, keep):
    with tempfile.TemporaryDirectory() as tmp:
        game = Path(tmp)
        for f in assets.iterdir():
            os.link(f, game / f.name)
        (game / "0.txt").write_bytes(scene.read_text(encoding="utf-8").encode("gbk"))
        (game / "out").mkdir()
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        start = time.monotonic()
        proc = subprocess.run([engine, "--root", f"{game}/", "--window"], env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        elapsed = time.monotonic() - start
        if proc.returncode != 0:
            sys.stdout.write(proc.stdout.decode(errors="replace"))
            raise RuntimeError(f"{scene.stem}: engine exited with {proc.returncode}")
        shots = {}
        for shot in sorted((game / "out").iterdir()):
            shots[f"{scene.stem}/{shot.stem}"] = pixel_hash(shot)
            if keep:
                keep.mkdir(parents=True, exist_ok=True)
                Image.open(shot).save(keep / f"{scene.stem}-{shot.stem}.png")
        return shots, elapsed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", required=True, type=Path)
    ap.add_argument("--update", action="store_true", help="rewrite expected.txt with the new output")
    ap.add_argument("--keep", type=Path, help="save screenshots as PNG into this directory")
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
            shots, elapsed = run_scene(args.engine.resolve(), scene, assets, args.keep)
            if not shots:
                raise RuntimeError(f"{scene.stem}: no screenshots")
            actual.update(shots)
            print(f"{scene.stem:12} {len(shots)} shots  {elapsed:.2f}s")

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
