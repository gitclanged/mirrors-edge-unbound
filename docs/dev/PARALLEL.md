# The render thread: what was moved, what was removed, and why there is no job pool

"Measured" below means an offline benchmark of the replacement against the game's own machine code, Ryzen 9 7950X3D, cores 8 to 15, on a machine in use. "Estimated" is that result times the part's share in a profile of the flyby (1.6 ms per picture). None of the three changes has been timed in the game yet.

## Where the time goes

The game thread waits for the render thread 36 % of a picture. Most of that is not work of the render thread:

* 28 % of the render thread's samples lie in EndDrawingViewport (0x18B9C80): Present, then 0x18B4AA0, which asks again and again whether the graphics card has finished the *previous* picture. That is the 29 % in ntdll. With all our graphics options on, this machine is limited by the graphics card in the flyby.
* The rest is about 1.15 ms of real work per picture, spread thin. No engine function has more than 3 % of its own: 0xCE32F0 2.8, 0x108EC30 2.3, 0xF7B7F0 1.6, 0x18BA390 1.2, 0xBB9690 1.1. DXVK's d3d9.dll has 20 % on this thread.

So less work here raises the frame rate where the processor is the limit (slower processors, lighter settings, slow frames), not in the flyby on this machine. A model of the frame loop that fits the measured 658 pictures per second and 4.5 ms of delay gives, for 0.12 ms less work: nothing with the card as the limit, and with little load on the card about 9 % more pictures and 0.3 ms less delay (estimated).

## What was changed

All four settings default to `1` (`unbound.ini` only, restart required; `0` turns that part off).

| Change | Setting | Measured | Per picture, estimated |
| --- | --- | --- | --- |
| Cloth skinning, `src/render/skin.cpp` | `[Render] FastCloth=1` | 1000 points and 2000 triangles: 83 -> 26 us | 40 to 75 us in the flyby. The upper figure takes the cloth functions' 7 % of the profile as they stand; that share counts old return addresses, the functions' own samples prove about half of it |
| Objects outside the view, `src/render/visible.cpp` | `[Render] FastVisibility=1` | 4000 objects: 38 -> 14 us, 47 -> 21 to 28 us with cold memory | 6 us per 1000 objects of the level. The log gives their number |
| Light on characters, `src/render/small_pictures.cpp` | `[Render] FastSmallPictures=1` | Once a second and character the game draws its surroundings into 16x16 pixels: 585 -> 304 extra draw calls (flyby), that picture 0.1 ms shorter. All 200 pixels of 50 such pictures were the same with and without; leaving out every object changed them by up to 115 of 255 | only in those pictures. They were 8 of the 57 slowest ones, now none |
| Six more draw lists, `src/render/fast_draw.cpp` | `[FastDraw] AllDrawLists=1` | 290 -> 107 to 125 ns per walk of two groups | 8 to 15 us. Only 0xCE4BF0 shows in the profile (0.9 %) |

Each writes a line to `unbound.log` within the first minute and then once a minute: `cloth: ...`, `visible: ...`, `FastDraw: ... walks`. No line means the part did nothing.

**Cloth.** Two parts in the middle of 0x108EC30 are replaced: all points with their bones (0x108ED7C to 0x10902DE) and the simulated cloth with its tangents (0x109034A to 0x1090C07). Blend shapes keep the original loop. The sums keep their order, the point loop its rounding towards zero, 1/sqrt the same instruction. The mirroring sign is a determinant that equals a squared length; only when that is below 0.01 can rounding turn it, and then the game's own x87 function decides. `tests/skin_test.cpp` runs the whole original function on 60,000 random models with torn cloth, points mapped twice, and texture coordinates that are not numbers: the bytes for the graphics card are the same. One difference in memory: the original keeps its tangent sums in the mesh object (+58h), ours are beside it. Within the class only this function reads them.

**Objects outside the view.** The loop in 0xCE32F0 takes one object after another through an iterator, distance tests and a box test. The two calls of the iterator now go to a step that tests 32 objects from the scene's compact list and returns only those the original would not drop there; the original body looks at them again. An object loses its visibility bit at its own turn, as before. More than one view in the picture: original step. `tests/visible_test.cpp` runs the original loop on 60,000 random levels, with values that are not numbers: the same objects arrive in the same order with the same bits.

**Draw lists.** The same template as the two lists FastDraw already had: the other four kinds of baked light in the base pass (0xCE4AB0, 0xCE4BF0, 0xCE4D30, 0xCE4FB0), the second kind of list in the depth pass, walked twice per depth group (0xCE0B60), and the one for the velocity buffer (0x107F430; it runs only with the engine's own MotionBlur, which every preset of the game leaves off). The order of draws is unchanged. The game has 21 of these in all. Still original: 0x1082930, the hit test of the editor, which never runs in the game, and twelve for dynamic lights on static objects (0xF27BA0, 0xF4DF60, 0xF5D450, 0xFECAB0 and the two after each), none of which shows in the profile.

## Shared data

All three run on the render thread at the place of the original code, before the same device calls. They start no thread and keep no pointer past the call. What they share with another thread:

* the numbers for the log (`ub::Counter`): one thread counts, the game thread reads, both atomic, nobody resets them;
* the cloth state (bones, PhysX places): read at the same place in the same render command as by the original, only for a shorter time. Whatever kept the game thread away from it before still does;
* buffers of our own (tangent sums, verdicts for 32 objects) belong to the render thread. The original function could not run twice at once either, it works in fixed memory at 0x200BB40.

## Why no job pool

The wake-up was measured: a sleeping helper starts 4 us after the call (99 %: 7 us, best case, on idle cores), and the call costs the caller 1.2 us. Only a helper that spins starts at once, and that takes a whole core from the graphics driver and the game.

| Candidate | What is left | With two helpers at best (estimated) |
| --- | --- | --- |
| Cloth | 26 us per 1000 points, several meshes, each followed by its own copy to the card | 10 to 20 us of 1600 |
| Visibility | 14 to 28 us per 4000 objects | 5 to 10 us, less than the 99 % wake-up in bad pictures |
| Moving objects (0xBC23C0, 0x101EEE0, 0x101EB10): about 100 us | takes every moved object out of linked lists and adds it again | none: the order of the lists is the order of the draws |
| Material parameters (0xF7B7F0): 1.6 % | device calls in between | none |
| Particle vertices | not in the profile: no such function has 0.7 % of its own or 6 % with its callees in the flyby. A scene full of smoke was not profiled | unknown, nothing to gain here |

One percent of a picture does not pay for new ways to go wrong. If a later piece of more than about 100 us without device calls turns up, this changes.

Cloth as a job that runs beside the scene would have saved about 95 us instead of 75, but later render commands may free the mesh, its buffers and the bones while the job runs. That cannot be tested without the game.

## Looked at and left

* **Waiting for the graphics card at another place** (just before the scene instead of after Present): the model says no more pictures and 0.6 ms more delay.
* **Reading input later**: the scene waits in the render thread's queue for a moment after the game's step. Waiting that long *before* the input is read would cut the delay by 0.33 ms at 0.2 % fewer pictures (model). It belongs into `ub::BeforeInput`, touches frame timing and needs a measurement with the delay recorder first, against Anti-Lag 2, which does a similar thing.
* **DXVK**: its own code has no asserts that a release build would drop. Its build has no link time optimization; with 20 % of this thread in it, trying `b_lto=true` is worth a measurement.

`slow.cpp` compared a return address with the address of the call, so its column for the graphics card was always 0 and the time was in the column for occlusion. It is right now.
