#include "scene_targets.h"
#include "smoothing.h"

bool ub::fsrActive = false;

namespace supersampling {
// This call belongs to exactly one of SceneScale and the temporal experiment.
// PatchCall checks its original target before writing anything.
bool InstallViews(void* callback) {
    return ub::PatchCall(0xCE6CDC, 0xCE32F0, callback, "Scene begin views");
}

// The profiler and the temporal fallback observe the same boundary. Install
// one checked detour. Chain observers only at startup, before any draws.
using PostFn = unsigned(__fastcall*)(void*, void*, unsigned, unsigned);
static PostFn post;
static unsigned __fastcall Post(void* renderer, void* edx, unsigned group, unsigned pre) {
    return post(renderer, edx, group, pre);
}
bool InstallPost(void* callback, void** original) {
    if (post) {
        *original = reinterpret_cast<void*>(post);
    } else if (!ub::HookFn(0xCD9DD0, (void*)Post, original, "\x83\xEC\x10\x55\x57\x33\xFF\x8B\xE9",
                           9, "Scene post-processing")) return false;
    post = reinterpret_cast<PostFn>(callback);
    return true;
}
} // namespace supersampling
