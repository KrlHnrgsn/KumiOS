-- Radio & Podcasts: eigene Liste von Sendern und Podcast-Feeds (MP3) aus den Einstellungen (bis zu 20).
-- Knöpfe: vorheriger Sender · Abspielen/Pause · nächster Sender. Unten: Lautstärke (− / + oder auf den Balken tippen).
-- Podcasts: Antippen öffnet die Liste aller Folgen (neueste zuerst). Für jede Folge merkt sich das Widget, ob sie
-- angefangen oder gehört ist und wo angehalten wurde; „Abspielen“ macht dort weiter.
local idx = kumiki.load("idx", 1)
local sender = {}
local info = kumiki.stream_info()

local ZUSTAND = {
  connecting = "Verbinde …", buffering = "Lade Puffer …", paused = "Pausiert",
  idle = "Bereit", error = "Fehler", playing = "Läuft",
}

local ALT_VORGABE = {
  ["https://st01.sslstream.dlf.de/dlf/01/128/mp3/stream.mp3"] = true,
  ["https://st02.sslstream.dlf.de/dlf/02/128/mp3/stream.mp3"] = true,
  ["https://wdr-1live-live.icecastssl.wdr.de/wdr/1live/live/mp3/128/stream.mp3"] = true,
  ["https://liveradio.swr.de/sw282p3/swr3/play.mp3"] = true,
  ["https://www.tagesschau.de/multimedia/sendung/tagesschau_in_100_sekunden/podcast-ts100-audio-100~podcast.xml"] = true,
}

-- ---------------------------------------------------------------- Fortschritt je Folge
-- prog[id] = "byte,sek,dauer,gehört,reihenfolge" – kompakt, weil der Widget-Speicher 8 KiB hat
local prog = kumiki.load("prog", {})
local zaehler = kumiki.load("n", 0)
local MAX_PROG = 100

local function fortschritt(id)
  local p = id and prog[id]
  if not p then return nil end
  local b, s, d, f, n = p:match("^(%d+),(%d+),(%d+),(%d),(%d+)$")
  if not b then return nil end
  return { byte = tonumber(b), pos = tonumber(s), dur = tonumber(d), fertig = f == "1", n = tonumber(n) }
end

local function speichereFortschritt(id, byte, pos, dur, fertig)
  zaehler = zaehler + 1
  prog[id] = string.format("%d,%d,%d,%d,%d", byte or 0, pos or 0, dur or 0, fertig and 1 or 0, zaehler)
  -- älteste Einträge verwerfen
  local anzahl, aeltester, aeltesterN = 0, nil, math.huge
  for k, v in pairs(prog) do
    anzahl = anzahl + 1
    local n = tonumber(v:match("(%d+)$")) or 0
    if n < aeltesterN then aeltester, aeltesterN = k, n end
  end
  if anzahl > MAX_PROG and aeltester then prog[aeltester] = nil end
  kumiki.save("prog", prog)
  kumiki.save("n", zaehler)
end

-- ---------------------------------------------------------------- Sender
local function liste()
  sender = {}
  local gesehen = {}
  for _, e in ipairs(kumiki.get("sender") or {}) do
    local n, u = e[1] or "", e[2] or ""
    if u ~= "" and not gesehen[u] then
      gesehen[u] = true
      sender[#sender + 1] = { name = n ~= "" and n or ("Sender " .. (#sender + 1)), url = u }
    end
  end
  -- Version 1.0: fünf feste Plätze (n1/u1 …). Selbst eingetragene Adressen von dort nicht verlieren
  -- (die damaligen Vorgaben nicht – sonst kämen gelöschte Standardsender immer wieder zurück).
  for i = 1, 5 do
    local u = kumiki.get("u" .. i)
    if type(u) == "string" and u ~= "" and not gesehen[u] and not ALT_VORGABE[u] then
      gesehen[u] = true
      local n = kumiki.get("n" .. i)
      sender[#sender + 1] = { name = (type(n) == "string" and n ~= "") and n or ("Sender " .. (#sender + 1)), url = u }
    end
  end
  if idx > #sender then idx = math.max(1, #sender) end
end

local function aktuell() return sender[idx] end

-- YouTube liefert kein MP3 (nur AAC/Opus, verschlüsselte Adressen) und erlaubt kein Abspielen außerhalb seiner Apps
local function istYouTube(u)
  u = string.lower(u or "")
  return u:find("youtube.com", 1, true) or u:find("youtu.be", 1, true) or u:find("music.youtube", 1, true)
end
local YOUTUBE = "YouTube-Links kann der Kumiki nicht abspielen: YouTube liefert kein MP3 und erlaubt das Abspielen nur in den eigenen Apps. Viele Podcasts gibt es zusätzlich als Feed – in den Einstellungen über die Suche finden."

-- ---------------------------------------------------------------- Podcasts
local feeds = {}        -- [feed-url] = { folgen = {…}, titel = "…", zeit = millis } bzw. { fehler = "…" }
local laedt = nil       -- Feed, dessen Folgenliste gerade geladen wird
local spaeterSpielen = nil  -- nach dem Laden diese Folge starten (Feed-Adresse)
local folge = nil       -- laufende bzw. zuletzt gespielte Folge: { id, url, title, date, dur, feed }
local kein = {}         -- Feeds, die sich als Radio/kein Podcast herausgestellt haben

local function siehtWiePodcastAus(u)
  u = string.lower(u)
  return u:find("podcast", 1, true) or u:find("feed", 1, true) or u:find("rss", 1, true) or u:find(".xml", 1, true)
end

local function istPodcast(s)
  if not s or kein[s.url] or istYouTube(s.url) then return false end
  if feeds[s.url] and feeds[s.url].folgen then return true end
  if folge and folge.feed == s.url then return true end
  return siehtWiePodcastAus(s.url) and true or false
end

local function ladeFolgen(s, erzwingen)
  local f = feeds[s.url]
  if laedt == s.url then return true end
  if f and f.folgen and not erzwingen and kumiki.millis() - f.zeit < 30 * 60000 then return true end
  local ok, err = kumiki.podcast(s.url)
  if ok then
    laedt = s.url
    kumiki.redraw()
    return true
  end
  print("Folgen laden: " .. tostring(err))
  return false
end

-- Welche Folge spielt „Abspielen“? Die zuletzt gehörte, falls noch nicht fertig, sonst die neueste.
local function naechsteFolge(f)
  local beste, besteN = nil, -1
  for _, e in ipairs(f.folgen) do
    local p = fortschritt(e.id)
    if p and not p.fertig and p.n > besteN then beste, besteN = e, p.n end
  end
  return beste or f.folgen[1]
end

-- ---------------------------------------------------------------- Abspielen
local function meins(s) return s and info.mine and (info.url == s.url or (folge and folge.feed == s.url and info.url == folge.url)) end

local function aktiv()
  return info.mine and (info.state == "playing" or info.state == "buffering" or info.state == "connecting")
end

-- Position der laufenden Folge merken
local function merken(fertig)
  if not (folge and info.mine and info.url == folge.url) then return end
  local dur = info.dur > 0 and info.dur or folge.dur
  if fertig or info.ended or (dur > 0 and info.pos > 0 and info.pos >= dur - 20) then
    speichereFortschritt(folge.id, 0, dur, dur, true)
  elseif info.byte > 0 and info.pos > 5 then
    speichereFortschritt(folge.id, info.byte, info.pos, dur, false)
  end
end

local function spieleFolge(s, e, vonVorn)
  merken()
  local p = fortschritt(e.id)
  local at = 0
  if p and not p.fertig and not vonVorn then at = p.byte end
  local ok, err = kumiki.stream(e.url, s.name, { at = at, title = e.title, date = e.date })
  if not ok then
    kumiki.notify(err or "Start fehlgeschlagen")
    return
  end
  folge = { id = e.id, url = e.url, title = e.title, date = e.date, dur = e.dur, feed = s.url }
  kumiki.save("folge", { id = e.id, feed = s.url, title = e.title, date = e.date })
end

local function abspielen()
  local s = aktuell()
  if not s then
    kumiki.notify("Bitte im Browser einen Sender eintragen")
    return
  end
  if istYouTube(s.url) then
    kumiki.notify("YouTube wird nicht unterstützt")
    return
  end
  if meins(s) and (info.state == "paused" or info.state == "error") then
    kumiki.stream_resume()
    return
  end
  if istPodcast(s) then
    local f = feeds[s.url]
    if f and f.folgen then
      spieleFolge(s, naechsteFolge(f))
      return
    end
    if ladeFolgen(s) then
      spaeterSpielen = s.url
      return
    end
  end
  merken()
  local ok, err = kumiki.stream(s.url, s.name)
  if not ok then kumiki.notify(err or "Start fehlgeschlagen") end
end

-- ---------------------------------------------------------------- Ansicht
local ansicht = "sender"   -- "sender" oder "folgen"
local oben = 1             -- erste sichtbare Folge in der Liste
local ZEILE = 58

local function knoepfe()
  if ansicht == "folgen" then
    kumiki.buttons({
      { label = "Zurück", icon = "arrow_back" },
      { label = "", icon = "expand_less" },
      { label = "", icon = "expand_more" },
    })
  else
    kumiki.buttons({
      { label = "", icon = "skip_previous" },
      aktiv() and { label = "Pause", icon = "pause" } or { label = "Abspielen", icon = "play_arrow" },
      { label = "", icon = "skip_next" },
    })
  end
end

local function aktualisieren()
  info = kumiki.stream_info()
  knoepfe()
  kumiki.redraw()
end

local function zeigeFolgen()
  local s = aktuell()
  if not s then return end
  ansicht = "folgen"
  oben = 1
  -- zur laufenden bzw. zuletzt gehörten Folge blättern
  local f = feeds[s.url]
  if f and f.folgen and folge then
    for i, e in ipairs(f.folgen) do
      if e.id == folge.id then oben = math.max(1, i - 1) break end
    end
  end
  ladeFolgen(s)
  aktualisieren()
end

local function wechseln(d)
  if #sender < 2 then return end
  local lief = aktiv()
  idx = (idx - 1 + d) % #sender + 1
  kumiki.save("idx", idx)
  local s = aktuell()
  if istPodcast(s) then ladeFolgen(s) end
  if lief then abspielen() end  -- direkt auf den neuen Sender umschalten
end

local function zeit(sek)
  sek = math.max(0, math.floor(sek or 0))
  if sek >= 3600 then return string.format("%d:%02d:%02d", sek // 3600, (sek % 3600) // 60, sek % 60) end
  return string.format("%d:%02d", sek // 60, sek % 60)
end

local function minuten(sek)
  local m = math.floor((sek or 0) / 60 + 0.5)
  if m >= 60 then return string.format("%d Std. %d Min.", m // 60, m % 60) end
  return math.max(1, m) .. " Min."
end

-- ---------------------------------------------------------------- Ereignisse
function on_start()
  liste()
  local f = kumiki.load("folge", nil)
  if type(f) == "table" and f.id then folge = { id = f.id, feed = f.feed, title = f.title, date = f.date, dur = 0 } end
  local s = aktuell()
  if istPodcast(s) then ladeFolgen(s) end
  aktualisieren()
end

function on_config()
  liste()
  aktualisieren()
end

function on_open()
  local s = aktuell()
  if istPodcast(s) then ladeFolgen(s) end
  aktualisieren()
end

function on_podcast(url, folgen, titel, err)
  if laedt == url then laedt = nil end
  if err or #folgen == 0 then
    print("Feed " .. url .. ": " .. tostring(err))
    if err == "Das ist kein Podcast-Feed" then kein[url] = true end
    feeds[url] = { fehler = err or "Keine Folgen gefunden", zeit = kumiki.millis() }
  else
    -- nur die Liste des gewählten und des laufenden Podcasts im Speicher halten
    for k in pairs(feeds) do
      if k ~= url and not (folge and folge.feed == k) and not (aktuell() and aktuell().url == k) then feeds[k] = nil end
    end
    feeds[url] = { folgen = folgen, titel = titel, zeit = kumiki.millis() }
    -- laufende Folge vervollständigen (Dauer, Adresse)
    if folge and folge.feed == url then
      for _, e in ipairs(folgen) do
        if e.id == folge.id then folge.url, folge.dur = e.url, e.dur end
      end
    end
  end
  if spaeterSpielen == url then
    spaeterSpielen = nil
    local s = aktuell()
    if s and s.url == url then
      if feeds[url].folgen then spieleFolge(s, naechsteFolge(feeds[url]))
      else
        local ok, e2 = kumiki.stream(s.url, s.name)  -- kein Feed: als normalen Stream versuchen
        if not ok then kumiki.notify(e2 or "Start fehlgeschlagen") end
      end
    end
  end
  aktualisieren()
end

function on_button(i)
  info = kumiki.stream_info()
  if ansicht == "folgen" then
    if i == 1 then ansicht = "sender"
    elseif i == 2 then oben = math.max(1, oben - 3)
    else oben = oben + 3 end
  elseif i == 1 then wechseln(-1)
  elseif i == 3 then wechseln(1)
  elseif aktiv() then
    kumiki.stream_pause()
  else
    abspielen()
  end
  aktualisieren()
end

function on_stream(zustand)
  info = kumiki.stream_info()
  if zustand == "paused" or zustand == "error" or zustand == "idle" then merken() end
  aktualisieren()
end

local letztesMerken = 0
function on_tick()
  info = kumiki.stream_info()
  if info.mine and info.state == "playing" and not info.live then
    if kumiki.millis() - letztesMerken > 15000 then
      letztesMerken = kumiki.millis()
      merken()
    end
    kumiki.redraw()  -- Position läuft sichtbar mit
  elseif info.mine and (info.state == "buffering" or info.state == "connecting") then
    kumiki.redraw()
  end
end

function on_close()
  merken()
  if ansicht == "folgen" then
    ansicht = "sender"
    knoepfe()
  end
  if kumiki.get("stop") == true and aktiv() then kumiki.stream_stop() end
end

-- ui.width()/ui.height() gibt es nur beim Zeichnen: Größe aus dem letzten on_draw() merken
local seiteW, seiteH = 284, 274

function on_touch(x, y, art)
  local s = aktuell()
  if ansicht == "folgen" then
    local f = s and feeds[s.url]
    if art == "up" then oben = oben + 3
    elseif art == "down" then oben = math.max(1, oben - 3)
    elseif art == "tap" and f and f.folgen and y >= 30 then
      local i = oben + (y - 30) // ZEILE
      local e = f.folgen[i]
      if e then
        if info.mine and info.url == e.url and info.state ~= "idle" then
          if info.state == "paused" or info.state == "error" then kumiki.stream_resume() end
        else
          spieleFolge(s, e)
        end
        ansicht = "sender"
      end
    end
    aktualisieren()
    return
  end
  if art ~= "tap" then return end
  local w, h = seiteW, seiteH
  if y >= h - 52 then
    -- Lautstärke-Leiste
    local v = kumiki.volume()
    if x < 52 then v = v - 10
    elseif x > w - 52 then v = v + 10
    else v = math.floor((x - 52) / (w - 104) * 100 + 0.5) end
    kumiki.volume(math.max(0, math.min(100, v)))
    kumiki.redraw()
  elseif s and istPodcast(s) and y < h - 110 then
    zeigeFolgen()
  end
end

-- ---------------------------------------------------------------- Zeichnen
local function zeichneFolgen(w, h, s)
  local f = feeds[s.url]
  local kopf = (f and f.titel) or s.name
  ui.icon("podcasts", 12, 12, 24, "accent")
  if not f or not f.folgen then
    ui.textbox(30, 2, w - 30, kopf, "sb", "text", "left", 1)
    if laedt == s.url then
      ui.text(w / 2, h / 2 - 10, "Lade Folgen …", "s", "muted", "center")
    else
      ui.textbox(10, h / 2 - 20, w - 20, (f and f.fehler) or "Keine Folgen geladen", "s", "bad", "center", 3)
    end
    return
  end
  local n = #f.folgen
  local sichtbar = math.max(1, (h - 30) // ZEILE)
  if oben > math.max(1, n - sichtbar + 1) then oben = math.max(1, n - sichtbar + 1) end
  local zaehler = n > sichtbar and (oben .. "–" .. math.min(n, oben + sichtbar - 1) .. " von " .. n) or ""
  local zw = zaehler ~= "" and (ui.textwidth(zaehler, "xs") + 8) or 0
  if zaehler ~= "" then ui.text(w, 6, zaehler, "xs", "muted", "right") end
  ui.textbox(30, 2, w - 30 - zw, kopf, "sb", "text", "left", 1)
  local y = 30
  for i = oben, math.min(n, oben + sichtbar - 1) do
    local e = f.folgen[i]
    local p = fortschritt(e.id)
    local laeuft = info.mine and info.url == e.url and (info.state == "playing" or info.state == "buffering" or info.state == "connecting")
    local dur = (p and p.dur > 0 and p.dur) or e.dur
    local farbe, icon, status = "text", "radio_button_unchecked", nil
    if laeuft then
      icon, farbe, status = "play_arrow", "accent", "Läuft"
    elseif p and p.fertig then
      icon, farbe, status = "check_circle", "muted", "Gehört"
    elseif p then
      icon, status = "pause", (dur > 0 and ("noch " .. minuten(dur - p.pos)) or ("bei " .. zeit(p.pos)))
    else
      status = "Neu"
    end
    ui.rect(0, y + 2, w, ZEILE - 6, laeuft and "surface2" or "surface", 12)
    ui.icon(icon, 20, y + ZEILE // 2 - 1, 24, (laeuft or not p) and "accent" or "muted")
    ui.textbox(40, y + 7, w - 48, e.title, "s", farbe, "left", 1)
    local meta = e.date ~= "" and e.date or ""
    if dur > 0 then meta = meta .. (meta ~= "" and " · " or "") .. minuten(dur) end
    meta = meta .. (meta ~= "" and " · " or "") .. status
    ui.textbox(40, y + 29, w - 48, meta, "xs", (laeuft or status == "Neu") and "accent" or "muted", "left", 1)
    if p and not p.fertig and dur > 0 then ui.bar(40, y + ZEILE - 10, w - 56, 3, math.min(1, p.pos / dur), "accent") end
    y = y + ZEILE
  end

end

function on_draw()
  local w, h = ui.width(), ui.height()
  seiteW, seiteH = w, h
  local s = aktuell()
  if not s then
    ui.icon("radio", w / 2, h / 2 - 50, 64, "muted")
    ui.textbox(10, h / 2 - 6, w - 20, "Füge im Browser unter Widgets → Radio → Einstellungen Sender oder Podcast-Feeds (MP3) hinzu.", "s", "muted", "center")
    return
  end
  if ansicht == "folgen" then
    zeichneFolgen(w, h, s)
    return
  end
  local mein = meins(s)
  local st = mein and info.state or "idle"
  local pod = istPodcast(s)
  local an = st == "playing"

  -- Kopf: Symbol, Sendername, Art und Position in der Liste
  ui.circle(28, 28, 28, an and "accent" or "surface2")
  ui.icon(pod and "podcasts" or "radio", 28, 28, 32, an and "onaccent" or "accent")
  ui.textbox(70, 4, w - 70 - (pod and 34 or 0), s.name, "sb", "text", "left", 1)
  if pod then
    ui.circle(w - 16, 22, 16, "surface2")
    ui.icon("format_list_bulleted", w - 16, 22, 24, "accent")
  end
  local art = pod and "Podcast · antippen für alle Folgen" or "Live-Radio"
  if #sender > 1 then art = (pod and "Podcast" or art) .. " · " .. idx .. " von " .. #sender end
  ui.text(70, 32, art, "xs", "muted")

  -- Was läuft gerade bzw. was kommt bei „Abspielen“?
  local titel, unter = nil, nil
  local p = nil
  if pod then
    local f = feeds[s.url]
    local e = (folge and folge.feed == s.url) and folge or (f and f.folgen and naechsteFolge(f))
    if e then
      titel = e.title
      p = fortschritt(e.id)
      unter = (e.date and e.date ~= "") and e.date or nil
      if not mein and p then
        unter = (unter and unter .. " · " or "") .. (p.fertig and "gehört" or ("weiter bei " .. zeit(p.pos)))
      end
    elseif laedt == s.url then
      titel = "Lade Folgen …"
    else
      titel = "Neueste Folge"
    end
  else
    if mein and info.title ~= "" then titel = info.title end
    if mein and info.station ~= "" and info.station ~= titel and info.station ~= s.name then unter = info.station end
    if not titel then titel = mein and info.station ~= "" and info.station or "Bereit zum Abspielen" end
  end
  if istYouTube(s.url) then
    ui.icon("info", 12, 86, 24, "warn")
    ui.textbox(30, 74, w - 30, YOUTUBE, "s", "muted", "left", 7)
    titel, unter = nil, nil
  end
  local th = titel and ui.textbox(0, 74, w, titel, "m", (mein or pod) and "text" or "muted", "left", unter and 2 or 3)
  if unter then ui.textbox(0, 74 + th + 4, w, unter, "s", "muted", "left", 1) end

  -- Status bzw. Fortschritt
  local y = h - 104
  if st == "error" then
    ui.icon("error", 12, y + 10, 24, "bad")
    ui.textbox(30, y, w - 30, info.error ~= "" and info.error or "Fehler", "s", "bad", "left", 2)
  elseif (st == "playing" or st == "paused") and not info.live and info.dur > 0 then
    ui.bar(0, y + 4, w, 8, math.min(1, info.pos / info.dur), "accent")
    ui.text(0, y + 18, zeit(info.pos), "xs", "muted")
    ui.text(w, y + 18, (st == "paused" and "Pausiert · " or "") .. zeit(info.dur), "xs", "muted", "right")
  elseif st == "buffering" or st == "connecting" then
    ui.text(0, y, ZUSTAND[st], "s", "muted")
    ui.bar(0, y + 28, w, 6, (info.buffer or 0) / 100, "muted")
  elseif st == "playing" then
    ui.circle(6, y + 11, 5, "bad")
    ui.text(18, y, "Live" .. (info.kbps > 0 and (" · " .. info.kbps .. " kbit/s") or ""), "s", "muted")
  elseif p and not p.fertig and p.dur > 0 then
    ui.bar(0, y + 4, w, 8, math.min(1, p.pos / p.dur), "muted")
    ui.text(0, y + 18, zeit(p.pos), "xs", "muted")
    ui.text(w, y + 18, zeit(p.dur), "xs", "muted", "right")
  elseif st ~= "idle" then
    ui.text(0, y, ZUSTAND[st] or "", "s", "muted")
  end

  -- Lautstärke
  local vy = h - 44
  local v = kumiki.volume()
  ui.rect(0, vy, w, 44, "surface", 22)
  ui.icon("remove", 26, vy + 22, 24, "text")
  ui.icon("add", w - 26, vy + 22, 24, "text")
  ui.bar(52, vy + 18, w - 104, 8, v / 100, v > 0 and "accent" or "muted")
end

-- Kachel unter den Augen
function on_face()
  local w, h = ui.width(), ui.height()
  info = kumiki.stream_info()
  local s = aktuell()
  local st = info.mine and info.state or "idle"
  local farbe = st == "playing" and "accent" or (st == "error" and "bad" or "muted")
  local name = (info.mine and info.name ~= "" and info.name) or (s and s.name) or "Radio"
  local zeile
  if st == "playing" then zeile = info.title ~= "" and info.title or (info.station ~= "" and info.station or "Läuft")
  elseif st == "error" then zeile = info.error
  else zeile = ZUSTAND[st] or "Bereit" end
  local icon = st == "playing" and "music_note" or "radio"
  if w >= 200 then
    -- breit: rundes Symbol links, Sender und Titel daneben (vertikal zentriert)
    local cy = h // 2
    ui.circle(22, cy, 22, st == "playing" and "accent" or "surface2")
    ui.icon(icon, 22, cy, 24, st == "playing" and "onaccent" or "accent")
    local x = 56
    local hz = ui.textbox(x, 0, w - x, zeile, "m", "text", "left", 2, false)
    local top = cy - (17 + 4 + hz) // 2
    ui.textbox(x, top, w - x, name, "xs", farbe, "left", 1)
    ui.textbox(x, top + 21, w - x, zeile, "m", "text", "left", 2)
  else
    local zeilen = h > 120 and 4 or 3
    local hz = ui.textbox(0, 0, w, zeile, "sb", "text", "left", zeilen, false)
    local top = math.max(0, (h - 28 - hz) // 2)
    ui.icon(icon, 10, top + 12, 24, farbe)
    ui.textbox(26, top + 3, w - 26, name, "xs", farbe, "left", 1)
    ui.textbox(0, top + 28, w, zeile, "sb", "text", "left", zeilen)
  end
end
