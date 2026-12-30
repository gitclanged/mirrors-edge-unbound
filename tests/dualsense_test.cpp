// link: user32.lib
// Unit tests for DualSense pure protocol builders, IEEE CRC-32, adaptive trigger clamping,
// USB/Bluetooth input report decoding, zero-DC haptics generator, and unplug/goodbye lifecycle.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
static std::atomic<DWORD> reportTime;
static DWORD ReportTime() { const DWORD t = reportTime; return t ? t : GetTickCount(); }
#define GetTickCount() ReportTime()
#include "../src/input/dualsense_io.h"
#undef GetTickCount
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace ub::dualsense;

static int g_fails = 0;
#define CHECK(x) do { if (!(x)) { ++g_fails; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static void TestCrc32() {
    const char* vec = "123456789";
    const uint32_t crc = Crc32(reinterpret_cast<const uint8_t*>(vec), 9);
    CHECK(crc == 0xCBF43926u);

    // Seeded CRC must match prepending the seed byte directly.
    const uint8_t full[5] = { 0xA2, 0x31, 0x50, 0x10, 0xAA };
    CHECK(Crc32WithSeed(0xA2, full + 1, 4) == Crc32(full, 5));
}

static void TestTriggersAndLimits() {
    const TriggerEffect off = TriggerOff();
    CHECK(off.bytes[0] == 0x05);
    for (int i = 1; i < 11; ++i) CHECK(off.bytes[i] == 0);

    // Strength <= 0 or inverted range produces Off (0x05).
    CHECK(TriggerConstant(2, 0) == off);
    CHECK(TriggerConstant(2, -4) == off);
    CHECK(TriggerSection(6, 3, 5) == off);
    CHECK(TriggerWeapon(3, 6, 0) == off);
    CHECK(TriggerVibration(1, 5, 4, 0) == off);
    CHECK(TriggerVibration(1, 5, 0, 60) == off);

    // Constant resistance from zone 0 with over-limit strength 999 clamps to documented max (8 -> 3-bit 7 across zones 0..9).
    const TriggerEffect cMax = TriggerConstant(-5, 999);
    CHECK(cMax.bytes[0] == 0x21);
    CHECK(cMax.bytes[1] == 0xFF); // zones 0..7
    CHECK(cMax.bytes[2] == 0x03); // zones 8..9
    // 10 zones * 3 bits of 0b111 = 30 ones = 0x3FFFFFFFu
    CHECK(ReadLe32(cMax.bytes.data() + 3) == 0x3FFFFFFFu);
    for (int i = 7; i < 11; ++i) CHECK(cMax.bytes[i] == 0);
    // Clamped result equals exact max documented strength 8.
    CHECK(cMax == TriggerConstant(0, 8));

    // Section resistance zones 2..4 with strength 5 (encoded force = 4 = 0b100).
    const TriggerEffect sec = TriggerSection(2, 4, 5);
    CHECK(sec.bytes[0] == 0x21);
    const uint16_t secZones = static_cast<uint16_t>(sec.bytes[1] | (sec.bytes[2] << 8));
    CHECK(secZones == ((1u << 2) | (1u << 3) | (1u << 4)));
    const uint32_t secForces = ReadLe32(sec.bytes.data() + 3);
    CHECK(secForces == ((4u << 6) | (4u << 9) | (4u << 12)));

    // Weapon click clamps start to 2..7, end to (start+1)..8, strength to 1..8 (encoded 0..7).
    const TriggerEffect wClamp = TriggerWeapon(0, 99, 50);
    CHECK(wClamp.bytes[0] == 0x25);
    const uint16_t wMask = static_cast<uint16_t>(wClamp.bytes[1] | (wClamp.bytes[2] << 8));
    CHECK(wMask == ((1u << 2) | (1u << 8)));
    CHECK(wClamp.bytes[3] == 7);
    for (int i = 4; i < 11; ++i) CHECK(wClamp.bytes[i] == 0);

    const TriggerEffect wTight = TriggerWeapon(9, 1, 1); // start->7, end->8, strength 1->0
    CHECK(wTight.bytes[0] == 0x25);
    CHECK(static_cast<uint16_t>(wTight.bytes[1] | (wTight.bytes[2] << 8)) == ((1u << 7) | (1u << 8)));
    CHECK(wTight.bytes[3] == 0);

    // Vibration clamps strength to 1..8 and frequency to 1..255 Hz at byte 9.
    const TriggerEffect vib = TriggerVibration(3, 5, 99, 500);
    CHECK(vib.bytes[0] == 0x26);
    CHECK(static_cast<uint16_t>(vib.bytes[1] | (vib.bytes[2] << 8)) == ((1u << 3) | (1u << 4) | (1u << 5)));
    CHECK(ReadLe32(vib.bytes.data() + 3) == ((7u << 9) | (7u << 12) | (7u << 15)));
    CHECK(vib.bytes[7] == 0 && vib.bytes[8] == 0);
    CHECK(vib.bytes[9] == 255);
    CHECK(vib.bytes[10] == 0);
}

static void TestOutputPacketsByteByByte() {
    OutputState s{};
    s.flags0 = kFlag0CompatRumble | kFlag0HapticsSelect | kFlag0RightTrigger | kFlag0LeftTrigger |
               kFlag0SpeakerVol | kFlag0AudioControl;
    s.flags1 = kFlag1MuteLight | kFlag1LightBar | kFlag1PlayerLights;
    s.motorRight = 0x2A;
    s.motorLeft = 0xC3;
    s.headphoneVolume = 0x11;
    s.speakerVolume = 0x22;
    s.micVolume = 0x33;
    s.audioFlags = 0x44;
    s.muteLight = 0x01;
    s.powerSave = 0x08;
    s.rightTrigger = TriggerWeapon(3, 6, 8);
    s.leftTrigger = TriggerConstant(1, 4);
    s.hostTime = 0x89ABCDEFu;
    s.motorPower = 0x12;
    s.audioControl2 = 0x34;
    s.flags2 = kFlag2LightBarSetup | kFlag2CompatRumbleNew;
    s.lightBarSetup = 0x02;
    s.brightness = 0x01;
    s.playerLights = 0x04;
    s.red = 0xFE;
    s.green = 0x10;
    s.blue = 0x55;

    // USB report 0x02 (48 bytes exact, and 64-byte padded OutputReportByteLength).
    uint8_t usb[64]{};
    std::memset(usb, 0xCC, sizeof(usb));
    CHECK(BuildUsbOutput(s, usb, 47) == 0); // buffer too small rejected
    CHECK(BuildUsbOutput(s, usb, sizeof(usb), 64) == 64);
    CHECK(usb[0] == 0x02);
    const uint8_t* uc = usb + 1;
    CHECK(uc[0] == s.flags0);
    CHECK(uc[1] == s.flags1);
    CHECK(uc[2] == 0x2A && uc[3] == 0xC3);
    CHECK(uc[4] == 0x11 && uc[5] == 0x22 && uc[6] == 0x33 && uc[7] == 0x44);
    CHECK(uc[8] == 0x01 && uc[9] == 0x08);
    CHECK(std::memcmp(uc + 10, s.rightTrigger.bytes.data(), 11) == 0);
    CHECK(std::memcmp(uc + 21, s.leftTrigger.bytes.data(), 11) == 0);
    CHECK(uc[32] == 0xEF && uc[33] == 0xCD && uc[34] == 0xAB && uc[35] == 0x89);
    CHECK(uc[36] == 0x12 && uc[37] == 0x34 && uc[38] == s.flags2);
    CHECK(uc[39] == 0x00 && uc[40] == 0x00);
    CHECK(uc[41] == 0x02 && uc[42] == 0x01 && uc[43] == 0x04);
    CHECK(uc[44] == 0xFE && uc[45] == 0x10 && uc[46] == 0x55);
    for (size_t i = 48; i < 64; ++i) CHECK(usb[i] == 0);

    // Bluetooth report 0x31 (78 protocol bytes inside 547-byte Windows HID OutputReportByteLength buffer).
    std::vector<uint8_t> bt(547, 0xEE);
    CHECK(BuildBtOutput(s, 0x0B, bt.data(), 77) == 0);
    CHECK(BuildBtOutput(s, 0x1B, bt.data(), bt.size(), 547) == 547);
    CHECK(bt[0] == 0x31);
    CHECK(bt[1] == 0xB0); // low nibble of seq (0x0B) in high 4 bits
    CHECK(bt[2] == 0x10); // tag 0x10
    CHECK(std::memcmp(bt.data() + 3, uc, 47) == 0); // exact same 47-byte common state
    for (size_t i = 50; i < 74; ++i) CHECK(bt[i] == 0);
    uint8_t crcCheck[75]{};
    crcCheck[0] = 0xA2;
    std::memcpy(crcCheck + 1, bt.data(), 74);
    CHECK(ReadLe32(bt.data() + 74) == Crc32(crcCheck, 75));
    for (size_t i = 78; i < 547; ++i) CHECK(bt[i] == 0);

    // Speaker routing bytes on the wire: on, headset, off, and Bluetooth.
    {
        OutputState spkOn = MakeGoodbyeState();
        spkOn.flags0 |= kFlag0SpeakerVol | kFlag0AudioControl;
        spkOn.flags1 |= kFlag1AudioControl2;
        spkOn.speakerVolume = 0x64;
        spkOn.audioFlags = 0x30;
        spkOn.audioControl2 = 0x02;
        uint8_t wireOn[48]{};
        CHECK(BuildUsbOutput(spkOn, wireOn, sizeof(wireOn)) == 48);
        CHECK(wireOn[0] == 0x02);
        CHECK((wireOn[1 + kOffFlags0] & (0x20 | 0x80)) == (0x20 | 0x80));
        CHECK((wireOn[1 + kOffFlags1] & 0x80) == 0x80);
        CHECK(wireOn[1 + kOffSpeakerVolume] == 0x64);
        CHECK(wireOn[1 + kOffAudioFlags] == 0x30);
        CHECK((wireOn[1 + kOffAudioControl2] & 0x07) == 0x02);

        OutputState hpOn = MakeGoodbyeState();
        hpOn.flags0 |= kFlag0HeadphoneVol | kFlag0AudioControl;
        hpOn.headphoneVolume = 0x50;
        hpOn.audioFlags = 0x00;
        uint8_t wireHp[48]{};
        CHECK(BuildUsbOutput(hpOn, wireHp, sizeof(wireHp)) == 48);
        CHECK((wireHp[1 + kOffFlags0] & (0x10 | 0x80)) == (0x10 | 0x80));
        CHECK((wireHp[1 + kOffFlags0] & 0x20) == 0);
        CHECK(wireHp[1 + kOffHeadphoneVolume] == 0x50);
        CHECK(wireHp[1 + kOffAudioFlags] == 0x00);

        OutputState spkOff = MakeGoodbyeState();
        spkOff.flags0 |= kFlag0AudioControl;
        spkOff.audioFlags = 0x00;
        uint8_t wireOff[48]{};
        CHECK(BuildUsbOutput(spkOff, wireOff, sizeof(wireOff)) == 48);
        CHECK((wireOff[1 + kOffFlags0] & 0x80) == 0x80);
        CHECK((wireOff[1 + kOffFlags0] & (0x10 | 0x20)) == 0);
        CHECK(wireOff[1 + kOffAudioFlags] == 0x00);

        OutputState btPlain = MakeGoodbyeState();
        uint8_t wireBt[78]{};
        CHECK(BuildBtOutput(btPlain, 4, wireBt, sizeof(wireBt)) == 78);
        CHECK(wireBt[0] == 0x31);
        CHECK((wireBt[3 + kOffFlags0] & (0x10 | 0x20 | 0x80)) == 0);
        CHECK((wireBt[3 + kOffFlags1] & 0x80) == 0);
        CHECK(wireBt[3 + kOffAudioFlags] == 0x00);
        CHECK(ReadLe32(wireBt + 74) == Crc32WithSeed(0xA2, wireBt, 74));
    }
}

static void FillCommonInput(uint8_t c[63]) {
    std::memset(c, 0, 63);
    c[0] = 10; c[1] = 20; c[2] = 240; c[3] = 250; c[4] = 80; c[5] = 200;
    c[6] = 77;
    c[7] = 0x18;
    c[8] = 0x03;
    c[9] = 0x02 | 0x04; // touchpad click + mute pressed, PS released
    // Touch 0: active, id = 5, x = 1919 (0x77F), y = 1079 (0x437)
    c[32] = 0x05;
    c[33] = 0x7F;
    c[34] = static_cast<uint8_t>(0x07 | ((0x437 & 0x0F) << 4)); // 0x77
    c[35] = static_cast<uint8_t>(0x437 >> 4);                    // 0x43
    // Touch 1: inactive (bit 7 set), id = 9, oversize raw coords (4095, 4095) clamped to (1919, 1079)
    c[36] = 0x80 | 0x09;
    c[37] = 0xFF; c[38] = 0xFF; c[39] = 0xFF;
    // Battery: level 7 (75%), charging (1)
    c[52] = (0x01 << 4) | 0x07;
    c[53] = 0xFE; // bit 0 clear -> no headphones
}

static void TestInputDecoder() {
    uint8_t usb[64]{};
    usb[0] = 0x01;
    FillCommonInput(usb + 1);

    InputReport r{};
    CHECK(DecodeInput(usb, sizeof(usb), false, r));
    CHECK(!r.bluetooth);
    CHECK(r.lx == 10 && r.ly == 20 && r.rx == 240 && r.ry == 250 && r.l2 == 80 && r.r2 == 200);
    CHECK(r.counter == 77);
    CHECK(!r.psButton && r.touchpadClick && r.muteButton);
    CHECK(r.touch[0].active && r.touch[0].id == 5 && r.touch[0].x == 1919 && r.touch[0].y == 1079);
    CHECK(!r.touch[1].active && r.touch[1].id == 9 && r.touch[1].x == 1919 && r.touch[1].y == 1079);
    CHECK(r.battery.level == 7 && r.battery.Charging() && r.battery.percent == 75);
    CHECK(!r.headphones);

    usb[1 + 53] = 0x01; // headset plugged into pad
    CHECK(DecodeInput(usb, sizeof(usb), false, r));
    CHECK(r.headphones);

    // Bluetooth short report 0x01 must be ignored.
    uint8_t btShort[78]{};
    btShort[0] = 0x01;
    CHECK(!DecodeInput(btShort, sizeof(btShort), true, r));

    // Bluetooth extended report 0x31 with valid 0xA1 CRC.
    uint8_t bt[78]{};
    bt[0] = 0x31;
    bt[1] = 0x20;
    FillCommonInput(bt + 2);
    bt[2 + 52] = (0x02 << 4) | 0x0A; // chargingState = full (2) -> 100%
    bt[2 + 53] = 0x01;               // headset plugged in
    WriteLe32(bt + 74, Crc32WithSeed(0xA1, bt, 74));

    CHECK(DecodeInput(bt, sizeof(bt), true, r));
    CHECK(r.bluetooth);
    CHECK(r.touch[0].active && r.touch[0].x == 1919 && r.touch[0].y == 1079);
    CHECK(r.touchpadClick && r.muteButton);
    CHECK(r.battery.Full() && r.battery.percent == 100);
    CHECK(r.headphones);

    // Bad CRC rejected when verifyBtCrc = true.
    bt[74] ^= 0x01;
    CHECK(!DecodeInput(bt, sizeof(bt), true, r, true));
}

static void TestHapticsGenerator() {
    const HapticKind kinds[] = {
        HapticKind::LandingLight, HapticKind::LandingMedium, HapticKind::LandingHard,
        HapticKind::Slide, HapticKind::WallRun, HapticKind::LedgeTick, HapticKind::TrainRumble
    };
    for (HapticKind k : kinds) {
        const double dur = HapticDuration(k);
        CHECK(dur >= 0.015 && dur <= 1.0);
        // Zero at boundaries and outside duration.
        CHECK(SampleHaptic(k, -0.01, 1.0f).left == 0.0f);
        CHECK(SampleHaptic(k, 0.0, 1.0f).left == 0.0f);
        CHECK(SampleHaptic(k, dur, 1.0f).left == 0.0f);
        CHECK(SampleHaptic(k, dur + 0.01, 1.0f).right == 0.0f);
        CHECK(SampleHaptic(k, dur * 0.5, 0.0f).left == 0.0f);

        // Numerical integral & peak check at 48 kHz: no DC offset, bounded peak.
        const int n = static_cast<int>(std::ceil(dur * 48000.0));
        double sumL = 0.0, sumR = 0.0;
        float peakL = 0.0f, peakR = 0.0f;
        for (int i = 0; i < n; ++i) {
            const double t = (static_cast<double>(i) + 0.5) * (dur / static_cast<double>(n));
            const StereoSample s = SampleHaptic(k, t, 0.8f);
            sumL += s.left;
            sumR += s.right;
            peakL = std::max(peakL, std::fabs(s.left));
            peakR = std::max(peakR, std::fabs(s.right));
        }
        const double meanL = sumL / static_cast<double>(n);
        const double meanR = sumR / static_cast<double>(n);
        CHECK(std::fabs(meanL) < 1e-4);
        CHECK(std::fabs(meanR) < 1e-4);
        CHECK(peakL > 0.45f && peakL <= 0.8001f);
        CHECK(peakR > 0.40f && peakR <= 0.8001f);

        // Strength > 1 clamps cleanly to [-1, 1].
        const StereoSample over = SampleHaptic(k, dur * 0.47, 5.0f);
        CHECK(std::fabs(over.left) <= 1.0f && std::fabs(over.right) <= 1.0f);
    }
}

static void TestLifecycleAndGoodbye() {
    LifecycleMachine m{};
    CHECK(m.Poll(0.0).action == StepAction::SleepInfinite);

    // External conflict logs only once until WM_DEVICECHANGE resets it.
    CHECK(m.OnBlockedExternal());
    CHECK(!m.OnBlockedExternal());
    m.OnDeviceListChanged();
    CHECK(m.OnBlockedExternal());

    // Connect, send state, enforce 4 ms rate limit, sleep when unchanged.
    m.OnConnected(1.0);
    OutputState active{};
    active.flags0 = kFlag0CompatRumble | kFlag0HapticsSelect | kFlag0RightTrigger;
    active.motorLeft = 200;
    active.rightTrigger = TriggerConstant(2, 6);
    m.SetDesired(active);

    StepDecision d1 = m.Poll(1.000);
    CHECK(d1.action == StepAction::SendState && d1.payload == active);
    CHECK(m.Poll(1.001).action == StepAction::SleepInfinite); // unchanged

    OutputState next = active;
    next.motorLeft = 120;
    m.SetDesired(next);
    StepDecision dWait = m.Poll(1.0015);
    CHECK(dWait.action == StepAction::WaitDelay);
    CHECK(std::fabs(dWait.waitSec - 0.0025) < 1e-6);

    StepDecision d2 = m.Poll(1.0041);
    CHECK(d2.action == StepAction::SendState && d2.payload == next);

    // Sequence wraps 0..15.
    for (int i = 0; i < 18; ++i) CHECK(m.NextBtSeq() == (i & 0x0F));

    // Unplug drops immediately without blocking on goodbye write, and parks cached state.
    StepDecision unplug = m.OnUnplugged();
    CHECK(unplug.action == StepAction::DropSilent);
    CHECK(unplug.payload == MakeGoodbyeState());
    CHECK(m.RequestClose().action == StepAction::SleepInfinite);

    // Reconnect and explicit close emits clean goodbye (triggers 0x05, motors 0, release lights 0x08).
    m.OnConnected(2.0);
    m.SetDesired(active);
    CHECK(m.Poll(2.0).action == StepAction::SendState);
    StepDecision bye = m.RequestClose();
    CHECK(bye.action == StepAction::SendGoodbyeAndClose);
    CHECK(bye.payload.motorLeft == 0 && bye.payload.motorRight == 0);
    CHECK(bye.payload.leftTrigger == TriggerOff() && bye.payload.rightTrigger == TriggerOff());
    CHECK((bye.payload.flags1 & kFlag1ReleaseLights) != 0);

    // Process exit while connected emits goodbye once and stays inert thereafter.
    m.OnConnected(3.0);
    StepDecision exit1 = m.OnProcessExit();
    CHECK(exit1.action == StepAction::SendGoodbyeAndClose);
    CHECK(exit1.payload == MakeGoodbyeState());
    CHECK(m.OnProcessExit().action == StepAction::SleepInfinite);
}

static void TestUsageFilterAndIoHelpers() {
    // Only HID usage page 1 with usage 5 (Game Pad) or 4 (Joystick) is a pad; 054C headphones (page 0x0C / 0x0B) are ignored.
    CHECK(IsGamepadHidUsage(0x0001, 0x0005));
    CHECK(IsGamepadHidUsage(0x0001, 0x0004));
    CHECK(!IsGamepadHidUsage(0x000C, 0x0001));
    CHECK(!IsGamepadHidUsage(0x0001, 0x0006));
    CHECK(IsDualSenseProduct(0x054C, 0x0CE6));
    CHECK(IsDualSenseProduct(0x054C, 0x0DF2));
    CHECK(!IsDualSenseProduct(0x054C, 0x0CDA)); // 054C audio accessory rejected

    io::HIDP_CAPS usbCaps{};
    usbCaps.UsagePage = 1; usbCaps.Usage = 5;
    usbCaps.InputReportByteLength = 64; usbCaps.OutputReportByteLength = 48;
    CHECK(!io::DetectBluetoothTransport(L"\\\\?\\HID#VID_054C&PID_0CE6#7&1234", usbCaps));

    io::HIDP_CAPS btCaps{};
    btCaps.UsagePage = 1; btCaps.Usage = 5;
    btCaps.InputReportByteLength = 78; btCaps.OutputReportByteLength = 547;
    CHECK(io::DetectBluetoothTransport(L"\\\\?\\HID#{00001124-0000-1000-8000-00805f9b34fb}_VID&0002054c_PID&0ce6", btCaps));

    // Input reports up to 600 bytes (including 547-byte Windows Bluetooth collections) are allowed; >600 rejected.
    CHECK(io::ValidPadCaps(usbCaps));
    CHECK(io::ValidPadCaps(btCaps));
    io::HIDP_CAPS bt547Caps = btCaps;
    bt547Caps.InputReportByteLength = 547;
    CHECK(io::ValidPadCaps(bt547Caps));
    CHECK(io::DetectBluetoothTransport(L"\\\\?\\HID#GENERIC", bt547Caps));
    io::HIDP_CAPS bt600Caps = btCaps;
    bt600Caps.InputReportByteLength = 600;
    bt600Caps.OutputReportByteLength = 600;
    CHECK(io::ValidPadCaps(bt600Caps));
    io::HIDP_CAPS bt601Caps = bt600Caps;
    bt601Caps.InputReportByteLength = 601;
    CHECK(!io::ValidPadCaps(bt601Caps));
    io::HIDP_CAPS shortInCaps = usbCaps;
    shortInCaps.InputReportByteLength = 63;
    CHECK(!io::ValidPadCaps(shortInCaps));

    // Feature report 0x05: asks with caps.FeatureReportByteLength first, falls back to 41 bytes, logs once if both fail.
    {
        static std::vector<ULONG> s_featCalls;
        static std::vector<uint8_t> s_featIds;
        static ULONG s_succeedOnLen = 0;
        static int s_logCount = 0;
        auto fakeGetFeature = [](HANDLE, PVOID data, ULONG len) -> BOOLEAN {
            auto* b = static_cast<uint8_t*>(data);
            s_featCalls.push_back(len);
            s_featIds.push_back(b[0]);
            if (s_succeedOnLen && len == s_succeedOnLen) return TRUE;
            b[0] = 0xEE; // simulate driver clobbering buffer on failure
            return FALSE;
        };
        auto fakeLog = [](const char*) { ++s_logCount; };

        // 1. Succeeds on caps.FeatureReportByteLength (64) on first try -> no 41-byte fallback, no log.
        s_featCalls.clear(); s_featIds.clear(); s_logCount = 0; s_succeedOnLen = 64;
        bool logged = false;
        CHECK(io::RequestBtFeature05(nullptr, 64, fakeGetFeature, logged, fakeLog));
        CHECK(s_featCalls.size() == 1 && s_featCalls[0] == 64 && s_featIds[0] == 0x05);
        CHECK(!logged && s_logCount == 0);

        // 2. Fails on caps.FeatureReportByteLength (547), succeeds on 41-byte fallback -> no log.
        s_featCalls.clear(); s_featIds.clear(); s_logCount = 0; s_succeedOnLen = 41;
        logged = false;
        CHECK(io::RequestBtFeature05(nullptr, 547, fakeGetFeature, logged, fakeLog));
        CHECK(s_featCalls.size() == 2 && s_featCalls[0] == 547 && s_featCalls[1] == 41);
        CHECK(s_featIds[0] == 0x05 && s_featIds[1] == 0x05);
        CHECK(!logged && s_logCount == 0);

        // 3. Both caps.FeatureReportByteLength (273) and 41 fail -> logs ONCE across repeated attempts.
        s_featCalls.clear(); s_featIds.clear(); s_logCount = 0; s_succeedOnLen = 0;
        logged = false;
        CHECK(!io::RequestBtFeature05(nullptr, 273, fakeGetFeature, logged, fakeLog));
        CHECK(s_featCalls.size() == 2 && s_featCalls[0] == 273 && s_featCalls[1] == 41);
        CHECK(logged && s_logCount == 1);
        CHECK(!io::RequestBtFeature05(nullptr, 273, fakeGetFeature, logged, fakeLog));
        CHECK(s_featCalls.size() == 4 && s_logCount == 1); // still logged only once!
    }

    // Windows Bluetooth WriteFile length fallback: 547 first, then 78 on ERROR_INVALID_USER_BUFFER and 78 thereafter.
    uint8_t pkt[547]{};
    BuildBtOutput(MakeGoodbyeState(), 0, pkt, sizeof(pkt), 547);
    bool useExact = false;
    DWORD err = 0;
    std::vector<DWORD> triedLengths;
    auto fakeWriter = [&](const uint8_t*, DWORD len, DWORD& e) -> bool {
        triedLengths.push_back(len);
        if (len == 547) { e = ERROR_INVALID_USER_BUFFER; return false; }
        e = 0;
        return len == 78;
    };
    CHECK(io::WriteBtWithFallback(pkt, 547, 78, useExact, err, fakeWriter));
    CHECK(useExact);
    CHECK(triedLengths.size() == 2 && triedLengths[0] == 547 && triedLengths[1] == 78);
    CHECK(io::WriteBtWithFallback(pkt, 547, 78, useExact, err, fakeWriter));
    CHECK(triedLengths.size() == 3 && triedLengths[2] == 78);

    // Safe no-op goodbye when closed or at process exit with no open handle.
    io::ControllerIo ctrl;
    ctrl.Close();
    ctrl.ShutdownAtProcessExit();
}

namespace fake {
std::atomic<unsigned> opens{}, reports{}, writes{}, lastMotor{};
std::atomic<bool> slow{}, finishedOpen{}, blocked{}, gone{}, hold{};
bool Open() {
    ++opens;
    if (slow) Sleep(650); // Feature 05 blocked past the old 500 ms timeout.
    finishedOpen = true;
    return !gone;
}
DWORD Read(HANDLE stop, uint8_t* packet, DWORD& size) {
    if (WaitForSingleObject(stop, 2) != WAIT_TIMEOUT) return ERROR_OPERATION_ABORTED;
    if (gone) return ERROR_DEVICE_NOT_CONNECTED;
    const DWORD outSize = (size >= 78 && size <= 600) ? size : 78;
    std::memset(packet, 0, outSize);
    size = outSize;
    packet[0] = kBtReportId;
    packet[8] = uint8_t(++reports);
    WriteLe32(packet + 74, Crc32WithSeed(kCrcSeedInput, packet, 74));
    return ERROR_SUCCESS;
}
DWORD Write(const uint8_t* packet, DWORD size) {
    if (size != 78 || packet[0] != kBtReportId ||
        ReadLe32(packet + 74) != Crc32WithSeed(kCrcSeedOutput, packet, 74)) return ERROR_INVALID_PARAMETER;
    unsigned n = ++writes;
    if (n == 1) {
        blocked = true;
        for (int i = 0; i < 200 && hold; ++i) Sleep(5);
        return ERROR_TIMEOUT;
    }
    if (n == 2) return ERROR_BUSY;
    lastMotor = packet[3 + kOffMotorLeft];
    return ERROR_SUCCESS;
}
template<class P> bool Until(P ready, int ms = 7000) {
    const DWORD start = GetTickCount();
    while (!ready()) {
        if (GetTickCount() - start > DWORD(ms)) return false;
        Sleep(2);
    }
    return true;
}
}

// The real workers, with time advanced only between stand-in input reports.
static void TestGaps() {
    static std::atomic<bool> send, removePad, busy;
    static std::atomic<unsigned> sent;
    static std::vector<std::string> log;
    const io::TestDevice device{true, [] { return true; },
        [](HANDLE stop, uint8_t* packet, DWORD& size) -> DWORD {
            while (!send.exchange(false)) {
                if (removePad) return ERROR_DEVICE_NOT_CONNECTED;
                if (WaitForSingleObject(stop, 2) != WAIT_TIMEOUT) return ERROR_OPERATION_ABORTED;
            }
            return fake::Read(stop, packet, size);
        },
        [](const uint8_t*, DWORD) -> DWORD {
            ++sent;
            while (busy) Sleep(1);
            return sent == 1 ? ERROR_BUSY : ERROR_SUCCESS;
        }
    };
    io::ControllerOptions opts{};
    opts.test = &device;
    opts.log = [](const char* s) { log.emplace_back(s); };
    for (bool unplug : {false, true}) {
        reportTime = 10000;
        io::ControllerIo ctrl;
        CHECK(ctrl.Start(opts));
        InputReport in{};
        auto publish = [&] {
            const auto counter = in.counter;
            send = true;
            CHECK(fake::Until([&] { return ctrl.LatestInput(in) && in.counter != counter; }));
        };
        publish();
        const auto session = ctrl.Session();
        if (!unplug) {
            BtSound sound;
            sound.haptics[0] = 8;
            busy = true;
            ctrl.MarkRadio(0); // continuation, no route change
            CHECK(ctrl.QueueSound(sound));
            CHECK(fake::Until([] { return sent == 1; }));
            CHECK(ctrl.QueueSound(sound));
            publish(); // one in progress and one waiting at the last input
            reportTime += 300;
            CHECK(ctrl.GameInput(in) && in.silent);
            busy = false;
            CHECK(fake::Until([] { return sent == 2; }));
            publish();
            reportTime += 2000;
            ctrl.SetState({});
            CHECK(fake::Until([] { return sent >= 3; }));
            CHECK(ctrl.GameInput(in) && in.silent && !ctrl.LatestInput(in, 50));
            publish();
            CHECK(ctrl.Session() == session && in.bluetooth && !in.silent);
            reportTime += 6000;
            ctrl.NotifyDeviceChange();
        } else {
            reportTime += 300;
            removePad = true;
        }
        CHECK(fake::Until([&] { return !ctrl.IsConnected(); }, 750));
        CHECK(!ctrl.GameInput(in));
        ctrl.Close();
    }
    reportTime = 0;
    CHECK(log.size() == 4);
    if (log.size() == 4) {
        CHECK(log[0] == "DualSense: input gap 300 ms handle=open radio=1 haptics=1 waiting=1 failed_before=0 failed_during=1");
        CHECK(log[1] == "DualSense: input gap 2000 ms handle=open radio=0 haptics=1 waiting=0 failed_before=1 failed_during=0");
        CHECK(log[2].starts_with("DualSense: input gap 6000 ms handle=closed"));
        CHECK(log[3].starts_with("DualSense: input gap 300 ms handle=closed"));
    }
    io::GapSummary summary;
    log.clear();
    CHECK(summary.Wait(70000, opts.log) == INFINITE && log.empty());
    summary.Add({300,true}, 70000, opts.log);
    summary.Add({1200,false}, 70400, opts.log);
    CHECK(summary.Wait(129999, opts.log) == 1 && log.size() == 2);
    CHECK(summary.Wait(130000, opts.log) == INFINITE && log.size() == 3);
    CHECK(log.back() == "DualSense: input gaps in 60 s count=2 longest=1200 ms closed=1");
    CHECK(summary.Wait(190000, opts.log) == INFINITE && log.size() == 3);
}

static void TestGamePad() {
    InputReport r;
    const uint16_t hats[] = {1, 9, 8, 10, 2, 6, 4, 5, 0, 0, 0, 0, 0, 0, 0, 0};
    for (uint8_t i = 0; i < 16; ++i) {
        r.buttons[0] = i;
        CHECK(ToGamePad(r).buttons == hats[i]);
    }
    const uint16_t bits[] = {0x4000,0x1000,0x2000,0x8000,0x100,0x200,0,0,0x20,0x10,0x40,0x80};
    for (int i = 0; i < 12; ++i) {
        r.buttons[0] = uint8_t(8 | (16 << i));
        r.buttons[1] = uint8_t((16 << i) >> 8);
        CHECK(ToGamePad(r).buttons == bits[i]);
    }
    CHECK(!ToGamePad(r).lx && !ToGamePad(r).ry);
    r.lx = r.ly = 0; r.rx = r.ry = 255; r.l2 = 51; r.r2 = 214;
    auto p = ToGamePad(r);
    CHECK(p.lx == -32768 && p.ly == 32767 && p.rx == 32767 && p.ry == -32768);
    CHECK(p.lt == 51 && p.rt == 214);
}

static void TestTransport() {
    using namespace fake;
    io::Reconnect retry;
    retry.Lost(1);
    CHECK(!retry.Due(1.99) && retry.Due(2) && retry.Due(3) && retry.Due(4));
    CHECK(!retry.Due(5) && retry.Wait(10) == INFINITE);
    CHECK(!io::Gone(ERROR_TIMEOUT) && !io::Gone(ERROR_BUSY) && !io::Gone(ERROR_NOT_ENOUGH_QUOTA));
    CHECK(io::Gone(ERROR_DEVICE_NOT_CONNECTED));
    ub::InputPower power;
    HWND window = CreateWindowW(L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    power.Register(window);
    CHECK(power.registration != nullptr);
    power.Message(PBT_APMSUSPEND);
    CHECK(power.suspended);
    power.Message(PBT_APMRESUMEAUTOMATIC);
    CHECK(!power.suspended && power.TakeSuspend() && !power.TakeSuspend());
    power.Unregister();
    CHECK(!power.registration);
    DestroyWindow(window);

    const io::TestDevice device{true, Open, Read, Write};
    io::ControllerOptions opts{};
    opts.test = &device;
    io::ControllerIo ctrl;
    slow = true;
    CHECK(ctrl.Start(opts));
    CHECK(Until([] { return opens != 0; }));
    ctrl.Close();
    CHECK(finishedOpen && !ctrl.IsConnected() && !writes);
    slow = false;
    CHECK(ctrl.Start(opts));
    InputReport first{}, next{};
    CHECK(Until([&] { return ctrl.LatestInput(first); }));
    OutputState s{};
    s.motorLeft = 10;
    hold = true;
    ctrl.SetState(s);
    CHECK(Until([] { return blocked.load(); }));
    CHECK(Until([&] { return ctrl.LatestInput(next) && next.counter != first.counter; }));
    s.motorLeft = 99;
    ctrl.SetState(s);
    hold = false;
    CHECK(Until([] { return lastMotor == 99; }));
    CHECK(opens == 2 && writes == 3 && ctrl.IsConnected());
    const double loss = io::SteadyNowSec();
    gone = true;
    CHECK(Until([&] { return !ctrl.IsConnected(); }));
    CHECK(!ctrl.LatestInput(next));
    gone = false;
    CHECK(Until([&] { return ctrl.LatestInput(next); }));
    CHECK(io::SteadyNowSec() - loss >= 1);
    CHECK(opens == 3 && writes == 3); // No stale effects, no unsolicited greeting.
    ctrl.Close();
    CHECK(writes == 3);

    // Verify Reader buffer accepts 547-byte and 600-byte Bluetooth input reports end-to-end.
    for (USHORT inLen : { USHORT(547), USHORT(600) }) {
        const io::TestDevice wideBt{true, Open, Read, Write, inLen};
        io::ControllerOptions wideOpts{};
        wideOpts.test = &wideBt;
        io::ControllerIo wideCtrl;
        CHECK(wideCtrl.Start(wideOpts));
        InputReport wideIn{};
        CHECK(Until([&] { return wideCtrl.LatestInput(wideIn); }));
        CHECK(wideIn.bluetooth);
        wideCtrl.Close();
    }
}


int main() {
    TestGamePad();
    TestTransport();
    TestGaps();
    TestCrc32();
    TestTriggersAndLimits();
    TestOutputPacketsByteByByte();
    TestInputDecoder();
    TestHapticsGenerator();
    TestLifecycleAndGoodbye();
    TestUsageFilterAndIoHelpers();
    if (g_fails == 0) std::printf("dualsense_test: all checks passed\n");
    return g_fails ? 1 : 0;
}
