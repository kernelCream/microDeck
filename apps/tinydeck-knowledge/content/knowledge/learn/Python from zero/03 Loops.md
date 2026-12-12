# Loops

A loop does something many times.

## for

```python
for i in range(5):
    print(i)        # 0 1 2 3 4
```

`range(5)` gives 0 to 4. `range(1, 11)` gives 1 to 10. `range(0, 100, 10)` counts in tens.

A `for` loop also walks through anything with parts:

```python
for letter in "abc":
    print(letter)
```

## while

Repeats as long as its test is true:

```python
n = 10
while n > 0:
    print(n)
    n = n - 1
print("Lift-off")
```

Make sure something in the loop changes the test, or it runs forever. `Ctrl C` stops a stuck program.

## break and continue

```python
for n in range(100):
    if n % 7 != 0:
        continue      # skip to the next n
    if n > 30:
        break         # leave the loop
    print(n)          # 0 7 14 21 28
```

## Adding up

```python
total = 0
for n in range(1, 101):
    total += n
print(total)          # 5050
```

## Try it

Print the 7 times table, from 7 × 1 to 7 × 10.
