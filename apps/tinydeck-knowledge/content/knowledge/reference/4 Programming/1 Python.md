# Python

## Values

```python
n = 42            # int
x = 3.14          # float
name = "Ada"      # str
ok = True         # bool
nothing = None
```

## Text

```python
s = "hello world"
s.upper()             # 'HELLO WORLD'
s.split()             # ['hello', 'world']
s.replace("o", "0")
f"{name} is {n}"      # formatting
s[0], s[-1], s[1:4]   # 'h', 'd', 'ell'
len(s)
```

## Lists

```python
a = [3, 1, 2]
a.append(4)
a.sort()              # [1, 2, 3, 4]
a[0], a[-1]
[x * 2 for x in a]    # a new list
sum(a), max(a), min(a)
```

## Dictionaries

```python
d = {"apples": 3, "pears": 5}
d["plums"] = 2
d.get("kiwis", 0)     # 0 if missing
for k, v in d.items():
    print(k, v)
```

## Decisions and loops

```python
if n > 10:
    print("big")
elif n > 0:
    print("small")
else:
    print("not positive")

for i in range(5):    # 0 to 4
    print(i)

while n > 0:
    n -= 1
```

## Functions

```python
def area(w, h=1):
    """The area of a rectangle."""
    return w * h

area(3, 4)   # 12
area(3)      # 3
```

## Files

```python
with open("notes.txt") as f:
    for line in f:
        print(line.strip())

with open("out.txt", "w") as f:
    f.write("hello\n")
```

## Errors

```python
try:
    n = int(text)
except ValueError:
    print("not a number")
```

## Handy modules

| Module | For |
|---|---|
| `math` | sqrt, sin, pi |
| `random` | random numbers, choice |
| `json` | reading and writing JSON |
| `os`, `pathlib` | files and folders |
| `time`, `datetime` | dates and timing |
| `re` | regular expressions |
| `csv` | spreadsheets as text |
