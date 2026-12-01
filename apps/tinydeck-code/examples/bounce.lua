-- Bouncing balls: the _init/_update/_draw loop
-- (30 times a second). Touch the CYD to add a ball.

local balls = {}

local function add(x, y)
  table.insert(balls, {
    x = x, y = y,
    dx = rnd(6) - 3, dy = rnd(4) - 6,
    r = 4 + flr(rnd(8)),
    c = 2 + flr(rnd(10)),
  })
end

function _init()
  for i = 1, 8 do add(160, 60) end
end

function _update()
  local tx, ty, down = touch()
  if down and #balls < 60 then add(tx, ty) end
  if btnp("space") then balls = {} end
  for _, b in ipairs(balls) do
    b.dy = b.dy + 0.25            -- gravity
    b.x, b.y = b.x + b.dx, b.y + b.dy
    if b.x < b.r or b.x > 320 - b.r then b.dx = -b.dx end
    if b.y > 240 - b.r then
      b.y = 240 - b.r
      b.dy = -b.dy * 0.9
    end
  end
end

function _draw()
  scr.cls(0)
  for _, b in ipairs(balls) do
    scr.circf(b.x, b.y, b.r, b.c)
    scr.circf(b.x - b.r / 3, b.y - b.r / 3, b.r / 4, 12)
  end
  scr.text(#balls .. " balls  (space: clear)", 4, 4, 13)
end
