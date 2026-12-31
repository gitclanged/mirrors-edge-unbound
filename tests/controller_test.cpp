// link: user32.lib ole32.lib runtimeobject.lib cfgmgr32.lib
#include "../src/input/dualsense_io.h"
#include "../src/input/controller_audio.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>
using namespace ub::controller;

void Touchpad() {
    for (int hz : {30,62,144,500,1000,2000}) {
        Touch t;
        InputReport p{};
        p.touch[0].active = true;
        p.touch[0].x = 959;
        assert(!t.Update(p,true,0));
        p.touchpadClick = true;
        int actions = 0;
        for (int i = 0; i <= hz; ++i) {
            auto a = t.Update(p,true,double(i)/hz);
            if (a) {
                assert(a == 1 && i >= hz/2);
                ++actions;
            }
        }
        assert(actions == 1);
        p.touchpadClick = false;
        assert(!t.Update(p,true,1.1));
        p.touch[0].x = 960;
        p.touchpadClick = true;
        assert(t.Update(p,true,1.2) == 2 && !t.Update(p,true,1.3));
        InputReport silent{};
        silent.silent = true;
        assert(!t.Update(silent,true,1.6) && !t.Update(p,true,1.7));
        p.touchpadClick = false;
        assert(!t.Update(p,true,1.8));
        p.touchpadClick = true;
        assert(t.Update(p,true,1.9) == 2);
        t = {};
        p.touch[0].x = 100;
        assert(!t.Update(p,true,2));
        assert(!t.Update(silent,true,2.3) && !t.Update(p,true,2.7));
        t = {};
        assert(!t.Update(p,true,2));
        assert(!t.Update(p,false,2.1));
        assert(!t.Update(p,true,2.6)); // held across pause
        t = {};
        assert(!t.Update(p,true,3));
        p.touch[0].id++;
        assert(!t.Update(p,true,4));
        t = {};
        p.touch[1].active = true;
        assert(!t.Update(p,true,5));
        assert(!t.Update(p,true,6));
    }
}

void Events() {
    char glass[] = "Street.BreakGlass", train[] = "Train.Pass", heli[] = "Helicopter.Close";
    char training[] = "Training.Level", strain[] = "Hand.Strain", window[] = "Glass.Reflect";
    assert(ClassifyCue(glass) == Event::Glass && ClassifyCue(train) == Event::Train);
    assert(ClassifyCue(heli) == Event::Helicopter && ClassifyCue(window) == Event::None);
    assert(ClassifyCue(training) == Event::None && ClassifyCue(strain) == Event::None);
    Frame f;
    f.slot = kDirectSlot;
    f.updated = 100;
    f.feel = Full;
    f.health = 100;
    auto m = Evaluate(f,100,0,false);
    assert(m.output.red == 225 && !m.output.motorLeft && m.output.rightTrigger == TriggerOff());
    f.health = 1;
    assert(Evaluate(f,100,0,false).output.red < m.output.red);
    f.weapon = 1;
    assert(Evaluate(f,100,0,false).output.rightTrigger == TriggerWeapon(2,5,5));
    f.voices[Frame::Recoil] = {Event::Shot,100,.2f,.52f,HapticKind::LandingMedium};
    m = Evaluate(f,100.01,0,false);
    assert(m.output.rightTrigger == TriggerVibration(2,6,32) && m.rightTrigger > .5f);
    // The sniper rifle: full force from the first zone to its click, and a longer, stronger kick.
    assert(ClassifyWeapon("TdSharedContent.TdWeapon_Sniper_BarretM95",Heavy) == Sniper);
    assert(ClassifyWeapon("TdGame.TdWeapon_Heavy",Heavy) == Heavy && ClassifyWeapon("X.TdWeapon_Pistol_Colt1911",Light) == Light);
    assert(ClassifyWeapon("X.TdWeapon_Sniper_BarretM95",0) == NoWeapon && ClassifyWeapon("TdGame.TdDmgType_Sniper_Bullet",Heavy) == Heavy);
    const auto usual = f.voices[Frame::Recoil];
    f.voices[Frame::Recoil] = {};
    f.weapon = Sniper;
    const auto pull = Evaluate(f,100,0,false).output.rightTrigger;
    const int last = (Click(Sniper)-1)*10/255; // the zone just before the click
    assert(pull.bytes[0] == 0x21 && last == 5);
    for (int zone = 0; zone <= last; ++zone)
        assert((pull.bytes[1] >> zone & 1) && (ReadLe32(pull.bytes.data()+3) >> 3*zone & 7) == 7);
    assert(!(pull.bytes[1] >> (last+1)) && !pull.bytes[2]);
    f.voices[Frame::Recoil] = Recoil(100,Sniper);
    const auto kick = Evaluate(f,100.01,0,false);
    assert(kick.output.rightTrigger == TriggerVibration(0,8,18) && kick.rightTrigger > m.rightTrigger);
    assert(kick.output.motorLeft > m.output.motorLeft && kick.output.motorRight > m.output.motorRight);
    assert(Evaluate(f,100.1,0,false).playing && Evaluate(f,100.13,0,false).output.rightTrigger == pull);
    f.voices[Frame::Recoil] = usual;
    assert(Recoil(100,Heavy).left == usual.left && Recoil(100,Heavy).wave == usual.wave);
    f.weapon = 0;
    assert(Evaluate(f,100.02,0,false).output.rightTrigger == TriggerOff());
    f.voices[Frame::Recoil] = {};
    for (int move : {3,4,5,6,10,14,16,21,22,27,28,38,91}) {
        f.voices[Frame::Motion] = Movement(uint8_t(move),100);
        m = Evaluate(f,100,0,false);
        assert(m.playing && m.output.motorLeft && m.output.motorRight);
        if (move == 4) assert(m.output.motorRight > m.output.motorLeft * 5);
        if (move == 5) assert(m.output.motorLeft > m.output.motorRight * 5);
    }
    f.voices[Frame::Motion] = {};
    int prev = 0;
    for (float h : {40.f,300.f,530.f}) {
        f.voices[Frame::Impact] = Landing(100,h);
        m = Evaluate(f,100,0,false);
        assert(m.output.motorLeft > prev);
        prev = m.output.motorLeft;
        uint8_t packet[78]{};
        assert(BuildBtOutput(m.output,0,packet,sizeof packet) == sizeof packet);
        assert(packet[6] == prev && packet[5] == m.output.motorRight);
        assert(ReadLe32(packet+74) == Crc32WithSeed(kCrcSeedOutput, packet, 74));
        assert(!Evaluate(f,100.15,0,false).playing);
    }
    m = Evaluate(f,100.01,0xff00fe00,false);
    assert(m.output.motorLeft == 254 && m.output.motorRight == 255);
    m = Evaluate(f,100.01,0xff00fe00,true);
    assert(!(m.output.flags0 & (kFlag0CompatRumble | kFlag0HapticsSelect)) && !m.output.motorLeft);
    f.feel = Rumble;
    m = Evaluate(f,100.01,0x34001200,false);
    assert(m.output.motorLeft == 0x12 && m.output.motorRight == 0x34 && !m.output.red);
    f.feel = Off;
    assert(Evaluate(f,100.01,~0u,false).output == MakeGoodbyeState());
    f.feel = Full;
    assert(Evaluate(f,100.21,~0u,false).output == MakeGoodbyeState());
    f.slot = -1;
    assert(Evaluate(f,100,~0u,false).output == MakeGoodbyeState());
}

// The game presses at more than 30 of 255. Guns fire where the resistance gives way.
void GunFiresAtTheClick() {
    for (int raw = 0; raw < 256; ++raw) { // nothing in the hand: the same as without the mod
        TriggerGate g;
        assert(g.Pass(uint8_t(raw),0) == raw);
    }
    assert(!Click(NoWeapon) && Click(Heavy) == 128 && Click(Light) == 128 && Click(Sniper) == 153);
    for (int weapon : {Heavy,Light,Sniper}) {
        const int click = Click(weapon);
        TriggerGate g;
        int shots = 0;
        bool pressed = false;
        auto to = [&](int raw, int at) {
            const int given = g.Pass(uint8_t(raw),at);
            const bool now = given > 30;
            shots += now && !pressed;
            return pressed = now;
        };
        for (int raw = 0; raw < 256; ++raw) assert(to(raw,click) == (raw >= click));
        assert(shots == 1);
        // the kick of an automatic gun pushes the finger back a little: still one long burst
        for (int raw : {255,click+3,click-1,click-30,click+8,click-38}) assert(to(raw,click));
        assert(shots == 1);
        // a quick tap needs no full release
        assert(!to(click-39,click) && to(click,click) && shots == 2);
        // a pull straight from rest to the end, as fast as a report
        assert(!to(0,click) && to(255,click) && shots == 3);
        // resting half way, then the gun is gone or the game pauses: no punch until the finger has let go
        assert(!to(0,click) && !to(100,click) && !to(100,0) && !to(60,0) && !to(30,0));
        assert(to(31,0) && shots == 4);
        // a held press survives the end of the gun and ends with the finger
        to(0,click); assert(to(255,click) && to(255,0) && !to(10,0));
        // gun picked up while the trigger is half way down
        to(0,0); to(60,0); assert(!to(60,click) && to(click,click));
    }
    // the point travels with the report, by cable and by radio
    for (bool bt : {false,true}) {
        uint8_t raw[78]{};
        raw[0] = bt ? kBtReportId : kUsbInputReportId;
        raw[(bt ? 2 : 1) + 5] = 140;
        raw[(bt ? 2 : 1) + 41] = 0x25;
        InputReport r;
        assert(DecodeInput(raw,bt ? 78 : 64,bt,r,false) && r.r2 == 140 && r.r2State == 0x25);
    }
}

void CableAudio() {
    static Radio radio;
    Frame f{};
    f.updated = 1;
    f.slot = 5;
    f.feel = Full;
    f.voices[Frame::Impact] = Landing(1,580);
    std::array<float, 4*480> v{};
    FillAudio(v.data(),480,48000,1,f,0,nullptr);
    bool any = false;
    for (int i = 0; i < 480; ++i) {
        assert(!v[4*i] && !v[4*i+1]);
        any |= v[4*i+2] && v[4*i+3];
    }
    assert(any);
    const short voice[] = {16000,16000,8000,8000};
    assert(!radio.Push(voice,2,4,24000,1));
    assert(!radio.Push(voice,2,2,0,1));
    assert(!radio.Push(voice,65537,2,24000,1));
    radio.volume = 20; // 20 % is exactly the level of the first version
    for (int i = 0; i < 20000; ++i) radio.Next(48000);
    assert(radio.Push(voice,2,2,24000,1));
    static short samples[4*100]{};
    auto first = [&] { int i = 0; while (i < 100 && !samples[4*i]) ++i; return i; };
    FillAudio(samples,100,48000,1,f,0,&radio);
    int at = first();
    assert(at == 71); // 1.5 ms look-ahead of the limiter at 48 kHz
    assert(samples[4*at] == samples[4*at+1] && samples[4*at] > 21900 && samples[4*at] < 22200);
    assert(samples[4*at] > samples[4*at+4] && samples[4*at+4] > samples[4*at+8] && !samples[4*at+16]);
    assert(radio.Empty());
    assert(radio.Push(voice,2,1,24000,1));
    radio.Clear();
    assert(!radio.Next(48000) && radio.Empty());
    // Cancel the pad's queued lead on a pause without moving its consumer
    // cursor from the game thread. Resume at the same line with feel off.
    f.feel = Off;
    assert(radio.Push(voice, 2, 1, 8000, 1, 9));
    radio.Discard();
    assert(radio.Push(voice + 2, 2, 1, 8000, 1, 9));
    FillAudio(samples, 100, 48000, 1, f, ~0u, &radio);
    at = first();
    assert(at == 71 && samples[4*at] > 17000 && samples[4*at] < 18000 && samples[4*at] == samples[4*at+1]);
    assert(!samples[2] && !samples[3] && radio.TakeStart() == 9);
    radio.Discard();
    assert(radio.Push(voice, 2, 1, 3200, 1, 9));
    bool heard = false;
    for (int i = 0; i < 100; ++i) heard |= radio.Next(45000) > 0;
    assert(heard && radio.TakeStart() == 9);
    radio.volume = 100;
}

void SpeakerWireBytes() {
    Frame f{};
    f.updated = 10;
    f.slot = kDirectSlot;
    f.feel = Full;
    f.health = 80;
    const OutputState base = Evaluate(f, 10, 0, true).output;

    // 1. Speaker on (no headset): flags0 0x20|0x80, flags1 0x80, path 0x30, vol 0x64, preamp.
    OutputState on = base;
    ApplySpeaker(on, true, false);
    uint8_t usb[48]{};
    assert(BuildUsbOutput(on, usb, sizeof usb) == 48);
    assert(usb[0] == 0x02);
    assert((usb[1 + kOffFlags0] & (kFlag0SpeakerVol | kFlag0AudioControl)) == (kFlag0SpeakerVol | kFlag0AudioControl));
    assert((usb[1 + kOffFlags0] & kFlag0HeadphoneVol) == 0);
    assert((usb[1 + kOffFlags1] & kFlag1AudioControl2) == kFlag1AudioControl2);
    assert(usb[1 + kOffSpeakerVolume] == 0x64);
    assert(usb[1 + kOffAudioFlags] == 0x30);
    assert(usb[1 + kOffAudioControl2] == kSpeakerPreamp && kSpeakerPreamp <= 7);

    // 2. Headset plugged in: flags0 0x10|0x80, path 0, headphoneVolume 0x50.
    OutputState headset = base;
    ApplySpeaker(headset, true, true, true);
    assert(BuildUsbOutput(headset, usb, sizeof usb) == 48);
    assert((usb[1 + kOffFlags0] & (kFlag0HeadphoneVol | kFlag0AudioControl)) == (kFlag0HeadphoneVol | kFlag0AudioControl));
    assert((usb[1 + kOffFlags0] & kFlag0SpeakerVol) == 0);
    assert((usb[1 + kOffFlags1] & kFlag1AudioControl2) == 0);
    assert(usb[1 + kOffHeadphoneVolume] == 0x50);
    assert(usb[1 + kOffAudioFlags] == 0x00);

    // 3. Turning off (wasOn = true): flags0 0x80 valid with path 0; steady after off has no audio flags.
    OutputState offOnce = base;
    ApplySpeaker(offOnce, false, false, true);
    assert(BuildUsbOutput(offOnce, usb, sizeof usb) == 48);
    assert((usb[1 + kOffFlags0] & kFlag0AudioControl) == kFlag0AudioControl);
    assert((usb[1 + kOffFlags0] & (kFlag0SpeakerVol | kFlag0HeadphoneVol)) == 0);
    assert((usb[1 + kOffFlags1] & kFlag1AudioControl2) == 0);
    assert(usb[1 + kOffAudioFlags] == 0x00);

    OutputState offSteady = base;
    ApplySpeaker(offSteady, false, false);
    assert(offSteady == base);

    // 4. The same fields in the Bluetooth report.
    uint8_t bt[78]{};
    assert(BuildBtOutput(on, 2, bt, sizeof bt) == 78);
    assert(BuildUsbOutput(on, usb, sizeof usb) == 48 && !std::memcmp(bt + 3, usb + 1, kCommonOutputBytes));
    assert(ReadLe32(bt + 74) == Crc32WithSeed(kCrcSeedOutput, bt, 74));
}

// Quiet words gain 8 dB, loud ones less, the level is 5 times the first version, the limiter keeps every
// sample at or below .89 (.5 with headphones), and the game's volume still counts.
void Loudness() {
    static Radio radio;
    radio.volume = 50; // 2.5 times the first version, mostly below the limiter
    auto play = [&](float level, float gain, unsigned rate, bool headphones = false) {
        std::vector<short> pcm(8000);
        for (int i = 0; i < 8000; ++i) pcm[i] = short(32767 * level * std::sin(i * .35));
        radio.Clear();
        radio.headphones = headphones;
        assert(radio.Push(pcm.data(), 8000, 1, 16000, gain));
        float most = 0;
        for (unsigned i = 0; i < rate / 2 + 200; ++i) {
            const float v = std::fabs(radio.Next(rate));
            assert(v <= (headphones ? kHeadphoneCeiling : kSpeakerCeiling) + 1e-6f);
            if (i > rate / 10 && i < rate / 2) most = std::max(most, v);
        }
        assert(radio.Empty());
        return most;
    };
    for (unsigned rate : { 45000u, 48000u }) {
        assert(std::fabs(play(.02f, 1, rate) - .125f) < .005f);   // 2.5 x 2.5 x .02
        assert(std::fabs(play(.05f, 1, rate) - .3125f) < .01f);
        assert(std::fabs(play(.05f, .5f, rate) - .3125f / 2) < .006f);
        assert(std::fabs(play(.2f, .405f, rate) - .506f) < .02f); // the player's radio in the game, unlimited
        const float loud = play(1, 1, rate);
        assert(loud > .85f && loud <= kSpeakerCeiling + 1e-6f);  // limited, not clipped
        assert(std::fabs(play(.05f, 1, rate, true) - .3125f / 4) < .005f);
        assert(play(1, 1, rate, true) <= kHeadphoneCeiling + 1e-6f);
    }
    radio.Clear();
    radio.headphones = false;
    std::vector<short> burst(4000, 32767);
    std::fill(burst.begin(), burst.begin() + 2000, short(300));
    assert(radio.Push(burst.data(), 4000, 1, 16000, 1));
    while (!radio.Empty()) assert(radio.Next(45000) <= kSpeakerCeiling + 1e-6f);
}

// Peak and RMS of one line at a volume, as the pad gets it.
struct Level { float peak; double rms; };
Level Measure(Radio& radio, const std::vector<short>& pcm, unsigned sourceRate, float gain, int volume,
              unsigned rate = 48000, bool headphones = false) {
    radio.Clear();
    radio.volume = volume;
    radio.headphones = headphones;
    for (int i = 0; i < 20000; ++i) radio.Next(rate); // settle the level ramp on an empty queue
    Level l{};
    double sum = 0;
    unsigned n = 0;
    for (size_t at = 0; at < pcm.size(); at += 4096) {
        const unsigned frames = unsigned(std::min<size_t>(4096, pcm.size() - at));
        assert(radio.Push(pcm.data() + at, frames, 1, sourceRate, gain));
        while (!radio.Empty()) {
            const float v = radio.Next(rate);
            assert(std::isfinite(v) && std::fabs(v) <= 1.f);
            l.peak = std::max(l.peak, std::fabs(v));
            sum += double(v) * v;
            ++n;
        }
    }
    l.rms = std::sqrt(sum / std::max(n, 1u));
    return l;
}

// Invented speech: a 140 Hz voice with three formants, four syllables a second, pauses between words.
std::vector<short> Speech(float peak, unsigned rate, double seconds) {
    std::vector<float> v(size_t(rate * seconds));
    unsigned seed = 7;
    float most = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        const double t = double(i) / rate;
        const double syllable = std::max(0., std::sin(6.283185307 * 4 * t));
        const double word = std::fmod(t, 1.2) < .9 ? 1 : 0;
        const double pitch = 140 + 20 * std::sin(6.283185307 * .7 * t);
        seed = seed * 1664525 + 1013904223;
        const double noise = (double(seed >> 9) / 4194304. - 1) * .05;
        double s = 0;
        for (int h = 1; h <= 20; ++h) {
            const double f = pitch * h;
            const double formant = std::exp(-std::pow((f - 700) / 250, 2)) + .6 * std::exp(-std::pow((f - 1200) / 300, 2)) +
                                   .3 * std::exp(-std::pow((f - 2600) / 400, 2)) + .05;
            s += formant * std::sin(6.283185307 * f * t + h);
        }
        v[i] = float((s + noise) * syllable * (.4 + .6 * syllable) * word);
        most = std::max(most, std::fabs(v[i]));
    }
    std::vector<short> out(v.size());
    for (size_t i = 0; i < v.size(); ++i) out[i] = short(std::lround(32767. * peak * v[i] / most));
    return out;
}

void Volume() {
    static Radio radio;
    // Settings from the file and the menu. Old files had 0 and 1, any other number meant on.
    assert(ParseSpeakerMode("0") == SpeakerOff && ParseSpeakerMode("1") == SpeakerBoth && ParseSpeakerMode("2") == SpeakerOnly);
    assert(ParseSpeakerMode("5") == SpeakerBoth && ParseSpeakerMode("-1") == SpeakerBoth && ParseSpeakerMode("x") == SpeakerBoth);
    assert(ParseSpeakerMode(nullptr) == SpeakerBoth && ParseSpeakerMode(0L) == SpeakerOff && ParseSpeakerMode(1L) == SpeakerBoth);
    assert(ParseRadioVolume("100") == 100 && ParseRadioVolume("25") == 25 && ParseRadioVolume("60") == 60);
    assert(ParseRadioVolume("250") == 200 && ParseRadioVolume("-5") == 0 && ParseRadioVolume("abc") == 100);
    assert(ParseRadioVolume(nullptr) == 100 && ParseRadioVolume(999L) == 200);

    // The measured case: the player's radio peaks at .295 on the pad today (gain .405), police at .194 x .7 (first x .4).
    // A peak of .62 in the wave gives that .295 with the first version (20 % here).
    const auto speech = Speech(.62f, 24000, 3);
    struct Case { const char* name; float gain; } cases[] = { {"player", .405f}, {"police", .194f * .7f}, {"gain 1", 1.f} };
    for (auto c : cases) {
        const Level old = Measure(radio, speech, 24000, c.gain, 20);
        const Level now = Measure(radio, speech, 24000, c.gain, 100);
        const Level most = Measure(radio, speech, 24000, c.gain, 200);
        const Level ear = Measure(radio, speech, 24000, c.gain, 200, 48000, true);
        std::printf("radio level %-6s before peak %.3f rms %.4f | 100%% peak %.3f rms %.4f (%+.2f dB) | 200%% peak %.3f rms %.4f (%+.2f dB) | headphones 200%% peak %.3f\n",
                    c.name, old.peak, old.rms, now.peak, now.rms, 20 * std::log10(now.rms / old.rms), most.peak, most.rms,
                    20 * std::log10(most.rms / old.rms), ear.peak);
        assert(now.peak <= kSpeakerCeiling + 1e-6f && most.peak <= kSpeakerCeiling + 1e-6f && ear.peak <= kHeadphoneCeiling + 1e-6f);
        if (c.gain < .2f) assert(std::fabs(now.rms / old.rms - 5) < .04); // below the limiter: exactly +14 dB
        else assert(now.rms / old.rms > 1.2);
        assert(most.rms >= now.rms * .999);
    }
    const Level player = Measure(radio, speech, 24000, .405f, 20);
    assert(std::fabs(player.peak - .295f) < .03f); // the reference the owner heard

    // A full-scale square wave at source gain 1 and 200 %: nothing above the ceiling, and no crackle in the
    // steady part (the limiter gain stands still, so every half wave has the same height).
    std::vector<short> square(48000);
    for (size_t i = 0; i < square.size(); ++i) square[i] = (i / 40) % 2 ? short(32767) : short(-32768);
    radio.Clear();
    radio.volume = 200;
    std::vector<float> out;
    assert(radio.Push(square.data(), 48000, 1, 48000, 1));
    while (!radio.Empty()) out.push_back(radio.Next(48000));
    float top = 0, low = 1;
    for (size_t i = 0; i < out.size(); ++i) {
        top = std::max(top, std::fabs(out[i]));
        if (i > 24000 && i < 47000 && std::fabs(out[i]) > .1f) low = std::min(low, std::fabs(out[i]));
    }
    std::printf("radio square 200%%: highest %.4f, steady lowest %.4f\n", top, low);
    assert(top <= kSpeakerCeiling + 1e-6f && top > .85f && low > .85f);

    // Loud noise bursts after silence at every volume and both rates: never above the ceiling.
    std::vector<short> bursts(24000);
    unsigned seed = 3;
    for (size_t i = 0; i < bursts.size(); ++i) {
        seed = seed * 1664525 + 1013904223;
        bursts[i] = (i / 1500) % 2 ? short(int(seed >> 16) - 32768) : short(0);
    }
    for (int volume : {25, 50, 75, 100, 125, 150, 200})
        for (unsigned rate : {45000u, 48000u})
            assert(Measure(radio, bursts, 24000, 1, volume, rate).peak <= kSpeakerCeiling + 1e-6f);

    // Quiet speech keeps its shape at 200 %: below the limiter the output is the input, delayed and scaled.
    const auto quiet = Speech(.015f, 48000, 1);
    radio.Clear();
    radio.volume = 200;
    for (int i = 0; i < 20000; ++i) radio.Next(48000);
    out.clear();
    assert(radio.Push(quiet.data(), unsigned(quiet.size()), 1, 48000, 1));
    while (!radio.Empty()) out.push_back(radio.Next(48000));
    const size_t lag = 71;
    out.resize(quiet.size() + lag, 0.f); // the line ends in a pause, so its silent tail is not played
    double xy = 0, xx = 0, yy = 0;
    for (size_t i = 0; i < quiet.size(); ++i) {
        const double x = quiet[i] / 32768., y = out[i + lag];
        xy += x * y; xx += x * x; yy += y * y;
    }
    const double shape = xy / std::sqrt(xx * yy);
    std::printf("radio quiet speech at 200%%: shape %.6f, scale %.2f\n", shape, std::sqrt(yy / xx));
    assert(shape > .9999 && std::fabs(std::sqrt(yy / xx) - 25) < .2); // 2.5 x 5 x 2

    // A live change of the volume glides: no step between two samples. Headphones plugged in cut to .5 at once
    // (ears first: at most the 1.5 ms already in the look-ahead is clamped), then the level glides down.
    std::vector<short> steady(48000, short(.05 * 32768));
    radio.Clear();
    radio.volume = 25;
    for (int i = 0; i < 20000; ++i) radio.Next(48000);
    assert(radio.Push(steady.data(), 48000, 1, 48000, 1));
    float previous = 0, jump = 0, ear = 0;
    for (int i = 0; i < 40000; ++i) {
        if (i == 10000) radio.volume = 200;
        if (i == 20000) radio.headphones = true;
        if (i == 30000) radio.volume = 0;
        const float v = radio.Next(48000);
        if (i > 200 && (i < 20000 || i > 20000 + 72)) jump = std::max(jump, std::fabs(v - previous));
        if (i >= 20000) ear = std::max(ear, std::fabs(v));
        previous = v;
    }
    std::printf("radio live change: largest step %.5f, headphones at most %.4f, last %.5f\n", jump, ear, previous);
    assert(jump < .003f && ear <= kHeadphoneCeiling + 1e-6f && std::fabs(previous) < 1e-4f);
    radio.headphones = false;
    radio.volume = 100;

    // The last sample of a line still comes out, and the queue only counts as empty after it.
    const short shortLine[] = {16000, 16000, 16000};
    radio.Clear();
    assert(radio.Push(shortLine, 3, 1, 48000, 1));
    unsigned sounding = 0, calls = 0;
    while (!radio.Empty() && calls < 1000) { sounding += radio.Next(48000) != 0; ++calls; }
    assert(sounding == 3 && calls == 3 + 71);
}

void Reports() {
    ReportWaves waves;
    Frame f{};
    f.voices[Frame::Step] = { Event::Foot, 10.003, .1f, .1f, HapticKind::LedgeTick };
    f.voices[Frame::Motion] = { Event::Slide, 9, .1f, .1f, HapticKind::Slide, true };
    auto a = waves.Align(f, 10.020);
    assert(std::fabs(a.voices[Frame::Step].at - 10.020) < 1e-9 && a.voices[Frame::Motion].at == 9);
    a = waves.Align(f, 10.041);
    assert(std::fabs(a.voices[Frame::Step].at - 10.020) < 1e-9); // the second report goes on, it does not start again
    f.voices[Frame::Step].at = 10.050;
    assert(waves.Align(f, 10.045).voices[Frame::Step].at == 10.050); // a report that begins before the step
    f.voices[Frame::Step].at = 10.1;
    assert(waves.Align(f, 11).voices[Frame::Step].at == 10.1); // long over

    // A step starts the stream even when the worker wakes after its 20 ms.
    Frame g{};
    g.slot = 0;
    g.feel = Full;
    g.updated = 20.03;
    assert(!WaveDue(g, 20.03)); // nothing to feel
    g.voices[Frame::Step] = { Event::Foot, 20, .1f, .1f, HapticKind::LedgeTick };
    assert(g.voices[Frame::Step].Age(20.03) < 0 && WaveDue(g, 20) && WaveDue(g, 20.03) && !WaveDue(g, 20.051) && !WaveDue(g, 19.99));
    g.feel = Off;
    assert(!WaveDue(g, 20.03));
    g.feel = Full;
    g.slot = -1;
    assert(!WaveDue(g, 20.03));
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Loudness();
    Volume();
    Reports();
    Touchpad();
    Events();
    GunFiresAtTheClick();
    CableAudio();
    SpeakerWireBytes();
    std::puts("controller_test: all checks passed");
}
