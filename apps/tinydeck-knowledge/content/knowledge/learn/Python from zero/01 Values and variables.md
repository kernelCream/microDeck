# Values and variables

A program works with **values**: numbers, text, true or false.

```python
42          # a whole number (int)
3.5         # a decimal (float)
"hello"     # text (str)
True        # a truth value (bool)
```

## Variables

A **variable** is a name for a value. `=` gives it one:

```python
battery = 76
name = "Deck"
print(name, battery)
```

You can change it later; the name now points at the new value.

```python
battery = battery - 1    # 75
```

## Arithmetic

| Write | Gives |
|---|---|
| `7 + 2` | 9 |
| `7 - 2` | 5 |
| `7 * 2` | 14 |
| `7 / 2` | 3.5 |
| `7 // 2` | 3 (whole part) |
| `7 % 2` | 1 (remainder) |
| `7 ** 2` | 49 (power) |

## Text

```python
greeting = "Hello, " + name
len(greeting)        # how many characters
f"{name} has {battery}%"
```

An **f-string** puts values inside text: the `f` before the quote, names in `{ }`.

## Asking the user

```python
name = input("Your name? ")
age = int(input("Your age? "))   # input gives text; int() makes it a number
```

## Try it

Write a program that asks for a temperature in °C and prints it in °F (°F = °C × 9 / 5 + 32).
