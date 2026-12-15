#!/usr/bin/env python3
"""Generates the extra interface fonts for the Tinta personal build.

Downloads Roboto, Google Sans and Outfit from the google/fonts repository,
pins their variable axes to static Regular (400) and Bold (700) instances and
converts them with lib/EpdFont/scripts/fontconvert.py into the same face set
Inter uses for the UI: 8 pt regular (SMALL), 10 pt and 12 pt regular + bold.

Only Latin, punctuation, currency, arrows and math symbols are kept to save
flash; the built-in Inter (default) still carries Cyrillic, Hebrew and Arabic.

Output: lib/EpdFont/builtinFonts/tinta_ui/<family>_<size>_<style>.generated.h
(ignored by git). A family is written all-or-nothing; the firmware falls back
to Inter for any family that is missing (see TintaUiFonts.cpp).

Usage: tinta_ui_fonts.py
"""
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tinta_fonts import list_dir, raw_url  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / "lib/EpdFont/scripts"
OUT = ROOT / "lib/EpdFont/builtinFonts/tinta_ui"

# (file prefix used by TintaUiFonts.cpp, google/fonts ofl directory candidates)
FAMILIES = [
    ("roboto", ["roboto"]),
    ("googlesans", ["googlesans", "googlesansflex"]),
    ("outfit", ["outfit"]),
]
# Same faces main.cpp registers for Inter.
FACES = [(8, "regular"), (10, "regular"), (10, "bold"), (12, "regular"), (12, "bold")]
WEIGHTS = {"regular": 400, "bold": 700}
INTERVALS = [
    (0x0000, 0x007F),  # Basic Latin
    (0x0080, 0x00FF),  # Latin-1 (Spanish, Portuguese, French, German...)
    (0x0100, 0x017F),  # Latin Extended-A
    (0x0300, 0x036F),  # Combining marks (decomposed accents in file names)
    (0x2000, 0x206F),  # General punctuation (quotes, dashes, ellipsis)
    (0x2070, 0x209F),  # Super/subscripts
    (0x20A0, 0x20CF),  # Currency
    (0x2190, 0x21FF),  # Arrows
    (0x2200, 0x22FF),  # Math operators
    (0xFB00, 0xFB06),  # Latin ligatures
    (0xFFFD, 0xFFFD),  # Replacement character
]


def fetch(directory, name, dest):
    path = dest / name
    with urllib.request.urlopen(raw_url(directory, name), timeout=60) as response:
        path.write_bytes(response.read())
    return path


def source_files(candidates, dest):
    """Returns {style: ttf path} for regular and bold, or None."""
    for directory in candidates:
        names = list_dir(directory)
        if not names:
            continue
        upright = [n for n in names if n.endswith(".ttf") and "Italic" not in n]
        variable = [n for n in upright if "[" in n]
        if variable:
            path = fetch(directory, variable[0], dest)
            print(f"  ofl/{directory}/{variable[0]}")
            return {style: instance(path, weight, dest) for style, weight in WEIGHTS.items()}
        files = {}
        for style, suffix in (("regular", "Regular"), ("bold", "Bold")):
            name = next((n for n in upright if n.endswith(f"-{suffix}.ttf")), None)
            if name:
                files[style] = fetch(directory, name, dest)
                print(f"  ofl/{directory}/{name}")
        if len(files) == 2:
            return files
    return None


def instance(path, weight, dest):
    """Pins every variable axis (wght to `weight`, others to their default)."""
    from fontTools.ttLib import TTFont
    from fontTools.varLib.instancer import instantiateVariableFont

    font = TTFont(path)
    axes = {axis.axisTag: axis.defaultValue for axis in font["fvar"].axes}
    if "wght" in axes:
        low, high = next((a.minValue, a.maxValue) for a in font["fvar"].axes if a.axisTag == "wght")
        axes["wght"] = max(low, min(high, weight))
    static = instantiateVariableFont(font, axes)
    out = dest / f"{path.stem}-{weight}.ttf"
    static.save(out)
    return out


def convert(prefix, files, dest):
    """Converts all faces of one family into `dest`; False if any face fails."""
    interval_args = []
    for start, end in INTERVALS:
        interval_args += ["--additional-intervals", f"0x{start:04X},0x{end:04X}"]
    for size, style in FACES:
        name = f"tui_{prefix}_{size}_{style}"
        cmd = [sys.executable, "fontconvert.py", name, str(size), str(files[style]),
               "--no-default-intervals", "--force-autohint", *interval_args]
        result = subprocess.run(cmd, cwd=SCRIPTS, capture_output=True, text=True)
        if result.returncode != 0 or "EpdFontData" not in result.stdout:
            print(f"  {name}: fontconvert failed\n{result.stderr[-2000:]}")
            return False
        (dest / f"{prefix}_{size}_{style}.generated.h").write_text(result.stdout, encoding="utf-8")
    return True


def bitmap_bytes(header):
    match = re.search(r"Bitmaps\[(\d+)\]", header.read_text(encoding="utf-8"))
    return int(match.group(1)) if match else 0


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    built = 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for prefix, candidates in FAMILIES:
            print(f"{prefix}:")
            work = tmp / prefix
            work.mkdir()
            try:
                files = source_files(candidates, work)
            except Exception as error:  # noqa: BLE001 - skip the family, firmware falls back to Inter
                print(f"  download failed: {error}")
                files = None
            if not files:
                print("  skipped (sources not found)")
                continue
            staged = work / "out"
            staged.mkdir()
            if not convert(prefix, files, staged):
                print("  skipped (conversion failed)")
                continue
            total = 0
            for header in sorted(staged.glob("*.generated.h")):
                total += bitmap_bytes(header)
                shutil.copy2(header, OUT / header.name)
            built += 1
            print(f"  ok: {len(FACES)} faces, {total / 1024:.0f} KB of glyph bitmaps")
    print(f"Generated {built}/{len(FAMILIES)} UI font families in {OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
