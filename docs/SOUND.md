# 3D sound

Choose **Options → UNBOUND → Sound → 3D sound** and restart after changing it. On is the default. Enable Dolby Atmos, DTS or Windows Sonic in Windows yourself if you want that provider. Unbound never changes the device or Windows settings. The game requests a 7.1.4 speaker bed from Windows when the endpoint advertises spatial objects. Windows handles the final output, including Atmos for Headphones or Home Theater. This does not encode an Atmos bitstream or send individual game objects.

Without spatial sound, the headphone or headset form factor selects HRTF. Other outputs use the Windows mix layout. A device that reports itself as speakers can get a speaker mix even when headphones are plugged in. The game’s driver choice applies to Original. Master, music and dialogue keep working in both modes. The separate experimental **Sound updates** option can still limit listener updates. Leave it off for camera updates every picture.

Look for `Sound: OpenAL Soft` in `unbound.log`, then the layout, sample rate, EFX sends and reported mixer latency. For example, `Windows spatial 7.1.4 requested` records the request. `headphones HRTF` and `5.1` report the actual output modes. OpenAL Soft does not expose the Windows provider name or distinguish a 7.1.4 bed from other extended layouts through its output-mode query. Device changes use OpenAL Soft’s reopen extension on a worker. A lost output can interrupt playback while Windows picks a replacement. After about two seconds with no output device, Unbound allows OpenAL Soft to stop playing sources so dialogue and scripted events do not stall, retries once a second, and restores the disconnect hold after a successful reopen.

A non-empty `ALSOFT_CONF`, or an `alsoft.ini` in roaming AppData or beside the game, takes priority. The library reads it normally. Unbound never writes to it. An empty `ALSOFT_CONF` is ignored, and `unbound\sound.conf` is used during initialization even for unusual speaker channel counts. A missing library, unusable device or insufficient EFX sends selects the original path and logs the fallback. A second audio device started while the first is still active uses the game's original loader without disturbing the active OpenAL Soft instance. On raises the stock voice budget from 32 to 64 and positions stereo sounds that the game places in the world. Other channel budgets and unplaced stereo music keep their existing behavior. The supplied configuration enables the output limiter even on float devices. With the Sound part omitted or Original selected no sound hook is installed.

## How the game uses OpenAL

The Steam 1.0.1.0 executable has no OpenAL import. At 0x10D95B5 it loads OpenAL32.dll at runtime and at 0x10D95D0 resolves a table of functions. The shipped OpenAL32.dll (6.14.0357.22) routes to drivers including Creative’s wrap_oal.dll (2.2.0.5). The PC audio menu stores Generic Hardware (game default) or Generic Software for the next start. These are OpenAL driver names. The profile sliders set Master, Music and VO in tenths. SFX sits under Master. Time trials mute VO.

The device asks for six output channels where the driver knows ALC_OUTPUT_CHANNELS, 44,100 Hz, five auxiliary sends and four stereo sources. These requests do not guarantee the actual mix format. The game uses 16-bit PCM buffers (mono, stereo and optional 4, 6, 7 or 8 channels), at the wave’s own rate. It asks for MaxChannels (normally 32) up to a hard ceiling of 64 and stops on allocation failure.

At 0x10DB0E0 each wave selects listener-relative or world coordinates. A stereo wave can carry the same placement flag as a mono one. UE supplies gain, pitch, position and velocity. It scales positions by 0.0127 and swaps Y and Z. Distance attenuation is in the game (AL_NONE). Source velocity reaches OpenAL, listener velocity is zero, and the device leaves Doppler at its default. At 0x10DBE50 the effects manager resolves extensions again. It probes EAX 4 and EAX-RAM but uses EFX reverb, equalizer and low-pass filters. The sends at 0x10DBE05 and 0x10DBE29 feed slots 0 and 1. Reverb parameters are updated at 0x10DB960. A fade can send values over 1 to the reverb slot. Unbound limits its gain to the EFX range from 0 to 1 so OpenAL Soft accepts each update. For the equalizer, the second mid-band center is limited to the EFX range of 1 to 8 kHz. The same parameter number means reflections gain on a reverb, so Unbound checks the effect type first.

Viewport Draw (0xB421C0) sets the listener from the view through 0xB687F0. Engine tick (0xECD580) calls the audio update outside the world step. The OpenAL update at 0x10D6F30 submits position, orientation and velocity. Engine62 changes the camera around Draw and limits only the world step, so the listener already follows the picture.

With **3D sound** active on OpenAL Soft (`AL_SOFTX_map_buffer`) and **Controller → Radio on controller** on, non-looping voices whose `AudioComponent.SoundCue` (+0x58) has `SoundCue.SoundGroup` (+0x3C, FName) equal to `DialogueRadio` are also copied to the [DualSense speaker](CONTROLLER.md), as are the police radio cues of `DialogueAI` (names starting with `A_VO_AI_Radio`), more quietly and only while no call for Faith plays. Static 16-bit mono and stereo buffers use `alBufferStorageSOFT` with read access so a whole voice can be mapped and copied when it starts, a voice uploaded during its own start is copied from the upload, while streaming radio voices append decoded blocks as they queue. Playback progress and volume follow the OpenAL source after each game step. In **Both** the main mix stays untouched.

With **Controller only** the main copy of a captured line is silent while the pad plays it. The module sets `AL_MAX_GAIN` (`0x100E`) of that one source to 0 and later back to 1; `AL_GAIN` keeps the game's value, so the copy still follows the game's loudness and no game function is hooked for it. In OpenAL Soft 1.25.2 `alu.cpp` clamps the source gain to `[min(AL_MIN_GAIN, AL_MAX_GAIN), AL_MAX_GAIN]` before the direct path and before every auxiliary (reverb) send, in `CalcNonAttnVoiceParams` (unplaced sources, also stereo beds) and in `CalcAttnVoiceParams` (placed mono or stereo sources). `source.cpp` accepts any finite value ≥ 0, and a gain change fades over one mixing update instead of jumping. The game itself never sets either limit, so 1 is its own value. The decision falls inside the source's start, after the first 60 ms have reached the pad and before the game plays the source. The limit returns to 1 when the pad refuses a block, `Controller.RadioRoute` stops answering 2 (setting changed, pad gone or silent for 50 ms, another device leading, game in the background), the source stops or returns to its initial state, another sound starts on that source, a new radio line cancels the old one, or the device shuts down. The sound module checks every 5 ms while a line plays. A line that fell back to the main mix stays there until it ends. Without `alSourcef`, the route service or the radio capture, nothing is ever muted.

## Measurements

Three alternating pairs of uncapped Escape ChaseFlyby runs at 2560 × 1440, level seconds 12–22, after all 20 parts were ready. The game stayed in front from readiness through the end of each sample. CPU seconds include the entire game process across cores.

| Output | Mean FPS | 1% low | Mean frame | CPU seconds per second |
|---|---:|---:|---:|---:|
| Original | 871.47 | 569.08 | 1.1476 ms | 4.307 |
| Windows spatial | 870.78 | 571.29 | 1.1484 ms | 4.333 |

Separate runs counted source allocations over the same ten seconds. Original started 430 voices and stole 201 active voices at a peak of 32. On started 310 and stole 1 at a peak of 64. Both had zero failed starts. Starts include restarts after eviction. The counts cannot identify every audible cue.

OpenAL Soft confirmed a 7.1.4 stream at 48 kHz with four EFX sends through Windows. The Steam streaming output reported 10 ms mixer latency before limiting and 11 ms on a silent open with the final configuration. The Edge loaded, paused, resumed and restarted after death. OpenAL Soft also reopened the same output in a silent test and kept a live source. Both a missing DLL and a failed device open selected the original driver.

The Creative driver cannot write an OpenAL Soft wave file. For a file comparison we ran the same flyby at 62 Hz through the wave backend. The reference used stereo, 44.1 kHz, 32 voices and original stereo placement. The other mixes used 48 kHz and 64 voices. These are per-sample RMS levels in float files before limiting. Channel counts differ, so the levels do not predict perceived loudness.

| Mix | RMS (dBFS) | Absolute peak | Samples above full scale |
|---|---:|---:|---:|
| Stereo reference | −12.91 | 1.811 | 896 |
| Headphone HRTF | −17.18 | 1.027 | 2 |
| 7.1.4 | −21.22 | 0.911 | 0 |

No 100 ms block was silent. All four height channels carried signal. A separate six-burst test confirmed left/right, front/rear and overhead routing, distinct HRTF spectra and a reverb tail. The output limiter and equalizer correction were added after these game runs. An offline EFX test read back the corrected frequencies and verified that reverb reflections gain stayed unchanged. Offline tests with 63 simultaneous sources peaked at 1.0 for all three layouts. Offline loopback reproduced the captured stereo and headphone samples exactly with limiting off. Turning it on reduced the peaks to 1.0, with zero samples over full scale and respective RMS levels of −14.28 and −17.21 dBFS. The wave backend reported 21 ms instead of 20 ms.

No physical unplug, provider switch, Bluetooth delay or listening test on Atmos hardware was performed. Minimizing and restoring the game worked, but the lab did not confirm sustained loss of focus.

## Building and testing

Build the [corrected Win32 library](../tools/openal/) before building Setup or the manual release. Packaging checks the build and includes its notices and correction. See [credits and source](../CREDITS.md). Never put the replacement DLL directly in Binaries.

Run `test.bat`, then `python tests/sound_wave.py` with the same build. The second test plays identical noise bursts through the wave writer only, including a reverb send. It checks direction, clipping, missing starts and the reverb tail with stereo, HRTF and a 12-channel bed. A separate burst plays 63 sources together to test the limiter.
