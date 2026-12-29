// Test hook selection and the real timer / CSV path without executing game code.
#include "../src/harness/slow.cpp"
#include <cstring>
namespace {
int calls, hooks, buffers, scenes;
bool enabled;
int dispatched;
int __fastcall FakeExecute(void*) { ++dispatched; return 28; }
HRESULT WINAPI NewBuffer(void*, UINT n) {
    for (int i=0;i<100;++i) Us();
    ++buffers;
    return n==256 ? S_OK : E_FAIL;
}
void __fastcall Scene(void*, void*) {
    for (int i=0;i<100;++i) Us();
    ++scenes;
}
}
namespace ub {
ModuleReg::ModuleReg(Module*) {}
void CfgStr(const char*,const char*,const char*,char* out,size_t n) { strcpy_s(out,n,enabled ? "build/slow_flight_test" : ""); }
float CfgFloat(const char*,const char*,float d) { return d; }
bool CfgBool(const char*,const char*,bool d) { return d; }
bool PatchBytes(uintptr_t,const void*,const void*,size_t,const char*) { return false; }
bool HookFn(uintptr_t,void*,void**,const char*,size_t,const char*) { ++hooks; return true; }
bool HookSlot(uintptr_t,unsigned,uintptr_t,void*,void**,const char*) { ++hooks; return true; }
bool PatchCall(uintptr_t at, uintptr_t target, void* f, const char*) {
    if (at==0xAC2DE1 && target==0xABF650 && f==reinterpret_cast<void*>(Cleanup)) ++calls;
    return true;
}
void Log(const char*,...) {}
}
int main() {
    if (!Early() || calls || hooks) return 1;
    enabled=true;
    if (!Early() || !hooks || calls!=1 || !g_rows[0] || !g_rows[1]) return 2;
    if (strcmp(names[CLEANUP],"physics_cleanup") || strcmp(names[SCENE],"scene")) return 3;
    { Timer t(CLEANUP); for (int i=0;i<100;++i) Us(); }
    if (g_now[CLEANUP]<=0 || g_now[SUBMIT]) return 4;
    g_from=0;
    // Frame(0) uses a live world, so use the render side with a synthetic range.
    Frame(1,0,GAMECOLS);
    g_now[CLEANUP]=42;
    Frame(1,0,GAMECOLS);
    if (g_n[1]!=1 || g_rows[1][0].col[CLEANUP]!=42 || g_now[CLEANUP]!=0) return 5;
    Write(1,0,GAMECOLS,"synthetic");
    FILE* f=fopen("build/slow_flight_test_synthetic.csv","r");
    if (!f) return 6;
    char head[512], row[512];
    bool ok=fgets(head,sizeof head,f) && fgets(row,sizeof row,f)
        && strstr(head,",physics_submit,physics_cleanup\n") && strstr(row,",42.0\n");
    fclose(f); std::remove("build/slow_flight_test_synthetic.csv");
    using Buff = Call<BUFFERS,26,UINT>;
    Buff::o=NewBuffer;
    g_shared->render=0;
    if (Buff::Run(nullptr,256)!=S_OK || g_now[BUFFERS] || g_now[BUFFER_TIME]) return 7;
    g_shared->render=GetCurrentThreadId();
    if (Buff::Run(nullptr,256)!=S_OK || Buff::Run(nullptr,128)!=E_FAIL || buffers!=3) return 8;
    if (g_now[BUFFERS]!=2 || g_now[BUFFER_BYTES]!=384 || g_now[BUFFER_TIME]<=0) return 9;
    using Draw = Fn<SCENE,0,void>;
    Draw::o=Scene;
    g_shared->drawBegin=Ticks()-100;
    Draw::Run(nullptr,nullptr);
    float first=g_now[BEFORE_SCENE];
    Draw::Run(nullptr,nullptr);
    if (first<=0 || g_now[BEFORE_SCENE]!=first || scenes!=2) return 10;
    Frame(1,GAMECOLS,COLS);
    if (g_now[BUFFER_BYTES] || g_now[BEFORE_SCENE] || g_now[BUFFER_TIME]) return 11;
    commands::Meter meter{};
    for (unsigned i=1;i<=128;++i) meter.Add(i,(float)i);
    meter.Add(1,90); meter.Add(1,60); meter.Add(129,1); meter.Rank();
    if (meter.row.count!=131 || meter.row.overflow!=1 || meter.row.work!=8407) return 12;
    if (meter.row.top[0].table!=1 || meter.row.top[0].calls!=3 || meter.row.top[0].peak!=90 ||
        meter.row.top[1].total!=128 || meter.row.top[4].table!=125) return 13;
    uintptr_t fakeTable[]={0,(uintptr_t)FakeExecute};
    uintptr_t cmd[]={(uintptr_t)fakeTable,0};
    if (commands::Execute(cmd)!=28 || dispatched!=1 || commands::meter.row.count) return 14;
    commands::last=Us()-4;
    commands::active=true;
    if (commands::Execute(cmd)!=28 || dispatched!=2 || commands::meter.row.count!=1 ||
        commands::meter.row.next!=(unsigned)(uintptr_t)fakeTable || commands::meter.row.gap<3) return 15;
    commands::active=false;
    commands::Sample sample=commands::meter.row;
    g_n[1]=1;
    commands::rows=&sample;
    commands::Write();
    f=fopen("build/slow_flight_test_commands.csv","r");
    if (!f) return 16;
    ok=ok && fgets(head,sizeof head,f) && fgets(row,sizeof row,f) &&
        strstr(head,"n,overflow,work,idle,tail,cycles,begin,end,fence,gap,next,vt1") &&
        strstr(head,"vt5,n5,total5,peak5") && strstr(row,",1,0,");
    fclose(f); std::remove("build/slow_flight_test_commands.csv");
    std::remove("build/slow_flight_test_fences.csv");
    printf("slow: hooks off/on, timing, frame reset, CSV, buffer calls, first scene %s\n",ok?"pass":"FAIL");
    return !ok;
}
