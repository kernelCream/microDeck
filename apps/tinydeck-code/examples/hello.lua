-- Hello, TinyDeck!  Ctrl+R runs this, Esc stops it.
-- print() writes to the terminal on the Cardputer;
-- scr.* draws on the CYD and lcd.* on the Cardputer.

print("Hello from Lua " .. _VERSION)

local colors = {8, 2, 3, 4, 5, 6, 10, 11}

scr.cls(0)
for i, c in ipairs(colors) do
  scr.rectf(10 + (i - 1) * 38, 60, 34, 120, c)
end
scr.text("Hello, TinyDeck!", 64, 20, 12, 2)
scr.text("edit me and press Ctrl+R", 88, 196, 13)
scr.flip()

lcd.cls(0)
lcd.text("Look up at the CYD", 66, 60, 12)
lcd.flip()
