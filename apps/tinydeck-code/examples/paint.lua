-- Finger paint on the CYD. Keys 1-8 pick a colour,
-- c clears. The palette shows on the Cardputer.

local color, size = 10, 3
local lastx, lasty

function _init()
  scr.cls(0)
end

function _update()
  for i = 1, 8 do
    if btnp(tostring(i)) then color = i + 3 end
  end
  if btnp("c") then scr.cls(0) end
  if btnp("=") then size = math.min(12, size + 1) end
  if btnp("-") then size = math.max(1, size - 1) end
end

function _draw()
  local x, y, down = touch()
  if down then
    if lastx then
      -- a thick line: discs along the stroke
      local d = math.max(1, flr(math.sqrt((x - lastx) ^ 2 + (y - lasty) ^ 2) / 2))
      for k = 0, d do
        scr.circf(lastx + (x - lastx) * k / d, lasty + (y - lasty) * k / d, size, color)
      end
    end
    lastx, lasty = x, y
  else
    lastx = nil
  end
  lcd.cls(0)
  for i = 1, 8 do
    lcd.rectf(8 + (i - 1) * 28, 90, 24, 24, i + 3)
    if i + 3 == color then lcd.rect(6 + (i - 1) * 28, 88, 28, 28, 12) end
    lcd.text(tostring(i), 17 + (i - 1) * 28, 120, 12)
  end
  lcd.text("brush " .. size .. "  (- =)   c: clear", 8, 20, 13)
end
