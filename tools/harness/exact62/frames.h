#pragma once
// tools/harness/exact62/frames.cpp. Game thread only. All do nothing without UNBOUND_Harness_Frames.
namespace frames {
void Arm(bool candidate);           // from here on every engine tick waits until its picture is presented
void Stepped(int step, bool last);  // after each recorded step, before the picture that shows it is drawn
void Post();                        // after every engine tick
}
