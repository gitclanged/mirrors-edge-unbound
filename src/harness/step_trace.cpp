// Optional game-thread observation for fixed-step replay and evenness tests.
// Only log values passed to the render copy. Do not use during timing runs.
#include "../core/paths.h"
#include "step_trace.h"
#include "../core/script.h"
#include <cstdio>

namespace step_trace {
namespace {
using namespace engine62;
using ub::At;
ub::paths::Path file;
FILE* out;
float start, end;
int bone, picture;
void Ready() {
    ub::paths::Diagnostic(file, "StepTrace");
    if (!file[0]) return;
    start=ub::CfgFloat("Harness","StepFrom",4);
    end=ub::CfgFloat("Harness","StepTo",10);
    bone=ub::CfgInt("Harness","StepBone",0);
    ub::Shared().traceSteps=true;
}
UB_MODULE(step_trace,"StepTrace",nullptr,Ready,nullptr,nullptr);
}

void Picture(float time, float dt, int steps, float alpha, bool free, const View& view,
             int aim, int pending, void* pawn, void* input, double submission) {
    if (time>=end) {
        if (out) fclose(out);
        out=nullptr; ub::Shared().traceSteps=false;
        return;
    }
    if (time<start) return;
    if (!out) {
        out=_wfopen(file, L"w");
        if (!out) { ub::Shared().traceSteps=false; return; }
        fprintf(out,"id,game,dt,steps,alpha,free,x,y,z,pitch,yaw,aim,pending,state,mouse,pad,wall,world_ms\n");
    }
    fprintf(out,"%d,%.7f,%.9f,%d,%.7f,%d,%.6f,%.6f,%.6f,%d,%d,%d,%d,%u,%.5f,%.5f,%.8f,%.6f\n",
            ++picture,time,dt,steps,alpha,free,view.pos.x,view.pos.y,view.pos.z,view.rot.pitch,view.rot.yaw,
            angle(aim),pending,unsigned(At<uint8_t>(pawn,0x4FE)),At<float>(input,0x108),At<float>(input,0x114),
            ub::Now(),submission);
    if (picture%64==0) fflush(out);
}
void Component(void* c, const Matrix& transform, void* mesh, const Matrix* bones, int n) {
    if (!out) return;
    char name[256];
    ub::ObjectPath(mesh ? mesh : c,name,sizeof name);
    int index=bone>=0 && bone<n ? bone : 0;
    Vec v=transform.origin();
    if (bones && n) v=v+transform.rotate(bones[index].origin());
    fprintf(out,"%d,C,%d,%s,%d,%d,%.6f,%.6f,%.6f\n",picture,At<int>(c,4),name,n,index,v.x,v.y,v.z);
}
} // namespace step_trace
