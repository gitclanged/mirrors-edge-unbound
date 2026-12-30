#pragma once
#include <atomic>

namespace supersampling {
// Both modules belong to SceneScale's part. Supersampling offers its hooks
// first, SceneScale installs them only if its whole route is compatible.
inline bool (*install)();
inline bool enabled;
inline std::atomic<int> percent{100};   // only publish after every target is ready
inline thread_local bool resolving;     // only around the tagged main view's RenderFinish
}
