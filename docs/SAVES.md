# Save backups

Choose **Options → UNBOUND → Interface → Back up saves**. With `[Saves] Backup=1`, Unbound checks for changes at startup and after
writes. Keep=10 retains the ten newest snapshots per file. A write identical
to the newest backup adds no copy. Set
Backup=0 to disable the worker and the warning. Restart after changing
either setting. Keep has a minimum of one.

Look in Documents\EA Games\Mirror's Edge\TdGame\Savefiles\Unbound Backups.
Each folder is named after the original .dat file. Standalone .profile files
use the same layout under TdGame\Profiles. Backups stay beside their source
so they follow redirected Documents folders. Allow about 87 MiB per full
save history. A second copy on another drive protects against drive loss.

## Restore by hand

1. Close the game and copy the current save somewhere safe.
2. Open the folder named for that save. Choose a .bak from before the problem.
   The largest filename in alphabetical order is the newest.
3. Copy it back into Savefiles under the exact original filename, including
   .dat. For a standalone profile, use Profiles and the original .profile name.
4. Start the game and check your progress. Keep the separate copy until
   you are sure. Unbound never restores or edits a live save.

## Checks and limits

A background thread creates a missing Savefiles folder, probes write access
with a temporary file, and watches for changes. A write problem gives one
message at a main or pause menu. Check free space, Windows controlled folder
access and OneDrive if you see it.

Synced OneDrive files work when their contents are available locally. The
worker skips online-only files, links and junctions. It waits for the file
size and write time to settle before opening a save for reading. The game
opens saves and profiles exclusively, so a new write that starts during
the short read can still conflict.

The 1.0.1.0 PC save checked here is a 9,134,256-byte version 3 container.
The worker verifies the directory checksum and each populated slot's length
and checksum. It also checks the profile checksum. Empty files, changed
formats and incomplete or damaged snapshots leave the previous copies alone.
A new copy is flushed and read back before publication under a fresh name.
The worker rotates only local copies named `ub-` followed by 16 uppercase
hexadecimal digits and `.bak` in that file's backup folder. It also cleans
up unfinished copies with the same name and a `.tmp` suffix. Keep personal
copies elsewhere.

The tests cover damage, truncation, duplicate writes, long Unicode paths,
clock rollback, simulated cloud attributes, changing file sizes, rotation,
a read-only save and one warning per session. Checksums cannot detect a
valid save with unwanted progress. Rapid successive writes may coalesce.
A write just before exit may be picked up on the next start. The game itself
can still fail to save. No automatic recovery is attempted.

In the isolated game, a startup backup and a file added after the main menu
opened both matched the original 9,134,256 bytes by SHA-256. A read-only
test file triggered the game's own message box. After OK the menu remained
usable without another warning. Actual controlled folder access, OneDrive
and an out-of-space drive were not tested.

Three alternating 10-second Escape flyby runs per configuration at
2560×1440 averaged 886 FPS with backups, offline trials and the test DLL
off and 880 FPS with all three on. The respective 1% lows were 247 and
264 FPS, mean frame times 1.13 and 1.14 ms, and mouse input to GPU completion
3.65 and 3.57 ms. These figures are provisional. The window lost focus
during startup and stayed in front during recording. Both groups had long
frames. The worker was watching for changes, with no save forced during
the timed interval. This comparison cannot isolate the cost of a write.
