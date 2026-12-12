# Ohm's law and power

Three quantities describe almost every simple circuit:

| Quantity | Symbol | Unit |
|---|---|---|
| Voltage | V | volt (V) |
| Current | I | ampere (A) |
| Resistance | R | ohm (Ω) |

## Ohm's law

**V = I × R**. Rearranged:

- **I = V / R**: the current through a resistor
- **R = V / I**: the resistor that gives a current

*Example:* a 330 Ω resistor across 5 V passes 5 / 330 = 0.015 A, or 15 mA.

## Power

Power is the rate energy is used, in watts (W).

- **P = V × I**
- **P = I² × R**
- **P = V² / R**

*Example:* that 330 Ω resistor at 15 mA dissipates 5 × 0.015 = 0.075 W. A common ¼ W resistor is fine.

Pick a resistor rated at least **twice** the power it will dissipate.

## Energy

- **E = P × t**: watts × hours gives watt-hours (Wh)
- A battery's **Wh = V × Ah**. A 3.7 V, 2 Ah cell holds about 7.4 Wh.
- Run time ≈ Wh ÷ load in W. Allow 20 % for losses.

## Series and parallel resistors

- **Series:** R = R1 + R2 + …
- **Parallel:** 1/R = 1/R1 + 1/R2 + …
- Two in parallel: R = (R1 × R2) / (R1 + R2)
- Equal resistors in parallel: R ÷ how many

## Voltage divider

Two resistors in series from Vin to ground; the middle point gives

**Vout = Vin × R2 / (R1 + R2)**

Good for reading a voltage, not for powering anything: the output sags under load.

## LED resistor

**R = (Vsupply − Vled) / Iled**

| LED colour | Typical forward voltage |
|---|---|
| Red, yellow | 1.8 to 2.2 V |
| Green | 2.0 to 3.2 V |
| Blue, white | 2.8 to 3.4 V |

*Example:* a red LED at 10 mA from 5 V: (5 − 2) / 0.010 = 300 Ω, so use 330 Ω.
