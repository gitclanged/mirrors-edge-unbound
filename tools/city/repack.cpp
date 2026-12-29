// repack <in.city> <out.pack>: makes the file for the game out of a prepared scene. For tests; the tool itself writes it at once.
#include "pack_file.h"
int wmain(int n, wchar_t** a) {
    if (n < 3) return printf("repack <in.city> <out.pack>\n"), 1;
    city::Scene s;
    if (!s.load(a[1])) return printf("cannot read %ls\n", a[1]), 2;
    return city::savePack(s, a[2]) ? 0 : 3;
}
