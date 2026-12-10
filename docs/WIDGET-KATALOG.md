# Widget-Katalog

> Stand: KumiOS 1.2.0. Alle Widgets liegen im Quellcode unter [`widgets/examples/`](../widgets/examples/) und sind im
> Installer und in der Weboberfläche (*Widgets → Beispiele*) enthalten. Wie man eigene Widgets schreibt, steht in
> [WIDGETS.md](WIDGETS.md).

| Widget | Version | Art | Braucht | Kachel unter den Augen |
|---|---|---|---|---|
| [Arbeitszeit](#arbeitszeit) | 3.2.0 | Lua | – | eigene (Status, Zeit, Woche) |
| [Atempause](#atempause) | 2.0.1 | Lua | – | eigene |
| [Countdown](#countdown) | 2.0.0 | Lua | – | eigene (nächster Termin) |
| [Kalender](#kalender) | 2.0.0 | JSON-Seite | – | Kalenderwoche |
| [Radio](#radio) | 2.0.0 | Lua | Lautsprecher | eigene (Sender, Titel) |
| [Spotify](#spotify) | 1.1.0 | Lua | Internet (Spotify), Spotify Premium | eigene (Titel, Interpret) |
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

**Internetradio und Podcasts über den Lautsprecher.** `kumios.radio`, 2.0.0 – erscheint nur, wenn ein Lautsprecher
erkannt wurde (Berechtigung *Lautsprecher*).

### Bedienung

| Knopf | Wirkung |
|---|---|
| **Zurück** / **Weiter** | vorheriger / nächster Eintrag der Liste |
| **Abspielen** / **Pause** | startet bzw. pausiert. Bei einem Podcast geht es mit der zuletzt gehörten, noch nicht fertigen Folge an der gespeicherten Stelle weiter, sonst mit der neuesten |

- Die Seite zeigt den Sender mit aktuellem Songtitel (wenn der Sender ihn mitsendet) bzw. beim Podcast die Folge mit
  Datum und Position („12:30 von 45:00“, „weiter bei 12:30“), dazu Bitrate und Zustand (live, pausiert, Fehler).
- **Lautstärke** unten: auf − / + oder direkt auf den Balken tippen.
- Die Wiedergabe läuft weiter, wenn du die Seite wechselst – außer *Beim Verlassen der Seite anhalten* ist an.
- In der Weboberfläche erscheint während der Wiedergabe die Karte *Wiedergabe* mit Pause, Stopp und Lautstärke.

### Podcasts: alle Folgen, Fortschritt, weiterhören

- Bei einem Podcast **auf die Seite tippen** – es erscheint die **Liste aller Folgen**, neueste zuerst (bis zu 100,
  auch bei Feeds, die die älteste Folge zuerst liefern). **Wischen** nach oben/unten oder **⌃ / ⌄** blättert,
  **Zurück** schließt die Liste.
- Jede Folge zeigt Datum, Länge und ihren Stand: **Neu**, **noch 23 Min.** (angefangen, mit Fortschrittsbalken),
  **Gehört** oder **Läuft**.
- **Antippen** spielt die Folge – eine angefangene **ab der Stelle, an der du angehalten hast**.
- Gespeichert wird die Position beim Pausieren, beim Wechsel zu einer anderen Folge oder einem Sender, beim Verlassen
  der Seite und während der Wiedergabe alle 15 Sekunden. Eine Folge gilt als **gehört**, wenn sie zu Ende gespielt
  wurde. Der Stand bleibt bei Neustart und Updates erhalten (die letzten 100 Folgen).

### Sender und Podcasts hinzufügen

Im Browser unter *Widgets → Radio → Einstellungen*:

- **Suche** über der Liste: Sendername oder Podcast eingeben. Gesucht wird bei [radio-browser.info](https://www.radio-browser.info)
  (nur MP3-Sender) und im Apple-Podcast-Verzeichnis. **▶** spielt eine Hörprobe im Browser, **＋** trägt den Eintrag ein
  und speichert sofort.
- **Selbst eintragen:** *＋ Hinzufügen*, Name und Adresse. Möglich sind
  - MP3-Stream-Adressen (z. B. `https://…/stream.mp3`),
  - Playlists `.m3u` und `.pls`,
  - Podcast-Feeds (RSS) mit MP3-Folgen.
- Bis zu **20 Einträge**; mit dem Papierkorb entfernen.

**YouTube** geht nicht: YouTube liefert kein MP3, verschlüsselt seine Video-Adressen und erlaubt das Abspielen nur in den
eigenen Apps. Ein eingetragener YouTube-Link zeigt deshalb einen Hinweis statt eines Fehlers. Viele Podcasts von
YouTube-Kanälen gibt es zusätzlich als Feed – über die Suche finden. **Spotify** hat Kopierschutz; dafür gibt es das
Widget [Spotify](#spotify) als Fernbedienung. Ebenfalls nicht möglich sind AAC-, Ogg- und HLS-Streams; fast alle
Sender bieten zusätzlich MP3 an. Tipp: Die Adresse eines Senders findet man auf radio-browser.info oder auf der Website
des Senders unter „Webradio“/„Stream-Adressen“, die eines Podcasts als „RSS-Feed“.

| Einstellung | Standard |
|---|---|
| Sender & Podcasts | Deutschlandfunk, Deutschlandfunk Kultur, 1LIVE, SWR3, tagesschau in 100 Sekunden |
| Beim Verlassen der Seite anhalten | aus |

---

## Spotify

**Fernbedienung für Spotify mit Playlists und Titellisten.** `kumios.spotify`, 1.1.0 – braucht **Spotify Premium** und
die Freigabe für die Hosts `accounts.spotify.com` und `api.spotify.com`.

Gespielt wird **nicht auf dem Kumiki**, sondern über Spotify Connect auf deinem Handy, Computer, Tablet oder
Lautsprecher: Spotify erlaubt das Abspielen nur in seinen eigenen Apps (Kopierschutz). Der Kumiki zeigt deine
Playlists und ihre Titel und steuert die Wiedergabe.

**Ton aus dem Kumiki-Lautsprecher (ab KumiOS 1.2.0):** In der Spotify-App auf iPhone, iPad oder Mac beim
Geräte-Symbol *AirPlay* → *KumiOS* wählen (Mac: auch über *Kontrollzentrum → Ton*). Spotify spielt dann auf dem
Handy/Mac weiter, der Ton kommt per AirPlay aus dem Kumiki – das Widget bleibt die Fernbedienung (als Gerät zeigt es
dann das Handy bzw. den Mac). Siehe [Bedienung → AirPlay](BEDIENUNG.md#airplay-ton-vom-iphone-ipad-oder-mac).

### Einmalig einrichten

1. Auf [developer.spotify.com](https://developer.spotify.com/dashboard) mit deinem Spotify-Konto anmelden und
   **Create app** wählen. Name und Beschreibung sind frei. Als **Redirect URI** genau
   `http://127.0.0.1:8888/callback` eintragen, bei den APIs **Web API** anhaken und speichern.
   (Spotify verlangt, dass der Besitzer der App Premium hat.)
2. Die **Client ID** der App kopieren (ein Client-Secret wird nicht gebraucht) und im Browser unter
   *Widgets → Spotify → Einstellungen* bei *Client-ID deiner Spotify-App* eintragen.
3. Der Kumiki zeigt einen **QR-Code**. Mit dem Handy scannen und bei Spotify anmelden. Danach versucht der Browser,
   `127.0.0.1` zu öffnen, und meldet einen Fehler – **das ist richtig**. Die komplette Adresse aus der Adresszeile
   (`http://127.0.0.1:8888/callback?code=…`) kopieren und unter *Widgets → Spotify → Einstellungen* bei
   *Antwort-Adresse nach der Anmeldung* einfügen und speichern. Der Anmelde-Link steht auch im Protokoll des Widgets
   (`./kumi widget log kumios.spotify`), falls du ihn lieber am Computer öffnest.

Gespeichert wird nur das Anmelde-Token, im Speicher des Widgets auf dem Gerät. Abmelden: die Client-ID leeren oder
ändern. Läuft die Anmeldung ab, zeigt das Widget wieder den QR-Code.

### Bedienung

| Knopf | Wirkung |
|---|---|
| **⏮** / **⏭** | vorheriger / nächster Titel |
| **Abspielen** / **Pause** | setzt die Wiedergabe fort bzw. pausiert sie |

- Die Seite zeigt Titel, Interpret, den Fortschritt und bei **„Ton: …“** das Gerät, auf dem gespielt wird.
- **Gerät wählen:** auf „Ton: …“ tippen – es erscheinen alle Geräte, auf denen Spotify gerade offen ist (Handy,
  Computer, Lautsprecher). Ein Tipp schaltet die Wiedergabe dorthin. Das gewählte Gerät merkt sich das Widget und spielt
  auch später dort, selbst wenn Spotify von sich aus ein anderes verbundenes Gerät nimmt.
- **Lautstärke** unten: − / + oder direkt auf den Balken tippen. Sie gilt für das Gerät, auf dem Spotify spielt.
  Manche Geräte (z. B. iPhones) lassen ihre Lautstärke nicht fernsteuern – dann steht dort „Lautstärke am Gerät einstellen“.
- **Antippen** öffnet **deine Playlists**; ein Tipp auf eine Playlist zeigt ihre **Titelliste**, ein Tipp auf einen
  Titel spielt die Playlist ab diesem Titel. Blättern mit Wischen oder ⌃ / ⌄; weitere Einträge werden beim Blättern
  nachgeladen (bis zu 100 Playlists und 300 Titel je Playlist).
- Läuft gerade nirgends Spotify, startet das Widget auf dem gewählten bzw. zuletzt benutzten Gerät oder auf einem, das
  Spotify gerade geöffnet hat. Findet es keins: Spotify auf dem Handy oder Computer öffnen und noch einmal tippen.
- Spotify zeigt mit einer App im Entwicklungsmodus nur die Titel **eigener** Playlists (und solcher, an denen du
  mitarbeitest); von Spotify erstellte Playlists wie „Mix der Woche“ lassen sich nicht öffnen.

| Einstellung | Standard |
|---|---|
| Client-ID deiner Spotify-App | leer |
| Antwort-Adresse nach der Anmeldung | leer |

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
