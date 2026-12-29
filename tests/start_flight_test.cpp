// Actual Start module with a synthetic x86 world. Do not start a process.
#include "../src/core/script.h"
#include <cstdio>
#include <cstring>

namespace {
char world[128], level[128], fake_wi[4096], engine[1024], fake_lp[128], fake_pc[1024], fake_part[128];
char *worldptr = world, *engineptr = engine, *player = fake_lp, *actor = fake_wi, *one = fake_part;
bool checkFlyby;
const char *fake_path = "Escape_p.TheWorld", *url = "";
int fake_ready, failures, checks;
void Test(bool b, const char* msg) {
    ++checks;
    if (!b) { ++failures; printf("FAIL %s\n",msg); }
}
}
namespace ub {
template<class T> T& SyntheticGlobal(uintptr_t address) {
    if (address==0x1FFBCA4) return *reinterpret_cast<T*>(&worldptr);
    if (address==0x1FF8B20) return *reinterpret_cast<T*>(&engineptr);
    ++failures; static T unused{}; return unused;
}
ModuleReg::ModuleReg(Module*) {}
void CfgStr(const char*,const char*,const char*,char* dest,size_t n) { strcpy_s(dest,n,url); }
bool CfgBool(const char*,const char* key,bool fallback) { return !strcmp(key,"CheckFlyby") ? checkFlyby : fallback; }
void SendKey(void*,void*,int,bool) { ++failures; }
int FieldOffset(void*,const char* key) { return !strcmp(key,"Pawn") ? 0xC0 : -1; }
void ObjectPath(const void*,char* out,size_t cap) { strcpy_s(out,cap,fake_path); }
void Log(const char* fmt,...) {
    if (strstr(fmt,"start: ready, ") && strstr(fmt,"flyby")) ++fake_ready;
}
}
#define Global SyntheticGlobal
#include "../src/harness/start.cpp"
#undef Global
int main() {
    using ub::At;
    static_assert(sizeof(void*)==4);
    Test(!Early(),"disabled by default");
    checkFlyby=true;
    url="Edge_p";
    Test(Early() && !g_flyby && g_url[0],"explicit Start URL takes priority");
    url="";
    g_url[0]=0;
    Test(Early() && g_flyby,"opt in");
    At<char*>(world,0x50)=level;
    At<char**>(level,0x3C)=&actor;
    At<int>(engine,0x2C0)=1;
    At<char**>(engine,0x2BC)=&player;
    At<char*>(fake_lp,0x40)=fake_pc;
    At<char**>(fake_wi,0xBEC)=&one;
    At<int>(fake_wi,0xBF0)=1;
    At<unsigned>(fake_part,0x60)=0x181;
    At<void*>(fake_part,0x44)=fake_part;
    At<uint8_t>(fake_pc,0x2FD)=1; // movement intentionally blocked
    At<void*>(fake_pc,0xC0)=fake_pc;
    At<float>(fake_wi,0xC34)=7;
    Tick(1);
    Test(!fake_ready,"ignore opening");
    At<float>(fake_wi,0xC34)=9;
    At<void*>(fake_pc,0xC0)=nullptr;
    Tick(1);
    Test(!fake_ready,"pawn required");
    At<void*>(fake_pc,0xC0)=fake_pc;
    Test(!ub::LevelReady() && ub::LevelReady(true),"normal movement gate unchanged");
    At<void*>(fake_part,0x44)=nullptr;
    Tick(1);
    Test(!fake_ready,"requested but unloaded");
    At<void*>(fake_part,0x44)=fake_part;
    At<unsigned>(fake_part,0x60)=0x180;
    Tick(1);
    Test(!fake_ready,"should be visible");
    At<unsigned>(fake_part,0x60)=0;
    Tick(1);
    Test(!fake_ready,"no visible parts");
    At<unsigned>(fake_part,0x60)=0x181;
    fake_path="Other_p.TheWorld";
    Tick(1);
    Test(!fake_ready,"wrong map");
    fake_path="Escape_p.TheWorld";
    Tick(.4f);
    Tick(.05f);
    At<unsigned>(fake_part,0x60)=0x180;
    Tick(.02f);
    At<unsigned>(fake_part,0x60)=0x181;
    Tick(.1f);
    Test(!fake_ready,"continuous readiness required");
    Tick(.41f);
    Tick(.6f);
    Test(fake_ready==1 && g_parts==1,"one marker, one visible part");
    printf("start: %d checks, %d failures\n",checks,failures);
    return failures!=0;
}
