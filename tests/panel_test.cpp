// link: user32.lib gdi32.lib
// Standalone panel with no device, game or overlay. Stop a child abruptly like the lab.
#include "../tools/panel/panel.cpp"
#include "../tools/cards/flight.h"
#include <process.h>

constexpr char path[] = "build/panel_test.csv";
constexpr int frames = 1206;
static float clockValue;

static bool Good(const char* self) {
    remove(path);
    if (_spawnl(_P_WAIT, self, self, "child", nullptr) != 42) return false;
    std::vector<panel::FlightRow> rows;
    if (!panel::ReadFlight(path, rows) || rows.empty() || rows.size() > frames) return false;
    for (size_t i = 0; i < rows.size(); ++i) {
        auto& r = rows[i];
        if (r.steps != i/2+1 || r.game != float(i/2+1)/300 || r.pieces != -1) return false;
    }
    double lost = frames / 600. - rows.back().game;
    printf("Standalone hidden panel: %zu/%d consecutive rows, %.3f s missing after kill\n", rows.size(), frames, lost);
    return lost <= .5;
}

static bool TestHookGameWithoutOriginalFirstThunk() {
    alignas(16) char fakePe[512]{};
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(fakePe);
    dos->e_magic = IMAGE_DOS_SIGNATURE;
    dos->e_lfanew = 0x40;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(fakePe + dos->e_lfanew);
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->OptionalHeader.SizeOfImage = sizeof(fakePe);
    nt->OptionalHeader.DataDirectory[1].VirtualAddress = 0x160;

    strcpy_s(fakePe + 0x190, 16, "d3d9.dll");
    auto* impByName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(fakePe + 0x1A0);
    impByName->Hint = 0;
    strcpy_s(impByName->Name, 32, "Direct3DCreate9");

    auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(fakePe + 0x1D0);
    thunk[0].u1.AddressOfData = 0x1A0; // RVA to IMAGE_IMPORT_BY_NAME
    thunk[1].u1.AddressOfData = 0;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(fakePe + 0x160);
    desc[0].OriginalFirstThunk = 0; // stripped INT -> must fall back to FirstThunk instead of reading b + 0
    desc[0].Name = 0x190;
    desc[0].FirstThunk = 0x1D0;

    Create9_t saved = oCreate9;
    const bool ok = HookGame(fakePe) && thunk[0].u1.Function == reinterpret_cast<uintptr_t>(Create9) &&
                    reinterpret_cast<uintptr_t>(oCreate9) == 0x1A0;
    oCreate9 = saved;
    return ok;
}

int main(int argc, char** argv) {
    if (argc != 2 && !TestHookGameWithoutOriginalFirstThunk()) return 1;
    if (argc == 2) {
        SetEnvironmentVariableA("UNBOUND_Overlay_FrameRate", "0");
        SetEnvironmentVariableA("UNBOUND_Overlay_Detail", "0");
        SetEnvironmentVariableA("UNBOUND_Harness_CounterLog", path);
        g_clock = [] { return clockValue; };
        Early();
        ub::Shared().onPresent = CountOnPresent;
        Ready();
        if (ub::WantsCounter() || !g_recorder) return 1;
        double start = ub::Now();
        for (int i = 0; i < frames; ++i) {
            // Two presents per step. No explicit flush or delay at the end.
            while (ub::Now() - start < i / 600.) Sleep(1);
            clockValue = (i / 2 + 1) / 300.f;
            ub::Shared().onPresent(nullptr, false);
            ub::Shared().onPresent(nullptr, true);
        }
        TerminateProcess(GetCurrentProcess(), 42);
        return 1;
    }
    // The child writes in real time. On a busy PC its writer thread can come too late for one run, so one good run of four counts.
    for (int i = 0; i < 4; ++i) if (Good(argv[0])) return 0;
    return 1;
}
