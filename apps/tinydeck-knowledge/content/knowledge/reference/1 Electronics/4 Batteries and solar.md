# Batteries and solar

Power planning for off-grid gear.

## Battery types

| Type | Volts a cell | Notes |
|---|---|---|
| Alkaline AA | 1.5 | not rechargeable |
| NiMH AA | 1.2 | rechargeable, safe |
| Li-ion / LiPo | 3.7 nominal, 4.2 full | light; needs a protection circuit |
| LiFePO4 | 3.2 nominal, 3.65 full | long life, safer lithium |
| Lead-acid | 2.0 (12 V = 6 cells) | heavy, cheap |

## Lithium safety

- Never charge below **0 °C** or above about **45 °C**.
- Don't discharge a Li-ion cell below about **3.0 V**.
- A swollen, hot or hissing pack: move it outside, away from anything that burns.
- Store at about half charge for long periods.

## Sizing a battery

1. List each device's power in watts and its hours a day.
2. Add up the watt-hours a day.
3. Multiply by the days you want to last without sun (2 to 3).
4. Divide by how deep you may discharge: 0.5 for lead-acid, 0.8 for lithium.

*Example:* a 5 W radio for 4 h and a 2 W light for 5 h = 30 Wh a day. Two days, lithium: 30 × 2 / 0.8 = **75 Wh**.

## Sizing solar

- Panel watts × sun hours ≈ watt-hours a day, times about **0.7** for losses.
- Sun hours: about 4 to 6 in summer, 1 to 3 in winter at mid latitudes.
- For the example above in winter (2 sun hours): 30 / (2 × 0.7) ≈ **22 W** of panel.

## Pointing a panel

- Face it towards the equator (south in the northern hemisphere).
- Tilt it about your latitude from flat; steeper in winter, flatter in summer.
- Even a little shade on one cell can cut a panel's output a lot.

## Charge controllers

- **PWM:** cheap; fine when the panel voltage matches the battery.
- **MPPT:** 10 to 30 % more energy, especially in cold weather or with higher-voltage panels.
- Connect the battery to the controller **first**, then the panel.

## USB power

| Standard | Power |
|---|---|
| USB 2.0 port | 5 V, 0.5 A |
| USB charger | 5 V, 1 to 2.4 A |
| USB-C PD | up to 20 V, 5 A |
