#pragma once
#include "../core/core.h"
#include <cstring>

namespace ub {
// Practice and quick keys are set on startup. A live change of the photo
// key must respect both, including the default practice range.
inline std::atomic<bool> inPhoto{};
inline void* (*controllerPlay)(int action, bool checkFocus); // 0 query, 1 checkpoint, 2 reaction time
inline void* (*controllerLook)(); // game thread, PlayerInput when the player can look around
inline void (*suspendQuickKeys)(void* view);
inline void (*consoleOpened)(void* game); // discard the current story timer before any command runs
inline void (*resumeCounter)(); // render thread, on the first frame after a photo session
struct Shortcuts {
    static constexpr const char* fields[] = {"SaveKey","LoadKey","PreviousKey","NextKey","SlowKey"};
    static constexpr const char* defaults[] = {"F5","F6","F7","F8","F9"};
    static constexpr const char* quick[] = {"LastCheckpoint","RestartLevel","RestartTrial","HideHUD","Console","Mouse5","TiltLeft","TiltRight"};
    char hot[5][32]{};
    bool Reserved(const char* name, int before = 5) const {
        for (int i = 0; i < before; ++i)
            if (!_stricmp(name, hot[i]) || (before == 5 && !_stricmp(name,defaults[i]))) return true;
        return false;
    }
    bool ReservedForPhoto(const char* name) const {
        if (Reserved(name)) return true;
        for (auto key : quick) {
            char other[32];
            CfgStr("Keys",key,"0",other,sizeof other);
            if (!_stricmp(name,other)) return true;
        }
        return false;
    }
    void Read(bool report = false) {
        for (int i = 0; i < 5; ++i) {
            CfgStr("Practice",fields[i],defaults[i],hot[i],sizeof hot[i]);
            if (*hot[i] && strcmp(hot[i],"0") && Reserved(hot[i],i)) {
                if (report) Log("SKIP Practice: key in use %s=%s",fields[i],hot[i]);
                hot[i][0] = 0;
            }
        }
    }
};
}
