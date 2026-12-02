#!/usr/bin/env python3
"""Window icon of the Sculptor Astro Soft desktop apps: the constellation of Sculptor, as in the brand mark.

The same picture is drawn separately for each size, so the small ones stay legible: at 16-24 px only the
lines and the five stars, from 32 px the stars get short spikes, and from 64 px the halo and faint background
stars of the brand mark.  Positions come from the brand mark (uranographia-android/assets/brand/make_brand.py).

Usage: tools/app_icon.py OUTDIR   ->  OUTDIR/sculptor-astro-soft-<size>.png, sculptor-astro-soft.svg, app_icon_img.h
Needs rsvg-convert.
"""
import math
import os
import random
import subprocess
import sys

# star centres and core radii in the 512 frame of the brand mark (alpha, delta, gamma, beta and the minor star)
STARS = {"alpha": (205.5, 406.0, 10.0), "delta": (188.4, 193.7, 7.5), "gamma": (249.8, 106.0, 8.7),
         "beta": (323.6, 151.3, 9.3), "mid": (248.0, 314.3, 5.8)}
LINES = [("alpha", "delta"), ("delta", "gamma"), ("gamma", "beta"), ("beta", "alpha")]
SIZES = (16, 22, 24, 32, 48, 64, 128, 256)
EMBED = (16, 24, 32, 48, 64, 128)          # the ones compiled into the programs
BG1, BG2, GOLD1, GOLD2 = "#16224a", "#05070f", "#ffd978", "#f0a63a"


def svg(s):
    """The icon drawn for an s x s pixel grid."""
    small, mid = s < 32, s < 64
    pad = 0.0 if s < 32 else s * 0.04                     # the rounded tile fills the cell at small sizes
    tile = s - 2 * pad
    fill = 0.80 if small else 0.76 if mid else 0.70       # constellation height / tile
    ys = [v[1] for v in STARS.values()]; xs = [v[0] for v in STARS.values()]
    k = tile * fill / (max(ys) - min(ys))
    cx, cy = (max(xs) + min(xs)) / 2, (max(ys) + min(ys)) / 2
    P = {n: (s / 2 + (x - cx) * k, s / 2 + (y - cy) * k) for n, (x, y, r) in STARS.items()}
    lw = max(1.0, s / 22) if small else max(1.4, s / 30) if mid else s / 60
    rr = {n: r / 10.0 for n, (x, y, r) in STARS.items()}  # relative brightness, alpha = 1
    core = {n: (max(1.15, s / 11 * rr[n]) if small else s / 15 * rr[n] if mid else s / 26 * rr[n]) for n in STARS}
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{s}" height="{s}" viewBox="0 0 {s} {s}">',
           '<defs><radialGradient id="bg" cx="50%" cy="38%" r="75%">'
           f'<stop offset="0" stop-color="{BG1}"/><stop offset="1" stop-color="{BG2}"/></radialGradient>'
           '<radialGradient id="halo"><stop offset="0" stop-color="#ffd978" stop-opacity="0.6"/>'
           '<stop offset="1" stop-color="#ffd978" stop-opacity="0"/></radialGradient>'
           f'<linearGradient id="gold" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="{GOLD1}"/>'
           f'<stop offset="1" stop-color="{GOLD2}"/></linearGradient></defs>',
           f'<rect x="{pad:.2f}" y="{pad:.2f}" width="{tile:.2f}" height="{tile:.2f}" rx="{tile * 0.19:.2f}" fill="url(#bg)"/>']
    if s >= 64:                                           # faint field stars, away from the figure
        rnd = random.Random(7)
        for _ in range(int(s * 0.16)):
            x, y = rnd.uniform(pad + tile * 0.06, s - pad - tile * 0.06), rnd.uniform(pad + tile * 0.06, s - pad - tile * 0.06)
            if min(math.hypot(x - px, y - py) for px, py in P.values()) < s * 0.09:
                continue
            out.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="{rnd.uniform(0.3, 0.8) * s / 256:.2f}" fill="#cfe0ff" '
                       f'opacity="{rnd.uniform(0.25, 0.7):.2f}"/>')
    for a, b in LINES:
        out.append(f'<line x1="{P[a][0]:.2f}" y1="{P[a][1]:.2f}" x2="{P[b][0]:.2f}" y2="{P[b][1]:.2f}" '
                   f'stroke="url(#gold)" stroke-width="{lw:.2f}" stroke-linecap="round"/>')
    for n, (x, y) in P.items():
        r = core[n]
        if not small:
            if s >= 64:
                out.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="{r * 3.4:.2f}" fill="url(#halo)"/>')
            L, w = r * (3.6 if s >= 64 else 2.1), r * (0.45 if s >= 64 else 0.35)
            out.append(f'<path d="M{x:.2f},{y - L:.2f} L{x + w:.2f},{y - w:.2f} L{x + L:.2f},{y:.2f} L{x + w:.2f},{y + w:.2f} '
                       f'L{x:.2f},{y + L:.2f} L{x - w:.2f},{y + w:.2f} L{x - L:.2f},{y:.2f} L{x - w:.2f},{y - w:.2f} Z" '
                       'fill="#ffe9b0" opacity="0.9"/>')
        out.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="{r:.2f}" fill="#fff6df"/>')
    out.append('</svg>\n')
    return "\n".join(out)


def main(outdir):
    os.makedirs(outdir, exist_ok=True)
    pngs = {}
    for s in SIZES:
        src = os.path.join(outdir, f"sculptor-astro-soft-{s}.svg")
        png = os.path.join(outdir, f"sculptor-astro-soft-{s}.png")
        open(src, "w").write(svg(s))
        subprocess.run(["rsvg-convert", "-w", str(s), "-h", str(s), "-o", png, src], check=True)
        os.remove(src)
        pngs[s] = png
    open(os.path.join(outdir, "sculptor-astro-soft.svg"), "w").write(svg(256))
    with open(os.path.join(outdir, "app_icon_img.h"), "w") as f:
        f.write("/* Window icon (Sculptor constellation) at several sizes, compiled in by tools/app_icon.py;"
                " generated, do not edit */\n")
        for s in EMBED:
            data = open(pngs[s], "rb").read()
            f.write(f"static const unsigned char app_icon_{s}[] = {{\n")
            for i in range(0, len(data), 16):
                f.write("    " + ", ".join("0x%02x" % b for b in data[i:i + 16]) + ",\n")
            f.write("};\n")
        f.write("static const struct { const unsigned char *png; unsigned len; } app_icon_png[] = {\n")
        for s in EMBED:
            f.write(f"    {{ app_icon_{s}, sizeof app_icon_{s} }},\n")
        f.write("};\n")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else ".")
