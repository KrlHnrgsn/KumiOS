# Schnittstellen

> Stand: KumiOS 1.2.0. Die Lua-API für Widgets steht in [WIDGETS.md](WIDGETS.md).

KumiOS lässt sich auf zwei Wegen von außen steuern: über die **REST-API** der Weboberfläche (WLAN) und über die
**serielle Konsole** (USB). Beide benutzt auch das Werkzeug `./kumi`.

---

## REST-API (HTTP)

Basisadresse: `http://kumios.local` bzw. `http://<IP-Adresse>`. Antworten sind JSON, sofern nicht anders angegeben.

**Anmeldung:** Ist unter *Einstellungen → Sicherheit* ein Passwort gesetzt, brauchen alle Endpunkte (außer `/a`)
HTTP-Basic-Auth mit Benutzer `kumi`.

**Schreibende Aufrufe** (alle `POST`) brauchen zusätzlich den Header `X-Kumi-Action: 1` (aus Kompatibilitätsgründen
auch `X-Buddy-Action: 1`). Ohne ihn antwortet das Gerät mit `403`. Der Header schützt vor Cross-Site-Anfragen fremder
Webseiten. Erfolgreiche Aufrufe antworten mit `{"ok": true, "message": "…"}`, Fehler mit einem HTTP-Fehlercode und
`{"ok": false, "error": "…"}`.

Parameter können als JSON-Körper oder (bei einfachen Aufrufen) als Formular-/URL-Parameter übergeben werden.

### Seiten

| Methode | Pfad | |
|---|---|---|
| GET | `/`, `/index.html` | Weboberfläche |
| GET | `/a#…` | Ansichtsseite für Arbeitszeit-Pakete, **ohne Anmeldung**. Die Daten stehen nur im `#`-Teil (siehe [WIDGET-KATALOG.md](WIDGET-KATALOG.md#arbeitszeit)) |

### Status und System

| Methode | Pfad | Körper / Parameter | |
|---|---|---|---|
| GET | `/api/status` | – | Name, Version, WLAN (`connected`, `ssid`, `ip`, `rssi`, `host`, `ap`, `apSsid`), Zeit (`timeValid`, `time`), `uptime`, `heap`, `psram`, `audio`, `safeMode`, `mood`, `theme`, laufender Stream unter `stream`, AirPlay unter `airplay` (`enabled`, `connected`, `playing`, `sender`, `title`, `artist`, `volume`, Paketstatistik `packets`/`lost`/`bad`/`resent`) und die wichtigsten Einstellungen unter `settings` |
| POST | `/api/settings` | Teilmenge von `name`, `tz`, `tzName`, `accent`, `theme` (`dark`/`light`/`auto`), `brightness`, `volume`, `sounds`, `nightMode`, `nightFrom`, `nightTo`, `returnMinutes`, `showSeconds`, `reduceMotion`, `airplay` (AirPlay-Lautsprecher an/aus), `speaker` (0 auto, 1 vorhanden, 2 keiner), `detectSpeaker`, `faceStyle`, `faceAuto`, `faceSet`, `faceMood`, `faceWidgets`, `faceClock`, `password` | Einstellungen ändern; nur übergebene Felder werden gesetzt |
| GET | `/api/wifi/scan` | `start` (optional) | Netzwerke in der Nähe; startet bei Bedarf einen Suchlauf |
| POST | `/api/wifi` | `{"ssid": "…", "pass": "…"}` | WLAN setzen und verbinden |
| POST | `/api/mood` | `{"mood": "froh", "seconds": 10}` | Stimmung des Gesichts: `neugierig froh fokussiert schlaefrig erstaunt skeptisch verspielt` |
| POST | `/api/stream` | `{"action": "pause" \| "resume" \| "stop" \| "airplay-stop"}` | laufendes Radio/Podcast steuern bzw. AirPlay-Verbindung beenden |
| POST | `/api/ota` | Multipart, Datei `kumios-update.bin` | Firmware-Update; das Gerät startet danach neu |
| POST | `/api/restart` | – | Neustart |
| POST | `/api/factory-reset` | – | Werkseinstellungen: löscht NVS und alle Widgets, startet neu |
| GET | `/api/screenshot` | – | aktueller Bildschirm als BMP (320 × 480, RGB565) |

### Widgets

| Methode | Pfad | Körper / Parameter | |
|---|---|---|---|
| GET | `/api/widgets` | – | Liste aller installierten Widgets mit Zustand |
| GET | `/api/widgets/get` | `id` | Details: Manifest, Einstellungen mit aktuellen Werten (Geheimnisse maskiert), Protokoll |
| GET | `/api/widgets/file` | `id`, `name` | Datei des Widgets lesen (z. B. `main.lua`) |
| GET | `/api/widgets/view` | `id` | aktueller Anzeigezustand (für die Vorschau) |
| POST | `/api/widgets/install` | Multipart-Feld `file` (ZIP) **oder** JSON `{"files": {"widget.json": "…", "main.lua": "…"}}` | installieren oder aktualisieren (gleiche ID = Update, Einstellungen und Daten bleiben). Große Widgets bitte als ZIP |
| POST | `/api/widgets/enable` | `id`, `enabled` (bool), optional `grant` (bool) | aktivieren/deaktivieren, mit `grant` zugleich die angeforderten Zugriffe freigeben |
| POST | `/api/widgets/config` | `{"id": "…", "values": {"key": wert, …}}` | Einstellungen speichern; Listen als Array von Zeilen oder als Text (Zeilen `\n`, Spalten `\t`) |
| POST | `/api/widgets/open` | `id` | Widget auf dem Display öffnen |
| POST | `/api/widgets/button` | `{"id": "…", "index": 1}` | Button drücken (ab 1) |
| POST | `/api/widgets/order` | `{"ids": ["…", "…"]}` | Reihenfolge der Seiten |
| POST | `/api/widgets/remove` | `id` | Widget samt Daten löschen |

### Entwicklung

| Methode | Pfad | Körper | |
|---|---|---|---|
| GET | `/api/debug/log` | – | Entwickler-Protokoll (Ringpuffer) |
| POST | `/api/debug/touch` | `{"kind": "tap" \| "hold" \| "swipe", "x": 160, "y": 240, "x2": …, "y2": …, "ms": 300}` | Geste einspeisen |

### Beispiele

```bash
curl http://kumios.local/api/status
curl -X POST -H "X-Kumi-Action: 1" -H "Content-Type: application/json" \
     -d '{"mood":"froh","seconds":10}' http://kumios.local/api/mood
curl -X POST -H "X-Kumi-Action: 1" -F "file=@mein-widget.zip" http://kumios.local/api/widgets/install
curl -o bild.bmp http://kumios.local/api/screenshot
# mit Passwort:
curl -u kumi:GEHEIM http://kumios.local/api/status
```

---

## Serielle Konsole (USB)

115200 Baud, Zeilenende `\n`. Befehle beginnen mit `KUMI `, Antworten mit `KUMI OK …` bzw. `KUMI ERR …`.

> Beim ESP32-S3 mit eingebautem USB wirken die Steuerleitungen wie BOOT/RESET: den Port mit **DTR an** und
> **RTS aus** öffnen, sonst startet das Gerät beim Verbinden neu oder bleibt im Download-Modus.

| Befehl | |
|---|---|
| `KUMI PING` | Lebenszeichen, antwortet mit der Version |
| `KUMI HELP` | Kurzübersicht |
| `KUMI STATUS` | Laufzeit, freier Speicher, WLAN-IP, Grund des letzten Neustarts |
| `KUMI LOG ON\|OFF` | ausführliches Protokoll ein/aus |
| `KUMI LIST` | installierte Widgets als JSON |
| `KUMI INSTALL <base64>` | Widget installieren: Base64 von `{"files": {"widget.json": "…", "main.lua": "…"}, "enable": true}`; Zugriffe werden dabei freigegeben (wer per USB installiert, ist der Besitzer) |
| `KUMI REMOVE <id>` | Widget löschen |
| `KUMI WIFI <base64>` | WLAN setzen: Base64 von `{"ssid": "…", "pass": "…"}` |
| `KUMI SETUPDONE` | Einrichtung als abgeschlossen markieren |
| `KUMI PAGE <id\|face>` | Seite öffnen |
| `KUMI FACE <stil>` | Gesichtsstil: `klassisch knopf pixel minimal roboter katze` |
| `KUMI MOOD <name> [sek]` | Stimmung setzen (Standard 30 s) |
| `KUMI TOUCH tap\|hold\|swipe x y [x2 y2 ms]` | Geste einspeisen |
| `KUMI SHOT` · `KUMI SHOT ROW <y>` · `KUMI SHOT END` | Bildschirmfoto: `SHOT` friert das Bild ein, `SHOT ROW <y>` liefert 8 Zeilen ab `y` als `KUMI ROW <y> <base64>` (RGB565), `SHOT END` gibt den Speicher frei. `./kumi screenshot` macht das automatisch |
| `KUMI STREAM [url\|PAUSE\|RESUME\|STOP\|INFO]` | Stream starten oder steuern, Zustand ausgeben |
| `KUMI TONE [hz]` | Testton (600 ms) |
| `KUMI MIC` | Testaufnahme (500 ms), Pegel im Protokoll |
| `KUMI SPK [NOAMP]` | Lautsprecher-Erkennung neu starten |
| `KUMI CODEC <reg> [wert]` | ES8311-Register lesen/schreiben (hex) |
| `KUMI LCD [RESET]` | Panel-Status (`9C` = an) und Helligkeit; `RESET` simuliert einen Panel-Ausfall, um die Selbstheilung zu testen |
| `KUMI BENCH` | Zeichenzeiten messen (ins Protokoll) |
| `KUMI REBOOT` | Neustart |

Zeilen ohne `KUMI `-Präfix sind Protokollausgaben (`[KumiOS] …`, `[Radio] …`, `[LCD] …`, Widget-`print`).
