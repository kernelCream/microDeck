# Decisions

Programs choose with `if`.

```python
level = 15
if level < 20:
    print("Charge soon")
```

The indented lines (4 spaces) belong to the `if`: they only run when its test is true.

## else and elif

```python
if level < 10:
    print("Very low")
elif level < 20:
    print("Low")
else:
    print("Fine")
```

Python checks from the top and runs the **first** block whose test is true.

## Comparisons

| Write | True when |
|---|---|
| `a == b` | equal |
| `a != b` | not equal |
| `a < b`, `a <= b` | less, less or equal |
| `a > b`, `a >= b` | more, more or equal |

`=` sets a variable; `==` compares. Mixing them up is the most common beginner bug.

## Combining tests

```python
if level < 20 and not charging:
    print("Plug in")
if day == "Sat" or day == "Sun":
    print("Weekend")
```

## Try it

Ask for a number and say whether it is even or odd. (Hint: `n % 2 == 0` for even.)
