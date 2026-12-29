# Input delay

Measured in software by `src/harness/delay.cpp` (test runs only): single mouse counts are sent to Windows 4 to 11 ms apart and followed through raw
input, the game tick that uses them, the picture made from that tick, and the moment the graphics card has finished it. Not included: the mouse, the
way of the finished picture to the screen, and the screen. Vulkan renderer only.

Flyby 11 to 19 s, 2560x1440, about 1040 movements per run, 7950X3D (8 cores), RX 7900 XTX. Milliseconds from the movement to the finished picture.

| Setting | average | 95 % below | FPS avg / 1% low | runs |
|---|---:|---:|---:|---:|
| before this page (HDR on, priority 0, LateInput 0) | 5.22 to 5.39 | 6.3 to 6.7 | 613-650 / 279-344 | 4 |
| HDR and 16-bit picture off | 5.07, 5.32 | 6.3, 6.9 | 616-647 / 277-373 | 2 |
| effects physics on the game thread | 6.47, 6.81 | 10.8, 11.5 | 453-474 / 101-105 | 2 |
| `[Smooth] FrameThreadPriority=2` | 5.08 to 5.16 | 6.0 to 6.3 | 634-653 / 358-394 | 4 |
| same, with Anti-Lag 2 | 4.94, 4.98 | 6.0, 6.1 | 639-652 / 370-372 | 2 |
| priority 2 and `[Rate] LateInput=1` | 4.72, 4.73 | 5.7 | 620-621 / 372-378 | 2 |
| priority 2 and a limit of 500 FPS | 4.36, 4.41 | 5.4, 5.5 | 499-500 / 339-349 | 2 |
| graphics card at its limit (8x MSAA): LateInput 0 | 7.90, 8.02 | 9.4, 9.5 | 436-440 / 298-304 | 2 |
| graphics card at its limit (8x MSAA): LateInput 1 | 6.83, 6.89 | 8.3, 8.4 | 434-439 / 277-282 | 2 |
| shipped settings, Anti-Lag 2 on: LateInput 1 | 4.44, 4.56, 4.43 | 5.6 to 5.8 | 648-655 / 386-401 | 3 |
| shipped settings, Anti-Lag 2 on: LateInput 0 | 4.65, 4.76, 4.74 | 6.2 to 6.6 | 679-694 / 390-409 | 3 |
| same with a limit of 500 FPS: LateInput 1, 0 | 4.19, 4.20 | 5.2, 5.3 | 499, 500 / 338, 340 | 1 each |
| our graphics upgrades and HDR off | 4.05, 4.12 | 5.6, 5.7 | 745-797 / 327-384 | 2 |

The two rows with the graphics card at its limit were measured with a slightly more careful LateInput than the final one.

- **LateInput** (`[Rate] LateInput=0`, default `0`, live on the UNBOUND page; `src/rate/late_input.h`): the game used to stand still at the end of a frame until the render thread was done. Most of that now happens
  before input is read. A simulation of the two threads says 33 to 18 ms at 60 FPS with the graphics card at its limit. Not measured in the game.
- **LateInput after a long picture.** It learned its wait from every picture, also from a single one of 20 to 80 ms, and then held the next ones up
  by itself, by up to 38 ms, less from picture to picture. With a limit of 500 and one long picture every 0.7 s that was 26.7 s out of 168 s (58 stretches
  over 0.2 s, the longest way back to the usual pace 776 ms). A single long picture now teaches it nothing, and a wait that is too long goes away at once: no
  stretch in 170 s, the longest way back 47 ms. A slower pace that stays is still learned, within 0.3 s. Flyby, three flights each in turns:

  | LateInput 1 | Input delay | Average | 1 % low |
  |---|---:|---:|---:|
  | limit 500, before | 3.42, 3.41, 3.36 ms | 500 | 368, 369, 366 |
  | limit 500, after | 3.41, 3.40, 3.37 ms | 500 | 371, 370, 368 |
  | no limit, before | 3.40, 3.38, 3.42 ms | 917, 930, 906 | 462, 468, 443 |
  | no limit, after | 3.39, 3.39, 3.43 ms | 930, 925, 915 | 451, 367, 487 |

- The engine collects key presses at the end of a frame. They are now collected again after every wait at the start of a frame, so a frame rate limit
  no longer makes them older. Not measured: the test sends mouse movements only.
