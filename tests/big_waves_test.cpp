// Music that OpenAL plays straight from the game's array: who owns the memory, and when it is freed.
#include "../src/sound/big_waves.h"
#include <cstdio>
using namespace sound;
static int fails;
static void Check(const char* what, bool ok) { if (!ok) { ++fails; printf("FAIL %s\n", what); } }
int main() {
    constexpr int big = 5821648; char pcm[4][8]; std::vector<void*> freed; auto free = [&](void* p) { freed.push_back(p); };
    auto good = [] { return true; }; auto bad = [] { return false; };
    { BigWaves w; WaveArray a{ pcm[0], big, big };
      Check("taken", w.Take(7, pcm[0], big, &a, good) && !a.data && !a.max && a.num == big && w.Count() == 1);
      w.Step(100, free); Check("kept while it plays", freed.empty());
      w.Deleted(8, 100); w.Step(200, free); Check("another buffer changes nothing", freed.empty());
      w.Deleted(7, 200); w.Step(200.5, free); Check("the mixer gets its time", freed.empty() && w.Count() == 1);
      w.Step(201.1, free); Check("then freed once", freed.size() == 1 && freed[0] == pcm[0] && !w.Count()); w.Step(300, free); Check("not twice", freed.size() == 1); }
    freed.clear();
    { BigWaves w; WaveArray a{ pcm[0], big, big };
      Check("OpenAL refuses: the game keeps it", !w.Take(7, pcm[0], big, &a, bad) && a.data == pcm[0] && a.max == big && !w.Count());
      Check("small", !w.Take(7, pcm[0], 1000, &a, good)); Check("no wave", !w.Take(7, pcm[0], big, nullptr, good));
      Check("other data", !w.Take(7, pcm[1], big, &a, good)); Check("other size", !w.Take(7, pcm[0], big - 4, &a, good));
      a.max = 0; Check("memory of someone else", !w.Take(7, pcm[0], big, &a, good) && a.data == pcm[0]); Check("no buffer", !w.Take(0, pcm[0], big, &a, good)); }
    { BigWaves w; WaveArray a{ pcm[0], big, big }, b{ pcm[1], big, big + 100 };
      w.Take(7, pcm[0], big, &a, good); Check("a buffer that is still held", !w.Take(7, pcm[1], big, &b, good) && b.data == pcm[1]);
      w.Deleted(7, 5); Check("OpenAL gives the number out again", w.Take(7, pcm[1], big, &b, good) && w.Count() == 2);
      w.Step(6.5, free); Check("only the old one goes", freed.size() == 1 && freed[0] == pcm[0] && w.Count() == 1);
      w.Deleted(7, 7); w.Step(3, free); Check("a clock that jumps back does not keep it for ever", freed.size() == 2); }
    freed.clear();
    { BigWaves w; for (int i = 0; i < 4; ++i) { WaveArray a{ pcm[i], big, big }; Check("four pieces", w.Take(i + 1, pcm[i], big, &a, good)); } w.Deleted(2, 1); w.All(free); Check("device closed: all of them, once", freed.size() == 4 && !w.Count()); w.All(free); Check("again: nothing", freed.size() == 4); }
    printf("big_waves: %d failures\n", fails); return fails != 0;
}
