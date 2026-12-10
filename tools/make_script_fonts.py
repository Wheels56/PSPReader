"""Builds PSPReader's script fallback fonts from the Noto fonts.

PSPReader's text fonts (PT Serif, Inter) have no Hebrew and PT Serif has no
Greek or dot-under transliteration letters. These subsets fill the gaps with
as few bytes as possible, since the PSP has little memory:

  NotoSerifExtra-*.ttf   Latin (incl. Latin Extended Additional: h-dot,
                         s-dot, macrons), combining marks, Greek incl.
                         polytonic, punctuation.
  NotoSerifHebrew-*.ttf  Hebrew with points and cantillation (already small;
                         copied whole).
  NotoSansMath-Fraktur.ttf  Mathematical Fraktur letters, used by scholarly
                         books for text-witness sigla (G, S, T, ...).

Usage: python tools/make_script_fonts.py <noto-dir> <fonts-out-dir>
where <noto-dir> holds NotoSerif-{Regular,Bold,Italic,BoldItalic}.ttf,
NotoSerifHebrew-{Regular,Bold}.ttf and NotoSansMath-Regular.ttf from
https://github.com/notofonts.
"""
import os
import shutil
import sys

from fontTools import subset

EXTRA_RANGES = [(0x20, 0x2FF), (0x300, 0x36F), (0x370, 0x3FF),
                (0x1E00, 0x1FFF), (0x2000, 0x206F)]
FRAKTUR_RANGES = [(0x20, 0x7E), (0x1D504, 0x1D537), (0x1D56C, 0x1D59F)]


def unicodes(ranges):
    out = []
    for a, b in ranges:
        out.extend(range(a, b + 1))
    return out


def make_subset(src, dst, ranges):
    opts = subset.Options()
    opts.layout_features = ["*"]  # keep mark positioning and ligatures
    opts.name_IDs = ["*"]
    opts.notdef_outline = True
    opts.hinting = True
    font = subset.load_font(src, opts)
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=unicodes(ranges))
    sub.subset(font)
    subset.save_font(font, dst, opts)
    print(f"{os.path.basename(dst)}: {os.path.getsize(dst)} bytes")


def main():
    src, out = sys.argv[1], sys.argv[2]
    for face in ("Regular", "Bold", "Italic", "BoldItalic"):
        make_subset(os.path.join(src, f"NotoSerif-{face}.ttf"),
                    os.path.join(out, f"NotoSerifExtra-{face}.ttf"),
                    EXTRA_RANGES)
    for face in ("Regular", "Bold"):
        name = f"NotoSerifHebrew-{face}.ttf"
        shutil.copyfile(os.path.join(src, name), os.path.join(out, name))
        print(f"{name}: {os.path.getsize(os.path.join(out, name))} bytes")
    make_subset(os.path.join(src, "NotoSansMath-Regular.ttf"),
                os.path.join(out, "NotoSansMath-Fraktur.ttf"), FRAKTUR_RANGES)


if __name__ == "__main__":
    main()
