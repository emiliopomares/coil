#!/usr/bin/env python3
"""Draws material_editor's PNG files: the toolbar icons and the sample brick textures.

Run from anywhere; writes next to itself. Needs only the standard library. The PNG files are
checked in, so this is only for changing the art.
"""
import math
import pathlib
import struct
import zlib

HERE = pathlib.Path(__file__).resolve().parent
ICON = 96  # Pixels per side; the art below is drawn on a 24 x 24 grid.
LINE = (0xD6, 0xD6, 0xDE)
BLUE = (0x6C, 0xAE, 0xFF)
GREEN = (0x7B, 0xC9, 0x7F)
AMBER = (0xF2, 0xC2, 0x30)
RED = (0xF0, 0x7A, 0x72)


def write_png(path, width, height, channels, data):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

    stride = width * channels
    rows = b"".join(b"\0" + bytes(data[y * stride:(y + 1) * stride]) for y in range(height))
    header = struct.pack(">IIBBBBB", width, height, 8, {3: 2, 4: 6}[channels], 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                     + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


# ---- Icons ----------------------------------------------------------------------------------------

def segment_distance(x, y, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = dx * dx + dy * dy
    t = 0.0 if length == 0 else max(0.0, min(1.0, ((x - a[0]) * dx + (y - a[1]) * dy) / length))
    return math.hypot(x - a[0] - t * dx, y - a[1] - t * dy)


def arc(cx, cy, radius, start, end, steps=40):
    """Points along an arc, in degrees clockwise from the right."""
    return [(cx + radius * math.cos(math.radians(start + (end - start) * i / steps)),
             cy + radius * math.sin(math.radians(start + (end - start) * i / steps)))
            for i in range(steps + 1)]


def icon(name, strokes, width=1.7):
    """Strokes: (points, colour) polylines on the 24 x 24 grid, later ones on top."""
    scale = ICON / 24
    data = bytearray(ICON * ICON * 4)
    for py in range(ICON):
        for px in range(ICON):
            x, y = (px + 0.5) / scale, (py + 0.5) / scale
            color, alpha = (0.0, 0.0, 0.0), 0.0
            for points, stroke in strokes:
                near = min(segment_distance(x, y, a, b) for a, b in zip(points, points[1:]))
                cover = max(0.0, min(1.0, (width / 2 - near) * scale + 0.5))
                out = cover + alpha * (1 - cover)
                if out > 0:
                    color = tuple((s * cover + c * alpha * (1 - cover)) / out
                                  for s, c in zip(stroke, color))
                alpha = out
            at = (py * ICON + px) * 4
            data[at:at + 4] = bytes([round(c) for c in color] + [round(alpha * 255)])
    write_png(HERE / f"{name}.png", ICON, ICON, 4, data)


def icons():
    page = [(6, 3.5), (14, 3.5), (18, 7.5), (18, 20.5), (6, 20.5), (6, 3.5)]
    fold = [(14, 3.5), (14, 7.5), (18, 7.5)]
    icon("new", [(page, LINE), (fold, LINE),
                 ([(9, 14), (15, 14)], GREEN), ([(12, 11), (12, 17)], GREEN)])
    icon("open", [([(3.5, 19), (3.5, 5.5), (9, 5.5), (11, 8), (19, 8), (19, 10.5)], LINE),
                  ([(3.5, 19), (6.5, 10.5), (21, 10.5), (18, 19), (3.5, 19)], AMBER)])
    icon("save", [([(4, 4), (16.5, 4), (20, 7.5), (20, 20), (4, 20), (4, 4)], LINE),
                  ([(8, 4), (8, 8.5), (15, 8.5), (15, 4)], LINE),
                  ([(7.5, 20), (7.5, 13), (16.5, 13), (16.5, 20)], BLUE)])
    back = [(5, 9.5), (14, 9.5)] + arc(14, 14.25, 4.75, -90, 90) + [(8.5, 19)]
    icon("undo", [(back, LINE), ([(9, 5), (4.5, 9.5), (9, 14)], BLUE)])
    mirrored = [(24 - x, y) for x, y in back]
    icon("redo", [(mirrored, LINE), ([(15, 5), (19.5, 9.5), (15, 14)], BLUE)])
    icon("add", [(arc(12, 12, 8.5, 0, 360, 72), LINE),
                 ([(8, 12), (16, 12)], GREEN), ([(12, 8), (12, 16)], GREEN)])
    icon("duplicate", [([(8.5, 8.5), (20, 8.5), (20, 20), (8.5, 20), (8.5, 8.5)], BLUE),
                       ([(5.5, 15.5), (4, 15.5), (4, 4), (15.5, 4), (15.5, 5.5)], LINE)])
    icon("delete", [([(4.5, 6.5), (19.5, 6.5)], RED), ([(9, 6.5), (9, 4), (15, 4), (15, 6.5)], RED),
                    ([(6.5, 6.5), (7.5, 20.5), (16.5, 20.5), (17.5, 6.5)], LINE),
                    ([(10.2, 10.5), (10.5, 16.5)], LINE), ([(13.8, 10.5), (13.5, 16.5)], LINE)])
    icon("frame", [([(4, 8.5), (4, 4), (8.5, 4)], LINE), ([(15.5, 4), (20, 4), (20, 8.5)], LINE),
                   ([(20, 15.5), (20, 20), (15.5, 20)], LINE), ([(8.5, 20), (4, 20), (4, 15.5)], LINE),
                   ([(9, 9.5), (15, 9.5), (15, 14.5), (9, 14.5), (9, 9.5)], BLUE)])
    icon("previews", [([(4, 5), (20, 5), (20, 19), (4, 19), (4, 5)], LINE),
                      ([(6.5, 16), (10.5, 10.5), (13.5, 14), (15.5, 12), (17.5, 16)], GREEN),
                      (arc(15.5, 8.6, 0.6, 0, 360, 12), AMBER)])


# ---- Brick textures -------------------------------------------------------------------------------

SIDE = 256
COLUMNS, ROWS = 4, 8
MORTAR = 5.0  # Pixels between bricks.


def lattice(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 2147483647 + 1274126177) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535


def noise(x, y, cells, seed):
    """Smooth noise that tiles over SIDE."""
    u, v = x / SIDE * cells, y / SIDE * cells
    x0, y0 = int(u), int(v)
    tx, ty = u - x0, v - y0
    tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)

    def at(i, j):
        return lattice((x0 + i) % cells, (y0 + j) % cells, seed)

    above = at(0, 0) + (at(1, 0) - at(0, 0)) * tx
    below = at(0, 1) + (at(1, 1) - at(0, 1)) * tx
    return above + (below - above) * ty


def brick(x, y):
    """(height 0..1, which brick) at a pixel; 0 is the mortar."""
    width, height = SIDE / COLUMNS, SIDE / ROWS
    row = int(y // height)
    shifted = (x + (width / 2 if row % 2 else 0)) % SIDE
    column = int(shifted // width)
    wobble = (noise(x, y, 32, 3) - 0.5) * 3.0
    edge = min(shifted % width, width - shifted % width, y % height, height - y % height)
    rise = max(0.0, min(1.0, (edge - MORTAR / 2 + wobble) / 4.0))
    return rise * rise * (3 - 2 * rise), row * COLUMNS + column


def bricks():
    heights, colors = [], bytearray()
    for y in range(SIDE):
        for x in range(SIDE):
            top, which = brick(x, y)
            grain = noise(x, y, 64, 1) * 0.6 + noise(x, y, 16, 2) * 0.4
            heights.append(top * (0.8 + 0.2 * grain) + (1 - top) * 0.1 * grain)
            tone = 0.75 + 0.35 * lattice(which, 7, 5)
            warm = 0.9 + 0.2 * lattice(which, 3, 9)
            shade = tone * (0.8 + 0.4 * grain)
            clay = (158 * shade * warm, 78 * shade, 58 * shade)
            mortar = [150 * (0.8 + 0.3 * grain)] * 3
            for c, m in zip(clay, mortar):
                colors.append(max(0, min(255, round(m + (c - m) * top))))
    write_png(HERE / "bricks.png", SIDE, SIDE, 3, colors)

    normals = bytearray()
    for y in range(SIDE):
        for x in range(SIDE):
            def height(i, j):
                return heights[((y + j) % SIDE) * SIDE + (x + i) % SIDE]
            nx = (height(-1, 0) - height(1, 0)) * 2.2
            ny = (height(0, 1) - height(0, -1)) * 2.2  # Green points up.
            length = math.sqrt(nx * nx + ny * ny + 1)
            normals += bytes(round((c / length * 0.5 + 0.5) * 255) for c in (nx, ny, 1))
    write_png(HERE / "bricks_normal.png", SIDE, SIDE, 3, normals)


if __name__ == "__main__":
    icons()
    bricks()
