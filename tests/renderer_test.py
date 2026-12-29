"""Run in an x86 MSVC prompt against DXVK after applying the series.
Compile the real state transitions with a deferred command and fallible images.
The small stand-ins do not require a Vulkan device or a particular driver.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

src = Path(sys.argv[1]) / "src"
lag = (src / "dxvk/dxvk_antilag.cpp").read_text()
lag_h = (src / "dxvk/dxvk_antilag.h").read_text()
city = (src / "d3d9/d3d9_city.cpp").read_text()
city_h = (src / "d3d9/d3d9_city.h").read_text()

def between(s, begin, end):
    return s[s.index(begin):s.index(end, s.index(begin))]

code = r"""
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <functional>
#include <utility>
#include <chrono>
#include <array>
#include <cstdio>
using std::uint32_t;
using std::uint64_t;
using std::mutex;
using high_resolution_clock = std::chrono::steady_clock;
template<class T> using Rc = std::shared_ptr<T>;
struct RcObject {};
struct Presenter {};
enum class Tristate { False, True, Auto };
using VkResult = int;
using VkAntiLagStageAMD = int;
enum { VK_SUCCESS, VK_ANTI_LAG_STAGE_INPUT_AMD, VK_ANTI_LAG_STAGE_PRESENT_AMD,
       VK_ANTI_LAG_MODE_ON_AMD, VK_ANTI_LAG_MODE_OFF_AMD, VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD,
       VK_STRUCTURE_TYPE_ANTI_LAG_PRESENTATION_INFO_AMD };
struct VkAntiLagPresentationInfoAMD { int type, stage; uint64_t frameIndex; };
struct VkAntiLagDataAMD { int type, mode; uint32_t maxFPS; VkAntiLagPresentationInfoAMD* pPresentationInfo; };
namespace vk {
struct DeviceFn {
    int present = 0, off = 0;
    int device() { return 0; }
    void vkAntiLagUpdateAMD(int, VkAntiLagDataAMD* d) {
        if (d->mode == VK_ANTI_LAG_MODE_OFF_AMD) ++off;
        else if (d->pPresentationInfo->stage == VK_ANTI_LAG_STAGE_PRESENT_AMD) ++present;
    }
};
}
namespace this_thread { int get_id() { return 1; } }
namespace wsi { bool isWindow(HWND) { return true; } bool isMinimized(HWND) { return false; } }
namespace frametimes { double now() { return 0; } void event(const char*,uint64_t,double) {} }
namespace pace { enum Key { Input, Inputs }; void add(Key,int) {} struct Scope { Scope(Key) {} }; }
namespace dxvk { using std::mutex; }
int errors;
#define CHECK(test) do { if (!(test)) { ++errors; printf("Failed %d %s\n",__LINE__,#test); } } while (0)
""" + between(lag_h, "class DxvkAntiLag :", "\n  };") + "\n};\n" + lag[lag.index("DxvkAntiLag::DxvkAntiLag"):lag.rindex("}")] + r"""
template<class T> void disable(T& l) {
    if constexpr (requires { l.disable(); }) l.disable();
}
void markers() {
    auto dev = std::make_shared<vk::DeviceFn>();
    DxvkAntiLag l(dev, Tristate::Auto, 0);
    Presenter p;
    l.beginFrame(&p,(HWND)1); l.endFrame(&p,0,VK_SUCCESS);
    l.input();
    auto id = l.beginFrame(&p,(HWND)1);
    l.input();
    CHECK(id && l.hasInput() && l.enabled());
    disable(l);
    CHECK(!l.enabled() && !l.hasInput() && l.status()==1 && dev->off==1);
    l.beginFrame(&p,(HWND)1); l.endFrame(&p,0,VK_SUCCESS);
    l.input();
    CHECK(l.enabled() && l.hasInput());
    l.present(id); l.endFrame(&p,id,VK_SUCCESS);
    CHECK(dev->present==0 && !(l.status()&4));
    auto next=l.beginFrame(&p,(HWND)1);
    l.present(next); l.endFrame(&p,next,VK_SUCCESS);
    CHECK(dev->present==1 && l.status()==7);
    disable(l);
    CHECK(l.status()==1);
}
struct VkExtent2D { uint32_t width,height; };
struct DxvkContext {};
enum { D3D_OK=0, D3DERR_INVALIDCALL=-2, D3DERR_OUTOFVIDEOMEMORY=-3, VK_SAMPLE_COUNT_1_BIT=1,
    VK_FORMAT_D32_SFLOAT, VK_FORMAT_R32_UINT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32G32_UINT,
    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_USAGE_STORAGE_BIT };
struct DxvkImage {
    VkExtent2D extent{64,64}; int sampleCount=1;
    uint64_t size=1;
    auto& info() { return *this; }
    auto& getMemoryInfo() { return *this; }
};
struct Image { Rc<DxvkImage> image; };
struct UbCityView { uint32_t raysWidth=16,raysHeight=16; };
struct D3D9CityPass {
    std::array<Image,2> m_marks, m_results;
    Image m_planes, m_depth, m_rayImage;
    bool m_hasBefore=false;
    std::atomic<uint64_t> m_memory=0;
    int fail=0, count=0, mode=0;
    Image createImage(DxvkContext*,int,VkExtent2D size,int,const char*) {
        if (++count==fail) throw std::bad_alloc();
        Image result{std::make_shared<DxvkImage>()};
        result.image->extent=size;
""" + ("        ++m_memory;\n" if "m_memory += result" in city else "") + r"""
        return result;
    }
    void ensureImages(DxvkContext*, VkExtent2D, VkExtent2D);
    bool render(DxvkContext*,int,const Rc<DxvkImage>&,const UbCityView&) {
        if (mode==2) throw std::bad_alloc();
        return !mode;
    }
};
""" + between(city, "void D3D9CityPass::ensureImages", "void D3D9CityPass::barrier") + r"""
struct D3D9Texture2D {
    Rc<DxvkImage> image=std::make_shared<DxvkImage>();
    auto GetCommonTexture() { return this; }
    auto GetImage() { return image; }
};
using IDirect3DTexture9=D3D9Texture2D;
struct DxvkError { int message() const { return 0; } };
namespace Logger { void err(int) {} }
double cityNow() { return 0; }
using D3D9DeviceLock=int;
struct Parent {
    std::function<void(DxvkContext*)> work;
    int LockDevice() { return 0; }
    void EmitCs(std::function<void(DxvkContext*)> f) { work=std::move(f); }
};
""" + (between(city_h, "struct D3D9CityOutput {", "\n  };") + "\n};\n" if "struct D3D9CityOutput {" in city_h else "") + r"""
struct D3D9City {
    Parent parent; Parent* m_parent=&parent;
    int m_state=1; float m_callMs=0;
    Rc<D3D9CityPass> m_pass=std::make_shared<D3D9CityPass>();
""" + ("    std::shared_ptr<D3D9CityOutput> m_output;\n" if "D3D9CityOutput" in city_h else "") + r"""
    void finishJoin() {}
    HRESULT STDMETHODCALLTYPE Render(const UbCityView*,IDirect3DTexture9*);
};
""" + between(city, "HRESULT STDMETHODCALLTYPE D3D9City::Render", "HRESULT STDMETHODCALLTYPE D3D9City::GetTimes") + r"""
void frames() {
    D3D9Texture2D a,b;
    UbCityView v;
    for (int mode : {0,1,2}) {
        D3D9City c;
        c.m_pass->mode=mode;
        CHECK(c.Render(&v,&a)==S_FALSE);
        CHECK(c.Render(&v,&a)==S_FALSE);
        try { c.parent.work(nullptr); } catch (...) { CHECK(false); }
        auto result=c.Render(&v,&a);
        CHECK(mode ? FAILED(result) : result==D3D_OK);
        if (!mode) {
            auto old=c.parent.work;
            CHECK(c.Render(&v,&b)==S_FALSE);
            old(nullptr);
            CHECK(c.Render(&v,&b)==S_FALSE);
            c.parent.work(nullptr);
            CHECK(c.Render(&v,&b)==D3D_OK);
            ++v.raysWidth;
            CHECK(c.Render(&v,&b)==S_FALSE);
        }
    }
}
int main() {
    markers(); frames();
    for (int i=1;i<=7;++i) {
        D3D9CityPass p;
        p.ensureImages(nullptr,{64,64},{16,16});
        auto old=p.m_depth.image;
        p.count=0; p.fail=i; p.m_hasBefore=true;
        try { p.ensureImages(nullptr,{128,128},{32,32}); CHECK(false); } catch (const std::bad_alloc&) {}
        CHECK(p.m_depth.image==old && p.m_hasBefore && p.m_memory==7);
        p.fail=0;
        p.ensureImages(nullptr,{128,128},{32,32});
        for (auto& image : {p.m_depth,p.m_planes,p.m_marks[0],p.m_marks[1],p.m_results[0],p.m_results[1]})
            CHECK(image.image && image.image->extent.width==128);
        CHECK(p.m_rayImage.image && p.m_rayImage.image->extent.width==32 && p.m_memory==7);
    }
    printf("Renderer failures %d\n",errors);
    return errors ? 1 : 0;
}
"""
with tempfile.TemporaryDirectory(dir="build") as temp:
    Path(temp, "check.cpp").write_text(code)
    subprocess.run(["cl","/nologo","/EHsc","/std:c++20","check.cpp"],cwd=temp,check=True)
    sys.exit(subprocess.run([str(Path(temp, "check.exe"))]).returncode)
