#!/usr/bin/env python3
"""Genere font_ui.h : polices de l'interface "Studio" (DejaVu Sans, normal + gras, 5 tailles).

Chaque glyphe est rendu avec Pillow (anticrenelage 8 bits), recadre sur sa zone encree et
stocke dans un tableau d'octets unique par police. Couvre l'ASCII, le Latin-1 (accents
francais) et quelques signes typographiques (oe, guillemets, tirets, points de suspension,
puce, euro).

Usage : python3 tools/gen_fonts.py > font_ui.h
"""
import os
import sys
from PIL import Image, ImageDraw, ImageFont

FONT_DIRS = ["/usr/share/fonts/truetype/dejavu", "/usr/share/fonts/dejavu", "."]

# (identifiant C, fichier, taille en pixels)
FONTS = [
    ("UIF_TITLE",   "DejaVuSans-Bold.ttf", 46),
    ("UIF_HEADING", "DejaVuSans-Bold.ttf", 32),
    ("UIF_BODY",    "DejaVuSans.ttf",      27),
    ("UIF_BODY_B",  "DejaVuSans-Bold.ttf", 27),
    ("UIF_SMALL",   "DejaVuSans.ttf",      22),
    ("UIF_SMALL_B", "DejaVuSans-Bold.ttf", 22),
]

CODEPOINTS = sorted(set(
    list(range(0x20, 0x7F)) + list(range(0xA0, 0x100)) +
    [0x152, 0x153, 0x178, 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D,
     0x2022, 0x2026, 0x20AC, 0x2190, 0x2191, 0x2192, 0x2193, 0x2605, 0x2606]
))


def find_font(name):
    for d in FONT_DIRS:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return p
    sys.exit(f"police introuvable : {name}")


def render_font(cid, file, size):
    font = ImageFont.truetype(find_font(file), size)
    ascent, descent = font.getmetrics()
    line_h = ascent + descent
    pad = size
    glyphs, blob = [], bytearray()
    for cp in CODEPOINTS:
        ch = chr(cp)
        try:
            adv = int(round(font.getlength(ch)))
        except Exception:
            continue
        img = Image.new("L", (adv + 2 * pad, line_h + 2 * pad), 0)
        ImageDraw.Draw(img).text((pad, pad), ch, font=font, fill=255, anchor="la")
        box = img.getbbox()
        if box is None:  # espace
            glyphs.append((cp, adv, 0, 0, 0, 0, len(blob)))
            continue
        crop = img.crop(box)
        bx, by = box[0] - pad, box[1] - pad
        glyphs.append((cp, adv, bx, by, crop.width, crop.height, len(blob)))
        blob += crop.tobytes()
    return line_h, ascent, glyphs, blob


def main():
    out = sys.stdout
    out.write("// Fichier genere par tools/gen_fonts.py - ne pas modifier a la main\n")
    out.write("#ifndef FONT_UI_H\n#define FONT_UI_H\n#include <stdint.h>\n\n")
    out.write("struct UIGlyph { uint32_t cp; int16_t adv, bx, by; uint16_t bw, bh; uint32_t off; };\n")
    out.write("struct UIFont { int lineH; int ascent; int count; const UIGlyph* glyphs; const uint8_t* px; };\n\n")
    out.write("enum { " + ", ".join(f[0] for f in FONTS) + ", UIF_COUNT };\n\n")
    names = []
    for cid, file, size in FONTS:
        line_h, ascent, glyphs, blob = render_font(cid, file, size)
        base = "g_" + cid.lower()
        out.write(f"// {cid} : {file} {size}px, {len(glyphs)} glyphes, {len(blob)} octets\n")
        out.write(f"static const uint8_t {base}_px[{max(1, len(blob))}] = {{")
        for i, b in enumerate(blob):
            if i % 32 == 0:
                out.write("\n")
            out.write(f"{b},")
        if not blob:
            out.write("0")
        out.write("\n};\n")
        out.write(f"static const UIGlyph {base}_glyphs[{len(glyphs)}] = {{\n")
        for g in glyphs:
            out.write("  {%d,%d,%d,%d,%d,%d,%d},\n" % g)
        out.write("};\n\n")
        names.append(f"  {{ {line_h}, {ascent}, {len(glyphs)}, {base}_glyphs, {base}_px }}")
    out.write("static const UIFont g_uiFonts[UIF_COUNT] = {\n" + ",\n".join(names) + "\n};\n\n#endif\n")


if __name__ == "__main__":
    main()
