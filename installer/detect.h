#pragma once
#include "../src/core/parts.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ub_inst {

struct DetectedGame {
    std::wstring rootDir; // Game root folder (parent of Binaries\)
    std::wstring source;  // "Steam", "GOG", "EA", "Common"
};

struct GameInspection {
    unsigned     parts = ub::parts::Players;
    std::wstring gameRoot;
    std::wstring binariesDir;
    std::wstring exePath;

    bool         exeFound = false;
    uint64_t     exeSize = 0;
    std::string  exeSha256;
    bool         exeVerified = false;
    std::wstring exeStatusText;

    bool         unboundInstalled = false;
    bool         interruptedInstall = false;
    std::wstring installedVersion;

    std::vector<std::wstring> modNotes;
    bool         physxLocalPresent = false;

    bool         gameRunning = false;
    bool         needsAdmin = false;
};

// Accepts either the game root or its Binaries folder; returns normalized game root.
std::wstring ResolveGameRoot(const std::wstring& userChosenDir);

// Discovers Mirror's Edge installations via Steam libraryfolders.vdf (app 17410),
// GOG registry entries, EA/Origin registry entries, and common paths.
std::vector<DetectedGame> DiscoverGames();

// Inspects a game folder without modifying any files (except a brief write probe).
GameInspection InspectGameFolder(const std::wstring& dir);

} // namespace ub_inst
