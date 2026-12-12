# Functions

A **function** is a named piece of program you can use again.

```python
def greet(name):
    print(f"Hello, {name}!")

greet("Ada")
greet("Linus")
```

- `def` starts it; `name` is a **parameter**, filled in when it's called.
- The indented lines are its body.

## Giving back a value

```python
def area(width, height):
    return width * height

room = area(4, 3)     # 12
```

`return` hands a value back and ends the function.

## Defaults

```python
def power(volts, amps=1):
    return volts * amps

power(5)        # 5
power(5, 2)     # 10
```

## Why functions

- Write something once, use it everywhere.
- Give a piece of logic a clear name.
- Test small parts on their own.

## Variables inside stay inside

A variable made inside a function only exists there. Pass values in as parameters and get results out with `return`.

## Try it

Write `c_to_f(c)` that returns the temperature in °F, then print a table from 0 °C to 100 °C in steps of 10.
