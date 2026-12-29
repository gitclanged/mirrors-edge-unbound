#pragma once
#include <d3d9.h>
// Called with the finished picture right before it is shown, in this order. Each returns at once when it is switched off.
namespace ub {
void SaveShot(IDirect3DDevice9* d, IDirect3DSurface9* picture);        // src/harness/shot.cpp
void DrawCounter(IDirect3DDevice9* d, IDirect3DSurface9* picture);     // src/ui/counter.cpp
bool WantsShots(); bool WantsCounter();
}
