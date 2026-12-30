# Chapter race clock

`[Rate] ExactClock=1` keeps the elapsed chapter time and distance in double precision. Zero selects the original additions. Original 62 always uses the game's additions. This changes speed run results. Separate time trials use the level clock and are unaffected.

TdSPLevelRace.Tick still runs. The hook observes the script's decision in ShouldIncremetLevelTimer only during that tick, ignoring the HUD's separate query. It snapshots the persistent data store and speed after the game's gate. After checking that the original additions match, it accumulates their single-precision increments in double precision and publishes rounded floats. Restarts, external changes and changing modes rebase the totals. The original script controls pauses, death and when a race ends.

`tests/exact_clock_test.cpp` uses the executable's float addition handler at `0x1142FB0` with simulated operands, the module's actual callbacks and a simulated 600 seconds at 8 m/s. The optional argument names a file of frame intervals in seconds, one per line. Intervals repeat until 600 seconds.

| FPS | Original seconds | Corrected seconds | Original metres | Corrected metres |
| ---: | ---: | ---: | ---: | ---: |
| 30 | 599.941772 | 600.000061 | 4799.5342 | 4800.0005 |
| 62 | 600.140869 | 600.000000 | 4801.1270 | 4799.9995 |
| 144 | 600.617920 | 600.000000 | 4804.9434 | 4800.0000 |
| 500 | 602.317261 | 600.000000 | 4818.5381 | 4800.0000 |
| 1000 | 600.516541 | 600.000000 | 4804.1323 | 4800.0000 |
| Uncapped replay (516.53) | 599.929321 | 600.000000 | 4799.4346 | 4800.0000 |

The fixed-rate rows use Every frame. Running at 62 FPS with this mode differs from selecting Original 62.

The uncapped replay repeats 15,800 game-thread intervals measured with QueryPerformanceCounter across three uncorrected Edge rooftop runs (30.595685 s total). The last interval is cut to end at ten minutes. This tests accumulation against the PC clock with a constant speed. It does not simulate the game's pause rules during a checkpoint restart or establish a live ten-minute finish time. In a separate loaded chapter race the live counter advanced from 0.540 s to 3.541 s in about three seconds.
