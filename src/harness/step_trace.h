#pragma once
#include "../rate/engine62_pose.h"

namespace step_trace {
void Picture(float time, float dt, int steps, float alpha, bool free, const engine62::View& view,
             int aim, int pending, void* pawn, void* input, double submission);
void Component(void* c, const engine62::Matrix& transform, void* mesh, const engine62::Matrix* bones, int n);
} // namespace step_trace
