# Sound and haptics for a wireless DualSense

Windows offers no audio device for a DualSense on Bluetooth. The pad takes its sound in HID output reports on the same connection as lights and triggers. No driver, pairing change or extra hardware is needed.

Confirmed with a DualSense on Windows 11 (firmware `0110002A`, update `0630`, 547-byte output reports): the hand test played a tone, a voice and left/right vibration clearly in all three layouts, with no failed, late or dropped report. The slowest write took 2.8 ms.

## Report `0x39`, 547 bytes, one every 21.333 ms

| Bytes | Content |
| --- | --- |
| 0 | `0x39` |
| 1 | Sequence 0 to 15 in the upper half, shared with state report `0x31` |
| 2 to 9 | `91 06 7E`, four buffer lengths of 48, a counter that grows by two. Bit 0 of `7E` would switch on the microphone. |
| 10 to 139 | `D2 40`, 64 left/right haptic samples, signed 8 bit, 3000 Hz |
| 140 to 541 | `D3 C8` for the speaker or `D6 C8` for headphones in the pad, then two Opus frames of 200 bytes |
| 543 to 546 | CRC-32 of `A2` and bytes 0 to 542, low byte first |

The part between sequence and CRC is a chain of blocks: number with bit 7 set, length, data. Bit 6 says that the block holds two slots. `0x36` (398 bytes) carries one slot every 10.667 ms with `92 40` and `93 C8`. `0x32` (142 bytes) has haptics only.

- **Opus**: CELT, full band, 48 kHz stereo, 10 ms, constant 200 bytes, header byte `F4`.
- **Pitch**: the pad plays the 480 samples of a frame in the 10.667 ms of its 32 haptic samples. The samples therefore have to be made at 45000 Hz, or everything sounds a semitone flat. A report every 20 ms would deliver more than the pad can play.
- **Volume and route** are not in this report. They stay in the state report `0x31` (`ApplySpeaker`), with the same bytes as by cable.
- **Rumble or haptics**: flag `0x02` of the state silences the haptic samples. Measured: with the flag set, no shake. The cable path sent it with its waves until this change, so those were probably silent too.

## Sources

Facts only, no code taken.

| Source | Licence | Used for |
| --- | --- | --- |
| [awalol/DS5Dongle](https://github.com/awalol/DS5Dongle) `src/audio.cpp`, `src/utils.h` | MIT, `audio.cpp` MPL-2.0 | Layouts of `0x39`, `0x36` and `0x32`, Opus settings, 512 to 480 samples, volume and preamp ranges |
| [Gcsman110/dualsense-bluetooth-audio](https://github.com/Gcsman110/dualsense-bluetooth-audio) | MIT | Blind listening tests on Windows: 21.333 ms, pitch, buffer length, late sends, volume in `0x31` |
| [dieldosh/ds5haptics](https://github.com/dieldosh/ds5haptics) `src/speaker_bt.h` | MPL-2.0 | `0x36` with an empty state block on Windows. After sound the pad ignores `0x32`. |
| [egormanga/SAxense](https://github.com/egormanga/SAxense) | MPL-2.0 | Independent finding of `0x32`, 3000 Hz, CRC start value |
| [SURTUR-00/DS-HapticLink](https://github.com/SURTUR-00/DS-HapticLink) | MIT | `0x39` on Windows. A radio capture showed that Windows sends a report's own length, not the padding. |
| [Kodzinho/DualSense-Bluetooth-Audio](https://github.com/Kodzinho/DualSense-Bluetooth-Audio) | MIT | `0x39` on Windows with speaker preamp 3 |
| [TxCsOffc/dualsense-mac-bluetooth](https://github.com/TxCsOffc/dualsense-mac-bluetooth) | MIT | 45 kHz measured on macOS |
| [SDL](https://github.com/libsdl-org/SDL) `SDL_hidapi_ps5.c` | zlib | Flag `0x02` disables audio haptics |

## Delay

Time from the command to the first shake at the pad's own motion sensor, three tries each, started from rest:

| Way | Delay | Buffer length in the report |
| --- | --- | --- |
| Rumble in `0x31` | 72, 74, 77 ms | |
| **A**, `0x39` | 61, 67, 62 ms | 48 |
| **C**, `0x36` | 60, 61, 60 ms | 48 |
| **B**, `0x36` with an empty state block | 200, 200, 201 ms | 255 |
| `0x32` | 198, 198, 197 ms | 255 |

The buffer length decides. Two values fit about 0.67 ms per unit on top of 29 ms, but nothing between them has been tried.

In the game a footstep usually meets a running stream and has to wait for the next report. The offline test measures from the event to the report: 12 ms on average and 24 ms at most for A, with or without a voice in the same stream. The same worker needs 1.3 ms on average and 3.4 ms at most for rumble. Added to the table, a footstep shakes after about 75 ms on average and 87 ms at worst, rumble after 76 and 78 ms. Waves are as fast as rumble on average, and up to 9 ms later at worst. These sums are not measured on the pad yet, the hand test does that on request. C would wait half as long, about 67 ms on average and 73 ms at worst, for twice as many reports and 46% more data.

## How Unbound sends it

`PadSound` ([pad_sound.h](../../src/input/pad_sound.h)) starts a thread with the first wave or the first sample of a radio voice. One stream carries both. The thread reads the voice at 45000 Hz, samples the waves at 3000 Hz, encodes, hands over the report and sleeps until the next is due. After 0.3 seconds of silence it ends. Encoding takes 48 µs per 10.7 ms of voice and 17 µs of silence.

A report is fixed once it is sent, and a footstep of 20 ms is shorter than one. `ReportWaves` therefore starts a new wave with the first sample of the next report. Without it part of the step would fall into the past.

`ControllerIo` stays the only owner of the handle, the sequence and the counter. Each turn of its thread writes the newest state and then one sound report. A report goes out at once. Up to three can wait behind a slow write, a fourth drops the oldest. Both threads get a high priority while sound plays, because a late report is an audible gap.

Five refused writes in a row pause the stream for three seconds, then six and so on. During a pause the pad rumbles as before.

The encoder is the CELT part of [libopus 1.6.1](https://opus-codec.org/release/stable/2026/01/14/libopus-1_6_1.html) in `third_party/opus`.

## Input gaps

The reader and writer use separate overlapped operations. The writer waits for completion or cancels after 40 ms and drains the operation before sending another report. Only one write can be outstanding. State updates replace one another. The three waiting sound reports above share the original haptic clock. A blocked stand-in write still allows the reader to publish new input. This does not measure contention in the Bluetooth driver or on the air.

An open handle has one second to produce its first valid report. After that, `GameInput` supplies neutral input for report ages over 250 ms and below 5000 ms. The polling thread keeps its previous takeover reference and touchpad click through the gap. A matching serial can move to the other transport. A device removal error, a closed handle, an unmatched replacement or five seconds of silence ends the connection. The radio still checks the actual input sample with `LatestInput(input, 50)`.

The reader records a gap at the next valid report or when the reader ends. The discovery worker writes the release log and combines all pads into one summary 60 seconds after the first gap in each group. An example from the stand-in tests follows.

```text
DualSense: input gap 300 ms handle=open radio=1 haptics=1 waiting=1 failed_before=0 failed_during=1
DualSense: input gaps in 60 s count=2 longest=1200 ms closed=1
```

Duration runs from the last valid input. An open handle means input resumed in the same session. A closed handle includes a timeout that led Unbound to close it. Radio and haptics indicate write attempts in the 100 ms before the last input, counting radio blocks, nonzero haptic samples or active rumble. Waiting counts queued sound reports and a pending state at that input, excluding the write in progress. Failures count state and sound reports since the handle opened up to that input and separately during the gap. The reader can leave eight diagnostics per pad for a busy discovery worker and skips further entries until it catches up.

## Loudness

The first version played the voice at 18% and was too quiet. Speaker volume `0x64` is already the most a PlayStation 5 uses according to DS5Dongle. `Radio` evens the voice out: 8 dB more for quiet words and a 3:1 ratio above a peak of 0.2. The preamp went from 2 to 3 of 7. Both apply by cable as well. The game's own volume still counts.

After two tests with the real pad over Bluetooth ("works but quiet", then 2.5 times as loud and turned up to 200 %) the level became 5 times that (+14 dB) at **Radio volume** 100 %; 20 % gives exactly the old level. Police calls went from 40 to 70 % of it. The loudest player's line measured in the wireless stream peaked at 0.295 before; now the limiter holds it at 0.89. Everything before the last stage may exceed full scale; the last stage is a peak limiter with 1.5 ms look-ahead at 0.89 of full scale (0.5 with headphones in the pad, which get a quarter of the level). The gain of each sample is the box average over the look-ahead of the running minimum of what each sample needs, so no sample can pass the ceiling and the gain never steps; it recovers within about 80 ms. The level is digital only. The preamp stays at 3: no source we have states what its steps do, so a louder preamp above 100 % is not proven to stay clean.

## Hand test

`tools\pad_test\build.bat` builds `pad_test_wireless.exe`. It asks for the right loudness out of three levels and for the strength of the game's effects. On request it measures the delays, also inside a running stream and with a shorter buffer, and compares the layouts. Answers, firmware version and write statistics go to `pad_test_wireless.txt` beside it. `--dry <file>` runs it against a stand-in and stores every report.

To use another layout, change the default in `PadSound::Play`.

A stutter in every layout points to the radio. Wi-Fi and Bluetooth on one chip share the antenna. One of the projects above measured writes blocked for 1.4 seconds until Wi-Fi power saving was reduced.
