# GameSir G7 Pro extra inputs

Leave `[Input] GameSir=0` until the owner has verified the hardware path. Only `1` opts in, at startup. A switch briefly disconnects the controller. **Unplug and reconnect the cable or receiver to undo it.** Closing the program stops the session traffic but may leave the pad in Xbox One mode.

## Evidence

The owner's earlier measurements cover USB `3537:100A`, revision `0147`. Windows exposed XInput on `MI_00` and several HID collections. The vendor collection `FFF0:0040` advertised 64-byte reports with input IDs `10` and `12` and output ID `0F`. It stayed silent on its own and with `0F F2` twice per second. That rules out relying on that collection for live motion on this setup. Unbound never opens it.

The rest comes from the references below or from implementation choices. No switch, GIP traffic, physical axis signs or controller behaviour has been verified here.

| USB product under vendor 3537 | Treatment |
| --- | --- |
| `100A` | Only switch candidate. Require one physical USB parent with a location path and arrival time, plus exactly one matching XInput 1.4 slot from extended capabilities (ordinal 108). |
| `106B`, `1003`, `1004` | G7 InputBridge reports Xbox One GIP on the original receiver, a cable and a dock, respectively. For `1004` require the bus-reported name to contain G7 Pro because a T4 Kaleid shares the ID. |
| `109B/109C`, `10BA/10BB`, `10A7/10A8/10A9`, `105D/105E`, `106A`, `1022` | Deadband records additional editions and modes. Listed for identification only. Evidence of configuration support does not establish Windows GIP telemetry. |

G7 InputBridge sends the five ASCII pairs `ga me si ra pp` with a neutral packet between pairs, 20 ms per step. Its `g7_mode_piece` sets each GameInput motor strength to `byte / 255`. Unbound sets each XInput motor word to `byte << 8`. Both encode the same eight-byte output packet by protocol, `00 08 00 L R 00 00 00`. This has yet to be tried on the owner's pad. A neutral packet comes first, because the motors may be running. If the pad stays or the sequence is interrupted, Unbound tries up to ten times to send a neutral one, only while the original arrival and slot still match. The same physical USB location must return with a supported GIP ID within 15 seconds.

## Receiver and signals

The game continues to read normal controls through XInput. In GIP mode the Windows driver supplies the four-byte header. Send Command `0F` with `F2` to begin, then `F2 00` every 250 ms while wanted and in front. Accept only Command class 0, ID `10`, exactly 60 payload bytes starting with `E0`. G7 InputBridge observed about 62.5 Hz on the receiver. The cable may differ.

| Field | Full packet byte offsets | Callback payload offsets |
| --- | --- | --- |
| Gyro X, Y, Z | 17, 19, 21 | 13, 15, 17 |
| Acceleration X, Y, Z | 23, 25, 27 | 19, 21, 23 |
| L4, R4, Share | 57 (masks `08`, `10`, `02`) | 53 |
| L5, R5 | 58 (masks `01`, `02`) | 54 |

Offsets are decimal and zero-based. Read signed little-endian sensor words and the physical buttons before profile remapping. Bytes 59 and 60 hold analog triggers.

G7 InputBridge's `BridgeSettings` in `Models.cs` maps G7 axes to Triton as `(X, -Z, Y)`. SDL's Triton driver reads both sensors as `(X, Z, -Y)`, restoring the original G7 axes and signs. X points right (pitch), Y out of the face (yaw, gravity when flat) and Z toward the player (roll). Positive rotation is counter-clockwise viewed from the positive end of the axis.

G7 InputBridge aligns the gyro with the accelerometer by replacing Y and Z with `Y cos(a) + Z sin(a)` and `Z cos(a) - Y sin(a)` for `a = 8.1 degrees`. Its ST LSM6DS sensitivity is 70 millidegrees/second per count, or `1000 / 70` counts per degree/second. Acceleration uses 8192 counts per g. These values come from the reference measurements.

`MotionSink` feeds the `Gyro` of `pad_motion.h`, the same one the DualSense uses. Yaw follows the turn about gravity with a gain of 1.41, but never faster than the pad turns. Pitch is the pad's own X axis. A pad at rest teaches it the drift. Changes up to 0.1 degrees/second are followed every second. Anything larger needs four seconds without any movement of gravity, or ten about the vertical, where a perfectly even turn looks the same as drift. The packets carry no factory calibration, so the first rest may correct up to 3 degrees/second about the vertical after four seconds, against 0.35 on the DualSense. Another pad starts from zero. Consumers difference the cumulative Q16 degree counters in `pad_look.h`.

Windows SDK 10.0.26100.0 declares the first argument of `OnMessageReceived` as `UINT64 timestamp` in `windows.gaming.input.custom.idl`. Neither the declaration nor [Microsoft's method documentation](https://learn.microsoft.com/en-us/uwp/api/windows.gaming.input.custom.igipgamecontrollerinputsink.onmessagereceived?view=winrt-26100) specifies its unit. Use `Seconds()` (QueryPerformanceCounter) at callback receipt for both elapsed time and age. Callback scheduling can therefore affect timing. The first sample, non-increasing timestamps and gaps over 40 ms contribute no rotation. Readings expire after 150 ms.

## Integration and failure behaviour

- The optional Interface module follows XInput in `order.h`. When enabled, it offers `GameSir.Read` and `GameSir.Want` in Early. Resolve them at engine ready. With the option off both are absent. No hook, worker or Windows Gaming Input session starts.
- The game imports XInput output by ordinal 3. The guard chains the already installed local XInput hook through a checked import slot. During the sequence of about 0.2 seconds it drops the vibration the game sends to this one pad. Other pads keep theirs. Game reads never enter the guard. If the hook cannot be verified, automatic switching stays disabled.
- A single below-normal priority thread starts after engine ready and demand. It [registers for USB interface notifications](https://learn.microsoft.com/en-us/windows/win32/api/cfgmgr32/nf-cfgmgr32-cm_register_notification) before the first inventory. Each arrival or removal signals an event. Only the worker rescans and unregisters. With no pad it waits indefinitely. After a switch, unrelated wakes leave the original 15-second deadline intact.
- While streaming, the binding, `IsConnected` and removal callback track the pad. The worker checks foreground at heartbeat time. Demand changes, the game's active controller slot, Smooth's focus changes and game exit can wake it sooner. In the background it waits up to one second for focus to return. The active slot alone does not indicate focus.
- Nexus is checked once before a switch and once before starting a stream. Keep it closed throughout, as launching it mid-stream will go undetected until the next check. Registration failure, ambiguous devices, Nexus detection, an interrupted switch, a timeout or a Windows refusal stops the worker with a diagnostic.
- The SDK ABI headers and WRL suffice. Windows supplies the controlling `IGameController` via the additional `IGipAggregation::SetOuter` contract observed by G7 InputBridge. The WRL shell owns the inner sink, whose identity and reference count delegate to Windows. Registration is process-local and has no unregister operation. Callbacks only timestamp and copy matching reports into a bounded queue. The worker releases its binding and apartment on shutdown. No game-thread or loader-lock join is needed.

## First hardware check, only after the owner authorizes it

1. Leave the game option off. Close Mirror's Edge, GameSir Nexus including its tray icon, and other controller tools. Attach one powered G7 Pro. From the repository root run `tools\g7_test\build.bat` with Visual Studio 2022 C++ Build Tools installed. Start `build\obj_e2\g7_test.exe` in a foreground console.
2. Press **Enter** to list devices. Record the USB location, VID/PID, revision and XInput slot. For the original setup expect `3537:100A`. Cancel with **Esc** if anything is unexpected.
3. Only for the identified `100A`, press **S** once to approve the switch. Watch for a brief disconnect and a supported GIP ID on the same USB port. An already supported GIP device skips this step. On failure, record the message and replug. Do not loop the switch.
4. Press **Enter** to start telemetry. Record the rate. Press L4, R4, L5, R5 and Share individually and together. Check that triggers alone do not set any of these bits. With the face up, acceleration should be near (0, +1, 0) g. Turn left on a table for positive gyro Y, raise the far edge for positive X and raise the right grip for positive Z. Check the opposite turns too.
5. Lay the pad flat and still. Press **R**, leave it untouched for five seconds and record mean drift on all three axes plus acceleration magnitude and raw counts. Press **Enter** to stop. Replug the cable or receiver and verify ordinary input again.
6. Before enabling by default, check drift and slow turns, normal XInput and rumble, focus loss, demand changes, unplug/reconnect, Nexus detection and exit in the game. Compare input delay, average FPS, 1% low and frame time against the disabled option in the same fully loaded scene.

## Sources and licences

- [G7 InputBridge](https://github.com/Rayekkk/G7InputBridge), based on [G7 Bridge](https://github.com/link007113/G7Bridge), MIT. See `G7DeviceCatalog.cs`, `G7SessionSetup.cs`, `Protocol.cs`, `Models.cs`, `GyroCalibration.cs`, `ControllerService.cs`, `G7Input.cpp`, `GipDevices.h`, `GipAggregation.h`, `VendorRegistration.h`, `VendorProtocol.h` and `VendorGip.cpp`.
- [Deadband](https://github.com/broroeror/Deadband), MIT. The G7 Pro `protocol.py` lists USB editions, the shared dock ID and physical button captures. [MIT notices](../../LICENSES/G7InputBridge.txt) cover both projects and G7 Bridge.
- [SDL Steam Triton HID driver](https://github.com/libsdl-org/SDL/blob/main/src/joystick/hidapi/SDL_hidapi_steam_triton.c), [zlib](https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt). Axis mapping only. No SDL code included.
