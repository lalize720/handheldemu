#!/usr/bin/env python3
"""Builds the Play Store icon and feature graphic (SVG) from the app's launcher icon
vectors and the app name in android/gradle.properties. Then run render.js to make PNGs:
    python3 tools/store-art/make_svgs.py && node tools/store-art/render.js
"""
import pathlib
import re

root = pathlib.Path(__file__).resolve().parents[2]
res = root / "android/app/src/main/res/drawable"
out = root / "docs/store"
out.mkdir(parents=True, exist_ok=True)
props = (root / "android/gradle.properties").read_text()
app_name = re.search(r"^appName=(.*)$", props, re.M).group(1).strip()


def paths(name):
    s = (res / name).read_text()
    parts = []
    for m in re.finditer(r"<path([^>]*)/>", s, re.S):
        a = m.group(1)
        col = re.search(r'fillColor="#([0-9A-Fa-f]+)"', a).group(1)
        alpha = 1.0
        if len(col) == 8:
            alpha, col = int(col[:2], 16) / 255, col[2:]
        fa = re.search(r'fillAlpha="([\d.]+)"', a)
        if fa:
            alpha = float(fa.group(1))
        d = re.search(r'pathData="([^"]+)"', a).group(1)
        rule = "evenodd" if "evenOdd" in a else "nonzero"
        parts.append(f'<path fill="#{col}" fill-opacity="{alpha}" fill-rule="{rule}" d="{d}"/>')
    return "\n".join(parts)


bg, fg = paths("ic_launcher_background.xml"), paths("ic_launcher_foreground.xml")
# Store icon: the central 72 of the 108 canvas (what launchers show), full bleed; Play adds the mask.
(out / "icon.svg").write_text(
    f'<svg xmlns="http://www.w3.org/2000/svg" width="512" height="512" viewBox="18 18 72 72">{bg}{fg}</svg>')
(out / "feature-graphic.svg").write_text(f'''<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="500" viewBox="0 0 1024 500">
<rect width="1024" height="500" fill="#0F766E"/><path d="M0,0H1024L0,500Z" fill="#14B8A6" fill-opacity="0.35"/>
<g transform="translate(70,30) scale(4.4) translate(-18,-12)">{fg}</g>
<text x="430" y="230" font-family="DejaVu Sans, sans-serif" font-size="72" font-weight="bold" fill="#F1F5F9">{app_name}</text>
<text x="432" y="300" font-family="DejaVu Sans, sans-serif" font-size="34" fill="#CCFBF1">Play your own handheld games</text>
</svg>''')
print("wrote", out / "icon.svg", out / "feature-graphic.svg")
