#!/usr/bin/env python3
"""Writes the SD-card font list for the Tinta personal build.

Copies a few families from lib/EpdFont/scripts/sd-fonts.yaml and adds Google
Fonts families (Roboto, Google Sans, Outfit, Geist) whose current file names are
looked up in the google/fonts repository at build time. Families without an
italic reuse their upright files for the italic styles.

Usage: tinta_fonts.py OUTPUT_YAML
"""
import json
import os
import sys
import urllib.parse
import urllib.request
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "lib/EpdFont/scripts/sd-fonts.yaml"
# Bitter is no longer built into the firmware (Tinta build); it ships here instead.
KEEP = ["Literata", "NotoSansExtended", "AtkinsonHyperlegibleNext", "Bitter"]
# (display name, google/fonts ofl directory candidates, description)
GOOGLE = [
    ("Roboto", ["roboto"], "Google's neo-grotesque sans"),
    ("Google Sans", ["googlesans", "googlesansflex"], "Google's brand sans-serif"),
    ("Outfit", ["outfit"], "Geometric sans-serif"),
    ("Geist", ["geist"], "Vercel's modern sans-serif"),
]
SIZES = [8, 9, 10, 12, 14, 16, 18, 20]


def list_dir(directory):
    url = f"https://api.github.com/repos/google/fonts/contents/ofl/{directory}"
    request = urllib.request.Request(url, headers={"Accept": "application/vnd.github+json"})
    token = os.environ.get("GITHUB_TOKEN")
    if token:
        request.add_header("Authorization", f"Bearer {token}")
    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            return [entry["name"] for entry in json.load(response)]
    except Exception as error:  # noqa: BLE001 - report and skip this family
        print(f"  {directory}: not available ({error})")
        return None


def raw_url(directory, name):
    return f"https://raw.githubusercontent.com/google/fonts/main/ofl/{directory}/{urllib.parse.quote(name)}"


def style(directory, name, weight):
    spec = {"url": raw_url(directory, name)}
    if "[" in name:  # variable font: pin the weight, other axes stay at their defaults
        spec["variable"] = {"wght": weight}
    return spec


def google_family(display, candidates, description):
    for directory in candidates:
        names = list_dir(directory)
        if not names:
            continue
        ttfs = [n for n in names if n.endswith(".ttf")]
        upright = [n for n in ttfs if "Italic" not in n]
        italic = [n for n in ttfs if "Italic" in n]
        if not upright:
            continue
        variable = [n for n in upright if "[" in n]
        if variable:
            regular = bold = variable[0]
            ital = bold_ital = ([n for n in italic if "[" in n] or [None])[0]
        else:  # static files: Foo-Regular.ttf, Foo-Bold.ttf, ...
            def pick(suffix):
                return next((n for n in ttfs if n.endswith(f"-{suffix}.ttf")), None)
            regular, bold = pick("Regular") or upright[0], pick("Bold") or upright[0]
            ital, bold_ital = pick("Italic"), pick("BoldItalic")
        styles = {
            "regular": style(directory, regular, 400),
            "bold": style(directory, bold, 700),
            "italic": style(directory, ital or regular, 400),
            "bolditalic": style(directory, bold_ital or ital or bold, 700),
        }
        print(f"  {display}: ofl/{directory} -> {regular}, {ital or '(no italic)'}")
        return {
            "name": display,
            "description": description,
            "languages": "Latin",
            "intervals": "latin-ext",
            "sizes": SIZES,
            "styles": styles,
        }
    print(f"  {display}: skipped (not found in google/fonts)")
    return None


def main():
    out = Path(sys.argv[1])
    base = yaml.safe_load(BASE.read_text(encoding="utf-8"))
    families = [f for f in base["families"] if f["name"] in KEEP]
    for display, candidates, description in GOOGLE:
        family = google_family(display, candidates, description)
        if family:
            families.append(family)
    out.write_text(yaml.safe_dump({"families": families}, sort_keys=False, allow_unicode=True), encoding="utf-8")
    print(f"Wrote {len(families)} families to {out}")


if __name__ == "__main__":
    main()
