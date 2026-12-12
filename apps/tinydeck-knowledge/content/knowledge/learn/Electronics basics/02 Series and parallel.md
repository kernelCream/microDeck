# Series and parallel

Parts can share a circuit in two ways.

## Series: one after another

There is one path, so **the same current** flows through every part. The voltages add up to the supply.

- Resistances add: **R = R1 + R2**
- 100 Ω and 220 Ω in series make 320 Ω.
- Batteries in series add their voltages: two 1.5 V cells make 3 V.

A string of old fairy lights is in series: one dead bulb and the whole string goes dark.

## Parallel: side by side

Each part has its own path, so each gets **the same voltage**. The currents add up.

- Two equal resistors in parallel: half of one. Two 1 kΩ in parallel = 500 Ω.
- In general: **1/R = 1/R1 + 1/R2**
- Batteries in parallel keep their voltage but last longer (only join identical, equally charged cells).

Your home's sockets are in parallel: each gets the full voltage, and one lamp off leaves the rest on.

## The voltage divider

Two resistors in series split the voltage in proportion:

> **Vout = Vin × R2 / (R1 + R2)**

10 kΩ over 10 kΩ from 5 V gives 2.5 V in the middle. It's how a microcontroller reads a battery higher than its own voltage.

## Check yourself

- Three 1 kΩ resistors in series? *3 kΩ.*
- The same three in parallel? *About 333 Ω.*
