"""Turns a numbered PNG sequence (rackbridge/tools/rack_patch_screenshots.ps1 -Frames N) into a
looping GIF for the manuals: optional crop, scale, one shared palette (no flicker), no dither.

    python frames_to_gif.py --frames "<dir>/patch-name-*.png" --out docs/img/name.gif \
        [--crop x,y,w,h] [--scale 0.6] [--fps 10] [--colors 256]

Needs Pillow (use a throwaway venv: python -m venv <scratch>/.venv && <venv> pip install pillow).
"""
import argparse
import glob
import os
import sys

from PIL import Image


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", required=True, help="glob of the numbered PNGs")
    ap.add_argument("--out", required=True)
    ap.add_argument("--crop", help="x,y,w,h in frame pixels")
    ap.add_argument("--scale", type=float, default=0.6)
    ap.add_argument("--fps", type=float, default=10)
    ap.add_argument("--colors", type=int, default=256)
    a = ap.parse_args()

    files = sorted(glob.glob(a.frames))
    if not files:
        print("no frames match", a.frames, file=sys.stderr)
        return 1
    frames = []
    for f in files:
        im = Image.open(f).convert("RGB")
        if a.crop:
            x, y, w, h = (int(v) for v in a.crop.split(","))
            im = im.crop((x, y, x + w, y + h))
        if a.scale != 1:
            im = im.resize((round(im.width * a.scale), round(im.height * a.scale)), Image.LANCZOS)
        frames.append(im)
    # One palette from a strip of frames spread over the clip, so colours that only appear later
    # (a lit step, a moving cable shade) keep their own entries.
    pick = frames[:: max(1, len(frames) // 6)][:6]
    strip = Image.new("RGB", (pick[0].width, pick[0].height * len(pick)))
    for i, f in enumerate(pick):
        strip.paste(f, (0, i * f.height))
    pal = strip.quantize(colors=a.colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    q = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in frames]
    q[0].save(a.out, save_all=True, append_images=q[1:], duration=round(1000 / a.fps), loop=0, optimize=True,
              disposal=1)
    print("%s: %d frames, %dx%d, %.1f MB" % (a.out, len(q), q[0].width, q[0].height, os.path.getsize(a.out) / 1e6))
    return 0


if __name__ == "__main__":
    sys.exit(main())
