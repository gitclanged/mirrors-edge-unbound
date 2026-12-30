# Loading Mirror's Edge 1.0.1.0

The largest reproducible startup cost here is controller detection. The original x86 classifier took **1,259 ms** for the five attached controllers. Asking the same WMI provider for just the device ID took **213 ms** with all five decisions unchanged. This is an offline measurement. The game has not been run with these changes.

[FastLoad](../../src/core/fast_load.cpp) works on the threads already doing the work. It creates no worker, changes no wait, input polling, frame budget or presentation call, and queues no frames. Installation checks the original instructions and targets. WMI, file reads and the engine table check happen outside module installation.

## Settings and rollback

Each setting goes under **[FastLoad]**. Restart after changing one. The environment override is `UNBOUND_FastLoad_<name>`. Set `UNBOUND_Modules_FastLoad=0` to remove every hook including measurement.

| Name | Default | Scope |
|---|---|---|
| ControllerQuery | 1 | Select only DeviceID in the existing controller probe |
| ReadAhead | 1 | Coalesce sequential small reads in the synchronous disk archive during startup |
| ShaderCRC | 1 | Speed up four variable-length shader hash sites during startup |
| LogTimes | 1 | Measure the same sites even with optimizations disabled, for comparisons |

The install line gives the active options and number of CRC sites (expect 4/4). With LogTimes, one summary line reports milliseconds from Windows process creation to first engine tick, first map world and running level. First world is the call at 0xEC9789 just after the store to GWorld, falling back to the first post-tick observation. Running means the first post-tick with WorldInfo.TimeSeconds greater than one. This can be a menu world if launched to the menu. Process age comes from GetProcessTimes and the system clock, with QPC differences for earlier events. A system clock adjustment can shift all three. An external profiler starts its stopwatch before the Steam launch and `tools/lab.py` sleeps three seconds after detecting the process. **Compare deltas, since the clocks have different origins.**

For a control run use ControllerQuery=0, ReadAhead=0, ShaderCRC=0 and LogTimes=1 and compare the two log lines.

## Measurements outside the game

Ryzen 7950X3D, Windows, x86 MSVC /O2. [fast_load_test.cpp](../../tests/fast_load_test.cpp) reads fingerprinted ranges of the backup executable into private memory. It reconnects local calls and imports, then makes the code read-only and executable. It never starts the game. CRC and archive times are medians of three pairs in test.bat. The optional WMI run is separate.

| Work | Original | FastLoad | Result |
|---|---:|---:|---|
| Full WMI enumeration, median of three | 260.590 ms | 45.576 ms | Same 383 DeviceIDs including multiplicity each time |
| Engine classifier on five attached controllers, one pass | 1,258.855 ms | 213.166 ms | Same ordered results, five matches |
| 8 MiB of 4 KiB keys, including counters on the fast side | 12.703 ms | 3.173 ms | Same final CRC |
| 8 MiB + 71 bytes, 64-byte requests, warm file | 13.492 ms | 1.890 ms | 8,193 to 266 measured process reads, identical bytes |

Run test.bat with UNBOUND_PYTHON pointing to Python and UNBOUND_EXE to the backup. To repeat the two device tests set `UNBOUND_TEST_WMI=1` just for `build\tests\fast_load_test.exe`. This enumerates attached DirectInput 8W controllers through the system DLL without opening or acquiring devices. Keep hardware stable while comparing the two enumerations. No IDs are logged. The usual suite omits this hardware-dependent check.

## What the startup trace shows

Times here are the supplied load_timeline.txt stopwatch. profile_load.txt is a different run, with gaps between samples. Its inclusive stack scan can include stale return addresses. GetProcessIoCounters counts operations across the whole process, including warm hits, and gives neither file paths nor call stacks. The anomalous first CPU percentage includes time before the first sample.

### 5.7 to 7.2 s, synchronous reads and shader keys

The six samples ending at 5.80 through 6.43 show 119.2 MB in 112,179 reads, about 1,063 bytes per operation. Through 7.18 the total since 5.80 is 154.5 MB in 114,838 operations. The first profile slice has 17.9% self in the engine CRC, 48% in ntdll and shader cache loading on the stack. The synchronous archive has the right buffer size, read path and sample addresses. FastHeap already bypasses the original allocation lock. The offline read delta scaled to 112,179 similar reads would be **about 159 ms** if they are sequential small requests. This does not explain all of ntdll. In particular 6.81 and 6.93 show CPU activity with zero reads. The supplied profile cannot split kernel I/O, lock contention and yields inside ntdll. Compare refill timing and counts first, then use a CPU and file I/O trace with native stacks to attribute the residual.

**Archive mechanics.** The only direct constructor call at 0x112986A creates the Windows file reader at vtable 0x1CCED08. Both ANSI and wide factory paths at 0x1129750 open existing files for GENERIC_READ with only FILE_SHARE_READ. Existing or new writers conflict with this handle. The writer, movie, independent async reader and DXVK file APIs stay separate. The reader is general purpose, so even a non-package file can qualify if it is a regular disk file at least 31 KiB and fits a signed 32-bit size.

* The factory originally requests 0x49C bytes. At 0x1129834 ECX holds the allocator and ESI the handle. The new call takes those in ECX and EDX and returns the pointer in EAX. It invokes the same allocator slot +4 with alignment 8, RET 8. The 0x9C-byte header stays intact. Up to 64 readers get a 31 KiB trailing buffer, still within the 32 KiB heap class. A full registry or null allocation falls back to the original size.
* Stock Serialize (0x1127760, slot +4) calls 0x1127610 at 0x11277B2 with ECX = reader, position and INT_MAX on the stack, RET 8. It consumes the buffer using base + count minus position. The outer loop reloads its state after the call. The first fill after open or seek stays at stock size. Only a consumed sequential buffer may grow. Offset 0x8C is the recorded file size, 0x90 logical position, 0x94 base, 0x98 count. The handle at 0x74 advances to the end of the fill. Requests of at least 1 KiB on an empty buffer still reach direct ReadFile at 0x1127865.
* Seek (0x11276F0, RET 4) resets position, base and count. No cache follows a handle across seek or reopen. Reads are clamped at EOF. On a failed or short speculative read, seek back through the engine and retry at stock size. Seek failure or a second read failure follows the engine error flag and diagnostics. Tests cover a short trailing request, an overstated file length, writer exclusion, 12,000 mixed reads and seeks, registry saturation and disabled growth after ready. Random access after two small reads may waste up to 30 KiB. Cold media and physical I/O errors need live verification.
* The deleting destructor calls 0x1128490 via 0x1129E73 with ECX = reader and plain RET. Registration ends before the stock destructor and free. Only the owning thread accesses each reader's data, as before. Shared pointer slots use atomic reservation and publication. A lookup compares identity without dereferencing another reader. No cache pages or handles are retained separately. Growth stops at engine ready. A surviving reader keeps its own allocation until destruction, so the log reports the number still live at running. Even if all survive, total buffer allocations are at most 2 MiB rounded to size class. No foreign thread frees or resizes a live archive.

**CRC.** The game builds the non-reflected table at 0x1112DB0. Check the original builder and checksum function and compare all 256 engine entries on first use. Until they match, delegate to the game and count fallbacks. Eight compile-time rows use byte-swapped state so unaligned little-endian loads need no word reversal in the loop. Tests run the actual table builder and CRC with varied seeds, alignments, tails and nonpositive lengths, including a table mismatch check.

The four E8 sites at 0xB1CA4E, 0xB1D1A8, 0xB1D467 and 0xB23FDC pass data, variable size and seed by cdecl, consume EAX and clean 12 bytes in the caller. They cover the key helper, lookup, insert and rehash. This leaves 0x10DC4D0 itself untouched for FastDraw's engine-ready hook. The wrappers delegate there after ready. Tables are immutable, registration flags and counters atomic, and only the game thread records milestones. **About 134 ms per profiled second** is the estimate if those keys cover the entire 17.9% and behave like the 4 KiB benchmark. The log gives real counts, bytes and timings. Other CRC callers remain unchanged.

### 7.3 to 8.9 s, controller enumeration

Across the samples ending 7.31 through 8.82 only three reads occur. The busy render thread loops in 0xB30740, polling the command queue and yielding via 0x10ED040. The main thread has 82% win32u self in one slice. The coherent call chain is GameEngine initialization → WindowsClient::Init (0x418AF0) → DirectInput EnumDevices at 0x419361 → callback 0x418450 → 0x4184AF → 0x416CD0. The callback and classifier appear in 76% of the main-thread stacks. The isolated classifier timing above corroborates the stack attribution. It does not assign the entire wall interval or every win32u sample to WMI.

The callback passes the product GUID at instance +0x14 by cdecl, plain RET, caller adds four and tests EAX. For every new controller, the game connects to root\cimv2, enumerates every Win32_PNPEntity property and reads only DeviceID in batches of 20. At 0x416DCF the existing five-argument COM call (including this, stdcall RET 0x14) becomes a synchronous WQL query selecting only DeviceID. Allocation or query failure falls back to the original CreateInstanceEnum. The original Next, IG_, VID_, PID_ checks, COM cleanup, duplicate logic and joystick slot handling remain. No cross-device snapshot goes stale. Provider differences, especially a later Next failure, are a compatibility risk. Expected gain on this setup is on the order of one second. With no enumerated pads the gain is zero.

The proxy forwards DirectInput, mouse.cpp hooks CreateDevice for the system mouse, and input.cpp intercepts XInput state and vibration. None replaces EnumDevices. The startup switches skip splash and intro movies. Renderer selection and device calls in backend.cpp and precision.cpp, the monitor watcher in hdr.cpp, and core worker setup do not implement this probe. A one-second retry in 0xB2B870 requires a failed shader-cache open and occurs earlier. No evidence ties the observed controller stack to a fixed delay, movie or device reset. Keep the render thread and message pump intact.

### 9.0 to 10.7 s, packages, decompression and streaming

The samples ending 9.20 through 10.48 total 129.4 MB in 3,264 reads, about 40 KB each. Name map serialization (0x1119D10), loader creation (0x111D5E0), deadline checks (0x1118410) and package headers (0x111F580) have game-thread self samples. Async work also waits for data. 0x112C5A0 requests at least 128 KiB for uncompressed ranges unless limited by EOF, or current and next compressed ranges via 0x112C4B0. 0x112C700 yields until the requested range and completion counter are ready. 0x112BA90 can defer export creation. 0x112E210 explicitly flushes with no time limit. The existing [loading budget](../../src/rate/loading.cpp) leaves this flush and startup intact.

* Thread entry **0x1126960 is a queued worker**, calling 0x1126610. The loop waits for a task, invokes its work and completion slots, then returns to the pool. 0x11267B0 is a general runnable entry. The thread start alone cannot identify all time as loading or decompression.
* The I/O runnable at 0x112F270 selects a request at 0x112F33B. The Windows vtable at 0x1A95F08 has +0x3C = 0x1131DC0, which simply returns index zero. The append path 0x112D9C0 → 0x112D2F0 and removal at 0x112F363 explain why raising a priority threshold alone cannot move a package ahead of queued mips here. Texture requests from 0xC050C0 use the same I/O system, slots +8 and +0xC. Cancellation and completion counters depend on request identity and lifetime. Avoid reordering or starving texture requests during movement. FastTick and Smooth already control scan cadence and volume.
* Disassembly matters at 0x112BD80. The decompiler loses the valid compressed path. The runnable dispatches there at 0x112F4BE. The loop constructs one job at 0x112C02B, queues it at 0x112C048, reads the next compressed block into the other buffer at 0x112C0A0, then waits at 0x112C0B3 and deletes the job before looping. Job table 0x1CD2CE0 has work at 0x117A400, completion at 0x117A580 and wait at 0x117A3B0. The decode goes through 0x10DE310 and 0x10DE2C0 to 0x1593CC0 for LZO. The separate synchronous compressed archive loop at 0x115FBC0 reuses one input buffer.
* Independent blocks could use more cores, but the current handoff overlaps one decode with the next read. More outstanding decodes require distinct input lifetimes, checked nonoverlapping output ranges, initialization ordering, and joining every job before signaling completion or freeing buffers on error or cancellation. The profile does not measure time waiting specifically for LZO. Measure the submit-to-wait and wait-to-return intervals, queue depths and free address space on four and eight cores first. No worker, completion or priority change here.

Directory search at 0x112B440 runs 0x1129BE0 on two path translations and merges results. That routine filters files and directories and skips dot entries with FindFirstFile/FindNextFile. No measured hot directory walk in these slices. Merging or caching listings can change user override order or hide newly written files. On travel, keep the same flush and streaming semantics. A story checkpoint restart has a scripted half-second fade and timer in TdSPGame, a Dead transition and stats restore. TdSPStoryGame.ResetLevel also requests script-level reload and removes bots. Those timings and gameplay state are intentional. No evidence here measures a second chapter or checkpoint load.

### Tiny reads and the later DXVK work

The 8.94 and 9.07 samples together have 23,235 operations for 1.5 MB. The 10.60 and 10.98 samples alone have 51,055 operations for 4.7 MB. There is a concrete source outside UE3. In the shipped DXVK source, src/dxvk/dxvk_shader_cache.cpp lines 201, 275, 325, 350, 369 and 452 deserialize the lookup table, binary IR and metadata field by field. src/util/util_file.cpp lines 60 and 116 seek and issue ReadFile for each nonempty field. These are independent of the game's ReadFile import.

The available MirrorsEdge_d3d9.log reports DXVK 3.2.1, 672 cached shaders, graphics pipeline libraries and eight compiler threads. The matching local cache format has 672 records of 97 bytes plus an 11-byte header. Walking the local metadata lengths offline gives **4,707 lookup reads and 58,754 binary/metadata reads** for one complete pass over 4,050,726 binary bytes, of which 263,221 are metadata. This is a count from the format. Exact attribution in the profiled process requires a path-filtered trace of the .dxvk.lut and .dxvk.bin files. A separate DXVK change could read the table and each contiguous IR + metadata record once into bounded storage, validating all lengths and checksums before parsing. It needs its own build and cache corruption tests.

The IR cache is warm in that log. It defaults to %LOCALAPPDATA%\dxvk or DXVK_SHADER_CACHE_PATH and checks the DXVK version. Native Vulkan pipelines are different. Workers in dxvk_pipemanager.cpp still compile and link libraries. dxvk_graphics.cpp and dxvk_shader.cpp pass VK_NULL_HANDLE for the pipeline cache on the relevant calls. A driver cache can help, but this single trace cannot prove a second-run driver hit. Keep the cache directory writable and stable, DXVK/driver versions and graphics settings identical, driver caching enabled, and let the process exit normally. Compare two launches with the same cache, DXVK log, compiler CPU and hitches. At 11.11 the world clock is already 0.37 s, so worker CPU overlaps play. Do not add a startup barrier.

## Live verification still required

1. Use an isolated 2560×1440 Vulkan Escape_p ChaseFlyby launch with the same drivers, eight-core affinity, warm file and shader caches, focus, settings, controllers and scene. Compare alternating control and single-option runs, then combined runs. Record the summary, total process reads, ready, world and running times. Check zero unexpected fallbacks and live reader count. Repeat on four cores and Intel.
2. Compare no controller, multiple XInput and legacy DirectInput devices, controller prompts, rumble, hotplug, mouse and keyboard. Check the same classification count and successful projections. Use ControllerQuery off as the control for a device setup failure.
3. Check startup and travel with both FastHeap and FastDraw independently on and off. Compare shader output, opening and restarting a chapter, checkpoint state, texture sharpness while turning and memory after each load. Compare cold media separately.
4. Measure the same 11–20 s scene for average FPS, 1% low, frame time and input delay before and after.

## The restart after a death stands still for one second
Reproduced across three deaths, 1,002 ms each: the game thread is in the game's own `Sleep(1.0)`, called at 0x011C6471 in 0x011C6360
(stops all sounds, waits for the render thread, sleeps a second, then clears the world for the checkpoint). It is in the original too and does not depend on the
frame rate or on the renderer.

Purpose: right before it, the function cancels every texture that is being loaded (0xC060C0 for each Texture2D whose status at +0xF4 is above 1) and flushes the
render thread. The reads from the disk that were already under way are not waited for anywhere, the second covers them. The status is 2 plus the number of open
reads (0xC04BF0 takes the cancelled ones off, 0xC06B40 finalises at 2). `src/core/quick_restart.cpp` replaces the call: it waits until no texture has more than 2,
at most as long as the original. `[Core] QuickRestart=1` (default `1`, `unbound.ini` only, restart required; `0` brings the second back).

Measured in-game: standstill per restart 1.00 s before; after it no picture longer than about 0.15 s, which is the rest of the restart. 42 deaths in ten
chapters, some 4.5 s apart, no crash and no new dump. In all 42 no texture was being read any more, so the wait itself (about 1 ms,
the walk over all objects) has only been proved in `quick_restart_test`, not in the game. `src/phys/debris.cpp` (`HookReload`) also hooks `0x011C6360` so lying and flying debris pieces clear on a checkpoint restart ([DEBRIS.md](DEBRIS.md)).
