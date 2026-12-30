# Frame counter and practice panel

Turn on **Frame counter** under **Options â†’ UNBOUND â†’ Interface**. The upper number is the
frame rate. The smaller number below it is the 1% low. Both use white lettering with a blue
shadow like the time trial timer. **Detailed counter** adds frame times, game steps and a graph.
See [counter settings](dev/MENU.md#detailed-counter) for position, title and time windows.

The detailed counter and the [practice panel](PRACTICE.md) use the pale opaque background,
blue labels and red highlights of Options. In practice, red also marks speed and held buttons.
Read the timing line for **in time**, **too early** or **too late**. The same result is shown in
green or red. Both displays still start off. Practice remains unavailable in Original (62 Hz).

## How it works

When a display is enabled, the game thread checks the loaded Helvetica regular, bold and light
italic fonts. The render thread reads the alpha channel of their managed DXT5 textures once.
It releases the texture references and keeps the letter masks in memory for display changes.
The first page tall enough for the requested digits supplies the type. The largest readings
exceed all three sizes and use the highest resolution page. Digits have a common advance.

If the font layout, characters or textures are unavailable, the overlays use Segoe UI and write
one line to the log. No font or texture is installed, written to disk or included with the mod.
The video editor's [counter cards](../tools/cards/README.md) keep their existing design.

The detailed counter, practice panel and photo help strip cache opaque pixels in the
backbuffer's format. One surface copy per panel keeps the trial timer from showing through.
Only the small counter blends its white lettering and soft shadow over the game.
Photo mode reads the saved image before it draws the strip.

## Drawing another panel

Use `panel::game` from `src/ui/overlay_style.h` for the following calls.
Call `Enable()` on the game thread when the display is first enabled.
On the render thread, keep a `Font` and call `font.Make(size, Typeface(), Bold)` once per size.
Choose `Regular` for labels, `Bold` for values and `Headline` for italic titles.
Check that `panel::PixelSize(format)` is nonzero and that font creation succeeded.
Wrap the locked upload surface in `OpaquePanel bar{lock, width, height, format}`.
Use `bar.Clear()` for pale paper and `bar.Text(font, x, y, text)` for blue text.
For a different background, pair `bar.Clear(Strip)` with `bar.Text(font, x, y, text, Red, Strip)`.
Subtract `font.Width(text)` from the right edge to align changing numbers.
Unlock, upload on changes and copy the cached surface with `StretchRect` until reset.

## Measurements and limits

At the start of Playground One, three alternating ten-second pairs compared the previous
counter with the opaque version. Both ran uncapped at 2560 × 1440 on a Radeon RX 7900 XTX
with DXVK and HDR. The compact counter had one pair, so its result is less certain.

| Counter | Average FPS | 1% low | Mean frame | CPU time to draw |
| --- | ---: | ---: | ---: | ---: |
| Previous detailed | 952.3 | 741.5 | 1.0501 ms | 1.50 µs |
| Opaque detailed | 950.5 | 749.0 | 1.0521 ms | 1.50 µs |
| Previous compact | 905.0 | 721.3 | 1.1049 ms | 1.29 µs |
| White compact | 953.4 | 747.2 | 1.0489 ms | 3.44 µs |

The opaque panel's average was within the previous range of 949.3–953.9 FPS.
Mean time from simulated mouse movement to GPU completion was 3.59 ms before and
3.60 ms after for the detailed counter. This excludes the display.

The base, Czech, Hungarian, Polish and Russian font packages passed offline checks for the
letters, digits and punctuation used by the overlays. Custom headings outside printable ASCII
use Windows text rendering. The detailed panel occupies the same space as before, so it can
cover the trial timer. Use the centre position to leave the timer clear.
