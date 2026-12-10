#!/usr/bin/env python3
"""
KumiOS Font-Generator
=====================
Erzeugt aus TrueType-Schriften (Inter, Material Symbols Rounded) kantengeglättete
4-Bit-Glyphen-Atlanten als C-Header für die Firmware.

    .venv/bin/python tools/fontgen.py

Ausgabe: firmware/src/gfx/fonts_data.h

Benötigt: Pillow, fontTools (werden von `./kumi setup` installiert).
Schriften liegen in tools/fonts/ (Inter: SIL OFL 1.1, Material Symbols: Apache 2.0).
"""
import os
import sys
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONTDIR = os.path.join(ROOT, "tools", "fonts")
OUT = os.path.join(ROOT, "firmware", "src", "gfx", "fonts_data.h")

INTER = os.path.join(FONTDIR, "Inter-Variable.ttf")
ICONS = os.path.join(FONTDIR, "MaterialSymbolsRounded.ttf")
ICON_CODEPOINTS = os.path.join(FONTDIR, "MaterialSymbolsRounded.codepoints")

LATIN = list(range(0x20, 0x7F)) + list(range(0xA0, 0x100)) + [
    0x20AC, 0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E,
    0x2022, 0x2026, 0x2190, 0x2191, 0x2192, 0x2193, 0x2212, 0x00B7, 0x2122,
    0x2713, 0x2715, 0x2605, 0x2665, 0x221E, 0x2248, 0x2260, 0x2264, 0x2265,
    0x0152, 0x0153, 0x0160, 0x0161, 0x017D, 0x017E, 0x0178, 0x0131, 0x2030,
]
DIGITS = [ord(c) for c in "0123456789:.,-+%° /"] + [0x2212, 0x2013]

# (C-Name, Schrift, Pixelgröße, Achsen, Zeichensatz)
FONTS = [
    ("font_cap",    INTER, 13, {"Weight": 550}, LATIN),
    ("font_body",   INTER, 16, {"Weight": 420}, LATIN),
    ("font_bodyb",  INTER, 16, {"Weight": 620}, LATIN),
    ("font_title",  INTER, 20, {"Weight": 640}, LATIN),
    ("font_h1",     INTER, 28, {"Weight": 700}, LATIN),
    ("font_big",    INTER, 40, {"Weight": 640}, LATIN),
    ("font_num",    INTER, 72, {"Weight": 600}, DIGITS),
    ("font_huge",   INTER, 112, {"Weight": 500}, DIGITS),
]

# Icons (Material Symbols Rounded). Namen = offizielle Material-Namen.
ICON_NAMES = """
settings wifi wifi_off light_mode dark_mode widgets info system_update restart_alt
volume_up volume_off check close chevron_left chevron_right add remove refresh
play_arrow pause timer palette schedule calendar_month cloud thermostat mood lock
qr_code_2 language power_settings_new home tune notifications mic delete edit
download upload link error warning hourglass_empty stop skip_next skip_previous
expand_more expand_less more_horiz sync bolt water_drop coffee self_improvement
directions_walk task_alt newspaper music_note celebration sunny bedtime
partly_cloudy_day rainy ac_unit thunderstorm foggy brightness_6 alarm favorite
star lightbulb code terminal apps swipe touch_app sentiment_satisfied
sentiment_very_satisfied restaurant fitness_center book school work savings
trending_up trending_down public location_on toys casino router memory
battery_full keyboard_arrow_up keyboard_arrow_down arrow_back done_all
format_list_bulleted update help visibility key person grade psychology eco pets
rocket_launch sports_esports headphones podcasts radio air umbrella snowing
clear_night partly_cloudy_night filter_drama humidity_percentage brightness_low
brightness_high timer_off check_circle cancel radio_button_unchecked
queue_music library_music devices replay login smartphone
""".split()

ICON_FONTS = [
    ("icons_24", 24, {"Fill": 0, "Weight": 450, "Optical Size": 24, "Grade": 0}),
    ("icons_32", 32, {"Fill": 1, "Weight": 500, "Optical Size": 32, "Grade": 0}),
    ("icons_64", 64, {"Fill": 1, "Weight": 500, "Optical Size": 48, "Grade": 0}),
]


def load_font(path, size, axes):
    f = ImageFont.truetype(path, size)
    try:
        info = f.get_variation_axes()
        vals = []
        for a in info:
            name = a["name"].decode() if isinstance(a["name"], bytes) else a["name"]
            if name == "Optical size" or name == "Optical Size":
                v = axes.get("Optical Size", min(max(size, a["minimum"]), a["maximum"]))
            else:
                v = axes.get(name, a["default"])
            vals.append(max(a["minimum"], min(a["maximum"], v)))
        f.set_variation_by_axes(vals)
    except OSError:
        pass
    return f


def cmap_of(path):
    t = TTFont(path, lazy=True)
    return set(t.getBestCmap().keys())


def render_glyph(font, cp):
    ch = chr(cp)
    l, t, r, b = font.getbbox(ch, anchor="ls")
    adv = int(round(font.getlength(ch)))
    w, h = max(0, r - l), max(0, b - t)
    if w == 0 or h == 0:
        return dict(w=0, h=0, x=0, y=0, adv=adv, data=b"")
    img = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(img)
    d.text((-l, -t), ch, font=font, fill=255, anchor="ls")
    # Auf die tatsächlich gezeichneten Pixel zuschneiden: getbbox() meldet bei variablen
    # (Icon-)Schriften oft eine zu große Box -> Icons säßen sonst sichtbar zu hoch
    ink = img.point(lambda v: 255 if v >= 9 else 0).getbbox()
    if not ink:
        return dict(w=0, h=0, x=0, y=0, adv=adv, data=b"")
    img = img.crop(ink)
    l, t = l + ink[0], t + ink[1]
    w, h = img.size
    px = img.load()
    nibbles = []
    for yy in range(h):
        for xx in range(w):
            nibbles.append((px[xx, yy] + 8) // 17)  # 0..15
    if len(nibbles) % 2:
        nibbles.append(0)
    data = bytes((nibbles[i] << 4) | nibbles[i + 1] for i in range(0, len(nibbles), 2))
    return dict(w=w, h=h, x=l, y=t, adv=adv, data=data)


def emit_font(out, name, path, size, axes, cps):
    font = load_font(path, size, axes)
    avail = cmap_of(path)
    cps = sorted(set(c for c in cps if c in avail))
    glyphs, blob = [], bytearray()
    for cp in cps:
        g = render_glyph(font, cp)
        g["off"] = len(blob)
        blob += g["data"]
        glyphs.append((cp, g))
    asc, desc = font.getmetrics()
    out.append(f"// {name}: {os.path.basename(path)} {size}px {axes} – {len(cps)} Glyphen, {len(blob)} Bytes")
    out.append(f"static const uint8_t {name}_bmp[] = {{")
    for i in range(0, len(blob), 24):
        out.append("  " + ",".join(f"0x{b:02x}" for b in blob[i:i + 24]) + ",")
    out.append("};")
    out.append(f"static const uint32_t {name}_cp[] = {{")
    for i in range(0, len(glyphs), 12):
        out.append("  " + ",".join(f"0x{cp:x}" for cp, _ in glyphs[i:i + 12]) + ",")
    out.append("};")
    out.append(f"static const KGlyph {name}_gl[] = {{")
    for cp, g in glyphs:
        out.append(f"  {{{g['off']},{g['w']},{g['h']},{g['x']},{g['y']},{g['adv']}}},")
    out.append("};")
    out.append(f"const KFont {name} = {{ {name}_bmp, {name}_gl, {name}_cp, {len(glyphs)}, {size}, {asc + desc}, {asc}, {desc} }};")
    out.append("")
    return len(blob)


def main():
    out = [
        "// AUTOMATISCH ERZEUGT von tools/fontgen.py – nicht von Hand bearbeiten.",
        "// Inter (c) The Inter Project Authors, SIL Open Font License 1.1",
        "// Material Symbols (c) Google, Apache License 2.0",
        "#pragma once",
        '#include "font.h"',
        "",
    ]
    total = 0
    for name, path, size, axes, cps in FONTS:
        total += emit_font(out, name, path, size, axes, cps)

    cpmap = {}
    with open(ICON_CODEPOINTS) as f:
        for line in f:
            parts = line.split()
            if len(parts) == 2:
                cpmap[parts[0]] = int(parts[1], 16)
    missing = [n for n in ICON_NAMES if n not in cpmap]
    if missing:
        print("WARNUNG: Icons nicht gefunden:", missing, file=sys.stderr)
    names = [n for n in ICON_NAMES if n in cpmap]
    icon_cps = [cpmap[n] for n in names]
    for name, size, axes in ICON_FONTS:
        total += emit_font(out, name, ICONS, size, axes, icon_cps)

    out.append("// Icon-Namen (für Widgets: \"icon\": \"water_drop\")")
    out.append("static const KIconName kIconNames[] = {")
    for n in sorted(names):
        out.append(f'  {{"{n}", 0x{cpmap[n]:x}}},')
    out.append("};")
    out.append(f"static const int kIconNameCount = {len(names)};")
    icons_h = ["// AUTOMATISCH ERZEUGT von tools/fontgen.py", "#pragma once", ""]
    for n in names:
        icons_h.append(f"#define ICON_{n.upper()} 0x{cpmap[n]:x}")
    with open(os.path.join(os.path.dirname(OUT), "icons.h"), "w") as f:
        f.write("\n".join(icons_h) + "\n")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w") as f:
        f.write("\n".join(out) + "\n")
    print(f"OK: {OUT} ({total/1024:.0f} KiB Glyphdaten, {len(names)} Icons)")


if __name__ == "__main__":
    main()
