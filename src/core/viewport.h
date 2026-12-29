#pragma once
// Input and the replay blocker are mutually exclusive owners of the same two sites.
namespace ub::viewport {
struct FName { int index, number; };
using InputKey_t = int(__fastcall*)(void*, void*, void*, int, FName, int, float, int);
using InputAxis_t = int(__fastcall*)(void*, void*, void*, int, FName, float, float, int);
bool Install(InputKey_t key, InputAxis_t axis);
}
