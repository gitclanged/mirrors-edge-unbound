# Camera motion

`[Rate] CameraMotion=100` is the original motion. Choose 75%, 50%, 25% or 0% to reduce animated bob, tilt and shake. Original 62 always uses the game’s rotation. Changes can affect aim.

The checked call at `0x11A89F6` inside the native GetCameraAnimation binding calls `0x12B5690`. It returns the rotation from the animated skeleton. The two first-person camera noise controls driven by scripted shake are part of that skeleton. PlayerController.ViewShake is empty in this release. We scale the signed, wrapped angle on each axis before CalcCamera combines it with the player's view and handles collision. Eye position has no filter. The game still owns aim, the camera cache, the reticle and the weapon pose.

Ordinary airtime uses the selected strength throughout take-off and landing. The current move and any animation override protect uncontrolled falls, stumbles, skill rolls, forced half turns and scripted playback. At 100% the original call is restored. `tests/camera_motion_test.cpp` checks every strength, wraparound, those exemptions, the Original 62 bypass and restoration of the call against the game file.

At 2.153 s in the 144 Hz Edge trial, the dark rail above the stairs moved by seven pixels on the left at 0%. The reticle stayed centred and recorded position, velocity and controller rotation matched at 100% and 0%. The 12-frame bursts showed no abrupt change in the mean difference from neighbouring frames. This run did not isolate scripted shake, roll or fall animations, weapon alignment or shot impacts. Only shake that reaches the animation rotation is reduced.

At 144 Hz on the Edge rooftop with camera motion at 0%, the first jump
(move 11) kept the same rotation on take-off and landing. Stepping off the
rail into ordinary falling (move 2) changed pitch by −2.615°, yaw by +0.027°
and roll by +0.275° in a single frame before the fix. Landing changed pitch
by −0.236°. The same transitions now measure 0° on all axes. The two runs
recorded 375 camera and movement samples each.
