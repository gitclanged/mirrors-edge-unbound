#pragma once
namespace ub {
bool BlockRealInput();
void SendKey(void* client, void* viewport, int nameIndex, bool down);
void SendAxis(void* client, void* viewport, int nameIndex, float delta, float dt);
}
