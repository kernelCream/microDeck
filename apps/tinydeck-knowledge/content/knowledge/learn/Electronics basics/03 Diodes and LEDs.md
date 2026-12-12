# Diodes and LEDs

A **diode** is a one-way valve for current. It conducts from its **anode** to its **cathode**, the end with the band.

## The forward voltage

A conducting diode always takes a small voltage for itself:

- Ordinary silicon diode: about **0.7 V**
- Schottky diode: about **0.3 V**
- LED: **1.8 to 3.4 V**, depending on its colour

## What diodes are for

- **Protection:** a diode in series stops damage if a battery goes in backwards (at the cost of its 0.7 V).
- **Rectifying:** turning AC into DC.
- **Flyback:** across a relay coil, it soaks up the spike when the coil turns off.

## The LED

A **light-emitting diode**. Its longer leg is the anode (+).

An LED has almost no resistance once it conducts, so it **must** have a resistor in series, or it burns out in a flash.

> **R = (Vsupply − VLED) / I**

A red LED (2 V) at 10 mA from a 5 V supply: (5 − 2) / 0.01 = **300 Ω**. The nearest standard value above is 330 Ω.

## Try it

1. Battery +, then the resistor, then the LED's long leg.
2. The LED's short leg back to battery −.
3. No light? Turn the LED round: it only works one way.

## Check yourself

- Which end of a diode has the band? *The cathode.*
- Why does an LED need a resistor? *To limit its current.*
