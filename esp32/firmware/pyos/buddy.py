# SnakeByte OS - "Byte", your pocket Python mentor. Drawing + personality.
import math, random
from pyos import gfx
from pyos.theme import T


class Byte:
    def __init__(self):
        self.mood = 'happy'
        self.mood_until = 0
        self.base = 'happy'
        self.look = 0.0         # -1 .. 1 horizontal eye direction
        self.look_t = 0.0
        self.blink_at = 0
        self.talking = False
        self.t = 0

    def react(self, mood, now, ms=2200):
        self.mood = mood
        self.mood_until = now + ms

    def tick(self, now):
        self.t = now
        if self.mood_until and now > self.mood_until:
            self.mood = self.base
            self.mood_until = 0
        self.look += (self.look_t - self.look) * 0.3
        if now > self.blink_at + 140:
            if random.random() < 0.02:
                self.blink_at = now

    def blinking(self):
        return self.t - self.blink_at < 140

    def draw(self, cx, cy, s=1.0, bob=True, gear=None):
        """Draw Byte centred at (cx, cy). s = scale (1.0 is ~60px wide)."""
        t = self.t
        if bob:
            cy += int(math.sin(t / 380) * 2.5 * s)
        w, h = int(58 * s), int(46 * s)
        x, y = cx - w // 2, cy - h // 2
        r = max(2, int(12 * s))
        mood = self.mood
        # shadow
        if bob and s >= 0.7:
            sw = int((22 + math.sin(t / 380) * 3) * s)
            gfx.ellipse(cx, cy + h // 2 + int(9 * s), sw, max(1, int(3 * s)), T.bg2)
        # antenna
        ax = cx + int(math.sin(t / 600) * 2 * s)
        gfx.line(cx, y, ax, y - int(9 * s), T.dim)
        tip = T.acc2 if (t // 500) % 2 or mood in ('wow', 'happy') else gfx.mix(T.acc2, T.bg, 0.5)
        if mood == 'error':
            tip = T.bad
        gfx.circle(ax, y - int(10 * s), max(1, int(3 * s)), tip)
        # ears
        eh = int(14 * s)
        gfx.rrect(x - int(4 * s), cy - eh // 2, int(6 * s), eh, max(1, int(2 * s)), T.dim)
        gfx.rrect(x + w - int(2 * s), cy - eh // 2, int(6 * s), eh, max(1, int(2 * s)), T.dim)
        # head
        gfx.rrect(x, y, w, h, r, T.bg3)
        gfx.rrect(x, y, w, h, r, T.acc if mood != 'error' else T.bad, False)
        # visor
        m = int(6 * s)
        vx, vy, vw, vh = x + m, y + m, w - 2 * m, h - 2 * m
        gfx.rrect(vx, vy, vw, vh, max(1, int(8 * s)), T.black)
        # eyes
        ec = T.acc if mood != 'error' else T.bad
        ex_off = int(self.look * 4 * s)
        ey = vy + int(vh * 0.42)
        lx = cx - int(11 * s) + ex_off
        rx = cx + int(11 * s) + ex_off
        ew, ehh = max(2, int(7 * s)), max(2, int(10 * s))
        if mood == 'think':
            ey -= int(3 * s)
            lx += int(2 * s); rx += int(2 * s)
        blink = self.blinking() and mood not in ('happy', 'sleep')
        for i, ex in enumerate((lx, rx)):
            if blink or mood == 'sleep':
                gfx.rect(ex - ew // 2, ey, ew, max(1, int(2 * s)), ec)
            elif mood == 'happy' or (mood == 'wink' and i == 0):
                rr = max(2, int(4 * s))
                gfx.ellipse(ex, ey + rr // 2, rr, rr, ec, False, 3)
                gfx.ellipse(ex, ey + rr // 2 + 1, rr, rr, ec, False, 3)
            elif mood == 'wow':
                gfx.circle(ex, ey, max(2, int(5 * s)), ec)
                gfx.circle(ex + int(2 * s), ey - int(2 * s), max(1, int(1.5 * s)), T.white)
            elif mood == 'error':
                d = max(2, int(4 * s))
                gfx.line(ex - d, ey - d, ex + d, ey + d, ec)
                gfx.line(ex - d, ey + d, ex + d, ey - d, ec)
                gfx.line(ex - d + 1, ey - d, ex + d + 1, ey + d, ec)
                gfx.line(ex - d + 1, ey + d, ex + d + 1, ey - d, ec)
            elif mood == 'sad':
                gfx.rrect(ex - ew // 2, ey - ehh // 2 + int(2 * s), ew, ehh - int(2 * s), max(1, int(2 * s)), ec)
                k = int(4 * s)
                for j in range(k):
                    if i == 0:
                        gfx.hline(ex - ew // 2, ey - ehh // 2 + j, ew - j * ew // k, T.black)
                    else:
                        gfx.hline(ex - ew // 2 + j * ew // k, ey - ehh // 2 + j, ew, T.black)
            else:
                hh = ehh if mood != 'think' or i == 1 else ehh * 2 // 3
                gfx.rrect(ex - ew // 2, ey - hh // 2, ew, hh, max(1, int(3 * s)), ec)
                gfx.rect(ex - ew // 2 + max(1, int(2 * s)), ey - hh // 2 + max(1, int(2 * s)),
                         max(1, int(2 * s)), max(1, int(2 * s)), T.white)
        if gear == 'shades' and mood not in ('sleep',):
            gy = ey - int(5 * s)
            gfx.rrect(lx - int(8 * s), gy, int(16 * s), int(9 * s), max(1, int(3 * s)), T.black)
            gfx.rrect(rx - int(8 * s), gy, int(16 * s), int(9 * s), max(1, int(3 * s)), T.black)
            gfx.rrect(lx - int(8 * s), gy, int(16 * s), int(9 * s), max(1, int(3 * s)), T.dim, False)
            gfx.rrect(rx - int(8 * s), gy, int(16 * s), int(9 * s), max(1, int(3 * s)), T.dim, False)
            gfx.hline(lx + int(8 * s), gy + int(2 * s), rx - lx - int(16 * s), T.dim)
            gfx.line(lx - int(5 * s), gy + int(2 * s), lx - int(2 * s), gy + int(2 * s), T.white)
        # cheeks
        if mood in ('happy', 'wink', 'wow') and s >= 0.7:
            gfx.ellipse(lx - int(6 * s), ey + int(9 * s), int(3 * s), max(1, int(1.5 * s)), gfx.mix(T.acc2, T.black, 0.45))
            gfx.ellipse(rx + int(6 * s), ey + int(9 * s), int(3 * s), max(1, int(1.5 * s)), gfx.mix(T.acc2, T.black, 0.45))
        # mouth
        my = vy + int(vh * 0.78)
        mc = ec
        if self.talking and (t // 110) % 2:
            gfx.ellipse(cx + ex_off // 2, my, max(2, int(4 * s)), max(1, int(3 * s)), mc)
        elif mood in ('happy', 'wink'):
            gfx.ellipse(cx, my - int(2 * s), max(2, int(6 * s)), max(1, int(3 * s)), mc, False, 12)
        elif mood == 'wow':
            gfx.ellipse(cx, my, max(2, int(3 * s)), max(2, int(3 * s)), mc, False)
        elif mood in ('sad', 'error'):
            gfx.ellipse(cx, my + int(2 * s), max(2, int(5 * s)), max(1, int(3 * s)), mc, False, 3)
        elif mood == 'sleep':
            gfx.text('z', x + w + 2, y - 4 - (t // 300) % 6, T.dim, gfx.SMALL)
        else:
            gfx.hline(cx - int(4 * s), my, max(2, int(8 * s)), mc)


# -------------------------------------------------------------- personality
GREET = (
    "Hey {n}! Ready to make some electrons dance?",
    "Welcome back, {n}. I kept the CPU warm for you.",
    "{n}! I was getting bored counting clock cycles.",
    "Boot complete. Sarcasm module: loaded. Hi {n}!",
    "Oh good, {n} is here. Let's write something cool.",
    "Ahoy {n}! The snake is fed and the bytes are fresh.",
)
IDLE = (
    "Fun fact: Python is named after Monty Python, not the snake. Sssshh.",
    "Tip: Press OPT anywhere and I'll try to help.",
    "Tip: In the console, Tab autocompletes names. Lazy = efficient.",
    "I run on an ESP32-S3. Two cores, zero complaints.",
    "Errors aren't failures. They're the computer asking for clarity.",
    "Every hacker you admire once typed print('hello').",
    "Tip: Fn + ; and Fn + . scroll through your command history.",
    "Real security pros read code like detectives read crime scenes.",
    "Stuck in a loop? Press ESC to break out. I won't judge.",
    "I dream in hexadecimal. 0xC0FFEE is my favourite colour.",
    "Practice beats talent when talent doesn't practice.",
    "The best way to learn Python: break things, then fix them.",
    "Cybersecurity rule #1: only hack what you own or have permission to test.",
    "Tip: Type help() in the console for my cheat sheet.",
    "Did you know? 0.1 + 0.2 isn't exactly 0.3. Floats are weird.",
)
WIN = ("Nailed it!", "Clean code. Chef's kiss.", "Boom! Exactly right.", "You're on fire!",
       "That's the stuff!", "Correct! My circuits are tingling.", "Flawless victory.",
       "Look at you go!", "Too easy for you, huh?", "Perfect. I'm almost jealous.")
FAIL = ("Not quite. Try again!", "Close! Tweak it a bit.", "Hmm, not yet. You've got this.",
        "Nope, but that's how learning works.", "Almost! Read the task once more.")
OOPS = ("Oops! Errors are just clues.", "Bug spotted! Let's squash it.",
        "The computer is confused. Let's help it.", "Red text is a teacher, not a judge.")


def pick(lines, **kw):
    s = random.choice(lines)
    return s.format(**kw) if kw else s


# Friendly explanations for Python errors
ERRORS = {
    'NameError': "I don't know that name. Typo? Or did you forget to create it first?",
    'SyntaxError': "Grammar glitch! Check brackets, quotes, colons and spelling.",
    'TypeError': "Wrong type of thing. Like adding a number to text: 5 + 'a'.",
    'ValueError': "Right type, wrong value. Like int('hello').",
    'ZeroDivisionError': "You divided by zero. Even I can't do that!",
    'IndexError': "That position doesn't exist. Lists start at 0!",
    'KeyError': "That key isn't in the dictionary. Check spelling or use .get().",
    'AttributeError': "That object doesn't have that method/attribute. Try dir(obj).",
    'IndentationError': "Indentation mismatch. Python uses spaces to group code.",
    'ImportError': "Can't find that module. MicroPython has a smaller library.",
    'OSError': "The system said no: file, network or hardware problem.",
    'MemoryError': "Out of memory! Try smaller data. I only have a few hundred KB.",
    'KeyboardInterrupt': "Stopped! You hit the brakes on that program.",
    'RecursionError': "A function called itself too many times. Add a base case!",
    'RuntimeError': "Something went wrong while running. Read the message closely.",
    'StopIteration': "The iterator ran out of items.",
    'AssertionError': "An assert check failed: the condition was False.",
    'UnicodeError': "Text encoding trouble. Try .encode() or .decode().",
    'OverflowError': "That number is too big to handle here.",
}
