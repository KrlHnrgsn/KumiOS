-- Timer mit Weckton (braucht einen Lautsprecher, siehe "requires" im Manifest)
local gesamt = kumiki.load("zuletzt", 300)  -- eingestellte Sekunden (Standard 5 min)
local rest = gesamt
local ende = nil         -- kumiki.millis() beim Ablauf (nil = steht)
local klingelt = false
local klingelSeit = 0
local naechsterTon = 0

local TOENE = {
  Glocke = { { 1318, 140 }, { 988, 140 }, { 1318, 260 } },
  Piepen = { { 2000, 90 }, { 2000, 90 }, { 2000, 90 } },
  Melodie = { { 784, 150 }, { 988, 150 }, { 1175, 150 }, { 1568, 300 } },
}

local function uebrig()
  if ende then return math.max(0, (ende - kumiki.millis()) / 1000) end
  return rest
end

local function mmss(s)
  s = math.ceil(s)
  if s >= 3600 then return string.format("%d:%02d:%02d", s // 3600, (s % 3600) // 60, s % 60) end
  return string.format("%02d:%02d", s // 60, s % 60)
end

local function knoepfe()
  if klingelt then
    kumiki.buttons({ { label = "Stopp", icon = "stop" } })
  elseif ende then
    kumiki.buttons({ { label = "Pause", icon = "pause" }, { label = "Zurücksetzen", icon = "restart_alt" } })
  else
    kumiki.buttons({ { label = "+1 Min" }, { label = "+5 Min" },
      { label = rest < gesamt and rest > 0 and "Weiter" or "Start", icon = "play_arrow" },
      { label = "Zurücksetzen", icon = "restart_alt" } })
  end
end

local function kachel()
  if klingelt then kumiki.face("Timer", "Abgelaufen!", "alarm")
  elseif ende then kumiki.face("Timer läuft", mmss(uebrig()), "alarm")
  else kumiki.face("Timer", mmss(rest), "alarm") end
end

local function klingeln()
  local folge = TOENE[kumiki.get("ton") or "Glocke"] or TOENE.Glocke
  for _, t in ipairs(folge) do kumiki.tone(t[1], t[2]) end
end

function on_start() knoepfe(); kachel(); kumiki.redraw() end

function on_button(i)
  if klingelt then
    klingelt = false
    rest = gesamt
    ui.animate(false)
  elseif ende then
    if i == 1 then rest = uebrig(); ende = nil          -- Pause
    else ende = nil; rest = gesamt end                   -- Zurücksetzen
  else
    if i == 1 or i == 2 then
      if rest == gesamt or rest <= 0 then gesamt = (rest <= 0 and 0 or gesamt) end
      local plus = i == 1 and 60 or 300
      if rest == gesamt then gesamt = math.min(gesamt + plus, 99 * 60); rest = gesamt
      else rest = math.min(rest + plus, 99 * 60); gesamt = math.max(gesamt, rest) end
    elseif i == 3 then
      if rest <= 0 then rest = gesamt end
      if rest > 0 then
        ende = kumiki.millis() + rest * 1000
        kumiki.save("zuletzt", gesamt)
      end
    else
      gesamt, rest = 300, 300
    end
  end
  knoepfe(); kachel(); kumiki.redraw()
end

function on_tick()
  if ende and uebrig() <= 0 then
    ende = nil
    rest = 0
    klingelt = true
    klingelSeit = kumiki.millis()
    naechsterTon = 0
    kumiki.notify("Timer abgelaufen!")
    kumiki.mood("erstaunt", 5)
    ui.animate(true)
    knoepfe()
  end
  if klingelt then
    if kumiki.millis() >= naechsterTon then
      klingeln()
      naechsterTon = kumiki.millis() + 2500
    end
    if kumiki.millis() - klingelSeit > 60000 then  -- nach einer Minute von selbst aufhören
      klingelt = false; rest = gesamt; ui.animate(false); knoepfe()
    end
  end
  kachel()
  if ende or klingelt then kumiki.redraw() end
end

function on_draw()
  local w, h = ui.width(), ui.height()
  local cx, cy = w / 2, h / 2 - 6
  local r = math.min(w, h) / 2 - 14
  local u = uebrig()
  local anteil = gesamt > 0 and u / gesamt or 0
  ui.ring(cx, cy, r, 12, "surface2")
  if klingelt then
    local puls = ui.reduced() and 1 or (0.5 + 0.5 * math.sin(kumiki.millis() / 150))
    ui.circle(cx, cy, r - 18, "accent", math.floor(60 + 120 * puls))
    ui.icon("alarm", cx, cy - 18, 64, "text")
    ui.text(cx, cy + 22, "Abgelaufen!", "l", "text", "center")
    return
  end
  if anteil > 0.001 then ui.ring(cx, cy, r, 12, "accent", 0, anteil * 360) end
  ui.text(cx, cy - 42, mmss(u), "num", "text", "center")
  ui.text(cx, cy + 36, ende and "läuft" or (u < gesamt and u > 0 and "pausiert" or "bereit"), "s", "muted", "center")
end
