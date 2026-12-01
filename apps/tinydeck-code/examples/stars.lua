-- A 3D starfield. Hold ; and . to change speed.

local stars, speed = {}, 2

function _init()
  for i = 1, 150 do
    stars[i] = {x = rnd(400) - 200, y = rnd(300) - 150, z = rnd(200) + 1}
  end
end

function _update()
  if btn("up") then speed = math.min(12, speed + 0.2) end
  if btn("down") then speed = math.max(0.2, speed - 0.2) end
  for _, s in ipairs(stars) do
    s.z = s.z - speed
    if s.z < 1 then s.x, s.y, s.z = rnd(400) - 200, rnd(300) - 150, 200 end
  end
end

function _draw()
  scr.cls(0)
  for _, s in ipairs(stars) do
    local px, py = 160 + s.x / s.z * 100, 120 + s.y / s.z * 100
    local c = s.z < 60 and 12 or s.z < 130 and 13 or 14
    if s.z < 40 then scr.rectf(px, py, 2, 2, c) else scr.pset(px, py, c) end
  end
  lcd.cls(0)
  lcd.text(string.format("warp %.1f", speed), 70, 60, 11, 2)
end
