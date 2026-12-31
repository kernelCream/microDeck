# Chapter 10 - Objects
LESSONS = (
    ("Classes", (
        ('t', "A class is a blueprint for objects that bundle data + behaviour.\n\n"
              "`class Robot:`\n`    def __init__(self, name):`\n`        self.name = name`\n\n"
              "`__init__` runs when you create one. `self` is the object itself."),
        ('ex', "class Robot:\n    def __init__(self, name):\n        self.name = name\n        self.battery = 100\n\n"
               "r = Robot('Byte')\nprint(r.name, r.battery)", "r is an instance (object) of Robot."),
        ('do', "Make a class Player with __init__(self, name) storing name and hp = 100. Create p = Player('you').",
         "has('Player') and isa('p', v('Player')) and v('p').hp == 100",
         "class Player: def __init__(self, name): self.name = name; self.hp = 100 ...",
         "class Player:\n    def __init__(self, name):\n        self.name = name\n        self.hp = 100\n\np = Player('you')"),
        ('q', "What is self?", ("The class", "The current object", "A keyword for loops"), 1,
         "self refers to the specific object the method is working on."),
    )),
    ("Methods", (
        ('t', "Methods are functions inside a class. They always take self first:\n\n"
              "`def hit(self, dmg):`\n`    self.hp -= dmg`\n\nCall them with a dot: `p.hit(10)`."),
        ('ex', "class Account:\n    def __init__(self):\n        self.balance = 0\n    def deposit(self, n):\n"
               "        self.balance += n\n        return self.balance\n\na = Account()\na.deposit(50)\nprint(a.deposit(25))",
         "The object remembers its balance between calls."),
        ('do', "Make a class Counter with a value starting at 0 and a method inc() that adds 1. "
               "Make c = Counter() and call c.inc() three times.",
         "has('c') and getattr(v('c'), 'value', 0) == 3",
         "def inc(self): self.value += 1",
         "class Counter:\n    def __init__(self):\n        self.value = 0\n    def inc(self):\n        self.value += 1\n\n"
         "c = Counter()\nc.inc()\nc.inc()\nc.inc()"),
        ('q', "obj.method() automatically passes what as self?", ("Nothing", "obj", "The class"), 1,
         "Python passes the object before the dot as self."),
    )),
    ("Pretty objects", (
        ('t', "Special 'dunder' methods customise behaviour. `__str__` controls what print() "
              "shows:\n\n`def __str__(self):`\n`    return f'<Host {self.ip}>'`"),
        ('ex', "class Host:\n    def __init__(self, ip, up):\n        self.ip, self.up = ip, up\n    def __str__(self):\n"
               "        return self.ip + (' UP' if self.up else ' down')\n\nfor h in [Host('10.0.0.1', True), Host('10.0.0.9', False)]:\n    print(h)",
         "Readable objects make debugging much nicer."),
        ('do', "Make class Card(rank, suit) whose __str__ returns e.g. 'A of spades'. Print Card('A', 'spades').",
         "said('a of spades')",
         "def __str__(self): return self.rank + ' of ' + self.suit",
         "class Card:\n    def __init__(self, rank, suit):\n        self.rank = rank\n        self.suit = suit\n"
         "    def __str__(self):\n        return self.rank + ' of ' + self.suit\n\nprint(Card('A', 'spades'))"),
        ('q', "Which method does print(obj) use?", ("__init__", "__str__", "__print__"), 1,
         "print calls str(obj), which calls __str__."),
    )),
    ("Inheritance", (
        ('t', "A class can inherit from another and get all its methods, then add or change "
              "some:\n\n`class Admin(User):`\n\nAdmin is a User, plus extra powers. Use "
              "`super().__init__(...)` to run the parent's setup."),
        ('ex', "class User:\n    def __init__(self, name):\n        self.name = name\n    def can(self, act):\n"
               "        return act == 'read'\n\nclass Admin(User):\n    def can(self, act):\n        return True\n\n"
               "for u in [User('bob'), Admin('root')]:\n    print(u.name, u.can('delete'))",
         "Permissions are a core security idea: who can do what?"),
        ('do', "Make class Animal with speak() returning '...', and class Dog(Animal) whose speak() returns 'Woof'.",
         "has('Dog') and v('Dog')().speak() == 'Woof' and v('Animal')().speak() == '...'",
         "class Dog(Animal): def speak(self): return 'Woof'",
         "class Animal:\n    def speak(self):\n        return '...'\n\nclass Dog(Animal):\n    def speak(self):\n        return 'Woof'"),
        ('q', "If Admin(User) doesn't define a method, Python...", ("errors", "uses User's version", "ignores it"), 1,
         "It looks up the parent class. That's inheritance."),
    )),
)
