# Capacitors

A **capacitor** stores a little charge, like a tiny, very fast rechargeable battery.

## Capacitance

Measured in **farads (F)**, though real ones are small:

- **µF** (microfarad, a millionth): electrolytic capacitors
- **nF** (nanofarad) and **pF** (picofarad): ceramic ones
- `104` printed on a ceramic means 10 × 10⁴ pF = **100 nF**

## What they do

- **Smoothing:** a big capacitor across a power supply fills the dips.
- **Decoupling:** 100 nF beside each chip feeds the sudden gulps of current it takes.
- **Timing:** charging through a resistor takes a predictable time.
- **Passing signals:** they let changing signals through but block steady DC.

## The time constant

Through a resistor R, a capacitor C charges to about 63 % in

> **τ = R × C**

and is all but full after **5τ**. 10 kΩ and 100 µF: τ = 10,000 × 0.0001 = **1 second**.

## Careful

- **Electrolytics are polarised:** the stripe is negative. Backwards, they can swell or pop.
- Never go over the **voltage rating** printed on them.
- Big capacitors can stay charged after the power is off. Discharge them through a resistor before touching.

## Check yourself

- What does `103` mean on a ceramic capacitor? *10 nF.*
- 1 kΩ and 1,000 µF: the time constant? *1 second.*
