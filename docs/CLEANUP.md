# Searches for unused objects

About once a minute, the game checks which objects it can delete. A search takes several milliseconds
even when it finds nothing. If you start turning at that instant, the picture can respond late.

Unbound lets that search wait while you play a chapter or time trial with enough memory to spare.
It checks the available address space and the number of objects once per game second when a search
is due. The game still decides what to delete. It can collect objects while paused, when you restart
or travel, or whenever it explicitly requests a collection.

A request from the game itself never waits. It asks for one whenever a section of the level leaves, and some
level scripts load the next section only after the last one has left memory.

In an Edge time trial with a deliberately short timer, all 49 searches during the mouse test could
wait. The slowest mouse response near those timer checks fell from 6.17 to 3.33 ms, measured through
the end of drawing on the graphics card. A collection that has to run can still cause a hitch.
See [test results and limits](dev/SLOW_FRAMES.md#periodic-object-searches).

This is on by default with the [Performance part](PARTS.md). To troubleshoot memory use, set `CleanupTimer=0` under
`[Modules]` in `unbound.ini` to restore the previous preference for a still view. For the game's own
schedule, set `SearchUnusedWhenStill=0` under `[Smooth]`. Restart the game after either change.
