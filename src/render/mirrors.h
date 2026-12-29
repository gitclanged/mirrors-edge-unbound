#pragma once

struct IDirect3DTexture9;

namespace ub {
// A unit world normal pointing out of the glass. dot(normal, point) = d.
// The bounds enclose the glass, independent of the projection volume.
struct MirrorPlane {
    float normal[3], d;
    float boxMin[3], boxMax[3];
};

// Register during scene setup. A negative id means unavailable. The picture
// is borrowed on the render thread for this main view only. Null means use
// the local still. The provider chooses at most one visible plane per view.
int AddMirror(const MirrorPlane&);
void ClearMirrors();
IDirect3DTexture9* MirrorPicture(int id);
} // namespace ub
