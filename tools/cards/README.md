# Counter cards for the video editor

Run the scripted flight once without recording video. Set UNBOUND_Harness_CounterLog to a fresh CSV path and UNBOUND_Overlay_FrameRate to 0. Both the mod and the standalone panel log one row per Present. The writer wakes at least every quarter second of level time or every 32 ms of real time. Let the flight run briefly beyond the intended cut. Unset the log switch for the video take and keep the counter hidden.

Build from the repository root with `tools\cards\build.bat`. It produces a separate x64 executable. Put ffmpeg.exe and ffprobe.exe on PATH. Pass ffmpeg=<path> to select another build with libx264.

```powershell
.\build\cards\cards.exe .\unbound.csv unbound.mp4 title=UNBOUND from=1.6 to=29
.\build\cards\cards.exe .\old.csv old.mp4 "title=FRAMERATE INDEPENDENCE + UNHOBBLEX" from=1.6 to=29
.\build\cards\cards.exe .\original.csv original.mp4 title=ORIGINAL from=1.6 to=29
.\build\cards\cards.exe results comparison.mp4 comparison.png "ORIGINAL=.\original.csv" "FRAMERATE INDEPENDENCE + UNHOBBLEX=.\old.csv" "UNBOUND=.\unbound.csv" from=1.6 to=29
```

Place picture zero on the video frame at the chosen level time. Picture k uses the last panel refresh available at from + k/60. The tool uses the last continuous flight in the file, drops loading below one second, and includes earlier samples from that flight in the rolling windows. A dash means a value is unavailable. The standalone panel has no debris count.

- The explicit end time is exclusive for video pictures. Omit to for the entire remaining log. A results card follows for hold=8 seconds by default. Set hold=0 to omit it.
- The default scale=2 draws new glyphs at 1320 by 732 for a 2560 by 1440 source. Use scale=1 for 660 by 366. The comparison is wider and adds one row per input. Its MP4 lasts eight seconds and its PNG uses the same source pixels.
- Both modes print “same flight, measured without recording” on the card. Supply a short disclosure with "note=your text" to change it. Existing output files are overwritten.

## What counts

The CSV columns are at,game,steps,pieces. The first two are real and level seconds. Whole-flight results use complete real-time intervals between rows whose level times lie within the selected bounds, including both endpoints. The first row sets the baseline. N rows give N−1 frames. Duration is the elapsed real time between the first and last rows. Average FPS is the frame count divided by this duration. For each low, take the slowest whole 1% or 0.1% of the intervals, rounded down with at least one, and divide 1000 by their mean in milliseconds.

Run `python tools/cards/test.py` after building to verify the encoded files and regenerate five PNGs in examples-out. All examples use synthetic timings. The C++ counter and panel tests check sampling, recording, abrupt termination and statistics offline.
