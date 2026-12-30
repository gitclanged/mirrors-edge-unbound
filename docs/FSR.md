# FSR 3.1

With Unbound’s Vulkan renderer on a supported graphics card, open **Options → UNBOUND**, change **Group** to **Graphics**, set **Smoothing method** to **FSR 3.1** and restart. The method uses details from recent frames to smooth moving edges, including thin wires and fences. The game still draws the crosshair, HUD and menus at display resolution. FSR does not generate extra frames.

* **Off** leaves smoothing to the game's Anti-Aliasing setting (MSAA).
* **SMAA** smooths edges in the current picture. It works with MSAA.
* **FSR 3.1** uses **Scene size** in **UNBOUND → Presets and frame rate**. At **100%** you get native anti-aliasing. Lower values draw a smaller world and upscale it. For a custom percentage, set `SceneScale` in the `[Graphics]` section of `unbound.ini`, for example `SceneScale=73.1`.

While FSR runs, the game uses a single sample and ignores Supersampling and Minimum frame rate. Your saved MSAA setting returns when you switch back and restart. The menu hides FSR if the renderer or device lacks support. If FSR cannot start or a view lacks camera data, SMAA takes over.

## Cost at 2560 × 1440

On a Radeon RX 7900 XTX, native FSR reduced the frame rate in both tests. Input delay fell on the fixed Edge camera and rose during the Escape flight (seconds 12 to 22).

| Scene | Preset and smoothing | Average FPS | 1% low | Frame time | Input delay |
| --- | --- | ---: | ---: | ---: | ---: |
| Edge | Ultra, 4× MSAA + SMAA | 500 | 416 | 2.000 ms | 6.92 ms |
| Edge | Ultra, FSR native | 410 | 347 | 2.438 ms | 5.90 ms |
| Escape | Ultra, 4× MSAA + SMAA | 566 | 416 | 1.766 ms | 5.14 ms |
| Escape | Ultra, FSR native | 430 | 349 | 2.328 ms | 5.59 ms |
| Edge | Frames before, off | 749 | 598 | 1.335 ms | 3.96 ms |
| Edge | Frames after, off | 761 | 620 | 1.314 ms | 3.91 ms |

Each comparison averages three alternating pairs with HDR, no frame cap and Anti-Lag 2 on. The Frames rows compare builds before and after adding the FSR option. Smoothing stayed off in both. [Input delay](dev/INPUT_DELAY.md) runs from sending the mouse movement until the graphics card finishes the picture. The display adds its own delay.

Fast movement and transparent objects can still leave brief trails. Smaller scenes can lose fine detail. Use SMAA if these effects bother you. [UNBOUND ULTRA](PRESETS.md) keeps 4× MSAA and SMAA. UNBOUND FRAMES keeps both off.
