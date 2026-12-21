#!/usr/bin/env python3
"""Coverage masks for the interface's toasts and the battery screens (empty,
charging, charged), from the Penpot mock-ups: apps/shell/toast_art.h.

Each mask is one ink: 0 none, 255 full. An icon is a shape (the kind's
colour) and a glyph drawn over it. Rasterised by ImageMagick at 4x, then
box-filtered down, so each pixel holds its share of the shape.

The battery's outline and levels are the mock-up's own pixels, exported
from Penpot over white (tools/ipod6g/art/): a pixel's ink is read back from
how far one channel is from white towards the ink's.

    tools/ipod6g/toast_art.py > apps/shell/toast_art.h
"""
import math
import os
import subprocess

ART = os.path.join(os.path.dirname(os.path.abspath(__file__)), "art")

ICON = 20
# the charging bolt, in the battery's 96x52
BOLT = "M44 12 L33 29 L40 29 L38 40 L49 23 L42 23 Z"
MASKS = [
    # name, width, height, SVG body (white on black)
    ("done_shape", ICON, ICON, '<circle cx="10" cy="10" r="10"/>'),
    ("done_glyph", ICON, ICON,
     '<path d="M5.6 10.4 L8.6 13.4 L14.6 7.2" fill="none" stroke="#fff" '
     'stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>'),
    ("info_shape", ICON, ICON, '<circle cx="10" cy="10" r="10"/>'),
    ("info_glyph", ICON, ICON,
     '<rect x="8.9" y="8.6" width="2.2" height="6.4" rx="1.1"/>'
     '<circle cx="10" cy="5.9" r="1.35"/>'),
    ("warn_shape", ICON, ICON,
     '<path d="M10 1.2 L19.4 18.4 H0.6 Z" stroke="#fff" stroke-width="1.2" '
     'stroke-linejoin="round"/>'),
    ("warn_glyph", ICON, ICON,
     '<rect x="8.95" y="6.8" width="2.1" height="6.4" rx="1"/>'
     '<circle cx="10" cy="15.6" r="1.25"/>'),
    ("error_shape", ICON, ICON, '<circle cx="10" cy="10" r="10"/>'),
    ("error_glyph", ICON, ICON,
     '<path d="M6.6 6.6 L13.4 13.4 M13.4 6.6 L6.6 13.4" stroke="#fff" '
     'stroke-width="2.2" stroke-linecap="round"/>'),
    ("phones", ICON, ICON,
     '<path d="M3.2 12.5 V10 a6.8 6.8 0 0 1 13.6 0 V12.5" fill="none" '
     'stroke="#fff" stroke-width="2" stroke-linecap="round"/>'
     '<rect x="2" y="11.2" width="4.2" height="7" rx="1.4"/>'
     '<rect x="13.8" y="11.2" width="4.2" height="7" rx="1.4"/>'),
    ("battery", ICON, ICON,
     '<rect x="1" y="5" width="15.5" height="10" rx="1.8" fill="none" '
     'stroke="#fff" stroke-width="2"/>'
     '<rect x="17.2" y="8" width="1.8" height="4" rx="0.6"/>'
     '<rect x="3.4" y="7.4" width="3" height="5.2" rx="0.6"/>'),
    # the battery's outline, a bolt in it
    ("charging", ICON, ICON,
     '<rect x="1" y="5" width="15.5" height="10" rx="1.8" fill="none" '
     'stroke="#fff" stroke-width="2"/>'
     '<rect x="17.2" y="8" width="1.8" height="4" rx="0.6"/>'
     '<path d="M9.6 6 L6.5 10.9 L8.5 10.9 L7.9 14 L11 9.1 L9 9.1 Z"/>'),
    # the keyboard's keys: space and delete; its marks inside the ring:
    # cancel (MENU), done (PLAY), cursor left and right (PREV, NEXT)
    ("kb_space", 11, 6,
     '<path d="M1.5 0.5 V4.7 H9.5 V0.5" fill="none" stroke="#fff" '
     'stroke-width="1.6"/>'),
    ("kb_delete", 14, 10,
     '<path d="M1 5 L4 1 H12.5 V9 H4 Z M6.5 3.4 L10 6.6 M10 3.4 L6.5 6.6" '
     'fill="none" stroke="#fff" stroke-width="1.3" stroke-linejoin="round"/>'),
    ("kb_cancel", 10, 10,
     '<path d="M1 1 L9 9 M9 1 L1 9" stroke="#fff" stroke-width="2"/>'),
    ("kb_done", 12, 10,
     '<path d="M1 5 L4.5 8.5 L11 2" fill="none" stroke="#fff" '
     'stroke-width="2"/>'),
    ("kb_left", 7, 12,
     '<path d="M5.5 1 L1 6 L5.5 11" fill="none" stroke="#fff" '
     'stroke-width="2"/>'),
    ("kb_right", 7, 12,
     '<path d="M1.5 1 L6 6 L1.5 11" fill="none" stroke="#fff" '
     'stroke-width="2"/>'),
]

# the charging bolt, its 1.5 px edge outside it (the accent) and its face
# (on the accent): drawn in the battery's 96x52, kept to the edge's box
BOLT_MASKS = [
    ("batt_bolt_edge",
     f'<path d="{BOLT}" stroke="#fff" stroke-width="3" stroke-linejoin="miter"/>'),
    ("batt_bolt", f'<path d="{BOLT}"/>'),
]

# the battery, 96x52: file, the channel read, that channel in the ink
PNGS = [
    ("batt_body", "battery_body.png", "R", 0x04),       # the accent
    ("batt_sliver", "battery_sliver.png", "G", 0x48),   # the empty red
    ("batt_full", "battery_full.png", "R", 0x04),       # the accent
]

# the empty Podcasts and Audiobooks panels' illustrations, drawn in
# Inkscape black on white, 108x108 (tools/ipod6g/art/)
PANEL = 108
SVGS = [
    ("podcasts", "podcasts.svg"),
    ("audiobooks", "audiobooks.svg"),
]

# the charged tick, 4 px wide, round joint, square-cut ends
TICK = [(31, 26), (39, 34), (54, 18)]
TICK_HALF = 2


def raster(w, h, body):
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" '
           f'viewBox="0 0 {w} {h}"><rect width="{w}" height="{h}" fill="#000"/>'
           f'<g fill="#fff">{body}</g></svg>')
    out = subprocess.run(
        ["magick", "-density", "384", "svg:-", "-filter", "box", "-resize",
         f"{w}x{h}!", "-colorspace", "gray", "-depth", "8", "gray:-"],
        input=svg.encode(), capture_output=True, check=True).stdout
    assert len(out) == w * h, (w, h, len(out))
    return out


def from_svg(path, size):
    out = subprocess.run(
        ["magick", "-density", "384", path, "-background", "white",
         "-flatten", "-filter", "box", "-resize", f"{size}x{size}!",
         "-colorspace", "gray", "-depth", "8", "gray:-"],
        capture_output=True, check=True).stdout
    assert len(out) == size * size, (path, len(out))
    return bytes(255 - v for v in out)


def from_png(path, channel, ink):
    out = subprocess.run(
        ["magick", path, "-channel", channel, "-separate", "-depth", "8",
         "gray:-"], capture_output=True, check=True).stdout
    w, h = (int(v) for v in subprocess.run(
        ["magick", "identify", "-format", "%w %h", path],
        capture_output=True, check=True, text=True).stdout.split())
    assert len(out) == w * h, (path, len(out))
    return w, h, bytes(min(255, round((255 - v) * 255 / (255 - ink))) for v in out)


def tick():
    """The tick's coverage, and for each pixel how far along the stroke it
    lies (0..255 of its length), for it to draw itself."""
    segs, at = [], 0.0
    for (ax, ay), (bx, by) in zip(TICK, TICK[1:]):
        n = math.hypot(bx - ax, by - ay)
        segs.append((ax, ay, (bx - ax) / n, (by - ay) / n, n, at))
        at += n
    total = at
    xs = [p[0] for p in TICK]
    ys = [p[1] for p in TICK]
    x0, x1 = min(xs) - 3, max(xs) + 3
    y0, y1 = min(ys) - 3, max(ys) + 3
    w, h, ss = x1 - x0, y1 - y0, 8
    cov, pos = bytearray(w * h), bytearray(w * h)
    for j in range(h):
        for i in range(w):
            hit, best = 0, None
            for sj in range(ss):
                for si in range(ss):
                    px = x0 + i + (si + 0.5) / ss
                    py = y0 + j + (sj + 0.5) / ss
                    for k, (ax, ay, ux, uy, n, a) in enumerate(segs):
                        s = (px - ax) * ux + (py - ay) * uy
                        d = abs((px - ax) * uy - (py - ay) * ux)
                        if 0 <= s <= n and d <= TICK_HALF:
                            hit += 1
                            best = a + s if best is None else min(best, a + s)
                            break
                    else:
                        jx, jy = TICK[1]
                        if math.hypot(px - jx, py - jy) <= TICK_HALF:
                            hit += 1
                            best = segs[1][5] if best is None else min(best, segs[1][5])
            cov[j * w + i] = round(hit * 255 / (ss * ss))
            pos[j * w + i] = round((best or 0) * 255 / total)
    return x0, y0, w, h, bytes(cov), bytes(pos)


def emit(name, w, h, data):
    print(f"#define ART_{name.upper()}_W {w}")
    print(f"#define ART_{name.upper()}_H {h}")
    print(f"static const unsigned char art_{name}[{w * h}] = {{")
    for y in range(h):
        print("    " + "".join(f"{v}," for v in data[y * w:(y + 1) * w]))
    print("};")


print("/* generated by tools/ipod6g/toast_art.py: coverage masks, 0..255 */")
for name, w, h, body in MASKS:
    emit(name, w, h, raster(w, h, body))
for name, png, channel, ink in PNGS:
    emit(name, *from_png(os.path.join(ART, png), channel, ink))
print(f"#define ART_PANEL_W {PANEL}")
print(f"#define ART_PANEL_H {PANEL}")
for name, svg in SVGS:
    emit(name, PANEL, PANEL, from_svg(os.path.join(ART, svg), PANEL))
# the folder's mark before a folder's name, 12x12
emit("folder", 12, 12, from_svg(os.path.join(ART, "folder.svg"), 12))
bolts = [raster(96, 52, body) for _, body in BOLT_MASKS]
on = [(i % 96, i // 96) for i, v in enumerate(bolts[0]) if v]
bx, by = min(p[0] for p in on), min(p[1] for p in on)
bw, bh = max(p[0] for p in on) + 1 - bx, max(p[1] for p in on) + 1 - by
print(f"#define ART_BATT_BOLT_X {bx}")
print(f"#define ART_BATT_BOLT_Y {by}")
for (name, _), data in zip(BOLT_MASKS, bolts):
    emit(name, bw, bh, b"".join(data[(by + j) * 96 + bx:(by + j) * 96 + bx + bw]
                                for j in range(bh)))
tx, ty, tw, th, tcov, tpos = tick()
print(f"#define ART_BATT_TICK_X {tx}")
print(f"#define ART_BATT_TICK_Y {ty}")
emit("batt_tick", tw, th, tcov)
print("/* how far along the tick each pixel lies, 0..255 */")
emit("batt_tick_pos", tw, th, tpos)
