# Mouse speed

`[Input] MouseSpeed=1.00` multiplies the game's own setting by 1.00. Values from 0.05 to 4.00 are accepted. `EvenMouse=1` matches vertical speed to horizontal speed and keeps horizontal turns at full speed when looking steeply up or down. It defaults to 0. Original 62 disables both adjustments. The profile and MouseSensitivity stay untouched.

Both mouse paths reach Engine.PlayerInput.ProcessInputMatching on TdPlayerInput after sensitivity, optional smoothing and inversion. The module replaces only the mouse contribution, leaving stick input, FOV, walking, mobility and fractional carry in the existing path. Even speed divides the mouse pitch by 1.78 and cancels the 0.4 yaw multiplier from 11,469 rotation units of pitch relative to the body. The fixed-step preview shares the adjustment function and sees the original response.

Set `MouseDPI` to the mouse counts per inch for an estimate in the Mouse speed description and log. The default 0 hides the estimate. The menu resolves `MouseTurnCm` with `ub::Want` in its ready callback and calls the resulting `double (*)()` when describing Mouse speed. A missing service or a zero result means there is no estimate. A level turn takes 65,536 rotation units, so centimetres equal 65,536 × 2.54 divided by DPI, sensitivity, the active factor and the normal FOV multiplier (controller DefaultFOV × 0.01111). Custom bindings, zoom, movement penalties and managed mouse acceleration can change the physical distance.

`tests/mouse_speed_test.cpp` checks mixed stick and mouse axes, inversion, the steep-angle boundary, speed limits, Original 62 and the distance calculation.

At sensitivity 28 in the 144 Hz Edge trial, 100 scripted counts turned 2,644 units horizontally and 4,706 vertically. Steep yaw was 1,057. With EvenMouse on and a factor of 0.50 all three were 1,322 with RawMouse both on and off. Original 62 restored the three original values. The log gave 15.74 cm at 800 DPI and 85° FOV with the factor at 0.50. These are viewport inputs. Physical device acceleration and actual travel on a mouse pad were not measured.

## Combined comfort settings

At the start of Playground One (TT_EdgeA01_p), three alternating pairs compared the defaults with Bloom 0, CameraMotion 0, EvenMouse 1 and MouseSpeed 0.50 together. The game stayed in front throughout the measured intervals and there were no checkpoint restarts. Each row pools level seconds 10–20 after full loading at 2560 × 1440 HDR, DXVK, no MSAA and no frame limit.

| Settings | FPS | 1% low | Frame ms | Render thread ms | GPU ms | Delay ms |
|---|---:|---:|---:|---:|---:|---:|
| Defaults | 999.77 | 813.00 | 1.0002 | 0.4279 | 0.8453 | 3.429 |
| Changed | 998.90 | 802.33 | 1.0011 | 0.4280 | 0.8455 | 3.426 |

Delay measures an injected mouse move through GPU completion. The 1% low uses the mean of the slowest 1% of intervals between render ends. The player stood still. These runs cannot isolate individual costs or show camera movement during a race.
