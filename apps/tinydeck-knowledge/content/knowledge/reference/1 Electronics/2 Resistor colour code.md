# Resistor colour code

Through-hole resistors carry coloured bands. Read them from the end the bands crowd towards; the
tolerance band (often gold) is set apart on the other end.

## The colours

| Colour | Digit | Multiplier |
|---|---|---|
| Black | 0 | × 1 |
| Brown | 1 | × 10 |
| Red | 2 | × 100 |
| Orange | 3 | × 1 k |
| Yellow | 4 | × 10 k |
| Green | 5 | × 100 k |
| Blue | 6 | × 1 M |
| Violet | 7 | × 10 M |
| Grey | 8 | |
| White | 9 | |
| Gold | | × 0.1 |
| Silver | | × 0.01 |

## Four bands

digit, digit, multiplier, tolerance.

- Brown, black, red, gold: 1 0 × 100 = **1 kΩ**, ±5 %
- Yellow, violet, orange, gold: 4 7 × 1 k = **47 kΩ**
- Orange, orange, brown, gold: 3 3 × 10 = **330 Ω**

## Five bands

digit, digit, digit, multiplier, tolerance. Brown, black, black, brown, brown = 100 × 10 = **1 kΩ**, ±1 %.

## Tolerance

| Band | Tolerance |
|---|---|
| Brown | ±1 % |
| Red | ±2 % |
| Gold | ±5 % |
| Silver | ±10 % |

## A way to remember

Black, Brown, Red, Orange, Yellow, Green, Blue, Violet, Grey, White: the colours run through a
rainbow from dark to light, with black and brown first and grey and white last.

## SMD codes

Small surface-mount resistors print numbers instead.

- **Three digits:** two digits and a power of ten. `472` = 47 × 10² = 4.7 kΩ
- **Four digits:** three digits and a power. `1002` = 100 × 10² = 10 kΩ
- **R marks the point:** `4R7` = 4.7 Ω
- `000` or `0` is a zero-ohm link (a jumper)

## Standard values (E12)

10, 12, 15, 18, 22, 27, 33, 39, 47, 56, 68, 82, then the same times 10, 100, 1000 …
