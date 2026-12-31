// upscale64.exe: 64-bit helper that runs FSR 4, DLSS or XeSS for the 32-bit
// renderer. The vendor upscalers ship 64-bit only, so the renderer shares its
// images and one timeline semaphore with this process (see ../protocol.h).
//
//   upscale64.exe --probe <luid hex> <method mask>
//       Exit code ProbeExitCode(methods that work on that adapter).
//   upscale64.exe --run <mapping handle>
//       Serves pictures through UbUpscaleShared until the game ends.
//
// No window and no console (/SUBSYSTEM:WINDOWS). Test builds write
// upscale64.log next to the exe; release builds (UB_RELEASE) write nothing.
// Every failure exits the process: the renderer watches the process handle
// and falls back to its own smoothing, so a dead helper is always safe.

#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <shellapi.h>
#include <vulkan/vulkan.h>
#ifndef _WINDOWS
#define _WINDOWS
#endif
#include <ffx_api.h>
#include <ffx_api_loader.h>
#include <vk/ffx_api_vk.h>
#include <ffx_upscale.h>
#ifdef UB_UPSCALE_EXPERIMENTAL
#include <xess/xess_vk.h>
#include <nvsdk_ngx_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#endif

#include <atomic>
#include <cfloat>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

#include "protocol.h"
#include "commit_latch_spv.h"

using namespace ub::upscale;

static_assert(kImageVkFormat[kImgInColor] == VK_FORMAT_R16G16B16A16_SFLOAT);
static_assert(kImageVkFormat[kImgInMotion] == VK_FORMAT_R16G16_SFLOAT);
static_assert(kImageVkFormat[kImgInDepth] == VK_FORMAT_R32_SFLOAT);
static_assert(kImageVkFormat[kImgInMask] == VK_FORMAT_R8_UNORM);
static_assert(kImageVkFormat[kImgOutColor] == VK_FORMAT_R16G16B16A16_SFLOAT);
static_assert(kImageVkFormat[kImgLatch] == VK_FORMAT_R32_UINT);
static_assert(kImageUsageBits == (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT));

namespace {

#ifndef UB_RELEASE
FILE* g_log = nullptr;
void logf(const char* fmt, ...) {
    if (!g_log) return;
    va_list a;
    va_start(a, fmt);
    std::vfprintf(g_log, fmt, a);
    va_end(a);
    std::fflush(g_log);
}
#define LOG(...) logf(__VA_ARGS__)
#else
#define LOG(...) ((void)0)
#endif

std::wstring g_dir; // vendor folder, always the helper folder in release builds

std::wstring exeDir() {
    wchar_t path[MAX_PATH * 2]{};
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    if (!n || n >= MAX_PATH * 2) return {};
    std::wstring s(path, n);
    const size_t cut = s.find_last_of(L'\\');
    return cut == std::wstring::npos ? std::wstring() : s.substr(0, cut + 1);
}

// Use the full path so a stray DLL elsewhere cannot be picked up.
HMODULE loadBeside(const wchar_t* name) {
    if (g_dir.empty()) return nullptr;
    const std::wstring full = g_dir + name;
    if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) {
        LOG("missing %ls\n", name);
        return nullptr;
    }
    HMODULE m = LoadLibraryExW(full.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) LOG("LoadLibrary %ls failed: %lu\n", name, GetLastError());
    return m;
}

// Ending without teardown: vendor DLLs may wait on GPU work that waits on a
// semaphore the renderer will never signal. The driver frees everything.
[[noreturn]] void quit(uint32_t code) {
    LOG("exit %u\n", code);
    TerminateProcess(GetCurrentProcess(), code);
    for (;;) Sleep(INFINITE);
}

struct VkApi {
    HMODULE dll = nullptr;
    PFN_vkGetInstanceProcAddr GetInstanceProcAddr = nullptr;
    PFN_vkCreateInstance CreateInstance = nullptr;
    PFN_vkDestroyInstance DestroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceFeatures2 GetPhysicalDeviceFeatures2 = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties = nullptr;
    PFN_vkGetPhysicalDeviceExternalSemaphoreProperties GetPhysicalDeviceExternalSemaphoreProperties = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 GetPhysicalDeviceImageFormatProperties2 = nullptr;
    PFN_vkCreateDevice CreateDevice = nullptr;
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;

    PFN_vkDestroyDevice DestroyDevice = nullptr;
    PFN_vkGetDeviceQueue GetDeviceQueue = nullptr;
    PFN_vkQueueSubmit QueueSubmit = nullptr;
    PFN_vkQueueWaitIdle QueueWaitIdle = nullptr;
    PFN_vkCreateImage CreateImage = nullptr;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
    PFN_vkAllocateMemory AllocateMemory = nullptr;
    PFN_vkBindImageMemory BindImageMemory = nullptr;
    PFN_vkCreateImageView CreateImageView = nullptr;
    PFN_vkCreateSemaphore CreateSemaphore = nullptr;
    PFN_vkImportSemaphoreWin32HandleKHR ImportSemaphoreWin32HandleKHR = nullptr;
    PFN_vkSignalSemaphore SignalSemaphore = nullptr;
    PFN_vkCmdClearColorImage CmdClearColorImage = nullptr;
    PFN_vkCreateFence CreateFence = nullptr;
#ifndef UB_RELEASE
    PFN_vkCreateQueryPool CreateQueryPool = nullptr;
    PFN_vkGetQueryPoolResults GetQueryPoolResults = nullptr;
    PFN_vkCmdResetQueryPool CmdResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp CmdWriteTimestamp = nullptr;
#endif
    PFN_vkWaitForFences WaitForFences = nullptr;
    PFN_vkResetFences ResetFences = nullptr;
    PFN_vkCreateCommandPool CreateCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers = nullptr;
    PFN_vkResetCommandBuffer ResetCommandBuffer = nullptr;
    PFN_vkBeginCommandBuffer BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer EndCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
    PFN_vkCmdBindPipeline CmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants CmdPushConstants = nullptr;
    PFN_vkCmdDispatch CmdDispatch = nullptr;
    PFN_vkCreateShaderModule CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule DestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout CreatePipelineLayout = nullptr;
    PFN_vkCreateComputePipelines CreateComputePipelines = nullptr;
    PFN_vkCreateDescriptorPool CreateDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets = nullptr;

    bool load() {
        // The loader comes from System32 only.
        dll = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return false;
        GetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(dll, "vkGetInstanceProcAddr"));
        if (!GetInstanceProcAddr) return false;
        CreateInstance = reinterpret_cast<PFN_vkCreateInstance>(GetInstanceProcAddr(nullptr, "vkCreateInstance"));
        return CreateInstance != nullptr;
    }

    bool loadInstance(VkInstance inst) {
#define UB_INST(fn) fn = reinterpret_cast<PFN_vk##fn>(GetInstanceProcAddr(inst, "vk" #fn)); if (!fn) return false
        UB_INST(DestroyInstance);
        UB_INST(EnumeratePhysicalDevices);
        UB_INST(GetPhysicalDeviceProperties);
        UB_INST(GetPhysicalDeviceProperties2);
        UB_INST(GetPhysicalDeviceFeatures2);
        UB_INST(GetPhysicalDeviceMemoryProperties);
        UB_INST(GetPhysicalDeviceQueueFamilyProperties);
        UB_INST(EnumerateDeviceExtensionProperties);
        UB_INST(GetPhysicalDeviceExternalSemaphoreProperties);
        UB_INST(GetPhysicalDeviceImageFormatProperties2);
        UB_INST(CreateDevice);
        UB_INST(GetDeviceProcAddr);
#undef UB_INST
        return true;
    }

    bool loadDevice(VkDevice dev) {
#define UB_DEV(fn) fn = reinterpret_cast<PFN_vk##fn>(GetDeviceProcAddr(dev, "vk" #fn)); if (!fn) return false
        UB_DEV(DestroyDevice);
        UB_DEV(GetDeviceQueue);
        UB_DEV(QueueSubmit);
        UB_DEV(QueueWaitIdle);
        UB_DEV(CreateImage);
        UB_DEV(GetImageMemoryRequirements);
        UB_DEV(AllocateMemory);
        UB_DEV(BindImageMemory);
        UB_DEV(CreateImageView);
        UB_DEV(CreateSemaphore);
        UB_DEV(ImportSemaphoreWin32HandleKHR);
        UB_DEV(SignalSemaphore);
        UB_DEV(CmdClearColorImage);
        UB_DEV(CreateFence);
#ifndef UB_RELEASE
        UB_DEV(CreateQueryPool);
        UB_DEV(GetQueryPoolResults);
        UB_DEV(CmdResetQueryPool);
        UB_DEV(CmdWriteTimestamp);
#endif
        UB_DEV(WaitForFences);
        UB_DEV(ResetFences);
        UB_DEV(CreateCommandPool);
        UB_DEV(AllocateCommandBuffers);
        UB_DEV(ResetCommandBuffer);
        UB_DEV(BeginCommandBuffer);
        UB_DEV(EndCommandBuffer);
        UB_DEV(CmdPipelineBarrier);
        UB_DEV(CmdBindPipeline);
        UB_DEV(CmdBindDescriptorSets);
        UB_DEV(CmdPushConstants);
        UB_DEV(CmdDispatch);
        UB_DEV(CreateShaderModule);
        UB_DEV(DestroyShaderModule);
        UB_DEV(CreateDescriptorSetLayout);
        UB_DEV(CreatePipelineLayout);
        UB_DEV(CreateComputePipelines);
        UB_DEV(CreateDescriptorPool);
        UB_DEV(AllocateDescriptorSets);
        UB_DEV(UpdateDescriptorSets);
#undef UB_DEV
        return true;
    }
};

struct SharedImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
};

// One Vulkan device on the renderer's adapter.
struct Gpu {
    VkApi vk;
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = UINT32_MAX;
#ifndef UB_RELEASE
    uint32_t traceBits = 0;
    bool trace = false;
#endif
    uint32_t apiVersion = VK_API_VERSION_1_3;

    bool hasExt(const char* name) const {
        uint32_t count = 0;
        if (vk.EnumerateDeviceExtensionProperties(pd, nullptr, &count, nullptr) != VK_SUCCESS || !count) return false;
        std::vector<VkExtensionProperties> props(count);
        if (vk.EnumerateDeviceExtensionProperties(pd, nullptr, &count, props.data()) < 0) return false;
        for (uint32_t i = 0; i < count; ++i)
            if (std::strcmp(props[i].extensionName, name) == 0) return true;
        return false;
    }

    bool createInstance(const std::vector<const char*>& exts, uint32_t api) {
        if (!vk.load()) { LOG("no vulkan-1.dll\n"); return false; }
        apiVersion = api > VK_API_VERSION_1_3 ? api : VK_API_VERSION_1_3;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "unbound_upscale64";
        app.apiVersion = apiVersion;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        ici.enabledExtensionCount = static_cast<uint32_t>(exts.size());
        ici.ppEnabledExtensionNames = exts.empty() ? nullptr : exts.data();
        const VkResult vr = vk.CreateInstance(&ici, nullptr, &inst);
        if (vr != VK_SUCCESS) { LOG("vkCreateInstance %d\n", vr); return false; }
        return vk.loadInstance(inst);
    }

    // The same physical GPU as the renderer, found by LUID, with everything
    // the bridge itself needs. Anything missing refuses the method.
    bool pickAdapter(const uint8_t luid[8]) {
        uint32_t count = 0;
        if (vk.EnumeratePhysicalDevices(inst, &count, nullptr) != VK_SUCCESS || !count) return false;
        std::vector<VkPhysicalDevice> all(count);
        if (vk.EnumeratePhysicalDevices(inst, &count, all.data()) < 0) return false;
        for (VkPhysicalDevice p : all) {
            VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
            vk.GetPhysicalDeviceProperties2(p, &p2);
            if (id.deviceLUIDValid && std::memcmp(id.deviceLUID, luid, 8) == 0) {
                if (p2.properties.apiVersion < VK_API_VERSION_1_3) { LOG("adapter below Vulkan 1.3\n"); return false; }
                pd = p;
                break;
            }
        }
        if (!pd) { LOG("no adapter with that LUID\n"); return false; }
        if (!hasExt(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME) ||
            !hasExt(VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME)) {
            LOG("adapter lacks external memory or semaphores\n");
            return false;
        }
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
        vk.GetPhysicalDeviceFeatures2(pd, &f2);
        if (!f12.timelineSemaphore) { LOG("adapter lacks timeline semaphores\n"); return false; }

        VkSemaphoreTypeCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        timeline.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkPhysicalDeviceExternalSemaphoreInfo sem{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO, &timeline};
        sem.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        VkExternalSemaphoreProperties props{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
        vk.GetPhysicalDeviceExternalSemaphoreProperties(pd, &sem, &props);
        constexpr auto needed = VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT;
        if ((props.externalSemaphoreFeatures & needed) != needed) return false;
        for (uint32_t fmt : kImageVkFormat) {
            VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
            ext.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
            VkPhysicalDeviceImageFormatInfo2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, &ext};
            info.format = static_cast<VkFormat>(fmt);
            info.type = VK_IMAGE_TYPE_2D;
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = kImageUsageBits;
            VkExternalImageFormatProperties external{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
            VkImageFormatProperties2 result{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &external};
            constexpr auto both = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT | VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT;
            if (vk.GetPhysicalDeviceImageFormatProperties2(pd, &info, &result) != VK_SUCCESS ||
                (external.externalMemoryProperties.externalMemoryFeatures & both) != both) return false;
        }

        uint32_t qCount = 0;
        vk.GetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> q(qCount);
        vk.GetPhysicalDeviceQueueFamilyProperties(pd, &qCount, q.data());
        for (uint32_t i = 0; i < qCount; ++i) {
            if ((q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (q[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                family = i;
#ifndef UB_RELEASE
                traceBits = q[i].timestampValidBits;
#endif
                break;
            }
        }
        return family != UINT32_MAX;
    }

    // exts are de-duplicated and filtered to what the adapter offers;
    // required ones are checked by the caller before.
    bool createDevice(std::vector<const char*> exts, void* featureChain) {
#ifndef UB_RELEASE
        if (trace && traceBits && hasExt(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))
            exts.push_back(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
        else trace = false;
#endif
        exts.push_back(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
        exts.push_back(VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME);
        std::vector<const char*> unique;
        for (const char* e : exts) {
            bool seen = false;
            for (const char* u : unique) seen = seen || std::strcmp(u, e) == 0;
            if (!seen && hasExt(e)) unique.push_back(e);
        }
        const float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &prio};
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.pNext = featureChain;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<uint32_t>(unique.size());
        dci.ppEnabledExtensionNames = unique.data();
        const VkResult vr = vk.CreateDevice(pd, &dci, nullptr, &dev);
        if (vr != VK_SUCCESS) { LOG("vkCreateDevice %d\n", vr); return false; }
        if (!vk.loadDevice(dev)) { LOG("device functions missing\n"); return false; }
        vk.GetDeviceQueue(dev, family, 0, &queue);
        return true;
    }

    uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags want) const {
        VkPhysicalDeviceMemoryProperties mp{};
        vk.GetPhysicalDeviceMemoryProperties(pd, &mp);
        for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
        return UINT32_MAX;
    }

    // Import one image the renderer exported. Importing does not take
    // ownership of the handle, so it is closed here once the memory exists.
    bool image(uint32_t index, uint32_t w, uint32_t h, uint64_t handleValue, SharedImage& out, bool probe=false) {
        HANDLE handle = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handleValue));
        if ((!handle && !probe) || !w || !h) return false;
        out.format = static_cast<VkFormat>(kImageVkFormat[index]);
        out.width = w;
        out.height = h;
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, probe ? nullptr : &ext};
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = out.format;
        ici.extent = {w, h, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = kImageUsageBits;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vk.CreateImage(dev, &ici, nullptr, &out.image) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        vk.GetImageMemoryRequirements(dev, out.image, &mr);
        const uint32_t type = memoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == UINT32_MAX) return false;
        VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        ded.image = out.image;
        VkImportMemoryWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &ded};
        imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        imp.handle = handle;
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp, mr.size, type};
        if (probe) mai.pNext = &ded;
        const VkResult vr = vk.AllocateMemory(dev, &mai, nullptr, &out.memory);
        if (!probe) CloseHandle(handle);
        if (vr != VK_SUCCESS) { LOG("import image %u: %d\n", index, vr); return false; }
        if (vk.BindImageMemory(dev, out.image, out.memory, 0) != VK_SUCCESS) return false;
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = out.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = out.format;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        return vk.CreateImageView(dev, &vci, nullptr, &out.view) == VK_SUCCESS;
    }

    bool importTimeline(uint64_t handleValue, VkSemaphore& out) {
        HANDLE handle = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handleValue));
        if (!handle) return false;
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        if (vk.CreateSemaphore(dev, &sci, nullptr, &out) != VK_SUCCESS) return false;
        VkImportSemaphoreWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
        imp.semaphore = out;
        imp.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        imp.handle = handle;
        const VkResult vr = vk.ImportSemaphoreWin32HandleKHR(dev, &imp);
        CloseHandle(handle);
        return vr == VK_SUCCESS;
    }

    // Records and runs one command buffer, waiting for it. Startup only.
    template <class F> bool runOnce(VkCommandPool pool, F record) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                       VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (vk.AllocateCommandBuffers(dev, &ai, &cmd) != VK_SUCCESS) return false;
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (vk.BeginCommandBuffer(cmd, &bi) != VK_SUCCESS || !record(cmd) ||
            vk.EndCommandBuffer(cmd) != VK_SUCCESS) return false;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cmd};
        return vk.QueueSubmit(queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS && vk.QueueWaitIdle(queue) == VK_SUCCESS;
    }
};

void barrier(const VkApi& vk, VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to,
             VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
             VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vk.CmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Hand shared images back in GENERAL. The output is released before
// FINISHED, so a killed helper cannot authorize an unfinished write.
void ownership(const Gpu& gpu, VkCommandBuffer cmd, const SharedImage* images,
               uint32_t first, uint32_t count, bool release) {
    VkImageMemoryBarrier b[kSharedImageCount]{};
    for (uint32_t i = 0; i < count; ++i) {
        b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b[i].oldLayout = b[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b[i].srcQueueFamilyIndex = release ? gpu.family : VK_QUEUE_FAMILY_EXTERNAL;
        b[i].dstQueueFamilyIndex = release ? VK_QUEUE_FAMILY_EXTERNAL : gpu.family;
        b[i].srcAccessMask = release ? VK_ACCESS_MEMORY_WRITE_BIT : 0;
        b[i].dstAccessMask = release ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b[i].image = images[first+i].image;
        b[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    }
    gpu.vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                              0, 0, nullptr, 0, nullptr, count, b);
}

// The four inputs are independent. Transition them in a single dependency.
void inputLayouts(const VkApi& vk, VkCommandBuffer cmd, const SharedImage* images, bool read) {
    VkImageMemoryBarrier b[kImgInMask+1]{};
    for (uint32_t i = 0; i <= kImgInMask; ++i) {
        b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b[i].oldLayout = read ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b[i].newLayout = read ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
        b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[i].srcAccessMask = read ? 0 : VK_ACCESS_SHADER_READ_BIT;
        b[i].dstAccessMask = read ? VK_ACCESS_SHADER_READ_BIT : 0;
        b[i].image = images[i].image;
        b[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    }
    vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                          0, 0, nullptr, 0, nullptr, kImgInMask+1, b);
}

// What one picture needs, copied out of the ring.
struct Picture {
    uint32_t renderWidth, renderHeight, upscaleWidth, upscaleHeight;
    float jitterX, jitterY, frameTimeMs, cameraNear, fovY, preExposure;
    bool reset;
};

struct Setup {
    uint32_t renderWidth, renderHeight, upscaleWidth, upscaleHeight, quality;
};

// One vendor upscaler. Steps run in this order; any false refuses the method.
struct Backend {
    virtual ~Backend() = default;
    virtual const char* name() const = 0;
    virtual bool loadDll() = 0;
    virtual bool instanceExtensions(std::vector<const char*>& exts, uint32_t& api) = 0;
    virtual bool createDevice(Gpu& gpu) = 0;
    virtual bool createContext(Gpu& gpu, VkCommandPool pool, const Setup& s) = 0;
    virtual bool record(VkCommandBuffer cmd, const SharedImage* img, const Picture& p) = 0;
};

// Turns on every core feature the adapter has, as the measured FSR 4 run did.
// Vendor runtimes check features themselves; this avoids guessing their list.
struct AllFeatures {
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR coop{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};

    void* query(const Gpu& gpu) {
        if (gpu.hasExt(VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME)) f13.pNext = &coop;
        f12.pNext = &f13;
        f11.pNext = &f12;
        f2.pNext = &f11;
        gpu.vk.GetPhysicalDeviceFeatures2(gpu.pd, &f2);
        f12.timelineSemaphore = VK_TRUE;
        // Capture/replay is a debugging feature that some drivers refuse.
        f12.bufferDeviceAddressCaptureReplay = VK_FALSE;
        return &f2;
    }
};

#ifdef UB_UPSCALE_EXPERIMENTAL
bool allPresent(const Gpu& gpu, const std::vector<const char*>& exts) {
    for (const char* e : exts) {
        if (!gpu.hasExt(e)) {
            LOG("required device extension missing: %s\n", e);
            return false;
        }
    }
    return true;
}

#endif

// FSR 4

void ffxMessage(uint32_t type, const wchar_t* message) {
    LOG("FFX %u: %ls\n", type, message ? message : L"");
    (void)type;
    (void)message;
}

FfxApiResource ffxImage(const SharedImage& img, bool output) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = img.format;
    ci.extent = {img.width, img.height, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.usage = kImageUsageBits;
    const FfxApiResourceDescription desc = ffxApiGetImageResourceDescriptionVK(img.image, ci, 0);
    return ffxApiGetResourceVK(reinterpret_cast<void*>(img.image), desc,
                               output ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS
                                      : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
}

struct Fsr4 final : Backend {
    HMODULE dll = nullptr;
    ffxFunctions ffx{};
    ffxContext ctx = nullptr;
    Setup setup{};

    const char* name() const override { return "FSR 4"; }

    bool loadDll() override {
        // The loader finds amd_fidelityfx_upscaler_vk.dll in its own folder.
        if (GetFileAttributesW((g_dir + L"amd_fidelityfx_upscaler_vk.dll").c_str()) == INVALID_FILE_ATTRIBUTES)
            return false;
        dll = loadBeside(L"amd_fidelityfx_loader_vk.dll");
        if (!dll) return false;
        ffxLoadFunctions(&ffx, dll);
        return ffx.CreateContext && ffx.DestroyContext && ffx.Query && ffx.Dispatch && ffx.Configure;
    }

    bool instanceExtensions(std::vector<const char*>&, uint32_t&) override { return true; }

    bool createDevice(Gpu& gpu) override {
        AllFeatures features;
        void* chain = features.query(gpu);
        return gpu.createDevice({VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
                                 "VK_EXT_shader_float8", "VK_AMD_buffer_marker", "VK_EXT_subgroup_size_control",
                                 "VK_KHR_shader_float16_int8", "VK_KHR_synchronization2",
                                 "VK_EXT_descriptor_indexing"},
                                chain);
    }

    bool createContext(Gpu& gpu, VkCommandPool, const Setup& s) override {
        setup = s;
        ffxCreateContextDescUpscaleVersion version{};
        version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
        version.version = FFX_UPSCALER_VERSION;
        ffxCreateBackendVKDesc backend{};
        backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
        backend.header.pNext = &version.header;
        backend.deviceContext.vkDevice = gpu.dev;
        backend.deviceContext.vkPhysicalDevice = gpu.pd;
        backend.deviceContext.vkDeviceProcAddr = gpu.vk.GetDeviceProcAddr;
        ffxCreateContextDescUpscale create{};
        create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
        create.header.pNext = &backend.header;
        // Same inputs as the FSR 3.1 path: linear HDR color, forward depth
        // with an infinite far plane, exposure computed by the upscaler.
        create.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DEPTH_INFINITE |
                       FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
        create.maxRenderSize = {s.renderWidth, s.renderHeight};
        create.maxUpscaleSize = {s.upscaleWidth, s.upscaleHeight};
        create.fpMessage = ffxMessage;
        const ffxReturnCode_t rc = ffx.CreateContext(&ctx, &create.header, nullptr);
        if (rc != FFX_API_RETURN_OK || !ctx) {
            LOG("ffxCreateContext %u\n", rc);
            return false;
        }
        // The loader may fall back to an older provider on cards without
        // FSR 4. Offering that as "FSR 4" would be wrong, so refuse it.
        ffxQueryGetProviderVersion provider{};
        provider.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
        if (ffx.Query(&ctx, &provider.header) != FFX_API_RETURN_OK || !provider.versionName) {
            LOG("no provider version\n");
            return false;
        }
        const char* p = provider.versionName;
        while (*p && (*p < '0' || *p > '9')) ++p;
        const int major = std::atoi(p);
        LOG("FFX provider %s\n", provider.versionName);
        return major == 4;
    }

    bool record(VkCommandBuffer cmd, const SharedImage* img, const Picture& p) override {
        ffxDispatchDescUpscale d{};
        d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        d.commandList = cmd;
        d.color = ffxImage(img[kImgInColor], false);
        d.depth = ffxImage(img[kImgInDepth], false);
        d.motionVectors = ffxImage(img[kImgInMotion], false);
        d.reactive = ffxImage(img[kImgInMask], false);
        d.transparencyAndComposition = d.reactive;
        d.output = ffxImage(img[kImgOutColor], true);
        d.jitterOffset = {p.jitterX, p.jitterY};
        d.motionVectorScale = {1.f, 1.f};
        d.renderSize = {p.renderWidth, p.renderHeight};
        d.upscaleSize = {p.upscaleWidth, p.upscaleHeight};
        d.enableSharpening = false;
        d.frameTimeDelta = p.frameTimeMs;
        d.preExposure = p.preExposure;
        d.reset = p.reset;
        d.cameraNear = p.cameraNear;
        d.cameraFar = FLT_MAX;
        d.cameraFovAngleVertical = p.fovY;
        d.viewSpaceToMetersFactor = 0.02f; // Same units as FSR 3.1.
        const ffxReturnCode_t rc = ffx.Dispatch(&ctx, &d.header);
        if (rc != FFX_API_RETURN_OK) LOG("ffxDispatch %u\n", rc);
        return rc == FFX_API_RETURN_OK;
    }
};

#ifdef UB_UPSCALE_EXPERIMENTAL
// XeSS

struct Xess final : Backend {
    HMODULE dll = nullptr;
    decltype(&xessGetVersion) GetVersion = nullptr;
    decltype(&xessVKGetRequiredInstanceExtensions) GetInstanceExts = nullptr;
    decltype(&xessVKGetRequiredDeviceExtensions) GetDeviceExts = nullptr;
    decltype(&xessVKGetRequiredDeviceFeatures) GetDeviceFeatures = nullptr;
    decltype(&xessVKCreateContext) CreateContext = nullptr;
    decltype(&xessVKBuildPipelines) BuildPipelines = nullptr;
    decltype(&xessVKInit) Init = nullptr;
    decltype(&xessVKExecute) Execute = nullptr;
    xess_context_handle_t ctx = nullptr;

    const char* name() const override { return "XeSS"; }

    bool loadDll() override {
        dll = loadBeside(L"libxess.dll");
        if (!dll) return false;
#define UB_XESS(var, fn) var = reinterpret_cast<decltype(&fn)>(GetProcAddress(dll, #fn)); if (!var) return false
        UB_XESS(GetVersion, xessGetVersion);
        UB_XESS(GetInstanceExts, xessVKGetRequiredInstanceExtensions);
        UB_XESS(GetDeviceExts, xessVKGetRequiredDeviceExtensions);
        UB_XESS(GetDeviceFeatures, xessVKGetRequiredDeviceFeatures);
        UB_XESS(CreateContext, xessVKCreateContext);
        UB_XESS(BuildPipelines, xessVKBuildPipelines);
        UB_XESS(Init, xessVKInit);
        UB_XESS(Execute, xessVKExecute);
#undef UB_XESS
        xess_version_t v{};
        if (GetVersion(&v) == XESS_RESULT_SUCCESS) LOG("XeSS %u.%u.%u\n", v.major, v.minor, v.patch);
        return true;
    }

    bool instanceExtensions(std::vector<const char*>& exts, uint32_t& api) override {
        uint32_t count = 0;
        const char* const* names = nullptr;
        if (GetInstanceExts(&count, &names, &api) != XESS_RESULT_SUCCESS) return false;
        for (uint32_t i = 0; i < count; ++i) exts.push_back(names[i]);
        return true;
    }

    bool createDevice(Gpu& gpu) override {
        uint32_t count = 0;
        const char* const* names = nullptr;
        if (GetDeviceExts(gpu.inst, gpu.pd, &count, &names) != XESS_RESULT_SUCCESS) return false;
        std::vector<const char*> exts(names, names + count);
        if (!allPresent(gpu, exts)) return false;
        exts.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        // XeSS adds its required features to this chain (measured path).
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        f12.timelineSemaphore = VK_TRUE;
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
        void* chain = &f2;
        const xess_result_t xr = GetDeviceFeatures(gpu.inst, gpu.pd, &chain);
        if (xr != XESS_RESULT_SUCCESS) { LOG("xessVKGetRequiredDeviceFeatures %d\n", xr); return false; }
        return gpu.createDevice(exts, chain);
    }

    static xess_quality_settings_t qualityOf(uint32_t q) {
        // XeSS 1.3+ ratios: ultra quality 1.5x, quality 1.7x, balanced 2.0x.
        return q == 1u ? XESS_QUALITY_SETTING_ULTRA_QUALITY :
               q == 2u ? XESS_QUALITY_SETTING_QUALITY :
               q == 3u ? XESS_QUALITY_SETTING_BALANCED : XESS_QUALITY_SETTING_AA;
    }

    bool createContext(Gpu& gpu, VkCommandPool, const Setup& s) override {
        xess_result_t xr = CreateContext(gpu.inst, gpu.pd, gpu.dev, &ctx);
        if (xr != XESS_RESULT_SUCCESS || !ctx) { LOG("xessVKCreateContext %d\n", xr); return false; }
        // Forward depth, so no inverted-depth flag. Responsive mask = reactive image.
        const uint32_t flags = XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE | XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK;
        xess_vk_init_params_t ip{};
        ip.outputResolution = {s.upscaleWidth, s.upscaleHeight};
        ip.qualitySetting = qualityOf(s.quality);
        ip.initFlags = flags;
        ip.creationNodeMask = 1;
        ip.visibleNodeMask = 1;
        if (BuildPipelines(ctx, VK_NULL_HANDLE, true, flags) != XESS_RESULT_SUCCESS) return false;
        xr = Init(ctx, &ip);
        if (xr != XESS_RESULT_SUCCESS) { LOG("xessVKInit %d\n", xr); return false; }
        return true;
    }

    bool record(VkCommandBuffer cmd, const SharedImage* img, const Picture& p) override {
        const VkImageSubresourceRange sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        auto tex = [&](uint32_t i) {
            return xess_vk_image_view_info{img[i].view, img[i].image, sub, img[i].format, img[i].width, img[i].height};
        };
        xess_vk_execute_params_t ep{};
        ep.colorTexture = tex(kImgInColor);
        ep.velocityTexture = tex(kImgInMotion);
        ep.depthTexture = tex(kImgInDepth);
        ep.responsivePixelMaskTexture = tex(kImgInMask);
        ep.outputTexture = tex(kImgOutColor);
        ep.jitterOffsetX = p.jitterX;
        ep.jitterOffsetY = p.jitterY;
        ep.exposureScale = p.preExposure > 0.f ? 1.f / p.preExposure : 1.f;
        ep.resetHistory = p.reset ? 1u : 0u;
        ep.inputWidth = p.renderWidth;
        ep.inputHeight = p.renderHeight;
        const xess_result_t xr = Execute(ctx, cmd, &ep);
        if (xr != XESS_RESULT_SUCCESS) LOG("xessVKExecute %d\n", xr);
        return xr == XESS_RESULT_SUCCESS;
    }
};

// DLSS

const char kNgxProjectId[] = "a0f57b54-1daf-4934-90ae-c4035c19df04";

struct Dlss final : Backend {
    std::wstring dllDir, dataDir;
    const wchar_t* paths[1] = {};
    NVSDK_NGX_FeatureCommonInfo common{};
    NVSDK_NGX_FeatureDiscoveryInfo discovery{};
    NVSDK_NGX_Parameter* params = nullptr;
    NVSDK_NGX_Handle* feature = nullptr;

    const char* name() const override { return "DLSS"; }

    bool loadDll() override {
        // NGX loads nvngx_dlss.dll itself from the path list below.
        dllDir = g_dir.empty() ? std::wstring(L".") : g_dir.substr(0, g_dir.size() - 1);
        if (GetFileAttributesW((g_dir + L"nvngx_dlss.dll").c_str()) == INVALID_FILE_ATTRIBUTES) {
            LOG("missing nvngx_dlss.dll\n");
            return false;
        }
        // NGX writes its own logs here; the game folder may be read-only.
        wchar_t tmp[MAX_PATH + 1]{};
        const DWORD n = GetTempPathW(MAX_PATH + 1, tmp);
        dataDir = n ? std::wstring(tmp, n) : dllDir;
        paths[0] = dllDir.c_str();
        common.PathListInfo.Path = paths;
        common.PathListInfo.Length = 1;
        discovery.SDKVersion = NVSDK_NGX_Version_API;
        discovery.FeatureID = NVSDK_NGX_Feature_SuperSampling;
        discovery.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
        discovery.Identifier.v.ProjectDesc.ProjectId = kNgxProjectId;
        discovery.Identifier.v.ProjectDesc.EngineType = NVSDK_NGX_ENGINE_TYPE_CUSTOM;
        discovery.Identifier.v.ProjectDesc.EngineVersion = "1.0.0";
        discovery.ApplicationDataPath = dataDir.c_str();
        discovery.FeatureInfo = &common;
        return true;
    }

    bool instanceExtensions(std::vector<const char*>& exts, uint32_t&) override {
        uint32_t count = 0;
        VkExtensionProperties* props = nullptr;
        const NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(&discovery, &count, &props);
        if (NVSDK_NGX_FAILED(r)) { LOG("NGX instance requirements 0x%08x\n", static_cast<unsigned>(r)); return false; }
        for (uint32_t i = 0; i < count; ++i) exts.push_back(props[i].extensionName);
        return true;
    }

    bool createDevice(Gpu& gpu) override {
        uint32_t count = 0;
        VkExtensionProperties* props = nullptr;
        const NVSDK_NGX_Result r =
            NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(gpu.inst, gpu.pd, &discovery, &count, &props);
        if (NVSDK_NGX_FAILED(r)) { LOG("NGX device requirements 0x%08x\n", static_cast<unsigned>(r)); return false; }
        std::vector<const char*> exts;
        for (uint32_t i = 0; i < count; ++i) exts.push_back(props[i].extensionName);
        if (!allPresent(gpu, exts)) return false;
        AllFeatures features;
        return gpu.createDevice(exts, features.query(gpu));
    }

    static NVSDK_NGX_PerfQuality_Value qualityOf(uint32_t q) {
        return q == 1u ? NVSDK_NGX_PerfQuality_Value_MaxQuality :
               q == 2u ? NVSDK_NGX_PerfQuality_Value_Balanced :
               q == 3u ? NVSDK_NGX_PerfQuality_Value_MaxPerf : NVSDK_NGX_PerfQuality_Value_DLAA;
    }

    bool createContext(Gpu& gpu, VkCommandPool pool, const Setup& s) override {
        NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_Init_with_ProjectID(
            kNgxProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0.0", dataDir.c_str(), gpu.inst, gpu.pd, gpu.dev,
            gpu.vk.GetInstanceProcAddr, gpu.vk.GetDeviceProcAddr, &common, NVSDK_NGX_Version_API);
        if (NVSDK_NGX_FAILED(r)) { LOG("NGX init 0x%08x\n", static_cast<unsigned>(r)); return false; }
        r = NVSDK_NGX_VULKAN_GetCapabilityParameters(&params);
        if (NVSDK_NGX_FAILED(r) || !params) return false;
        int available = 0, needsDriver = 0;
        NVSDK_NGX_Parameter_GetI(params, NVSDK_NGX_Parameter_SuperSampling_Available, &available);
        NVSDK_NGX_Parameter_GetI(params, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needsDriver);
        LOG("DLSS available=%d needsDriver=%d\n", available, needsDriver);
        if (!available || needsDriver) return false;
        NVSDK_NGX_DLSS_Create_Params create{};
        create.Feature.InWidth = s.renderWidth;
        create.Feature.InHeight = s.renderHeight;
        create.Feature.InTargetWidth = s.upscaleWidth;
        create.Feature.InTargetHeight = s.upscaleHeight;
        create.Feature.InPerfQualityValue = qualityOf(s.quality);
        // Linear HDR color, render-size motion without jitter, forward depth.
        create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
                                      NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
        return gpu.runOnce(pool, [&](VkCommandBuffer cmd) {
            r = NGX_VULKAN_CREATE_DLSS_EXT1(gpu.dev, cmd, 1, 1, &feature, params, &create);
            if (NVSDK_NGX_FAILED(r)) LOG("DLSS create 0x%08x\n", static_cast<unsigned>(r));
            return NVSDK_NGX_SUCCEED(r) && feature != nullptr;
        });
    }

    bool record(VkCommandBuffer cmd, const SharedImage* img, const Picture& p) override {
        const VkImageSubresourceRange sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        auto res = [&](uint32_t i, bool rw) {
            return NVSDK_NGX_Create_ImageView_Resource_VK(img[i].view, img[i].image, sub, img[i].format,
                                                          img[i].width, img[i].height, rw);
        };
        NVSDK_NGX_Resource_VK color = res(kImgInColor, false), motion = res(kImgInMotion, false);
        NVSDK_NGX_Resource_VK depth = res(kImgInDepth, false), out = res(kImgOutColor, true);
        NVSDK_NGX_VK_DLSS_Eval_Params e{};
        e.Feature.pInColor = &color;
        e.Feature.pInOutput = &out;
        e.pInDepth = &depth;
        e.pInMotionVectors = &motion;
        e.InJitterOffsetX = p.jitterX;
        e.InJitterOffsetY = p.jitterY;
        e.InRenderSubrectDimensions = {p.renderWidth, p.renderHeight};
        e.InReset = p.reset ? 1 : 0;
        e.InMVScaleX = 1.f;
        e.InMVScaleY = 1.f;
        e.InPreExposure = p.preExposure;
        e.InExposureScale = 1.f;
        e.InFrameTimeDeltaInMsec = p.frameTimeMs;
        const NVSDK_NGX_Result r = NGX_VULKAN_EVALUATE_DLSS_EXT(cmd, feature, params, &e);
        if (NVSDK_NGX_FAILED(r)) LOG("DLSS evaluate 0x%08x\n", static_cast<unsigned>(r));
        return NVSDK_NGX_SUCCEED(r);
    }
};

#endif

std::unique_ptr<Backend> makeBackend(uint32_t method) {
    switch (method) {
    case static_cast<uint32_t>(Method::Fsr4): return std::make_unique<Fsr4>();
#ifdef UB_UPSCALE_EXPERIMENTAL
    case static_cast<uint32_t>(Method::Dlss): return std::make_unique<Dlss>();
    case static_cast<uint32_t>(Method::Xess): return std::make_unique<Xess>();
#endif
    default: return nullptr;
    }
}

// The 1x1x1 dispatch that turns PENDING(epoch) into FINISHED(epoch) once the
// upscaler's writes are done. See protocol.h, GpuLatchOps.
struct LatchPass {
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;

    bool create(Gpu& g, const SharedImage& latch) {
        VkDescriptorSetLayoutBinding b{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT};
        VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &b};
        if (g.vk.CreateDescriptorSetLayout(g.dev, &dci, nullptr, &dsl) != VK_SUCCESS) return false;
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 3 * sizeof(uint32_t)};
        VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 1, &pcr};
        if (g.vk.CreatePipelineLayout(g.dev, &lci, nullptr, &layout) != VK_SUCCESS) return false;
        VkShaderModuleCreateInfo sci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0,
                                     sizeof(g_spv_commit_latch), g_spv_commit_latch};
        VkShaderModule sm = VK_NULL_HANDLE;
        if (g.vk.CreateShaderModule(g.dev, &sci, nullptr, &sm) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo pci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, sm, "main"};
        pci.layout = layout;
        const VkResult vr = g.vk.CreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &pci, nullptr, &pipeline);
        g.vk.DestroyShaderModule(g.dev, sm, nullptr);
        if (vr != VK_SUCCESS) return false;
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &size};
        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (g.vk.CreateDescriptorPool(g.dev, &poolInfo, nullptr, &pool) != VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &dsl};
        if (g.vk.AllocateDescriptorSets(g.dev, &ai, &set) != VK_SUCCESS) return false;
        VkDescriptorImageInfo ii{VK_NULL_HANDLE, latch.view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1,
                               VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii};
        g.vk.UpdateDescriptorSets(g.dev, 1, &w, 0, nullptr);
        return true;
    }

    void record(const VkApi& vk, VkCommandBuffer cmd, uint32_t slot, uint32_t epoch) const {
        const uint32_t push[3] = {slot, LatchPending(epoch), LatchFinished(epoch)};
        vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
        vk.CmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
        vk.CmdDispatch(cmd, 1, 1, 1);
    }
};

// The game owns this process's lifetime: when it ends, so do we, wherever
// the main thread is blocked.
DWORD WINAPI watchHost(void* host) {
    WaitForSingleObject(static_cast<HANDLE>(host), INFINITE);
    quit(0);
}

bool sizeOk(uint32_t v) { return v >= 16u && v <= 16384u; }

[[noreturn]] void serve(uint64_t mappingValue) {
    HANDLE mapping = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(mappingValue));
    auto* sh = static_cast<UbUpscaleShared*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(UbUpscaleShared)));
    if (!sh) quit(kErrShared);
    auto fail = [sh](uint32_t code) {
        std::atomic_ref<uint32_t>(sh->helperFailed).store(code, std::memory_order_release);
        quit(code);
    };
    if (sh->magic != kSharedMagic || sh->version != kProtocolVersion) quit(kErrShared);
    HANDLE host = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(sh->hostProcHandle));
    HANDLE wake = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(sh->wakeEventHandle));
    if (!host || !wake) fail(kErrArgs);
    HANDLE watcher = CreateThread(nullptr, 0, watchHost, host, 0, nullptr);
    if (!watcher) fail(kErrArgs);
    CloseHandle(watcher);

    const Setup setup{sh->renderWidth, sh->renderHeight, sh->upscaleWidth, sh->upscaleHeight, sh->quality};
    if (!ValidMethod(sh->method) || setup.quality > 3u || !sizeOk(setup.renderWidth) || !sizeOk(setup.renderHeight) ||
        !sizeOk(setup.upscaleWidth) || !sizeOk(setup.upscaleHeight) || setup.renderWidth > setup.upscaleWidth ||
        setup.renderHeight > setup.upscaleHeight)
        fail(kErrArgs);
    LOG("serve method %u quality %u %ux%u -> %ux%u\n", sh->method, setup.quality, setup.renderWidth,
        setup.renderHeight, setup.upscaleWidth, setup.upscaleHeight);

#ifndef UB_RELEASE
    // The resize test holds only its intermediate size before initialization.
    wchar_t gate[160];
    DWORD length = GetEnvironmentVariableW(L"UB_UPSCALE_TEST_GATE", gate, 160);
    if (sh->trace && length && length < 160) {
        const std::wstring size = std::to_wstring(setup.upscaleWidth) + L"x" +
                                  std::to_wstring(setup.upscaleHeight) + L":";
        if (std::wstring(gate, length).find(size) == 0) {
            HANDLE start = OpenEventW(SYNCHRONIZE, FALSE, gate + size.size());
            if (!start) fail(kErrArgs);
            LOG("starting pid %lu\n", GetCurrentProcessId());
            WaitForSingleObject(start, 15000);
            CloseHandle(start);
        }
    }
#endif
    std::unique_ptr<Backend> backend = makeBackend(sh->method);
    if (!backend || !backend->loadDll()) fail(kErrDll);
    Gpu gpu;
    std::vector<const char*> instExts;
    uint32_t api = VK_API_VERSION_1_3;
    if (!backend->instanceExtensions(instExts, api) || !gpu.createInstance(instExts, api)) fail(kErrVulkan);
    if (!gpu.pickAdapter(sh->adapterLuid)) fail(kErrAdapter);
#ifndef UB_RELEASE
    gpu.trace = sh->trace != 0;
#endif
    if (!backend->createDevice(gpu)) fail(kErrDevice);
    const VkApi& vk = gpu.vk;

    SharedImage img[kSharedImageCount]{};
    for (uint32_t i = 0; i < kSharedImageCount; ++i) {
        const uint32_t w = i == kImgLatch ? kRingSize : i == kImgOutColor ? setup.upscaleWidth : setup.renderWidth;
        const uint32_t h = i == kImgLatch ? 1u : i == kImgOutColor ? setup.upscaleHeight : setup.renderHeight;
        if (!gpu.image(i, w, h, sh->imgHandles[i], img[i])) fail(kErrImport);
    }
    VkSemaphore timeline = VK_NULL_HANDLE;
    if (!gpu.importTimeline(sh->semHandle, timeline)) fail(kErrImport);

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, gpu.family};
    VkCommandPool pool = VK_NULL_HANDLE;
    if (vk.CreateCommandPool(gpu.dev, &pci, nullptr, &pool) != VK_SUCCESS) fail(kErrDevice);
    LatchPass latch;
    if (!latch.create(gpu, img[kImgLatch])) fail(kErrDevice);
    if (!backend->createContext(gpu, pool, setup)) fail(kErrContext);

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                    VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    if (vk.AllocateCommandBuffers(gpu.dev, &cai, &cmd) != VK_SUCCESS) fail(kErrDevice);
    VkFence fence = VK_NULL_HANDLE;
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (vk.CreateFence(gpu.dev, &fci, nullptr, &fence) != VK_SUCCESS) fail(kErrDevice);

#ifndef UB_RELEASE
    VkQueryPool queries = VK_NULL_HANDLE;
    if (gpu.trace) {
        VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        q.queryType = VK_QUERY_TYPE_TIMESTAMP;
        q.queryCount = 4;
        if (vk.CreateQueryPool(gpu.dev, &q, nullptr, &queries) != VK_SUCCESS)
            queries = VK_NULL_HANDLE;
    }
    auto stamp = [&](uint32_t i) {
        if (queries) vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, i);
    };
#else
    auto stamp = [](uint32_t) {};
#endif
    // Keep the producer's wake-up short without boosting the provider's worker threads.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    auto stop = [sh] { return std::atomic_ref<uint32_t>(sh->stopRequested).load(std::memory_order_acquire) != 0u; };
    std::atomic_ref<uint32_t>(sh->helperReady).store(1u, std::memory_order_release);
    LOG("ready pid %lu\n", GetCurrentProcessId());

    for (uint64_t n = 0;; ++n) {
        // Wait for the renderer to publish picture n. Sequence n + 1 marks it;
        // anything larger means the renderer lapped the ring.
        UbUpscaleRingSlot& slot = sh->ring[n & (kRingSize - 1u)];
        const uint64_t target = n + 1u;
        for (;;) {
            const uint64_t seq = std::atomic_ref<uint64_t>(slot.sequence).load(std::memory_order_acquire);
            if (seq == target) break;
            if (seq > target) fail(kErrRing);
            if (stop()) quit(0);
            if (WaitForSingleObject(wake, INFINITE) != WAIT_OBJECT_0) fail(kErrShared);
        }
        const UbUpscaleRingSlot local = slot;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (std::atomic_ref<uint64_t>(slot.sequence).load(std::memory_order_acquire) != target ||
            local.frameEpoch != FrameEpoch(n) || !SamePictureSize(local,*sh))
            fail(kErrRing);
        const Picture pic{local.renderWidth, local.renderHeight, local.upscaleWidth, local.upscaleHeight,
                          local.jitterX, local.jitterY, local.frameTimeMs, local.cameraNear,
                          local.fovVerticalRad, local.preExposure > 0.f ? local.preExposure : 1.f,
                          n == 0 || local.reset != 0};

        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (vk.ResetFences(gpu.dev, 1, &fence) != VK_SUCCESS || vk.ResetCommandBuffer(cmd, 0) != VK_SUCCESS ||
            vk.BeginCommandBuffer(cmd, &bi) != VK_SUCCESS) fail(kErrSubmit);
#ifndef UB_RELEASE
        if (queries) vk.CmdResetQueryPool(cmd, queries, 0, 4);
#endif
        stamp(0);
        ownership(gpu, cmd, img, 0, kSharedImageCount, false);
        inputLayouts(vk, cmd, img, true);
        stamp(1);
        if (!backend->record(cmd, img, pic)) {
            vk.EndCommandBuffer(cmd);
            fail(kErrDispatch);
        }
        stamp(2);
        inputLayouts(vk, cmd, img, false);
        // Every write to the output must land before the latch says FINISHED.
        barrier(vk, cmd, img[kImgOutColor].image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        ownership(gpu, cmd, img, 0, kImgLatch, true);
        latch.record(vk, cmd, static_cast<uint32_t>(n & (kRingSize - 1u)), local.frameEpoch);
        ownership(gpu, cmd, img, kImgLatch, 1, true);
        stamp(3);
        if (vk.EndCommandBuffer(cmd) != VK_SUCCESS) fail(kErrSubmit);

        // Only this process signals even values while alive. A killed process
        // leaves no queued signal that can race a drain from the watcher.
        const uint64_t waitValue = 2u * n + 1u;
        VkTimelineSemaphoreSubmitInfo ts{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                         1, &waitValue, 0, nullptr};
        const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, &ts, 1, &timeline, &waitStage, 1, &cmd, 0, nullptr};
        if (vk.QueueSubmit(gpu.queue, 1, &si, fence) != VK_SUCCESS) fail(kErrSubmit);
        // The host watcher and kill-on-close job cover a stalled driver or parent exit.
        if (vk.WaitForFences(gpu.dev, 1, &fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) fail(kErrSubmit);
        std::atomic_ref<uint64_t>(sh->framesCompleted).store(n + 1, std::memory_order_release);
        VkSemaphoreSignalInfo done{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, nullptr, timeline, waitValue + 1};
        if (vk.SignalSemaphore(gpu.dev, &done) != VK_SUCCESS) fail(kErrSubmit);
#ifndef UB_RELEASE
        // No query or log on the path from the fence to the renderer's wake-up.
        if (queries) {
            auto& sample = sh->timestamps[n & (kRingSize - 1u)];
            if (vk.GetQueryPoolResults(gpu.dev, queries, 0, 4, sizeof(sample.tick), sample.tick,
                                       sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                sample.bits = gpu.traceBits;
                std::atomic_ref<uint32_t>(sample.epoch).store(local.frameEpoch, std::memory_order_release);
            }
        }
#endif
        if (n == 0 || (n+1) % 256 == 0) LOG("completed %llu\n", static_cast<unsigned long long>(n+1));
    }
}

// Probe the actual dispatch, including the latch pipeline. Use local
// scratch images and leave all driver cleanup to process exit.
bool probeOne(uint32_t method, const uint8_t luid[8]) {
    auto backend = makeBackend(method);
    if (!backend || !backend->loadDll()) return false;
    LOG("probe %s\n", backend->name());
    Gpu gpu;
    std::vector<const char*> instExts;
    uint32_t api = VK_API_VERSION_1_3;
    if (!backend->instanceExtensions(instExts, api) || !gpu.createInstance(instExts, api) ||
        !gpu.pickAdapter(luid) || !backend->createDevice(gpu)) return false;
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, gpu.family};
    VkCommandPool pool = VK_NULL_HANDLE;
    const Setup setup{1280, 720, 1920, 1080, 1};
    if (gpu.vk.CreateCommandPool(gpu.dev, &pci, nullptr, &pool) != VK_SUCCESS ||
        !backend->createContext(gpu, pool, setup)) return false;

    SharedImage img[kSharedImageCount]{};
    for (uint32_t i = 0; i < kSharedImageCount; ++i) {
        const uint32_t w = i == kImgLatch ? kRingSize : i == kImgOutColor ? setup.upscaleWidth : setup.renderWidth;
        const uint32_t h = i == kImgLatch ? 1u : i == kImgOutColor ? setup.upscaleHeight : setup.renderHeight;
        if (!gpu.image(i, w, h, 0, img[i], true)) return false;
    }
    LatchPass latch;
    if (!latch.create(gpu, img[kImgLatch])) return false;
    const bool ok = gpu.runOnce(pool, [&](VkCommandBuffer cmd) {
        const VkImageSubresourceRange sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (uint32_t i = 0; i < kSharedImageCount; ++i) {
            barrier(gpu.vk, cmd, img[i].image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkClearColorValue fill{};
            if (i == kImgInColor) fill.float32[0] = fill.float32[1] = fill.float32[2] = .5f;
            if (i == kImgInDepth) fill.float32[0] = 1.f;
            if (i == kImgLatch) fill.uint32[0] = LatchPending(1);
            gpu.vk.CmdClearColorImage(cmd, img[i].image, VK_IMAGE_LAYOUT_GENERAL, &fill, 1, &sub);
            barrier(gpu.vk, cmd, img[i].image, VK_IMAGE_LAYOUT_GENERAL,
                    i < kImgOutColor ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | (i < kImgOutColor ? 0 : VK_ACCESS_SHADER_WRITE_BIT),
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        }
        const Picture pic{setup.renderWidth, setup.renderHeight, setup.upscaleWidth, setup.upscaleHeight,
                          0, 0, 16.f, 1.f, 1.f, 1.f, true};
        if (!backend->record(cmd,img,pic)) return false;
        latch.record(gpu.vk,cmd,0,1);
        return true;
    });
    LOG("probe %s: %s\n", backend->name(), ok ? "available" : "refused");
    return ok;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // No error dialogs: a failure must end the process, never wait for a click.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetDllDirectoryW(L""); // drop the current folder from the DLL search
    g_dir = exeDir();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 3) return static_cast<int>(kErrArgs);
#ifndef UB_RELEASE
    const bool probing = std::wcscmp(argv[1], L"--probe") == 0;
    g_log = _wfopen((g_dir + (probing ? L"upscale64_probe.log" : L"upscale64.log")).c_str(), probing ? L"a" : L"w");
    // A lab run reads the signed libraries in place, outside the checkout.
    wchar_t kit[1024];
    DWORD len = GetEnvironmentVariableW(L"UB_UPSCALE_TEST_DIR",kit,1024);
    if (len >= 1024) return static_cast<int>(kErrArgs);
    if (len) {
        if (len < 3 || kit[1] != L':' || kit[2] != L'\\') return static_cast<int>(kErrArgs);
        g_dir = std::wstring(kit) + L"\\";
    }
#endif
    if (std::wcscmp(argv[1], L"--probe") == 0 && argc == 4) {
        uint8_t luid[8]{};
        if (!HexToLuid(argv[2], luid)) return static_cast<int>(kErrArgs);
        const uint32_t wanted = static_cast<uint32_t>(std::wcstoul(argv[3], nullptr, 0)) & kMethodMaskAll;
        uint32_t available = 0;
        // The renderer asks for one method per run, so a vendor DLL that
        // crashes takes only its own answer with it.
        for (uint32_t m = 4; m <= 6; ++m)
            if ((wanted & (1u << m)) && probeOne(m, luid)) available |= 1u << m;
        quit(ProbeExitCode(available));
    }
    if (std::wcscmp(argv[1], L"--run") == 0 && argc == 3) serve(_wcstoui64(argv[2], nullptr, 0));
    return static_cast<int>(kErrArgs);
}
