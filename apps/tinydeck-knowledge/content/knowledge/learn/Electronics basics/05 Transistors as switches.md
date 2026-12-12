# Transistors as switches

A microcontroller pin gives a few milliamps at 3.3 V: enough for an LED, not for a motor, a strip of lights or a relay. A **transistor** lets that small signal switch a bigger current.

## The NPN transistor

Three legs: **collector**, **base**, **emitter**.

- The load goes between **+** and the **collector**.
- The **emitter** goes to ground.
- A small current into the **base** turns it on: current then flows from collector to emitter.

Always put a resistor (about 1 kΩ) between the pin and the base.

## The MOSFET

A **MOSFET** is switched by voltage instead of current, and wastes less power when on.

- Legs: **gate**, **drain**, **source**.
- N-channel: the load between + and the **drain**, the **source** to ground.
- Use a **logic-level** MOSFET so 3.3 V on the gate turns it fully on.
- A 10 kΩ resistor from gate to ground keeps it off while the microcontroller starts.

## Motors and relays bite back

A coil fights being switched off and throws a voltage spike. Put a **diode across the coil**, band towards +, so the spike goes round in a loop instead of into the transistor.

## A worked example

Switching a 12 V, 0.5 A fan from a 3.3 V pin:

1. A logic-level N-channel MOSFET (say AO3400).
2. Fan + to 12 V, fan − to the drain, source to ground.
3. Pin to the gate through 100 Ω, 10 kΩ from gate to ground.
4. A diode across the fan, band to 12 V.
5. The 12 V ground and the microcontroller's ground joined.

## Check yourself

- Which leg of an NPN goes to ground when it's a switch? *The emitter.*
- Why a diode across a motor? *To absorb the spike when it switches off.*
