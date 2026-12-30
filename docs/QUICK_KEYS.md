# Quick keys

Set these in `unbound.ini` and restart. A zero leaves the control unassigned. With all seven at zero the module installs no input or drawing callbacks.

```ini
[Keys]
LastCheckpoint=0
RestartLevel=0
RestartTrial=0
HideHUD=0
Mouse5=0
TiltLeft=0
TiltRight=0
```

Use game key names such as `F1`, `NumPadOne` or `K`. Choose unused keys for the first four. Existing game bindings win. F5 through F9 and the [practice keys](PRACTICE.md) are reserved. Quick keys take priority over the [photo shortcut](PHOTO.md). If two of the first four shortcuts use the same key, the first one wins. Choose a different key for each extra mouse binding. Unbound logs rejected assignments in `unbound.log`.

* **LastCheckpoint** asks the story game to respawn at the last checkpoint. The usual fade and statistics reload still run.
* **RestartLevel** requires a 0.4 second hold. The story pause menu has no full restart entry. This uses the chapter selection screen’s StartGame call with an empty checkpoint and the current saving and achievement permissions.
* **RestartTrial** requires a 0.4 second hold. It uses the time trial HUD's restart blink and countdown, or the speedrun game’s restart.
* **HideHUD** toggles gameplay drawing. Death or changing levels restores the HUD. Menus, subtitles, the practice panel and the frame counter are separate. The centre dot can remain visible in story play.
* **Mouse5**, **TiltLeft** and **TiltRight** take a single game key each. For example, `Mouse5=SpaceBar` uses the current SpaceBar binding. The game’s binding list has one thumb button. Windows must report the second button or horizontal wheel. Tilt sends a tap, so choose an action that needs no hold.

Shortcuts read the local player’s pressed keys on the game thread. They require foreground gameplay and ignore input during pause, menu control, console typing, loading and cinematics. No keyboard commands or sequences are stored.

## Lab checks

At 2560×1440 the four keys were exercised in the Prologue, Playground One and their pause menus. A short restart tap did nothing. Checkpoint reload, death and respawn, chapter reload, trial restart and Prologue speedrun restart were observed. The chapter and speedrun tests stopped during their new opening scenes. The trial HUD disappeared and returned. A Windows test message for Mouse5 held and released W. Left and right tilt produced a turn and a jump.

With practice tools on, the test key for HideHUD (F4) hid and restored the trial HUD while the read-only practice panel stayed visible. F5 to F9 controlled the spots and slow motion in offline story play. The panel survived two device resets. Physical mouse hardware, subtitles during a hidden HUD and console typing were not tested.

Three alternating pairs of Escape flybys used DXVK, HDR, no MSAA and no frame limit at 2560×1440. Only the seven assignments changed. The measurements pool seconds 10 to 20 of each run, with the keys idle. Delay runs from a synthetic mouse movement to GPU completion, excluding the display.

| Quick keys | Average FPS | 1% low | Mean frame time | Mean delay |
| --- | ---: | ---: | ---: | ---: |
| Unassigned | 962.31 | 608.91 | 1.0392 ms | 3.352 ms |
| Assigned | 955.16 | 650.97 | 1.0469 ms | 3.410 ms |

The individual 1% lows were 589, 667 and 590 unassigned and 673, 656 and 627 assigned. One pair was lower with the assignments and two were higher. These runs show no consistent loss in the 1% low. The mean delay increased by 0.058 ms.
