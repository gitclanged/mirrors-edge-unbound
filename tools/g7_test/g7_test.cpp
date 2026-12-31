// Owner's interactive check. Use exactly the DLL's transport and decoder.
#define UB_G7_TOOL
#include "../../src/input/gamesir.cpp"
#include <conio.h>
#include <cmath>

namespace {
struct Cancelled {};
BOOL WINAPI Interrupt(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    stopping = true;
    SetEvent(control.Get());
    return TRUE;
}
int Key() {
    if (stopping) throw Cancelled{};
    if (!_kbhit()) return 0;
    int key = _getch();
    if (key == 0 || key == 224) { _getch(); return 0; }
    if (key == 27) throw Cancelled{};
    return key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key;
}
void Ask(const char* prompt, int expected = '\r') {
    std::puts(prompt);
    for (;;) {
        const int key = Key();
        if (key == expected) return;
        if (key) throw Cancelled{};
        Sleep(20);
    }
}

struct Display {
    enum Phase { Live, Rest, Finished } phase = Live;
    unsigned reports{}, samples{};
    double first{}, previous{}, rate{}, printed{}, begin{}, last{}, sum[3]{}, gravity{};
    bool Done() {
        const int key = Key();
        if (phase == Live && key == 'R' && first) {
            std::puts("\nMeasuring five seconds of drift. Keep the pad still.");
            phase = Rest;
        }
        return phase == Finished && key == '\r';
    }
    void Sample(const Reading& r, double now, double dt) {
        if (!first) {
            first = previous = now;
            std::puts("Try the five buttons and rotate the pad. Then lay it face up and press R to measure drift.");
            std::puts("L4 R4 L5 R5 Share     Hz        Gyro X/Y/Z (deg/s)        Accel X/Y/Z (g)");
        }
        if (now - previous >= 1) {
            rate = reports / (now - previous);
            previous = now;
            reports = 0;
        }
        ++reports;
        if (phase == Live && now - printed >= .05) {
            printed = now;
            using namespace ub::pad;
            std::printf("\r %d  %d  %d  %d   %d    %6.1f   %8.2f %8.2f %8.2f    %5.2f %5.2f %5.2f ",
                        !!(r.buttons & L4), !!(r.buttons & R4), !!(r.buttons & L5), !!(r.buttons & R5),
                        !!(r.buttons & Share), rate, r.dps[0], r.dps[1], r.dps[2], r.g[0], r.g[1], r.g[2]);
            std::fflush(stdout);
        }
        if (phase != Rest) return;
        if (!begin) begin = now;
        if (last && !dt) throw Failure{"A report gap interrupted the drift measurement."};
        last = now;
        ++samples;
        for (int i = 0; i < 3; ++i) sum[i] += r.dps[i];
        gravity += std::sqrt(r.g[0]*r.g[0] + r.g[1]*r.g[1] + r.g[2]*r.g[2]);
        const double seconds = now - begin;
        if (seconds < 5) return;
        std::printf("%u samples in %.2f s, %.2f Hz. Mean gyro drift X/Y/Z = %+.4f %+.4f %+.4f deg/s.\n",
                    samples, seconds, (samples-1) / seconds, sum[0]/samples, sum[1]/samples, sum[2]/samples);
        std::printf("Mean acceleration magnitude %.3f g (%.0f raw counts).\n", gravity/samples, gravity*8192/samples);
        std::puts("Press Enter to stop receiving reports and sending keep-alives.");
        phase = Finished;
    }
};

void Console() {
    std::puts("GameSir G7 Pro check. Close Nexus and all games first. Leave only one G7 Pro attached.");
    std::puts("Unplug and reconnect the USB cable or receiver to undo the switch. Esc cancels at prompts.");
    Ask("Press Enter to list USB identities and XInput slots. This step sends nothing.");
    console = GetForegroundWindow();
    Xbox xbox;
    auto roots = Devices();
    for (const auto& d : roots)
        std::printf("USB 3537:%04X  %s  %ls\n", d.pid, d.session ? "GIP" : d.pid == XInputProduct ? "XInput" : "unverified",
                    d.location.empty() ? L"(unknown port)" : d.location.c_str());
    if (!xbox.identify) std::puts("XInput slot identification is unavailable.");
    else for (int i = 0; i < XUSER_MAX_COUNT; ++i) {
        const auto c = xbox.Slot(i);
        if (c.base.Type) std::printf("XInput slot %d  %04X:%04X  revision %04X\n", i, c.vid, c.pid, c.version);
        else std::printf("XInput slot %d  empty or unidentified\n", i);
    }
    if (roots.size() != 1) throw Failure{"Exactly one recognized GameSir USB device is required."};
    auto& device = roots.front();
    if (device.location.empty()) throw Failure{"The physical USB port is unknown."};
    UsbWatch usb;
    auto confirm = [&] {
        usb.Update(0);
        if (usb.device != device || !InFront()) throw Failure{"The controller or foreground window changed."};
    };
    if (device.pid == XInputProduct) {
        if (!device.arrival || xbox.Target() < 0) throw Failure{"Cannot confirm the USB arrival and XInput slot. No switch sent."};
        std::puts("Switching uses five short rumble commands. The pad will disconnect and should return in Xbox One mode.");
        Ask("Press S to switch this G7 Pro once. Any other key cancels.", 'S');
        confirm();
        wanted = guarded = true;
        if (!Switch(xbox, usb, false)) throw Failure{"No switch sent. The device or foreground window changed."};
        device = usb.device;
    }
    if (!device.session) throw Failure{"This identity has no confirmed G7 Pro GIP channel."};
    std::printf("GIP device 3537:%04X on %ls.\n", device.pid, device.location.c_str());
    Ask("Press Enter to start live buttons, gyro, acceleration and report rate. Keep this window in front.");
    confirm();
    wanted = true;
    Session session;
    Display display;
    session.Stream(usb, display);
    if (display.phase != Display::Finished) throw Failure{"The controller or foreground window changed."};
}
} // namespace

int main() {
    control.Attach(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!control.IsValid()) { std::puts("Cannot create the stop event."); return 1; }
    SetConsoleCtrlHandler(Interrupt, TRUE);
    int result = 0;
    try { Console(); }
    catch (const Cancelled&) { std::puts("\nCancelled."); }
    catch (const Failure& e) {
        std::printf("\n%s (0x%08lX)\n", e.why, static_cast<unsigned long>(e.code));
        result = 1;
    }
    catch (...) { std::puts("\nCould not open the extra input channel."); result = 1; }
    std::puts("Stopped. Unplug and reconnect the USB cable or receiver to undo a switch.");
    return result;
}
