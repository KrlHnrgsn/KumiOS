-- Radio & Podcasts: eigene Liste von Sendern und Podcast-Feeds (MP3) aus den Einstellungen (bis zu 20).
-- Knöpfe: vorheriger Sender · Abspielen/Pause · nächster Sender.
-- Unten: Lautstärke (− / + antippen oder auf den Balken tippen).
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

-- Gehört der laufende Stream zu diesem Sender?
local function meins(s) return s and info.mine and info.url == s.url end

local function aktiv()
  return info.mine and (info.state == "playing" or info.state == "buffering" or info.state == "connecting")
end

local function istPodcast(s)
  if meins(s) and info.state ~= "connecting" then return not info.live end
  local u = string.lower(s.url)
  return u:find("podcast", 1, true) or u:find("feed", 1, true) or u:find("rss", 1, true) or u:find(".xml", 1, true)
end

local function zeit(sek)
  sek = math.max(0, math.floor(sek or 0))
  if sek >= 3600 then return string.format("%d:%02d:%02d", sek // 3600, (sek % 3600) // 60, sek % 60) end
  return string.format("%d:%02d", sek // 60, sek % 60)
end

local function knoepfe()
  kumiki.buttons({
    { label = "", icon = "skip_previous" },
    aktiv() and { label = "Pause", icon = "pause" } or { label = "Abspielen", icon = "play_arrow" },
    { label = "", icon = "skip_next" },
  })
end

local function abspielen()
  local s = aktuell()
  if not s then
    kumiki.notify("Bitte im Browser einen Sender eintragen")
    return
  end
  if meins(s) and (info.state == "paused" or info.state == "error") then
    kumiki.stream_resume()
  else
    local ok, err = kumiki.stream(s.url, s.name)
    if not ok then kumiki.notify(err or "Start fehlgeschlagen") end
  end
end

local function wechseln(d)
  if #sender < 2 then return end
  local lief = aktiv()
  idx = (idx - 1 + d) % #sender + 1
  kumiki.save("idx", idx)
  if lief then abspielen() end  -- direkt auf den neuen Sender umschalten
end

local function aktualisieren()
  info = kumiki.stream_info()
  knoepfe()
  kumiki.redraw()
end

function on_start()
  liste()
  aktualisieren()
end

function on_config()
  liste()
  aktualisieren()
end

function on_open() aktualisieren() end

function on_button(i)
  info = kumiki.stream_info()
  if i == 1 then wechseln(-1)
  elseif i == 3 then wechseln(1)
  elseif aktiv() then kumiki.stream_pause()
  else abspielen() end
  aktualisieren()
end

function on_stream(zustand)
  aktualisieren()
end

function on_tick()
  info = kumiki.stream_info()
  -- Podcast-Position und Ladeanzeige laufen sichtbar mit
  if info.mine and (info.state == "buffering" or info.state == "connecting" or (info.state == "playing" and not info.live)) then
    kumiki.redraw()
  end
end

function on_close()
  if kumiki.get("stop") == true and aktiv() then kumiki.stream_stop() end
end

-- Lautstärke-Leiste unten antippen
-- ui.width()/ui.height() gibt es nur beim Zeichnen: Größe aus dem letzten on_draw() merken
local seiteW, seiteH = 284, 274

function on_touch(x, y, art)
  if art ~= "tap" then return end
  local w, h = seiteW, seiteH
  if y < h - 52 then return end
  local v = kumiki.volume()
  if x < 52 then v = v - 10
  elseif x > w - 52 then v = v + 10
  else v = math.floor((x - 52) / (w - 104) * 100 + 0.5) end
  kumiki.volume(math.max(0, math.min(100, v)))
  kumiki.redraw()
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
  local mein = meins(s)
  local st = mein and info.state or "idle"
  local pod = istPodcast(s)
  local an = st == "playing"

  -- Kopf: Symbol, Sendername, Art und Position in der Liste
  ui.circle(28, 28, 28, an and "accent" or "surface2")
  ui.icon(pod and "podcasts" or "radio", 28, 28, 32, an and "onaccent" or "accent")
  ui.textbox(70, 4, w - 70, s.name, "sb", "text", "left", 1)
  local art = pod and "Podcast" or "Live-Radio"
  if #sender > 1 then art = art .. " · " .. idx .. " von " .. #sender end
  ui.text(70, 32, art, "xs", "muted")

  -- Was läuft gerade?
  local titel, unter = nil, nil
  if mein and info.title ~= "" then titel = info.title end
  if mein and info.station ~= "" and info.station ~= titel and info.station ~= s.name then unter = info.station end
  if mein and (info.date or "") ~= "" then unter = "Folge vom " .. info.date end
  if not titel then titel = pod and "Neueste Folge" or (mein and info.station ~= "" and info.station or "Bereit zum Abspielen") end
  local th = ui.textbox(0, 74, w, titel, "m", mein and "text" or "muted", "left", 3)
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
  elseif st == "buffering" then
    ui.text(0, y, ZUSTAND[st], "s", "muted")
    ui.bar(0, y + 28, w, 6, (info.buffer or 0) / 100, "muted")
  elseif st == "playing" then
    ui.circle(6, y + 11, 5, "bad")
    ui.text(18, y, "Live" .. (info.kbps > 0 and (" · " .. info.kbps .. " kbit/s") or ""), "s", "muted")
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
