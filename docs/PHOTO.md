# Photo mode

Press **F11** in offline story play. **Options → UNBOUND → Camera → Photo mode** offers other keys or none.

```ini
[Photo]
Key=F11
Folder=
```

Use the same key or Escape to resume. The shortcut stays out of menus, loading, scripted cameras, time trials, speedruns, online sessions and Original 62. Existing bindings, F5 through F9, practice keys and quick keys take precedence.

| Control | Action |
| --- | --- |
| WASD and mouse, or both sticks | Fly and look around |
| Jump and crouch bindings | Rise and descend |
| Right Shift, Ctrl or right trigger | Fly faster |
| Alt or right shoulder | Make fine adjustments |
| Q and E | Roll |
| Wheel | Change the horizontal field of view from 10° to 120° |
| Enter | Save one picture |

Left Shift normally crouches. An unbound Shift key selects the fast speed. Practice, the frame counter and quick keys pause while the camera is open. The HUD, panels and bottom help strip stay out of the file. Depth of field follows the usual graphics setting. There is no manual focus control.

Pictures go to the Windows Pictures folder under `Mirrors Edge Unbound`. For another location set `Folder` to an absolute path whose parent exists and restart. Wait for the save message before taking another picture. If saving fails, check write access and free space.

The PNG uses the full output resolution. HDR highlights roll off smoothly in the PNG. When HDR is active the Windows JPEG XR encoder also saves a linear scRGB `.jxr` beside it. A JPEG XR failure leaves the PNG intact. Names contain local date, time and a collision number.

## How it works

The game keeps polling devices and rendering. The mode skips the world step, holds the corresponding physics callbacks, asks the audio device to pause game sounds and skips the viewport's HUD and level streaming calls. It lends a camera to the view builder only for that call. Faith stays put. Travel is limited to 50 m from her. The camera can pass through walls and reveal missing geometry or the first-person body. It cannot load a missing section of the map.

The renderer reads back the picture on demand. This can briefly stall a photo frame. One background worker handles conversion and encoding. Readback is limited to 128 MiB per picture.

## Checks

`tests/photo_test.cpp` checks the reversible sites against the original executable, refusal and rollback, travel and controls at several rates, PNG and JPEG XR round trips, duplicate timestamps and a blocked destination.

Three alternating pairs of 10-second Escape flybys at 2560×1440 in HDR gave these means. Delay runs from a synthetic mouse movement to GPU completion and excludes the display.

| Build | Average FPS | 1% low FPS | Mean frame time | Mean delay |
| --- | ---: | ---: | ---: | ---: |
| 8fa1561 | 942.5 | 509.0 | 1.061 ms | 3.446 ms |
| Photo unassigned | 939.8 | 515.1 | 1.064 ms | 3.460 ms |

On the Edge rooftop, a replay with two stops during a run and jump matched the uninterrupted trace byte for byte. The harness recorded 576 samples at a fixed 1/144 s with a 144 FPS limit and 2,880 at 1/720 s without a render limit. The SDR and HDR pictures were inspected at full size. The tested build still had experimental focus controls. They were removed after the SDR output showed no change.

In a later 2560×1440 Edge rooftop test with Sharp HUD, the frame counter,
practice and quick keys enabled, the exported PNG matched both captures
taken before the overlays were drawn, pixel for pixel. Practice and quick keys
had no effect while frozen and worked after resuming. The key also switched
off and back on during the same session.

Wall runs, airborne glass and active combat still need equivalent replays. Audio continuity, every streaming boundary and actual disk exhaustion remain unverified.
