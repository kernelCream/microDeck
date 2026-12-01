-- Snake on the CYD, steered with ; . , /
-- The score and speed show on the Cardputer.

local W, H, S = 32, 22, 10
local snake, dir, food, score, tick

local function place_food()
  food = {x = flr(rnd(W)), y = flr(rnd(H))}
end

function _init()
  snake = {{x = 10, y = 10}, {x = 9, y = 10}, {x = 8, y = 10}}
  dir = {x = 1, y = 0}
  score, tick = 0, 0
  place_food()
end

function _update()
  if btnp("up") and dir.y == 0 then dir = {x = 0, y = -1} end
  if btnp("down") and dir.y == 0 then dir = {x = 0, y = 1} end
  if btnp("left") and dir.x == 0 then dir = {x = -1, y = 0} end
  if btnp("right") and dir.x == 0 then dir = {x = 1, y = 0} end
  tick = tick + 1
  if tick % math.max(2, 6 - score // 5) ~= 0 then return end
  local head = {x = (snake[1].x + dir.x) % W, y = (snake[1].y + dir.y) % H}
  for _, p in ipairs(snake) do
    if p.x == head.x and p.y == head.y then
      snd.tone(110, 400, "saw")
      return _init()
    end
  end
  table.insert(snake, 1, head)
  if head.x == food.x and head.y == food.y then
    score = score + 1
    snd.tone(880, 60)
    place_food()
  else
    table.remove(snake)
  end
end

function _draw()
  scr.cls(1)
  scr.rectf(food.x * S, food.y * S + 20, S - 1, S - 1, 3)
  for i, p in ipairs(snake) do
    scr.rectf(p.x * S, p.y * S + 20, S - 1, S - 1, i == 1 and 11 or 5)
  end
  lcd.cls(0)
  lcd.text("SNAKE", 90, 30, 11, 2)
  lcd.text("score " .. score, 90, 70, 12)
end
