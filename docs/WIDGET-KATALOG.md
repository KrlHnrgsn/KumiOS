# Widget-Katalog

> Stand: KumiOS 1.0.0. Alle Widgets liegen im Quellcode unter [`widgets/examples/`](../widgets/examples/) und sind im
> Installer und in der Weboberfläche (*Widgets → Beispiele*) enthalten. Wie man eigene Widgets schreibt, steht in
> [WIDGETS.md](WIDGETS.md).

| Widget | Version | Art | Braucht | Kachel unter den Augen |
|---|---|---|---|---|
| [Arbeitszeit](#arbeitszeit) | 3.2.0 | Lua | – | eigene (Status, Zeit, Woche) |
| [Atempause](#atempause) | 2.0.1 | Lua | – | eigene |
| [Countdown](#countdown) | 2.0.0 | Lua | – | eigene (nächster Termin) |
| [Kalender](#kalender) | 2.0.0 | JSON-Seite | – | Kalenderwoche |
| [Radio](#radio) | 1.2.0 | Lua | Lautsprecher | eigene (Sender, Titel) |
| [Stoppuhr](#stoppuhr) | 1.0.0 | JSON-Seite | – | laufende Zeit |
| [Timer](#timer) | 1.0.0 | Lua | Lautsprecher | eigene (Restzeit) |
| [Tischuhr](#tischuhr) | 2.0.0 | JSON-Seite | – | Uhrzeit |
| [Wetter](#wetter) | 2.1.0 | Lua | Internet (Open-Meteo) | eigene (Temperatur, Regen) |

Jedes Widget lässt sich in der Weboberfläche unter *Widgets* einstellen, deaktivieren und löschen. Einstellungen und
gespeicherte Daten bleiben bei Updates des Widgets und von KumiOS erhalten.

---

## Arbeitszeit

**Arbeitszeit und Pausen zählen, speichern und als QR-Code aufs Handy holen.** `kumios.arbeitszeit`, 3.2.0

### Bedienung

| Knopf | Wirkung |
|---|---|
| **Beginnen** | startet die Arbeitszeit |
| **Pause / Weiter** | erscheint während der Arbeit; Pausen werden getrennt gezählt |
| **Beenden** | schließt die Sitzung ab und speichert sie |
| **QR-Code** (Symbol) | schließt das aktuelle **Paket** ab und zeigt es als QR-Code |
| **Pakete** (Symbol) | Liste aller Pakete |

- Die Arbeitszeit zählt einfach hoch, wie die Pause – es gibt **keine Sollzeit**.
- **Antippen** der Anzeige wechselt zwischen *Heute* und der **Wochenansicht** (Balken Mo–So mit Stunden).
- Eine Sitzung, die über Mitternacht läuft, wird automatisch auf beide Tage aufgeteilt.
- Unter den Augen zeigt die Kachel Status (arbeitet/Pause), Zeit und – wenn Platz ist – die Woche.

### Pakete und QR-Code

Ein **Paket** fasst alle Sitzungen seit dem letzten QR-Code zusammen. Ein Druck auf den QR-Knopf:

1. schließt eine laufende Sitzung in das Paket ab (sie läuft danach ohne Unterbrechung im nächsten Paket weiter),
2. speichert das Paket mit Datum und Uhrzeit,
3. zeigt den QR-Code – und ein neues, leeres Paket beginnt.

Die Liste **Pakete** zeigt für jedes Paket den Zeitraum, die Zahl der Tage und die Summe der Arbeitszeit (z. B.
„Paket 3 – 01.12.–05.12. · 4 Tage – 38:15 h“), neueste zuerst, das offene Paket ganz oben. Antippen eines Pakets zeigt seinen QR-Code erneut. Alle Einzelsitzungen
bleiben gespeichert.

**Was beim Scannen passiert** – Einstellung *QR-Code öffnet*:

- **Ansicht (Handy im selben WLAN)** – Standard. Der Code enthält einen Link wie
  `http://192.168.1.20/a#1.3.1.1.0dU7YFe…`. Die Handy-Kamera (iPhone und Android) öffnet ihn im Browser; die Seite
  kommt vom Kumiki und zeigt:
  - Zeitraum, Summe von Arbeit und Pausen, Anzahl der Tage,
  - eine Tabelle mit Wochentag, Datum, Uhrzeiten, Arbeit und Pause pro Tag und eine Summenzeile,
  - **Kopieren** (Text in die Zwischenablage), **E-Mail** (fertige Mail, an den eingestellten Empfänger, falls gesetzt) und
    **Excel** (CSV-Datei mit Semikolon und Dezimalkomma, öffnet sich direkt in Excel, Numbers oder Google Sheets).

  Die Zeiten stehen **nur im Link** (im `#`-Teil, der nie an einen Server geht); die Seite speichert und sendet nichts.
  Voraussetzung: Das Handy ist im selben WLAN wie das Kumiki. Ist das Kumiki gerade ohne WLAN, wird automatisch die
  E-Mail-Variante verwendet.
- **E-Mail (Empfänger nötig)** – der Code ist ein `mailto:`-Link mit allen Zeiten im Text. Funktioniert auch unterwegs,
  braucht aber einen Empfänger in *E-Mail-Empfänger*, sonst bieten manche Handys nur „Kontakt hinzufügen“ an.
  *E-Mail-Inhalt*: „Übersicht“ (lesbar) oder „Tabelle (für Excel)“ (Semikolon-getrennt).

Passt ein Paket nicht in einen Code (mehr als etwa 30–40 Sitzungen), wird es gleichmäßig auf mehrere Teile verteilt;
mit den Pfeilen blätterst du zwischen *Teil 1/3*, *2/3* usw.

### Speicher und Löschen

Jede Sitzung belegt 13 Zeichen, jedes Paket 7. Das reicht für rund 580 Sitzungen (etwa zwei Jahre bei einer Sitzung pro
Arbeitstag). Die Paketliste zeigt den belegten Speicher in Prozent. **Alles löschen** (in der Paketliste, mit
Sicherheitsabfrage) entfernt alle Sitzungen und Pakete; eine gerade laufende Sitzung bleibt erhalten.

### Einstellungen

| Einstellung | Werte |
|---|---|
| QR-Code öffnet | Ansicht (Handy im selben WLAN) · E-Mail (Empfänger nötig) |
| E-Mail-Empfänger (optional) | z. B. `chef@firma.de` |
| E-Mail-Inhalt (Art „E-Mail“) | Übersicht · Tabelle (für Excel) |

<details><summary>Datenformat (für Entwickler)</summary>

Basis-64-Alphabet `0-9A-Za-z-_`. Eine Sitzung: Tag seit 1.1.2020 (3 Zeichen) · Beginn-Minute (2) · Ende-Minute (2) ·
Arbeit in Sekunden (3) · Pause in Sekunden (3); Beginn-Minute 4095 = ohne Uhrzeit (aus Version 2 übernommen).
Ein Paket: Anzahl Sitzungen bis einschließlich dieses Pakets (2) · Tag (3) · Minute (2).
Link der Ansichtsseite: `/a#1.<Paket>.<Teil>.<Teile>.<Sitzungen>[.<Empfänger, %-kodiert>]` – die Sitzungen im
gleichen 13-Zeichen-Format. Die Seite ist [`firmware/web/zeit.html`](../firmware/web/zeit.html).
</details>

---

## Atempause

**Geführte Atemübung, die beim Öffnen sofort startet.** `kumios.atmen`, 2.0.1

- Seite öffnen genügt: Nach 3 Sekunden Vorbereitung führt ein wachsender und schrumpfender Kreis durch
  **Einatmen – Halten – Ausatmen**, in Schleife, solange die Seite offen ist. Gezählt werden die Atemzüge.
- Bei jedem Öffnen beginnt die Übung von vorn.
- Mit *Bewegung reduzieren* wird ruhiger dargestellt.

| Einstellung | Standard |
|---|---|
| Einatmen (Sekunden) | 4 |
| Halten (Sekunden) | 2 |
| Ausatmen (Sekunden) | 6 |

---

## Countdown

**Tage bis zu deinen Terminen.** `kumios.countdown`, 2.0.0

- Bis zu **fünf Termine** mit Name und Datum (Datumsauswahl im Browser).
- Angezeigt wird automatisch der **nächste** Termin: große Zahl der Tage, Name, Datum; am Tag selbst „Heute!“.
- **Zurück / Weiter** blättert durch alle Termine; beim nächsten Öffnen springt die Anzeige wieder zum nächsten Termin.
- *Vergangene Termine jährlich wiederholen*: Geburtstage, Jahrestage und Feiertage zählen nach dem Termin automatisch
  zum nächsten Jahr weiter.
- Ohne synchronisierte Uhrzeit wartet das Widget („Warte auf die Uhrzeit …“).

| Einstellung | Standard |
|---|---|
| Termin 1–5, Datum 1–5 | „Silvester“, 31.12. |
| Vergangene Termine jährlich wiederholen | an |

---

## Kalender

**Monatsansicht mit Kalenderwochen.** `kumios.kalender`, 2.0.0 – eine JSON-Seite (Schema 1, Baustein `calendar`).

- Zeigt den aktuellen Monat mit Kalenderwochen; heute ist hervorgehoben.
- **Einen Tag antippen** zeigt Wochentag und Kalenderwoche dieses Tages.
- **Zurück** blättert einen Monat zurück, **Heute** springt zum aktuellen Monat; hoch/runter wischen blättert ebenfalls.
- Keine Einstellungen.

---

## Radio

**Internetradio und Podcasts über den Lautsprecher.** `kumios.radio`, 1.2.0 – erscheint nur, wenn ein Lautsprecher
erkannt wurde (Berechtigung *Lautsprecher*).

### Bedienung

| Knopf | Wirkung |
|---|---|
| **Zurück** / **Weiter** | vorheriger / nächster Eintrag der Liste |
| **Abspielen** / **Pause** | startet bzw. pausiert. Podcasts laufen nach einer Pause an derselben Stelle weiter |

- Die Seite zeigt den Sender mit aktuellem Songtitel (wenn der Sender ihn mitsendet) bzw. beim Podcast die neueste Folge
  mit Datum und Position („12:30 von 45:00“), dazu Bitrate und Zustand (live, pausiert, Fehler).
- **Lautstärke** unten: auf − / + oder direkt auf den Balken tippen.
- Die Wiedergabe läuft weiter, wenn du die Seite wechselst – außer *Beim Verlassen der Seite anhalten* ist an.
- In der Weboberfläche erscheint während der Wiedergabe die Karte *Wiedergabe* mit Pause, Stopp und Lautstärke.

### Sender und Podcasts hinzufügen

Im Browser unter *Widgets → Radio → Einstellungen*:

- **Suche** über der Liste: Sendername oder Podcast eingeben. Gesucht wird bei [radio-browser.info](https://www.radio-browser.info)
  (nur MP3-Sender) und im Apple-Podcast-Verzeichnis. **▶** spielt eine Hörprobe im Browser, **＋** trägt den Eintrag ein
  und speichert sofort.
- **Selbst eintragen:** *＋ Hinzufügen*, Name und Adresse. Möglich sind
  - MP3-Stream-Adressen (z. B. `https://…/stream.mp3`),
  - Playlists `.m3u` und `.pls`,
  - Podcast-Feeds (RSS) – gespielt wird die neueste Folge.
- Bis zu **20 Einträge**; mit dem Papierkorb entfernen.

Nicht möglich sind YouTube und Spotify (Video bzw. Kopierschutz) sowie AAC-, Ogg- und HLS-Streams. Fast alle Sender
bieten zusätzlich MP3 an. Tipp: Die Adresse eines Senders findet man auf radio-browser.info oder auf der Website des
Senders unter „Webradio“/„Stream-Adressen“, die eines Podcasts als „RSS-Feed“.

| Einstellung | Standard |
|---|---|
| Sender & Podcasts | Deutschlandfunk, Deutschlandfunk Kultur, 1LIVE, SWR3, tagesschau in 100 Sekunden |
| Beim Verlassen der Seite anhalten | aus |

---

## Stoppuhr

**Stoppuhr, die im Hintergrund weiterläuft.** `kumios.stoppuhr`, 1.0.0 – eine JSON-Seite (Baustein `stopwatch`).

- **Start / Pause** und **Null**.
- Große Zeitanzeige mit Fortschrittsring; läuft weiter, wenn du die Seite verlässt.
- Keine Einstellungen.

---

## Timer

**Kurzzeitwecker mit Weckton.** `kumios.timer`, 1.0.0 – erscheint nur, wenn ein Lautsprecher erkannt wurde.

| Zustand | Knöpfe |
|---|---|
| Einstellen | **+1 Min**, **+5 Min**, **Start** (bzw. **Weiter** nach einer Pause), **Zurücksetzen** |
| Läuft | **Pause**, **Zurücksetzen** |
| Klingelt | **Stopp** |

- Bis 99 Minuten; die zuletzt gestartete Zeit wird gemerkt.
- Am Ende klingelt es, bis du **Stopp** drückst; dazu ein Hinweis auf jeder Seite und ein erstauntes Gesicht.
- Die Kachel unter den Augen zeigt die Restzeit.

| Einstellung | Werte |
|---|---|
| Weckton | Glocke · Piepen · Melodie |

---

## Tischuhr

**Große Uhr, digital oder analog.** `kumios.uhr`, 2.0.0 – eine JSON-Seite (Baustein `time`).

- **Antippen** wechselt zwischen digitaler und analoger Anzeige.
- 12-/24-Stunden-Format und Sekunden folgen den Systemeinstellungen (*Einstellungen → Datum & Uhrzeit*).
- Keine Einstellungen.

---

## Wetter

**Aktuelles Wetter und wann es das nächste Mal regnet.** `kumios.wetter`, 2.1.0 – Daten von
[Open-Meteo](https://open-meteo.com) (kein API-Schlüssel nötig). Braucht die Freigabe für die Hosts
`geocoding-api.open-meteo.com` und `api.open-meteo.com`.

- Zeigt Ort, aktuelle Temperatur mit Wettersymbol, **gefühlte** Temperatur, heutige **Höchst- und Tiefstwerte**,
  **Wind**, **Luftfeuchte** und **Nächster Regen** (aus der stündlichen Vorhersage der nächsten drei Tage, mit
  Wahrscheinlichkeit).
- Aktualisiert sich regelmäßig von selbst; **Antippen** lädt sofort neu.
- Der Ort wird über die Geocoding-Schnittstelle von Open-Meteo aufgelöst (Ortsname oder Postleitzahl).
- Die Kachel unter den Augen zeigt Temperatur und Symbol, breiter bzw. höher auch mehr.

| Einstellung | Standard |
|---|---|
| Ort oder PLZ | Berlin |
| Temperatur | Celsius · Fahrenheit |
