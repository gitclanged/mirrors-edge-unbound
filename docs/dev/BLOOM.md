# Bloom strength

Set `[Graphics] Bloom=100` for the original glow. The live choices run from 0% to 200% in steps of 10%. Zero removes the glow and 200% doubles the scale selected by the game. A volume that disables bloom still has none.

The combined depth of field and bloom constructor picks its scale from the active volume or the effect. At `0xFDB470` a checked five-byte store writes that scale to the new proxy at +0x34. The replacement multiplies only this value, preserving the condition flags for the volume check. Returning to 100% restores the store. The separate depth switch still owns the near and far blur amounts. No light, exposure or tone mapping parameters change. The game's own setting that disables the entire combined effect still takes priority.

`tests/bloom_test.cpp` runs the original constructor for all 21 choices with each combination of the two volume flags and with no volume. The complete proxy matched the reference with only the expected scale changed. The test also checks restoration and rejects an unexpected store.

In the 2560×1440 SDR Edge trial at 1 second, the mean 8-bit channel value just below the bright opening (x 1030–1119, y 342–354) was 22.3, 46.3 and 55.3 at 0%, 100% and 200%. With depth of field off it was 22.5 and 44.7 at 0% and 100%. Locker handles also lost contrast as glow increased. Exposure varied between launches even with the module disabled. The byte comparison above is the check for exact restoration. The HDR rooftop runs included checkpoint fades, so they establish compatibility only.
