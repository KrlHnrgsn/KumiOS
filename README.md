# KumiOS

**Ein eigenes, quelloffenes Betriebssystem für das Kumiki** (Hosyond/LCDwiki **ES3C35P**: ESP32-S3 N16R8,
3,5″-IPS-Display 320 × 480 mit ST77922, kapazitiver Touch, ES8311-Audio).

KumiOS ersetzt die Original-Firmware durch ein lebendiges Gesicht, Widgets zum Wischen, eine Weboberfläche und ein
Widget-System, in dem jeder eigene Widgets in Lua schreiben kann.

**Aktuelle Version: 1.0.0** – siehe [CHANGELOG](CHANGELOG.md) · Lizenz: [MIT](LICENSE)

---

## Funktionen

- **Lebendiges Gesicht** in sechs Stilen (Klassisch, Knopfaugen, Pixel, Minimal, Roboter, Katze) mit Blinzeln,
  Blickbewegung und sieben Stimmungen; die Augen folgen dem Finger; automatischer Stilwechsel.
- **Widgets** als Seiten neben dem Gesicht und als **Kacheln unter den Augen** (bis zu zwei).
- **Zehn mitgelieferte Widgets:** Arbeitszeit (mit QR-Export aufs Handy), Atempause, Countdown, Kalender, Radio &
  Podcasts, Spotify, Stoppuhr, Timer, Tischuhr, Wetter.
- **Internetradio und Podcasts** (MP3, Playlists, RSS) mit Sendersuche im Browser; bei Podcasts Liste aller Folgen,
  gespeicherter Fortschritt und Weiterhören an der letzten Stelle.
- **Spotify-Fernbedienung** mit Playlists und Titellisten (Wiedergabe über Spotify Connect, Premium nötig).
- **AirPlay-Lautsprecher:** Ton von iPhone, iPad und Mac (z. B. Spotify, Musik) direkt über den Kumiki-Lautsprecher.
- **Kontrollzentrum**, Hell/Dunkel/Automatisch, freie Akzentfarbe, Nachtmodus, „Bewegung reduzieren“.
- **Automatische Lautsprecher-Erkennung**: Widgets, die einen Lautsprecher brauchen, erscheinen nur mit Lautsprecher.
- **Weboberfläche** unter `http://kumios.local` mit Live-Bildschirm, Widget-Verwaltung, Einstellungen, Firmware-Update
  über WLAN und **Widget-Studio** (Lua-Editor im Browser).
- **Einrichtung per QR-Code**, optionaler Passwortschutz.
- **Eigene Widgets** in Lua 5.4 – kompatibel mit Kumiki-Widgets, erweitert um eigene Grafik, Touch, Speicher,
  QR-Codes, Streams und mehr. Sandbox mit Speicher- und Zeitlimits, HTTPS nur zu freigegebenen Hosts.
- **Stabil:** Selbstheilung des Displays, Watchdog, abgesicherter Modus, Diagnose über USB und WLAN.

## Schnellstart

1. **[`firmware/dist/KumiOS-Installer.html`](firmware/dist/KumiOS-Installer.html)** herunterladen (*Download raw file*).
2. In **Chrome** oder **Edge** öffnen (Windows, macOS, Linux, ChromeOS), Kumiki per USB-C-Datenkabel anschließen.
3. *Gerät auswählen* → *Neu installieren* (vorher **Sicherung** anhaken, um später zum Original zurückzukönnen) →
   Widgets wählen → *KumiOS installieren*.
4. USB-Kabel kurz abziehen und wieder einstecken, QR-Code auf dem Display mit dem Handy scannen, WLAN wählen.
5. Fertig – die Geräteseite ist unter **`http://kumios.local`** erreichbar.

Auf macOS und Linux geht es auch per Terminal: `./kumi flash`.
Alle Wege, Updates, Sicherungen und Hilfe bei Problemen: **[Installationsanleitung](docs/INSTALLATION.md)**.

## Dokumentation

| Dokument | Inhalt |
|---|---|
| [Installationsanleitung](docs/INSTALLATION.md) | Installer, Kommandozeile, selbst bauen, Ersteinrichtung, Updates, Sicherung, Fehlerbehebung |
| [Bedienungsanleitung](docs/BEDIENUNG.md) | Gesten, Gesicht, Kontrollzentrum, Einstellungen, Weboberfläche, Widgets verwalten |
| [Widget-Katalog](docs/WIDGET-KATALOG.md) | alle mitgelieferten Widgets mit Bedienung und Einstellungen |
| [Widgets entwickeln](docs/WIDGETS.md) | Manifest, Einstellungstypen, Lua-API (`kumiki.*`, `ui.*`), Ereignisse, Grenzen |
| [Systembeschreibung](docs/SYSTEM.md) | Hardware, Speicher, Startablauf, Tasks, Treiber, Netzwerk, Oberfläche, Widget-Laufzeit, Sicherheit |
| [Schnittstellen](docs/API.md) | REST-API der Weboberfläche und serielle Konsole |
| [Entwicklung](docs/ENTWICKLUNG.md) | Projektstruktur, Bauen, Werkzeuge, Widgets testen, neue Version veröffentlichen |
| [Changelog](CHANGELOG.md) | Änderungen pro Version |

## Mitgelieferte Widgets

| Widget | Was es kann |
|---|---|
| [Arbeitszeit](docs/WIDGET-KATALOG.md#arbeitszeit) | Arbeit und Pausen zählen hoch und werden gespeichert; der QR-Knopf schließt ein Paket ab – gescannt öffnet sich auf dem Handy eine Übersicht mit Tabelle, Kopieren, E-Mail und Excel-Datei |
| [Atempause](docs/WIDGET-KATALOG.md#atempause) | geführte Atemübung, startet beim Öffnen, Rhythmus einstellbar |
| [Countdown](docs/WIDGET-KATALOG.md#countdown) | Tage bis zu bis zu fünf Terminen, auf Wunsch jährlich wiederkehrend |
| [Kalender](docs/WIDGET-KATALOG.md#kalender) | Monatsansicht mit Kalenderwochen |
| [Radio](docs/WIDGET-KATALOG.md#radio) | Internetradio und Podcasts über den Lautsprecher, eigene Liste mit Suche im Browser; Podcasts mit Folgenliste, Fortschritt und Weiterhören |
| [Spotify](docs/WIDGET-KATALOG.md#spotify) | Fernbedienung: Playlists und Titel auf dem Kumiki, Wiedergabe auf Handy/Computer per Spotify Connect (Premium) |
| [Stoppuhr](docs/WIDGET-KATALOG.md#stoppuhr) | läuft auch im Hintergrund |
| [Timer](docs/WIDGET-KATALOG.md#timer) | Kurzzeitwecker mit drei Wecktönen |
| [Tischuhr](docs/WIDGET-KATALOG.md#tischuhr) | digital oder analog |
| [Wetter](docs/WIDGET-KATALOG.md#wetter) | aktuell, Höchst/Tiefst, gefühlt, Wind, Luftfeuchte, nächster Regen (Open-Meteo) |

## Eigenes Widget in einer Minute

```bash
./kumi widget new "Mein Widget"            # legt widgets/mein-widget/ an
./kumi widget test widgets/mein-widget     # prüft es mit echtem Lua 5.4
./kumi widget install widgets/mein-widget  # installiert es über WLAN und öffnet es
```

```lua
local n = 0
function on_button(i)
  n = n + 1
  kumiki.show("Getippt: " .. n)
end
```

Oder ganz ohne Mac: im Browser unter `http://kumios.local` → **Widget-Studio**. Alles Weitere in
[docs/WIDGETS.md](docs/WIDGETS.md).

## Projektaufbau

```
kumi, KumiOS installieren.command   Werkzeuge zum Installieren und Entwickeln
firmware/                           Firmware (PlatformIO): src/, web/, lib/lua/, dist/ (fertige Dateien)
tools/                              kumi.py, Widget-Prüfer, Installer- und Web-Packer, Schriften
widgets/examples/                   mitgelieferte Widgets
docs/                               Dokumentation
```

## Technik in Kürze

Arduino-ESP32 4.0 (ESP-IDF 6.1) über PlatformIO/pioarduino · eigener ST77922-QSPI-Treiber mit DMA und Framebuffer im
PSRAM · Grafik mit Kantenglättung, Inter-Schrift und Material-Symbolen · Lua 5.4 pro Widget in eigener Sandbox ·
Helix-MP3-Decoder · AirPlay-Empfänger (RAOP) mit eigenem ALAC-Decoder · 2 × 4 MB App-Partitionen (OTA) und ~7,9 MB LittleFS. Details: [SYSTEM.md](docs/SYSTEM.md).

## Lizenz

KumiOS steht unter der [MIT-Lizenz](LICENSE). Enthaltene Fremdbestandteile (Lua, esptool-js, Inter, Material Symbols u. a.)
behalten ihre Lizenzen – siehe [THIRD_PARTY.md](THIRD_PARTY.md).

KumiOS ist kein offizielles Kumiki-Produkt und enthält keine Kumiki-Firmware. Nutzung auf eigene Verantwortung;
mit der Sicherung aus dem Installer kommst du jederzeit zur Original-Firmware zurück.
