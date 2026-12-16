#!/usr/bin/env python3
"""Window and menu icon of a Sculptor Astro Soft desktop app: the drawing inside its splash medallion.

The icon is the medallion of the splash (art/splash/*.svg, a 336 x 336 drawing) without its astrolabe
ring: only the picture inside, cut to a circle, so at taskbar sizes the drawing takes the whole icon.
Every size is rendered from the vector drawing, not scaled down from a big PNG.

Usage: tools/app_icon.py MEDALLION.svg NAME OUTDIR
   ->  OUTDIR/NAME-<size>.png, OUTDIR/NAME.svg (the scalable icon), OUTDIR/NAME.ico (Windows)
       and OUTDIR/app_icon_img.h
Needs rsvg-convert.  The same file in every app.
"""
import os
import re
import subprocess
import sys

SIZES = (16, 22, 24, 32, 48, 64, 128, 256)
EMBED = (16, 24, 32, 48, 64, 128)          # the ones compiled into the program
ICO = (16, 24, 32, 48, 64, 256)            # the ones in the Windows .ico
CX = CY = 168.0                            # centre of the medallion in its 336 frame
R = 132.0                                  # radius of the picture inside the ring


def icon_svg(medallion):
    """The medallion's drawing cut to the circle inside the ring, framed to that circle."""
    t = medallion
    t, n = re.subn(r'viewBox="[^"]*"', f'viewBox="{CX - R:g} {CY - R:g} {2 * R:g} {2 * R:g}"', t, count=1)
    if not n:
        raise SystemExit("the medallion has no viewBox")
    t = re.sub(r'(<svg\b[^>]*?)\swidth="[^"]*"', r'\1', t, count=1)
    t = re.sub(r'(<svg\b[^>]*?)\sheight="[^"]*"', r'\1', t, count=1)
    t = re.sub(r'(<svg\b[^>]*>)',
               r'\1<defs><clipPath id="app-icon-disc">'
               f'<circle cx="{CX:g}" cy="{CY:g}" r="{R:g}"/></clipPath></defs>'
               r'<g clip-path="url(#app-icon-disc)">', t, count=1)
    return t.replace("</svg>", "</g></svg>")


def write_ico(pngs, path):
    """A Windows .ico with the PNGs inside (Windows Vista and later read them; 256 is written as 0)."""
    import struct
    blobs = [(s, open(pngs[s], "rb").read()) for s in ICO]
    out = struct.pack("<HHH", 0, 1, len(blobs))
    off = 6 + 16 * len(blobs)
    for s, b in blobs:
        out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(b), off)
        off += len(b)
    with open(path, "wb") as f:
        f.write(out + b"".join(b for _, b in blobs))


def main(medallion, name, outdir):
    os.makedirs(outdir, exist_ok=True)
    scalable = os.path.join(outdir, f"{name}.svg")
    open(scalable, "w").write(icon_svg(open(medallion).read()))
    pngs = {}
    for s in SIZES:
        png = os.path.join(outdir, f"{name}-{s}.png")
        subprocess.run(["rsvg-convert", "-w", str(s), "-h", str(s), "-o", png, scalable], check=True)
        pngs[s] = png
    write_ico(pngs, os.path.join(outdir, f"{name}.ico"))
    with open(os.path.join(outdir, "app_icon_img.h"), "w") as f:
        f.write(f"/* Window icon ({os.path.basename(medallion)} without its ring) at several sizes, "
                "compiled in by tools/app_icon.py; generated, do not edit */\n")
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
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
