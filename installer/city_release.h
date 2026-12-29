// Only the release build of the standalone city tool uses this forced include.
// Its getenv calls are lab controls (map count, free space, verbosity and pane
// width). Shipped builds always use the defaults and the real free space.
#pragma once
#include <cstdlib>
inline char* CityDefault() { return nullptr; }
#define getenv(name) CityDefault()
