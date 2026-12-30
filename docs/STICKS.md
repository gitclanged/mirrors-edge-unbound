# Controller sticks

Open **Options → UNBOUND → Controller** or edit `[Input]` in `Binaries\unbound.ini`. All four settings apply live and affect real gamepads only. Devices listed in `AnalogKeyboards` (such as Wooting keyboards) bypass stick shaping.

At the defaults (`StickDeadZone=-1`, `LookCurve=100`, `LookSpeed=100`, `InvertStick=0`), controller state passes through untouched byte for byte.

| Setting | Key in `unbound.ini` | Default | Range | Applies | What it does |
|---|---|---|---|---|---|
| Stick dead zone | `[Input] StickDeadZone` | Original (`-1`) | `-1` (original), `0` to `40` (%) | Live | Round dead zone for both sticks. Pre-compensates for the game's built-in 30% per-axis dead zone so movement starts smoothly right past your chosen zone while full tilt stays exact. |
| Look curve | `[Input] LookCurve` | Linear (`100`) | `100` to `300` (exponent × 100) | Live | Response curve on the right stick beyond the dead zone (`200` = quadratic). Full tilt stays full. |
| Look speed | `[Input] LookSpeed` | 100% (`100`) | `25` to `100` (%) | Live | Scales right-stick deflection up to full controller tilt (cannot exceed 100% full tilt; raise in-game sensitivity for faster turns). Left stick always keeps full tilt so walking and tricks are unchanged. |
| Invert right stick | `[Input] InvertStick` | Off (`0`) | `0` (Off), `1` (On) | Live | Inverts up and down on the right stick only. Mouse look is unchanged. |
