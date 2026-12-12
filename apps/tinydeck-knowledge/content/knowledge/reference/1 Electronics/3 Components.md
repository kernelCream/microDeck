# Components

A field guide to the parts found in most hobby circuits.

## Resistor

Limits current. No polarity. See [[Resistor colour code]].

## Capacitor

Stores charge; passes changing signals, blocks steady ones.

- **Ceramic** (small, often yellow or brown): no polarity. `104` = 100 nF.
- **Electrolytic** (can-shaped): **polarised**. The stripe marks the negative leg, which is also shorter. Wired backwards it can burst.
- **Decoupling:** a 100 nF ceramic beside each chip's power pins steadies its supply.
- Never exceed the voltage printed on it.

## Diode

Lets current flow one way: from the anode to the cathode (the band).

- Silicon diodes drop about **0.6 to 0.7 V** when conducting; Schottky diodes about **0.2 to 0.4 V**.
- **Flyback diode:** across a relay or motor coil, band towards +, to absorb the spike when it switches off.
- **Zener:** conducts backwards at a set voltage; a simple voltage reference.

## LED

A diode that gives light. The longer leg is the anode (+); the flat edge marks the cathode.
Always limit its current with a resistor (see [[Ohm's law and power]]).

## Transistors

**NPN bipolar** (e.g. 2N2222, BC547): a small base current lets a larger current flow from collector to emitter.
Used as a switch on the low side of a load. Put about 1 kΩ in series with the base.

**N-channel MOSFET** (e.g. IRLZ44N, AO3400): the gate voltage switches it. Choose a *logic-level* one
to drive it straight from 3.3 V. Add a 10 kΩ resistor from gate to ground so it stays off at power-up.

## Voltage regulator

Turns a higher voltage into a steady lower one.

- **Linear** (7805, AMS1117): simple and quiet, but wastes (Vin − Vout) × I as heat.
- **Switching (buck)**: efficient, slightly noisy; best from batteries and solar.

## Relay

A switch moved by a coil. Lets a small circuit control mains or high currents. Needs a transistor
driver and a flyback diode.

## Fuse

A deliberate weak link. Rate it a little above the normal current, below what the wires can carry.
