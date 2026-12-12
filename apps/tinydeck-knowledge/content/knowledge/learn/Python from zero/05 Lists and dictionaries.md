# Lists and dictionaries

## Lists

An ordered collection:

```python
temps = [18, 21, 19, 24]
temps[0]          # 18  (counting starts at 0)
temps[-1]         # 24  (the last)
temps.append(22)
len(temps)        # 5
sum(temps) / len(temps)   # the average
```

Go through it with `for`:

```python
for t in temps:
    if t > 20:
        print("warm:", t)
```

Make a new list from an old one:

```python
warm = [t for t in temps if t > 20]
```

## Dictionaries

Values found by a **key** instead of a position:

```python
stock = {"rice": 4, "beans": 6}
stock["rice"]          # 4
stock["oats"] = 2      # add one
for item, n in stock.items():
    print(item, n)
```

`stock.get("salt", 0)` gives 0 instead of an error when the key is missing.

## Putting it together

```python
words = "the cat and the hat".split()
count = {}
for w in words:
    count[w] = count.get(w, 0) + 1
print(count)   # {'the': 2, 'cat': 1, 'and': 1, 'hat': 1}
```

## Where next

You now know the core of Python. Next: reading and writing files, the `random` and `math` modules, and small projects: a quiz, a dice game, a logger for a sensor.
