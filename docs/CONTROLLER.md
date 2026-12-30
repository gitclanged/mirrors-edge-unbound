# Controller support

Connect a DualSense or DualSense Edge by USB or Bluetooth and use a stick or button. Unbound reads every visible DualSense directly, up to 16, beside the four Xbox controllers Windows allows. Use as many as you like: the one you touched last plays, and the prompts, vibration, lights, touchpad and radio voices follow it when **Button prompts** follows the last device. A pad connected by cable and Bluetooth at once counts as one. PlayStation prompts draw the DualSense Create sign for Back and Options for Start. Create skips a cutscene. While a chapter movie plays, Create, Options, Cross or Circle skip it once the next chapter is loaded. The existing [stick settings](STICKS.md) apply. No additional controller software is required.

**Press and hold the left half of the touchpad for half a second** to return to the last checkpoint in story mode. Press the right half for reaction time. Swiping does nothing. These actions use Quick Keys and the game's usual permissions. Releasing, changing fingers or crossing the middle cancels a hold. You can turn these gestures off under **Options → UNBOUND → Controller → Touchpad** (`[Input] Touchpad=0`).

## What you should feel

* **Full** adds soft footsteps, impacts scaled by fall height, rolls, slides, ledge grabs, climbing, zip lines and hits. Wall runs favour the side of the wall. The right trigger clicks and kicks when firing a gun. Movement and empty hands leave the triggers free. The light bar is red and dims as health falls.
* **Rumble only** keeps the game's vibration. **Off** keeps the controls and touchpad working.
* By cable, Full looks for the four-channel playback endpoint in the same Windows device container as the HID pad. Shared-mode audio carries the vibration on channels 3 and 4. If that fails, the pad uses rumble instead. Nothing changes the default playback device.
* Bluetooth carries the same vibration waves and the speaker in [HID reports](dev/WIRELESS_PAD.md), because Windows shows no sound device there. If the pad refuses them, it uses rumble instead.
* Xbox uses the usual XInput controls. Full also tries trigger vibration when there is one identifiable Microsoft pad and Windows.Gaming.Input exposes a single gamepad. If it cannot identify a pad, XInput keeps handling vibration.

## Limits and diagnosis

If a DualSense stops answering for more than 250 ms, Unbound releases the buttons and triggers, centres both sticks and cancels any touchpad hold. The pad keeps its place and prompts. When reports resume, a held control can still be down. Using a second pad during the gap gives it control as usual. A device removal or five seconds without a valid report triggers the usual disconnect behaviour. With **Controller only**, radio voices return to the main mix after about 50 ms without a report.

A hidden or exclusively held DualSense stays on the existing XInput path. A valid HID stream takes priority over likely Steam or ViGEm copies. Some devices are indistinguishable from a mirror, including a wired Xbox 360 controller with the same vendor and product IDs. Other identifiable physical pads and analog keyboards still compete by last use. The log records when the direct slot connects or disconnects.

The input reader publishes only the newest valid report. The game samples it during its own controller poll. Output runs separately, retries the newest state after a busy write and parks the triggers when play stops. After device loss the worker makes three attempts a second apart, then waits for a device notification. When Windows reports a device arrival or removal, the worker asks the empty XInput slots at once and every 25 ms for the next 3 s, then about every 3 s in case a receiver takes a pad without announcing it (`src/input/xinput.cpp`, tested offline in `tests/xinput_test.cpp`). Forced process termination or loss of the physical connection can prevent the last packet reaching the pad.

The game's original force-feedback calls remain intact. Script events add the immediate effects. Nearby train, helicopter and glass effects depend on matching already-playing spatial sound cue names, so some scenes may have none. Quick Keys supplies the gameplay, menu and focus checks. The controller module and Quick Keys belong to the interface part.

## Radio voices on the speaker

**Controller → Radio on controller** (`[Input] ControllerSpeaker`) plays radio dialogue on the DualSense while [3D sound](SOUND.md) is active, whatever **Controller feel** is set to, also during cutscenes. **Both** (`1`, the default and the meaning of `1` in older files) adds the copy and leaves the main sound as it is. **Controller only** (`2`) mutes a line in the main sound, but only while the pad really plays it: with no DualSense, an Xbox pad in use, the speaker off, another program in front, a police call that waits for Faith's line, or a refused block, the voice stays in the main sound. If the pad is unplugged or stops answering during a line, the line returns to the main sound within about 0.1 s and stays there until it ends. **Off** (`0`) plays nothing on the pad. Police radio is included at 70 % of the level and never interrupts a call for Faith. It works by cable on USB channels 1 and 2 and over Bluetooth in [HID reports](dev/WIRELESS_PAD.md). Both rows appear in the menu only when a DualSense and the sound module's radio capture are available.

**Controller → Radio volume** (`[Input] ControllerVolume`, default `100`) sets the loudness on the pad: 25, 50, 75, 100, 125, 150 or 200 %. A value from 0 to 200 can be typed into the file; 0 acts like Off. The row does nothing while Radio on controller is Off.

The sound module identifies non-looping waves whose `AudioComponent.SoundCue` (`+0x58`) has `SoundCue.SoundGroup` (`+0x3C`) equal to `DialogueRadio`, or to `DialogueAI` with a cue name that starts with `A_VO_AI_Radio`, and streams signed 16-bit mono or stereo blocks at playback speed through `Controller.Radio` with the OpenAL source's current gain. The first 60 ms go to the pad inside the source's start, before the game plays it. With Controller only, the pad's answer to that block and `Controller.RadioRoute` decide whether `AL_MAX_GAIN` of that one source goes to 0; it returns to 1 when the pad refuses a block, the route changes, the source stops, another sound starts on it, or the sound device shuts down ([SOUND.md](SOUND.md)). The output worker evens out loud and quiet words (up to 8 dB more for quiet words, 3:1 above a peak of 0.2), multiplies by 5 × the volume, and ends with a peak limiter with 1.5 ms look-ahead at 0.89 of full scale. Changes of the volume or the headphones glide over about 20 ms. It resamples the copy for USB or Bluetooth and switches the DualSense speaker on (`audioFlags` path `0x30`, `speakerVolume` `0x64`, `audioControl2` amplifier gain `3`). When a headset is plugged into the pad, it leaves the output path at `0` (headphone socket), sets `headphoneVolume` to `0x50`, plays the copy at a quarter of the level and limits it at 0.5 of full scale. Stopping sends path `0` once. No music or other voices belong in this stream.

## Verification

The offline tests use invented HID reports and synthetic audio. They cover touch timing from 30 through 2000 FPS, stream loss, busy writes, delayed feature reads, USB channel order and a delayed XInput mirror.

In a test build only, set `[Harness] ControllerProbe` to `1` for synthetic XInput, `2` for USB or `3` for Bluetooth. After the level is ready, signal the event `unbound_pad_<process ID>`. The same stand-in moves forward and presses L1. It changes an otherwise idle stick axis inside the dead zone every 17 ms. The log records the age of changes at the game poll, the pawn position and the actual landing packets. USB uses the rumble fallback in this test because there is no corresponding sound endpoint. With `ControllerProbe=3`, `Harness.Play` scripts can also drive the synthetic pad directly using `pad <stick x> <stick y> <L2> <R2> [buttons]`. With `tap` at the end the pad presses the buttons every two seconds by itself, also during a loading movie.

In the game the first radio call of The Edge reached the Bluetooth report with a valid route (`radio 1: HID 39 … error=0`), Create skipped the cutscene at the end of Flight, and a tap on Create ended the movie before Jacknife about 2 s after the change of chapter. Without a press it was still running after 50 s.

Three alternating 10-second samples per path in the same fully loaded Edge time trial at 2560×1440, DXVK, SDR, uncapped, Every frame. Each column gives the median of the three runs.

| Stand-in | Average FPS | 1% low FPS | Median frame | Poll + feedback update | Mean report age at poll |
| --- | ---: | ---: | ---: | ---: | ---: |
| XInput | 931.9 | 672.8 | 1.064 ms | 0.200 µs | 0.542 ms |
| Direct USB | 930.9 | 674.4 | 1.065 ms | 0.620 µs | 0.525 ms |

The direct slot moved Faith forward and jumped. Landing produced a 48-byte USB report (`02`) with decaying vibration and both triggers released. The Bluetooth stand-in at 144 FPS with Original timing and HDR produced a 78-byte `31` with a valid CRC. Poll and update timings cover the two per-frame callbacks. They exclude sporadic script hooks and background device I/O. At a 30 FPS cap the combined callbacks averaged 4.26 µs, above the 2 µs target. Input polling itself took 0.22 µs.

Across all uncapped changes, mean sample age was 0.544 ms for XInput and 0.526 ms for direct USB. Both paths differed from the latest tag just once in over 32,000 polls each. The producer can change the tag during the poll. These synthetic runs do not establish equal or lower physical controller latency.

A real pad is needed to judge trigger resistance, direction, intensity, speaker routing, Bluetooth reliability and the Xbox adapter. Test with the game in front, then pause, change focus and unplug. Check that vibration stops and triggers release.
