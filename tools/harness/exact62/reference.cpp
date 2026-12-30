// The reference has no crash handler or user interface. Do not upgrade settings.
#include "core/core.h"
#include "ui/preset_upgrade.h"
namespace ub {
void LogCallers(uintptr_t) {}
namespace preset {
bool Included(const char*) { return false; }
bool Holds(bool,const char*) { return false; }
const char* Target(const char*,bool) { return nullptr; }
}
}
