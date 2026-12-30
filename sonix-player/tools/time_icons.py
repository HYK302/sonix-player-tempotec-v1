#!/usr/bin/env python3
"""Draw the Time, Timer, Alarm, Stream and Weather tiles from the streaming tile's artwork.

    python3 tools/time_icons.py            # writes src/gui/time/time_icon.c

The two overlapping circles are assets/icons/streaming.png as they are; only
the broadcast symbol in the lighter one is painted out and a clock drawn in its
place. Timer and Alarm are the same two circles in another hue, and Stream is
the streaming tile whole in violet, beside Time's teal. Each clock symbol is
also written as a white mask, for the themes that tint their glyphs.

Plain Python: needs neither Pillow nor an SVG renderer.
"""

import colorsys, math, struct, sys, zlib
from pathlib import Path

sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[1]
MENU = 92    # twice the 46 px a V1 tile draws it at
GLYPH = 48
LARGE = 96   # the main menu without its labels, where the tile is all picture
CX, CY = 86.8, 58.0    # the lighter circle's centre, where the symbol sits
SS = 4       # samples per pixel and axis


def read_png(path):
    b = path.read_bytes()
    pos, idat = 8, b''
    while pos < len(b):
        n, = struct.unpack('>I', b[pos:pos + 4])
        kind, data = b[pos + 4:pos + 8], b[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b'IHDR':
            w, h, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', data)
        elif kind == b'IDAT':
            idat += data
    assert colour == 6 and depth in (8, 16) and not interlace
    size = depth // 8
    step, stride = 4 * size, w * 4 * size
    raw, prev, out = zlib.decompress(idat), bytearray(stride), []
    for y in range(h):
        kind = raw[y * (stride + 1)]
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = row[i - step] if i >= step else 0
            up = prev[i]
            c = prev[i - step] if i >= step else 0
            if kind == 1: v = a
            elif kind == 2: v = up
            elif kind == 3: v = (a + up) // 2
            elif kind == 4:
                p = a + up - c
                pa, pb, pc = abs(p - a), abs(p - up), abs(p - c)
                v = a if pa <= pb and pa <= pc else up if pb <= pc else c
            else: v = 0
            row[i] = (row[i] + v) & 255
        prev = row
        out.append([tuple(float(row[x * step + k * size]) for k in range(4)) for x in range(w)])
    return out


def paint_out(img):
    """Fill the symbol from what surrounds it, so gradient and overlap carry on."""
    hole = []
    for y in range(len(img)):
        for x in range(len(img[0])):
            dx, dy = x + .5 - CX, y + .5 - CY
            r = math.hypot(dx, dy)
            sideways = abs(dy) < abs(dx) * math.tan(math.radians(58))
            if r < 9.5 or (sideways and (10 < r < 16.5 or 18 < r < 25)):
                hole.append((x, y))
    for _ in range(600):
        for x, y in hole:
            around = (img[y - 1][x], img[y + 1][x], img[y][x - 1], img[y][x + 1])
            img[y][x] = tuple(sum(p[k] for p in around) / 4 for k in range(4))


def segment(x, y, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    t = max(0., min(1., ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy or 1)))
    return math.hypot(x - ax - t * dx, y - ay - t * dy)


# Each symbol says whether a point is inked, in units where it reaches +-1.
W = .095    # half a stroke

def clock(x, y):
    return (abs(math.hypot(x, y) - .90) < W or segment(x, y, 0, 0, 0, -.52) < W or
            segment(x, y, 0, 0, .36, .22) < W)

def timer(x, y):
    return (abs(math.hypot(x, y - .16) - .74) < W or segment(x, y, 0, .16, .30, -.14) < W or
            segment(x, y, -.24, -.90, .24, -.90) < W or segment(x, y, 0, -.86, 0, -.60) < W or
            segment(x, y, .62, -.62, .74, -.50) < W)

def alarm(x, y):
    # A bell: a dome that flares into a rim, a stub on top and the clapper.
    def half(v):
        return .50 if v < -.20 else .50 + .30 * ((v + .20) / .65) ** 2
    dome = abs(math.hypot(x, y + .20) - .50) < W and y < -.20
    sides = -.20 <= y <= .45 and abs(abs(x) - half(y)) < W * 1.05
    rim = segment(x, y, -.80, .45, .80, .45) < W
    clapper = abs(math.hypot(x, y - .58) - .24) < W and y > .60
    return dome or sides or rim or clapper or segment(x, y, 0, -.92, 0, -.72) < W


def coverage(symbol, px, py, cx, cy, radius):
    hits = 0
    for j in range(SS):
        for i in range(SS):
            hits += symbol((px + (i + .5) / SS - cx) / radius, (py + (j + .5) / SS - cy) / radius)
    return hits / (SS * SS)


def recolour(img, hue, sat=1.0, val=1.0):
    out = []
    for row in img:
        line = []
        for r, g, b, a in row:
            _, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            line.append(tuple(255 * c for c in colorsys.hsv_to_rgb(hue / 360, min(1, s * sat), min(1, v * val))) + (a,))
        out.append(line)
    return out


def draw(img, symbol, radius=22.0, ink=.86):
    out = [list(row) for row in img]
    for y in range(int(CY - radius - 3), int(CY + radius + 4)):
        for x in range(int(CX - radius - 3), int(CX + radius + 4)):
            c = coverage(symbol, x, y, CX, CY, radius) * ink
            r, g, b, a = out[y][x]
            out[y][x] = (r + (255 - r) * c, g + (255 - g) * c, b + (255 - b) * c, a)
    return out


def resize(img, size):
    """Lanczos, in premultiplied colour so the edge does not turn dark."""
    src = len(img)
    scale = src / size
    weights = []
    for i in range(size):
        mid = (i + .5) * scale
        row = []
        for j in range(max(0, int(mid - 3 * scale)), min(src, int(mid + 3 * scale) + 1)):
            t = (j + .5 - mid) / scale
            if abs(t) < 3:
                row.append((j, 1. if t == 0 else 3 * math.sin(math.pi * t) * math.sin(math.pi * t / 3) / (math.pi * t) ** 2))
        total = sum(w for _, w in row)
        weights.append([(j, w / total) for j, w in row])
    pre = [[(r * a / 255, g * a / 255, b * a / 255, a) for r, g, b, a in row] for row in img]
    wide = [[tuple(sum(row[j][k] * w for j, w in ws) for k in range(4)) for ws in weights] for row in pre]
    out = []
    for ws in weights:
        line = []
        for x in range(size):
            r, g, b, a = (sum(wide[j][x][k] * w for j, w in ws) for k in range(4))
            a = max(0., min(255., a))
            line.append(tuple(int(max(0, min(255, round(c * 255 / a)))) if a >= .5 else 0 for c in (r, g, b)) + (int(round(a)),))
        out.append(line)
    return out


def mask(symbol, size=GLYPH):
    half = size / 2
    return [[(255, 255, 255, int(round(255 * coverage(symbol, x, y, half, half, half - size / 24)))) for x in range(size)]
            for y in range(size)]


def emit(name, img):
    size = len(img)
    alpha = name.endswith("_large")    # A8, like the rest of that menu's masks
    data = [c for row in img for r, g, b, a in row for c in ((a,) if alpha else (b, g, r, a))]
    lines = ["\t" + " ".join(f"0x{c:02x}," for c in data[i:i + 16]) for i in range(0, len(data), 16)]
    return (f"static const uint8_t {name}_data[] = {{\n" + "\n".join(lines) + "\n};\n\n"
            f"const lv_image_dsc_t {name} = {{\n\t.header = {{\n\t\t.magic = LV_IMAGE_HEADER_MAGIC,\n"
            f"\t\t.cf = LV_COLOR_FORMAT_{'A8' if alpha else 'ARGB8888'},\n\t\t.w = {size},\n\t\t.h = {size},\n"
            f"\t\t.stride = {size if alpha else size * 4},\n\t}},\n"
            f"\t.data_size = sizeof({name}_data),\n\t.data = {name}_data,\n}};\n")


def build():
    from weather_icons import PICTURES    # it borrows this file's pen in turn
    weather = PICTURES["partly"]
    base = read_png(ROOT / "assets" / "icons" / "streaming.png")
    stream = recolour(base, 262, .82, 1.18)
    paint_out(base)
    return {
        "icon_time_menu": resize(draw(base, clock), MENU),
        "icon_timer_menu": resize(draw(recolour(base, 28, 1.0, 1.22), timer, 24.0), MENU),
        "icon_alarm_menu": resize(draw(recolour(base, 262, .82, 1.18), alarm, 23.0), MENU),
        "icon_stream_menu": resize(stream, MENU),
        "icon_weather_menu": resize(draw(recolour(base, 212, 1.0, 1.15), weather, 25.0), MENU),
        "icon_time_glyph": mask(clock),
        "icon_time_glyph_large": mask(clock, LARGE),
        "icon_timer_glyph": mask(timer),
        "icon_alarm_glyph": mask(alarm),
        "icon_weather_glyph": mask(weather),
    }


if __name__ == "__main__":
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "src" / "gui" / "time" / "time_icon.c"
    text = ("// GENERATED by tools/time_icons.py -- do not edit.\n"
            "// menu: the coloured tile pictures. glyph: white masks for the themes that tint.\n"
            '#include "time_icon.h"\n\n' + "\n".join(emit(n, i) for n, i in build().items()))
    out.write_text(text, encoding="utf-8", newline="\n")
    print("wrote", out)