"""Makes the small fonts of the fallback tests. Needs fontTools; run it in this folder.

All have 1000 units per em and an advance of 1000:
- boxes.ttf: U+4E00, a square from (0, 0) to (500, 500), and U+2600, the same.
- layers.ttf (COLR): U+1F600, that square in red.
- pictures.ttf (sbix): U+2602 and U+1F601, a 2 x 2 PNG picture at 2 pixels per em: red, green above
  blue, and half-transparent white.
"""

import struct
import zlib

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import newTable
from fontTools.ttLib.tables.sbixGlyph import Glyph
from fontTools.ttLib.tables.sbixStrike import Strike


def square():
    pen = TTGlyphPen(None)
    pen.moveTo((0, 0))
    pen.lineTo((0, 500))
    pen.lineTo((500, 500))
    pen.lineTo((500, 0))
    pen.closePath()
    return pen.glyph()


def builder(name, characters):
    glyphs = [".notdef", "box"]
    font = FontBuilder(1000, isTTF=True)
    font.setupGlyphOrder(glyphs)
    font.setupCharacterMap({character: "box" for character in characters})
    font.setupGlyf({".notdef": TTGlyphPen(None).glyph(), "box": square()})
    font.setupHorizontalMetrics({glyph: (1000, 0) for glyph in glyphs})
    font.setupHorizontalHeader(ascent=800, descent=-200)
    font.setupNameTable({"familyName": name, "styleName": "Regular"})
    font.setupOS2()
    font.setupPost()
    # The same file each time.
    font.updateHead(created=0, modified=0)
    font.font.recalcTimestamp = False
    return font


def png(pixels):
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    rows = b"".join(b"\0" + b"".join(bytes(pixel) for pixel in row) for row in pixels)
    header = struct.pack(">IIBBBBB", len(pixels[0]), len(pixels), 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


boxes = builder("Coil Test Boxes", [0x4E00, 0x2602])
boxes.save("boxes.ttf")

layers = builder("Coil Test Layers", [0x1F600])
layers.setupCOLR({"box": [("box", 0)]})
layers.setupCPAL([[(1.0, 0.0, 0.0, 1.0)]])
layers.save("layers.ttf")

pictures = builder("Coil Test Pictures", [0x2602, 0x1F601])
table = newTable("sbix")
table.version = 1
table.flags = 1
strike = Strike(ppem=2, resolution=72)
strike.glyphs[".notdef"] = Glyph(glyphName=".notdef")
strike.glyphs["box"] = Glyph(
    glyphName="box", graphicType="png ",
    imageData=png([[(255, 0, 0, 255), (0, 255, 0, 255)],
                   [(0, 0, 255, 255), (255, 255, 255, 128)]]),
    originOffsetX=0, originOffsetY=0)
table.strikes = {2: strike}
pictures.font["sbix"] = table
pictures.save("pictures.ttf")
