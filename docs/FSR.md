# FSR 3.1 and FSR 4

With Unbound’s Vulkan renderer on a supported graphics card, open **Options → UNBOUND**, change **Group** to **Graphics**, choose **FSR 3.1** or **FSR 4** under **Smoothing method** and restart. The method uses details from recent frames to smooth moving edges, including thin wires and fences. The game still draws the crosshair, HUD and menus at display resolution. FSR does not generate extra frames.

* **Off** leaves smoothing to the game's Anti-Aliasing setting (MSAA).
* **SMAA** smooths edges in the current picture. It works with MSAA.
* **FSR 3.1** and **FSR 4** use **Scene size** in **UNBOUND → Presets and frame rate**. At **100%** you get native anti-aliasing. Lower values draw a smaller world and upscale it. For a custom percentage, set `SceneScale` in the `[Graphics]` section of `unbound.ini`, for example `SceneScale=73.1`.

While FSR runs, the game uses a single sample and ignores Supersampling and Minimum frame rate. Your saved MSAA setting returns when you switch back and restart. The menu hides FSR if the renderer or device lacks support. If FSR cannot start or a view lacks camera data, SMAA takes over.

## FSR 4

Install the **Graphics** part with Setup. It includes the 64-bit helper and AMD's Vulkan libraries. You need a graphics card and driver that can run FSR 4. When you open **UNBOUND → Graphics**, give the game a few seconds to check. **FSR 4** appears only if the check succeeds. If the files are missing, use **Repair** in Setup. You can keep using FSR 3.1 without the helper.

While the helper starts, the renderer smooths the current picture locally. If the helper stops responding, you may see a hitch before SMAA takes over. The game keeps your selection for the next launch. To switch back, select **FSR 3.1** and restart.

### Escape flyby at 67% scene size

We ran each method once on a Radeon RX 7900 XTX at 2560 × 1440 with no frame cap. FSR 4 also ran at 100% (native anti-aliasing).

| Method | Average FPS | 1% low | Mean frame time | Key to GPU completion |
| --- | ---: | ---: | ---: | ---: |
| FSR 3.1 | 654 | 153 | 1.528 ms | 4.90 ms |
| FSR 4 (4.1.2) | 274 | 222 | 3.652 ms | 12.33 ms |
| FSR 4 (4.1.2), scene size 100% | 246 | 210 | 4.065 ms | 13.89 ms |

AMD's own pass takes 2.1 ms of each picture on this card, the way to the helper and back about 0.4 ms. The rest is the game. That puts a ceiling on the frame rate which no setting removes, so use FSR 3.1 or SMAA for high frame rates. The delay column measures from a simulated key press until the graphics card finished the picture. The display adds its own delay. Your results can differ.

## FSR 3.1 cost at 2560 × 1440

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
