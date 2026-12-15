#!/usr/bin/env python3
"""Affiche's and Ludique's fonts, as tools/ipod6g/fonts/*.fnt.

Archivo and Fredoka are variable fonts (Google Fonts, OFL): each weight is
cut out as a static font with fontTools, then converted by Rockbox's
convttf (tools/convttf.c, built against FreeType) for Latin-1.

    python3 tools/ipod6g/theme_fonts.py <convttf> <Archivo.ttf> <Fredoka.ttf>

The variable fonts: github.com/google/fonts, ofl/archivo/Archivo[wdth,wght].ttf
and ofl/fredoka/Fredoka[wdth,wght].ttf.
"""
import os
import shutil
import subprocess
import sys
import tempfile

from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

WEIGHTS = {"Medium": 500, "SemiBold": 600, "Bold": 700, "Black": 900}
# (size, weight) of each role, apps/shell/shell.c's font_files and
# big_font_files
SPECS = {
    "Archivo": [(40, "Black"), (20, "Black"), (16, "Medium"), (16, "Bold"),
                (14, "Medium"), (12, "Medium"), (18, "Black"), (13, "Medium"),
                (28, "Black")],
    "Fredoka": [(28, "SemiBold"), (20, "Bold"), (16, "SemiBold"), (16, "Bold"),
                (14, "Medium"), (12, "Medium"), (18, "Bold"), (13, "Medium")],
}


def main(convttf, *sources):
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts")
    for src in sources:
        family = os.path.basename(src).split("[")[0].split(".")[0]
        with tempfile.TemporaryDirectory() as tmp:
            for weight in sorted({w for _, w in SPECS[family]}):
                static = instancer.instantiateVariableFont(
                    TTFont(src), {"wght": WEIGHTS[weight], "wdth": 100})
                static.save(os.path.join(tmp, f"{family}-{weight}.ttf"))
            for size, weight in SPECS[family]:
                work = os.path.join(tmp, f"{size}-{weight}")
                os.mkdir(work)
                subprocess.run([convttf, "-p", str(size), "-s", "32", "-l", "255",
                                os.path.join(tmp, f"{family}-{weight}.ttf")],
                               cwd=work, check=True, capture_output=True)
                (made,) = [f for f in os.listdir(work) if f.endswith(".fnt")]
                shutil.move(os.path.join(work, made),
                            os.path.join(out, f"{size}-{family}-{weight}.fnt"))


if __name__ == "__main__":
    main(*sys.argv[1:])
