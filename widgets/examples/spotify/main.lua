-- Spotify-Fernbedienung: Playlists und Titel auf dem Kumiki, abgespielt wird über Spotify Connect auf dem Handy,
-- Computer oder Lautsprecher. Braucht Spotify Premium und eine eigene (kostenlose) Spotify-Developer-App.
-- Anmeldung per OAuth mit PKCE (ohne Client-Secret): QR-Code scannen, anmelden, Adresse der Antwort in die
-- Einstellungen kopieren. Gespeichert wird nur das Refresh-Token (im Widget-Speicher auf dem Gerät).
local REDIRECT = "http://127.0.0.1:8888/callback"
local SCOPES = "playlist-read-private playlist-read-collaborative user-read-playback-state user-modify-playback-state"
local API = "https://api.spotify.com/v1"
local ZEILE = 58
local MAX_TITEL = 300

local rt = kumiki.load("rt", nil)          -- Refresh-Token
local at, atBis = nil, 0                   -- Access-Token und Ablauf (millis)
local verifier = kumiki.load("ver", nil)   -- PKCE
local stateTok = kumiki.load("st", nil)
local geraet = kumiki.load("dev", nil)     -- Ausgabegerät { id, name, fest = vom Nutzer gewählt }
local seiteW, seiteH = 284, 274            -- Größe aus dem letzten on_draw() (ui.width() gibt es nur beim Zeichnen)

local meldung = nil                        -- Fehler- oder Hinweistext
local jetzt = nil                          -- { titel, kuenstler, spielt, pos, dur, seit, geraet, kontext }
local playlists, plWeiter, plLaedt = {}, 0, false
local liste = nil                          -- geöffnete Playlist { id, name, titel = {…}, weiter, laedt }
local ansicht = "jetzt"                    -- "jetzt", "playlists", "titel", "geraete"
local geraeteListe, geraeteLaedt = {}, false
local laut, lautGeht, lautBis = nil, true, 0  -- Lautstärke des Spotify-Geräts (0–100), steuerbar?, eigene Änderung gilt bis
local oben = 1
local offen = false
local abfragenUm = 0                       -- nächstes Abfragen von /me/player (millis)

-- ---------------------------------------------------------------- Hilfen
local function b64url(s)
  local t = kumiki.base64(s):gsub("%+", "-"):gsub("/", "_"):gsub("=", "")
  return t
end

local function txt(v) return type(v) == "string" and v or "" end

local function clientId()
  local c = txt(kumiki.get("client")):gsub("%s", "")
  return c
end

local function neuerVerifier()
  verifier = b64url(kumiki.random(48))  -- 64 Zeichen
  stateTok = b64url(kumiki.random(9))
  kumiki.save("ver", verifier)
  kumiki.save("st", stateTok)
end

local function anmeldeAdresse()
  if not verifier or not stateTok then neuerVerifier() end
  local u = kumiki.urlencode
  return "https://accounts.spotify.com/authorize?response_type=code&client_id=" .. u(clientId()) ..
      "&scope=" .. u(SCOPES) .. "&redirect_uri=" .. u(REDIRECT) ..
      "&code_challenge_method=S256&code_challenge=" .. b64url(kumiki.sha256(verifier)) .. "&state=" .. stateTok
end

local function kuenstler(t)
  local n = {}
  if type(t) == "table" then
    for _, a in ipairs(t) do
      if type(a) == "table" and a.name then n[#n + 1] = a.name end
      if #n == 3 then break end
    end
  end
  return table.concat(n, ", ")
end

local function zeit(ms)
  local s = math.max(0, math.floor((ms or 0) / 1000))
  return string.format("%d:%02d", s // 60, s % 60)
end

local function abmelden(grund)
  rt, at, atBis = nil, nil, 0
  kumiki.save("rt", nil)
  neuerVerifier()
  playlists, plWeiter, liste, jetzt = {}, 0, nil, nil
  ansicht = "jetzt"
  meldung = grund
end

-- ---------------------------------------------------------------- Anfragen (nacheinander, on_http kennt keine Kennung)
local schlange = {}
local laufend = nil
local wiederUm = 0

local function form(t)
  local p = {}
  for _, kv in ipairs(t) do p[#p + 1] = kv[1] .. "=" .. kumiki.urlencode(kv[2]) end
  return table.concat(p, "&")
end

local function senden()
  if laufend or #schlange == 0 or kumiki.millis() < wiederUm then return end
  local r = schlange[1]
  if r.api and (not at or kumiki.millis() > atBis) then
    if not rt then
      schlange = {}
      return
    end
    r = { art = "refresh" }
    table.insert(schlange, 1, r)
  end
  local m, url, body, h
  local formH = { ["Content-Type"] = "application/x-www-form-urlencoded" }
  if r.art == "refresh" then
    m, url, h = "POST", "https://accounts.spotify.com/api/token", formH
    body = form({ { "grant_type", "refresh_token" }, { "refresh_token", rt }, { "client_id", clientId() } })
  elseif r.art == "code" then
    m, url, h = "POST", "https://accounts.spotify.com/api/token", formH
    body = form({ { "grant_type", "authorization_code" }, { "code", r.code }, { "redirect_uri", REDIRECT },
      { "client_id", clientId() }, { "code_verifier", verifier or "" } })
  else
    m, url, body = r.m, API .. r.pfad, r.body
    h = { Authorization = "Bearer " .. at }
    if body then h["Content-Type"] = "application/json" end
  end
  local ok, err = kumiki.request(m, url, body, h)
  if ok then
    table.remove(schlange, 1)
    laufend = r
  elseif err == "beschäftigt" or err == "kein WLAN" or err == "Uhrzeit noch nicht synchron" then
    wiederUm = kumiki.millis() + 2000   -- gleich noch einmal
  else
    table.remove(schlange, 1)
    meldung = err
    kumiki.redraw()
  end
end

local function api(art, m, pfad, body, extra)
  local r = extra or {}
  r.art, r.m, r.pfad, r.body, r.api = art, m, pfad, body, true
  -- dieselbe Abfrage nicht doppelt einreihen
  if m == "GET" then
    for _, q in ipairs(schlange) do
      if q.pfad == pfad then return end
    end
    if laufend and laufend.pfad == pfad then return end
  end
  schlange[#schlange + 1] = r
  senden()
end

local function abfragen(nachMs)
  abfragenUm = kumiki.millis() + (nachMs or 0)
end

local function ladePlaylists()
  if plLaedt or plWeiter < 0 then return end
  plLaedt = true
  -- 10 pro Seite: ganze Playlist-Objekte sind groß (Antworten höchstens 32 KiB)
  api("playlists", "GET", "/me/playlists?limit=10&offset=" .. plWeiter)
end

local FELDER = "next,items(item(name,uri,duration_ms,artists(name)),track(name,uri,duration_ms,artists(name)))"

local function ladeTitel(mitFeldern)
  if not liste or liste.laedt or liste.weiter < 0 or #liste.titel >= MAX_TITEL then return end
  liste.laedt = true
  -- mit Feldauswahl sind 50 Titel klein; ohne (Rückfall) sind Titel-Objekte groß, daher nur 15
  local pfad = "/playlists/" .. liste.id .. "/items?offset=" .. liste.weiter
  if mitFeldern ~= false then pfad = pfad .. "&limit=50&fields=" .. kumiki.urlencode(FELDER) else pfad = pfad .. "&limit=15" end
  api("titel", "GET", pfad, nil, { felder = mitFeldern ~= false, id = liste.id })
end

local function spiele(body, auchOhneGeraet)
  local pfad = "/me/player/play"
  if geraet and geraet.id and not auchOhneGeraet then pfad = pfad .. "?device_id=" .. kumiki.urlencode(geraet.id) end
  api("spielen", "PUT", pfad, body, { nachricht = body })
end

local function befehl(m, pfad)
  api("befehl", m, pfad)
end

-- Lautstärke des Geräts, auf dem Spotify spielt (mehrere Tipps hintereinander ergeben eine Anfrage)
local function setzeLaut(v)
  v = math.max(0, math.min(100, math.floor(v + 0.5)))
  laut, lautBis = v, kumiki.millis() + 4000
  local pfad = "/me/player/volume?volume_percent=" .. v
  for _, q in ipairs(schlange) do
    if q.art == "laut" then
      q.pfad = pfad
      return
    end
  end
  api("laut", "PUT", pfad)
end

local function ladeGeraete()
  if geraeteLaedt then return end
  geraeteLaedt = true
  api("geraeteliste", "GET", "/me/player/devices")
end

local knopfSpielt = nil   -- Zustand, den der mittlere Knopf gerade zeigt
local knoepfe             -- weiter unten definiert

-- ---------------------------------------------------------------- Antworten
local function fehlerText(status, body)
  local j = body and body ~= "" and kumiki.json(body)
  local e = type(j) == "table" and j.error
  local grund = type(e) == "table" and (e.reason or e.message) or nil
  if grund == "PREMIUM_REQUIRED" or (status == 403 and txt(grund):find("Premium")) then
    return "Dafür braucht es Spotify Premium."
  elseif grund == "VOLUME_CONTROL_DISALLOW" then
    lautGeht = false
    return "Dieses Gerät lässt seine Lautstärke nicht fernsteuern (z. B. iPhone) – bitte am Gerät einstellen."
  elseif grund == "NO_ACTIVE_DEVICE" then
    return "Kein aktives Gerät – öffne Spotify auf dem Handy oder Computer."
  elseif status == 429 then
    return "Spotify: zu viele Anfragen – kurz warten."
  elseif status == 403 then
    return "Spotify verweigert den Zugriff (403)" .. (grund and (": " .. grund) or "") .. "."
  end
  return "Spotify-Fehler " .. status .. (grund and (": " .. grund) or "")
end

local function nachToken(status, body, r)
  local j = status == 200 and kumiki.json(body)
  if type(j) == "table" and j.access_token then
    at = j.access_token
    atBis = kumiki.millis() + math.max(60, (tonumber(j.expires_in) or 3600) - 120) * 1000
    if type(j.refresh_token) == "string" and j.refresh_token ~= rt then
      rt = j.refresh_token  -- Spotify kann das Refresh-Token austauschen; das alte gilt dann nicht mehr
      kumiki.save("rt", rt)
    end
    if r.art == "code" then
      meldung = nil
      neuerVerifier()
      ladePlaylists()
      abfragen(0)
    end
    return
  end
  schlange = {}
  local e = type(kumiki.json(body or "")) == "table" and kumiki.json(body).error
  if r.art == "code" then
    meldung = "Anmeldung fehlgeschlagen (" .. txt(e) .. "). Bitte den QR-Code neu scannen."
    neuerVerifier()
  elseif e == "invalid_grant" or e == "invalid_client" then
    abmelden("Anmeldung abgelaufen – bitte neu anmelden.")
  else
    meldung = "Anmeldung bei Spotify fehlgeschlagen (" .. status .. ")."
  end
end

function on_http(status, body, err)
  local r = laufend
  laufend = nil
  if not r then return end
  if err or status == 0 then
    meldung = "Keine Verbindung zu Spotify" .. (err and (": " .. err) or "")
    if r.art == "playlists" then plLaedt = false end
    if r.art == "titel" and liste then liste.laedt = false end
  elseif r.art == "refresh" or r.art == "code" then
    nachToken(status, body, r)
  elseif status == 401 and not r.nochmal then
    at = nil            -- Token abgelaufen: erneuern und noch einmal
    r.nochmal = true
    table.insert(schlange, 1, r)
  elseif r.art == "spielen" and status == 404 and not r.mitGeraet then
    -- kein aktives Gerät: Geräte abfragen und dann gezielt dort starten
    api("geraete", "GET", "/me/player/devices", nil, { danach = r })
  elseif status >= 300 then
    if r.art == "titel" and r.felder and status == 400 then
      liste.laedt = false
      ladeTitel(false)   -- ohne Feldauswahl versuchen
    elseif r.art ~= "jetzt" or status ~= 404 then
      meldung = fehlerText(status, body)
      if r.art == "playlists" then plLaedt = false end
      if r.art == "titel" and liste then liste.laedt = false; liste.weiter = -1 end
    end
  elseif r.art == "playlists" then
    plLaedt = false
    local j = kumiki.json(body)
    if type(j) == "table" and type(j.items) == "table" then
      plWeiter = plWeiter + #j.items
      for _, p in ipairs(j.items) do
        if type(p) == "table" and p.id then
          local anzahl = (type(p.items) == "table" and p.items.total) or (type(p.tracks) == "table" and p.tracks.total) or nil
          playlists[#playlists + 1] = { id = p.id, name = txt(p.name), anzahl = anzahl,
            von = type(p.owner) == "table" and txt(p.owner.display_name) or "" }
        end
      end
      if type(j.next) ~= "string" or #playlists >= 100 then plWeiter = -1 end
    else
      plWeiter = -1
    end
  elseif r.art == "titel" then
    if liste and liste.id == r.id then
      liste.laedt = false
      local j = kumiki.json(body)
      local n0 = #liste.titel
      if type(j) == "table" and type(j.items) == "table" then
        for _, e in ipairs(j.items) do
          local t = type(e) == "table" and (type(e.item) == "table" and e.item or e.track)
          liste.pos = (liste.pos or 0) + 1
          if type(t) == "table" and t.name then
            liste.titel[#liste.titel + 1] = { name = txt(t.name), von = kuenstler(t.artists), dur = tonumber(t.duration_ms) or 0,
              uri = txt(t.uri), nr = liste.pos - 1 }
          end
        end
        liste.weiter = (type(j.next) == "string" and #liste.titel < MAX_TITEL) and liste.pos or -1
      else
        liste.weiter = -1
      end
      if #liste.titel == n0 and liste.weiter < 0 and n0 == 0 then meldung = "Die Playlist ist leer." end
    end
  elseif r.art == "geraete" then
    local j = kumiki.json(body)
    local wahl = nil
    if type(j) == "table" and type(j.devices) == "table" then
      for _, d in ipairs(j.devices) do
        if type(d) == "table" and d.id and not d.is_restricted then
          if geraet and d.id == geraet.id then wahl = d break end
          if not wahl or d.is_active or (d.type == "Smartphone" and not wahl.is_active) then wahl = d end
        end
      end
    end
    if wahl then
      geraet = { id = wahl.id, name = txt(wahl.name), fest = geraet and geraet.fest and geraet.id == wahl.id or nil }
      kumiki.save("dev", geraet)
      local d = r.danach
      api("spielen", "PUT", "/me/player/play?device_id=" .. kumiki.urlencode(wahl.id), d.nachricht, { nachricht = d.nachricht, mitGeraet = true })
    else
      meldung = "Kein Spotify-Gerät gefunden – öffne Spotify auf dem Handy oder Computer und versuche es noch einmal."
    end
  elseif r.art == "geraeteliste" then
    geraeteLaedt = false
    geraeteListe = {}
    local j = kumiki.json(body)
    if type(j) == "table" and type(j.devices) == "table" then
      for _, d in ipairs(j.devices) do
        if type(d) == "table" and d.id then
          geraeteListe[#geraeteListe + 1] = { id = d.id, name = txt(d.name), typ = txt(d.type), aktiv = d.is_active == true,
            gesperrt = d.is_restricted == true, vol = tonumber(d.volume_percent) }
        end
      end
    end
  elseif r.art == "jetzt" then
    if status == 204 or body == "" then
      jetzt = nil
    else
      local j = kumiki.json(body)
      if type(j) == "table" then
        local t = type(j.item) == "table" and j.item or {}
        jetzt = { titel = txt(t.name), kuenstler = kuenstler(t.artists), spielt = j.is_playing == true,
          pos = tonumber(j.progress_ms) or 0, dur = tonumber(t.duration_ms) or 0, seit = kumiki.millis(),
          geraet = type(j.device) == "table" and txt(j.device.name) or "",
          kontext = type(j.context) == "table" and txt(j.context.uri) or "" }
        if type(j.device) == "table" and kumiki.millis() > lautBis then
          laut = tonumber(j.device.volume_percent)
          lautGeht = j.device.supports_volume ~= false
        end
        if type(j.device) == "table" and j.device.id and not j.device.is_restricted then
          if not geraet or (not geraet.fest and geraet.id ~= j.device.id) then
            geraet = { id = j.device.id, name = txt(j.device.name) }
            kumiki.save("dev", geraet)
          end
        end
        if jetzt.titel == "" and j.currently_playing_type == "episode" then jetzt.titel = "Podcast-Folge" end
      end
    end
  else -- "spielen", "befehl"
    meldung = nil
    abfragen(700)   -- Spotify braucht einen Moment, bis der neue Stand abrufbar ist
  end
  senden()
  -- Abspielen/Pause-Knopf an den echten Zustand anpassen
  local spielt = jetzt and jetzt.spielt or false
  if spielt ~= knopfSpielt then knoepfe() end
  kumiki.redraw()
end

-- ---------------------------------------------------------------- Bedienung
function knoepfe()
  knopfSpielt = jetzt and jetzt.spielt or false
  if not rt then
    kumiki.buttons({})
  elseif ansicht ~= "jetzt" then
    kumiki.buttons({
      { label = "Zurück", icon = "arrow_back" },
      { label = "", icon = "expand_less" },
      { label = "", icon = "expand_more" },
    })
  else
    local spielt = jetzt and jetzt.spielt
    kumiki.buttons({
      { label = "", icon = "skip_previous" },
      spielt and { label = "Pause", icon = "pause" } or { label = "Abspielen", icon = "play_arrow" },
      { label = "", icon = "skip_next" },
    })
  end
end

local function aktualisieren()
  knoepfe()
  kumiki.redraw()
end

local function nachVorn(d)
  oben = math.max(1, oben + d)
  local n = ansicht == "playlists" and #playlists or (ansicht == "geraete" and #geraeteListe) or (liste and #liste.titel or 0)
  -- beim Blättern ans Ende rechtzeitig weiterladen
  if ansicht ~= "geraete" and oben + 6 >= n then
    if ansicht == "playlists" then ladePlaylists() else ladeTitel() end
  end
end

local function einlesen()
  -- Antwort-Adresse aus den Einstellungen: http://127.0.0.1:8888/callback?code=…&state=…
  local a = txt(kumiki.get("antwort")):gsub("%s", "")
  if a == "" then return end
  local code = a:match("[?&]code=([^&#]+)")
  local st = a:match("[?&]state=([^&#]+)")
  local fehler = a:match("[?&]error=([^&#]+)")
  if not code and not fehler and a:match("^[%w_%-]+$") and #a > 40 then code = a end
  if fehler then
    meldung = "Anmeldung abgebrochen (" .. fehler .. ")."
    return
  end
  if not code then
    meldung = "In „Antwort-Adresse“ steht keine Spotify-Antwort (…/callback?code=…)."
    return
  end
  local kennung = code:sub(1, 24)
  if kumiki.load("used", "") == kennung then return end  -- schon eingelöst
  if st and stateTok and st ~= stateTok then
    meldung = "Diese Antwort gehört zu einem älteren QR-Code – bitte den aktuellen scannen."
    return
  end
  kumiki.save("used", kennung)
  meldung = "Melde an …"
  schlange[#schlange + 1] = { art = "code", code = code }
  senden()
end

local function pruefeClient()
  local cid = clientId()
  if cid ~= kumiki.load("cid", "") then
    kumiki.save("cid", cid)
    if rt or verifier then abmelden(nil) end
  end
end

local function linkInsProtokoll()
  if not rt and clientId() ~= "" then print("Spotify-Anmeldung (auch am Computer öffnen): " .. anmeldeAdresse()) end
end

function on_start()
  pruefeClient()
  linkInsProtokoll()
  if rt then
    ladePlaylists()
    abfragen(0)
  else
    einlesen()
  end
  aktualisieren()
end

function on_config()
  local vorher = kumiki.load("cid", "")
  pruefeClient()
  if vorher ~= clientId() then linkInsProtokoll() end
  if not rt then einlesen() end
  aktualisieren()
end

function on_open()
  offen = true
  if rt then
    abfragen(0)
    if #playlists == 0 then ladePlaylists() end
  end
  aktualisieren()
end

function on_close()
  offen = false
  if ansicht ~= "jetzt" then
    ansicht = "jetzt"
    knoepfe()
  end
end

function on_tick()
  senden()
  if not rt then return end
  local t = kumiki.millis()
  if t >= abfragenUm then
    -- offen: alle 8 s; im Hintergrund nur, solange etwas läuft (für die Kachel)
    if offen then abfragenUm = t + 8000
    elseif jetzt and jetzt.spielt then abfragenUm = t + 60000
    else abfragenUm = t + 300000 end
    if offen or (jetzt and jetzt.spielt) then api("jetzt", "GET", "/me/player") end
  end
  if offen and jetzt and jetzt.spielt then kumiki.redraw() end
end

function on_button(i)
  if not rt then return end
  if ansicht ~= "jetzt" then
    if i == 1 then
      if ansicht == "titel" then ansicht, oben = "playlists", 1 else ansicht = "jetzt" end
    elseif i == 2 then nachVorn(-3)
    else nachVorn(3) end
  else
    meldung = nil
    if i == 1 then befehl("POST", "/me/player/previous")
    elseif i == 3 then befehl("POST", "/me/player/next")
    elseif jetzt and jetzt.spielt then
      jetzt.spielt = false
      befehl("PUT", "/me/player/pause")
    else
      if jetzt then jetzt.spielt, jetzt.seit = true, kumiki.millis() end
      spiele(nil)
    end
  end
  aktualisieren()
end

function on_touch(x, y, art)
  if not rt then return end
  if ansicht == "jetzt" then
    if art ~= "tap" then return end
    local w, h = seiteW, seiteH
    if y >= h - 52 then
      -- Lautstärke-Leiste
      if not lautGeht then
        meldung = "Dieses Gerät lässt seine Lautstärke nicht fernsteuern (z. B. iPhone) – bitte am Gerät einstellen."
      else
        local v = laut or 50
        if x < 52 then v = v - 10
        elseif x > w - 52 then v = v + 10
        else v = (x - 52) / (w - 104) * 100 end
        setzeLaut(v)
      end
    elseif y < 60 and x < w - 40 then
      -- Gerät wählen, auf dem der Ton kommt
      ansicht, oben, meldung = "geraete", 1, nil
      ladeGeraete()
    else
      ansicht, oben, meldung = "playlists", 1, nil
      if #playlists == 0 then ladePlaylists() end
    end
    aktualisieren()
    return
  end
  if art == "up" then nachVorn(3)
  elseif art == "down" then nachVorn(-3)
  elseif art == "tap" and y >= 30 then
    local i = oben + (y - 30) // ZEILE
    if ansicht == "geraete" then
      local d = geraeteListe[i]
      if d and d.gesperrt then
        meldung = "„" .. d.name .. "“ lässt sich von Spotify-Apps nicht steuern."
      elseif d then
        geraet = { id = d.id, name = d.name, fest = true }  -- gewählt: dorthin spielen, auch wenn Spotify woanders hin will
        kumiki.save("dev", geraet)
        if jetzt then jetzt.geraet = d.name end
        laut, lautBis = d.vol, kumiki.millis() + 4000
        api("wechsel", "PUT", "/me/player", kumiki.encode({ device_ids = { d.id }, play = true }))
        ansicht = "jetzt"
      end
    elseif ansicht == "playlists" then
      local p = playlists[i]
      if p then
        liste = { id = p.id, name = p.name, titel = {}, weiter = 0, laedt = false, pos = 0 }
        ansicht, oben, meldung = "titel", 1, nil
        ladeTitel()
      end
    elseif liste and liste.titel[i] then
      local t = liste.titel[i]
      spiele(kumiki.encode({ context_uri = "spotify:playlist:" .. liste.id, offset = { position = t.nr } }))
      jetzt = { titel = t.name, kuenstler = t.von, spielt = true, pos = 0, dur = t.dur, seit = kumiki.millis(),
        geraet = geraet and geraet.name or "", kontext = "" }
      ansicht = "jetzt"
    end
  end
  aktualisieren()
end

-- ---------------------------------------------------------------- Zeichnen
local function zeichneAnmeldung(w, h)
  local cid = clientId()
  ui.icon("music_note", 14, 14, 24, "accent")
  ui.text(32, 4, "Spotify verbinden", "sb", "text")
  if cid == "" then
    ui.textbox(0, 40, w, "Einmalig einrichten (Spotify Premium nötig):\n" ..
      "1. developer.spotify.com → Dashboard → „Create app“, als Redirect-URI eintragen:\n" .. REDIRECT ..
      "\n„Web API“ anhaken und speichern.\n" ..
      "2. Die Client-ID im Browser unter Widgets → Spotify → Einstellungen eintragen.", "s", "muted", "left", 14)
  else
    -- möglichst groß, damit die Handykamera den langen Anmelde-Link sicher liest
    local g = math.min(w, h - 92)
    local qr = ui.qr(anmeldeAdresse(), w / 2, 32 + g / 2, g)
    if not qr then ui.text(w / 2, 120, "QR-Code zu lang", "s", "bad", "center") end
    ui.textbox(0, 36 + g, w, meldung or ("Scannen und anmelden. Die Seite danach lädt nicht – ihre Adresse kopieren und in den " ..
      "Widget-Einstellungen bei „Antwort-Adresse“ einfügen."), "xs", meldung and "bad" or "muted", "left", 3)
    return
  end
  if meldung then ui.textbox(0, h - 40, w, meldung, "xs", "bad", "left", 2) end
end

local function zeile(y, w, icon, farbe, titel, unter, hervor)
  ui.rect(0, y + 2, w, ZEILE - 6, hervor and "surface2" or "surface", 12)
  ui.icon(icon, 20, y + ZEILE // 2 - 1, 24, farbe)
  ui.textbox(40, y + 7, w - 48, titel, "s", "text", "left", 1)
  ui.textbox(40, y + 29, w - 48, unter, "xs", hervor and "accent" or "muted", "left", 1)
end

local function zeichneListe(w, h)
  local eintraege = ansicht == "playlists" and playlists or (ansicht == "geraete" and geraeteListe) or (liste and liste.titel or {})
  local kopf = ansicht == "playlists" and "Deine Playlists" or (ansicht == "geraete" and "Ton abspielen auf …") or (liste and liste.name or "")
  ui.icon(ansicht == "playlists" and "library_music" or (ansicht == "geraete" and "devices") or "queue_music", 12, 12, 24, "accent")
  local n = #eintraege
  local laedt = (ansicht == "playlists" and plLaedt) or (ansicht == "titel" and liste and liste.laedt) or (ansicht == "geraete" and geraeteLaedt)
  if n == 0 then
    ui.textbox(30, 2, w - 30, kopf, "sb", "text", "left", 1)
    local leer = ansicht == "geraete" and "Kein Gerät gefunden. Öffne Spotify auf dem Handy, Computer oder Lautsprecher – dann erscheint es hier." or "Keine Einträge"
    ui.textbox(10, h / 2 - 30, w - 20, laedt and "Lade …" or (meldung or leer), "s", laedt and "muted" or "bad", "center", 5)
    return
  end
  local sichtbar = math.max(1, (h - 30) // ZEILE)
  if oben > math.max(1, n - sichtbar + 1) then oben = math.max(1, n - sichtbar + 1) end
  local mehr = (ansicht == "playlists" and plWeiter >= 0) or (ansicht == "titel" and liste and liste.weiter >= 0)
  local zaehler = oben .. "–" .. math.min(n, oben + sichtbar - 1) .. (mehr and "" or (" von " .. n))
  local zw = zaehler ~= "" and (ui.textwidth(zaehler, "xs") + 8) or 0
  if zaehler ~= "" then ui.text(w, 6, zaehler, "xs", "muted", "right") end
  ui.textbox(30, 2, w - 30 - zw, kopf, "sb", "text", "left", 1)
  local y = 30
  for i = oben, math.min(n, oben + sichtbar - 1) do
    local e = eintraege[i]
    if ansicht == "geraete" then
      local unter = e.aktiv and "spielt hier" or (e.gesperrt and "nicht steuerbar" or "antippen, um hier zu spielen")
      if e.vol then unter = unter .. " · " .. e.vol .. " %" end
      zeile(y, w, e.typ == "Smartphone" and "smartphone" or "devices", e.aktiv and "accent" or "muted", e.name, unter, e.aktiv)
    elseif ansicht == "playlists" then
      local unter = e.anzahl and (e.anzahl .. " Titel") or ""
      if e.von ~= "" then unter = unter .. (unter ~= "" and " · " or "") .. e.von end
      zeile(y, w, "queue_music", "accent", e.name, unter, false)
    else
      local laeuft = jetzt and jetzt.titel == e.name and jetzt.spielt
      zeile(y, w, laeuft and "play_arrow" or "music_note", laeuft and "accent" or "muted", e.name,
        (e.von ~= "" and (e.von .. " · ") or "") .. zeit(e.dur), laeuft)
    end
    y = y + ZEILE
  end

  if meldung then
    ui.rect(0, h - 46, w, 44, "surface2", 12)
    ui.textbox(8, h - 42, w - 16, meldung, "xs", "bad", "left", 2)
  end
end


function on_draw()
  local w, h = ui.width(), ui.height()
  seiteW, seiteH = w, h
  if not rt then
    zeichneAnmeldung(w, h)
    return
  end
  if ansicht ~= "jetzt" then
    zeichneListe(w, h)
    return
  end
  local spielt = jetzt and jetzt.spielt
  ui.circle(28, 28, 28, spielt and "accent" or "surface2")
  ui.icon(spielt and "music_note" or "headphones", 28, 28, 32, spielt and "onaccent" or "accent")
  ui.textbox(70, 4, w - 110, "Spotify", "sb", "text", "left", 1)
  -- Gerät, auf dem der Ton kommt (antippen zum Wechseln)
  local wo = (jetzt and jetzt.geraet ~= "" and jetzt.geraet) or (geraet and geraet.name) or nil
  ui.icon("devices", 80, 40, 24, "accent")
  ui.textbox(96, 32, w - 136, wo and ("Ton: " .. wo) or "Gerät wählen", "xs", "accent", "left", 1)
  ui.circle(w - 16, 22, 16, "surface2")
  ui.icon("library_music", w - 16, 22, 24, "accent")

  if jetzt and jetzt.titel ~= "" then
    local th = ui.textbox(0, 74, w, jetzt.titel, "m", "text", "left", 2)
    ui.textbox(0, 74 + th + 4, w, jetzt.kuenstler, "s", "muted", "left", 1)
  else
    ui.textbox(0, 74, w, "Gerade läuft nichts. Tippe auf die Seite, um eine Playlist zu wählen.", "s", "muted", "left", 3)
  end

  -- Fortschritt bzw. Hinweis
  local y = h - 100
  if meldung then
    ui.rect(0, y - 8, w, 50, "surface2", 12)
    ui.textbox(8, y - 4, w - 16, meldung, "xs", "bad", "left", 3)
  elseif jetzt and jetzt.dur > 0 then
    local pos = jetzt.pos + (jetzt.spielt and (kumiki.millis() - jetzt.seit) or 0)
    pos = math.min(pos, jetzt.dur)
    ui.bar(0, y, w, 8, pos / jetzt.dur, jetzt.spielt and "accent" or "muted")
    ui.text(0, y + 14, zeit(pos), "xs", "muted")
    ui.text(w, y + 14, (jetzt.spielt and "" or "Pausiert · ") .. zeit(jetzt.dur), "xs", "muted", "right")
  end

  -- Lautstärke des Spotify-Geräts
  local vy = h - 44
  ui.rect(0, vy, w, 44, "surface", 22)
  if lautGeht then
    ui.icon("remove", 26, vy + 22, 24, "text")
    ui.icon("add", w - 26, vy + 22, 24, "text")
    if laut then
      ui.bar(52, vy + 18, w - 104, 8, laut / 100, laut > 0 and "accent" or "muted")
    else
      ui.text(w / 2, vy + 13, "Lautstärke", "xs", "muted", "center")
    end
  else
    ui.icon("volume_up", 26, vy + 22, 24, "muted")
    ui.textbox(48, vy + 5, w - 56, "Lautstärke am Gerät einstellen", "xs", "muted", "left", 2)
  end
end

function on_face()
  local w, h = ui.width(), ui.height()
  local spielt = jetzt and jetzt.spielt
  local titel = (jetzt and jetzt.titel ~= "" and jetzt.titel) or (rt and "Bereit" or "Nicht verbunden")
  local von = (jetzt and jetzt.kuenstler ~= "" and jetzt.kuenstler) or "Spotify"
  local farbe = spielt and "accent" or "muted"
  if w >= 200 then
    local cy = h // 2
    ui.circle(22, cy, 22, spielt and "accent" or "surface2")
    ui.icon(spielt and "music_note" or "headphones", 22, cy, 24, spielt and "onaccent" or "accent")
    local hz = ui.textbox(56, 0, w - 56, titel, "m", "text", "left", 2, false)
    local top = cy - (17 + 4 + hz) // 2
    ui.textbox(56, top, w - 56, von, "xs", farbe, "left", 1)
    ui.textbox(56, top + 21, w - 56, titel, "m", "text", "left", 2)
  else
    local zeilen = h > 120 and 4 or 3
    local hz = ui.textbox(0, 0, w, titel, "sb", "text", "left", zeilen, false)
    local top = math.max(0, (h - 28 - hz) // 2)
    ui.icon(spielt and "music_note" or "headphones", 10, top + 12, 24, farbe)
    ui.textbox(26, top + 3, w - 26, von, "xs", farbe, "left", 1)
    ui.textbox(0, top + 28, w, titel, "sb", "text", "left", zeilen)
  end
end
