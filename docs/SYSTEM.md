# Systembeschreibung

> Stand: KumiOS 1.2.0. Diese Datei erklärt, wie KumiOS intern aufgebaut ist – für alle, die den Code verstehen,
> ändern oder auf andere Hardware übertragen wollen.

Inhalt: [Hardware](#hardware) · [Speicheraufteilung](#speicheraufteilung) · [Startablauf](#startablauf) ·
[Tasks und Nebenläufigkeit](#tasks-und-nebenläufigkeit) · [Module](#module) · [Display](#display) · [Touch](#touch) ·
[Audio und Streams](#audio-und-streams) · [Netzwerk](#netzwerk) · [Oberfläche](#oberfläche) ·
[Widget-Laufzeit](#widget-laufzeit) · [Weboberfläche](#weboberfläche) · [Sicherheit](#sicherheit) ·
[Diagnose und Stabilität](#diagnose-und-stabilität)

---

## Hardware

Zielplattform ist das Kumiki bzw. die baugleiche Platine **Hosyond/LCDwiki ES3C35P**.

| Baustein | Details | Anschluss (GPIO) |
|---|---|---|
| SoC | ESP32-S3 (N16R8): 2 × Xtensa LX7 @ 240 MHz, 16 MB QIO-Flash, 8 MB OPI-PSRAM | – |
| Display | 3,5″ IPS, 320 × 480, Controller **ST77922** über QSPI | CS 10, SCLK 12, D0 11, D1 13, D2 14, D3 9 |
| Hintergrundbeleuchtung | PWM, aktiv HIGH | 41 |
| Display-Reset | hängt an **EN** (Chip-Reset), kein eigener GPIO | – |
| Touch | kapazitiv, Sitronix-Controller im ST77922-Paket, I²C `0x55` | SDA 38, SCL 39, RST 48, INT 47 |
| Audio-Codec | ES8311, I²C `0x18`, I²S 16 kHz | MCLK 17, BCLK 18, WS 21, DOUT 15, DIN 16 |
| Verstärker | Freigabe aktiv LOW | 1 |
| RGB-LED | WS2812 | 40 |
| Akku-Messung | ADC | 8 |
| BOOT-Taste | beim Start gedrückt = abgesicherter Modus | 0 |

Alle Pins und Grenzwerte stehen zentral in [`firmware/src/config.h`](../firmware/src/config.h). Wer KumiOS auf eine
ähnliche Platine bringen will, fängt dort an.

## Speicheraufteilung

[`firmware/partitions.csv`](../firmware/partitions.csv):

| Name | Typ | Offset | Größe | Inhalt |
|---|---|---|---|---|
| `nvs` | data/nvs | `0x9000` | 20 KB | Systemeinstellungen (Namensraum `kumios`) |
| `otadata` | data/ota | `0xe000` | 8 KB | welche App-Partition aktiv ist |
| `app0` | app/ota_0 | `0x10000` | 4 MB | Firmware |
| `app1` | app/ota_1 | `0x410000` | 4 MB | Firmware (zweite Hälfte für Updates über WLAN) |
| `spiffs` | data/spiffs | `0x810000` | ~7,9 MB | **LittleFS** mit allen Widgets und ihren Daten |
| `coredump` | data/coredump | `0xFF0000` | 64 KB | Absturzabbild |

Ein Update über USB schreibt Bootloader, Partitionstabelle, `boot_app0` und die App, lässt aber `nvs` und LittleFS
unangetastet – deshalb bleiben Einstellungen und Widgets erhalten.

**Einstellungen** ([`kernel/settings.h`](../firmware/src/kernel/settings.h)) liegen im NVS: Gerätename, WLAN,
Zeitzone, Akzentfarbe, Design, Passwort der Geräteseite, Helligkeit, Lautstärke, Töne, Nachtmodus, Rückkehrzeit,
Uhrformat, Widget-Reihenfolge, Gesicht (Stil, Wechsel, Stimmung, Kacheln, Uhr), Bewegung reduzieren, Lautsprecher-Modus
und das zufällige Passwort des Einrichtungs-WLANs.

**Widgets** liegen in LittleFS unter `/w/<widget-id>/`:

| Datei | Inhalt |
|---|---|
| `widget.json` | Manifest |
| `main.lua` | Programm (Schema 2) |
| `README.md`, `LICENSE.txt` | optional, aus dem ZIP übernommen |
| `config.json` | vom Nutzer eingetragene Einstellungen |
| `data.json` | dauerhafte Daten aus `kumiki.save` (max. 8 KiB) |

## Startablauf

[`firmware/src/main.cpp`](../firmware/src/main.cpp), in dieser Reihenfolge:

1. Speicher: allgemeine Anforderungen ab 256 Byte gehen in den PSRAM; TLS-Puffer werden ebenfalls in den PSRAM
   umgeleitet, damit der interne RAM für WLAN und zwei gleichzeitige HTTPS-Verbindungen reicht.
2. Serielle Schnittstelle (115200 Baud, nicht blockierend), globale Sperre, Diagnose.
3. **Abgesicherter Modus**, wenn BOOT gedrückt ist oder die letzten drei Starts Abstürze waren.
4. I²C, RGB-LED aus, **Display** (siehe unten), **LittleFS**, Einstellungen.
5. Touch, Audio und Stream-Engine.
6. WLAN (Verbindung oder Einrichtungs-WLAN), Widget-Verwaltung (startet alle aktiven Widgets, außer im abgesicherten
   Modus), Oberfläche, Webserver.
7. Lautsprecher-Erkennung nach 2,5 s, Watchdogs.

Danach läuft `loop()` = `ui::loop()` auf Kern 1: Eingaben, Widget-Ereignisse, Animationen und Zeichnen.

## Tasks und Nebenläufigkeit

| Task | Kern | Aufgabe |
|---|---|---|
| Arduino-`loop` | 1 | Oberfläche, Widget-Laufzeit, Animationen, Zeichnen in den Framebuffer |
| `flush` | 0 | überträgt geänderte Bereiche per DMA an das Display, prüft alle 3 s den Panel-Zustand |
| `web` | 0 | HTTP-Server der Weboberfläche |
| `http` | 0 | HTTPS-Anfragen der Widgets |
| `radio` / `mp3dec` | 0 | Stream lesen (Netz → Puffer) und MP3 dekodieren |
| `audio` | 0 | I²S-Ausgabe, Töne, Aufnahme |
| `console` / `diag` | 0 | serielle Befehle, Herzschlag, Hänger-Erkennung |

UI- und Web-Task greifen auf dieselben Daten zu (Widgets, Einstellungen). Dafür gibt es eine globale, rekursive Sperre
`SysLock` ([`kernel/lock.h`](../firmware/src/kernel/lock.h)). Lua-Zustände werden nur unter dieser Sperre angefasst.

## Module

```
firmware/src/
  main.cpp            Start, Speicher-Setup, Watchdogs
  config.h            Pins, Version, Grenzwerte
  board/              Hardware-Treiber
    display.*         ST77922 über QSPI, Framebuffer-Übertragung, Selbstheilung
    touch.*           Touch-Controller (I²C 0x55)
    audio.*           ES8311, Verstärker, Töne, PCM, Aufnahme, Lautsprecher-Erkennung
    stream.*          Internetradio/Podcasts: HTTP(S), Playlists, RSS, ICY, MP3-Dekodierung
    airplay.*         AirPlay-1-Empfänger (RAOP): RTSP, RTP, AES, Wiedergabe mit Taktausgleich
    alac.*            Apple-Lossless-Decoder (für AirPlay)
  gfx/                Grafik-Engine
    gfx.*             Zeichnen mit Kantenglättung (Rechtecke, Kreise, Ringe, Linien, Text, Icons, QR)
    font.h, fonts_data.h, icons.h   vorgerenderte Inter-Schriften und Material-Symbole (aus tools/fontgen.py)
  ui/                 Oberfläche
    ui.*              Seiten, Gesten, Kontrollzentrum, Einstellungen, Einrichtung, Dialoge, Rendern
    face.cpp          Gesicht: Stile, Blinzeln, Blick, Stimmungen
    wview.cpp         Darstellung von Widget-Seiten und -Kacheln
    components.cpp    Knöpfe, Schalter, Schieberegler, Listen
  widgets/            Widget-System
    widget.h          Datenmodell (Manifest, Einstellungen, Zustand)
    manager.*         Installieren, Prüfen, Speichern, Aktivieren, Reihenfolge, ZIP-Entpacken
    runtime.*         Lua-Laufzeit, kumiki.* und ui.*-API, Sandbox, Zeitlimits
    http.*            HTTPS-Client für Widgets (Freigaben, Zertifikate, Platzhalter für Geheimnisse)
  kernel/             Systemdienste
    settings.*        Einstellungen im NVS
    net.*             WLAN, Einrichtungs-WLAN, Captive Portal (DNS), mDNS, NTP
    web.*             Webserver und REST-API
    diag.*            serielle Konsole, Protokoll, Absturzerkennung
    lock.*            globale Sperre
  generated/webui.h   wird beim Build erzeugt: Weboberfläche, Ansichtsseite und Beispiel-Widgets (gzip)
firmware/web/
  index.html          Weboberfläche (eine Datei, ohne externe Abhängigkeiten)
  zeit.html           Ansichtsseite für Arbeitszeit-Pakete (/a)
firmware/lib/lua/     Lua 5.4.7
```

## Display

Eigener Treiber in [`board/display.cpp`](../firmware/src/board/display.cpp):

- **QSPI auf SPI2** mit 40 MHz. Befehle einzeilig (`0x02`), Pixeldaten vierzeilig (`0x32` mit `0x2C`, Fortsetzung `0x3C`).
  Auf dieser Platine müssen die Bus-Flags `GPIO_PINS` statt `IOMUX_PINS` verwenden, sonst zeigt das Panel nur Rauschen.
- **Framebuffer** 320 × 480 RGB565 (300 KB) im PSRAM. Die Oberfläche markiert geänderte Zeilenbereiche; der
  `flush`-Task überträgt nur diese, in Blöcken über einen internen DMA-Doppelpuffer.
- **Start:** Der Reset des Panels hängt an EN – ein Neustart des ESP32 per Software setzt das Panel nicht zurück.
  KumiOS sendet daher vor der Initialisierungstabelle einen Software-Reset (`0x01`, 150 ms). Nach Kaltstart oder
  Brownout wartet es, bis die Versorgung stabil ist, und versucht die Initialisierung bis zu viermal. Geprüft wird über das
  Power-Mode-Register (`0x0A`, gelesen mit Befehl `0x0B`): `0x9C` bedeutet „an“.
- **Selbstheilung:** Alle 3 s liest der `flush`-Task das Register erneut. Ist das Panel ausgefallen (z. B. durch eine
  Spannungsspitze), wird es neu initialisiert und der ganze Bildschirm neu übertragen. Im Ruhezustand ist die Prüfung aus.
- **Hintergrundbeleuchtung** per LEDC-PWM; Nachtmodus und Helligkeit werden in `ui.cpp` angewendet.

## Touch

[`board/touch.cpp`](../firmware/src/board/touch.cpp) liest den Controller über I²C. Die Gestenerkennung in `ui.cpp`
unterscheidet Tippen, Halten, horizontales Wischen (Seiten), vertikales Wischen (Blättern), Herunterziehen vom Rand
(Kontrollzentrum) und Ziehen an Schiebereglern. Über `KUMI TOUCH` und `POST /api/debug/touch` lassen sich Gesten
künstlich einspeisen (für Tests und Automatisierung).

## Audio und Streams

- [`board/audio.cpp`](../firmware/src/board/audio.cpp): ES8311 über I²C konfigurieren, I²S mit 16 kHz, Verstärker
  schalten, Töne (60–4000 Hz) und PCM abspielen, Mikrofon aufnehmen, Systemlautstärke.
- **Lautsprecher-Erkennung:** kurzer, leiser Ton bei gleichzeitiger Aufnahme; ist der Pegel hoch genug, gilt ein
  Lautsprecher als vorhanden. Widgets mit `"requires": ["speaker"]` erscheinen nur dann.
- [`board/stream.cpp`](../firmware/src/board/stream.cpp): eine Wiedergabe für das ganze Gerät.
  - Der `radio`-Task lädt per HTTP(S) (Zertifikatsbündel von ESP-IDF), folgt Weiterleitungen, löst `.m3u`/`.pls` auf,
    liest bei RSS-Feeds die neueste Folge (`<enclosure>`), wertet ICY-Metadaten (Songtitel) aus und füllt einen
    Puffer im PSRAM.
  - Der `mp3dec`-Task dekodiert mit dem Helix-MP3-Decoder und stellt die I²S-Ausgabe auf die Abtastrate des Streams um.
  - Podcasts (nicht live) lassen sich pausieren und setzen per HTTP-`Range`-Anfrage an derselben Stelle fort.
  - Töne, Timer-Klingeln und Aufnahmen haben Vorrang; der Stream pausiert solange.
  - Unterstützt wird MP3; AAC, Ogg und HLS nicht.
- [`board/airplay.cpp`](../firmware/src/board/airplay.cpp): AirPlay-1-Empfänger (RAOP), meldet sich per mDNS als
  `_raop._tcp` an (Port 5000, nur mit WLAN und Lautsprecher, abschaltbar über die Einstellung `airplay`).
  - `airplay`-Task: RTSP-Sitzung (OPTIONS mit `Apple-Challenge`, ANNOUNCE, SETUP, RECORD, FLUSH, SET_PARAMETER für
    Lautstärke und DMAP-Titel, TEARDOWN). Der AES-Schlüssel kommt RSA-OAEP-verschlüsselt mit dem öffentlich bekannten
    AirPort-Express-Schlüssel; Signatur und Entschlüsselung über PSA Crypto (mbedTLS 4).
  - `airplay-rtp`-Task: Audio-, Steuer- und Zeit-Port (UDP). Pakete werden mit der Hardware-AES entschlüsselt
    (CBC, IV je Paket neu), mit [`board/alac.cpp`](../firmware/src/board/alac.cpp) dekodiert, auf Mono gemischt und
    nach Sequenznummer in einen Ringpuffer (512 Pakete ≈ 4 s, PSRAM) gelegt. Lücken werden beim Sender nachgefordert.
  - `airplay-play`-Task: puffert ~0,8 s vor, spielt mit 44,1 kHz über `audio::stream*` und gleicht die Taktabweichung
    aus (je Paket einen Abtastwert weglassen oder verdoppeln, bei großem Überhang Pakete überspringen). Fehlende
    Pakete werden als Stille gespielt.
  - Radio und AirPlay schließen sich gegenseitig aus: `stream::start` beendet AirPlay, `RECORD` stoppt das Radio.
    Alle Task-Stapel liegen im PSRAM.

## Netzwerk

[`kernel/net.cpp`](../firmware/src/kernel/net.cpp):

- **Ohne gespeichertes WLAN** startet ein Zugangspunkt `KumiOS-XXXX` (letzte MAC-Stellen) auf `192.168.4.1` mit
  DNS-Server, der jede Anfrage auf das Gerät umleitet (Captive Portal → die Einrichtungsseite öffnet sich von selbst).
  Das Passwort wird beim ersten Mal zufällig erzeugt, im NVS gespeichert und auf dem Display als Text und WLAN-QR-Code
  (`WIFI:T:WPA;S:…;P:…;;`) angezeigt.
- **Mit WLAN:** Verbindung als Station, automatische Wiederholung alle 30 s. Kommt 40 s lang keine Verbindung
  zustande, öffnet sich zusätzlich der Einrichtungs-Zugangspunkt. Ist die Einrichtung abgeschlossen und niemand mehr
  verbunden, schaltet er sich nach 60 s wieder ab.
- **mDNS:** Hostname aus dem Gerätenamen (Standard `kumios.local`), Dienst `_http._tcp` mit `os=kumios`; dazu
  `_raop._tcp` für AirPlay (siehe oben).
- **Zeit:** NTP (`pool.ntp.org`, `time.cloudflare.com`, `time.google.com`) mit POSIX-Zeitzonen-String.
  HTTPS-Zertifikate lassen sich erst nach der Zeitsynchronisation prüfen.

## Oberfläche

[`ui/ui.cpp`](../firmware/src/ui/ui.cpp) verwaltet drei Bildschirme: **Seiten** (Gesicht und Widgets), **Einstellungen**
und **Einrichtung**. Darüber liegen Kontrollzentrum, Aktionsblatt (langer Druck auf ein Widget), Dialoge und Hinweise.

- **Rendern:** Es wird nur neu gezeichnet, was sich geändert hat. Beim Wischen werden die Nachbarseiten vorab
  gezeichnet und als Bild verschoben, damit Übergänge flüssig bleiben. Das Gesicht hat einen eigenen, schnellen Pfad.
- **Design:** Farben kommen aus einem Theme (hell/dunkel), die Akzentfarbe ist frei wählbar. „Automatisch“ ist
  von 7 bis 19 Uhr hell, sonst dunkel (und dunkel, solange die Uhrzeit noch nicht synchronisiert ist).
- **Gesicht** ([`ui/face.cpp`](../firmware/src/ui/face.cpp)): sechs Stile, Stimmungen mit Übergängen, zufälliges
  Blinzeln und Umherschauen, Blick folgt dem Finger, Kacheln unter den Augen.
- **Bewegung reduzieren** schaltet alle Animationen ab; Widgets fragen das über `ui.reduced()` ab.
- **Grafik** ([`gfx/gfx.cpp`](../firmware/src/gfx/gfx.cpp)): Zeichnen mit Kantenglättung und Alpha, abgerundete
  Rechtecke, Ringe mit runden Enden, Text mit Umbruch und Einpassen, Icons und QR-Codes (ESP-IDF-Komponente `qrcode`).
  Schriften und Icons sind vorgerenderte Graustufen-Bitmaps, erzeugt von [`tools/fontgen.py`](../tools/fontgen.py).

## Widget-Laufzeit

Das Widget-Format selbst ist in [WIDGETS.md](WIDGETS.md) beschrieben. Intern:

- **Manager** ([`widgets/manager.cpp`](../firmware/src/widgets/manager.cpp)): prüft Manifeste (ID, Größen, Typen,
  Einstellungen, Rechte), entpackt ZIPs (auch mit Unterordner), speichert Dateien, hält Reihenfolge und aktive Widgets.
  Höchstens 16 Widgets, Manifest ≤ 8 KiB, Skript ≤ 64 KiB.
- **Laufzeit** ([`widgets/runtime.cpp`](../firmware/src/widgets/runtime.cpp)): pro Widget ein eigener Lua-5.4-Zustand
  mit eigenem Speicher-Allocator (Limit 384 KiB) und einem Zeitlimit pro Ereignis über einen Zähl-Hook (400 ms,
  `on_draw` 150 ms, Start 2 s). Geladen werden nur `base`, `string`, `table`, `math`, `utf8` und `coroutine`;
  `io`, `package` und die Debug-Bibliothek fehlen, `load`, `loadfile`, `dofile`, `require` und `collectgarbage` sind
  entfernt. `os` bietet nur die Zeitfunktionen `time`, `date` und `clock`.
- **Ereignisse** werden aus der UI-Schleife verteilt: `on_tick` jede Sekunde, `on_draw`/`on_face` beim Zeichnen,
  Antworten von HTTP und Audio sobald sie da sind. `ui.*` ist nur während `on_draw`/`on_face` erlaubt.
- **Fehler:** Fehlermeldungen landen im Widget-Protokoll; nach 8 Fehlern in Folge wird das Widget angehalten.
- **Schema 1** (JSON-Seiten) braucht kein Lua; die Bausteine (Zähler, Stoppuhr, Kalender, Uhr, Datum, Text, Ablauf)
  sind in C++ umgesetzt ([`ui/wview.cpp`](../firmware/src/ui/wview.cpp)).

## Weboberfläche

[`kernel/web.cpp`](../firmware/src/kernel/web.cpp) liefert die Weboberfläche ([`firmware/web/index.html`](../firmware/web/index.html))
gzip-komprimiert aus dem Flash und stellt die REST-API bereit. Die HTML-Dateien werden beim Build von
[`tools/build_webui.py`](../tools/build_webui.py) zusammen mit den Beispiel-Widgets in `generated/webui.h` gepackt.
Alle Endpunkte stehen in [API.md](API.md).

## Sicherheit

- **Geräteseite:** optional per HTTP-Basic-Auth geschützt (Benutzer `kumi`). Schreibende Aufrufe brauchen zusätzlich
  den Header `X-Kumi-Action: 1`; eine fremde Webseite kann ihn ohne CORS-Freigabe nicht mitsenden (Schutz vor CSRF).
  Die Verbindung ist unverschlüsseltes HTTP im Heimnetz.
- **Ansichtsseite `/a`** ist ohne Anmeldung erreichbar; sie enthält keine Daten – die stehen nur im `#`-Teil des Links,
  der nie an einen Server übertragen wird.
- **Widgets** laufen in einer Sandbox: kein Dateisystem, keine GPIOs, kein beliebiges Netzwerk. HTTPS nur zu Hosts aus
  `permissions.hosts`, erst nach Freigabe durch den Nutzer, mit Zertifikatsprüfung, ohne Weiterleitungen.
  Mikrofon und Lautsprecher ebenfalls nur nach Freigabe. Streams nur zu Adressen, die in den Einstellungen des Widgets
  stehen.
- **Geheimnisse** (`"type": "secret"`) verlassen das Gerät nie im Klartext: Widgets sehen nur `{{secret.key}}`, ersetzt
  wird erst im Header einer HTTPS-Anfrage an einen freigegebenen Host.
- **Einrichtungs-WLAN:** WPA2 mit zufälligem Passwort pro Gerät; läuft nur, solange keine WLAN-Verbindung besteht.
- **Firmware-Updates** über WLAN sind durch das Passwort der Geräteseite geschützt (falls gesetzt).
  Sicherungen (`./kumi backup`) enthalten den kompletten Flash inklusive WLAN-Passwort.

## Diagnose und Stabilität

- **Herzschlag** alle 5 s im Protokoll: Bildrate, Zeichen- und Übertragungszeit, freier Speicher, aktueller Schritt der
  UI-Schleife.
- **Watchdog:** Hängt die UI-Schleife länger als 5 s, startet das Gerät neu (mit Backtrace im Protokoll). Der
  Leerlauf-Wächter von Kern 0 ist bewusst aus, weil TLS-Handshakes dort mehrere Sekunden rechnen dürfen.
- **Absturzschleife:** Nach drei Abstürzen in Folge startet KumiOS im abgesicherten Modus ohne Widgets.
- **Werkzeuge:** serielle Konsole und Debug-Endpunkte (siehe [API.md](API.md)), `./kumi monitor`, `./kumi screenshot`.
