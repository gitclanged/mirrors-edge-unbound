# Practice

In **Options → UNBOUND → Practice**, turn on **Practice tools** and choose the displays you want.
All four switches start off. In the `[Practice]` section of `unbound.ini`, set `Enabled=1`
and any of `Speedometer=1`, `Keys=1` and `Timing=1`. Original 62 suspends the whole feature.
In Every frame, check your leaderboard's rules before using even the displays. Time trials
and chapter speed runs remain ordinary, eligible runs. The panel is read-only there and
while connected. It stays hidden in unrecognised game modes.

## Repeat a move

In offline story play, save just before a jump. Load to try it again, including after the game
respawns you. Keys use the game's names, for example `F5` or `NumPadOne`. Change them in the
INI before starting the game. Use `0` to leave a shortcut unassigned. Pick unused keys because
practice never consumes game input. Practice keys take priority over the [photo shortcut](PHOTO.md). When practice
keys repeat, the first entry in the table wins. [Quick keys](QUICK_KEYS.md) reserve F5 through
F9 and any replacement practice keys.

| Default | Key | What happens |
| --- | --- | --- |
| F5 | SaveKey | Replace the selected spot in memory |
| F6 | LoadKey | Return to its position, facing, view, velocity, move and health |
| F7 / F8 | PreviousKey / NextKey | Select one of eight spots without moving |
| F9 | SlowKey | Cycle through half, quarter and normal game speed |

Save and load during an ordinary run, jump or fall. Finish a grab, swing, slide, ride or scripted
move first. Wait until you have control and the same part of the chapter has loaded. The game
checks collisions. A blocked spot can fail or shift slightly. Doors, enemies, pickups, weapons,
triggers and the rest of the world stay as they are. The move's animation can restart. The game
can still activate triggers and autosave story progress normally. Exiting clears all spots.

Slow motion changes the game step while you play. The camera and controls still receive
input every frame. The game keeps control of Reaction Time and scripted speed changes.
Death, a level change or leaving practice returns the game to normal speed.

## Read the panel

- The large number is horizontal speed. **Up** is signed vertical speed, **Peak** is the highest
  horizontal speed since landing. All three use km/h. The plot spans three game seconds and
  scales up above 36 km/h. The race game converts distance with 0.01 metres per unit. The
  standing cylinder is 90 units high on each side of its centre, or 1.80 m overall. Multiply
  units per second by 0.036. A speed of 650 gives 23.4 km/h.
- The square shows the movement axes the game receives, including keyboard input. The buttons
  follow the game's movement and action bindings. The gap between the last two presses is in
  real milliseconds. Two presses in one tick read zero. Taps between samples and custom
  command chains can be missed.
- Timing uses the [trick notes](dev/TRICKS.md) and observed game events. For a side jump, aim
  to strafe and jump together. For a wall boost, press jump again on wall contact. A kick jump
  uses the observed airborne kick exit and one reference tick (about 16 ms). Coil as you rise
  with enough forward speed. Roll within the last 200 ms before impact (after a crouch press the game ignores another press for 0.6 s). For a springboard,
  **First step** checks time to the low ledge at your recent speed and the 20-unit minimum
  distance. Only a real springboard move confirms the second ledge. Timing alone cannot judge
  geometry, direction or a weapon restriction. Estimates can be off by a poll.

## Why there is no checkpoint jump

The game records a ghost during the race and handles completion, rating and saving on separate
paths. Moving Faith past a checkpoint would leave those paths active. Practice never changes the
timed game, its clock or its result. It never asks for a profile write. Use story spots to repeat
a route. See the [course proposal](#a-course-built-from-the-installed-game).

## Checks in the game

On the Edge A01 time trial, the same 144 Hz run and coil gave 605 identical samples of
position, velocity, view, physics and move with the displays off and on. The panel showed
22.7 km/h where the game's rounded number was 23. The jump and crouch were 264 ms apart.
Save, load and speed changes were refused in both the trial and the chapter speed run.
The lab save directory, including profile content and modification time, stayed unchanged
through those attempts. Neither test finished a race.

On the prologue rooftops, loading a saved jump reproduced position, velocity, view, move
and physics at 30, 62, 144 and 500 Hz and uncapped. Loading during a vault was refused.
After death and respawn a running spot restored the saved speed and health. At 144 Hz the
game step measured 6.944 ms normally, 3.472 ms at half speed and 1.736 ms at quarter speed.
A display reset with HDR active succeeded at 2560 × 1440.

At the fully loaded Edge A01 start, three alternating 10-second samples per setting gave
these averages at 2560 × 1440 with HDR, DXVK and Every frame uncapped.

| Practice | Average FPS | 1% low | Mean frame time | 99th percentile |
| --- | ---: | ---: | ---: | ---: |
| Off | 931.5 | 658.0 | 1.074 ms | 1.399 ms |
| All displays | 928.6 | 647.6 | 1.077 ms | 1.402 ms |

A separate test from sending a mouse movement to GPU completion averaged 3.590 ms off
and 3.589 ms on. These tests exclude the physical mouse and screen. The performance run
used a stationary view. Moving through a chapter can cost more.

## A course built from the installed game

A first course could reuse a short route on existing story rooftops. The player would choose
**Course** from Practice while offline. Start with the game's normal chapter and checkpoint
loader. Wait for control and for every requested sublevel to become visible. Validate the
chapter name and the floor under each start. If a chapter or surface is missing, skip that
station with a reason. Keep the same restrictions as practice spots throughout.

Use a small route description per station. Record the chapter and checkpoint names, an approach
position and view, starting speed, finish volume, move sequence and a short instruction. Draw
arrows, a start line and finish markers as an overlay. A station can ask for a left dodge from
rest, two jumps along the same wall or a timed roll down a drop. Use the game's surfaces for
collision. Test both sides of a wall and require a real landing before scoring. A springboard
needs two ledges, so include it only after confirming both in play.

To add a missing obstacle later, resolve a small set of static meshes and materials already
loaded in that chapter. Place temporary local actors with the original collision shapes. Check
bounds and clearance before enabling a station. Remove those actors on exit, death, travel or
loss of offline status. If those checks fail, keep just the route on the original surfaces.
Ship only route numbers, object names and original drawing code. No maps, models, textures or
extracted packages need to leave the player's PC.

Keep local splits and best attempts in memory. Never register a time-trial stretch or call the
race, ghost or profile services. Test by repeating each approach at multiple rates, comparing
the move, exit speed, landing point and input-to-picture delay, and verifying unchanged profile
files. This course is a proposal for later work.
