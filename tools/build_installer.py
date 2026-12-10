#!/usr/bin/env python3
"""
Baut den portablen KumiOS-Installer: EINE HTML-Datei mit Firmware, Flash-Werkzeug
(esptool-js) und allen Widgets aus widgets/. Läuft in Chrome/Edge auf jedem Betriebssystem.

    ./kumi installer        ->  firmware/dist/KumiOS-Installer.html
"""
import base64
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMPLATE = os.path.join(ROOT, "tools", "installer_vorlage.html.in")
BUNDLE = os.path.join(ROOT, "tools", "vendor", "esptool-js", "bundle.js")
FULL_BIN = os.path.join(ROOT, "firmware", "dist", "kumios-full.bin")
OUT = os.path.join(ROOT, "firmware", "dist", "KumiOS-Installer.html")
PRESELECT = {"kumios.arbeitszeit"}


def version():
    cfg = open(os.path.join(ROOT, "firmware", "src", "config.h"), encoding="utf-8").read()
    m = re.search(r'KUMIOS_VERSION\s+"([^"]+)"', cfg)
    return m.group(1) if m else "?"


def esptool_bundle():
    js = open(BUNDLE, encoding="utf-8").read()
    m = re.search(r"export\{([^}]*)\}\s*;?\s*$", js.strip())
    if not m:
        sys.exit("esptool-js: Export-Anweisung nicht gefunden")
    pairs = []
    for part in m.group(1).split(","):
        local, _, name = part.strip().partition(" as ")
        pairs.append(f"{(name or local).strip()}:{local.strip()}")
    js = js.strip()[: m.start()] + "window.esptool={" + ",".join(pairs) + "};"
    return js.replace("</script", "<\\/script")


def widgets():
    out = []
    for base, own in ((os.path.join(ROOT, "widgets", "examples"), False), (os.path.join(ROOT, "widgets"), True)):
        if not os.path.isdir(base):
            continue
        for d in sorted(os.listdir(base)):
            folder = os.path.join(base, d)
            mf = os.path.join(folder, "widget.json")
            if not os.path.isfile(mf):
                continue
            files = {}
            for fn in ("widget.json", "main.lua", "README.md", "LICENSE.txt"):
                p = os.path.join(folder, fn)
                if os.path.isfile(p):
                    files[fn] = open(p, encoding="utf-8").read()
            wid = json.loads(files["widget.json"]).get("id", "")
            out.append({"files": files, "own": own, "preselect": wid in PRESELECT})
    return out


def main():
    if not os.path.isfile(FULL_BIN):
        sys.exit("Firmware fehlt – zuerst './kumi build'")
    html = open(TEMPLATE, encoding="utf-8").read()
    fw = base64.b64encode(open(FULL_BIN, "rb").read()).decode()
    ws = widgets()
    html = html.replace("/*__ESPTOOL__*/", esptool_bundle())
    html = html.replace("/*__WIDGETS__*/[]", json.dumps(ws, ensure_ascii=False).replace("</", "<\\/"))
    html = html.replace("__VERSION__", version())
    html = html.replace("__FIRMWARE_B64__", fw)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(html)
    print(f"OK: {os.path.relpath(OUT, ROOT)} ({len(html) / 1e6:.1f} MB, {len(ws)} Widgets)")


if __name__ == "__main__":
    main()
