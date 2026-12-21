"""Montage of the sprites of a library, to look at what the simulated fish will be made of.

usage: python preview_sprites.py <fish_sprites.bin> <montage.png> [number of sprites shown = 32]

Needs numpy and matplotlib (for example the pixi environment of tools/fish_analysis/python:
pixi run python ../../fish_sprites/preview_sprites.py ...). Each tile shows one sprite on a
mid-grey background, with its speed (mm/s) and tail angle (degrees, positive: tail on the fish's
left). The sprites are picked evenly over the library, which is ordered by recording and speed class.
"""
import struct
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np


def read_library(path):
    data = open(path, "rb").read()
    if data[:8] != b"FISHSPR1":
        raise SystemExit(f"{path} is not a fish sprite library")
    n, = struct.unpack_from("<I", data, 8)
    w, h, u0, v0 = struct.unpack_from("<4H", data, 12)
    mm_per_px, = struct.unpack_from("<f", data, 20)
    offset, sprites = 24, []
    for _ in range(n):
        speed, tail, length = struct.unpack_from("<3f", data, offset)
        offset += 12
        contrast = np.frombuffer(data, np.int8, w * h, offset).reshape(h, w).astype(float) / 127.0
        offset += w * h
        sprites.append((speed, tail, length, contrast))
    nb, = struct.unpack_from("<I", data, offset)
    return sprites, nb, mm_per_px


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    sprites, n_bouts, mm = read_library(sys.argv[1])
    shown = int(sys.argv[3]) if len(sys.argv) > 3 else 32
    index = np.linspace(0, len(sprites) - 1, min(shown, len(sprites))).astype(int)
    cols = 8
    rows = int(np.ceil(len(index) / cols))
    fig, axes = plt.subplots(rows, cols, figsize=(2 * cols, 1.4 * rows + 0.5), squeeze=False)
    for ax in axes.ravel():
        ax.axis("off")
    for ax, i in zip(axes.ravel(), index):
        speed, tail, _, contrast = sprites[i]
        ax.imshow(200 * (1 + contrast), cmap="gray", vmin=0, vmax=255)
        ax.set_title(f"{speed:.0f} mm/s  {tail:.0f}°", fontsize=7)
    fig.suptitle(f"{len(sprites)} sprites, {n_bouts} bouts, {mm:.4f} mm/pixel", fontsize=9)
    fig.tight_layout()
    fig.savefig(sys.argv[2], dpi=90)
    print(f"{len(sprites)} sprites, {n_bouts} bouts -> {sys.argv[2]}")


main()
