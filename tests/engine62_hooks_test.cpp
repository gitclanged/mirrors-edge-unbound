// Exercise switch failure paths on private byte arrays. No live hooks.
#include "../src/core/step_hooks.cpp"
#include <cassert>

namespace {
uint8_t entry[5], plain[]{1,2,3,4,5}, hooked[]{0xE9,8,7,6,5};
bool pending, failOnce, scripts;
int writes;
}
extern "C" MH_STATUS WINAPI MH_QueueEnableHook(void* p) {
    assert(p==entry); pending=true; return MH_OK;
}
extern "C" MH_STATUS WINAPI MH_QueueDisableHook(void* p) {
    assert(p==entry); pending=false; return MH_OK;
}
extern "C" MH_STATUS WINAPI MH_ApplyQueued() {
    memcpy(entry,pending ? hooked : plain,sizeof entry);
    if (failOnce) { failOnce=false; return MH_ERROR_MEMORY_PROTECT; }
    return MH_OK;
}
void ub::steps::StockScripts(bool enable) { scripts=enable; }
bool ub::PatchBytes(uintptr_t address,const void* to,const void* expected,size_t n,const char*) {
    if (memcmp((void*)address,expected,n)) return false;
    ++writes;
    memcpy((void*)address,to,n);
    return true;
}
int main() {
    using namespace ub::steps;
    assert(DrawsHUD("TdGame.TdTimeTrialHUD.DrawTrackProgress"));
    assert(DrawsHUD("TdGame.TdTimeTrialHUD.DrawStarRating"));
    assert(!DrawsHUD("TdGame.TdPlayerController.PlayerTick"));
    Installing("Rate"); assert(Recording());
    // Keep real frame pacing even in a stock world. The dummy addresses
    // would be invalid if the recorder attempted to inspect them.
    Remember(0x404140,nullptr,0,true);
    Remember(0x404DA7,nullptr,0,false);
    Remember(0xB5BA20,nullptr,0,false);
    assert(!incomplete && count==0);
    Installing("FastTick"); assert(Recording());
    Remember(0xB2E670,nullptr,0,true);
    Remember(0x114A7E0,nullptr,0,true);
    Remember(0x1148D50,nullptr,0,true);
    Remember(0xD24DA2,nullptr,0,false);
    assert(!incomplete && count==0);
    Installing("Mouse"); assert(!Recording());
    Installing("PawnPhysics"); assert(Recording());
    uint8_t inlineSite[]={9,8,7};
    const uint8_t original[]={4,3,2};
    Remember((uintptr_t)inlineSite,original,sizeof original,false);
    memcpy(entry,hooked,sizeof entry);
    Remember((uintptr_t)entry,plain,sizeof entry,true);
    Installing(nullptr); assert(!Recording());
    inlineSite[1]=42;
    assert(!Stock(true) && writes==0 && !scripts && inlineSite[1]==42);
    inlineSite[1]=8;
    failOnce=true;
    assert(!Stock(true) && !scripts && inlineSite[0]==9 && !memcmp(entry,hooked,sizeof entry));
    for (int i=0;i<10;++i) {
        assert(Stock(true) && scripts && !memcmp(inlineSite,original,sizeof original));
        assert(!memcmp(entry,plain,sizeof entry));
        entry[2]=13;
        assert(!Stock(false) && scripts && entry[2]==13 && inlineSite[0]==4);
        entry[2]=plain[2];
        assert(Stock(false) && !scripts && !memcmp(entry,hooked,sizeof entry));
        assert(inlineSite[0]==9 && inlineSite[1]==8 && inlineSite[2]==7);
    }
}
