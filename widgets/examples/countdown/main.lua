-- Countdown: mehrere eigene Termine; automatisch der nächste, manuell blätterbar.
local auswahl = nil   -- nil = automatisch (nächster Termin)

local function heute0()
  local t = kumiki.time()
  return os.time({ year = t.year, month = t.month, day = t.day, hour = 0 })
end

-- alle gültigen Termine, nach Datum sortiert
local function termine()
  local liste, h0 = {}, heute0()
  for i = 1, 5 do
    local name, datum = kumiki.get("t" .. i), kumiki.get("d" .. i)
    local j, m, d = string.match(datum or "", "^(%d%d%d%d)%-(%d%d)%-(%d%d)$")
    if j then
      local ts = os.time({ year = tonumber(j), month = tonumber(m), day = tonumber(d), hour = 0 })
      -- vergangene Termine aufs nächste Jahr schieben (z. B. Geburtstage)
      if ts < h0 and kumiki.get("jahr") ~= false then
        local y = tonumber(j)
        while ts < h0 do
          y = y + 1
          ts = os.time({ year = y, month = tonumber(m), day = tonumber(d), hour = 0 })
        end
      end
      liste[#liste + 1] = { name = (name and name ~= "") and name or ("Termin " .. i), ts = ts }
    end
  end
  table.sort(liste, function(a, b) return a.ts < b.ts end)
  return liste
end

local function naechster(liste)
  local h0 = heute0()
  for i, e in ipairs(liste) do if e.ts >= h0 then return i end end
  return #liste
end

local function tage(e) return math.floor((e.ts - heute0()) / 86400 + 0.5) end

local function aktualisiereKachel()
  local liste = termine()
  if #liste == 0 then kumiki.face("Countdown", "Termin eintragen", "celebration"); return end
  local e = liste[naechster(liste)]
  local n = tage(e)
  kumiki.face(e.name, n == 0 and "Heute!" or (n > 0 and ("in " .. n .. (n == 1 and " Tag" or " Tagen")) or "vorbei"), "celebration")
end

function on_start() aktualisiereKachel(); kumiki.redraw() end
function on_config() auswahl = nil; aktualisiereKachel(); kumiki.redraw() end
function on_open() auswahl = nil; kumiki.redraw() end
function on_tick()
  if os.date("%H%M%S") == "000000" then aktualisiereKachel(); kumiki.redraw() end
end

function on_button(i)
  local liste = termine()
  if #liste < 2 then return end
  local cur = auswahl or naechster(liste)
  cur = cur + (i == 1 and -1 or 1)
  if cur < 1 then cur = #liste end
  if cur > #liste then cur = 1 end
  auswahl = cur
  kumiki.redraw()
end

function on_draw()
  local w, h = ui.width(), ui.height()
  if not kumiki.time().valid then
    ui.textbox(10, h / 2 - 20, w - 20, "Warte auf die Uhrzeit …", "s", "muted", "center")
    return
  end
  local liste = termine()
  if #liste == 0 then
    ui.icon("celebration", w / 2, h / 2 - 50, 64, "muted")
    ui.textbox(10, h / 2, w - 20, "Trage im Browser unter Widgets → Countdown → Einstellungen deine Termine ein.", "s", "muted", "center")
    return
  end
  local idx = auswahl or naechster(liste)
  local e = liste[math.min(idx, #liste)]
  local n = tage(e)
  local cy = h / 2 - 30
  ui.circle(w / 2, cy, 98, "surface")
  if n > 0 then
    ui.text(w / 2, cy - 72, tostring(n), n < 1000 and "huge" or "num", "accent", "center")
    ui.text(w / 2, cy + 40, n == 1 and "Tag bis" or "Tage bis", "s", "muted", "center")
  elseif n == 0 then
    ui.icon("celebration", w / 2, cy - 14, 64, "accent")
    ui.text(w / 2, cy + 34, "Heute!", "l", "text", "center")
  else
    ui.text(w / 2, cy - 20, "vorbei", "l", "muted", "center")
  end
  ui.text(w / 2, cy + 104, e.name, "l", "text", "center")
  ui.text(w / 2, cy + 142, os.date("%d.%m.%Y", e.ts) .. (#liste > 1 and ("  ·  " .. idx .. " / " .. #liste) or "") ..
    (auswahl == nil and #liste > 1 and "  ·  nächster" or ""), "xs", "muted", "center")
end
