#pragma once
#include <atomic>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
namespace city {
// f(0) ... f(n-1) on up to eight threads, the caller being one of them. An exception in any of them comes out here when all have stopped.
inline void parallel(size_t n, const std::function<void(size_t)>& f) {
    std::atomic<size_t> next = 0;
    std::exception_ptr failed;
    std::once_flag once;
    auto run = [&] {
        try { for (size_t i; (i = next++) < n;) f(i); }
        catch (...) { next = n; std::call_once(once, [&] { failed = std::current_exception(); }); }
    };
    {
        std::vector<std::jthread> t;
        for (unsigned k = 1; k < std::min(8u, std::max(1u, std::thread::hardware_concurrency())); ++k) t.emplace_back(run);
        run();
    }
    if (failed) std::rethrow_exception(failed);
}
} // namespace city
