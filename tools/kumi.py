#!/usr/bin/env python3
"""
kumi – Werkzeug für KumiOS (macOS/Linux)

  ./kumi flash              KumiOS per USB aufspielen (Daten bleiben erhalten)
  ./kumi flash --clean      vorher alles löschen (saubere Neuinstallation)
  ./kumi flash --widgets ask|all|a,b   Widgets gleich mitinstallieren (über USB)
  ./kumi flash --wifi NAME --wifi-pass PW   WLAN gleich mit einrichten
  ./kumi build              Firmware aus dem Quellcode bauen (+ portabler Installer)
  ./kumi installer          portablen Installer erzeugen: firmware/dist/KumiOS-Installer.html
  ./kumi monitor            serielle Ausgabe des Geräts anzeigen
  ./kumi backup [datei]     aktuelle Firmware des Geräts sichern (16 MB)
  ./kumi restore <datei>    gesicherte Firmware zurückspielen (z. B. Original-Kumiki)
  ./kumi ota [--host H]     Firmware-Update über WLAN
  ./kumi screenshot [datei] Bildschirmfoto vom Gerät (PNG)
  ./kumi widget new <name>  neues Widget anlegen
  ./kumi widget test <ordner>     Widget auf dem Mac prüfen
  ./kumi widget pack <ordner>     Widget als ZIP verpacken
  ./kumi widget install <ordner|zip> [--host H]   Widget über WLAN installieren (--usb: über USB)
  ./kumi widget log <id> [--host H]                Protokoll eines Widgets live verfolgen
  ./kumi doctor             Umgebung und angeschlossene Geräte prüfen
"""
import argparse
import datetime
import glob
import io
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW = os.path.join(ROOT, "firmware")
DIST = os.path.join(FW, "dist")
FULL_BIN = os.path.join(DIST, "kumios-full.bin")
APP_BIN = os.path.join(DIST, "kumios-update.bin")
PARTS = os.path.join(DIST, "parts")
BACKUPS = os.path.join(ROOT, "backups")
PY = sys.executable
PIO = os.path.join(os.path.dirname(PY), "pio")
ESPRESSIF_VID = 0x303A
DEFAULT_HOST = os.environ.get("KUMIOS_HOST", "kumios.local")

# ---------------------------------------------------------------- Ausgabe
C = sys.stdout.isatty()
def col(code, t): return f"\033[{code}m{t}\033[0m" if C else t
def info(t): print(col("1;36", "›") + " " + t)
def ok(t): print(col("1;32", "✓") + " " + t)
def warn(t): print(col("1;33", "!") + " " + t)
def die(t, code=1):
    print(col("1;31", "✗") + " " + t)
    sys.exit(code)
def banner(t):
    line = "─" * (len(t) + 4)
    print(col("1;35", f"\n╭{line}╮\n│  {t}  │\n╰{line}╯"))
def ask(q, default=True):
    if not sys.stdin.isatty():
        return default
    s = input(f"{q} [{'J/n' if default else 'j/N'}] ").strip().lower()
    return default if not s else s in ("j", "ja", "y", "yes")
def run(cmd, **kw):
    return subprocess.run(cmd, **kw)


# ---------------------------------------------------------------- Gerät finden
def find_port(explicit=None):
    if explicit:
        return explicit
    try:
        from serial.tools import list_ports
    except ImportError:
        die("pyserial fehlt – bitte './kumi setup' ausführen.")
    ports = list(list_ports.comports())
    esp = [p for p in ports if p.vid == ESPRESSIF_VID]
    if not esp:
        esp = [p for p in ports if re.search(r"usbmodem|usbserial|wchusbserial|SLAB", p.device)]
    if not esp:
        print()
        warn("Kein Gerät gefunden. So klappt es:")
        print("   1. Gerät mit einem USB-C-DATENkabel anschließen (reine Ladekabel funktionieren nicht).")
        print("   2. Falls es trotzdem nicht erscheint: BOOT-Taste gedrückt halten, RESET kurz drücken,")
        print("      BOOT loslassen – das Gerät ist dann im Download-Modus.")
        print("   3. Dann erneut './kumi flash' ausführen.")
        sys.exit(1)
    # cu.* bevorzugen (macOS)
    esp.sort(key=lambda p: (not p.device.startswith("/dev/cu."), p.device))
    if len(esp) > 1 and sys.stdin.isatty():
        print("Mehrere Geräte gefunden:")
        for i, p in enumerate(esp, 1):
            print(f"  {i}) {p.device}  {p.description}")
        sel = input("Welches? [1] ").strip() or "1"
        return esp[int(sel) - 1].device
    return esp[0].device


def esptool(args, port, check=True):
    cmd = [PY, "-m", "esptool", "--chip", "esp32s3", "--port", port, "--baud", "921600"] + args
    r = run(cmd)
    if check and r.returncode != 0:
        die("esptool meldet einen Fehler (siehe oben). Tipp: Gerät in den Download-Modus versetzen "
            "(BOOT halten, RESET drücken, BOOT loslassen) und erneut versuchen.")
    return r.returncode == 0


# ---------------------------------------------------------------- Bauen
def build(quiet=False):
    if not os.path.exists(PIO):
        die("PlatformIO fehlt – bitte './kumi setup' ausführen.")
    info("Baue KumiOS (beim ersten Mal werden Werkzeuge geladen – das dauert einige Minuten) …")
    r = run([PIO, "run", "-d", FW] + (["-s"] if quiet else []))
    if r.returncode != 0:
        die("Build fehlgeschlagen.")
    out = os.path.join(FW, ".pio", "build", "kumios")
    os.makedirs(DIST, exist_ok=True)
    import shutil
    shutil.copyfile(os.path.join(out, "firmware.factory.bin"), FULL_BIN)
    shutil.copyfile(os.path.join(out, "firmware.bin"), APP_BIN)
    # Einzelteile für Updates, die Einstellungen (NVS) und Widgets erhalten
    os.makedirs(PARTS, exist_ok=True)
    shutil.copyfile(os.path.join(out, "bootloader.bin"), os.path.join(PARTS, "bootloader.bin"))
    shutil.copyfile(os.path.join(out, "partitions.bin"), os.path.join(PARTS, "partitions.bin"))
    boot_app0 = glob.glob(os.path.expanduser("~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"))
    if boot_app0:
        shutil.copyfile(boot_app0[0], os.path.join(PARTS, "boot_app0.bin"))
    ok(f"Firmware gebaut: {os.path.relpath(FULL_BIN, ROOT)} ({os.path.getsize(FULL_BIN) // 1024} KB)")
    make_installer()


def make_installer():
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import build_installer
    build_installer.main()
    ok("Portabler Installer: firmware/dist/KumiOS-Installer.html (in Chrome/Edge öffnen – läuft auf jedem Rechner)")


def cmd_installer(a):
    ensure_binary(a.build)
    if not a.build:
        make_installer()


def ensure_binary(force_build):
    src_newer = False
    if os.path.exists(FULL_BIN):
        t = os.path.getmtime(FULL_BIN)
        for pat in ("src/**/*", "web/*", "lib/**/*", "platformio.ini", "partitions.csv"):
            for f in glob.glob(os.path.join(FW, pat), recursive=True):
                if os.path.isfile(f) and os.path.getmtime(f) > t + 1:
                    src_newer = True
                    break
    if force_build or not os.path.exists(FULL_BIN) or (src_newer and os.path.exists(PIO)):
        if src_newer:
            info("Quellcode ist neuer als die fertige Firmware – baue neu.")
        build()


# ---------------------------------------------------------------- Befehle
def cmd_flash(a):
    banner("KumiOS auf das Gerät spielen")
    ensure_binary(a.build)
    port = find_port(a.port)
    ok(f"Gerät gefunden: {port}")
    first = not glob.glob(os.path.join(BACKUPS, "*.bin"))
    if first and not a.no_backup:
        print()
        info("Erstinstallation erkannt. Vor dem Überschreiben kann die aktuelle Firmware")
        info("(z. B. das Original-Kumiki-System) gesichert werden – so kommst du jederzeit zurück.")
        if ask("Sicherung jetzt anlegen? (dauert ca. 2–4 Minuten)", True):
            cmd_backup(argparse.Namespace(file=None, port=port))
    clean = a.clean
    if first and not clean and sys.stdin.isatty():
        clean = ask("Gerät vor der Installation komplett löschen? (empfohlen bei Erstinstallation)", True)
    if clean:
        info("Lösche den Flash-Speicher …")
        esptool(["erase-flash"], port)
    info("Schreibe KumiOS …")
    parts = [os.path.join(PARTS, n) for n in ("bootloader.bin", "partitions.bin", "boot_app0.bin")]
    if clean or not all(os.path.isfile(p) for p in parts):
        # komplettes Abbild ab 0x0 (überschreibt auch die Einstellungen)
        esptool(["write-flash", "--flash-mode", "keep", "--flash-freq", "keep", "--flash-size", "keep",
                 "0x0", FULL_BIN], port)
    else:
        # Update: Einstellungen (NVS bei 0x9000) und Widgets (LittleFS) bleiben erhalten
        esptool(["write-flash", "--flash-mode", "keep", "--flash-freq", "keep", "--flash-size", "keep",
                 "0x0", parts[0], "0x8000", parts[1], "0xe000", parts[2], "0x10000", APP_BIN], port)
    folders = choose_widgets(a.widgets) if a.widgets is not None or sys.stdin.isatty() else []
    wifi = None
    if a.wifi:
        wifi = {"ssid": a.wifi, "pass": a.wifi_pass or ""}
    install_widgets_usb(port, folders, wifi)
    print()
    ok(col("1;32", "Fertig! KumiOS ist installiert."))
    print()
    print(col("1", "  Wichtig: Ziehe jetzt das USB-Kabel kurz ab und stecke es wieder ein."))
    print("  (Der Display-Controller braucht einen echten Neustart, sonst bleibt der Bildschirm schwarz.)")
    print()
    print("  Danach zeigt das Display einen QR-Code: Handy damit verbinden, WLAN wählen – fertig.")
    print("  Die Geräteseite findest du anschließend unter " + col("1;36", "http://kumios.local"))


def cmd_build(a):
    build()
    ok(f"Für WLAN-Updates: {os.path.relpath(APP_BIN, ROOT)}")


def cmd_monitor(a):
    port = find_port(a.port)
    info(f"Serielle Ausgabe von {port} (Beenden mit Strg+C)")
    try:
        import serial
    except ImportError:
        die("pyserial fehlt – './kumi setup'")
    with serial.Serial(port, 115200, timeout=0.2) as s:
        try:
            while True:
                d = s.read(512)
                if d:
                    sys.stdout.write(d.decode("utf-8", "replace"))
                    sys.stdout.flush()
        except KeyboardInterrupt:
            print()


def cmd_backup(a):
    port = a.port if getattr(a, "port", None) and a.port.startswith("/dev/") else find_port(getattr(a, "port", None))
    os.makedirs(BACKUPS, exist_ok=True)
    out = a.file or os.path.join(BACKUPS, "geraet-" + datetime.datetime.now().strftime("%Y%m%d-%H%M%S") + ".bin")
    info(f"Sichere 16 MB Flash nach {os.path.relpath(out, ROOT)} (in Blöcken, das ist zuverlässiger über USB) …")
    tmp = out + ".part"
    chunk = 0x40000
    with open(tmp, "wb") as f:
        for i in range(64):
            part = tmp + f".{i:02d}"
            for attempt in range(3):
                r = run([PY, "-m", "esptool", "--chip", "esp32s3", "--port", port, "--baud", "921600",
                         "--after", "no-reset" if i < 63 else "hard-reset",
                         "read-flash", hex(i * chunk), hex(chunk), part], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
                if r.returncode == 0 and os.path.getsize(part) == chunk:
                    break
                time.sleep(1)
            else:
                os.remove(tmp)
                die(f"Lesen von Block {i} fehlgeschlagen: {r.stderr.decode(errors='replace')[-300:]}")
            with open(part, "rb") as p:
                f.write(p.read())
            os.remove(part)
            print(f"\r  {(i + 1) * 100 // 64:3d} %", end="", flush=True)
    print()
    os.replace(tmp, out)
    import hashlib
    h = hashlib.sha256(open(out, "rb").read()).hexdigest()
    ok(f"Sicherung fertig: {os.path.relpath(out, ROOT)}  (sha256 {h[:16]}…)")
    return out


def cmd_restore(a):
    if not os.path.isfile(a.file):
        die(f"Datei nicht gefunden: {a.file}")
    port = find_port(a.port)
    warn("Das überschreibt KumiOS mit der gesicherten Firmware.")
    if not ask("Fortfahren?", False):
        return
    esptool(["write-flash", "--flash-mode", "keep", "--flash-freq", "keep", "--flash-size", "keep", "0x0", a.file], port)
    ok("Zurückgespielt. Bitte USB kurz abziehen und wieder einstecken.")


def http(host, path, data=None, method=None, headers=None, timeout=20):
    url = f"http://{host}{path}"
    h = {"X-Kumi-Action": "1"}
    h.update(headers or {})
    req = urllib.request.Request(url, data=data, method=method or ("POST" if data is not None else "GET"), headers=h)
    pw = os.environ.get("KUMIOS_PASSWORD")
    if pw:
        import base64
        req.add_header("Authorization", "Basic " + base64.b64encode(f"kumi:{pw}".encode()).decode())
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.read()
    except urllib.error.HTTPError as e:
        body = e.read()
        try:
            msg = json.loads(body).get("error", body.decode())
        except Exception:
            msg = body.decode(errors="replace")
        die(f"Gerät meldet: {msg}")
    except (urllib.error.URLError, OSError) as e:
        die(f"Gerät unter {host} nicht erreichbar ({e}). Tipp: --host <IP-Adresse> angeben "
            f"(steht in den Einstellungen → WLAN auf dem Display).")


def multipart(field, filename, data, ctype="application/octet-stream"):
    b = "----kumios" + str(int(time.time() * 1000))
    body = (f"--{b}\r\nContent-Disposition: form-data; name=\"{field}\"; filename=\"{filename}\"\r\n"
            f"Content-Type: {ctype}\r\n\r\n").encode() + data + f"\r\n--{b}--\r\n".encode()
    return body, {"Content-Type": f"multipart/form-data; boundary={b}"}


def cmd_ota(a):
    ensure_binary(a.build)
    data = open(APP_BIN, "rb").read()
    info(f"Sende {len(data) // 1024} KB an {a.host} …")
    body, h = multipart("firmware", "firmware.bin", data)
    http(a.host, "/api/ota", body, headers=h, timeout=180)
    ok("Update installiert – das Gerät startet neu.")


def cmd_screenshot(a):
    data = http(a.host, "/api/screenshot")
    out = a.file or f"kumios-{datetime.datetime.now().strftime('%H%M%S')}.png"
    try:
        from PIL import Image
        Image.open(io.BytesIO(data)).save(out)
    except ImportError:
        out = out.rsplit(".", 1)[0] + ".bmp"
        open(out, "wb").write(data)
    ok(f"Gespeichert: {out}")


# ---------------------------------------------------------------- Widgets über USB
def usb_session(port, timeout=20):
    """Wartet, bis KumiOS auf dem Port antwortet (nach dem Flashen/Neustart)."""
    import serial
    t = time.time()
    while time.time() - t < timeout:
        try:
            s = serial.Serial(port, 115200, timeout=0.5)
            s.reset_input_buffer()
            s.write(b"KUMI PING\n")
            t2 = time.time()
            while time.time() - t2 < 1.5:
                line = s.readline()
                if line.startswith(b"KUMI OK"):
                    return s
            s.close()
        except Exception:
            pass
        time.sleep(0.7)
    return None


def usb_command(s, line, timeout=15):
    s.reset_input_buffer()
    data = (line + "\n").encode()
    # in Blöcken senden, damit der Empfangspuffer des Geräts nicht überläuft
    for i in range(0, len(data), 2048):
        s.write(data[i:i + 2048])
        s.flush()
        time.sleep(0.01)
    t = time.time()
    while time.time() - t < timeout:
        r = s.readline().decode("utf-8", "replace").strip()
        if r.startswith("KUMI OK") or r.startswith("KUMI ERR"):
            return r[5:]
    return "ERR keine Antwort"


def usb_install(s, files):
    import base64
    payload = base64.b64encode(json.dumps({"files": files, "enable": True}).encode()).decode()
    return usb_command(s, "KUMI INSTALL " + payload, timeout=30)


def all_widget_folders():
    out = []
    for base in (os.path.join(ROOT, "widgets", "examples"), os.path.join(ROOT, "widgets")):
        if not os.path.isdir(base):
            continue
        for d in sorted(os.listdir(base)):
            f = os.path.join(base, d)
            if os.path.isfile(os.path.join(f, "widget.json")):
                out.append(f)
    return out


def choose_widgets(spec):
    folders = all_widget_folders()
    names = []
    for f in folders:
        try:
            m = json.load(open(os.path.join(f, "widget.json"), encoding="utf-8"))
            names.append((f, m.get("name", os.path.basename(f)), m.get("id", "")))
        except Exception:
            pass
    if spec and spec != "ask":
        want = [x.strip() for x in spec.split(",") if x.strip()]
        if want == ["all"]:
            return [n[0] for n in names]
        return [n[0] for n in names if os.path.basename(n[0]) in want or n[2] in want]
    if not sys.stdin.isatty():
        return []
    print("\nWelche Widgets sollen mit aufs Gerät? (Nummern mit Komma, 'a' = alle, Enter = keine)")
    for i, (f, name, wid) in enumerate(names, 1):
        own = "" if "/examples/" in f else col("1;35", "  (eigenes)")
        print(f"  {i:2d}) {name:<16} {col('2', wid)}{own}")
    sel = input("Auswahl: ").strip().lower()
    if not sel:
        return []
    if sel in ("a", "alle", "all"):
        return [n[0] for n in names]
    out = []
    for part in sel.replace(" ", "").split(","):
        if part.isdigit() and 1 <= int(part) <= len(names):
            out.append(names[int(part) - 1][0])
    return out


def install_widgets_usb(port, folders, wifi=None):
    if not folders and not wifi:
        return
    info("Warte, bis KumiOS startet …")
    s = usb_session(port, timeout=30)
    if not s:
        warn("KumiOS antwortet nicht über USB – Widgets bitte später im Browser installieren.")
        return
    if wifi:
        import base64
        r = usb_command(s, "KUMI WIFI " + base64.b64encode(json.dumps(wifi).encode()).decode())
        (ok if r.startswith("OK") else warn)("WLAN: " + r)
    for f in folders:
        r = usb_install(s, widget_files(f))
        (ok if r.startswith("OK") else warn)(f"Widget {os.path.basename(f)}: {r}")
    s.close()


# ---------------------------------------------------------------- Widgets
def widget_files(folder):
    files = {}
    for fn in ("widget.json", "main.lua", "README.md", "LICENSE.txt"):
        p = os.path.join(folder, fn)
        if os.path.isfile(p):
            files[fn] = open(p, encoding="utf-8").read()
    if "widget.json" not in files:
        die(f"{folder}: widget.json fehlt")
    return files


def cmd_widget_new(a):
    slug = re.sub(r"[^a-z0-9-]+", "-", a.name.lower()).strip("-") or "mein-widget"
    folder = os.path.join(ROOT, "widgets", slug)
    if os.path.exists(folder):
        die(f"{os.path.relpath(folder, ROOT)} existiert bereits")
    os.makedirs(folder)
    manifest = {
        "schema": 2, "id": f"meine.{slug}"[:40], "name": a.name[:32], "version": "1.0.0",
        "theme": "system", "icon": "star", "subtitle": "Mein eigenes Widget",
        "entry": "main.lua", "display": {"source": "script"},
        "buttons": [{"label": "Los"}],
        "settings": [{"key": "name", "label": "Dein Name", "type": "text", "default": "Welt"}],
    }
    with open(os.path.join(folder, "widget.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
    with open(os.path.join(folder, "main.lua"), "w", encoding="utf-8") as f:
        f.write('''-- ''' + a.name + ''' – dein eigenes KumiOS-Widget
-- Doku: docs/WIDGETS.md   ·   Testen: ./kumi widget test ''' + os.path.relpath(folder, ROOT) + '''
-- Aufs Gerät: ./kumi widget install ''' + os.path.relpath(folder, ROOT) + '''

local klicks = 0

function on_start()
  kumiki.redraw()
end

function on_button(i)
  klicks = klicks + 1
  if klicks % 5 == 0 then kumiki.mood("froh", 3) end
  kumiki.redraw()
end

function on_draw()
  local w, h = ui.width(), ui.height()
  ui.circle(w / 2, h / 2 - 30, 70, "surface")
  ui.icon("star", w / 2, h / 2 - 30, 64, "accent")
  ui.text(w / 2, h / 2 + 60, "Hallo " .. (kumiki.get("name") or "Welt") .. "!", "l", "text", "center")
  ui.text(w / 2, h / 2 + 98, klicks .. " Klicks", "s", "muted", "center")
end
''')
    ok(f"Angelegt: {os.path.relpath(folder, ROOT)}/ (widget.json, main.lua)")
    print(f"  Testen:       ./kumi widget test {os.path.relpath(folder, ROOT)}")
    print(f"  Installieren: ./kumi widget install {os.path.relpath(folder, ROOT)}")


def cmd_widget_test(a):
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import widget_check
    sys.exit(widget_check.main(a.folders))


def make_zip(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for name, content in files.items():
            if name == "widget.json":
                content = json.dumps(json.loads(content), ensure_ascii=False, separators=(",", ":"))
            z.writestr(name, content)
    return buf.getvalue()


def cmd_widget_pack(a):
    files = widget_files(a.folder)
    m = json.loads(files["widget.json"])
    out = a.output or f"{m['id']}.zip"
    open(out, "wb").write(make_zip(files))
    ok(f"Verpackt: {out}")


def cmd_widget_install(a):
    if a.usb:
        if a.path.endswith(".zip"):
            z = zipfile.ZipFile(a.path)
            files = {n.split("/")[-1]: z.read(n).decode("utf-8") for n in z.namelist()
                     if n.split("/")[-1] in ("widget.json", "main.lua", "README.md", "LICENSE.txt")}
        else:
            files = widget_files(a.path)
        s = usb_session(find_port(a.port))
        if not s:
            die("KumiOS antwortet nicht über USB.")
        r = usb_install(s, files)
        (ok if r.startswith("OK") else die)("USB: " + r)
        return
    if a.path.endswith(".zip"):
        body, h = multipart("file", os.path.basename(a.path), open(a.path, "rb").read(), "application/zip")
        r = json.loads(http(a.host, "/api/widgets/install", body, headers=h))
    else:
        # als ZIP hochladen wie die Weboberfläche (der JSON-Weg landet bei Routen mit Upload-Handler
        # im Upload-Zweig und scheiterte mit "Datei zu groß")
        files = widget_files(a.path)
        m = json.loads(files["widget.json"])
        body, h = multipart("file", f"{m['id']}.zip", make_zip(files), "application/zip")
        r = json.loads(http(a.host, "/api/widgets/install", body, headers=h))
    ok(f"Installiert: {r['id']}")
    if r.get("needsGrant"):
        warn("Das Widget braucht eine Freigabe (Internet/Mikrofon/Lautsprecher).")
        if ask("Jetzt freigeben und aktivieren?", True):
            http(a.host, "/api/widgets/enable", json.dumps({"id": r["id"], "enabled": True, "grant": True}).encode(),
                 headers={"Content-Type": "application/json"})
            ok("Freigegeben")
    http(a.host, "/api/widgets/open", json.dumps({"id": r["id"]}).encode(), headers={"Content-Type": "application/json"})
    info("Auf dem Display geöffnet. Protokoll: ./kumi widget log " + r["id"])


def cmd_widget_log(a):
    seen = 0
    info(f"Protokoll von {a.id} (Strg+C beendet)")
    try:
        while True:
            w = json.loads(http(a.host, f"/api/widgets/get?id={urllib.request.quote(a.id)}"))
            log = w.get("log", [])
            if len(log) < seen:
                seen = 0
            for line in log[seen:]:
                print(col("31", line) if "FEHLER" in line else line)
            seen = len(log)
            time.sleep(1.5)
    except KeyboardInterrupt:
        print()


def cmd_doctor(a):
    banner("KumiOS – Systemcheck")
    ok(f"Python {sys.version.split()[0]} ({PY})")
    for mod, name in (("esptool", "esptool"), ("serial", "pyserial"), ("PIL", "Pillow"), ("lupa", "lupa")):
        try:
            __import__(mod)
            ok(name)
        except ImportError:
            warn(f"{name} fehlt (./kumi setup)")
    (ok if os.path.exists(PIO) else warn)("PlatformIO " + ("vorhanden" if os.path.exists(PIO) else "fehlt – nur für './kumi build' nötig"))
    (ok if os.path.exists(FULL_BIN) else warn)("Fertige Firmware " + ("vorhanden" if os.path.exists(FULL_BIN) else "fehlt – './kumi build'"))
    try:
        from serial.tools import list_ports
        ports = [p for p in list_ports.comports() if p.vid == ESPRESSIF_VID or "usbmodem" in p.device]
        if ports:
            for p in ports:
                ok(f"Gerät: {p.device} ({p.description})")
        else:
            warn("Kein ESP32-Gerät per USB gefunden")
    except ImportError:
        pass


def main():
    p = argparse.ArgumentParser(prog="kumi", description="KumiOS-Werkzeug", formatter_class=argparse.RawDescriptionHelpFormatter,
                                epilog=__doc__)
    sub = p.add_subparsers(dest="cmd")
    s = sub.add_parser("flash", help="KumiOS per USB aufspielen")
    s.add_argument("--port")
    s.add_argument("--clean", action="store_true", help="vorher alles löschen")
    s.add_argument("--build", action="store_true", help="vorher neu bauen")
    s.add_argument("--no-backup", action="store_true")
    s.add_argument("--widgets", help="Widgets mitinstallieren: Ordnernamen/IDs mit Komma, 'all' oder 'ask'")
    s.add_argument("--wifi", help="WLAN-Name gleich mit einrichten")
    s.add_argument("--wifi-pass", help="WLAN-Passwort")
    s.set_defaults(fn=cmd_flash)
    s = sub.add_parser("build", help="Firmware bauen")
    s.set_defaults(fn=cmd_build)
    s = sub.add_parser("installer", help="portablen Installer (eine HTML-Datei) erzeugen")
    s.add_argument("--build", action="store_true", help="vorher neu bauen")
    s.set_defaults(fn=cmd_installer)
    s = sub.add_parser("monitor", help="serielle Ausgabe")
    s.add_argument("--port")
    s.set_defaults(fn=cmd_monitor)
    s = sub.add_parser("backup", help="Firmware des Geräts sichern")
    s.add_argument("file", nargs="?")
    s.add_argument("--port")
    s.set_defaults(fn=cmd_backup)
    s = sub.add_parser("restore", help="gesicherte Firmware zurückspielen")
    s.add_argument("file")
    s.add_argument("--port")
    s.set_defaults(fn=cmd_restore)
    s = sub.add_parser("ota", help="Update über WLAN")
    s.add_argument("--host", default=DEFAULT_HOST)
    s.add_argument("--build", action="store_true")
    s.set_defaults(fn=cmd_ota)
    s = sub.add_parser("screenshot", help="Bildschirmfoto")
    s.add_argument("file", nargs="?")
    s.add_argument("--host", default=DEFAULT_HOST)
    s.set_defaults(fn=cmd_screenshot)
    s = sub.add_parser("doctor", help="Umgebung prüfen")
    s.set_defaults(fn=cmd_doctor)
    w = sub.add_parser("widget", help="Widgets entwickeln").add_subparsers(dest="wcmd")
    s = w.add_parser("new")
    s.add_argument("name")
    s.set_defaults(fn=cmd_widget_new)
    s = w.add_parser("test")
    s.add_argument("folders", nargs="*")
    s.set_defaults(fn=cmd_widget_test)
    s = w.add_parser("pack")
    s.add_argument("folder")
    s.add_argument("-o", "--output")
    s.set_defaults(fn=cmd_widget_pack)
    s = w.add_parser("install")
    s.add_argument("path")
    s.add_argument("--host", default=DEFAULT_HOST)
    s.add_argument("--usb", action="store_true", help="über USB statt WLAN installieren")
    s.add_argument("--port")
    s.set_defaults(fn=cmd_widget_install)
    s = w.add_parser("log")
    s.add_argument("id")
    s.add_argument("--host", default=DEFAULT_HOST)
    s.set_defaults(fn=cmd_widget_log)
    a = p.parse_args()
    if not getattr(a, "fn", None):
        p.print_help()
        return
    a.fn(a)


if __name__ == "__main__":
    main()
