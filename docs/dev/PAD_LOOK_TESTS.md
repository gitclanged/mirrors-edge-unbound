# Touchpad look, gyro and extra buttons: what still has to be tried

Points 1 and most of 2 were done on 2026-12-30 with a simulated wireless DualSense (`[Harness] ControllerProbe=3`, `ControllerProbeMs=4`) and play scripts with `swipe` and `turn`, see `src/harness/play.cpp`. **No hand has tried it on a real pad yet**, and nothing of points 3 and 4 has been run. A step that fails stops the ones below it.

## Results with the simulated pad

`TT_EdgeA01_p`, 2560×1440, reports every 4 ms. Time trials show 85 degrees and the game scales mouse, stick and so also this movement by the view angle, which is why 90 degrees of the pad turn the camera by 85 there.

| Movement | Expected | 500 FPS | 62 FPS | Original (62 Hz) at 500 FPS |
|---|---:|---:|---:|---:|
| 960 units right in 0.5 s | 83.57° | 83.57° | 83.57° | 83.57° |
| the same in 0.06 s | 83.57° | 83.56° | 83.56° | 83.56° |
| the same in 2.5 s, left | 83.57° | 83.56° | 83.56° | 83.56° |
| 480 units up | 41.08° | 41.07° | 41.07° | 41.07° |
| click while the finger slips 30 units | 0 | 0 | 0 | 0 |
| Gyro 1x, 90° in 1 s | 84.99° | 84.73° | 84.67° | 84.74° |
| the same with the pad held at 45° | 84.99° | 84.79° | 85.10° | 85.19° |
| Gyro 2 degrees a second for 3 s | 5.67° | 5.66° | 5.66° | 5.66° |

Right turned right, up looked up. The prompts stayed on the controller all the time once a stick had been used. The stand-in ends its turn between two reports, so a few tenths of a degree there are its own.

**Found this way:** in Original (62 Hz) a swipe turned only 22 instead of 84 degrees at 500 FPS. The game's own mouse smoothing divides by the number of mouse events in a step, and this movement added one per picture. It now goes around that smoothing (`src/input/turn.cpp`, `ExactLook`).

## 1. Without a controller, about ten minutes

1. Done, all passed. `test.bat pad_look_test gamesir_test controller_slots_test menu_test xinput_test mouse_turn_test`, then the complete test pass, `tools/check.py` and `tools/public_check.py`.
2. Flight with both options off, before and after: average, 1% low, frame time. Then with **Touchpad look** on and the pad lying still. Expected: no difference beyond the usual spread.
3. The Controller group in the menu. Done at 1440p with a DualSense (10 rows). With a DualSense Edge it has 14.

## 2. DualSense, by cable and wireless

1. One slow swipe across the full pad turns about 178 degrees (the first 16 of 1920 units do not count), a fast one too. The same distance up or down turns by the same angle.
2. Press and hold left and right, also with a finger that is moving. The camera must not move, and both click actions work as before.
3. Rest a finger on the pad, use a second finger, lift and touch again: no jump.
4. Vibration, triggers and PlayStation prompts stay while swiping. Prompts stay on the keyboard while the pad lies on the table with gyro on.
5. **Gyro look 1x**: turn the pad by 90 degrees, the camera turns by 90 degrees. Right is right, front edge up looks up. Repeat with the pad held upright.
6. Pad on the table for ten seconds: no drift. Then a very slow turn by hand, also straight after the rest: it must not stop or creep back.
7. Menu, pause, photo mode, Alt+Tab, switching pads and unplugging: no jump afterwards.
8. **Original (62 Hz)** engine: same angles, smooth.
9. Input delay of a swipe against the right stick. Movement is spread over one report interval, 1 to 4 ms on this pad. If it can be felt, hand it out at once.

## 3. DualSense Edge

No pad to try it on so far. Paddles and Fn buttons follow SDL's published button bits only.

## 4. GameSir G7 Pro

Only after its owner agrees to the switch into Xbox One mode. Unplugging the receiver undoes it.

1. Build and start `tools/g7_test`. It asks before it switches. Note the new product ID, the report rate, each button, the direction of each axis and the drift. See [GAMESIR.md](GAMESIR.md).
2. If that works, `[Input] GameSir=1` and the points 5 to 8 above. This pad reports about 62 times a second, so movement is spread over up to 16 ms.
3. Rumble while and after the switch. Ordinary buttons in every case, also when the switch fails.
4. Unplug while playing, plug in again, leave the game.
