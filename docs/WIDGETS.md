# Widgets für KumiOS – Entwicklerhandbuch

> Stand: KumiOS 1.2.0. Was die mitgelieferten Widgets können, steht im [Widget-Katalog](WIDGET-KATALOG.md).

Ein Widget ist eine eigene Seite auf dem Display. Es gibt zwei Arten:

| | Schema 1 – JSON-Seite | Schema 2 – Lua-Programm |
|---|---|---|
| Dateien | `widget.json` | `widget.json` + `main.lua` |
| Inhalt | fertige Bausteine: Zähler, Stoppuhr, Kalender, Uhr, Datum, Text, Ablauf | beliebige Logik, Internet, Audio, eigene Grafik |
| Start | sofort aktiv | aktiv, sobald benötigte Zugriffe freigegeben sind |

Beide Formate sind **kompatibel mit Kumiki-Widgets** – ZIPs aus der Kumiki-Widget-Werkstatt lassen sich direkt installieren.
KumiOS erweitert das Format (unten mit **KumiOS** markiert); solche Widgets laufen dann nur auf KumiOS.

## Schnellstart

```bash
./kumi widget new "Mein Widget"
./kumi widget test widgets/mein-widget
./kumi widget install widgets/mein-widget
./kumi widget log meine.mein-widget
```

Oder im Browser: `http://kumios.local` → **Widget-Studio** → Vorlage wählen → **Auf Gerät installieren** (⌘S).

---

## widget.json

```json
{
  "schema": 2,
  "id": "meine.wetter",
  "name": "Wetter",
  "version": "1.0.0",
  "theme": "system",
  "accent": "#F7C78B",
  "lightAccent": "#B45309",
  "icon": "partly_cloudy_day",
  "subtitle": "Daten: Open-Meteo",
  "entry": "main.lua",
  "display": { "source": "script" },
  "buttons": [{ "label": "Neu laden", "icon": "refresh" }],
  "permissions": { "hosts": ["api.open-meteo.com"] },
  "settings": [
    { "key": "city", "label": "Ort", "type": "text", "default": "Berlin" }
  ]
}
```

| Feld | Pflicht | Bedeutung |
|---|---|---|
| `schema` | ✓ | `1` (JSON-Seite) oder `2` (Lua) |
| `id` | ✓ | 1–40 Zeichen `a–z 0–9 . -`, beginnt mit Buchstaben. Gleiche ID = Update |
| `name` | ✓ | max. 32 Bytes |
| `version` | ✓ | `1.0.0` |
| `display` | ✓ | `{"source": …}` – siehe unten |
| `subtitle` | | Zeile unter dem Namen (max. 56 Bytes) |
| `theme` | | `"dark"` (Standard, immer dunkel) oder `"system"` (folgt Hell/Dunkel des Geräts) |
| `accent`, `lightAccent` | | Akzentfarbe `#RRGGBB` (dunkel / hell). Ohne Angabe: Systemfarbe |
| `buttons` | | bis zu 2 (Kumiki) bzw. **4 (KumiOS)** Buttons `{ "label": "…" }` |
| `icon` | | **KumiOS:** Material-Symbol-Name für Kopfzeile und Hinweise (Liste unten) |
| `description`, `author` | | **KumiOS:** Infos für die Weboberfläche |
| `entry` | Schema 2 | immer `"main.lua"` |
| `permissions` | | `{"hosts": [...], "microphone": true, "speaker": true}` |
| `settings` | | bis zu 12 Einstellungen (Kumiki: 8) |
| `requires` | | **KumiOS:** `["speaker"]` oder `["microphone"]` – das Widget erscheint nur, wenn die Hardware vorhanden ist (Lautsprecher wird beim Start erkannt) |

### Einstellungen

```json
{ "key": "token", "label": "API-Token", "type": "secret" }
{ "key": "unit",  "label": "Einheit",   "type": "select", "options": ["Celsius", "Fahrenheit"], "default": "Celsius" }
{ "key": "count", "label": "Anzahl",    "type": "number", "min": 1, "max": 10, "default": 3 }
{ "key": "sound", "label": "Ton an",    "type": "boolean", "default": true }
{ "key": "name",  "label": "Name",      "type": "text", "default": "Welt" }
{ "key": "tag",   "label": "Datum",     "type": "date", "default": "2026-12-31" }
{ "key": "sender", "label": "Sender",   "type": "list", "columns": ["Name", "Adresse"], "max": 20,
  "default": [["Deutschlandfunk", "https://st01.sslstream.dlf.de/dlf/01/128/mp3/stream.mp3"]] }
```

`text` und `secret` dürfen bis zu 2048 Zeichen lang sein (**KumiOS 1.2.0**, vorher 512).

`date` (**KumiOS**) zeigt im Browser eine Datumsauswahl; `kumiki.get` liefert `"JJJJ-MM-TT"`.

`list` (**KumiOS**) ist eine Liste, in der der Nutzer im Browser beliebig viele Einträge **hinzufügen und entfernen** kann
(höchstens `max`, Standard 20, maximal 50). `columns` benennt 1–4 Spalten. `kumiki.get` liefert eine Tabelle von
Einträgen, jeder Eintrag eine Tabelle der Spalten: `for _, e in ipairs(kumiki.get("sender")) do print(e[1], e[2]) end`.
Eine `list` zählt als **eine** Einstellung. Mit `"search": "audio"` (zwei Spalten: Name, Adresse) zeigt die Weboberfläche
über der Liste eine **Sender- und Podcast-Suche** (radio-browser.info, nur MP3, und das Apple-Podcast-Verzeichnis);
ein Tipp auf ＋ trägt Name und Adresse ein und speichert.

Werte trägt man im Browser ein: *Widgets → Einstellungen*. `secret`-Werte verlassen das Gerät nie im Klartext:
`kumiki.get("token")` liefert nur den Platzhalter `{{secret.token}}`, der **im Header** einer Anfrage an einen freigegebenen Host ersetzt wird.

---

## Schema 1 – JSON-Seiten

```json
"display": { "source": "counter" },
"initial": 0,
"buttons": [ { "label": "+1", "op": "add", "value": 1 }, { "label": "Null", "op": "reset" } ]
```

| `source` | Buttons (`op`) | Anzeige |
|---|---|---|
| `counter` | `add` (+`value`), `set` (+`value`), `reset` | große Zahl; Startwert `initial` |
| `stopwatch` | `toggle`, `reset` | Zeit mit Fortschrittsring, läuft im Hintergrund weiter |
| `calendar` | `prevMonth`, `nextMonth`, `thisMonth` | Monatsansicht, Wischen blättert |
| `time` | – | Uhrzeit groß |
| `date` | – | Wochentag, Tag, Monat |
| `text` | – | `display.text` |
| `flow` | in `display.steps[].next` mit `to` | Schritt-für-Schritt-Ablauf (bis 12 Schritte) |

```json
"display": { "source": "flow", "steps": [
  { "text": "Bereit?", "next": [{ "label": "Los", "to": 1 }] },
  { "text": "Geschafft!", "next": [{ "label": "Nochmal", "to": 0 }] }
]}
```

---

## Schema 2 – Lua-Programme

`main.lua` (max. 64 KiB, Kumiki: 12 KiB) definiert optionale Ereignis-Funktionen.

### Ereignisse

| Funktion | Wann |
|---|---|
| `on_start()` | Start des Widgets (auch nach Neustart des Geräts) |
| `on_config()` | Einstellungen wurden gespeichert |
| `on_tick()` | ca. jede Sekunde – auch wenn die Seite nicht sichtbar ist |
| `on_open()` | die Seite wurde auf dem Display geöffnet |
| `on_close()` | **KumiOS:** die Seite wurde verlassen (weggewischt) |
| `on_stream(zustand)` | **KumiOS:** dein Radio-/Podcast-Stream hat den Zustand gewechselt (siehe unten) |
| `on_button(i)` | Button `i` (ab 1) |
| `on_http(status, body, err)` | Antwort auf `kumiki.request` (`err` = `nil` bei Erfolg) |
| `on_podcast(url, folgen, titel, err)` | **KumiOS 1.1:** Folgenliste eines Podcasts ist da (Antwort auf `kumiki.podcast`, siehe unten) |
| `on_theme(mode)` | Gerätedesign wechselt (`"light"`/`"dark"`), nur bei `"theme": "system"` |
| `on_record(pcm, level, err)` | Aufnahme fertig (PCM 16 kHz mono s16le, `level` 0–1) |
| `on_play(err)` | Wiedergabe/Ton fertig |
| `on_draw()` | **KumiOS:** eigene Grafik zeichnen (siehe `ui.*`) |
| `on_touch(x, y, art)` | **KumiOS:** Tipp in den Inhaltsbereich (`art` = `"tap"`), Koordinaten relativ zum Inhalt. **Ab 1.1** zusätzlich senkrechtes Wischen: `art` = `"up"` (nach oben gewischt – in einer Liste weiterblättern) bzw. `"down"`, dann mit `x = y = 0` |
| `on_face()` | **KumiOS:** eigene Kachel **unter den Augen** zeichnen (mit `ui.*`). Größen: breit 264 × 96 px (eine Kachel) oder schmal 115 × 96 px (zwei Kacheln); ist die Uhr ausgeblendet, sind die Kacheln 160 px hoch. Mit `ui.width()`/`ui.height()` abfragen und das Layout anpassen – Beispiele: `wetter`, `arbeitszeit`, `radio` |

### Anzeige

| Funktion | |
|---|---|
| `kumiki.show(text)` | großer, zentrierter Text (max. 96 Bytes), Schrift passt sich an |
| `kumiki.text(text, größe, seite)` | langer Text (max. 4 KiB), Größe 1–3, liefert die Seitenzahl; Wischen blättert |
| `kumiki.plot({…})` | Liniendiagramm unter dem Text, bis zu 32 Werte; `{}` blendet aus |
| `kumiki.card(z1, z2, …)` | Karte mit bis zu 6 Zeilen (Zeile 1 groß, Zeile 2 in Akzentfarbe) |
| `kumiki.grid(titel, kacheln)` | Kacheln `{farbe, titel, status, kontext, id}`; Farben: green, yellow, red, blue, teal, gray |
| `kumiki.redraw()` | Seite neu zeichnen (für `on_draw`) |
| `kumiki.notify(text)` | **KumiOS:** Hinweis unten auf dem Display, egal welche Seite offen ist |
| `kumiki.face(titel, wert, icon)` | **KumiOS:** einfache Kachel unter den Augen ohne eigenes Zeichnen; `kumiki.face()` blendet sie aus |
| `kumiki.buttons({"Stopp", "Woche"})` | **KumiOS:** Button-Beschriftungen zur Laufzeit ändern (auch `{label=…, icon=…}`) |

Definiert ein Widget `on_draw`, zeichnet es seinen Inhalt komplett selbst; `show/text/card/grid` werden dann ignoriert.

### Daten & System

| Funktion | |
|---|---|
| `kumiki.get(key)` | Wert einer Einstellung (passender Typ) |
| `kumiki.save(key, wert)` / `kumiki.load(key, standard)` | **KumiOS:** dauerhaft speichern (Text, Zahl, Wahrheitswert, Tabelle; 8 KiB pro Widget) |
| `kumiki.millis()` | Millisekunden seit dem Start |
| `kumiki.time()` | **KumiOS:** `{year, month, day, hour, min, sec, wday (1=Mo), yday, epoch, valid}` |
| `kumiki.address()` | **KumiOS:** Adresse des Kumiki im WLAN, z. B. `"http://192.168.1.20"`, oder `nil` ohne WLAN. Unter `<adresse>/a#…` liegt die Arbeitszeit-Ansicht (ohne Anmeldung; die Daten stehen nur im #-Teil des Links) |
| `os.time()`, `os.time{…}`, `os.date(fmt)`, `os.clock()` | Zeitfunktionen (Gerätezeitzone) |
| `kumiki.theme()` | `"light"` oder `"dark"` |
| `kumiki.mood(name, sek)` / `kumiki.mood()` | Gesichtsausdruck anfordern / lesen: `neugierig froh fokussiert schlaefrig erstaunt skeptisch verspielt` |
| `kumiki.version()` | KumiOS-Version |
| `kumiki.led(r, g, b)` | **KumiOS:** RGB-LED auf der Platine |
| `kumiki.speaker()` | **KumiOS:** ist ein Lautsprecher vorhanden? |
| `print(…)` | ins Widget-Protokoll (Browser bzw. `./kumi widget log`) |

### Internet

```lua
local ok, err = kumiki.request("GET", "https://api.example.com/v1/data?x=" .. kumiki.urlencode(text),
                               nil, { Authorization = "Bearer " .. kumiki.get("token") })
function on_http(status, body, err)
  if err or status ~= 200 then kumiki.show("Fehler"); return end
  local data = kumiki.json(body)
end
```

- nur **HTTPS** (Port 443) zu Hosts aus `permissions.hosts`, nach Freigabe durch dich
- Zertifikate werden geprüft – dafür muss die Uhrzeit synchron sein (passiert automatisch mit WLAN)
- keine Weiterleitungen, Anfrage und Antwort je max. 32 KiB, max. 2 gleichzeitige Anfragen pro Widget
- Hilfen: `kumiki.json(text)`, `kumiki.encode(tabelle)`, `kumiki.urlencode(text)`, `kumiki.base64(bytes)`, `kumiki.unbase64(text)`
- **KumiOS 1.1:** `kumiki.sha256(daten)` liefert die 32 Bytes des SHA-256-Hashes, `kumiki.random(n)` n zufällige Bytes
  (1–64) aus dem Hardware-Zufallsgenerator – z. B. für OAuth mit PKCE ohne Client-Secret (Beispiel: `widgets/examples/spotify`)

### Audio (Berechtigung `speaker` / `microphone`)

`kumiki.tone(hz, ms)` (60–4000 Hz, 20–1000 ms) · `kumiki.play(pcm)` (bis 32 000 Bytes) · `kumiki.record(ms)` (50–1000 ms).
Alle liefern `true` oder `nil, fehler`; das Ergebnis kommt über `on_play` / `on_record`.

`kumiki.volume()` liefert die Systemlautstärke (0–100), `kumiki.volume(v)` stellt sie ein (**KumiOS**).

### Radio & Podcasts (KumiOS, Berechtigung `speaker`)

KumiOS streamt MP3 aus dem Internet über den Lautsprecher – Internetradio, einzelne MP3-Dateien, Playlists
(`.m3u`/`.pls`) und Podcast-Feeds (RSS: `kumiki.stream` spielt die neueste Folge; mit `kumiki.podcast` gibt es alle). Weiterleitungen und Songtitel (ICY)
werden unterstützt. AAC, Ogg und HLS (`.m3u8`-Segmente) gehen nicht – die meisten Sender bieten zusätzlich MP3 an.

| Funktion | |
|---|---|
| `kumiki.stream(url, name, opts)` | Stream starten. **Die Adresse muss in den Einstellungen des Widgets stehen** (vom Nutzer eingetragen oder als `default`, auch als Zelle einer `list`) – so entscheidest immer du, was abgespielt wird. Ebenfalls erlaubt: Folgen-Adressen, die `kumiki.podcast` für einen solchen Feed geliefert hat. **Ab 1.1** optional `opts = { at = byte, title = "…", date = "…" }`: ab Byte-Position `at` starten (zum Weiterhören, Wert aus `stream_info().byte`), Titel und Datum der Folge für die Anzeige |
| `kumiki.podcast(feed)` | **KumiOS 1.1:** Folgenliste eines Podcast-Feeds laden (Adresse aus den Einstellungen). Das Ergebnis kommt über `on_podcast(url, folgen, titel, err)`: `folgen` ist eine Liste `{ id, title, date, url, dur }` (neueste zuerst, höchstens 100; `id` ist eine feste Kennung aus der GUID, `dur` die Länge in Sekunden oder 0), `titel` der Name des Podcasts. Es läuft immer nur eine Abfrage je Widget |
| `kumiki.stream_pause()` · `kumiki.stream_resume()` | Pause/Weiter – Podcasts laufen an derselben Stelle weiter |
| `kumiki.stream_stop()` | beenden |
| `kumiki.stream_info()` | Tabelle: `state` (`idle`, `connecting`, `buffering`, `playing`, `paused`, `error`), `mine`, `url`, `name`, `station`, `title`, `date` (Podcast-Folge), `error`, `live`, `pos`, `dur` (Sekunden), `kbps`, `buffer` (%); **ab 1.1** `byte` (aktuelle Position in der Datei, für `opts.at`) und `ended` (`true`, wenn die Folge bis zum Ende gespielt wurde) |

Es gibt einen Stream für das ganze Gerät; er läuft weiter, wenn du die Seite wechselst (`on_close` kann ihn anhalten),
und endet, wenn das Widget deaktiviert oder gelöscht wird. Töne, Timer-Klingeln und Aufnahmen haben Vorrang: der
Stream pausiert dann. Beispiel: `widgets/examples/radio` (Folgenliste mit gespeichertem Fortschritt je Folge).

```lua
-- Folgen laden, die neueste ab der gespeicherten Stelle spielen, beim Pausieren die Stelle merken
local folge
function on_start() kumiki.podcast(kumiki.get("feed")) end
function on_podcast(url, folgen, titel, err)
  if err then print(err) return end
  folge = folgen[1]
  kumiki.stream(folge.url, titel, { at = kumiki.load(folge.id, 0), title = folge.title, date = folge.date })
end
function on_stream(zustand)
  local i = kumiki.stream_info()
  if zustand == "paused" and folge and i.byte > 0 then kumiki.save(folge.id, i.byte) end
end
```

### Eigene Grafik – `ui.*` (KumiOS, nur in `on_draw`)

Koordinaten beginnen oben links im Inhaltsbereich (ca. 284 × 270 px mit einem Button, 284 × 342 px ohne Buttons).

**Buttons:** bis zu zwei stehen nebeneinander, drei oder vier in zwei Reihen. Enthält die Liste Symbol-Knöpfe ohne
Text (`{ label = "", icon = "skip_next" }`), stellt KumiOS alle in **eine** Reihe, sofern sie hineinpassen
(z. B. ⏮ · Abspielen · ⏭). Hervorgehoben wird der erste Button mit Text.

| Funktion | |
|---|---|
| `ui.width()`, `ui.height()` | Größe der Zeichenfläche |
| `ui.clear(farbe)` | Fläche füllen |
| `ui.rect(x, y, w, h, farbe, radius, alpha)` | Rechteck, optional abgerundet und transparent (0–255) |
| `ui.frame(x, y, w, h, farbe, radius, dicke)` | Rahmen |
| `ui.circle(x, y, r, farbe, alpha)` | Kreis |
| `ui.ring(x, y, r, dicke, farbe, von, bis)` | Ring/Bogen in Grad (0 = oben, im Uhrzeigersinn), runde Enden |
| `ui.line(x1, y1, x2, y2, dicke, farbe)` | Linie |
| `ui.bar(x, y, w, h, anteil, farbe)` | Fortschrittsbalken (0–1) |
| `ui.qr(text, cx, cy, groesse)` | **KumiOS:** QR-Code (schwarz auf weiß, mittig bei cx/cy, höchstens `groesse` Pixel breit). Liefert die Modulgröße in Pixeln oder `nil, fehler`. Für gut scanbare Codes ≤ ~500 Byte Text bei 250 px (≥ 3 px pro Modul); Tipp: Kameras machen aus reinem Text oft eine Websuche – besser einen Link kodieren: eine Webadresse (z. B. `kumiki.address() .. "/a#…"`, siehe Arbeitszeit-Widget) oder `mailto:empfaenger@…?subject=…&body=…` – ohne Empfänger bieten iPhones nur „Kontakt hinzufügen“ an |
| `ui.text(x, y, text, größe, farbe, ausrichtung)` | `y` = Oberkante; liefert Breite |
| `ui.textbox(x, y, breite, text, größe, farbe, ausrichtung, maxZeilen, zeichnen)` | umbrechender Text; liefert Höhe. Mit `zeichnen = false` wird nur gemessen (zum Zentrieren) |
| `ui.textwidth(text, größe)` | Breite messen |
| `ui.icon(name, x, y, größe, farbe)` | Material-Symbol zentriert auf (x, y); Größe 24, 32 oder 64 |
| `ui.rgb(r, g, b)` | Farbe als Zahl |
| `ui.animate(true/false)` | `on_draw` fortlaufend (~30 fps) aufrufen |
| `ui.reduced()` | **KumiOS:** `true`, wenn „Bewegung reduzieren“ an ist – dann bitte ruhig darstellen |

**Schriftgrößen:** `"xs"` 13 px · `"s"` 16 px · `"sb"` 16 px fett · `"m"` 20 px · `"l"` 28 px · `"xl"` 40 px · `"num"` 72 px (nur Ziffern und `:.,-+%° /`) · `"huge"` 112 px (nur Ziffern …). Alle Schriften enthalten Umlaute und gängige Sonderzeichen.

**Farben:** `"accent"`, `"text"`, `"muted"`, `"faint"`, `"bg"`, `"surface"`, `"surface2"`, `"border"`, `"good"`, `"warn"`, `"bad"`, `"blue"`, `"teal"`, `"white"`, `"black"`, `"#RRGGBB"` oder `ui.rgb(…)`. Die Namen passen sich automatisch an Hell/Dunkel an.

```lua
local p = 0
function on_tick() p = (p + 0.05) % 1; kumiki.redraw() end
function on_draw()
  local w, h = ui.width(), ui.height()
  ui.ring(w/2, h/2, 90, 12, "surface2")
  ui.ring(w/2, h/2, 90, 12, "accent", 0, p * 360)
  ui.text(w/2, h/2 - 20, math.floor(p * 100) .. "%", "l", "text", "center")
end
```

### Kacheln unter den Augen

**Jedes** aktive Widget kann als Kachel direkt auf dem Gesicht erscheinen. Ohne eigene Kachel zeigt KumiOS automatisch eine Kurzansicht (z. B. den Text von `kumiki.show`, die Uhrzeit, die Kalenderwoche). Eine eigene Kachel bekommst du mit `on_face()` (selbst zeichnen) oder `kumiki.face(…)` (Titel, Wert, Icon).
Ob es dort angezeigt wird, entscheidet der Benutzer: *Einstellungen → Gesicht → Unter den Augen*, langer Druck auf das Widget oder im Browser.
Antippen der Kachel öffnet die Widget-Seite. Die Kachel wird jede Sekunde neu gezeichnet.

```lua
local start = os.time()
function on_face()
  local w, h = ui.width(), ui.height()
  ui.text(0, 2, "Seit dem Start", "xs", "muted")
  ui.text(0, 24, os.date("!%H:%M", os.time() - start), w > 200 and "xl" or "l", "text")
end
```

Einfacher ohne Zeichnen: `kumiki.face("Wasser", "5 Gläser", "water_drop")`.
Vollständige Beispiele: `widgets/examples/arbeitszeit` (Kachel mit Status, Zeit und Woche), `wetter` und `radio`.
Alle mitgelieferten Widgets sind im [Widget-Katalog](WIDGET-KATALOG.md) beschrieben.

### Icons

`sunny partly_cloudy_day cloud rainy snowing thunderstorm foggy ac_unit air humidity_percentage umbrella clear_night bedtime water_drop coffee restaurant timer alarm schedule calendar_month celebration star favorite mood self_improvement directions_walk fitness_center book school work task_alt newspaper music_note headphones podcasts radio casino toys pets eco rocket_launch sports_esports lightbulb code terminal savings trending_up trending_down public location_on router memory battery_full bolt home settings tune notifications lock key person edit delete check check_circle close add remove refresh sync play_arrow pause stop skip_next skip_previous volume_up volume_off mic link download upload info help warning error visibility apps widgets …`
(vollständig: `firmware/src/gfx/icons.h`; weitere lassen sich in `tools/fontgen.py` ergänzen)

### Grenzen

| | |
|---|---|
| Speicher pro Widget | 384 KiB |
| Rechenzeit pro Ereignis | 400 ms (`on_draw`: 150 ms, Start: 2 s) – danach Abbruch mit Fehlermeldung |
| Widgets | 16 installiert |
| Sandbox | keine Datei-, Netzwerk- oder GPIO-Zugriffe außer über die API; kein `load`/`require`/Bytecode |

Nach 8 Fehlern in Folge wird ein Widget angehalten; auf dem Display antippen startet es neu.

---

## Testen auf dem Mac

`./kumi widget test <ordner>` prüft das Manifest, kompiliert `main.lua` mit echtem Lua 5.4 und spielt alle Ereignisse
(inkl. Netzwerkfehler und leerer Antworten) gegen eine nachgebaute Geräte-API durch. So fallen Tippfehler und
`nil`-Fehler auf, bevor das Widget aufs Gerät kommt.

## Weboberflächen-API

Alle schreibenden Aufrufe brauchen den Header `X-Kumi-Action: 1` (oder `X-Buddy-Action: 1` wie bei Kumiki).

| Methode | Pfad | |
|---|---|---|
| GET | `/api/widgets` | Liste |
| GET | `/api/widgets/get?id=` | Details inkl. Einstellungen und Protokoll |
| GET | `/api/widgets/file?id=&name=` | Datei lesen |
| POST | `/api/widgets/install` | Multipart-Feld `file` (ZIP) **oder** JSON `{"files": {"widget.json": "…", "main.lua": "…"}}` |
| POST | `/api/widgets/enable` | `id`, `enabled`, optional `grant` |
| POST | `/api/widgets/config` | `{"id": "…", "values": {…}}` |
| POST | `/api/widgets/open` · `/remove` · `/button` · `/order` | |
| GET | `/api/status` · `/api/screenshot` | Status · Bildschirmfoto (BMP) |
| POST | `/api/settings` · `/api/mood` · `/api/ota` · `/api/restart` | |
| POST | `/api/stream` | `{"action": "pause" \| "resume" \| "stop"}` – laufendes Radio/Podcast steuern (Zustand steht in `/api/status` unter `stream`) |
