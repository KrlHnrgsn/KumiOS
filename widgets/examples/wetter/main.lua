-- Wetter von Open-Meteo (kein API-Schlüssel nötig). Kompakt: jetzt, heute Höchst/Tiefst,
-- gefühlt, Wind, Luftfeuchte und wann es das nächste Mal regnet. Antippen = neu laden.
local zustand, meldung = "laden", "Lade Wetter …"
local ort, jetzt, heute, regen = nil, nil, nil, nil
local naechstes, stufe = 0, nil

local TEXTE = {
  [0] = "Klar", [1] = "Überwiegend klar", [2] = "Teils bewölkt", [3] = "Bedeckt",
  [45] = "Nebel", [48] = "Nebel", [51] = "Nieselregen", [53] = "Nieselregen", [55] = "Nieselregen",
  [61] = "Leichter Regen", [63] = "Regen", [65] = "Starker Regen", [71] = "Leichter Schnee",
  [73] = "Schnee", [75] = "Starker Schnee", [80] = "Regenschauer", [81] = "Regenschauer",
  [82] = "Heftige Schauer", [95] = "Gewitter", [96] = "Gewitter", [99] = "Gewitter",
}

local function symbol(code, tag)
  if code == 0 then return tag and "sunny" or "clear_night" end
  if code <= 2 then return tag and "partly_cloudy_day" or "partly_cloudy_night" end
  if code == 3 then return "cloud" end
  if code == 45 or code == 48 then return "foggy" end
  if (code >= 71 and code <= 77) or code == 85 or code == 86 then return "ac_unit" end
  if code >= 95 then return "thunderstorm" end
  return "rainy"
end

local function grad(x)
  local v = math.floor((x or 0) + 0.5)
  if v == 0 then v = 0 end
  return string.format("%d°", v)
end

local function fehler(text)
  zustand, meldung = "fehler", text
  -- kurz nach dem Start sind WLAN/Uhrzeit oft noch nicht bereit: dann schnell erneut versuchen
  local bald = text == "kein WLAN" or text == "Uhrzeit noch nicht synchron"
  naechstes = kumiki.millis() + (bald and 5000 or 60000)
  if bald then meldung = "Warte auf Internet …" end
  kumiki.redraw()
end

local function senden(url, s)
  stufe = s
  local ok, err = kumiki.request("GET", url)
  if not ok then stufe = nil; fehler(err or "Netzwerkfehler") end
end

local function laden()
  if stufe then return end
  naechstes = kumiki.millis() + 15 * 60000
  local stadt = kumiki.get("city")
  if not stadt or stadt == "" then fehler("Ort in den Einstellungen eintragen"); return end
  senden("https://geocoding-api.open-meteo.com/v1/search?count=1&language=de&name=" .. kumiki.urlencode(stadt), "ort")
end

-- Wann regnet es das nächste Mal? (stündliche Vorhersage, 3 Tage)
local function naechsterRegen(d)
  local h = d.hourly
  if not (h and h.time and h.precipitation) then return nil end
  local jetztStunde = string.sub(d.current.time or "", 1, 13)  -- "2026-12-01T21"
  local heuteTag = string.sub(jetztStunde, 1, 10)
  for i, t in ipairs(h.time) do
    if string.sub(t, 1, 13) >= jetztStunde then
      local mm = h.precipitation[i] or 0
      local p = h.precipitation_probability and h.precipitation_probability[i] or 0
      if mm >= 0.1 or p >= 60 then
        if string.sub(t, 1, 13) == jetztStunde then return "Es regnet gerade", p end
        local tag = string.sub(t, 1, 10)
        local stunde = tonumber(string.sub(t, 12, 13))
        local wann
        if tag == heuteTag then wann = "Heute"
        else
          local y, m, dd = string.match(tag, "(%d+)-(%d+)-(%d+)")
          local ts = os.time({ year = tonumber(y), month = tonumber(m), day = tonumber(dd), hour = 12 })
          local y2, m2, d2 = string.match(heuteTag, "(%d+)-(%d+)-(%d+)")
          local diff = math.floor((ts - os.time({ year = tonumber(y2), month = tonumber(m2), day = tonumber(d2), hour = 12 })) / 86400 + 0.5)
          local WTAG = { "Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag" }
          wann = diff == 1 and "Morgen" or (diff == 2 and "Übermorgen" or WTAG[os.date("*t", ts).wday])
        end
        return wann .. " ab " .. stunde .. " Uhr", p
      end
    end
  end
  return "Keiner in Sicht (3 Tage)", nil
end

function on_start() laden() end
function on_config() ort = nil; laden() end
function on_touch(x, y, art) if art == "tap" then laden() end end
function on_tick()
  if not stufe and kumiki.millis() >= naechstes then laden() end
end

function on_http(status, body, err)
  local s = stufe
  stufe = nil
  if err or status ~= 200 then fehler(err or ("HTTP " .. status)); return end
  local daten = kumiki.json(body)
  if not daten then fehler("Antwort nicht lesbar"); return end
  if s == "ort" then
    ort = daten.results and daten.results[1]
    if not ort then fehler("Ort nicht gefunden"); return end
    local einheit = kumiki.get("unit") == "Fahrenheit" and "fahrenheit" or "celsius"
    senden("https://api.open-meteo.com/v1/forecast?latitude=" .. ort.latitude .. "&longitude=" .. ort.longitude ..
      "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,relative_humidity_2m,is_day" ..
      "&daily=temperature_2m_max,temperature_2m_min&hourly=precipitation,precipitation_probability" ..
      "&forecast_days=3&timezone=auto&temperature_unit=" .. einheit, "wetter")
  else
    jetzt = daten.current
    heute = daten.daily and { max = daten.daily.temperature_2m_max and daten.daily.temperature_2m_max[1],
                              min = daten.daily.temperature_2m_min and daten.daily.temperature_2m_min[1] }
    if jetzt then
      local text, p = naechsterRegen(daten)
      regen = { text = text, p = p }
    end
    zustand = jetzt and "ok" or "fehler"
    if jetzt then
      kumiki.face(grad(jetzt.temperature_2m) .. " · " .. (TEXTE[jetzt.weather_code or 0] or "Wetter"),
        regen and (regen.p and regen.text or "Kein Regen") or ort.name, symbol(jetzt.weather_code or 0, jetzt.is_day ~= 0))
    end
    kumiki.redraw()
  end
end

-- Kachel unter den Augen: breit (eine Kachel) oder schmal (zwei Kacheln); ohne Uhr höher
function on_face()
  local w, h = ui.width(), ui.height()
  if zustand ~= "ok" or not jetzt then
    ui.icon(zustand == "fehler" and "cloud" or "sync", 12, h / 2, 24, "muted")
    ui.textbox(30, h / 2 - 18, w - 30, zustand == "fehler" and meldung or "Lade Wetter …", "xs", "muted", "left", 2)
    return
  end
  local code = jetzt.weather_code or 0
  local sym = symbol(code, jetzt.is_day ~= 0)
  local text = TEXTE[code] or "Wetter"
  local hl = heute and heute.max and (grad(heute.max) .. " / " .. grad(heute.min)) or nil
  local nass = regen and regen.p
  local rtext = regen and (nass and regen.text or "Kein Regen in Sicht") or "–"
  if w >= 200 then
    -- links Symbol + Temperatur, rechts Zustand, Höchst/Tiefst und nächster Regen
    local oy = math.max(0, (h - 96) // 2)
    ui.icon(sym, 18, oy + 16, 32, "accent")
    ui.text(0, oy + 40, grad(jetzt.temperature_2m), "xl", "text")
    local x = 96
    ui.textbox(x, oy + 2, w - x, text, "sb", "text", "left", 1)
    ui.textbox(x, oy + 26, w - x, (hl and (hl .. " · ") or "") .. "gefühlt " .. grad(jetzt.apparent_temperature), "xs", "muted", "left", 1)
    ui.icon("umbrella", x + 10, oy + 66, 24, nass and "blue" or "muted")
    ui.textbox(x + 26, oy + 54, w - x - 26, rtext, "s", "text", "left", 2)
  else
    local oy = math.max(0, (h - 96) // 2)
    ui.icon(sym, 12, oy + 16, 24, "accent")
    ui.text(28, oy - 2, grad(jetzt.temperature_2m), "l", "text")
    if hl then ui.text(w, oy + 2, grad(heute.max), "xs", "muted", "right"); ui.text(w, oy + 18, grad(heute.min), "xs", "muted", "right") end
    ui.textbox(0, oy + 38, w, text, "xs", "muted", "left", 1)
    ui.icon("umbrella", 9, oy + 70, 24, nass and "blue" or "muted")
    ui.textbox(24, oy + 58, w - 24, nass and regen.text or "Kein Regen", "xs", "text", "left", 2)
  end
end

function on_draw()
  local w, h = ui.width(), ui.height()
  if zustand ~= "ok" then
    ui.icon(zustand == "fehler" and "cloud" or "sync", w / 2, h / 2 - 40, 64, "muted")
    ui.textbox(10, h / 2 + 4, w - 20, meldung, "s", "muted", "center")
    return
  end
  local code = jetzt.weather_code or 0
  -- Kopf: Symbol, aktuelle Temperatur, heute Höchst/Tiefst
  ui.icon(symbol(code, jetzt.is_day ~= 0), 40, 44, 64, "accent")
  ui.text(88, 4, grad(jetzt.temperature_2m), "num", "text")
  if heute and heute.max then
    ui.icon("trending_up", w - 64, 30, 24, "bad")
    ui.text(w, 18, grad(heute.max), "m", "text", "right")
    ui.icon("trending_down", w - 64, 62, 24, "blue")
    ui.text(w, 50, grad(heute.min), "m", "text", "right")
  end
  ui.text(2, 98, TEXTE[code] or "Wetter", "m", "text")
  ui.text(2, 124, ort.name .. " · gefühlt " .. grad(jetzt.apparent_temperature), "s", "muted")
  -- Wind und Luftfeuchte
  local kw = (w - 10) / 2
  ui.rect(0, 158, kw, 52, "surface", 16)
  ui.icon("air", 22, 184, 24, "accent")
  ui.text(42, 173, string.format("%.0f km/h", jetzt.wind_speed_10m or 0), "sb", "text")
  ui.rect(kw + 10, 158, kw, 52, "surface", 16)
  ui.icon("humidity_percentage", kw + 32, 184, 24, "accent")
  ui.text(kw + 52, 173, string.format("%.0f %%", jetzt.relative_humidity_2m or 0), "sb", "text")
  -- Nächster Regen
  ui.rect(0, 220, w, 64, "surface", 16)
  ui.icon("umbrella", 26, 252, 32, regen and regen.p and "blue" or "muted")
  ui.text(56, 230, "Nächster Regen", "xs", "muted")
  ui.textbox(56, 250, w - 56 - (regen and regen.p and regen.p > 0 and 60 or 10), regen and regen.text or "–", "sb", "text", "left", 1)
  if regen and regen.p and regen.p > 0 then ui.text(w - 14, 250, regen.p .. " %", "sb", "blue", "right") end
end
