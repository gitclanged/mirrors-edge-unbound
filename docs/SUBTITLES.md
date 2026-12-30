# Subtitles and centre dot

Open **Options → UNBOUND → Interface** or edit `[UI]` in `Binaries\unbound.ini`. Requires `[UI] ScaleHUD=1` (the default). All three settings apply live. At the defaults (`SubtitleSize=100`, `SubtitleBox=0`, `CentreDot=100`), the game keeps its usual text layout and dot size.

| Setting | Key in `unbound.ini` | Default | Range | Applies | What it does |
|---|---|---|---|---|---|
| Subtitle size | `[UI] SubtitleSize` | 100% (`100`) | `75` to `200` (%) | Live | Resize the text and outline. The game font determines where long lines and overlong words wrap. |
| Subtitle box | `[UI] SubtitleBox` | Off (`0`) | `0` (Off), `1` (On) | Live | Draws a dark, half-transparent background box behind active subtitle lines. |
| Centre dot | `[UI] CentreDot` | 100% (`100`) | `0` (Hidden) to `200` (%) | Live | Scales or hides (`0`) the HUD centre reticle around the middle of the screen. |

Turn subtitles on in the game's own settings. Unbound leaves the language and timing alone. At large sizes, a long speech or a second speaker can run out of vertical space. Reduce **Subtitle size** if this happens. See [how the game measures lines](dev/UI.md#subtitle-layout-with-custom-settings).
