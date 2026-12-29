#pragma once
#include "engine62.h"

namespace engine62::scene {
void Begin(void* world, void* pawn);
void Finish(bool continuous);
void Clear(bool settle);
void Submit(const View& a, const View& b, const View& shown, float alpha);
void __fastcall ParticleCopy(void*,void*);
void __fastcall Primitive(void*,void*,void*);
void __fastcall Light(void*,void*,void*);
void __fastcall SkinGPU(void*,void*,int,void*,void*);
void __fastcall SkinCPU(void*,void*,int,void*,void*);
} // namespace engine62::scene
