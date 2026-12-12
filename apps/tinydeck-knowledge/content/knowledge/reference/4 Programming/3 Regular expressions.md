# Regular expressions

Patterns for finding text, in grep, Python's `re`, editors and more.

## Characters

| Pattern | Matches |
|---|---|
| `.` | any one character |
| `\d` | a digit |
| `\w` | a letter, digit or _ |
| `\s` | a space, tab or line end |
| `\D` `\W` `\S` | anything but those |
| `[abc]` | a, b or c |
| `[a-z]` | a lowercase letter |
| `[^0-9]` | not a digit |
| `\.` | a real dot |

## How many

| Pattern | Means |
|---|---|
| `*` | 0 or more |
| `+` | 1 or more |
| `?` | 0 or 1 |
| `{3}` | exactly 3 |
| `{2,5}` | 2 to 5 |
| `*?` `+?` | as few as possible |

## Where

| Pattern | Means |
|---|---|
| `^` | start of the line |
| `$` | end of the line |
| `\b` | a word's edge |

## Groups

- `(abc)` captures; `(?:abc)` groups without capturing
- `a|b`: a or b
- `\1`: what group 1 matched

## Examples

| Pattern | Finds |
|---|---|
| `^\s*$` | blank lines |
| `\b\d{4}-\d{2}-\d{2}\b` | dates like 2026-03-14 |
| `\b[\w.]+@[\w.]+\.\w+\b` | something like an email address |
| `^#+ ` | Markdown headings |
| `\b(\w+) \1\b` | a word written twice |

## In Python

```python
import re
re.findall(r"\d+", "a1 b22 c333")      # ['1', '22', '333']
re.sub(r"\s+", " ", text)              # squeeze spaces
m = re.search(r"(\d+) V", "at 12 V")
m.group(1)                             # '12'
```

Write patterns as raw strings (`r"..."`) so backslashes stay as they are.
