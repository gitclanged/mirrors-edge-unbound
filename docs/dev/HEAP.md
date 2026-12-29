# The memory manager (`src/core/heap.cpp`, `[Core] FastHeap`)

The game sends every allocation through `FMallocThreadSafeProxy`: one lock for all threads, in front of `FMallocWindows`, which gives memory back to
Windows the moment a 64 KB page is empty. We replace the three functions of the proxy, Malloc `0x409BB0`, Realloc `0x409C30` and Free `0x409CB0`.
`[Core] FastHeap=1` (default `1`, `unbound.ini` only). `FastHeap=0` leaves the game's own manager in place. A change needs a restart.

## How it works
- A heap per thread, 64 KB pages, blocks of 41 sizes from 8 bytes to 32 KB (the game's own sizes, except that 12 becomes 16). Larger blocks come from
  Windows one by one.
- **The one rule:** a page is only touched by whoever holds the heap in `page->owner`. Everybody else pushes the block onto that heap's `remote` list with
  one compare-exchange. The list is only ever taken whole, so there is no ABA. A waiting block still counts as used, so its page cannot disappear, and
  heaps are never freed, so the push cannot hit dead memory. A page may move to another heap; a block that arrives at the old one is passed on.
- **A thread ends:** its heap is parked. Whoever frees a block of a parked heap does the bookkeeping on the spot, so a level loaded by one thread and freed
  by another goes back at once. The next new thread takes the heap over, and threads that need a page take the free ones from it. A page there may
  have no free block although it is still on the list of pages with room; it is skipped (taking it sent allocations to the original manager).
- **Nothing waits forever:** no thread spins on another one. There is one ordinary lock for page lists, re-entrant like the original's.

## What must stay true, and where it comes from
| | The original | Here |
|---|---|---|
| Blocks over 32 KB | fresh from Windows, so zero | a kept block is cleared before it is used again |
| Blocks of an empty page | page went back to Windows, so the next blocks are zero | an empty page starts over and clears what was used |
| Realloc | small: stays while the size class fits. Large: stays while at least two thirds used | the same |
| `Malloc(0)`, `Realloc(null, n)`, `Realloc(p, 0)`, `Free(null)` | valid block, Malloc, Free, nothing | the same |
| Alignment | ignored; sizes from 16 up are 16-aligned | 16 for sizes from 16 up and when asked for, more when asked for |
| `GetLastError` | not changed | not changed (`TlsGetValue` would reset it, so the slot is read directly) |
| No memory | crash for small, null for large | drops the reserves and tries again, then lends a larger free block, then asks the original manager |

- Blocks of the original manager stay with it for life, also through Realloc. Ours are never handed to it.
- Nothing calls `FMallocWindows` past the proxy: the only references to both are in their vtables (`0x1A95BC4`, `0x1A95A3C`) and constructors.
- The other functions of the vtable do nothing in this build: statistics and HeapCheck return constants, DUMPALLOCS prints nothing, PhysicalAlloc
  (`0x408C90`) returns null and PhysicalFree (`0x408CA0`) is empty. They never look at a block.
- Thread end callbacks that run after ours still may allocate: that thread then uses the original manager.
- Process exit: Windows kills the other threads first, wherever they are. Our callback then does nothing.

## Memory use
- Kept for reuse: at most 16 MB of pages and 16 MB of large blocks. When less than 384 MB of addresses are left the reserves are given back (a page reserve
  of 1 MB stays) until 512 MB are free again. That is for the sake of graphics, sound and physics, which cannot ask us.
- At most one empty page per size and thread: 2.6 MB per running thread if it uses every size.
- Pages with a single living block stay, as in the original.
- **Known limit:** what other threads give back to a thread that lives but never allocates again waits until it does. The game's game, render and physics
  threads all allocate all the time.
- `TerminateThread` (the game uses it when a thread does not stop in time) leaves that heap unused for good, and if the thread held the page lock the game
  stops, the same as with the original lock.
- A thread beyond 256 at the same time uses the original manager.

## Log lines
- `heap: 256 MB held, 2300 MB of addresses left`: once for every further 128 MB.
- `heap: only 380 MB of addresses left, keeping no reserve`
- `heap: OUT OF MEMORY, Windows refused ...`: the first time only. What follows is a crash like the original's, or an operation that failed.
- `heap: block ... was given back twice, ignored`: a bug in the game or in one of our modules.

## Tested (`tests/heap_test.cpp`, about 12 seconds)
Every block is filled and checked in full. 8 threads with four of them replaced every few milliseconds (about 4,700 threads, 25 million operations), the
same on 48 blocks only (about 27,000 threads), a loader thread that ends with 185 MB, allocations in thread end callbacks before and after ours, an address
space with 48 MB left until Windows refuses, and 25 processes that exit in the middle of it. Also 316 threads at once, 60 more than there are
heaps. At the end no memory may be missing, and while there is memory and a free heap nothing may reach the original manager.

The first version of this allocator (GT1, never released) failed the same kind of test: it crashed in 3 of 3 storms (a page could be recycled while its
thread was ending), hung 2 and crashed 5 of 25 process exits, handed its own block to the original manager when a Realloc failed, returned old contents in
large blocks, and reset `GetLastError`.

| ns for one Malloc and Free (Ryzen 7950X3D) | one lock | first version | now |
|---|---:|---:|---:|
| one thread, page in use | 22 | 6.8 | 6.8 |
| one thread, page otherwise empty | 22 | 7.1 | 9.7 |
| two threads at once | 119 to 164 | 17 | 12 to 17 |
| the other thread frees | 79 to 107 | 40 | 30 to 44 |
| 50 KB block | 14,000 (Windows) | | 360 |

"One lock" is a stand-in of the same design, not the game's own code.

The game's own code was tried too: its allocator loaded from the program file into a test process, hooked the same way and called through its vtable.
All size classes from 13 bytes to 32 KB are the same. 300,000 operations on a mix of 20,000 blocks from before the hooks and new ones damaged nothing.
One thread 26 -> 10 ns, two threads 186 -> 30 ns, a 50 KB block 3,300 -> 360 ns.
