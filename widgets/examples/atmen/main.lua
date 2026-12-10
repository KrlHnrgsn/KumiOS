-- Atempause: startet beim Öffnen automatisch und wiederholt sich, solange das Widget offen ist.
local VORBEREITUNG = 3000
local start = 0          -- millis() beim Öffnen
local zuege = 0

local function dauer()
  return (kumiki.get("ein") or 4) * 1000, (kumiki.get("halten") or 2) * 1000, (kumiki.get("aus") or 6) * 1000
end

local function neu()
  start = kumiki.millis()
  ui.animate(true)
end

local function kachel()
  local e, hz, a = dauer()
  local t = string.format("Ein %d · Halten %d · Aus %d s", e // 1000, hz // 1000, a // 1000)
  if hz == 0 then t = string.format("Ein %d · Aus %d s", e // 1000, a // 1000) end
  kumiki.face("Atempause", t, "self_improvement")
end

function on_start() neu(); kachel() end
function on_open() neu() end      -- bei jedem Öffnen von vorn
function on_config() neu(); kachel() end

-- Phase bestimmen: liefert Name, Anteil (0..1) in der Phase, Restsekunden, Atemfüllung (0..1)
local function phase()
  local t = kumiki.millis() - start
  if t < VORBEREITUNG then return "vorbereitung", t / VORBEREITUNG, math.ceil((VORBEREITUNG - t) / 1000), 0 end
  local ein, halten, aus = dauer()
  local zyklus = ein + halten + aus
  local z = (t - VORBEREITUNG) % zyklus
  zuege = (t - VORBEREITUNG) // zyklus + 1
  if z < ein then
    local p = z / ein
    return "Einatmen", p, math.ceil((ein - z) / 1000), 0.5 - 0.5 * math.cos(p * math.pi)
  elseif z < ein + halten then
    local p = (z - ein) / math.max(halten, 1)
    return "Halten", p, math.ceil((ein + halten - z) / 1000), 1
  else
    local p = (z - ein - halten) / aus
    return "Ausatmen", p, math.ceil((zyklus - z) / 1000), 0.5 + 0.5 * math.cos(p * math.pi)
  end
end

function on_draw()
  local w, h = ui.width(), ui.height()
  local name, p, rest, fuell = phase()
  local cx, cy = w / 2, h / 2 - 20
  if name == "vorbereitung" then
    ui.text(cx, cy - 90, "Mach es dir bequem", "m", "text", "center")
    ui.text(cx, cy - 60, "Schultern locker, Blick weich", "s", "muted", "center")
    ui.circle(cx, cy + 30, 58, "surface")
    ui.text(cx, cy - 6, tostring(rest), "num", "accent", "center")
    return
  end
  if ui.reduced() then
    -- ruhige Darstellung ohne pulsierende Form
    ui.text(cx, cy - 50, name, "xl", "accent", "center")
    ui.text(cx, cy + 4, tostring(rest), "num", "text", "center")
    ui.bar(20, cy + 96, w - 40, 10, fuell, "accent")
  else
    local rmin, rmax = 40, math.min(w, h - 80) / 2 - 6
    local r = rmin + (rmax - rmin) * fuell
    ui.circle(cx, cy, rmax, "surface")
    ui.circle(cx, cy, r + 10, "accent", 60)
    ui.circle(cx, cy, r, "accent")
    ui.text(cx, cy - 14, tostring(rest), "l", "onaccent", "center")
    ui.text(cx, cy + rmax + 8, name, "l", "accent", "center")
  end
  ui.text(cx, h - 26, "Atemzug " .. zuege, "xs", "muted", "center")
end
