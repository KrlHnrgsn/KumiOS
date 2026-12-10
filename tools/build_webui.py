"""
Packt firmware/web/index.html (+ Beispiel-Widgets aus widgets/examples) gzip-komprimiert
in firmware/src/generated/webui.h. Läuft automatisch vor jedem PlatformIO-Build.
"""
import gzip, json, os, sys

try:
    Import("env")  # PlatformIO
    FW = env.subst("$PROJECT_DIR")
except NameError:
    FW = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "firmware")

ROOT = os.path.dirname(FW)
SRC = os.path.join(FW, "web", "index.html")
OUT = os.path.join(FW, "src", "generated", "webui.h")
EX = os.path.join(ROOT, "widgets", "examples")


def examples():
    out = []
    if not os.path.isdir(EX):
        return out
    for name in sorted(os.listdir(EX)):
        d = os.path.join(EX, name)
        mf = os.path.join(d, "widget.json")
        if not os.path.isfile(mf):
            continue
        files = {}
        for fn in ("widget.json", "main.lua", "README.md"):
            p = os.path.join(d, fn)
            if os.path.isfile(p):
                with open(p, encoding="utf-8") as f:
                    files[fn] = f.read()
        out.append({"folder": name, "files": files})
    return out


def emit(lines, name, data):
    lines.append(f"static const uint8_t {name}[{len(data)}] = {{")
    for i in range(0, len(data), 32):
        lines.append("  " + ",".join(str(b) for b in data[i:i + 32]) + ",")
    lines.append("};")


def build():
    with open(SRC, encoding="utf-8") as f:
        html = f.read()
    html = html.replace("/*__EXAMPLES__*/[]", json.dumps(examples(), ensure_ascii=False))
    data = gzip.compress(html.encode("utf-8"), 9, mtime=0)
    # Arbeitszeit-Ansicht (Ziel der QR-Codes des Arbeitszeit-Widgets), eigene kleine Seite
    with open(os.path.join(FW, "web", "zeit.html"), encoding="utf-8") as f:
        zeit = gzip.compress(f.read().encode("utf-8"), 9, mtime=0)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    lines = ["// AUTOMATISCH ERZEUGT von tools/build_webui.py", "#pragma once", "#include <stdint.h>"]
    emit(lines, "kWebUi", data)
    emit(lines, "kZeitUi", zeit)
    new = "\n".join(lines) + "\n"
    old = open(OUT).read() if os.path.exists(OUT) else ""
    if new != old:
        with open(OUT, "w") as f:
            f.write(new)
    print(f"[webui] {len(html)} -> {len(data)} Bytes (gzip), Arbeitszeit-Ansicht {len(zeit)} Bytes")


build()
