# Entwicklung

> Stand: KumiOS 1.0.0. Wie das System aufgebaut ist: [SYSTEM.md](SYSTEM.md). Widgets schreiben: [WIDGETS.md](WIDGETS.md).

## Projektstruktur

```
kumi                          Kommandozeilenwerkzeug (Bash-Starter, richtet .venv ein)
KumiOS installieren.command   Doppelklick-Installer für den Finder (ruft ./kumi flash auf)
CHANGELOG.md                  Änderungen pro Version
docs/                         Dokumentation
firmware/
  platformio.ini              Build-Konfiguration (pioarduino, Arduino-ESP32 4.0 / ESP-IDF)
  partitions.csv              Flash-Aufteilung
  src/                        Firmware-Quellcode (siehe SYSTEM.md)
  web/                        Weboberfläche (index.html) und Arbeitszeit-Ansicht (zeit.html)
  lib/lua/                    Lua 5.4.7
  dist/                       fertige Firmware und portabler Installer (von ./kumi build erzeugt)
tools/
  kumi.py                     alle ./kumi-Befehle
  widget_check.py             Widget-Prüfer (echtes Lua 5.4 über lupa, nachgebaute Geräte-API)
  build_webui.py              packt Weboberfläche und Beispiel-Widgets in firmware/src/generated/webui.h
  build_paths.py              entfernt lokale Pfade aus der Firmware
  build_installer.py          erzeugt firmware/dist/KumiOS-Installer.html
  installer_vorlage.html.in   Vorlage des Installers (nicht direkt öffnen)
  fontgen.py                  rendert Schriften und Icons nach firmware/src/gfx/
  fonts/                      Inter und Material Symbols (Quelldateien für fontgen.py)
  vendor/esptool-js/          Flash-Werkzeug für den Browser-Installer
widgets/examples/             mitgelieferte Widgets
```

## Voraussetzungen

- macOS oder Linux mit Python 3.9+ und Git.
- Alles andere installiert `./kumi` selbst in `.venv`: `esptool`, `pyserial`, `pillow`, `lupa`, und für Builds
  `platformio` und `fonttools`. Die ESP32-Toolchain lädt PlatformIO beim ersten Build nach `~/.platformio`.
- Windows: Bauen geht über WSL oder direkt mit PlatformIO (`pio run -d firmware`); zum Installieren den Browser-Installer
  verwenden.

## Bauen und aufspielen

```bash
./kumi build              # Firmware + Installer bauen
./kumi flash              # per USB aufspielen (fragt bei Erstinstallation nach Sicherung/Löschen)
./kumi ota                # über WLAN aufspielen
./kumi monitor            # serielle Ausgabe
./kumi screenshot         # Bildschirmfoto als PNG
./kumi doctor             # Umgebung und Geräte prüfen
./kumi installer          # nur den portablen Installer neu erzeugen
./kumi backup [datei]     # kompletten Flash sichern (16 MB) nach backups/
./kumi restore <datei>    # Sicherung zurückspielen
```

`./kumi build` ruft PlatformIO auf. Vor jedem Build laufen `tools/build_webui.py` (Weboberfläche, Ansichtsseite und
Beispiel-Widgets gzip-komprimiert in `generated/webui.h`) und `tools/build_paths.py`. Danach kopiert `kumi` die Ergebnisse
nach `firmware/dist/` und erzeugt den Installer neu.

Wer nur die Weboberfläche ändert, muss trotzdem neu bauen – sie ist Teil der Firmware. Für schnelle Iterationen hilft
`./kumi ota --build`.

### Schriften und Icons

Die Schriften (Inter in mehreren Größen) und Icons (Material Symbols Rounded) werden als Graustufen-Bitmaps in den Flash
gerendert. Neue Icons oder Zeichen: in [`tools/fontgen.py`](../tools/fontgen.py) ergänzen und das Skript ausführen
(`.venv/bin/python tools/fontgen.py`); es schreibt `firmware/src/gfx/fonts_data.h` und `icons.h` neu.

## Widgets entwickeln

```bash
./kumi widget new "Mein Widget"            # Vorlage in widgets/mein-widget/
./kumi widget test widgets/mein-widget     # prüfen (alle Ereignisse, Fehlerfälle)
./kumi widget test                         # alle Widgets in widgets/examples/ prüfen
./kumi widget install widgets/mein-widget  # über WLAN installieren und öffnen (--usb für USB)
./kumi widget log meine.mein-widget        # Protokoll live
./kumi widget pack widgets/mein-widget     # ZIP zum Teilen
```

Der Prüfer erkennt u. a. Syntaxfehler, falsche Manifest-Felder, `ui.*`-Aufrufe außerhalb von `on_draw`/`on_face`,
nicht deklarierte Hosts, ungültige Einstellungen und Laufzeitfehler bei leeren oder fehlerhaften HTTP-Antworten.

Neue Beispiel-Widgets unter `widgets/examples/<name>/` werden automatisch in die Firmware (Weboberfläche → *Beispiele*)
und in den Installer aufgenommen.

## Umgebungsvariablen

| Variable | Wirkung |
|---|---|
| `KUMIOS_HOST` | Adresse des Geräts für `ota`, `screenshot`, `widget install/log` (Standard `kumios.local`) |
| `KUMIOS_PASSWORD` | Passwort der Geräteseite (Benutzer `kumi`) |
| `PYTHON` | Python für die Ersteinrichtung von `.venv` (Standard `python3`) |

## Eine neue Version veröffentlichen

1. Version in `firmware/src/config.h` (`KUMIOS_VERSION`) erhöhen; geänderte Widgets bekommen eine neue `version` in
   ihrer `widget.json`.
2. [`CHANGELOG.md`](../CHANGELOG.md) ergänzen (Hinzugefügt / Geändert / Behoben / Entfernt).
3. [`docs/INSTALLATION.md`](INSTALLATION.md) und die anderen Dokumente auf die neue Version prüfen und die Versionsangabe
   oben in den Dateien anpassen.
4. `./kumi widget test` und `./kumi build` ausführen, auf einem Gerät per USB **und** über WLAN aktualisieren und testen.
5. `firmware/dist/` mit einchecken (Installer, `kumios-full.bin`, `kumios-update.bin`, `parts/`), damit Nutzer ohne
   Build installieren können. Optional zusätzlich als GitHub-Release mit den Dateien aus `firmware/dist/`.

## Fehlersuche

- `./kumi monitor` zeigt das Protokoll mit Herzschlag alle 5 s und Absturzmeldungen samt Backtrace
  (`esp32_exception_decoder` übersetzt Adressen).
- Die serielle Konsole und die Debug-Endpunkte sind in [API.md](API.md) beschrieben; damit lassen sich Gesten, Seiten,
  Streams und Bildschirmfotos automatisieren.
- Absturzabbilder liegen in der Partition `coredump`.
