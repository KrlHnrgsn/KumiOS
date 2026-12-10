# Changelog

Alle nennenswerten Änderungen an KumiOS stehen in dieser Datei.
Das Format folgt [Keep a Changelog](https://keepachangelog.com/de/1.1.0/), die Versionsnummern folgen
[Semantic Versioning](https://semver.org/lang/de/). Die Firmware-Version steht in `firmware/src/config.h`
(`KUMIOS_VERSION`), jedes Widget hat seine eigene Version in seiner `widget.json`.

## [1.2.0] – 2026-12-11

### Neu: AirPlay-Lautsprecher

- Der Kumiki erscheint auf **iPhone, iPad und Mac als AirPlay-Lautsprecher** (unter seinem Gerätenamen). Ton aus
  jeder App – Spotify, Musik, Podcasts, YouTube im Browser – kommt dann aus dem eingebauten Lautsprecher.
- Verschlüsselte Übertragung (AirPlay 1 / RAOP, Apple Lossless), Lautstärke und Titelanzeige vom sendenden Gerät,
  verlorene Pakete werden nachgefordert, die Taktabweichung zwischen Sender und Kumiki wird ausgeglichen.
- Radio/Podcast und AirPlay teilen sich den Lautsprecher: Was zuletzt gestartet wird, spielt. Wecker- und Timer-Töne
  haben weiterhin Vorrang.
- In der Weboberfläche: Schalter *Einstellungen → Anzeige & Ton → AirPlay-Lautsprecher* und die Karte *Wiedergabe*
  zeigt, von welchem Gerät gerade gespielt wird. `/api/status` liefert dazu `airplay`.
- Mit Spotify: Auf dem Handy oder Mac bei den Geräten **AirPlay → KumiOS** wählen – so spielt Spotify über den
  Kumiki-Lautsprecher, das Spotify-Widget bleibt die Fernbedienung.

### Spotify 1.1.0

- **Lautstärke** des Geräts, auf dem Spotify spielt (− / + oder auf den Balken tippen); Geräte ohne Fernsteuerung der
  Lautstärke (z. B. iPhone) werden erkannt.
- **Gerät wählen:** „Ton: …“ antippen zeigt alle Spotify-Geräte, ein Tipp schaltet die Wiedergabe dorthin. Die Wahl
  bleibt bestehen, auch wenn Spotify von sich aus ein anderes verbundenes Gerät als Lautsprecher nimmt.

### Behoben

- **Radio knisterte/hakte kurz:** Der Puffer der Tonausgabe fasste nur ~30 ms; verzögerte sich der MP3-Decoder kurz
  (WLAN, Display), lief er leer. Jetzt liegt ein Tonpuffer von ~340 ms dazwischen, den ein eigener Task mit hoher
  Priorität ausspielt – keine Aussetzer mehr, auch bei viel Bewegung auf dem Display.
- Die Tonausgabe merkt sich, welcher Task sie gerade benutzt; beim Wechsel zwischen Radio und AirPlay kann der eine
  dem anderen den Lautsprecher nicht mehr umstellen oder abschalten.
- Die Antwort-Adresse der Spotify-Anmeldung ließ sich nicht speichern („zu lang“): Text-Einstellungen von Widgets
  dürfen jetzt bis zu 2048 statt 512 Zeichen lang sein.
- Spotify: Der Abspielen/Pause-Knopf zeigte nicht immer den echten Zustand.
- Das Entwickler-Protokoll zeigt beim Radio alle 10 s Decoder-Last, Füllstand der Puffer, Aussetzer und
  Dekodierfehler.

## [1.1.0] – 2026-12-10

### Radio 2.0.0: Podcasts mit Folgenliste und Weiterhören

- **Liste aller Folgen:** Bei einem Podcast öffnet ein Tipp auf die Seite die Folgenliste (bis zu 100, neueste zuerst –
  auch bei Feeds, die die älteste Folge zuerst liefern). Blättern per Wischen oder ⌃/⌄, Tipp auf eine Folge spielt sie.
- **Fortschritt je Folge:** Neu, angefangen (mit Restzeit und Balken), gehört oder läuft. Die Position wird beim
  Pausieren, Wechseln und Verlassen der Seite sowie alle 15 s gespeichert und übersteht Neustarts und Updates.
- **Weiterhören:** Angefangene Folgen starten an der gespeicherten Stelle; „Abspielen“ setzt die zuletzt gehörte,
  noch nicht fertige Folge fort, sonst die neueste.
- **YouTube-Links** zeigen einen verständlichen Hinweis, warum sie nicht abspielbar sind, statt eines Fehlers.

### Neues Widget: Spotify 1.0.0

- **Fernbedienung für Spotify:** Playlists und Titellisten auf dem Kumiki, Abspielen eines Titels in seiner Playlist,
  Zurück/Abspielen/Pause/Weiter, aktueller Titel mit Fortschritt und Gerät, eigene Kachel unter den Augen.
- Wiedergabe über **Spotify Connect** auf Handy, Computer oder Lautsprecher (Spotify erlaubt kein Abspielen auf
  fremder Hardware). Ist kein Gerät aktiv, wählt das Widget das zuletzt benutzte bzw. ein verfügbares Gerät.
- Anmeldung per **OAuth mit PKCE** über eine eigene Spotify-Developer-App (nur Client-ID, kein Secret): QR-Code scannen,
  Antwort-Adresse in die Einstellungen kopieren. Gespeichert wird nur das Refresh-Token, auf dem Gerät.
- Nutzt die seit Februar 2026 gültigen Spotify-Endpunkte (`/playlists/{id}/items`); braucht Spotify Premium.

### Widget-API

- `kumiki.podcast(feed)` und Ereignis `on_podcast(url, folgen, titel, err)`: Folgenliste eines Podcast-Feeds
  (Kennung, Titel, Datum, Adresse, Länge). Der Feed wird auf dem Gerät gestreamt ausgewertet (auch große Feeds),
  über dieselbe Netzwerk-Warteschlange wie `kumiki.request`. Folgen-Adressen eines eingetragenen Feeds dürfen gestreamt werden.
- `kumiki.stream(url, name, { at, title, date })`: Start ab einer Byte-Position (HTTP-Range), Titel und Datum der Folge.
- `kumiki.stream_info()` liefert zusätzlich `byte` (Position in der Datei) und `ended` (bis zum Ende gespielt).
- `on_touch(0, 0, "up" | "down")` für senkrechtes Wischen auf eigenen Lua-Seiten (z. B. Listen).
- `kumiki.sha256(daten)` und `kumiki.random(n)` (Hardware-Zufall), z. B. für OAuth-PKCE.
- Neue Symbole: `queue_music`, `library_music`, `devices`, `replay`, `login`, `smartphone`.

### Werkzeuge

- `tools/widget_check.py` kennt die neuen Funktionen und spielt bei Podcast-Widgets Folgenliste, Blättern und Antippen durch.

## [1.0.0] – 2026-12-10

Erste öffentliche Version: KumiOS ersetzt die Original-Firmware des Kumiki (Hosyond/LCDwiki ES3C35P,
ESP32-S3 N16R8) durch ein eigenes, quelloffenes System.

### Installation & Werkzeuge

- **Portabler Installer** `firmware/dist/KumiOS-Installer.html`: eine einzige HTML-Datei mit Firmware, Flash-Werkzeug
  (esptool-js) und allen Beispiel-Widgets. Läuft ohne Installation in Chrome/Edge unter Windows, macOS, Linux und ChromeOS.
  - Neu installieren (Gerät komplett löschen) oder Aktualisieren (WLAN, Einstellungen und Widgets bleiben).
  - Optionale Sicherung des kompletten Flash-Inhalts (16 MB) vor der Installation, z. B. des Original-Kumiki-Systems.
  - Widgets auswählen, eigene Widget-ZIPs per Drag & Drop hinzufügen, WLAN direkt mit einrichten.
  - Robuste Gerätesuche: Filter für Espressif und gängige USB-Seriell-Wandler, Knopf „Alle Anschlüsse zeigen“,
    verständliche Fehlermeldungen (gesperrter Serial-Zugriff, Ladekabel, Download-Modus).
  - Schutz vor Verwechslung: Die Bauvorlage (`tools/installer_vorlage.html.in`) erkennt sich selbst und erklärt,
    welche Datei stattdessen zu öffnen ist; ein Startcheck meldet, falls JavaScript nicht vollständig geladen wurde.
- **Kommandozeilenwerkzeug `./kumi`** für macOS und Linux, richtet sich beim ersten Start selbst ein (Python-Umgebung in `.venv`):
  `flash`, `build`, `ota`, `monitor`, `backup`, `restore`, `screenshot`, `doctor`, `installer` und `widget new|test|pack|install|log`.
- **Doppelklick-Installer** `KumiOS installieren.command` für den Finder.
- `./kumi flash` fragt bei der Erstinstallation nach Sicherung und vollständigem Löschen; mit
  `--widgets` und `--wifi`/`--wifi-pass` werden Widgets und WLAN gleich mit eingerichtet.
- `./kumi widget install` überträgt Widgets über WLAN als ZIP (auch große Widgets) oder mit `--usb` über die serielle Konsole.
- Build entfernt lokale Pfade (Home-Ordner) aus der Firmware (`tools/build_paths.py`).

### System

- Eigener **ST77922-Treiber** (QSPI, 40 MHz, DMA-Doppelpuffer, nur geänderte Zeilen werden übertragen),
  Framebuffer 320 × 480 RGB565 im PSRAM.
- **Zuverlässiger Display-Start** beim Einstecken: Software-Reset des Panels vor der Initialisierung, Wartezeit nach
  Kaltstart/Brownout, bis zu vier Initialisierungsversuche, Prüfung des Power-Mode-Registers.
- **Selbstheilung des Displays**: Alle 3 s wird der Panel-Zustand geprüft; ist das Panel ausgefallen, wird es neu
  initialisiert und komplett neu gezeichnet.
- Hintergrundbeleuchtung per PWM; auch 100 % Helligkeit wird beim Start zuverlässig gesetzt.
- Kapazitiver Touch (I²C 0x55) mit Tippen, Halten, Wischen und Ziehen.
- Audio über ES8311 mit Verstärker; **automatische Lautsprecher-Erkennung** beim Start (kurzer, leiser Ton, das Mikrofon
  hört mit) – manuell überschreibbar.
- **Radio- und Podcast-Engine**: MP3-Streams, `.m3u`/`.pls`-Playlists, Podcast-Feeds (RSS, neueste Folge),
  Weiterleitungen, ICY-Titel, Pause mit Fortsetzen an derselben Stelle bei Podcasts.
- WLAN mit Einrichtung per QR-Code (eigener Zugangspunkt `KumiOS-XXXX` mit Captive Portal), mDNS (`kumios.local`),
  Zeitsynchronisation per NTP, Zeitzonen.
- Zufälliges, pro Gerät gespeichertes Passwort für den Einrichtungs-Zugangspunkt (wird nach Werkseinstellungen neu erzeugt).
- Firmware-Updates über WLAN (OTA, zwei App-Partitionen).
- **Absturzschutz**: Watchdog für die Oberfläche (5 s), Protokoll der hängenden Stelle; nach drei Abstürzen in Folge
  startet KumiOS im abgesicherten Modus ohne Widgets. Abgesicherter Modus auch manuell (BOOT beim Einstecken halten).
- Serielle Diagnose-Konsole (`KUMI …`-Befehle) und Entwickler-Protokoll mit Herzschlag (Bildrate, Zeiten, Speicher).

### Oberfläche

- **Lebendiges Gesicht** in sechs Stilen (Klassisch, Knopfaugen, Pixel, Minimal, Roboter, Katze) mit Blinzeln,
  Blickbewegung, sieben Stimmungen und automatischem Stilwechsel (10 Minuten, stündlich, täglich).
- Die Augen folgen dem Finger; Antippen freut das Gesicht; nachts wird es schläfrig.
- Bis zu zwei **Widget-Kacheln unter den Augen**, optional mit Uhrzeit und Datum.
- **Kontrollzentrum** (von oben wischen): Helligkeit, Lautstärke, Design, Nachtmodus, Töne, Widgets, Einstellungen.
- Einstellungen auf dem Gerät: WLAN, Anzeige, Ton, Datum & Uhrzeit, Gesicht, Widgets, Über KumiOS, System.
- Hell/Dunkel/Automatisch, frei wählbare Akzentfarbe, Nachtmodus mit Zeitfenster, Rückkehr zum Gesicht nach Inaktivität.
- **Bewegung reduzieren**: keine Animationen, ruhiges Gesicht, Seiten wechseln sofort.
- Geglättete Grafik mit Inter-Schrift und Material-Symbolen, weiche Seitenübergänge.

### Weboberfläche

- Erreichbar unter `http://kumios.local` mit Live-Bildschirm, Stimmungen, Schnelleinstellungen und optionalem Passwortschutz.
- Widgets: installieren (Beispiele mit einem Klick oder ZIP), aktivieren, sortieren, einstellen, Zugriffe freigeben,
  Protokoll ansehen, löschen.
- **Widget-Studio**: Lua-Editor mit Vorlagen, Installieren mit ⌘S, Live-Protokoll, ZIP-Export, Funktionsreferenz.
- Karte *Wiedergabe* mit Pause, Stopp und Lautstärke, solange Radio oder ein Podcast läuft.
- **Listen-Einstellungen** mit Hinzufügen/Entfernen von Einträgen und eingebauter **Sender- und Podcast-Suche**
  (radio-browser.info, Apple-Podcast-Verzeichnis) mit Hörprobe.
- Ansichtsseite `/a` für Arbeitszeit-Pakete (ohne Anmeldung, die Daten stehen nur im Link).
- System: Firmware-Update über WLAN, Neustart, Werkseinstellungen, Entwickler-Protokoll.

### Widget-System

- Kompatibel mit Kumiki-Widgets: JSON-Seiten (Schema 1) und Lua-Programme (Schema 2) inkl. `kumiki.*`-API.
- Lua 5.4 in einer Sandbox: eigener Lua-Zustand pro Widget, 384 KiB Speicher, Rechenzeitlimit pro Ereignis,
  HTTPS nur zu freigegebenen Hosts mit Zertifikatsprüfung, Geheimnisse nur als Platzhalter.
- KumiOS-Erweiterungen: eigene Grafik (`on_draw`, `ui.*`), Touch (`on_touch`), Kacheln unter den Augen (`on_face`,
  `kumiki.face`), dauerhafter Speicher (`kumiki.save`/`load`, 8 KiB), Hinweise (`kumiki.notify`), bis zu vier Buttons
  mit Icons, Zeitfunktionen, RGB-LED, Lautstärke, Streams (`kumiki.stream*`, `on_stream`), QR-Codes (`ui.qr`),
  Geräteadresse (`kumiki.address`), Hardware-Voraussetzungen (`requires`), Einstellungstypen `date` und `list`.
- Widget-Prüfer `./kumi widget test`: echtes Lua 5.4 mit nachgebauter Geräte-API, spielt alle Ereignisse durch und
  erkennt z. B. `ui.*`-Aufrufe außerhalb von `on_draw`.

### Widgets

- **Arbeitszeit 3.2.0** – Arbeit und Pausen zählen hoch (ohne Sollzeit), platzsparende Speicherung (13 Zeichen pro
  Sitzung), Pakete per QR-Code, Ansichtsseite mit Kopieren/E-Mail/Excel, Paketliste, Alles löschen, Wochenansicht.
- **Atempause 2.0.1** – startet beim Öffnen, Rhythmus einstellbar.
- **Countdown 2.0.0** – bis zu fünf Termine, jährliche Wiederholung.
- **Kalender 2.0.0** – Monatsansicht mit Kalenderwochen.
- **Radio 1.2.0** – eigene Liste mit bis zu 20 Sendern/Podcasts, Suche im Browser, Lautstärke am Gerät.
- **Stoppuhr 1.0.0** – läuft im Hintergrund weiter.
- **Timer 1.0.0** – Kurzzeitwecker mit drei Wecktönen.
- **Tischuhr 2.0.0** – digital oder analog.
- **Wetter 2.1.0** – Open-Meteo ohne API-Schlüssel, inklusive „wann regnet es“.

### Behoben (während der Entwicklung von 1.0.0)

- Display blieb nach dem Einstecken dunkel, wenn die Helligkeit auf 100 % stand.
- Radio: Fehler „ui.* ist nur in on_draw() erlaubt“ beim Ändern der Lautstärke.
- Installer: Knöpfe ohne Funktion, wenn die Bauvorlage statt des fertigen Installers geöffnet wurde;
  Fehler „Flash-Werkzeug wurde nicht geladen“.
- `./kumi widget install` über WLAN scheiterte bei größeren Widgets mit „Datei zu groß“.
- Arbeitszeit-QR-Code öffnete eine Websuche bzw. „Kontakt hinzufügen“ statt der Zeiten.

[1.2.0]: CHANGELOG.md#120--2026-12-11
[1.1.0]: CHANGELOG.md#110--2026-12-10
[1.0.0]: CHANGELOG.md#100--2026-12-10
