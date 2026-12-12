"""Builds a high resolution texture pack with Real-ESRGAN (ncnn Vulkan build).

Takes the PNGs written by extract_textures.py (or the game's texturedump
folder) and writes larger copies in the same layout, ready for the game's
texturepack folder:

    python make_pack.py <extracted> <pack out> --upscaler <realesrgan-ncnn-vulkan.exe>

Real-ESRGAN is not part of this repository. Get the Windows build from
https://github.com/xinntao/Real-ESRGAN/releases and pass the path of
realesrgan-ncnn-vulkan.exe; its models folder must sit next to it.

Each texture is:
  * given colour under its fully transparent pixels, taken from the nearest
    visible ones, so dark fringes do not bleed in around cut-outs;
  * padded with its own opposite edges, because most game textures repeat
    across surfaces and the network would otherwise put a seam at each edge
    (screen art listed in sprites.txt by extract_textures.py is padded by
    repeating its edge pixels instead);
  * upscaled 4x by the network (colour only), then cropped back;
  * given an alpha channel upscaled with a smooth filter, when it had one;
  * shrunk, if needed, so its longest side is at most --max-size
    (--sprite-max-size for screen art, which can fill the whole screen).

Textures of --min-size pixels or less are left out of the pack: at that size
they are flat colours or gradients that gain nothing. Already finished
textures are skipped, so the script can be stopped and started again.
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

SCALE = 4


def fill_transparent(rgba):
    """Gives fully transparent pixels the colour of nearby visible pixels."""
    rgb = rgba[..., :3].astype(np.float32)
    known = rgba[..., 3] > 0
    if known.all() or not known.any():
        return rgba[..., :3]
    weight = known.astype(np.float32)
    total = rgb * weight[..., None]
    filled = rgb.copy()
    done = known.copy()
    # Spread the visible colours outward one pixel at a time (wrapping, like
    # the texture does) until every pixel has a colour.
    for _ in range(max(rgba.shape[:2])):
        if done.all():
            break
        neighbour_total = np.zeros_like(total)
        neighbour_weight = np.zeros_like(weight)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)):
            neighbour_total += np.roll(total, (dy, dx), axis=(0, 1))
            neighbour_weight += np.roll(weight, (dy, dx), axis=(0, 1))
        grow = ~done & (neighbour_weight > 0)
        filled[grow] = neighbour_total[grow] / neighbour_weight[grow][:, None]
        done |= grow
        weight = done.astype(np.float32)
        total = filled * weight[..., None]
    return np.clip(filled + 0.5, 0, 255).astype(np.uint8)


def padding_for(width, height):
    return max(4, min(32, max(width, height) // 8))


def prepare(source, staged, repeating):
    image = Image.open(source).convert("RGBA")
    rgba = np.asarray(image)
    rgb = fill_transparent(rgba)
    pad = padding_for(image.width, image.height)
    padded = np.pad(rgb, ((pad, pad), (pad, pad), (0, 0)), mode="wrap" if repeating else "edge")
    Image.fromarray(padded, "RGB").save(staged)
    return image


def finish(source_image, upscaled_path, target, max_size):
    width, height = source_image.size
    pad = padding_for(width, height) * SCALE
    upscaled = Image.open(upscaled_path).convert("RGB")
    upscaled = upscaled.crop((pad, pad, pad + width * SCALE, pad + height * SCALE))

    alpha = source_image.getchannel("A")
    if alpha.getextrema() != (255, 255):
        upscaled.putalpha(alpha.resize(upscaled.size, Image.Resampling.BICUBIC))

    longest = max(upscaled.size)
    if longest > max_size:
        factor = max_size / longest
        size = (max(1, round(upscaled.width * factor)), max(1, round(upscaled.height * factor)))
        upscaled = upscaled.resize(size, Image.Resampling.LANCZOS)

    os.makedirs(os.path.dirname(target), exist_ok=True)
    upscaled.save(target, optimize=False, compress_level=6)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", help="folder of extracted textures")
    parser.add_argument("pack", help="folder to write the pack to")
    parser.add_argument("--upscaler", required=True, help="path of realesrgan-ncnn-vulkan.exe")
    parser.add_argument("--model", default="realesr-animevideov3-x4",
                        help="model name in the upscaler's models folder (default: %(default)s)")
    parser.add_argument("--max-size", type=int, default=1024, help="longest side of a pack texture (default: %(default)s)")
    parser.add_argument("--sprite-max-size", type=int, default=2048,
                        help="longest side of a pack image for screen art (default: %(default)s)")
    parser.add_argument("--min-size", type=int, default=8, help="leave out textures this small (default: %(default)s)")
    parser.add_argument("--batch", type=int, default=400, help="textures per upscaler run (default: %(default)s)")
    args = parser.parse_args()

    sprites = set()
    sprite_list = os.path.join(args.source, "sprites.txt")
    if os.path.exists(sprite_list):
        with open(sprite_list, encoding="utf-8") as fh:
            sprites = {os.path.normcase(os.path.normpath(line.strip())) for line in fh if line.strip()}

    jobs = []
    for folder, _, files in os.walk(args.source):
        for filename in sorted(files):
            if not filename.lower().endswith(".png"):
                continue
            source = os.path.join(folder, filename)
            target = os.path.join(args.pack, os.path.relpath(source, args.source))
            if os.path.exists(target):
                continue
            with Image.open(source) as probe:
                if max(probe.size) <= args.min_size:
                    continue
            sprite = os.path.normcase(os.path.relpath(source, args.source)) in sprites
            jobs.append((source, target, sprite))

    print(f"{len(jobs)} textures to upscale", flush=True)
    done = 0
    for start in range(0, len(jobs), args.batch):
        batch = jobs[start:start + args.batch]
        work = tempfile.mkdtemp(prefix="srr2-pack-")
        try:
            staged_dir = os.path.join(work, "in")
            out_dir = os.path.join(work, "out")
            os.makedirs(staged_dir)
            os.makedirs(out_dir)
            images = []
            for index, (source, _, sprite) in enumerate(batch):
                images.append(prepare(source, os.path.join(staged_dir, f"{index:05d}.png"), not sprite))
            subprocess.run([args.upscaler, "-i", staged_dir, "-o", out_dir, "-n", args.model,
                            "-s", str(SCALE), "-f", "png"],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           cwd=os.path.dirname(os.path.abspath(args.upscaler)))
            for index, ((source, target, sprite), image) in enumerate(zip(batch, images)):
                result = os.path.join(out_dir, f"{index:05d}.png")
                if not os.path.exists(result):
                    print(f"no output for {source}", file=sys.stderr)
                    continue
                finish(image, result, target, args.sprite_max_size if sprite else args.max_size)
                done += 1
        finally:
            shutil.rmtree(work, ignore_errors=True)
        print(f"{done}/{len(jobs)}", flush=True)


if __name__ == "__main__":
    main()
