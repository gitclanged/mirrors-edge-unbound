#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#pragma warning(disable : 4324) // structure padded due to alignas(64)
#include <windows.h>
#include <vulkan/vulkan.h>

#if defined(_WIN64)
#ifndef _WINDOWS
#define _WINDOWS
#endif
#include <ffx_api.h>
#include <ffx_api_loader.h>
#include <vk/ffx_api_vk.h>
#include <xess/xess_vk.h>
#include <nvsdk_ngx_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <immintrin.h>
#include <vector>

#include "work_a_spv.h"
#include "helper_pass_spv.h"
#include "work_b_spv.h"
#include "synth_scene_spv.h"

namespace {

FILE* g_logFile = nullptr;

#define LOGF(...) do { \
    std::printf(__VA_ARGS__); \
    std::fflush(stdout); \
    if (g_logFile) { std::fprintf(g_logFile, __VA_ARGS__); std::fflush(g_logFile); } \
} while (0)

#define ERRF(...) do { \
    std::fprintf(stderr, __VA_ARGS__); \
    std::fflush(stderr); \
    if (g_logFile) { std::fprintf(g_logFile, __VA_ARGS__); std::fflush(g_logFile); } \
} while (0)

constexpr uint32_t kHandshakeMagic = 0x55425433u; // "UBT3"

struct GpuIdRecord {
    uint32_t found;
    uint32_t vendorId;
    uint32_t deviceId;
    uint32_t apiVersion;
    uint32_t driverVersion;
    uint32_t luidValid;
    uint32_t nodeMask;
    uint8_t deviceUUID[VK_UUID_SIZE];
    uint8_t driverUUID[VK_UUID_SIZE];
    uint8_t deviceLUID[VK_LUID_SIZE];
    char deviceName[256];
    char driverName[256];
    char driverInfo[256];
};

struct Step1Shared {
    uint32_t magic;
    uint32_t helperDone;
    uint64_t dupEventHandle;
    uint32_t dupEventSignaled;
    GpuIdRecord radeon64;
    GpuIdRecord arc64;
};

struct VkApi {
    HMODULE dll = nullptr;
    PFN_vkGetInstanceProcAddr GetInstanceProcAddr = nullptr;
    PFN_vkCreateInstance CreateInstance = nullptr;
    PFN_vkDestroyInstance DestroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceFeatures2 GetPhysicalDeviceFeatures2 = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties2 GetPhysicalDeviceMemoryProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 GetPhysicalDeviceImageFormatProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceExternalSemaphoreProperties GetPhysicalDeviceExternalSemaphoreProperties = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties EnumerateDeviceExtensionProperties = nullptr;
    PFN_vkCreateDevice CreateDevice = nullptr;
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;

    // Device functions
    PFN_vkDestroyDevice DestroyDevice = nullptr;
    PFN_vkGetDeviceQueue GetDeviceQueue = nullptr;
    PFN_vkQueueSubmit QueueSubmit = nullptr;
    PFN_vkQueueWaitIdle QueueWaitIdle = nullptr;
    PFN_vkDeviceWaitIdle DeviceWaitIdle = nullptr;
    PFN_vkCreateImage CreateImage = nullptr;
    PFN_vkDestroyImage DestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
    PFN_vkAllocateMemory AllocateMemory = nullptr;
    PFN_vkFreeMemory FreeMemory = nullptr;
    PFN_vkBindImageMemory BindImageMemory = nullptr;
    PFN_vkMapMemory MapMemory = nullptr;
    PFN_vkUnmapMemory UnmapMemory = nullptr;
    PFN_vkCreateImageView CreateImageView = nullptr;
    PFN_vkDestroyImageView DestroyImageView = nullptr;
    PFN_vkCreateBuffer CreateBuffer = nullptr;
    PFN_vkDestroyBuffer DestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory BindBufferMemory = nullptr;
    PFN_vkCreateSemaphore CreateSemaphore = nullptr;
    PFN_vkDestroySemaphore DestroySemaphore = nullptr;
    PFN_vkWaitSemaphores WaitSemaphores = nullptr;
    PFN_vkSignalSemaphore SignalSemaphore = nullptr;
    PFN_vkGetSemaphoreCounterValue GetSemaphoreCounterValue = nullptr;
    PFN_vkCreateFence CreateFence = nullptr;
    PFN_vkDestroyFence DestroyFence = nullptr;
    PFN_vkWaitForFences WaitForFences = nullptr;
    PFN_vkResetFences ResetFences = nullptr;
    PFN_vkCreateCommandPool CreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool DestroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers = nullptr;
    PFN_vkResetCommandBuffer ResetCommandBuffer = nullptr;
    PFN_vkBeginCommandBuffer BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer EndCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
    PFN_vkCmdBindPipeline CmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants CmdPushConstants = nullptr;
    PFN_vkCmdDispatch CmdDispatch = nullptr;
    PFN_vkCmdFillBuffer CmdFillBuffer = nullptr;
    PFN_vkCmdCopyImageToBuffer CmdCopyImageToBuffer = nullptr;
    PFN_vkCmdResetQueryPool CmdResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp CmdWriteTimestamp = nullptr;
    PFN_vkCreateQueryPool CreateQueryPool = nullptr;
    PFN_vkDestroyQueryPool DestroyQueryPool = nullptr;
    PFN_vkGetQueryPoolResults GetQueryPoolResults = nullptr;
    PFN_vkCreateShaderModule CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule DestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout CreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout = nullptr;
    PFN_vkCreateComputePipelines CreateComputePipelines = nullptr;
    PFN_vkDestroyPipeline DestroyPipeline = nullptr;
    PFN_vkCreateDescriptorPool CreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets = nullptr;
    PFN_vkGetMemoryWin32HandleKHR GetMemoryWin32HandleKHR = nullptr;
    PFN_vkGetSemaphoreWin32HandleKHR GetSemaphoreWin32HandleKHR = nullptr;
    PFN_vkImportSemaphoreWin32HandleKHR ImportSemaphoreWin32HandleKHR = nullptr;
    PFN_vkGetCalibratedTimestampsEXT GetCalibratedTimestampsEXT = nullptr;

    bool load() {
        dll = LoadLibraryW(L"vulkan-1.dll");
        if (!dll) return false;
        GetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            GetProcAddress(dll, "vkGetInstanceProcAddr"));
        if (!GetInstanceProcAddr) return false;
        CreateInstance = reinterpret_cast<PFN_vkCreateInstance>(
            GetInstanceProcAddr(nullptr, "vkCreateInstance"));
        return CreateInstance != nullptr;
    }

    bool loadInstance(VkInstance inst) {
        #define LOAD_INST(fn) \
            fn = reinterpret_cast<PFN_vk##fn>(GetInstanceProcAddr(inst, "vk" #fn)); \
            if (!fn) return false
        LOAD_INST(DestroyInstance);
        LOAD_INST(EnumeratePhysicalDevices);
        LOAD_INST(GetPhysicalDeviceProperties2);
        LOAD_INST(GetPhysicalDeviceFeatures2);
        LOAD_INST(GetPhysicalDeviceMemoryProperties2);
        LOAD_INST(GetPhysicalDeviceImageFormatProperties2);
        LOAD_INST(GetPhysicalDeviceExternalSemaphoreProperties);
        LOAD_INST(GetPhysicalDeviceMemoryProperties);
        LOAD_INST(GetPhysicalDeviceQueueFamilyProperties);
        LOAD_INST(EnumerateDeviceExtensionProperties);
        LOAD_INST(CreateDevice);
        LOAD_INST(GetDeviceProcAddr);
        #undef LOAD_INST
        return true;
    }

    bool loadDevice(VkDevice dev) {
        #define LOAD_DEV(fn) \
            fn = reinterpret_cast<PFN_vk##fn>(GetDeviceProcAddr(dev, "vk" #fn)); \
            if (!fn) return false
        LOAD_DEV(DestroyDevice);
        LOAD_DEV(GetDeviceQueue);
        LOAD_DEV(QueueSubmit);
        LOAD_DEV(QueueWaitIdle);
        LOAD_DEV(DeviceWaitIdle);
        LOAD_DEV(CreateImage);
        LOAD_DEV(DestroyImage);
        LOAD_DEV(GetImageMemoryRequirements);
        LOAD_DEV(AllocateMemory);
        LOAD_DEV(FreeMemory);
        LOAD_DEV(BindImageMemory);
        LOAD_DEV(MapMemory);
        LOAD_DEV(UnmapMemory);
        LOAD_DEV(CreateImageView);
        LOAD_DEV(DestroyImageView);
        LOAD_DEV(CreateBuffer);
        LOAD_DEV(DestroyBuffer);
        LOAD_DEV(GetBufferMemoryRequirements);
        LOAD_DEV(BindBufferMemory);
        LOAD_DEV(CreateSemaphore);
        LOAD_DEV(DestroySemaphore);
        LOAD_DEV(WaitSemaphores);
        LOAD_DEV(SignalSemaphore);
        LOAD_DEV(GetSemaphoreCounterValue);
        LOAD_DEV(CreateFence);
        LOAD_DEV(DestroyFence);
        LOAD_DEV(WaitForFences);
        LOAD_DEV(ResetFences);
        LOAD_DEV(CreateCommandPool);
        LOAD_DEV(DestroyCommandPool);
        LOAD_DEV(AllocateCommandBuffers);
        LOAD_DEV(ResetCommandBuffer);
        LOAD_DEV(BeginCommandBuffer);
        LOAD_DEV(EndCommandBuffer);
        LOAD_DEV(CmdPipelineBarrier);
        LOAD_DEV(CmdBindPipeline);
        LOAD_DEV(CmdBindDescriptorSets);
        LOAD_DEV(CmdPushConstants);
        LOAD_DEV(CmdDispatch);
        LOAD_DEV(CmdFillBuffer);
        LOAD_DEV(CmdCopyImageToBuffer);
        LOAD_DEV(CmdResetQueryPool);
        LOAD_DEV(CmdWriteTimestamp);
        LOAD_DEV(CreateQueryPool);
        LOAD_DEV(DestroyQueryPool);
        LOAD_DEV(GetQueryPoolResults);
        LOAD_DEV(CreateShaderModule);
        LOAD_DEV(DestroyShaderModule);
        LOAD_DEV(CreateDescriptorSetLayout);
        LOAD_DEV(DestroyDescriptorSetLayout);
        LOAD_DEV(CreatePipelineLayout);
        LOAD_DEV(DestroyPipelineLayout);
        LOAD_DEV(CreateComputePipelines);
        LOAD_DEV(DestroyPipeline);
        LOAD_DEV(CreateDescriptorPool);
        LOAD_DEV(DestroyDescriptorPool);
        LOAD_DEV(AllocateDescriptorSets);
        LOAD_DEV(UpdateDescriptorSets);
        LOAD_DEV(GetMemoryWin32HandleKHR);
        LOAD_DEV(GetSemaphoreWin32HandleKHR);
        LOAD_DEV(ImportSemaphoreWin32HandleKHR);
        #undef LOAD_DEV
        GetCalibratedTimestampsEXT = reinterpret_cast<PFN_vkGetCalibratedTimestampsEXT>(
            GetDeviceProcAddr(dev, "vkGetCalibratedTimestampsKHR"));
        if (!GetCalibratedTimestampsEXT) {
            GetCalibratedTimestampsEXT = reinterpret_cast<PFN_vkGetCalibratedTimestampsEXT>(
                GetDeviceProcAddr(dev, "vkGetCalibratedTimestampsEXT"));
        }
        return true;
    }
};

DWORD WINAPI WatchdogThread(LPVOID param) {
    DWORD limitMs = static_cast<DWORD>(reinterpret_cast<uintptr_t>(param));
    Sleep(limitMs);
    std::fprintf(stderr, "[%s] FAIL: 60s watchdog expired\n",
                 sizeof(void*) == 8 ? "x64" : "x86");
    std::fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 99);
    return 0;
}

void startWatchdog(DWORD limitMs = 55000) {
    HANDLE h = CreateThread(nullptr, 0, WatchdogThread,
                            reinterpret_cast<LPVOID>(static_cast<uintptr_t>(limitMs)), 0, nullptr);
    if (h) CloseHandle(h);
}

void printHex(const uint8_t* data, size_t len, char* out, size_t outSize) {
    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 3 <= outSize; ++i) {
        pos += static_cast<size_t>(std::snprintf(out + pos, outSize - pos, "%02x", data[i]));
    }
}

const char* tagBits() {
    return sizeof(void*) == 8 ? "x64" : "x86";
}

void queryGpuRecord(const VkApi& vk, VkPhysicalDevice pd, GpuIdRecord& out) {
    std::memset(&out, 0, sizeof(out));

    VkPhysicalDeviceVulkan12Properties p12{};
    p12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;

    VkPhysicalDeviceIDProperties idp{};
    idp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
    idp.pNext = &p12;

    VkPhysicalDeviceProperties2 p2{};
    p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    p2.pNext = &idp;

    vk.GetPhysicalDeviceProperties2(pd, &p2);

    out.found = 1;
    out.vendorId = p2.properties.vendorID;
    out.deviceId = p2.properties.deviceID;
    out.apiVersion = p2.properties.apiVersion;
    out.driverVersion = p2.properties.driverVersion;
    out.luidValid = idp.deviceLUIDValid;
    out.nodeMask = idp.deviceNodeMask;
    std::memcpy(out.deviceUUID, idp.deviceUUID, VK_UUID_SIZE);
    std::memcpy(out.driverUUID, idp.driverUUID, VK_UUID_SIZE);
    std::memcpy(out.deviceLUID, idp.deviceLUID, VK_LUID_SIZE);
    std::snprintf(out.deviceName, sizeof(out.deviceName), "%s", p2.properties.deviceName);
    std::snprintf(out.driverName, sizeof(out.driverName), "%s", p12.driverName);
    std::snprintf(out.driverInfo, sizeof(out.driverInfo), "%s", p12.driverInfo);
}

void printGpuRecord(const char* label, const GpuIdRecord& r) {
    char devUuid[VK_UUID_SIZE * 2 + 1]{};
    char drvUuid[VK_UUID_SIZE * 2 + 1]{};
    char luidHex[VK_LUID_SIZE * 2 + 1]{};
    printHex(r.deviceUUID, VK_UUID_SIZE, devUuid, sizeof(devUuid));
    printHex(r.driverUUID, VK_UUID_SIZE, drvUuid, sizeof(drvUuid));
    printHex(r.deviceLUID, VK_LUID_SIZE, luidHex, sizeof(luidHex));

    std::printf("[%s] GPU %s: %s (vendor=0x%04x device=0x%04x api=%u.%u.%u)\n",
                tagBits(), label, r.deviceName, r.vendorId, r.deviceId,
                VK_API_VERSION_MAJOR(r.apiVersion),
                VK_API_VERSION_MINOR(r.apiVersion),
                VK_API_VERSION_PATCH(r.apiVersion));
    std::printf("[%s]   driver    : %s | %s (raw=0x%08x)\n",
                tagBits(), r.driverName, r.driverInfo, r.driverVersion);
    std::printf("[%s]   deviceUUID: %s\n", tagBits(), devUuid);
    std::printf("[%s]   driverUUID: %s\n", tagBits(), drvUuid);
    std::printf("[%s]   deviceLUID: %s (valid=%u nodeMask=0x%x)\n",
                tagBits(), luidHex, r.luidValid, r.nodeMask);
}

void queryExternalFormats(const VkApi& vk, VkPhysicalDevice pd, const char* gpuLabel) {
    struct FmtCase {
        const char* name;
        VkFormat fmt;
    };
    const FmtCase fmts[] = {
        {"RGBA16F", VK_FORMAT_R16G16B16A16_SFLOAT},
        {"RG16F",   VK_FORMAT_R16G16_SFLOAT},
        {"R32F",    VK_FORMAT_R32_SFLOAT},
        {"R8_UNORM",VK_FORMAT_R8_UNORM},
        {"R8_UINT", VK_FORMAT_R8_UINT},
    };
    struct HandleCase {
        const char* name;
        VkExternalMemoryHandleTypeFlagBits bit;
    };
    const HandleCase handles[] = {
        {"OPAQUE_WIN32",  VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT},
        {"D3D12_RESOURCE",VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT},
        {"D3D11_TEXTURE", VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT},
    };

    const VkImageUsageFlags fullUsage =
        VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_STORAGE_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
        VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    std::printf("[%s] External image format properties (%s, 2D OPTIMAL SAMPLED|STORAGE|XFER):\n",
                tagBits(), gpuLabel);

    for (const auto& f : fmts) {
        for (const auto& h : handles) {
            VkPhysicalDeviceExternalImageFormatInfo extInfo{};
            extInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO;
            extInfo.handleType = h.bit;

            VkPhysicalDeviceImageFormatInfo2 fmtInfo{};
            fmtInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2;
            fmtInfo.pNext = &extInfo;
            fmtInfo.format = f.fmt;
            fmtInfo.type = VK_IMAGE_TYPE_2D;
            fmtInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            fmtInfo.usage = fullUsage;
            fmtInfo.flags = 0;

            VkExternalImageFormatProperties extProps{};
            extProps.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES;

            VkImageFormatProperties2 fmtProps{};
            fmtProps.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
            fmtProps.pNext = &extProps;

            VkResult vr = vk.GetPhysicalDeviceImageFormatProperties2(pd, &fmtInfo, &fmtProps);
            bool storageDropped = false;
            if (vr == VK_ERROR_FORMAT_NOT_SUPPORTED) {
                fmtInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT |
                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                VK_IMAGE_USAGE_TRANSFER_DST_BIT;
                vr = vk.GetPhysicalDeviceImageFormatProperties2(pd, &fmtInfo, &fmtProps);
                storageDropped = (vr == VK_SUCCESS);
            }

            if (vr != VK_SUCCESS) {
                std::printf("[%s]   %-8s %-14s -> err=%d\n",
                            tagBits(), f.name, h.name, static_cast<int>(vr));
            } else {
                const auto feat = extProps.externalMemoryProperties.externalMemoryFeatures;
                const bool ded = (feat & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) != 0;
                const bool exp = (feat & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) != 0;
                const bool imp = (feat & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) != 0;
                std::printf("[%s]   %-8s %-14s -> OK feat=0x%x (export=%d import=%d dedicatedOnly=%d%s) compat=0x%x max=%ux%u\n",
                            tagBits(), f.name, h.name, feat,
                            exp ? 1 : 0, imp ? 1 : 0, ded ? 1 : 0,
                            storageDropped ? " noStorage" : "",
                            extProps.externalMemoryProperties.compatibleHandleTypes,
                            fmtProps.imageFormatProperties.maxExtent.width,
                            fmtProps.imageFormatProperties.maxExtent.height);
            }
        }
    }

    struct SemCase {
        const char* name;
        VkExternalSemaphoreHandleTypeFlagBits bit;
    };
    const SemCase sems[] = {
        {"OPAQUE_WIN32", VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT},
        {"D3D12_FENCE",  VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT},
    };
    std::printf("[%s] External timeline semaphore properties (%s):\n", tagBits(), gpuLabel);
    for (const auto& s : sems) {
        VkSemaphoreTypeCreateInfo typeInfo{};
        typeInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        typeInfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        typeInfo.initialValue = 0;

        VkPhysicalDeviceExternalSemaphoreInfo semInfo{};
        semInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO;
        semInfo.pNext = &typeInfo;
        semInfo.handleType = s.bit;

        VkExternalSemaphoreProperties semProps{};
        semProps.sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES;
        vk.GetPhysicalDeviceExternalSemaphoreProperties(pd, &semInfo, &semProps);

        const auto feat = semProps.externalSemaphoreFeatures;
        std::printf("[%s]   TIMELINE %-14s -> feat=0x%x (export=%d import=%d) compat=0x%x\n",
                    tagBits(), s.name, feat,
                    (feat & VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT) ? 1 : 0,
                    (feat & VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT) ? 1 : 0,
                    semProps.compatibleHandleTypes);
    }
}

bool createVulkan13Instance(VkApi& vk, VkInstance& outInst) {
    if (!vk.load()) {
        std::fprintf(stderr, "[%s] failed to load vulkan-1.dll\n", tagBits());
        return false;
    }
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "unbound_bridge_test";
    app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app.pEngineName = "unbound";
    app.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;

    VkResult vr = vk.CreateInstance(&ci, nullptr, &outInst);
    if (vr != VK_SUCCESS) {
        std::fprintf(stderr, "[%s] vkCreateInstance failed: %d\n", tagBits(), static_cast<int>(vr));
        return false;
    }
    if (!vk.loadInstance(outInst)) {
        std::fprintf(stderr, "[%s] failed to load instance functions\n", tagBits());
        return false;
    }
    return true;
}

bool inspectDevices(const VkApi& vk, VkInstance inst,
                    VkPhysicalDevice& radeonPd, GpuIdRecord& radeonRec,
                    VkPhysicalDevice& arcPd, GpuIdRecord& arcRec) {
    radeonPd = VK_NULL_HANDLE;
    arcPd = VK_NULL_HANDLE;
    std::memset(&radeonRec, 0, sizeof(radeonRec));
    std::memset(&arcRec, 0, sizeof(arcRec));

    uint32_t count = 0;
    if (vk.EnumeratePhysicalDevices(inst, &count, nullptr) != VK_SUCCESS || count == 0) {
        std::fprintf(stderr, "[%s] no Vulkan physical devices found\n", tagBits());
        return false;
    }
    VkPhysicalDevice pds[16]{};
    if (count > 16) count = 16;
    vk.EnumeratePhysicalDevices(inst, &count, pds);

    for (uint32_t i = 0; i < count; ++i) {
        GpuIdRecord rec{};
        queryGpuRecord(vk, pds[i], rec);
        if (rec.vendorId == 0x1002 && radeonPd == VK_NULL_HANDLE) {
            radeonPd = pds[i];
            radeonRec = rec;
        } else if (rec.vendorId == 0x8086 && arcPd == VK_NULL_HANDLE) {
            arcPd = pds[i];
            arcRec = rec;
        }
    }
    return radeonPd != VK_NULL_HANDLE;
}

int runStep1Helper(uint64_t shmHandleVal, uint64_t readyEventVal) {
    HANDLE hMap = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shmHandleVal));
    HANDLE hReady = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(readyEventVal));
    auto* shared = static_cast<Step1Shared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Step1Shared)));
    if (!shared || shared->magic != kHandshakeMagic) {
        std::fprintf(stderr, "[x64] invalid shared mapping (ptr=%p)\n", static_cast<void*>(shared));
        return 2;
    }

    if (hReady) {
        WaitForSingleObject(hReady, 5000);
    }

    if (shared->dupEventHandle != 0) {
        HANDLE hDup = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->dupEventHandle));
        if (SetEvent(hDup)) {
            shared->dupEventSignaled = 1;
        }
        CloseHandle(hDup);
    }

    VkApi vk;
    VkInstance inst = VK_NULL_HANDLE;
    if (!createVulkan13Instance(vk, inst)) return 3;

    VkPhysicalDevice radeonPd = VK_NULL_HANDLE;
    VkPhysicalDevice arcPd = VK_NULL_HANDLE;
    if (!inspectDevices(vk, inst, radeonPd, shared->radeon64, arcPd, shared->arc64)) {
        vk.DestroyInstance(inst, nullptr);
        return 4;
    }

    printGpuRecord("Radeon", shared->radeon64);
    queryExternalFormats(vk, radeonPd, "Radeon");
    if (arcPd != VK_NULL_HANDLE) {
        printGpuRecord("Arc", shared->arc64);
        queryExternalFormats(vk, arcPd, "Arc");
    }

    MemoryBarrier();
    shared->helperDone = 1;
    std::fflush(stdout);

    vk.DestroyInstance(inst, nullptr);
    UnmapViewOfFile(shared);
    return 0;
}

int runStep1Host(const wchar_t* selfPath) {
    VkApi vk;
    VkInstance inst = VK_NULL_HANDLE;
    if (!createVulkan13Instance(vk, inst)) return 1;

    VkPhysicalDevice radeonPd = VK_NULL_HANDLE;
    VkPhysicalDevice arcPd = VK_NULL_HANDLE;
    GpuIdRecord radeon32{};
    GpuIdRecord arc32{};
    if (!inspectDevices(vk, inst, radeonPd, radeon32, arcPd, arc32)) {
        vk.DestroyInstance(inst, nullptr);
        return 2;
    }

    printGpuRecord("Radeon", radeon32);
    queryExternalFormats(vk, radeonPd, "Radeon");
    if (arcPd != VK_NULL_HANDLE) {
        printGpuRecord("Arc", arc32);
        queryExternalFormats(vk, arcPd, "Arc");
    }
    std::fflush(stdout);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                     0, sizeof(Step1Shared), nullptr);
    HANDLE hReady = CreateEventW(&sa, TRUE, FALSE, nullptr);
    HANDLE hLocalTestEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!hMap || !hReady || !hLocalTestEvent) {
        std::fprintf(stderr, "[x86] CreateFileMappingW/CreateEventW failed\n");
        return 3;
    }

    auto* shared = static_cast<Step1Shared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Step1Shared)));
    std::memset(shared, 0, sizeof(*shared));
    shared->magic = kHandshakeMagic;

    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    wchar_t helperPath[MAX_PATH]{};
    std::wcsncpy(helperPath, selfPath, MAX_PATH - 1);
    wchar_t* pos = std::wcsstr(helperPath, L"_x86.exe");
    if (!pos) {
        std::fprintf(stderr, "[x86] expected executable name ending with _x86.exe\n");
        return 4;
    }
    std::wcscpy(pos, L"_x64.exe");

    wchar_t cmdLine[512]{};
    std::swprintf(cmdLine, 512, L"\"%ls\" --helper --step 1 --shm 0x%llx --ready 0x%llx",
                  helperPath,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hMap)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hReady)));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(helperPath, cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        std::fprintf(stderr, "[x86] CreateProcessW(%ls) failed: %lu\n", helperPath, GetLastError());
        return 5;
    }
    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);

    HANDLE hDupInChild = nullptr;
    BOOL dupOk = DuplicateHandle(GetCurrentProcess(), hLocalTestEvent,
                                 pi.hProcess, &hDupInChild,
                                 0, FALSE, DUPLICATE_SAME_ACCESS);
    if (dupOk) {
        shared->dupEventHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hDupInChild));
    }
    MemoryBarrier();
    SetEvent(hReady);

    DWORD waitRes = WaitForSingleObject(pi.hProcess, 20000);
    DWORD exitCode = 999;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (waitRes != WAIT_OBJECT_0 || exitCode != 0 || !shared->helperDone) {
        std::fprintf(stderr, "[x86] helper failed: wait=%lu exit=%lu done=%u\n",
                     waitRes, exitCode, shared->helperDone);
        return 6;
    }

    const bool devUuidEq = std::memcmp(radeon32.deviceUUID, shared->radeon64.deviceUUID, VK_UUID_SIZE) == 0;
    const bool drvUuidEq = std::memcmp(radeon32.driverUUID, shared->radeon64.driverUUID, VK_UUID_SIZE) == 0;
    const bool luidEq = radeon32.luidValid && shared->radeon64.luidValid &&
                        std::memcmp(radeon32.deviceLUID, shared->radeon64.deviceLUID, VK_LUID_SIZE) == 0;
    const bool eventSignaled = (WaitForSingleObject(hLocalTestEvent, 0) == WAIT_OBJECT_0);

    std::printf("\n=== STEP 1 COMPARISON (x86 vs x64) ===\n");
    std::printf("Handle inheritance (x86 -> x64) : OK\n");
    std::printf("DuplicateHandle   (x86 -> x64)  : dupOk=%d childSignaled=%u hostObserved=%d\n",
                dupOk ? 1 : 0, shared->dupEventSignaled, eventSignaled ? 1 : 0);
    std::printf("Radeon deviceUUID equal         : %s\n", devUuidEq ? "YES" : "NO");
    std::printf("Radeon driverUUID equal         : %s\n", drvUuidEq ? "YES" : "NO");
    std::printf("Radeon deviceLUID equal         : %s\n", luidEq ? "YES" : "NO");

    if (arc32.found && shared->arc64.found) {
        const bool arcDevEq = std::memcmp(arc32.deviceUUID, shared->arc64.deviceUUID, VK_UUID_SIZE) == 0;
        const bool arcDrvEq = std::memcmp(arc32.driverUUID, shared->arc64.driverUUID, VK_UUID_SIZE) == 0;
        const bool arcLuidEq = arc32.luidValid && shared->arc64.luidValid &&
                               std::memcmp(arc32.deviceLUID, shared->arc64.deviceLUID, VK_LUID_SIZE) == 0;
        std::printf("Arc    deviceUUID equal         : %s\n", arcDevEq ? "YES" : "NO");
        std::printf("Arc    driverUUID equal         : %s\n", arcDrvEq ? "YES" : "NO");
        std::printf("Arc    deviceLUID equal         : %s\n", arcLuidEq ? "YES" : "NO");
    }

    UnmapViewOfFile(shared);
    CloseHandle(hLocalTestEvent);
    CloseHandle(hReady);
    CloseHandle(hMap);
    if (hJob) CloseHandle(hJob);
    vk.DestroyInstance(inst, nullptr);
    return 0;
}

// ---------------------------------------------------------------------------
// STEP 2 / 3 / 4: Shared images, exportable timeline semaphore, parameter ring
// ---------------------------------------------------------------------------

constexpr uint32_t kWidth = 2560;
constexpr uint32_t kHeight = 1440;
constexpr uint32_t kNumImages = 5; // 0:inColor, 1:inMotion, 2:inDepth, 3:inMask, 4:outColor
constexpr uint32_t kRingSize = 16;

const VkFormat kImgFormats[kNumImages] = {
    VK_FORMAT_R16G16B16A16_SFLOAT,
    VK_FORMAT_R16G16_SFLOAT,
    VK_FORMAT_R32_SFLOAT,
    VK_FORMAT_R8_UNORM,
    VK_FORMAT_R16G16B16A16_SFLOAT,
};

struct alignas(64) FrameRingSlot {
    uint64_t sequence;
    uint32_t frameIndex;
    uint32_t renderWidth;
    uint32_t renderHeight;
    uint32_t upscaleWidth;
    uint32_t upscaleHeight;
    float jitterX;
    float jitterY;
    float frameTimeMs;
    uint32_t reset;
    uint32_t stride;
    uint32_t pad[3];
};

uint32_t computeRingTag(const FrameRingSlot& s) {
    int32_t jx = static_cast<int32_t>(std::lround(s.jitterX * 1024.0f));
    int32_t jy = static_cast<int32_t>(std::lround(s.jitterY * 1024.0f));
    uint32_t dt = static_cast<uint32_t>(std::lround(s.frameTimeMs * 100.0f));
    uint32_t jc = static_cast<uint32_t>((jx * 31) ^ (jy * 17) ^ static_cast<int32_t>(dt));
    return (s.frameIndex * 7u + s.renderWidth + s.renderHeight +
            s.upscaleWidth * 3u + s.upscaleHeight * 5u + s.reset * 13u + jc) & 1023u;
}

struct BridgeShared {
    uint32_t magic;
    uint32_t totalFrames;
    uint32_t helperReady;
    uint32_t helperFailed;
    uint32_t stopRequested;
    uint32_t useComputeQueue;
    uint32_t highPriority;
    uint32_t globalPrioGranted;
    uint64_t imgHandles[kNumImages];
    uint64_t semHandle;
    float helperTimestampPeriodNs;
    uint32_t helperFramesDone;
    uint32_t helperDetached;
    uint32_t faultPauseFrame;
    uint32_t faultPauseMs;
    uint64_t hostProcHandle;
    FrameRingSlot ring[kRingSize];
};

struct ErrBufferData {
    uint32_t badPixels;
    uint32_t firstFrame;
    uint32_t firstX;
    uint32_t firstY;
    uint32_t got[4];
    uint32_t expected[4];
    uint32_t skipHelperFrame;
};

struct SharedImageObj {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

struct ComputePipe {
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

struct BridgeVk {
    VkApi vk;
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    uint32_t gfxFamily = UINT32_MAX;
    uint32_t compFamily = UINT32_MAX;
    float timestampPeriodNs = 1.0f;
    bool prioGranted = false;

    uint32_t findMemType(uint32_t typeBits, VkMemoryPropertyFlags req) const {
        VkPhysicalDeviceMemoryProperties mp{};
        vk.GetPhysicalDeviceMemoryProperties(pd, &mp);
        for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
            if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & req) == req) {
                return i;
            }
        }
        return UINT32_MAX;
    }

    bool hasDeviceExt(const char* name) const {
        uint32_t count = 0;
        vk.EnumerateDeviceExtensionProperties(pd, nullptr, &count, nullptr);
        if (!count) return false;
        VkExtensionProperties props[256]{};
        if (count > 256) count = 256;
        vk.EnumerateDeviceExtensionProperties(pd, nullptr, &count, props);
        for (uint32_t i = 0; i < count; ++i) {
            if (std::strcmp(props[i].extensionName, name) == 0) return true;
        }
        return false;
    }

    bool init(bool preferAsyncCompute, bool wantHighPriority) {
        if (!createVulkan13Instance(vk, inst)) return false;
        GpuIdRecord rad{}, arc{};
        VkPhysicalDevice arcPd = VK_NULL_HANDLE;
        if (!inspectDevices(vk, inst, pd, rad, arcPd, arc)) return false;

        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        vk.GetPhysicalDeviceProperties2(pd, &p2);
        timestampPeriodNs = p2.properties.limits.timestampPeriod;

        uint32_t qCount = 0;
        vk.GetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
        VkQueueFamilyProperties qProps[16]{};
        if (qCount > 16) qCount = 16;
        vk.GetPhysicalDeviceQueueFamilyProperties(pd, &qCount, qProps);
        for (uint32_t i = 0; i < qCount; ++i) {
            if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
                (qProps[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && gfxFamily == UINT32_MAX) {
                gfxFamily = i;
            } else if (!(qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
                       (qProps[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && compFamily == UINT32_MAX) {
                compFamily = i;
            }
        }
        if (gfxFamily == UINT32_MAX) return false;
        queueFamily = (preferAsyncCompute && compFamily != UINT32_MAX) ? compFamily : gfxFamily;

        const char* exts[8]{};
        uint32_t extCount = 0;
        exts[extCount++] = VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
        exts[extCount++] = VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME;

        const bool hasGlobalPrioKhr = wantHighPriority && hasDeviceExt(VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME);
        const bool hasGlobalPrioExt = wantHighPriority && !hasGlobalPrioKhr && hasDeviceExt(VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME);
        if (hasGlobalPrioKhr) exts[extCount++] = VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME;
        else if (hasGlobalPrioExt) exts[extCount++] = VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME;

        const uint32_t baseExtCountWithCalib = [&]() {
            uint32_t c = 2;
            return c;
        }();
        bool hasCalibKhr = hasDeviceExt("VK_KHR_calibrated_timestamps");
        bool hasCalibExt = !hasCalibKhr && hasDeviceExt(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
        if (hasCalibKhr) exts[extCount++] = "VK_KHR_calibrated_timestamps";
        else if (hasCalibExt) exts[extCount++] = VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
        (void)baseExtCountWithCalib;

        float qPrio = 1.0f;
        VkDeviceQueueGlobalPriorityCreateInfoKHR gpInfo{};
        gpInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR;
        gpInfo.globalPriority = VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR;

        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = queueFamily;
        qci.queueCount = 1;
        qci.pQueuePriorities = &qPrio;
        if (hasGlobalPrioKhr || hasGlobalPrioExt) qci.pNext = &gpInfo;

        VkPhysicalDeviceGlobalPriorityQueryFeaturesKHR gpFeat{};
        gpFeat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GLOBAL_PRIORITY_QUERY_FEATURES_KHR;
        gpFeat.globalPriorityQuery = VK_TRUE;

        VkPhysicalDeviceVulkan12Features f12{};
        f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        f12.timelineSemaphore = VK_TRUE;
        if (hasGlobalPrioKhr) f12.pNext = &gpFeat;

        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.pNext = &f12;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = extCount;
        dci.ppEnabledExtensionNames = exts;

        VkResult vr = vk.CreateDevice(pd, &dci, nullptr, &dev);
        if (vr == VK_SUCCESS && (hasGlobalPrioKhr || hasGlobalPrioExt)) {
            prioGranted = true;
        } else if (vr != VK_SUCCESS && qci.pNext != nullptr) {
            ERRF("[%s] high global priority rejected (vr=%d), retrying normal priority\n",
                 tagBits(), static_cast<int>(vr));
            qci.pNext = nullptr;
            f12.pNext = nullptr;
            extCount = 0;
            exts[extCount++] = VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
            exts[extCount++] = VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME;
            if (hasCalibKhr) exts[extCount++] = "VK_KHR_calibrated_timestamps";
            else if (hasCalibExt) exts[extCount++] = VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
            dci.enabledExtensionCount = extCount;
            vr = vk.CreateDevice(pd, &dci, nullptr, &dev);
        }
        if (vr != VK_SUCCESS) {
            ERRF("[%s] vkCreateDevice failed: %d\n", tagBits(), static_cast<int>(vr));
            return false;
        }
        if (!vk.loadDevice(dev)) {
            ERRF("[%s] loadDevice failed\n", tagBits());
            return false;
        }
        vk.GetDeviceQueue(dev, queueFamily, 0, &queue);
        return true;
    }

    bool calibrateGpuToQpc(int64_t& outGpuTicks, int64_t& outQpcTicks) const {
        if (!vk.GetCalibratedTimestampsEXT) return false;
        VkCalibratedTimestampInfoEXT infos[2]{};
        infos[0].sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT;
        infos[0].timeDomain = VK_TIME_DOMAIN_DEVICE_EXT;
        infos[1].sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT;
        infos[1].timeDomain = VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_EXT;
        uint64_t ts[2]{};
        uint64_t maxDev = 0;
        if (vk.GetCalibratedTimestampsEXT(dev, 2, infos, ts, &maxDev) != VK_SUCCESS) return false;
        outGpuTicks = static_cast<int64_t>(ts[0]);
        outQpcTicks = static_cast<int64_t>(ts[1]);
        return true;
    }

    bool createOrImportImage(VkFormat fmt, uint32_t w, uint32_t h,
                             bool exportMem, HANDLE importHandle,
                             SharedImageObj& out, HANDLE* outExportHandle) {
        VkExternalMemoryImageCreateInfo extImg{};
        extImg.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
        extImg.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;

        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.pNext = &extImg;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = fmt;
        ici.extent = {w, h, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VkResult vr = vk.CreateImage(dev, &ici, nullptr, &out.image);
        if (vr != VK_SUCCESS) {
            ERRF("[%s] CreateImage(fmt=%d) failed: %d\n", tagBits(), static_cast<int>(fmt), static_cast<int>(vr));
            return false;
        }

        VkMemoryRequirements mr{};
        vk.GetImageMemoryRequirements(dev, out.image, &mr);
        uint32_t memIdx = findMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memIdx == UINT32_MAX) return false;

        VkMemoryDedicatedAllocateInfo ded{};
        ded.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
        ded.image = out.image;

        VkExportMemoryAllocateInfo expAlloc{};
        expAlloc.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
        expAlloc.pNext = &ded;
        expAlloc.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;

        VkImportMemoryWin32HandleInfoKHR impAlloc{};
        impAlloc.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
        impAlloc.pNext = &ded;
        impAlloc.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        impAlloc.handle = importHandle;

        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.pNext = exportMem ? static_cast<const void*>(&expAlloc) : static_cast<const void*>(&impAlloc);
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = memIdx;

        if (vk.AllocateMemory(dev, &mai, nullptr, &out.memory) != VK_SUCCESS) return false;
        if (!exportMem && importHandle) CloseHandle(importHandle);
        if (vk.BindImageMemory(dev, out.image, out.memory, 0) != VK_SUCCESS) return false;

        if (exportMem && outExportHandle) {
            VkMemoryGetWin32HandleInfoKHR ghi{};
            ghi.sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR;
            ghi.memory = out.memory;
            ghi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
            if (vk.GetMemoryWin32HandleKHR(dev, &ghi, outExportHandle) != VK_SUCCESS) return false;
        }

        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = out.image;
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = fmt;
        ivci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        return vk.CreateImageView(dev, &ivci, nullptr, &out.view) == VK_SUCCESS;
    }

    void destroyImage(SharedImageObj& img) {
        if (img.view) vk.DestroyImageView(dev, img.view, nullptr);
        if (img.image) vk.DestroyImage(dev, img.image, nullptr);
        if (img.memory) vk.FreeMemory(dev, img.memory, nullptr);
        img = {};
    }

    bool createTimelineSemaphore(bool exportSem, HANDLE importHandle,
                                 VkSemaphore& outSem, HANDLE* outExportHandle) {
        VkExportSemaphoreCreateInfo esci{};
        esci.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO;
        esci.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;

        VkSemaphoreTypeCreateInfo stci{};
        stci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        stci.pNext = exportSem ? &esci : nullptr;
        stci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        stci.initialValue = 0;

        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        sci.pNext = &stci;

        if (vk.CreateSemaphore(dev, &sci, nullptr, &outSem) != VK_SUCCESS) return false;

        if (exportSem && outExportHandle) {
            VkSemaphoreGetWin32HandleInfoKHR ghi{};
            ghi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR;
            ghi.semaphore = outSem;
            ghi.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
            return vk.GetSemaphoreWin32HandleKHR(dev, &ghi, outExportHandle) == VK_SUCCESS;
        }
        if (!exportSem && importHandle) {
            VkImportSemaphoreWin32HandleInfoKHR ihi{};
            ihi.sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR;
            ihi.semaphore = outSem;
            ihi.flags = 0;
            ihi.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
            ihi.handle = importHandle;
            VkResult vr = vk.ImportSemaphoreWin32HandleKHR(dev, &ihi);
            CloseHandle(importHandle);
            return vr == VK_SUCCESS;
        }
        return true;
    }

    bool createComputePipe(const uint32_t* spv, size_t spvBytes,
                           const VkDescriptorSetLayoutBinding* bindings, uint32_t bindingCount,
                           uint32_t pushBytes, ComputePipe& out) {
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = bindingCount;
        dslci.pBindings = bindings;
        if (vk.CreateDescriptorSetLayout(dev, &dslci, nullptr, &out.dsl) != VK_SUCCESS) return false;

        VkPushConstantRange pcr{};
        pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        pcr.offset = 0;
        pcr.size = pushBytes;

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &out.dsl;
        if (pushBytes > 0) {
            plci.pushConstantRangeCount = 1;
            plci.pPushConstantRanges = &pcr;
        }
        if (vk.CreatePipelineLayout(dev, &plci, nullptr, &out.layout) != VK_SUCCESS) return false;

        VkShaderModuleCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = spvBytes;
        smci.pCode = spv;
        VkShaderModule sm = VK_NULL_HANDLE;
        if (vk.CreateShaderModule(dev, &smci, nullptr, &sm) != VK_SUCCESS) return false;

        VkComputePipelineCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpci.stage.module = sm;
        cpci.stage.pName = "main";
        cpci.layout = out.layout;

        VkResult vr = vk.CreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpci, nullptr, &out.pipeline);
        vk.DestroyShaderModule(dev, sm, nullptr);
        return vr == VK_SUCCESS;
    }

    void destroyComputePipe(ComputePipe& p) {
        if (p.pipeline) vk.DestroyPipeline(dev, p.pipeline, nullptr);
        if (p.layout) vk.DestroyPipelineLayout(dev, p.layout, nullptr);
        if (p.dsl) vk.DestroyDescriptorSetLayout(dev, p.dsl, nullptr);
        p = {};
    }

    void shutdown() {
        if (dev) {
            vk.DeviceWaitIdle(dev);
            vk.DestroyDevice(dev, nullptr);
            dev = VK_NULL_HANDLE;
        }
        if (inst) {
            vk.DestroyInstance(inst, nullptr);
            inst = VK_NULL_HANDLE;
        }
    }
};

struct PushWorkA {
    uint32_t frameIndex;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
};

struct PushHelper {
    uint32_t frameIndex;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t ringTag;
};

struct PushWorkB {
    uint32_t frameIndex;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t ringTag;
    uint32_t fallbackMode;
};

void cmdComputeBarrier(const VkApi& vk, VkCommandBuffer cmd,
                       VkAccessFlags srcAccess, VkAccessFlags dstAccess) {
    VkMemoryBarrier mb{};
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = srcAccess;
    mb.dstAccessMask = dstAccess;
    vk.CmdPipelineBarrier(cmd,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                          0, 1, &mb, 0, nullptr, 0, nullptr);
}

int runStep2Helper(uint64_t shmHandleVal, uint64_t startEventVal) {
    HANDLE hMap = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shmHandleVal));
    HANDLE hStart = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(startEventVal));
    auto* shared = static_cast<BridgeShared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(BridgeShared)));
    if (!shared || shared->magic != kHandshakeMagic) {
        std::fprintf(stderr, "[x64] step2 invalid shared mapping\n");
        return 2;
    }
    if (hStart) WaitForSingleObject(hStart, 10000);

    BridgeVk bvk;
    if (!bvk.init(shared->useComputeQueue != 0, shared->highPriority != 0)) {
        shared->helperFailed = 1;
        return 3;
    }
    shared->globalPrioGranted = bvk.prioGranted ? 1u : 0u;
    shared->helperTimestampPeriodNs = bvk.timestampPeriodNs;

    SharedImageObj imgs[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        HANDLE hImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->imgHandles[i]));
        if (!bvk.createOrImportImage(kImgFormats[i], kWidth, kHeight, false, hImp, imgs[i], nullptr)) {
            std::fprintf(stderr, "[x64] failed to import image %u\n", i);
            shared->helperFailed = 1;
            return 4;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE hSemImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->semHandle));
    if (!bvk.createTimelineSemaphore(false, hSemImp, timeline, nullptr)) {
        std::fprintf(stderr, "[x64] failed to import timeline semaphore\n");
        shared->helperFailed = 1;
        return 5;
    }

    VkDescriptorSetLayoutBinding bindings[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipe{};
    if (!bvk.createComputePipe(g_spv_helper_pass, sizeof(g_spv_helper_pass),
                               bindings, 5, sizeof(PushHelper), pipe)) {
        std::fprintf(stderr, "[x64] failed to create helper compute pipeline\n");
        shared->helperFailed = 1;
        return 6;
    }

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 1, &pipe.dsl};
    VkDescriptorSet dset = VK_NULL_HANDLE;
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, &dset);

    VkDescriptorImageInfo dii[5]{};
    VkWriteDescriptorSet writes[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        dii[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = dset;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &dii[i];
    }
    bvk.vk.UpdateDescriptorSets(bvk.dev, 5, writes, 0, nullptr);

    constexpr uint32_t kHelperSlots = 4;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer cmds[kHelperSlots]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, kHelperSlots};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, cmds);

    VkFence fences[kHelperSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHelperSlots; ++i) {
        bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);
    }

    std::atomic_ref<uint32_t>(shared->helperReady).store(1u, std::memory_order_release);

    const uint32_t total = shared->totalFrames;
    for (uint32_t n = 0; n < total; ++n) {
        auto& slotRef = shared->ring[n % kRingSize];
        const uint64_t targetSeq = static_cast<uint64_t>(n) + 1ull;
        while (std::atomic_ref<uint64_t>(slotRef.sequence).load(std::memory_order_acquire) != targetSeq) {
            if (std::atomic_ref<uint32_t>(shared->stopRequested).load(std::memory_order_acquire) != 0u) {
                goto cleanup;
            }
            _mm_pause();
        }
        FrameRingSlot local = slotRef;

        const uint32_t s = n % kHelperSlots;
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        VkCommandBuffer cmd = cmds[s];
        bvk.vk.ResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(cmd, &bi);

        cmdComputeBarrier(bvk.vk, cmd, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.pipeline);
        bvk.vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.layout, 0, 1, &dset, 0, nullptr);

        PushHelper pc{};
        pc.frameIndex = local.frameIndex;
        pc.width = local.upscaleWidth;
        pc.height = local.upscaleHeight;
        pc.stride = local.stride;
        pc.ringTag = computeRingTag(local);
        bvk.vk.CmdPushConstants(cmd, pipe.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);

        const uint32_t gx = ((local.upscaleWidth + local.stride - 1u) / local.stride + 15u) / 16u;
        const uint32_t gy = ((local.upscaleHeight + local.stride - 1u) / local.stride + 15u) / 16u;
        bvk.vk.CmdDispatch(cmd, gx, gy, 1);

        cmdComputeBarrier(bvk.vk, cmd, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.EndCommandBuffer(cmd);

        const uint64_t waitVal = 2ull * n + 1ull;
        const uint64_t sigVal  = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssi{};
        tssi.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
        tssi.waitSemaphoreValueCount = 1;
        tssi.pWaitSemaphoreValues = &waitVal;
        tssi.signalSemaphoreValueCount = 1;
        tssi.pSignalSemaphoreValues = &sigVal;

        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.pNext = &tssi;
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &timeline;
        si.pWaitDstStageMask = &waitStage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &timeline;

        if (bvk.vk.QueueSubmit(bvk.queue, 1, &si, fences[s]) != VK_SUCCESS) {
            std::fprintf(stderr, "[x64] QueueSubmit failed at frame %u\n", n);
            shared->helperFailed = 1;
            break;
        }
    }

    bvk.vk.QueueWaitIdle(bvk.queue);
    std::atomic_ref<uint32_t>(shared->helperFramesDone).store(total, std::memory_order_release);

cleanup:
    bvk.vk.DeviceWaitIdle(bvk.dev);
    for (uint32_t i = 0; i < kHelperSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipe);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();
    UnmapViewOfFile(shared);
    return 0;
}

int runStep2Host(const wchar_t* selfPath, uint32_t totalFrames) {
    BridgeVk bvk;
    if (!bvk.init(false, false)) return 1;

    SharedImageObj imgs[kNumImages]{};
    HANDLE localImgHandles[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        if (!bvk.createOrImportImage(kImgFormats[i], kWidth, kHeight, true, nullptr,
                                     imgs[i], &localImgHandles[i])) {
            std::fprintf(stderr, "[x86] failed to create exportable image %u\n", i);
            return 2;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE localSemHandle = nullptr;
    if (!bvk.createTimelineSemaphore(true, nullptr, timeline, &localSemHandle)) {
        std::fprintf(stderr, "[x86] failed to create exportable timeline semaphore\n");
        return 3;
    }

    // Host-visible error counter SSBO for Work B
    VkBuffer errBuf = VK_NULL_HANDLE;
    VkDeviceMemory errMem = VK_NULL_HANDLE;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = sizeof(ErrBufferData);
    bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (bvk.vk.CreateBuffer(bvk.dev, &bci, nullptr, &errBuf) != VK_SUCCESS) return 4;

    VkMemoryRequirements bmr{};
    bvk.vk.GetBufferMemoryRequirements(bvk.dev, errBuf, &bmr);
    uint32_t hostMemIdx = bvk.findMemType(
        bmr.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (hostMemIdx == UINT32_MAX) return 4;
    VkMemoryAllocateInfo bmai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, bmr.size, hostMemIdx};
    if (bvk.vk.AllocateMemory(bvk.dev, &bmai, nullptr, &errMem) != VK_SUCCESS) return 4;
    bvk.vk.BindBufferMemory(bvk.dev, errBuf, errMem, 0);

    ErrBufferData* errPtr = nullptr;
    bvk.vk.MapMemory(bvk.dev, errMem, 0, sizeof(ErrBufferData), 0, reinterpret_cast<void**>(&errPtr));
    std::memset(errPtr, 0, sizeof(ErrBufferData));

    // Compute pipelines for Work A and Work B
    VkDescriptorSetLayoutBinding bindA[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindA[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipeA{};
    if (!bvk.createComputePipe(g_spv_work_a, sizeof(g_spv_work_a), bindA, 4, sizeof(PushWorkA), pipeA)) {
        return 5;
    }

    VkDescriptorSetLayoutBinding bindB[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    };
    ComputePipe pipeB{};
    if (!bvk.createComputePipe(g_spv_work_b, sizeof(g_spv_work_b), bindB, 2, sizeof(PushWorkB), pipeB)) {
        return 5;
    }

    VkDescriptorPoolSize poolSizes[2] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
    };
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2, 2, poolSizes};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSetLayout dsls[2] = {pipeA.dsl, pipeB.dsl};
    VkDescriptorSet dsets[2]{};
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 2, dsls};
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, dsets);

    VkDescriptorImageInfo diiA[4]{};
    VkWriteDescriptorSet writes[6]{};
    for (uint32_t i = 0; i < 4; ++i) {
        diiA[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = dsets[0];
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &diiA[i];
    }
    VkDescriptorImageInfo diiB{VK_NULL_HANDLE, imgs[4].view, VK_IMAGE_LAYOUT_GENERAL};
    writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[4].dstSet = dsets[1];
    writes[4].dstBinding = 0;
    writes[4].descriptorCount = 1;
    writes[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[4].pImageInfo = &diiB;

    VkDescriptorBufferInfo dbiB{errBuf, 0, sizeof(ErrBufferData)};
    writes[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[5].dstSet = dsets[1];
    writes[5].dstBinding = 1;
    writes[5].descriptorCount = 1;
    writes[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[5].pBufferInfo = &dbiB;
    bvk.vk.UpdateDescriptorSets(bvk.dev, 6, writes, 0, nullptr);

    // Command pool + 1 init cmd + 2 frame slots (Work A + Work B each -> at most 2 frames in flight)
    constexpr uint32_t kHostSlots = 2;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer initCmd = VK_NULL_HANDLE;
    VkCommandBuffer cmdA[kHostSlots]{};
    VkCommandBuffer cmdB[kHostSlots]{};
    VkCommandBuffer allCmds[1 + kHostSlots * 2]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 + kHostSlots * 2};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    initCmd = allCmds[0];
    for (uint32_t i = 0; i < kHostSlots; ++i) {
        cmdA[i] = allCmds[1 + i * 2];
        cmdB[i] = allCmds[2 + i * 2];
    }

    // One-time transition of all 5 shared images to VK_IMAGE_LAYOUT_GENERAL
    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(initCmd, &bi);
        VkImageMemoryBarrier imbs[kNumImages]{};
        for (uint32_t i = 0; i < kNumImages; ++i) {
            imbs[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            imbs[i].srcAccessMask = 0;
            imbs[i].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            imbs[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            imbs[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            imbs[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].image = imgs[i].image;
            imbs[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        bvk.vk.CmdPipelineBarrier(initCmd,
                                  VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                  0, 0, nullptr, 0, nullptr, kNumImages, imbs);
        bvk.vk.EndCommandBuffer(initCmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &initCmd, 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kHostSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHostSlots; ++i) {
        bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);
    }

    // Shared memory & helper process spawn
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                     0, sizeof(BridgeShared), nullptr);
    HANDLE hStart = CreateEventW(&sa, TRUE, FALSE, nullptr);
    if (!hMap || !hStart) return 6;

    auto* shared = static_cast<BridgeShared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(BridgeShared)));
    std::memset(shared, 0, sizeof(*shared));
    shared->magic = kHandshakeMagic;
    shared->totalFrames = totalFrames;

    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    wchar_t helperPath[MAX_PATH]{};
    std::wcsncpy(helperPath, selfPath, MAX_PATH - 1);
    wchar_t* pos = std::wcsstr(helperPath, L"_x86.exe");
    if (!pos) return 7;
    std::wcscpy(pos, L"_x64.exe");

    wchar_t cmdLine[512]{};
    std::swprintf(cmdLine, 512, L"\"%ls\" --helper --step 2 --shm 0x%llx --ready 0x%llx",
                  helperPath,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hMap)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hStart)));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(helperPath, cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        std::fprintf(stderr, "[x86] CreateProcessW failed: %lu\n", GetLastError());
        return 8;
    }
    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);

    for (uint32_t i = 0; i < kNumImages; ++i) {
        HANDLE hDup = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), localImgHandles[i], pi.hProcess, &hDup,
                             0, FALSE, DUPLICATE_SAME_ACCESS)) {
            return 9;
        }
        CloseHandle(localImgHandles[i]);
        shared->imgHandles[i] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hDup));
    }
    {
        HANDLE hSemDup = nullptr;
        if (!DuplicateHandle(GetCurrentProcess(), localSemHandle, pi.hProcess, &hSemDup,
                             0, FALSE, DUPLICATE_SAME_ACCESS)) {
            return 9;
        }
        CloseHandle(localSemHandle);
        shared->semHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hSemDup));
    }

    MemoryBarrier();
    SetEvent(hStart);

    // Wait once for helper initialization before starting the 10,000-picture timed stream
    while (std::atomic_ref<uint32_t>(shared->helperReady).load(std::memory_order_acquire) == 0u) {
        if (std::atomic_ref<uint32_t>(shared->helperFailed).load(std::memory_order_acquire) != 0u ||
            WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            std::fprintf(stderr, "[x86] helper failed during startup\n");
            return 10;
        }
        Sleep(1);
    }

    LARGE_INTEGER qpcFreq{}, qpcStart{}, qpcEnd{};
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&qpcStart);

    const uint32_t gx = (kWidth + 15u) / 16u;
    const uint32_t gy = (kHeight + 15u) / 16u;

    for (uint32_t n = 0; n < totalFrames; ++n) {
        const uint32_t s = n % kHostSlots;
        // At most 2 pictures in flight on x86: wait only for slot reuse (n - 2), never for helper on n
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        // Publish parameters in ring right before submitting Work A
        FrameRingSlot local{};
        local.frameIndex = n + 1u;
        local.renderWidth = kWidth;
        local.renderHeight = kHeight;
        local.upscaleWidth = kWidth;
        local.upscaleHeight = kHeight;
        local.jitterX = (static_cast<float>((n * 3u) % 16u) / 16.0f) - 0.5f;
        local.jitterY = (static_cast<float>((n * 7u) % 16u) / 16.0f) - 0.5f;
        local.frameTimeMs = 1.0f + static_cast<float>(n % 5u) * 0.25f;
        local.reset = (n == 0u || (n % 2500u) == 0u) ? 1u : 0u;
        local.stride = 1u;
        const uint32_t expectedRingTag = computeRingTag(local);

        auto& ringSlot = shared->ring[n % kRingSize];
        ringSlot.frameIndex = local.frameIndex;
        ringSlot.renderWidth = local.renderWidth;
        ringSlot.renderHeight = local.renderHeight;
        ringSlot.upscaleWidth = local.upscaleWidth;
        ringSlot.upscaleHeight = local.upscaleHeight;
        ringSlot.jitterX = local.jitterX;
        ringSlot.jitterY = local.jitterY;
        ringSlot.frameTimeMs = local.frameTimeMs;
        ringSlot.reset = local.reset;
        ringSlot.stride = local.stride;
        std::atomic_ref<uint64_t>(ringSlot.sequence).store(static_cast<uint64_t>(n) + 1ull,
                                                           std::memory_order_release);

        // Work A: writes pattern(n+1) into shared inputs, signals 2n+1
        VkCommandBuffer ca = cmdA[s];
        bvk.vk.ResetCommandBuffer(ca, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(ca, &bi);
        cmdComputeBarrier(bvk.vk, ca,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeA.pipeline);
        bvk.vk.CmdBindDescriptorSets(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeA.layout, 0, 1, &dsets[0], 0, nullptr);
        PushWorkA pca{local.frameIndex, kWidth, kHeight, 1u};
        bvk.vk.CmdPushConstants(ca, pipeA.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pca), &pca);
        bvk.vk.CmdDispatch(ca, gx, gy, 1);
        cmdComputeBarrier(bvk.vk, ca,
                          VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.EndCommandBuffer(ca);

        const uint64_t waitBeforeA = 2ull * n;
        const uint64_t sigAfterA   = 2ull * n + 1ull;
        VkTimelineSemaphoreSubmitInfo tssiA{};
        tssiA.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
        tssiA.waitSemaphoreValueCount = (n > 0) ? 1u : 0u;
        tssiA.pWaitSemaphoreValues = (n > 0) ? &waitBeforeA : nullptr;
        tssiA.signalSemaphoreValueCount = 1;
        tssiA.pSignalSemaphoreValues = &sigAfterA;

        VkPipelineStageFlags stageComp = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        VkSubmitInfo siA{};
        siA.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        siA.pNext = &tssiA;
        siA.waitSemaphoreCount = (n > 0) ? 1u : 0u;
        siA.pWaitSemaphores = (n > 0) ? &timeline : nullptr;
        siA.pWaitDstStageMask = (n > 0) ? &stageComp : nullptr;
        siA.commandBufferCount = 1;
        siA.pCommandBuffers = &ca;
        siA.signalSemaphoreCount = 1;
        siA.pSignalSemaphores = &timeline;
        if (bvk.vk.QueueSubmit(bvk.queue, 1, &siA, VK_NULL_HANDLE) != VK_SUCCESS) {
            std::fprintf(stderr, "[x86] Work A QueueSubmit failed at frame %u\n", n);
            return 11;
        }

        // Work B: waits for 2n+2 on GPU, verifies every pixel on GPU into errBuf
        VkCommandBuffer cb = cmdB[s];
        bvk.vk.ResetCommandBuffer(cb, 0);
        bvk.vk.BeginCommandBuffer(cb, &bi);
        cmdComputeBarrier(bvk.vk, cb,
                          VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.pipeline);
        bvk.vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.layout, 0, 1, &dsets[1], 0, nullptr);
        PushWorkB pcb{local.frameIndex, kWidth, kHeight, 1u, expectedRingTag, 0u};
        bvk.vk.CmdPushConstants(cb, pipeB.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcb), &pcb);
        bvk.vk.CmdDispatch(cb, gx, gy, 1);
        cmdComputeBarrier(bvk.vk, cb,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.EndCommandBuffer(cb);

        const uint64_t waitBeforeB = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssiB{};
        tssiB.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
        tssiB.waitSemaphoreValueCount = 1;
        tssiB.pWaitSemaphoreValues = &waitBeforeB;

        VkSubmitInfo siB{};
        siB.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        siB.pNext = &tssiB;
        siB.waitSemaphoreCount = 1;
        siB.pWaitSemaphores = &timeline;
        siB.pWaitDstStageMask = &stageComp;
        siB.commandBufferCount = 1;
        siB.pCommandBuffers = &cb;
        if (bvk.vk.QueueSubmit(bvk.queue, 1, &siB, fences[s]) != VK_SUCCESS) {
            std::fprintf(stderr, "[x86] Work B QueueSubmit failed at frame %u\n", n);
            return 12;
        }
    }

    bvk.vk.WaitForFences(bvk.dev, kHostSlots, fences, VK_TRUE, 10000000000ull);
    QueryPerformanceCounter(&qpcEnd);

    const double elapsedSec = static_cast<double>(qpcEnd.QuadPart - qpcStart.QuadPart) /
                              static_cast<double>(qpcFreq.QuadPart);
    const double avgFps = static_cast<double>(totalFrames) / elapsedSec;

    WaitForSingleObject(pi.hProcess, 10000);
    DWORD helperExit = 999;
    GetExitCodeProcess(pi.hProcess, &helperExit);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    const ErrBufferData errCopy = *errPtr;
    const uint32_t helperDoneCopy = shared->helperFramesDone;
    const uint64_t totalPixels = static_cast<uint64_t>(totalFrames) * kWidth * kHeight;

    LOGF("=== STEP 2 RESULT ===\n");
    LOGF("Resolution         : %ux%u (5 shared OPAQUE_WIN32 dedicated images)\n", kWidth, kHeight);
    LOGF("Pictures completed : %u (helper reported %u, exit=%lu)\n",
         totalFrames, helperDoneCopy, helperExit);
    LOGF("Total pixels tested: %llu\n", static_cast<unsigned long long>(totalPixels));
    LOGF("Wrong pixels       : %u\n", errCopy.badPixels);
    if (errCopy.badPixels > 0) {
        LOGF("First mismatch     : frame=%u (%u,%u) got=(%u,%u,%u,%u) expected=(%u,%u,%u,%u)\n",
             errCopy.firstFrame, errCopy.firstX, errCopy.firstY,
             errCopy.got[0], errCopy.got[1], errCopy.got[2], errCopy.got[3],
             errCopy.expected[0], errCopy.expected[1], errCopy.expected[2], errCopy.expected[3]);
    }
    LOGF("Elapsed time       : %.3f s (%.1f pictures/s)\n", elapsedSec, avgFps);

    bvk.vk.DeviceWaitIdle(bvk.dev);
    bvk.vk.UnmapMemory(bvk.dev, errMem);
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipeB);
    bvk.destroyComputePipe(pipeA);
    bvk.vk.DestroyBuffer(bvk.dev, errBuf, nullptr);
    bvk.vk.FreeMemory(bvk.dev, errMem, nullptr);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();

    UnmapViewOfFile(shared);
    CloseHandle(hStart);
    CloseHandle(hMap);
    if (hJob) CloseHandle(hJob);

    return (errCopy.badPixels == 0 && helperExit == 0 && helperDoneCopy == totalFrames) ? 0 : 20;
}

// ---------------------------------------------------------------------------
// STEP 3: Bridge GPU & CPU Latency Measurement
// ---------------------------------------------------------------------------

constexpr uint32_t kStep3Warmup = 100;
constexpr uint32_t kStep3Measure = 1000;
constexpr uint32_t kStep3Total = kStep3Warmup + kStep3Measure;

struct Step3Shared {
    BridgeShared base;
    uint32_t helperCalibValid;
    int64_t helperCalibGpu;
    int64_t helperCalibQpc;
    uint64_t helperGpuTs[2 * kStep3Total];
    int64_t helperSubmitQpc[kStep3Total];
};

struct PctStats {
    double p50;
    double p99;
    double maxVal;
};

PctStats calcStats(std::vector<double>& v) {
    if (v.empty()) return {0.0, 0.0, 0.0};
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    return {v[n / 2], v[(n * 99) / 100], v[n - 1]};
}

int runStep3Helper(uint64_t shmHandleVal, uint64_t startEventVal) {
    HANDLE hMap = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shmHandleVal));
    HANDLE hStart = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(startEventVal));
    auto* s3 = static_cast<Step3Shared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Step3Shared)));
    if (!s3 || s3->base.magic != kHandshakeMagic) return 2;
    if (hStart) WaitForSingleObject(hStart, 10000);

    BridgeShared* shared = &s3->base;
    BridgeVk bvk;
    if (!bvk.init(shared->useComputeQueue != 0, shared->highPriority != 0)) {
        shared->helperFailed = 1;
        return 3;
    }
    shared->globalPrioGranted = bvk.prioGranted ? 1u : 0u;
    shared->helperTimestampPeriodNs = bvk.timestampPeriodNs;

    if (bvk.calibrateGpuToQpc(s3->helperCalibGpu, s3->helperCalibQpc)) {
        s3->helperCalibValid = 1;
    }

    SharedImageObj imgs[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        HANDLE hImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->imgHandles[i]));
        if (!bvk.createOrImportImage(kImgFormats[i], kWidth, kHeight, false, hImp, imgs[i], nullptr)) {
            shared->helperFailed = 1;
            return 4;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE hSemImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->semHandle));
    if (!bvk.createTimelineSemaphore(false, hSemImp, timeline, nullptr)) {
        shared->helperFailed = 1;
        return 5;
    }

    VkDescriptorSetLayoutBinding bindings[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipe{};
    if (!bvk.createComputePipe(g_spv_helper_pass, sizeof(g_spv_helper_pass),
                               bindings, 5, sizeof(PushHelper), pipe)) {
        shared->helperFailed = 1;
        return 6;
    }

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 1, &pipe.dsl};
    VkDescriptorSet dset = VK_NULL_HANDLE;
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, &dset);

    VkDescriptorImageInfo dii[5]{};
    VkWriteDescriptorSet writes[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        dii[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = dset;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &dii[i];
    }
    bvk.vk.UpdateDescriptorSets(bvk.dev, 5, writes, 0, nullptr);

    const uint32_t total = shared->totalFrames;
    VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                               VK_QUERY_TYPE_TIMESTAMP, 2 * total, 0};
    VkQueryPool qpool = VK_NULL_HANDLE;
    bvk.vk.CreateQueryPool(bvk.dev, &qpci, nullptr, &qpool);

    constexpr uint32_t kHelperSlots = 4;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer allCmds[1 + kHelperSlots]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 + kHelperSlots};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    VkCommandBuffer initCmd = allCmds[0];
    VkCommandBuffer* cmds = &allCmds[1];

    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(initCmd, &bi);
        bvk.vk.CmdResetQueryPool(initCmd, qpool, 0, 2 * total);
        bvk.vk.EndCommandBuffer(initCmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &initCmd, 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kHelperSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHelperSlots; ++i) {
        bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);
    }

    std::atomic_ref<uint32_t>(shared->helperReady).store(1u, std::memory_order_release);

    for (uint32_t n = 0; n < total; ++n) {
        auto& slotRef = shared->ring[n % kRingSize];
        const uint64_t targetSeq = static_cast<uint64_t>(n) + 1ull;
        while (std::atomic_ref<uint64_t>(slotRef.sequence).load(std::memory_order_acquire) != targetSeq) {
            if (std::atomic_ref<uint32_t>(shared->stopRequested).load(std::memory_order_acquire) != 0u) {
                goto cleanup;
            }
            _mm_pause();
        }
        FrameRingSlot local = slotRef;

        const uint32_t s = n % kHelperSlots;
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        VkCommandBuffer cmd = cmds[s];
        bvk.vk.ResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(cmd, &bi);

        bvk.vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qpool, 2 * n + 0);
        cmdComputeBarrier(bvk.vk, cmd, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.pipeline);
        bvk.vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.layout, 0, 1, &dset, 0, nullptr);

        PushHelper pc{};
        pc.frameIndex = local.frameIndex;
        pc.width = local.upscaleWidth;
        pc.height = local.upscaleHeight;
        pc.stride = local.stride;
        pc.ringTag = computeRingTag(local);
        bvk.vk.CmdPushConstants(cmd, pipe.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);

        const uint32_t gx = ((local.upscaleWidth + local.stride - 1u) / local.stride + 15u) / 16u;
        const uint32_t gy = ((local.upscaleHeight + local.stride - 1u) / local.stride + 15u) / 16u;
        bvk.vk.CmdDispatch(cmd, gx, gy, 1);

        cmdComputeBarrier(bvk.vk, cmd, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 2 * n + 1);
        bvk.vk.EndCommandBuffer(cmd);

        const uint64_t waitVal = 2ull * n + 1ull;
        const uint64_t sigVal  = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssi{};
        tssi.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
        tssi.waitSemaphoreValueCount = 1;
        tssi.pWaitSemaphoreValues = &waitVal;
        tssi.signalSemaphoreValueCount = 1;
        tssi.pSignalSemaphoreValues = &sigVal;

        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.pNext = &tssi;
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &timeline;
        si.pWaitDstStageMask = &waitStage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &timeline;

        if (bvk.vk.QueueSubmit(bvk.queue, 1, &si, fences[s]) != VK_SUCCESS) {
            shared->helperFailed = 1;
            break;
        }
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        s3->helperSubmitQpc[n] = now.QuadPart;
    }

    bvk.vk.QueueWaitIdle(bvk.queue);
    bvk.vk.GetQueryPoolResults(bvk.dev, qpool, 0, 2 * total,
                               sizeof(uint64_t) * 2 * total, s3->helperGpuTs,
                               sizeof(uint64_t),
                               VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    std::atomic_ref<uint32_t>(shared->helperFramesDone).store(total, std::memory_order_release);

cleanup:
    bvk.vk.DeviceWaitIdle(bvk.dev);
    for (uint32_t i = 0; i < kHelperSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyQueryPool(bvk.dev, qpool, nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipe);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();
    UnmapViewOfFile(s3);
    return 0;
}

bool runStep3Case(const wchar_t* selfPath, bool useComputeQueue, bool highPriority,
                  uint32_t targetFps, bool& outPrioGranted, double& outMedianBridgeUs) {
    BridgeVk bvk;
    if (!bvk.init(false, false)) return false;

    int64_t hostCalibGpu = 0, hostCalibQpc = 0;
    const bool hostCalibOk = bvk.calibrateGpuToQpc(hostCalibGpu, hostCalibQpc);

    SharedImageObj imgs[kNumImages]{};
    HANDLE localImgHandles[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        if (!bvk.createOrImportImage(kImgFormats[i], kWidth, kHeight, true, nullptr,
                                     imgs[i], &localImgHandles[i])) {
            return false;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE localSemHandle = nullptr;
    if (!bvk.createTimelineSemaphore(true, nullptr, timeline, &localSemHandle)) return false;

    VkBuffer errBuf = VK_NULL_HANDLE;
    VkDeviceMemory errMem = VK_NULL_HANDLE;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, sizeof(ErrBufferData),
                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
    bvk.vk.CreateBuffer(bvk.dev, &bci, nullptr, &errBuf);
    VkMemoryRequirements bmr{};
    bvk.vk.GetBufferMemoryRequirements(bvk.dev, errBuf, &bmr);
    uint32_t hostMemIdx = bvk.findMemType(
        bmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo bmai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, bmr.size, hostMemIdx};
    bvk.vk.AllocateMemory(bvk.dev, &bmai, nullptr, &errMem);
    bvk.vk.BindBufferMemory(bvk.dev, errBuf, errMem, 0);
    ErrBufferData* errPtr = nullptr;
    bvk.vk.MapMemory(bvk.dev, errMem, 0, sizeof(ErrBufferData), 0, reinterpret_cast<void**>(&errPtr));
    std::memset(errPtr, 0, sizeof(ErrBufferData));

    VkDescriptorSetLayoutBinding bindA[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindA[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipeA{};
    bvk.createComputePipe(g_spv_work_a, sizeof(g_spv_work_a), bindA, 4, sizeof(PushWorkA), pipeA);

    VkDescriptorSetLayoutBinding bindB[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    };
    ComputePipe pipeB{};
    bvk.createComputePipe(g_spv_work_b, sizeof(g_spv_work_b), bindB, 2, sizeof(PushWorkB), pipeB);

    VkDescriptorPoolSize poolSizes[2] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
    };
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2, 2, poolSizes};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSetLayout dsls[2] = {pipeA.dsl, pipeB.dsl};
    VkDescriptorSet dsets[2]{};
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 2, dsls};
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, dsets);

    VkDescriptorImageInfo diiA[4]{};
    VkWriteDescriptorSet writes[6]{};
    for (uint32_t i = 0; i < 4; ++i) {
        diiA[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[0], i, 0, 1,
                     VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &diiA[i], nullptr, nullptr};
    }
    VkDescriptorImageInfo diiB{VK_NULL_HANDLE, imgs[4].view, VK_IMAGE_LAYOUT_GENERAL};
    writes[4] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[1], 0, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &diiB, nullptr, nullptr};
    VkDescriptorBufferInfo dbiB{errBuf, 0, sizeof(ErrBufferData)};
    writes[5] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[1], 1, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dbiB, nullptr};
    bvk.vk.UpdateDescriptorSets(bvk.dev, 6, writes, 0, nullptr);

    VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                               VK_QUERY_TYPE_TIMESTAMP, 2 * kStep3Total, 0};
    VkQueryPool qpool = VK_NULL_HANDLE;
    bvk.vk.CreateQueryPool(bvk.dev, &qpci, nullptr, &qpool);

    constexpr uint32_t kHostSlots = 2;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer allCmds[1 + kHostSlots * 2]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 + kHostSlots * 2};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    VkCommandBuffer initCmd = allCmds[0];
    VkCommandBuffer cmdA[kHostSlots] = {allCmds[1], allCmds[3]};
    VkCommandBuffer cmdB[kHostSlots] = {allCmds[2], allCmds[4]};

    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(initCmd, &bi);
        bvk.vk.CmdResetQueryPool(initCmd, qpool, 0, 2 * kStep3Total);
        VkImageMemoryBarrier imbs[kNumImages]{};
        for (uint32_t i = 0; i < kNumImages; ++i) {
            imbs[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            imbs[i].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            imbs[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            imbs[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            imbs[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].image = imgs[i].image;
            imbs[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        bvk.vk.CmdPipelineBarrier(initCmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                  0, 0, nullptr, 0, nullptr, kNumImages, imbs);
        bvk.vk.EndCommandBuffer(initCmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &initCmd, 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kHostSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                     0, sizeof(Step3Shared), nullptr);
    HANDLE hStart = CreateEventW(&sa, TRUE, FALSE, nullptr);
    auto* s3 = static_cast<Step3Shared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Step3Shared)));
    std::memset(s3, 0, sizeof(*s3));
    BridgeShared* shared = &s3->base;
    shared->magic = kHandshakeMagic;
    shared->totalFrames = kStep3Total;
    shared->useComputeQueue = useComputeQueue ? 1u : 0u;
    shared->highPriority = highPriority ? 1u : 0u;

    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    wchar_t helperPath[MAX_PATH]{};
    std::wcsncpy(helperPath, selfPath, MAX_PATH - 1);
    wchar_t* pos = std::wcsstr(helperPath, L"_x86.exe");
    std::wcscpy(pos, L"_x64.exe");

    wchar_t cmdLine[512]{};
    std::swprintf(cmdLine, 512, L"\"%ls\" --helper --step 3 --shm 0x%llx --ready 0x%llx",
                  helperPath,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hMap)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hStart)));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(helperPath, cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        ERRF("[x86] Step3 CreateProcessW failed: %lu\n", GetLastError());
        return false;
    }
    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);

    for (uint32_t i = 0; i < kNumImages; ++i) {
        HANDLE hDup = nullptr;
        DuplicateHandle(GetCurrentProcess(), localImgHandles[i], pi.hProcess, &hDup,
                        0, FALSE, DUPLICATE_SAME_ACCESS);
        CloseHandle(localImgHandles[i]);
        shared->imgHandles[i] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hDup));
    }
    {
        HANDLE hSemDup = nullptr;
        DuplicateHandle(GetCurrentProcess(), localSemHandle, pi.hProcess, &hSemDup,
                        0, FALSE, DUPLICATE_SAME_ACCESS);
        CloseHandle(localSemHandle);
        shared->semHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hSemDup));
    }
    MemoryBarrier();
    SetEvent(hStart);

    while (std::atomic_ref<uint32_t>(shared->helperReady).load(std::memory_order_acquire) == 0u) {
        if (std::atomic_ref<uint32_t>(shared->helperFailed).load(std::memory_order_acquire) != 0u ||
            WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            ERRF("[x86] Step3 helper failed on startup\n");
            return false;
        }
        Sleep(1);
    }
    outPrioGranted = (shared->globalPrioGranted != 0u);

    LARGE_INTEGER qpcFreq{};
    QueryPerformanceFrequency(&qpcFreq);
    const double qpcToUs = 1000000.0 / static_cast<double>(qpcFreq.QuadPart);
    const int64_t frameIntervalQpc = (targetFps > 0) ? (qpcFreq.QuadPart / targetFps) : 0;

    // Work A does a realistic short render pass (stride=1 full 2560x1440 ~90 us GPU) so the helper's
    // wait is already submitted to the GPU scheduler before Work A signals 2n+1.
    // Helper & Work B use stride=16 (160x90 ~2 us GPU) so uncapped mode is not artificially throttled.
    constexpr uint32_t kStrideA = 1u;
    constexpr uint32_t kStrideHB = 16u;
    const uint32_t gxA = (kWidth + 15u) / 16u;
    const uint32_t gyA = (kHeight + 15u) / 16u;
    const uint32_t gxHB = ((kWidth + kStrideHB - 1u) / kStrideHB + 15u) / 16u;
    const uint32_t gyHB = ((kHeight + kStrideHB - 1u) / kStrideHB + 15u) / 16u;

    std::vector<double> cpuSubmitUs(kStep3Total, 0.0);
    std::vector<int64_t> hostSubmitAQpc(kStep3Total, 0);

    LARGE_INTEGER loopStartQpc{}, nextFrameQpc{};
    QueryPerformanceCounter(&loopStartQpc);
    nextFrameQpc = loopStartQpc;

    for (uint32_t n = 0; n < kStep3Total; ++n) {
        if (targetFps > 0) {
            LARGE_INTEGER now{};
            for (;;) {
                QueryPerformanceCounter(&now);
                if (now.QuadPart >= nextFrameQpc.QuadPart) break;
                _mm_pause();
            }
            nextFrameQpc.QuadPart += frameIntervalQpc;
        }

        const uint32_t s = n % kHostSlots;
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);

        LARGE_INTEGER cpuT0{}, cpuT1{}, subAQpc{};
        QueryPerformanceCounter(&cpuT0);

        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        FrameRingSlot local{};
        local.frameIndex = n + 1u;
        local.renderWidth = kWidth;
        local.renderHeight = kHeight;
        local.upscaleWidth = kWidth;
        local.upscaleHeight = kHeight;
        local.jitterX = 0.125f;
        local.jitterY = -0.25f;
        local.frameTimeMs = (targetFps > 0) ? (1000.0f / static_cast<float>(targetFps)) : 0.25f;
        local.reset = (n == 0u) ? 1u : 0u;
        local.stride = kStrideHB;
        const uint32_t expectedRingTag = computeRingTag(local);

        auto& ringSlot = shared->ring[n % kRingSize];
        ringSlot.frameIndex = local.frameIndex;
        ringSlot.renderWidth = local.renderWidth;
        ringSlot.renderHeight = local.renderHeight;
        ringSlot.upscaleWidth = local.upscaleWidth;
        ringSlot.upscaleHeight = local.upscaleHeight;
        ringSlot.jitterX = local.jitterX;
        ringSlot.jitterY = local.jitterY;
        ringSlot.frameTimeMs = local.frameTimeMs;
        ringSlot.reset = local.reset;
        ringSlot.stride = local.stride;
        std::atomic_ref<uint64_t>(ringSlot.sequence).store(static_cast<uint64_t>(n) + 1ull,
                                                           std::memory_order_release);

        VkCommandBuffer ca = cmdA[s];
        bvk.vk.ResetCommandBuffer(ca, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(ca, &bi);
        cmdComputeBarrier(bvk.vk, ca,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeA.pipeline);
        bvk.vk.CmdBindDescriptorSets(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeA.layout, 0, 1, &dsets[0], 0, nullptr);
        PushWorkA pca{local.frameIndex, kWidth, kHeight, kStrideA};
        bvk.vk.CmdPushConstants(ca, pipeA.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pca), &pca);
        bvk.vk.CmdDispatch(ca, gxA, gyA, 1);
        cmdComputeBarrier(bvk.vk, ca,
                          VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdWriteTimestamp(ca, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 2 * n + 0);
        bvk.vk.EndCommandBuffer(ca);

        const uint64_t waitBeforeA = 2ull * n;
        const uint64_t sigAfterA   = 2ull * n + 1ull;
        VkTimelineSemaphoreSubmitInfo tssiA{};
        tssiA.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
        tssiA.waitSemaphoreValueCount = (n > 0) ? 1u : 0u;
        tssiA.pWaitSemaphoreValues = (n > 0) ? &waitBeforeA : nullptr;
        tssiA.signalSemaphoreValueCount = 1;
        tssiA.pSignalSemaphoreValues = &sigAfterA;

        VkPipelineStageFlags stageTop = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        VkSubmitInfo siA{};
        siA.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        siA.pNext = &tssiA;
        siA.waitSemaphoreCount = (n > 0) ? 1u : 0u;
        siA.pWaitSemaphores = (n > 0) ? &timeline : nullptr;
        siA.pWaitDstStageMask = (n > 0) ? &stageTop : nullptr;
        siA.commandBufferCount = 1;
        siA.pCommandBuffers = &ca;
        siA.signalSemaphoreCount = 1;
        siA.pSignalSemaphores = &timeline;
        bvk.vk.QueueSubmit(bvk.queue, 1, &siA, VK_NULL_HANDLE);
        QueryPerformanceCounter(&subAQpc);
        hostSubmitAQpc[n] = subAQpc.QuadPart;

        VkCommandBuffer cb = cmdB[s];
        bvk.vk.ResetCommandBuffer(cb, 0);
        bvk.vk.BeginCommandBuffer(cb, &bi);
        bvk.vk.CmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qpool, 2 * n + 1);
        cmdComputeBarrier(bvk.vk, cb,
                          VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.pipeline);
        bvk.vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.layout, 0, 1, &dsets[1], 0, nullptr);
        PushWorkB pcb{local.frameIndex, kWidth, kHeight, kStrideHB, expectedRingTag, 0u};
        bvk.vk.CmdPushConstants(cb, pipeB.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcb), &pcb);
        bvk.vk.CmdDispatch(cb, gxHB, gyHB, 1);
        cmdComputeBarrier(bvk.vk, cb,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.EndCommandBuffer(cb);

        const uint64_t waitBeforeB = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssiB{};
        tssiB.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
        tssiB.waitSemaphoreValueCount = 1;
        tssiB.pWaitSemaphoreValues = &waitBeforeB;

        VkSubmitInfo siB{};
        siB.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        siB.pNext = &tssiB;
        siB.waitSemaphoreCount = 1;
        siB.pWaitSemaphores = &timeline;
        siB.pWaitDstStageMask = &stageTop;
        siB.commandBufferCount = 1;
        siB.pCommandBuffers = &cb;
        bvk.vk.QueueSubmit(bvk.queue, 1, &siB, fences[s]);

        QueryPerformanceCounter(&cpuT1);
        cpuSubmitUs[n] = static_cast<double>(cpuT1.QuadPart - cpuT0.QuadPart) * qpcToUs;
    }

    bvk.vk.WaitForFences(bvk.dev, kHostSlots, fences, VK_TRUE, 10000000000ull);
    LARGE_INTEGER loopEndQpc{};
    QueryPerformanceCounter(&loopEndQpc);

    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::vector<uint64_t> hostGpuTs(2 * kStep3Total, 0);
    bvk.vk.GetQueryPoolResults(bvk.dev, qpool, 0, 2 * kStep3Total,
                               sizeof(uint64_t) * 2 * kStep3Total, hostGpuTs.data(),
                               sizeof(uint64_t),
                               VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);

    const double tickToUs = static_cast<double>(bvk.timestampPeriodNs) / 1000.0;
    double gpuClockDiffUs = 0.0;
    if (hostCalibOk && s3->helperCalibValid) {
        const double qpcDiffUs = static_cast<double>(s3->helperCalibQpc - hostCalibQpc) * qpcToUs;
        const double gpuDiffUs = static_cast<double>(s3->helperCalibGpu - hostCalibGpu) * tickToUs;
        gpuClockDiffUs = gpuDiffUs - qpcDiffUs;
    }

    std::vector<double> vAToH, vHToB, vBridgeTot, vCpu;
    vAToH.reserve(kStep3Measure);
    vHToB.reserve(kStep3Measure);
    vBridgeTot.reserve(kStep3Measure);
    vCpu.reserve(kStep3Measure);

    for (uint32_t n = kStep3Warmup; n < kStep3Total; ++n) {
        const int64_t tAEnd   = static_cast<int64_t>(hostGpuTs[2 * n + 0]);
        const int64_t tHStart = static_cast<int64_t>(s3->helperGpuTs[2 * n + 0]);
        const int64_t tHEnd   = static_cast<int64_t>(s3->helperGpuTs[2 * n + 1]);
        const int64_t tBStart = static_cast<int64_t>(hostGpuTs[2 * n + 1]);

        const double aToH = static_cast<double>(tHStart - tAEnd) * tickToUs - gpuClockDiffUs;
        const double hToB = static_cast<double>(tBStart - tHEnd) * tickToUs + gpuClockDiffUs;
        vAToH.push_back(aToH);
        vHToB.push_back(hToB);
        vBridgeTot.push_back(aToH + hToB);
        vCpu.push_back(cpuSubmitUs[n]);
    }

    const PctStats stAToH = calcStats(vAToH);
    const PctStats stHToB = calcStats(vHToB);
    const PctStats stTot  = calcStats(vBridgeTot);
    const PctStats stCpu  = calcStats(vCpu);
    outMedianBridgeUs = stTot.p50;

    const double totalSec = static_cast<double>(loopEndQpc.QuadPart - loopStartQpc.QuadPart) /
                            static_cast<double>(qpcFreq.QuadPart);
    const double achievedFps = static_cast<double>(kStep3Total) / totalSec;

    char rateLabel[32]{};
    if (targetFps > 0) std::snprintf(rateLabel, sizeof(rateLabel), "%u fps", targetFps);
    else std::snprintf(rateLabel, sizeof(rateLabel), "uncapped (%.0f fps)", achievedFps);

    LOGF("  %-20s | A->H us: %5.1f / %5.1f / %6.1f | H->B us: %5.1f / %5.1f / %6.1f | Sum GPU us: %5.1f / %5.1f / %6.1f | Game CPU us: %5.1f / %5.1f / %6.1f | badPx=%u\n",
         rateLabel,
         stAToH.p50, stAToH.p99, stAToH.maxVal,
         stHToB.p50, stHToB.p99, stHToB.maxVal,
         stTot.p50, stTot.p99, stTot.maxVal,
         stCpu.p50, stCpu.p99, stCpu.maxVal,
         errPtr->badPixels);

    const bool ok = (errPtr->badPixels == 0 && shared->helperFramesDone == kStep3Total);

    bvk.vk.DeviceWaitIdle(bvk.dev);
    bvk.vk.UnmapMemory(bvk.dev, errMem);
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyQueryPool(bvk.dev, qpool, nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipeB);
    bvk.destroyComputePipe(pipeA);
    bvk.vk.DestroyBuffer(bvk.dev, errBuf, nullptr);
    bvk.vk.FreeMemory(bvk.dev, errMem, nullptr);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();
    UnmapViewOfFile(s3);
    CloseHandle(hStart);
    CloseHandle(hMap);
    if (hJob) CloseHandle(hJob);
    return ok;
}

int runStep3Host(const wchar_t* selfPath) {
    LOGF("=== STEP 3 BRIDGE COST (median / 99%% / worst, %u measured pictures per row) ===\n", kStep3Measure);
    struct Config {
        bool compQueue;
        bool highPrio;
        const char* label;
    };
    const Config cfgs[] = {
        {false, false, "Helper on GRAPHICS queue, NORMAL priority"},
        {true,  false, "Helper on COMPUTE  queue, NORMAL priority"},
        {false, true,  "Helper on GRAPHICS queue, HIGH global priority"},
        {true,  true,  "Helper on COMPUTE  queue, HIGH global priority"},
    };
    const uint32_t rates[] = {500u, 1000u, 0u};

    double bestMedianUs = 1e9;
    for (const auto& c : cfgs) {
        LOGF("\n[%s]\n", c.label);
        bool prioGranted = false;
        for (size_t r = 0; r < 3; ++r) {
            double medUs = 0.0;
            if (!runStep3Case(selfPath, c.compQueue, c.highPrio, rates[r], prioGranted, medUs)) {
                ERRF("[x86] Step3 case failed (%s, rate=%u)\n", c.label, rates[r]);
                return 1;
            }
            if (r == 0 && c.highPrio) {
                LOGF("  (VK_KHR_global_priority HIGH granted by driver: %s)\n",
                     prioGranted ? "YES" : "NO - fell back to normal");
                if (!prioGranted) break;
            }
            if (medUs < bestMedianUs) bestMedianUs = medUs;
        }
    }
    LOGF("\nStep 3 best median total GPU bridge cost: %.1f us (threshold: 400.0 us)\n", bestMedianUs);
    return 0;
}

// ---------------------------------------------------------------------------
// STEP 4: Failure & Fallback Recovery (< 50 ms, no device lost, no orphans)
// ---------------------------------------------------------------------------

enum class Step4Mode {
    KillMid,
    Pause1s,
    LateStart,
    HostExitChild,
};

struct WatcherCtx {
    BridgeVk* bvk = nullptr;
    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE hHelperProc = nullptr;
    HANDLE hStopEvent = nullptr;
    BridgeShared* shared = nullptr;
    ErrBufferData* errPtr = nullptr;
    std::atomic<uint64_t> highestTimelineNeeded{0};
    std::atomic<bool> fallbackActive{false};
    int64_t qpcFreq = 1;
};

void drainTimelineFromCpu(WatcherCtx& w) {
    if (w.errPtr) {
        std::atomic_ref<uint32_t>(w.errPtr->skipHelperFrame).store(1u, std::memory_order_release);
    }
    if (w.shared) {
        std::atomic_ref<uint32_t>(w.shared->helperDetached).store(1u, std::memory_order_release);
    }
    w.fallbackActive.store(true, std::memory_order_release);

    LARGE_INTEGER t0{}, now{};
    QueryPerformanceCounter(&t0);
    for (;;) {
        const uint64_t target = w.highestTimelineNeeded.load(std::memory_order_acquire);
        uint64_t cur = 0;
        if (w.bvk->vk.GetSemaphoreCounterValue(w.bvk->dev, w.timeline, &cur) != VK_SUCCESS) break;
        if (cur >= target) break;
        // Only signal even values (cur + 1 when cur is odd, after Work A's GPU signal cur fired)
        // so we never jump ahead of a pending odd GPU signal on x86's queue.
        if ((cur & 1ull) == 1ull) {
            VkSemaphoreSignalInfo ssi{};
            ssi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
            ssi.semaphore = w.timeline;
            ssi.value = cur + 1ull;
            w.bvk->vk.SignalSemaphore(w.bvk->dev, &ssi);
        } else {
            _mm_pause();
        }
        QueryPerformanceCounter(&now);
        if ((now.QuadPart - t0.QuadPart) * 1000 / w.qpcFreq > 45) break;
    }
}

DWORD WINAPI HelperWatcherThread(LPVOID param) {
    auto* w = static_cast<WatcherCtx*>(param);
    uint64_t lastSeenCounter = 0;
    LARGE_INTEGER lastProgressQpc{};
    QueryPerformanceCounter(&lastProgressQpc);

    for (;;) {
        if (WaitForSingleObject(w->hStopEvent, 0) == WAIT_OBJECT_0) break;

        HANDLE hProc = w->hHelperProc;
        if (hProc) {
            HANDLE waits[2] = {w->hStopEvent, hProc};
            DWORD wr = WaitForMultipleObjects(2, waits, FALSE, 2);
            if (wr == WAIT_OBJECT_0) break;
            if (wr == WAIT_OBJECT_0 + 1) {
                drainTimelineFromCpu(*w);
                break;
            }
        } else {
            Sleep(2);
        }

        // Check for unresponsive / paused helper (> 20 ms stall on an active timeline wait)
        const uint64_t needed = w->highestTimelineNeeded.load(std::memory_order_acquire);
        uint64_t cur = 0;
        if (needed > 0 && w->bvk->vk.GetSemaphoreCounterValue(w->bvk->dev, w->timeline, &cur) == VK_SUCCESS) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            if (cur != lastSeenCounter || cur >= needed) {
                lastSeenCounter = cur;
                lastProgressQpc = now;
            } else {
                const double stalledMs = static_cast<double>(now.QuadPart - lastProgressQpc.QuadPart) *
                                         1000.0 / static_cast<double>(w->qpcFreq);
                if (stalledMs >= 20.0) {
                    drainTimelineFromCpu(*w);
                    break;
                }
            }
        }
    }
    return 0;
}

int runStep4Helper(uint64_t shmHandleVal, uint64_t startEventVal) {
    HANDLE hMap = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shmHandleVal));
    HANDLE hStart = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(startEventVal));
    auto* shared = static_cast<BridgeShared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(BridgeShared)));
    if (!shared || shared->magic != kHandshakeMagic) return 2;
    if (hStart) WaitForSingleObject(hStart, 10000);

    HANDLE hHostProc = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->hostProcHandle));

    BridgeVk bvk;
    if (!bvk.init(false, false)) {
        shared->helperFailed = 1;
        return 3;
    }

    SharedImageObj imgs[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        HANDLE hImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->imgHandles[i]));
        if (!bvk.createOrImportImage(kImgFormats[i], kWidth, kHeight, false, hImp, imgs[i], nullptr)) {
            shared->helperFailed = 1;
            return 4;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE hSemImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->semHandle));
    if (!bvk.createTimelineSemaphore(false, hSemImp, timeline, nullptr)) {
        shared->helperFailed = 1;
        return 5;
    }

    VkDescriptorSetLayoutBinding bindings[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipe{};
    if (!bvk.createComputePipe(g_spv_helper_pass, sizeof(g_spv_helper_pass),
                               bindings, 5, sizeof(PushHelper), pipe)) {
        shared->helperFailed = 1;
        return 6;
    }

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 1, &pipe.dsl};
    VkDescriptorSet dset = VK_NULL_HANDLE;
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, &dset);

    VkDescriptorImageInfo dii[5]{};
    VkWriteDescriptorSet writes[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        dii[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dset, i, 0, 1,
                     VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dii[i], nullptr, nullptr};
    }
    bvk.vk.UpdateDescriptorSets(bvk.dev, 5, writes, 0, nullptr);

    constexpr uint32_t kHelperSlots = 4;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer cmds[kHelperSlots]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, kHelperSlots};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, cmds);

    VkFence fences[kHelperSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHelperSlots; ++i) bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);

    std::atomic_ref<uint32_t>(shared->helperReady).store(1u, std::memory_order_release);

    const uint32_t total = shared->totalFrames;
    for (uint32_t n = 0; n < total; ++n) {
        auto& slotRef = shared->ring[n % kRingSize];
        const uint64_t targetSeq = static_cast<uint64_t>(n) + 1ull;
        uint32_t spinCount = 0;
        while (std::atomic_ref<uint64_t>(slotRef.sequence).load(std::memory_order_acquire) != targetSeq) {
            if (std::atomic_ref<uint32_t>(shared->stopRequested).load(std::memory_order_acquire) != 0u ||
                std::atomic_ref<uint32_t>(shared->helperDetached).load(std::memory_order_acquire) != 0u) {
                goto cleanup;
            }
            if ((++spinCount & 1023u) == 0u && hHostProc) {
                if (WaitForSingleObject(hHostProc, 0) == WAIT_OBJECT_0) {
                    goto cleanup;
                }
            }
            _mm_pause();
        }

        if (shared->faultPauseMs > 0 && n == shared->faultPauseFrame) {
            Sleep(shared->faultPauseMs);
            if (std::atomic_ref<uint32_t>(shared->helperDetached).load(std::memory_order_acquire) != 0u ||
                std::atomic_ref<uint32_t>(shared->stopRequested).load(std::memory_order_acquire) != 0u) {
                goto cleanup;
            }
        }

        FrameRingSlot local = slotRef;
        const uint32_t s = n % kHelperSlots;
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        VkCommandBuffer cmd = cmds[s];
        bvk.vk.ResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(cmd, &bi);
        cmdComputeBarrier(bvk.vk, cmd, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.pipeline);
        bvk.vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.layout, 0, 1, &dset, 0, nullptr);
        PushHelper pc{local.frameIndex, local.upscaleWidth, local.upscaleHeight, local.stride, computeRingTag(local)};
        bvk.vk.CmdPushConstants(cmd, pipe.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        const uint32_t gx = ((local.upscaleWidth + local.stride - 1u) / local.stride + 15u) / 16u;
        const uint32_t gy = ((local.upscaleHeight + local.stride - 1u) / local.stride + 15u) / 16u;
        bvk.vk.CmdDispatch(cmd, gx, gy, 1);
        cmdComputeBarrier(bvk.vk, cmd, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.EndCommandBuffer(cmd);

        const uint64_t waitVal = 2ull * n + 1ull;
        const uint64_t sigVal  = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssi{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                           1, &waitVal, 1, &sigVal};
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tssi, 1, &timeline, &waitStage, 1, &cmd, 1, &timeline};
        if (bvk.vk.QueueSubmit(bvk.queue, 1, &si, fences[s]) != VK_SUCCESS) break;
        std::atomic_ref<uint32_t>(shared->helperFramesDone).store(n + 1u, std::memory_order_release);
    }

cleanup:
    bvk.vk.DeviceWaitIdle(bvk.dev);
    for (uint32_t i = 0; i < kHelperSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipe);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();
    if (hHostProc) CloseHandle(hHostProc);
    UnmapViewOfFile(shared);
    return 0;
}

bool runStep4Case(const wchar_t* selfPath, Step4Mode mode, const char* label) {
    BridgeVk bvk;
    if (!bvk.init(false, false)) return false;

    SharedImageObj imgs[kNumImages]{};
    HANDLE localImgHandles[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        if (!bvk.createOrImportImage(kImgFormats[i], kWidth, kHeight, true, nullptr,
                                     imgs[i], &localImgHandles[i])) {
            return false;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE localSemHandle = nullptr;
    if (!bvk.createTimelineSemaphore(true, nullptr, timeline, &localSemHandle)) return false;

    VkBuffer errBuf = VK_NULL_HANDLE;
    VkDeviceMemory errMem = VK_NULL_HANDLE;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, sizeof(ErrBufferData),
                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
    bvk.vk.CreateBuffer(bvk.dev, &bci, nullptr, &errBuf);
    VkMemoryRequirements bmr{};
    bvk.vk.GetBufferMemoryRequirements(bvk.dev, errBuf, &bmr);
    uint32_t hostMemIdx = bvk.findMemType(
        bmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo bmai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, bmr.size, hostMemIdx};
    bvk.vk.AllocateMemory(bvk.dev, &bmai, nullptr, &errMem);
    bvk.vk.BindBufferMemory(bvk.dev, errBuf, errMem, 0);
    ErrBufferData* errPtr = nullptr;
    bvk.vk.MapMemory(bvk.dev, errMem, 0, sizeof(ErrBufferData), 0, reinterpret_cast<void**>(&errPtr));
    std::memset(errPtr, 0, sizeof(ErrBufferData));

    VkDescriptorSetLayoutBinding bindA[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindA[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipeA{};
    bvk.createComputePipe(g_spv_work_a, sizeof(g_spv_work_a), bindA, 4, sizeof(PushWorkA), pipeA);

    VkDescriptorSetLayoutBinding bindB[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    };
    ComputePipe pipeB{};
    bvk.createComputePipe(g_spv_work_b, sizeof(g_spv_work_b), bindB, 2, sizeof(PushWorkB), pipeB);

    // 3 descriptor sets: [0]=Work A inputs, [1]=Work B helper outColor, [2]=Work B fallback unscaled inColor
    VkDescriptorPoolSize poolSizes[2] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 6},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
    };
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 3, 2, poolSizes};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSetLayout dsls[3] = {pipeA.dsl, pipeB.dsl, pipeB.dsl};
    VkDescriptorSet dsets[3]{};
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 3, dsls};
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, dsets);

    VkDescriptorImageInfo diiA[4]{};
    VkWriteDescriptorSet writes[8]{};
    for (uint32_t i = 0; i < 4; ++i) {
        diiA[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[0], i, 0, 1,
                     VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &diiA[i], nullptr, nullptr};
    }
    VkDescriptorImageInfo diiBOut{VK_NULL_HANDLE, imgs[4].view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo diiBIn{VK_NULL_HANDLE, imgs[0].view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo dbiB{errBuf, 0, sizeof(ErrBufferData)};
    writes[4] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[1], 0, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &diiBOut, nullptr, nullptr};
    writes[5] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[1], 1, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dbiB, nullptr};
    writes[6] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[2], 0, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &diiBIn, nullptr, nullptr};
    writes[7] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsets[2], 1, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dbiB, nullptr};
    bvk.vk.UpdateDescriptorSets(bvk.dev, 8, writes, 0, nullptr);

    constexpr uint32_t kHostSlots = 2;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer allCmds[1 + kHostSlots * 2]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 + kHostSlots * 2};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    VkCommandBuffer initCmd = allCmds[0];
    VkCommandBuffer cmdA[kHostSlots] = {allCmds[1], allCmds[3]};
    VkCommandBuffer cmdB[kHostSlots] = {allCmds[2], allCmds[4]};

    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(initCmd, &bi);
        VkImageMemoryBarrier imbs[kNumImages]{};
        for (uint32_t i = 0; i < kNumImages; ++i) {
            imbs[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            imbs[i].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            imbs[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            imbs[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            imbs[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].image = imgs[i].image;
            imbs[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        bvk.vk.CmdPipelineBarrier(initCmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                  0, 0, nullptr, 0, nullptr, kNumImages, imbs);
        bvk.vk.EndCommandBuffer(initCmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &initCmd, 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kHostSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);

    const uint32_t totalFrames = (mode == Step4Mode::Pause1s) ? 1400u :
                                 (mode == Step4Mode::HostExitChild) ? 50000u : 600u;

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                     0, sizeof(BridgeShared), nullptr);
    HANDLE hStart = CreateEventW(&sa, TRUE, FALSE, nullptr);
    auto* shared = static_cast<BridgeShared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(BridgeShared)));
    std::memset(shared, 0, sizeof(*shared));
    shared->magic = kHandshakeMagic;
    shared->totalFrames = totalFrames;
    if (mode == Step4Mode::Pause1s) {
        shared->faultPauseFrame = 200u;
        shared->faultPauseMs = 1000u;
    }

    // For HostExitChild, we deliberately omit KILL_ON_JOB_CLOSE so we test the helper's own
    // parent-process handle exit detection too (while normal runs use BOTH Job Object + parent handle).
    HANDLE hJob = nullptr;
    if (mode != Step4Mode::HostExitChild) {
        hJob = CreateJobObjectW(nullptr, nullptr);
        if (hJob) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        }
    }

    wchar_t helperPath[MAX_PATH]{};
    std::wcsncpy(helperPath, selfPath, MAX_PATH - 1);
    wchar_t* pos = std::wcsstr(helperPath, L"_x86.exe");
    std::wcscpy(pos, L"_x64.exe");

    PROCESS_INFORMATION pi{};
    bool helperSpawned = false;

    auto spawnHelperNow = [&]() -> bool {
        wchar_t cmdLine[512]{};
        std::swprintf(cmdLine, 512, L"\"%ls\" --helper --step 4 --shm 0x%llx --ready 0x%llx",
                      helperPath,
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hMap)),
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hStart)));
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        if (!CreateProcessW(helperPath, cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
            return false;
        }
        if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
        for (uint32_t i = 0; i < kNumImages; ++i) {
            HANDLE hDup = nullptr;
            DuplicateHandle(GetCurrentProcess(), localImgHandles[i], pi.hProcess, &hDup,
                            0, FALSE, DUPLICATE_SAME_ACCESS);
            CloseHandle(localImgHandles[i]);
            localImgHandles[i] = nullptr;
            shared->imgHandles[i] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hDup));
        }
        {
            HANDLE hSemDup = nullptr;
            DuplicateHandle(GetCurrentProcess(), localSemHandle, pi.hProcess, &hSemDup,
                            0, FALSE, DUPLICATE_SAME_ACCESS);
            CloseHandle(localSemHandle);
            localSemHandle = nullptr;
            shared->semHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hSemDup));
        }
        {
            HANDLE hHostDup = nullptr;
            DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), pi.hProcess, &hHostDup,
                            SYNCHRONIZE, FALSE, 0);
            shared->hostProcHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hHostDup));
        }
        MemoryBarrier();
        SetEvent(hStart);
        helperSpawned = true;
        if (mode == Step4Mode::HostExitChild) {
            FILE* pf = std::fopen("build\\upscale\\step44_pid.txt", "w");
            if (pf) {
                std::fprintf(pf, "%lu\n", static_cast<unsigned long>(pi.dwProcessId));
                std::fclose(pf);
            }
        }
        return true;
    };

    if (mode != Step4Mode::LateStart) {
        if (!spawnHelperNow()) return false;
        while (std::atomic_ref<uint32_t>(shared->helperReady).load(std::memory_order_acquire) == 0u) {
            if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) return false;
            Sleep(1);
        }
    }

    LARGE_INTEGER qpcFreq{};
    QueryPerformanceFrequency(&qpcFreq);
    const double qpcToMs = 1000.0 / static_cast<double>(qpcFreq.QuadPart);
    const int64_t frameIntervalQpc = qpcFreq.QuadPart / 1000; // 1000 fps = 1 ms/picture

    WatcherCtx watcher{};
    watcher.bvk = &bvk;
    watcher.timeline = timeline;
    watcher.hHelperProc = helperSpawned ? pi.hProcess : nullptr;
    watcher.hStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    watcher.shared = shared;
    watcher.errPtr = errPtr;
    watcher.qpcFreq = qpcFreq.QuadPart;

    HANDLE hWatcherThread = nullptr;
    if (mode != Step4Mode::LateStart) {
        hWatcherThread = CreateThread(nullptr, 0, HelperWatcherThread, &watcher, 0, nullptr);
    }

    constexpr uint32_t kStride = 4u;
    const uint32_t gx = ((kWidth + kStride - 1u) / kStride + 15u) / 16u;
    const uint32_t gy = ((kHeight + kStride - 1u) / kStride + 15u) / 16u;

    uint32_t bridgeIdx = 0;
    uint32_t helperFramesSubmitted = 0;
    uint32_t fallbackFramesSubmitted = 0;
    double worstFrameMs = 0.0;
    bool deviceLost = false;

    LARGE_INTEGER prevFrameQpc{}, nextFrameQpc{};
    QueryPerformanceCounter(&prevFrameQpc);
    nextFrameQpc = prevFrameQpc;

    for (uint32_t n = 0; n < totalFrames; ++n) {
        LARGE_INTEGER now{};
        for (;;) {
            QueryPerformanceCounter(&now);
            if (now.QuadPart >= nextFrameQpc.QuadPart) break;
            _mm_pause();
        }
        nextFrameQpc.QuadPart = now.QuadPart + frameIntervalQpc;

        if (mode == Step4Mode::KillMid && n == 200u && pi.hProcess) {
            TerminateProcess(pi.hProcess, 137);
        }
        if (mode == Step4Mode::LateStart && n == 100u && !helperSpawned) {
            if (!spawnHelperNow()) return false;
            watcher.hHelperProc = pi.hProcess;
            hWatcherThread = CreateThread(nullptr, 0, HelperWatcherThread, &watcher, 0, nullptr);
        }
        if (mode == Step4Mode::HostExitChild && n == 150u) {
            // Abruptly close x86 side first without setting stopRequested
            TerminateProcess(GetCurrentProcess(), 0);
        }

        const uint32_t s = n % kHostSlots;
        VkResult fvr = bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        if (fvr != VK_SUCCESS) {
            deviceLost = true;
            break;
        }
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        LARGE_INTEGER doneQpc{};
        QueryPerformanceCounter(&doneQpc);
        if (n > 0) {
            const double dtMs = static_cast<double>(doneQpc.QuadPart - prevFrameQpc.QuadPart) * qpcToMs;
            if (dtMs > worstFrameMs) worstFrameMs = dtMs;
        }
        prevFrameQpc = doneQpc;

        const bool helperLive =
            !watcher.fallbackActive.load(std::memory_order_acquire) &&
            std::atomic_ref<uint32_t>(shared->helperReady).load(std::memory_order_acquire) != 0u;

        const uint32_t frameId = n + 1u;
        VkCommandBuffer ca = cmdA[s];
        bvk.vk.ResetCommandBuffer(ca, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(ca, &bi);
        cmdComputeBarrier(bvk.vk, ca,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.CmdBindPipeline(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeA.pipeline);
        bvk.vk.CmdBindDescriptorSets(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeA.layout, 0, 1, &dsets[0], 0, nullptr);
        PushWorkA pca{frameId, kWidth, kHeight, kStride};
        bvk.vk.CmdPushConstants(ca, pipeA.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pca), &pca);
        bvk.vk.CmdDispatch(ca, gx, gy, 1);
        cmdComputeBarrier(bvk.vk, ca,
                          VK_ACCESS_SHADER_WRITE_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        bvk.vk.EndCommandBuffer(ca);

        if (helperLive) {
            const uint32_t bIdx = bridgeIdx++;
            FrameRingSlot local{};
            local.frameIndex = frameId;
            local.renderWidth = kWidth;
            local.renderHeight = kHeight;
            local.upscaleWidth = kWidth;
            local.upscaleHeight = kHeight;
            local.jitterX = 0.25f;
            local.jitterY = -0.125f;
            local.frameTimeMs = 1.0f;
            local.reset = (bIdx == 0u) ? 1u : 0u;
            local.stride = kStride;
            const uint32_t expectedTag = computeRingTag(local);

            auto& ringSlot = shared->ring[bIdx % kRingSize];
            ringSlot = local;
            std::atomic_ref<uint64_t>(ringSlot.sequence).store(static_cast<uint64_t>(bIdx) + 1ull,
                                                               std::memory_order_release);

            const uint64_t waitA = 2ull * bIdx;
            const uint64_t sigA  = 2ull * bIdx + 1ull;
            const uint64_t waitB = 2ull * bIdx + 2ull;
            watcher.highestTimelineNeeded.store(waitB, std::memory_order_release);

            VkTimelineSemaphoreSubmitInfo tssiA{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                                (bIdx > 0) ? 1u : 0u, (bIdx > 0) ? &waitA : nullptr, 1, &sigA};
            VkPipelineStageFlags stageComp = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            VkSubmitInfo siA{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tssiA,
                             (bIdx > 0) ? 1u : 0u, (bIdx > 0) ? &timeline : nullptr,
                             (bIdx > 0) ? &stageComp : nullptr, 1, &ca, 1, &timeline};
            if (bvk.vk.QueueSubmit(bvk.queue, 1, &siA, VK_NULL_HANDLE) != VK_SUCCESS) {
                deviceLost = true;
                break;
            }

            VkCommandBuffer cb = cmdB[s];
            bvk.vk.ResetCommandBuffer(cb, 0);
            bvk.vk.BeginCommandBuffer(cb, &bi);
            cmdComputeBarrier(bvk.vk, cb,
                              VK_ACCESS_SHADER_WRITE_BIT,
                              VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            bvk.vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.pipeline);
            bvk.vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.layout, 0, 1, &dsets[1], 0, nullptr);
            PushWorkB pcb{frameId, kWidth, kHeight, kStride, expectedTag, 0u};
            bvk.vk.CmdPushConstants(cb, pipeB.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcb), &pcb);
            bvk.vk.CmdDispatch(cb, gx, gy, 1);
            bvk.vk.EndCommandBuffer(cb);

            VkTimelineSemaphoreSubmitInfo tssiB{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                                1, &waitB, 0, nullptr};
            VkSubmitInfo siB{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tssiB, 1, &timeline, &stageComp, 1, &cb, 0, nullptr};
            if (bvk.vk.QueueSubmit(bvk.queue, 1, &siB, fences[s]) != VK_SUCCESS) {
                deviceLost = true;
                break;
            }
            ++helperFramesSubmitted;
        } else {
            // Fallback path: no timeline wait/signal, Work B verifies unscaled input directly
            VkSubmitInfo siA{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &ca, 0, nullptr};
            if (bvk.vk.QueueSubmit(bvk.queue, 1, &siA, VK_NULL_HANDLE) != VK_SUCCESS) {
                deviceLost = true;
                break;
            }

            VkCommandBuffer cb = cmdB[s];
            bvk.vk.ResetCommandBuffer(cb, 0);
            bvk.vk.BeginCommandBuffer(cb, &bi);
            cmdComputeBarrier(bvk.vk, cb,
                              VK_ACCESS_SHADER_WRITE_BIT,
                              VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            bvk.vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.pipeline);
            bvk.vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeB.layout, 0, 1, &dsets[2], 0, nullptr);
            PushWorkB pcb{frameId, kWidth, kHeight, kStride, 0u, 1u};
            bvk.vk.CmdPushConstants(cb, pipeB.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcb), &pcb);
            bvk.vk.CmdDispatch(cb, gx, gy, 1);
            bvk.vk.EndCommandBuffer(cb);

            VkSubmitInfo siB{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &cb, 0, nullptr};
            if (bvk.vk.QueueSubmit(bvk.queue, 1, &siB, fences[s]) != VK_SUCCESS) {
                deviceLost = true;
                break;
            }
            ++fallbackFramesSubmitted;
        }
    }

    if (bvk.vk.WaitForFences(bvk.dev, kHostSlots, fences, VK_TRUE, 5000000000ull) != VK_SUCCESS) {
        deviceLost = true;
    }

    std::atomic_ref<uint32_t>(shared->stopRequested).store(1u, std::memory_order_release);
    SetEvent(watcher.hStopEvent);
    if (hWatcherThread) {
        WaitForSingleObject(hWatcherThread, 5000);
        CloseHandle(hWatcherThread);
    }
    CloseHandle(watcher.hStopEvent);

    bool helperExitedCleanly = true;
    if (helperSpawned && pi.hProcess) {
        if (WaitForSingleObject(pi.hProcess, 3000) != WAIT_OBJECT_0) {
            helperExitedCleanly = false;
            TerminateProcess(pi.hProcess, 99);
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    const uint32_t badPx = errPtr->badPixels;
    const bool ok = !deviceLost && badPx == 0 && worstFrameMs < 50.0 && helperExitedCleanly &&
                    helperFramesSubmitted > 50 && fallbackFramesSubmitted > 50;

    LOGF("  %-26s | worstFrame=%5.2f ms (<50 ms) | helperFrames=%4u fallbackFrames=%4u | badPx=%u | devLost=%d | noOrphan=%d -> %s\n",
         label, worstFrameMs, helperFramesSubmitted, fallbackFramesSubmitted,
         badPx, deviceLost ? 1 : 0, helperExitedCleanly ? 1 : 0,
         ok ? "PASS" : "FAIL");

    bvk.vk.DeviceWaitIdle(bvk.dev);
    bvk.vk.UnmapMemory(bvk.dev, errMem);
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipeB);
    bvk.destroyComputePipe(pipeA);
    bvk.vk.DestroyBuffer(bvk.dev, errBuf, nullptr);
    bvk.vk.FreeMemory(bvk.dev, errMem, nullptr);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) {
        if (localImgHandles[i]) CloseHandle(localImgHandles[i]);
        bvk.destroyImage(imgs[i]);
    }
    if (localSemHandle) CloseHandle(localSemHandle);
    bvk.shutdown();
    UnmapViewOfFile(shared);
    CloseHandle(hStart);
    CloseHandle(hMap);
    if (hJob) CloseHandle(hJob);
    return ok;
}

bool runStep4HostExitFirst(const wchar_t* selfPath) {
    DeleteFileW(L"build\\upscale\\step44_pid.txt");

    wchar_t cmdLine[512]{};
    std::swprintf(cmdLine, 512, L"\"%ls\" --step 44", selfPath);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(selfPath, cmdLine, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return false;
    }

    // Wait for child x86 host to run 150 pictures and abruptly close itself first
    if (WaitForSingleObject(pi.hProcess, 15000) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 99);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return false;
    }
    LARGE_INTEGER tHostDied{}, tHelperDied{}, qpcFreq{};
    QueryPerformanceFrequency(&qpcFreq);
    QueryPerformanceCounter(&tHostDied);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    unsigned long helperPid = 0;
    FILE* pf = std::fopen("build\\upscale\\step44_pid.txt", "r");
    if (pf) {
        std::fscanf(pf, "%lu", &helperPid);
        std::fclose(pf);
    }
    if (helperPid == 0) return false;

    bool noOrphan = true;
    HANDLE hHelper = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(helperPid));
    if (hHelper) {
        DWORD wr = WaitForSingleObject(hHelper, 2000);
        if (wr != WAIT_OBJECT_0) {
            noOrphan = false;
            HANDLE hKill = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(helperPid));
            if (hKill) {
                TerminateProcess(hKill, 99);
                CloseHandle(hKill);
            }
        }
        CloseHandle(hHelper);
    }
    QueryPerformanceCounter(&tHelperDied);
    const double exitMs = static_cast<double>(tHelperDied.QuadPart - tHostDied.QuadPart) *
                          1000.0 / static_cast<double>(qpcFreq.QuadPart);
    const bool ok = noOrphan && exitMs < 50.0;
    LOGF("  %-26s | helperSelfExit=%5.2f ms (<50 ms) after x86 closed first | helperPid=%lu | noOrphan=%d -> %s\n",
         "Close x86 side first", exitMs, helperPid, noOrphan ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

int runStep4Host(const wchar_t* selfPath) {
    LOGF("=== STEP 4 FAILURE & RECOVERY ===\n");
    bool ok = true;
    ok = runStep4Case(selfPath, Step4Mode::KillMid,   "Kill helper mid-stream") && ok;
    ok = runStep4Case(selfPath, Step4Mode::Pause1s,   "Pause helper for 1 second") && ok;
    ok = runStep4Case(selfPath, Step4Mode::LateStart, "Start helper late") && ok;
    ok = runStep4HostExitFirst(selfPath) && ok;
    LOGF("Step 4 overall: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

// ---------------------------------------------------------------------------
// STEP 5: Real Upscalers in x64 Helper (FSR 4, XeSS, DLSS)
// ---------------------------------------------------------------------------

constexpr uint32_t kStep5Warmup = 25;
constexpr uint32_t kStep5Measure = 150;
constexpr uint32_t kStep5Total = kStep5Warmup + kStep5Measure;

enum class Step5Method : uint32_t {
    Fsr4 = 1,
    XeSS = 2,
    ProbeArcAndDlss = 3,
};

struct Step5Shared {
    BridgeShared base;
    uint32_t method;        // Step5Method
    uint32_t qualityPreset; // 0 = Native 2560x1440, 1 = Quality (1707x960 or queried), 2 = XeSS native Quality (1506x848)
    uint32_t renderW;
    uint32_t renderH;
    uint32_t upscaleW;
    uint32_t upscaleH;
    uint64_t apiMemoryBytes;
    uint64_t apiAliasableBytes;
    int64_t vramDeltaBytes;
    uint64_t helperUpscaleTs[2 * kStep5Total];
    char versionInfo[512];
    char activeProvider[128];
    char extraReport[1024];
};

struct PushSynthScene {
    uint32_t frameIndex;
    uint32_t renderW;
    uint32_t renderH;
    float jitterX;
    float jitterY;
    float velX;
    float velY;
};

float haltonSeq(uint32_t index, uint32_t base) {
    float f = 1.0f;
    float r = 0.0f;
    uint32_t i = index;
    while (i > 0u) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(i % base);
        i /= base;
    }
    return r;
}

float fp16ToFloat(uint16_t h) {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

uint64_t queryDeviceLocalVramBytes(const VkApi& vk, VkPhysicalDevice pd) {
    if (!vk.GetPhysicalDeviceMemoryProperties2) return 0;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2 mp2{};
    mp2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
    mp2.pNext = &budget;
    vk.GetPhysicalDeviceMemoryProperties2(pd, &mp2);
    uint64_t total = 0;
    for (uint32_t i = 0; i < mp2.memoryProperties.memoryHeapCount; ++i) {
        if (mp2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            total += budget.heapUsage[i];
        }
    }
    return total;
}

void cmdTransitionImage(const VkApi& vk, VkCommandBuffer cmd, VkImage img,
                        VkImageLayout oldLayout, VkImageLayout newLayout,
                        VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                        VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
    VkImageMemoryBarrier imb{};
    imb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    imb.srcAccessMask = srcAccess;
    imb.dstAccessMask = dstAccess;
    imb.oldLayout = oldLayout;
    imb.newLayout = newLayout;
    imb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    imb.image = img;
    imb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vk.CmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &imb);
}

#if defined(_WIN64)

// FFX Upscale ABI descriptors (from AMD FidelityFX SDK 2.4.0 ffx_upscale.h, MIT license)
#define UB_FFX_UPSCALER_VERSION (((4u) << 22) | ((1u) << 12) | (2u))
#define UB_FFX_DESC_CREATE_UPSCALE         FFX_API_MAKE_EFFECT_SUB_ID(FFX_API_EFFECT_ID_UPSCALE, 0x00)
#define UB_FFX_DESC_DISPATCH_UPSCALE       FFX_API_MAKE_EFFECT_SUB_ID(FFX_API_EFFECT_ID_UPSCALE, 0x01)
#define UB_FFX_DESC_QUERY_RENDER_RES       FFX_API_MAKE_EFFECT_SUB_ID(FFX_API_EFFECT_ID_UPSCALE, 0x03)
#define UB_FFX_DESC_QUERY_GPU_MEM          FFX_API_MAKE_EFFECT_SUB_ID(FFX_API_EFFECT_ID_UPSCALE, 0x08)
#define UB_FFX_DESC_CREATE_UPSCALE_VERSION FFX_API_MAKE_EFFECT_SUB_ID(FFX_API_EFFECT_ID_UPSCALE, 0x0b)

enum UbFfxUpscaleFlags : uint32_t {
    UB_FFX_UPSCALE_HDR            = (1u << 0),
    UB_FFX_UPSCALE_DEPTH_INVERTED = (1u << 3),
    UB_FFX_UPSCALE_AUTO_EXPOSURE  = (1u << 5),
    UB_FFX_UPSCALE_DEBUG_CHECK    = (1u << 7),
};

struct UbFfxCreateContextDescUpscale {
    ffxCreateContextDescHeader header;
    uint32_t                   flags;
    FfxApiDimensions2D         maxRenderSize;
    FfxApiDimensions2D         maxUpscaleSize;
    ffxApiMessage              fpMessage;
};

struct UbFfxCreateContextDescUpscaleVersion {
    ffxCreateContextDescHeader header;
    uint32_t                   version;
};

struct UbFfxDispatchDescUpscale {
    ffxDispatchDescHeader header;
    void*                 commandList;
    FfxApiResource        color;
    FfxApiResource        depth;
    FfxApiResource        motionVectors;
    FfxApiResource        exposure;
    FfxApiResource        reactive;
    FfxApiResource        transparencyAndComposition;
    FfxApiResource        output;
    FfxApiFloatCoords2D   jitterOffset;
    FfxApiFloatCoords2D   motionVectorScale;
    FfxApiDimensions2D    renderSize;
    FfxApiDimensions2D    upscaleSize;
    bool                  enableSharpening;
    float                 sharpness;
    float                 frameTimeDelta;
    float                 preExposure;
    bool                  reset;
    float                 cameraNear;
    float                 cameraFar;
    float                 cameraFovAngleVertical;
    float                 viewSpaceToMetersFactor;
    uint32_t              flags;
};

struct UbFfxQueryRenderRes {
    ffxQueryDescHeader header;
    uint32_t           displayWidth;
    uint32_t           displayHeight;
    uint32_t           qualityMode;
    uint32_t*          pOutRenderWidth;
    uint32_t*          pOutRenderHeight;
};

struct UbFfxQueryGpuMem {
    ffxQueryDescHeader        header;
    FfxApiEffectMemoryUsage*  gpuMemoryUsageUpscaler;
};

void ffxMsgCallback(uint32_t type, const wchar_t* message) {
    ERRF("[x64][FFX msg type=%u] %ls\n", type, message ? message : L"(null)");
}

bool initBridgeVkForFsr4(BridgeVk& bvk) {
    if (!bvk.vk.load()) return false;
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "unbound_helper_fsr4";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app, 0, nullptr, 0, nullptr};
    if (bvk.vk.CreateInstance(&ici, nullptr, &bvk.inst) != VK_SUCCESS) return false;
    if (!bvk.vk.loadInstance(bvk.inst)) return false;

    GpuIdRecord rad{}, arc{};
    VkPhysicalDevice arcPd = VK_NULL_HANDLE;
    if (!inspectDevices(bvk.vk, bvk.inst, bvk.pd, rad, arcPd, arc)) return false;

    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, nullptr, {}};
    bvk.vk.GetPhysicalDeviceProperties2(bvk.pd, &p2);
    bvk.timestampPeriodNs = p2.properties.limits.timestampPeriod;

    uint32_t qCount = 0;
    bvk.vk.GetPhysicalDeviceQueueFamilyProperties(bvk.pd, &qCount, nullptr);
    VkQueueFamilyProperties qProps[16]{};
    if (qCount > 16) qCount = 16;
    bvk.vk.GetPhysicalDeviceQueueFamilyProperties(bvk.pd, &qCount, qProps);
    for (uint32_t i = 0; i < qCount; ++i) {
        if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
            (qProps[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && bvk.gfxFamily == UINT32_MAX) {
            bvk.gfxFamily = i;
        }
    }
    if (bvk.gfxFamily == UINT32_MAX) return false;
    bvk.queueFamily = bvk.gfxFamily;

    const char* optExts[] = {
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME,
        VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME,
        VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        "VK_EXT_shader_float8",
        "VK_AMD_buffer_marker",
        "VK_EXT_subgroup_size_control",
        "VK_KHR_shader_float16_int8",
        "VK_KHR_synchronization2",
        "VK_EXT_descriptor_indexing",
    };
    const char* enabledExts[16]{};
    uint32_t extCount = 0;
    for (const char* e : optExts) {
        if (bvk.hasDeviceExt(e)) enabledExts[extCount++] = e;
    }

    VkPhysicalDeviceCooperativeMatrixFeaturesKHR coopFeat{};
    coopFeat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR;

    VkPhysicalDeviceVulkan13Features f13{};
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    if (bvk.hasDeviceExt(VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME)) f13.pNext = &coopFeat;

    VkPhysicalDeviceVulkan12Features f12{};
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    f12.pNext = &f13;

    VkPhysicalDeviceVulkan11Features f11{};
    f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    f11.pNext = &f12;

    VkPhysicalDeviceFeatures2 f2{};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &f11;
    bvk.vk.GetPhysicalDeviceFeatures2(bvk.pd, &f2);
    f12.timelineSemaphore = VK_TRUE;
    // Ensure robustBufferAccess2/bufferDeviceAddressCaptureReplay don't fail creation if unsupported
    f12.bufferDeviceAddressCaptureReplay = VK_FALSE;

    float qPrio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0,
                                bvk.queueFamily, 1, &qPrio};
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = extCount;
    dci.ppEnabledExtensionNames = enabledExts;

    VkResult vr = bvk.vk.CreateDevice(bvk.pd, &dci, nullptr, &bvk.dev);
    if (vr != VK_SUCCESS) {
        ERRF("[x64] initBridgeVkForFsr4 vkCreateDevice failed: %d\n", static_cast<int>(vr));
        return false;
    }
    if (!bvk.vk.loadDevice(bvk.dev)) return false;
    bvk.vk.GetDeviceQueue(bvk.dev, bvk.queueFamily, 0, &bvk.queue);
    return true;
}

struct XessDyn {
    HMODULE dll = nullptr;
    decltype(&xessGetVersion) GetVersion = nullptr;
    decltype(&xessVKGetRequiredInstanceExtensions) VKGetRequiredInstanceExtensions = nullptr;
    decltype(&xessVKGetRequiredDeviceExtensions) VKGetRequiredDeviceExtensions = nullptr;
    decltype(&xessVKGetRequiredDeviceFeatures) VKGetRequiredDeviceFeatures = nullptr;
    decltype(&xessVKCreateContext) VKCreateContext = nullptr;
    decltype(&xessGetOptimalInputResolution) GetOptimalInputResolution = nullptr;
    decltype(&xessGetProperties) GetProperties = nullptr;
    decltype(&xessVKBuildPipelines) VKBuildPipelines = nullptr;
    decltype(&xessVKInit) VKInit = nullptr;
    decltype(&xessVKExecute) VKExecute = nullptr;
    decltype(&xessDestroyContext) DestroyContext = nullptr;

    bool load() {
        dll = LoadLibraryExW(L"build\\kits\\xess\\bin\\libxess.dll", nullptr,
                             LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!dll) return false;
        #define LOAD_XESS(fn) \
            fn = reinterpret_cast<decltype(&xess##fn)>(GetProcAddress(dll, "xess" #fn)); \
            if (!fn) return false
        LOAD_XESS(GetVersion);
        LOAD_XESS(VKGetRequiredInstanceExtensions);
        LOAD_XESS(VKGetRequiredDeviceExtensions);
        LOAD_XESS(VKGetRequiredDeviceFeatures);
        LOAD_XESS(VKCreateContext);
        LOAD_XESS(GetOptimalInputResolution);
        LOAD_XESS(GetProperties);
        LOAD_XESS(VKBuildPipelines);
        LOAD_XESS(VKInit);
        LOAD_XESS(VKExecute);
        LOAD_XESS(DestroyContext);
        #undef LOAD_XESS
        return true;
    }
};

bool initBridgeVkForXeSS(BridgeVk& bvk, const XessDyn& xess) {
    if (!bvk.vk.load()) return false;
    uint32_t reqInstExtCount = 0;
    const char* const* reqInstExts = nullptr;
    uint32_t minApi = VK_API_VERSION_1_3;
    if (xess.VKGetRequiredInstanceExtensions(&reqInstExtCount, &reqInstExts, &minApi) != XESS_RESULT_SUCCESS) {
        return false;
    }
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "unbound_helper_xess";
    app.apiVersion = (minApi > VK_API_VERSION_1_3) ? minApi : VK_API_VERSION_1_3;

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = reqInstExtCount;
    ici.ppEnabledExtensionNames = reqInstExts;
    if (bvk.vk.CreateInstance(&ici, nullptr, &bvk.inst) != VK_SUCCESS) return false;
    if (!bvk.vk.loadInstance(bvk.inst)) return false;

    GpuIdRecord rad{}, arc{};
    VkPhysicalDevice arcPd = VK_NULL_HANDLE;
    if (!inspectDevices(bvk.vk, bvk.inst, bvk.pd, rad, arcPd, arc)) return false;

    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, nullptr, {}};
    bvk.vk.GetPhysicalDeviceProperties2(bvk.pd, &p2);
    bvk.timestampPeriodNs = p2.properties.limits.timestampPeriod;

    uint32_t qCount = 0;
    bvk.vk.GetPhysicalDeviceQueueFamilyProperties(bvk.pd, &qCount, nullptr);
    VkQueueFamilyProperties qProps[16]{};
    if (qCount > 16) qCount = 16;
    bvk.vk.GetPhysicalDeviceQueueFamilyProperties(bvk.pd, &qCount, qProps);
    for (uint32_t i = 0; i < qCount; ++i) {
        if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
            (qProps[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
            bvk.gfxFamily = i;
            break;
        }
    }
    if (bvk.gfxFamily == UINT32_MAX) return false;
    bvk.queueFamily = bvk.gfxFamily;

    uint32_t reqDevExtCount = 0;
    const char* const* reqDevExts = nullptr;
    if (xess.VKGetRequiredDeviceExtensions(bvk.inst, bvk.pd, &reqDevExtCount, &reqDevExts) != XESS_RESULT_SUCCESS) {
        return false;
    }

    std::vector<const char*> allExts;
    for (uint32_t i = 0; i < reqDevExtCount; ++i) allExts.push_back(reqDevExts[i]);
    auto addUniqueExt = [&](const char* name) {
        if (!bvk.hasDeviceExt(name)) return;
        for (const char* existing : allExts) {
            if (std::strcmp(existing, name) == 0) return;
        }
        allExts.push_back(name);
    };
    addUniqueExt(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
    addUniqueExt(VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME);
    addUniqueExt(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    VkPhysicalDeviceVulkan12Features f12{};
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    f12.timelineSemaphore = VK_TRUE;

    VkPhysicalDeviceFeatures2 f2{};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &f12;

    void* featChain = &f2;
    xess_result_t xr = xess.VKGetRequiredDeviceFeatures(bvk.inst, bvk.pd, &featChain);
    if (xr != XESS_RESULT_SUCCESS) {
        ERRF("[x64] xessVKGetRequiredDeviceFeatures failed: %d\n", static_cast<int>(xr));
        return false;
    }

    float qPrio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0,
                                bvk.queueFamily, 1, &qPrio};
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = featChain;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<uint32_t>(allExts.size());
    dci.ppEnabledExtensionNames = allExts.data();
    dci.pEnabledFeatures = nullptr;

    VkResult vr = bvk.vk.CreateDevice(bvk.pd, &dci, nullptr, &bvk.dev);
    if (vr != VK_SUCCESS) {
        ERRF("[x64] initBridgeVkForXeSS vkCreateDevice failed: %d\n", static_cast<int>(vr));
        return false;
    }
    if (!bvk.vk.loadDevice(bvk.dev)) return false;
    bvk.vk.GetDeviceQueue(bvk.dev, bvk.queueFamily, 0, &bvk.queue);
    return true;
}

FfxApiResource makeFfxImageResource(const SharedImageObj& obj, VkFormat fmt,
                                    uint32_t w, uint32_t h, bool isOutput) {
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
               VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    FfxApiResourceDescription desc = ffxApiGetImageResourceDescriptionVK(obj.image, ci, 0);
    return ffxApiGetResourceVK(reinterpret_cast<void*>(obj.image), desc,
                               isOutput ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS
                                        : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
}

int runStep5Fsr4Helper(Step5Shared* s5) {
    BridgeShared* shared = &s5->base;
    BridgeVk bvk;
    if (!initBridgeVkForFsr4(bvk)) {
        shared->helperFailed = 1;
        return 3;
    }
    shared->helperTimestampPeriodNs = bvk.timestampPeriodNs;

    HMODULE ffxMod = LoadLibraryExW(L"build\\kits\\fsr4\\signedbin\\amd_fidelityfx_loader_vk.dll",
                                    nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!ffxMod) {
        ERRF("[x64] failed to load amd_fidelityfx_loader_vk.dll: %lu\n", GetLastError());
        shared->helperFailed = 1;
        return 4;
    }
    ffxFunctions ffx{};
    ffxLoadFunctions(&ffx, ffxMod);
    if (!ffx.CreateContext || !ffx.DestroyContext || !ffx.Query || !ffx.Dispatch || !ffx.Configure) {
        shared->helperFailed = 1;
        return 4;
    }

    ffxConfigureDescGlobalDebug dbgCfg{};
    dbgCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG;
    dbgCfg.effectId = FFX_API_EFFECT_ID_UPSCALE;
    dbgCfg.fpMessage = ffxMsgCallback;
    dbgCfg.debugLevel = FFX_API_CONFIGURE_GLOBALDEBUG_LEVEL_WARNINGS;
    ffx.Configure(nullptr, &dbgCfg.header);

    VkDeviceContext vkDevCtx{};
    vkDevCtx.vkDevice = bvk.dev;
    vkDevCtx.vkPhysicalDevice = bvk.pd;
    vkDevCtx.vkDeviceProcAddr = bvk.vk.GetDeviceProcAddr;

    // Query all upscaler versions offered on this Radeon RX 7900 XTX
    uint64_t verCount = 0;
    ffxQueryDescGetVersions verQ{};
    verQ.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    verQ.createDescType = UB_FFX_DESC_CREATE_UPSCALE;
    verQ.device = &vkDevCtx;
    verQ.outputCount = &verCount;
    ffx.Query(nullptr, &verQ.header);

    uint64_t verIds[16]{};
    const char* verNames[16]{};
    if (verCount > 16) verCount = 16;
    verQ.versionIds = verIds;
    verQ.versionNames = verNames;
    ffx.Query(nullptr, &verQ.header);

    size_t pos = 0;
    pos += static_cast<size_t>(std::snprintf(s5->versionInfo + pos, sizeof(s5->versionInfo) - pos,
                                             "count=%llu: ", static_cast<unsigned long long>(verCount)));
    for (uint64_t i = 0; i < verCount && pos + 4 < sizeof(s5->versionInfo); ++i) {
        pos += static_cast<size_t>(std::snprintf(
            s5->versionInfo + pos, sizeof(s5->versionInfo) - pos,
            "%s[%s id=0x%llx]", (i ? ", " : ""),
            verNames[i] ? verNames[i] : "?",
            static_cast<unsigned long long>(verIds[i])));
    }

    // Query recommended Quality render resolution at 2560x1440
    uint32_t qRW = 0, qRH = 0;
    UbFfxQueryRenderRes rrQ{};
    rrQ.header.type = UB_FFX_DESC_QUERY_RENDER_RES;
    rrQ.displayWidth = s5->upscaleW;
    rrQ.displayHeight = s5->upscaleH;
    rrQ.qualityMode = 1u; // QUALITY (1.5x)
    rrQ.pOutRenderWidth = &qRW;
    rrQ.pOutRenderHeight = &qRH;
    ffxCreateBackendVKDesc bkQ{};
    bkQ.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    bkQ.deviceContext = vkDevCtx;
    rrQ.header.pNext = &bkQ.header;
    ffx.Query(nullptr, &rrQ.header);
    std::snprintf(s5->extraReport, sizeof(s5->extraReport),
                  "FSR Quality(1.5x) queried render res for %ux%u = %ux%u",
                  s5->upscaleW, s5->upscaleH, qRW, qRH);

    const uint32_t rW = s5->renderW;
    const uint32_t rH = s5->renderH;
    const uint32_t uW = s5->upscaleW;
    const uint32_t uH = s5->upscaleH;

    SharedImageObj imgs[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        const uint32_t iw = (i == 4) ? uW : rW;
        const uint32_t ih = (i == 4) ? uH : rH;
        HANDLE hImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->imgHandles[i]));
        if (!bvk.createOrImportImage(kImgFormats[i], iw, ih, false, hImp, imgs[i], nullptr)) {
            shared->helperFailed = 1;
            return 5;
        }
    }
    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE hSemImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->semHandle));
    if (!bvk.createTimelineSemaphore(false, hSemImp, timeline, nullptr)) {
        shared->helperFailed = 1;
        return 6;
    }

    const uint64_t vramBefore = queryDeviceLocalVramBytes(bvk.vk, bvk.pd);

    UbFfxCreateContextDescUpscaleVersion verDesc{};
    verDesc.header.type = UB_FFX_DESC_CREATE_UPSCALE_VERSION;
    verDesc.version = UB_FFX_UPSCALER_VERSION;

    ffxCreateBackendVKDesc backendDesc{};
    backendDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backendDesc.header.pNext = &verDesc.header;
    backendDesc.deviceContext = vkDevCtx;

    UbFfxCreateContextDescUpscale createDesc{};
    createDesc.header.type = UB_FFX_DESC_CREATE_UPSCALE;
    createDesc.header.pNext = &backendDesc.header;
    createDesc.flags = UB_FFX_UPSCALE_HDR | UB_FFX_UPSCALE_AUTO_EXPOSURE | UB_FFX_UPSCALE_DEPTH_INVERTED;
    createDesc.maxRenderSize = {rW, rH};
    createDesc.maxUpscaleSize = {uW, uH};
    createDesc.fpMessage = ffxMsgCallback;

    ffxContext ctx = nullptr;
    ffxReturnCode_t frc = ffx.CreateContext(&ctx, &createDesc.header, nullptr);
    if (frc != FFX_API_RETURN_OK || !ctx) {
        ERRF("[x64] ffxCreateContext failed: %u\n", frc);
        shared->helperFailed = 1;
        return 7;
    }

    ffxQueryGetProviderVersion provVer{};
    provVer.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (ffx.Query(&ctx, &provVer.header) == FFX_API_RETURN_OK && provVer.versionName) {
        std::snprintf(s5->activeProvider, sizeof(s5->activeProvider), "%s (0x%llx)",
                      provVer.versionName, static_cast<unsigned long long>(provVer.versionId));
    }

    FfxApiEffectMemoryUsage memUsage{};
    UbFfxQueryGpuMem memQ{};
    memQ.header.type = UB_FFX_DESC_QUERY_GPU_MEM;
    memQ.gpuMemoryUsageUpscaler = &memUsage;
    if (ffx.Query(&ctx, &memQ.header) == FFX_API_RETURN_OK) {
        s5->apiMemoryBytes = memUsage.totalUsageInBytes;
        s5->apiAliasableBytes = memUsage.aliasableUsageInBytes;
    }

    const uint32_t total = shared->totalFrames;
    VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                               VK_QUERY_TYPE_TIMESTAMP, 2 * total, 0};
    VkQueryPool qpool = VK_NULL_HANDLE;
    bvk.vk.CreateQueryPool(bvk.dev, &qpci, nullptr, &qpool);

    constexpr uint32_t kSlots = 4;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer allCmds[1 + kSlots]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 + kSlots};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(allCmds[0], &bi);
        bvk.vk.CmdResetQueryPool(allCmds[0], qpool, 0, 2 * total);
        bvk.vk.EndCommandBuffer(allCmds[0]);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &allCmds[0], 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kSlots; ++i) bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);

    std::atomic_ref<uint32_t>(shared->helperReady).store(1u, std::memory_order_release);

    for (uint32_t n = 0; n < total; ++n) {
        auto& slotRef = shared->ring[n % kRingSize];
        const uint64_t targetSeq = static_cast<uint64_t>(n) + 1ull;
        while (std::atomic_ref<uint64_t>(slotRef.sequence).load(std::memory_order_acquire) != targetSeq) {
            if (std::atomic_ref<uint32_t>(shared->stopRequested).load(std::memory_order_acquire) != 0u) goto cleanup;
            _mm_pause();
        }
        FrameRingSlot local = slotRef;

        const uint32_t s = n % kSlots;
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        VkCommandBuffer cmd = allCmds[1 + s];
        bvk.vk.ResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(cmd, &bi);

        for (uint32_t i = 0; i < 4; ++i) {
            cmdTransitionImage(bvk.vk, cmd, imgs[i].image,
                               VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        }

        bvk.vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qpool, 2 * n + 0);

        UbFfxDispatchDescUpscale disp{};
        disp.header.type = UB_FFX_DESC_DISPATCH_UPSCALE;
        disp.commandList = cmd;
        disp.color = makeFfxImageResource(imgs[0], kImgFormats[0], rW, rH, false);
        disp.motionVectors = makeFfxImageResource(imgs[1], kImgFormats[1], rW, rH, false);
        disp.depth = makeFfxImageResource(imgs[2], kImgFormats[2], rW, rH, false);
        disp.reactive = makeFfxImageResource(imgs[3], kImgFormats[3], rW, rH, false);
        disp.output = makeFfxImageResource(imgs[4], kImgFormats[4], uW, uH, true);
        disp.jitterOffset = {local.jitterX, local.jitterY};
        disp.motionVectorScale = {1.0f, 1.0f};
        disp.renderSize = {rW, rH};
        disp.upscaleSize = {uW, uH};
        disp.enableSharpening = false;
        disp.sharpness = 0.0f;
        disp.frameTimeDelta = 16.667f;
        disp.preExposure = 1.0f;
        disp.reset = (local.reset != 0u);
        disp.cameraNear = 0.1f;
        disp.cameraFar = 1000.0f;
        disp.cameraFovAngleVertical = 1.04719755f;
        disp.viewSpaceToMetersFactor = 1.0f;
        disp.flags = 0;

        ffxReturnCode_t drc = ffx.Dispatch(&ctx, &disp.header);
        if (drc != FFX_API_RETURN_OK) {
            ERRF("[x64] ffxDispatch failed at frame %u: %u\n", n, drc);
            shared->helperFailed = 1;
            bvk.vk.EndCommandBuffer(cmd);
            break;
        }

        bvk.vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 2 * n + 1);

        for (uint32_t i = 0; i < 4; ++i) {
            cmdTransitionImage(bvk.vk, cmd, imgs[i].image,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                               VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                               VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        }
        cmdTransitionImage(bvk.vk, cmd, imgs[4].image,
                           VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                           VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                           VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        bvk.vk.EndCommandBuffer(cmd);

        const uint64_t waitVal = 2ull * n + 1ull;
        const uint64_t sigVal  = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssi{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                           1, &waitVal, 1, &sigVal};
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tssi, 1, &timeline, &waitStage, 1, &cmd, 1, &timeline};
        if (bvk.vk.QueueSubmit(bvk.queue, 1, &si, fences[s]) != VK_SUCCESS) {
            shared->helperFailed = 1;
            break;
        }
    }

    bvk.vk.QueueWaitIdle(bvk.queue);
    {
        const uint64_t vramAfter = queryDeviceLocalVramBytes(bvk.vk, bvk.pd);
        s5->vramDeltaBytes = static_cast<int64_t>(vramAfter) - static_cast<int64_t>(vramBefore);
    }
    bvk.vk.GetQueryPoolResults(bvk.dev, qpool, 0, 2 * total,
                               sizeof(uint64_t) * 2 * total, s5->helperUpscaleTs,
                               sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    std::atomic_ref<uint32_t>(shared->helperFramesDone).store(total, std::memory_order_release);

cleanup:
    bvk.vk.DeviceWaitIdle(bvk.dev);
    if (ctx) ffx.DestroyContext(&ctx, nullptr);
    for (uint32_t i = 0; i < kSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyQueryPool(bvk.dev, qpool, nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();
    FreeLibrary(ffxMod);
    return 0;
}

int runStep5XeSSHelper(Step5Shared* s5) {
    BridgeShared* shared = &s5->base;
    XessDyn xess;
    if (!xess.load()) {
        ERRF("[x64] failed to load libxess.dll: %lu\n", GetLastError());
        shared->helperFailed = 1;
        return 3;
    }

    xess_version_t ver{};
    xess.GetVersion(&ver);
    std::snprintf(s5->versionInfo, sizeof(s5->versionInfo), "XeSS SDK %u.%u.%u",
                  ver.major, ver.minor, ver.patch);
    std::snprintf(s5->activeProvider, sizeof(s5->activeProvider), "XeSS VK %u.%u.%u (Radeon DP4a/SM6.4)",
                  ver.major, ver.minor, ver.patch);

    BridgeVk bvk;
    if (!initBridgeVkForXeSS(bvk, xess)) {
        shared->helperFailed = 1;
        return 4;
    }
    shared->helperTimestampPeriodNs = bvk.timestampPeriodNs;

    const uint32_t rW = s5->renderW;
    const uint32_t rH = s5->renderH;
    const uint32_t uW = s5->upscaleW;
    const uint32_t uH = s5->upscaleH;

    SharedImageObj imgs[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        const uint32_t iw = (i == 4) ? uW : rW;
        const uint32_t ih = (i == 4) ? uH : rH;
        HANDLE hImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->imgHandles[i]));
        if (!bvk.createOrImportImage(kImgFormats[i], iw, ih, false, hImp, imgs[i], nullptr)) {
            shared->helperFailed = 1;
            return 5;
        }
    }
    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE hSemImp = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->semHandle));
    if (!bvk.createTimelineSemaphore(false, hSemImp, timeline, nullptr)) {
        shared->helperFailed = 1;
        return 6;
    }

    const uint64_t vramBefore = queryDeviceLocalVramBytes(bvk.vk, bvk.pd);

    xess_context_handle_t xctx = nullptr;
    xess_result_t xr = xess.VKCreateContext(bvk.inst, bvk.pd, bvk.dev, &xctx);
    if (xr != XESS_RESULT_SUCCESS || !xctx) {
        ERRF("[x64] xessVKCreateContext failed: %d\n", static_cast<int>(xr));
        shared->helperFailed = 1;
        return 7;
    }

    xess_2d_t outRes{uW, uH};
    xess_2d_t optQ{}, minQ{}, maxQ{}, optUQ{}, minUQ{}, maxUQ{};
    xess.GetOptimalInputResolution(xctx, &outRes, XESS_QUALITY_SETTING_QUALITY, &optQ, &minQ, &maxQ);
    xess.GetOptimalInputResolution(xctx, &outRes, XESS_QUALITY_SETTING_ULTRA_QUALITY, &optUQ, &minUQ, &maxUQ);
    std::snprintf(s5->extraReport, sizeof(s5->extraReport),
                  "XeSS optimal input for %ux%u: Quality(1.7x)=%ux%u, UltraQuality(1.5x)=%ux%u",
                  uW, uH, optQ.x, optQ.y, optUQ.x, optUQ.y);

    xess_properties_t xprops{};
    if (xess.GetProperties(xctx, &outRes, &xprops) == XESS_RESULT_SUCCESS) {
        s5->apiMemoryBytes = xprops.tempBufferHeapSize + xprops.tempTextureHeapSize;
        s5->apiAliasableBytes = xprops.tempBufferHeapSize;
    }

    const uint32_t initFlags = XESS_INIT_FLAG_INVERTED_DEPTH |
                               XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE |
                               XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK;

    xess_vk_init_params_t ip{};
    ip.outputResolution = outRes;
    ip.qualitySetting = (s5->qualityPreset == 0) ? XESS_QUALITY_SETTING_AA :
                        (s5->qualityPreset == 1) ? XESS_QUALITY_SETTING_ULTRA_QUALITY :
                                                   XESS_QUALITY_SETTING_QUALITY;
    ip.initFlags = initFlags;
    ip.creationNodeMask = 1;
    ip.visibleNodeMask = 1;

    xess.VKBuildPipelines(xctx, VK_NULL_HANDLE, true, initFlags);
    xr = xess.VKInit(xctx, &ip);
    if (xr != XESS_RESULT_SUCCESS) {
        ERRF("[x64] xessVKInit failed: %d\n", static_cast<int>(xr));
        shared->helperFailed = 1;
        return 8;
    }

    const uint32_t total = shared->totalFrames;
    VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                               VK_QUERY_TYPE_TIMESTAMP, 2 * total, 0};
    VkQueryPool qpool = VK_NULL_HANDLE;
    bvk.vk.CreateQueryPool(bvk.dev, &qpci, nullptr, &qpool);

    constexpr uint32_t kSlots = 4;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer allCmds[1 + kSlots]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 + kSlots};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(allCmds[0], &bi);
        bvk.vk.CmdResetQueryPool(allCmds[0], qpool, 0, 2 * total);
        bvk.vk.EndCommandBuffer(allCmds[0]);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &allCmds[0], 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kSlots; ++i) bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);

    std::atomic_ref<uint32_t>(shared->helperReady).store(1u, std::memory_order_release);

    const VkImageSubresourceRange colorSub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (uint32_t n = 0; n < total; ++n) {
        auto& slotRef = shared->ring[n % kRingSize];
        const uint64_t targetSeq = static_cast<uint64_t>(n) + 1ull;
        while (std::atomic_ref<uint64_t>(slotRef.sequence).load(std::memory_order_acquire) != targetSeq) {
            if (std::atomic_ref<uint32_t>(shared->stopRequested).load(std::memory_order_acquire) != 0u) goto cleanup;
            _mm_pause();
        }
        FrameRingSlot local = slotRef;

        const uint32_t s = n % kSlots;
        bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
        bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

        VkCommandBuffer cmd = allCmds[1 + s];
        bvk.vk.ResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(cmd, &bi);

        for (uint32_t i = 0; i < 4; ++i) {
            cmdTransitionImage(bvk.vk, cmd, imgs[i].image,
                               VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        }

        bvk.vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qpool, 2 * n + 0);

        xess_vk_execute_params_t ep{};
        ep.colorTexture = {imgs[0].view, imgs[0].image, colorSub, kImgFormats[0], rW, rH};
        ep.velocityTexture = {imgs[1].view, imgs[1].image, colorSub, kImgFormats[1], rW, rH};
        ep.depthTexture = {imgs[2].view, imgs[2].image, colorSub, kImgFormats[2], rW, rH};
        ep.responsivePixelMaskTexture = {imgs[3].view, imgs[3].image, colorSub, kImgFormats[3], rW, rH};
        ep.outputTexture = {imgs[4].view, imgs[4].image, colorSub, kImgFormats[4], uW, uH};
        ep.jitterOffsetX = local.jitterX;
        ep.jitterOffsetY = local.jitterY;
        ep.exposureScale = 1.0f;
        ep.resetHistory = local.reset;
        ep.inputWidth = rW;
        ep.inputHeight = rH;

        xr = xess.VKExecute(xctx, cmd, &ep);
        if (xr != XESS_RESULT_SUCCESS) {
            ERRF("[x64] xessVKExecute failed at frame %u: %d\n", n, static_cast<int>(xr));
            shared->helperFailed = 1;
            bvk.vk.EndCommandBuffer(cmd);
            break;
        }

        bvk.vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 2 * n + 1);

        for (uint32_t i = 0; i < 4; ++i) {
            cmdTransitionImage(bvk.vk, cmd, imgs[i].image,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                               VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                               VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        }
        cmdTransitionImage(bvk.vk, cmd, imgs[4].image,
                           VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                           VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                           VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        bvk.vk.EndCommandBuffer(cmd);

        const uint64_t waitVal = 2ull * n + 1ull;
        const uint64_t sigVal  = 2ull * n + 2ull;
        VkTimelineSemaphoreSubmitInfo tssi{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                           1, &waitVal, 1, &sigVal};
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tssi, 1, &timeline, &waitStage, 1, &cmd, 1, &timeline};
        if (bvk.vk.QueueSubmit(bvk.queue, 1, &si, fences[s]) != VK_SUCCESS) {
            shared->helperFailed = 1;
            break;
        }
    }

    bvk.vk.QueueWaitIdle(bvk.queue);
    {
        const uint64_t vramAfter = queryDeviceLocalVramBytes(bvk.vk, bvk.pd);
        s5->vramDeltaBytes = static_cast<int64_t>(vramAfter) - static_cast<int64_t>(vramBefore);
    }
    bvk.vk.GetQueryPoolResults(bvk.dev, qpool, 0, 2 * total,
                               sizeof(uint64_t) * 2 * total, s5->helperUpscaleTs,
                               sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    std::atomic_ref<uint32_t>(shared->helperFramesDone).store(total, std::memory_order_release);

cleanup:
    bvk.vk.DeviceWaitIdle(bvk.dev);
    if (xctx) xess.DestroyContext(xctx);
    for (uint32_t i = 0; i < kSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyQueryPool(bvk.dev, qpool, nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();
    FreeLibrary(xess.dll);
    return 0;
}

// UNTESTED DLSS evaluation wrapper (kept compiled in x64 binary; no NVIDIA GPU on this PC)
[[maybe_unused]] NVSDK_NGX_Result evaluateDlssUntested(
    VkCommandBuffer cmd, NVSDK_NGX_Handle* dlssHandle, NVSDK_NGX_Parameter* dlssParams,
    const SharedImageObj (&imgs)[kNumImages], uint32_t rW, uint32_t rH, uint32_t uW, uint32_t uH,
    float jx, float jy, bool reset) {
    VkImageSubresourceRange sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    NVSDK_NGX_Resource_VK col = NVSDK_NGX_Create_ImageView_Resource_VK(imgs[0].view, imgs[0].image, sub, kImgFormats[0], rW, rH, false);
    NVSDK_NGX_Resource_VK mv  = NVSDK_NGX_Create_ImageView_Resource_VK(imgs[1].view, imgs[1].image, sub, kImgFormats[1], rW, rH, false);
    NVSDK_NGX_Resource_VK dep = NVSDK_NGX_Create_ImageView_Resource_VK(imgs[2].view, imgs[2].image, sub, kImgFormats[2], rW, rH, false);
    NVSDK_NGX_Resource_VK out = NVSDK_NGX_Create_ImageView_Resource_VK(imgs[4].view, imgs[4].image, sub, kImgFormats[4], uW, uH, true);

    NVSDK_NGX_VK_DLSS_Eval_Params eval{};
    eval.Feature.pInColor = &col;
    eval.Feature.pInOutput = &out;
    eval.pInDepth = &dep;
    eval.pInMotionVectors = &mv;
    eval.InJitterOffsetX = jx;
    eval.InJitterOffsetY = jy;
    eval.InRenderSubrectDimensions = {rW, rH};
    eval.InReset = reset ? 1 : 0;
    eval.InMVScaleX = 1.0f;
    eval.InMVScaleY = 1.0f;
    eval.InPreExposure = 1.0f;
    eval.InExposureScale = 1.0f;
    eval.InFrameTimeDeltaInMsec = 16.667f;
    return NGX_VULKAN_EVALUATE_DLSS_EXT(cmd, dlssHandle, dlssParams, &eval);
}

int runStep5ProbeArcAndDlssHelper(Step5Shared* s5) {
    BridgeShared* shared = &s5->base;
    VkApi vk;
    VkInstance inst = VK_NULL_HANDLE;
    if (!createVulkan13Instance(vk, inst)) {
        shared->helperFailed = 1;
        return 3;
    }

    VkPhysicalDevice radeonPd = VK_NULL_HANDLE, arcPd = VK_NULL_HANDLE;
    GpuIdRecord radRec{}, arcRec{};
    inspectDevices(vk, inst, radeonPd, radRec, arcPd, arcRec);

    size_t pos = 0;
    // 1) Cross-GPU import test: try importing Radeon's OPAQUE_WIN32 RGBA16F handle onto Intel Arc A310
    HANDLE hRadImg = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shared->imgHandles[0]));
    if (arcPd != VK_NULL_HANDLE && hRadImg) {
        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &prio};
        const char* arcExts[] = {VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME};
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &qci, 0, nullptr, 1, arcExts, nullptr};
        VkDevice arcDev = VK_NULL_HANDLE;
        VkResult dvr = vk.CreateDevice(arcPd, &dci, nullptr, &arcDev);
        if (dvr == VK_SUCCESS) {
            VkApi arcVk = vk;
            arcVk.loadDevice(arcDev);

            VkExternalMemoryImageCreateInfo extImg{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr,
                                                   VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT};
            VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &extImg, 0, VK_IMAGE_TYPE_2D,
                                  VK_FORMAT_R16G16B16A16_SFLOAT, {kWidth, kHeight, 1}, 1, 1,
                                  VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
                                  VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
            VkImage arcImg = VK_NULL_HANDLE;
            VkResult ivr = arcVk.CreateImage(arcDev, &ici, nullptr, &arcImg);
            VkResult avr = VK_ERROR_INITIALIZATION_FAILED;
            VkResult bvr = VK_ERROR_INITIALIZATION_FAILED;
            VkDeviceMemory arcMem = VK_NULL_HANDLE;
            if (ivr == VK_SUCCESS) {
                VkMemoryRequirements mr{};
                arcVk.GetImageMemoryRequirements(arcDev, arcImg, &mr);
                VkPhysicalDeviceMemoryProperties mp{};
                vk.GetPhysicalDeviceMemoryProperties(arcPd, &mp);
                uint32_t memIdx = 0;
                for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
                    if ((mr.memoryTypeBits & (1u << i)) &&
                        (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
                        memIdx = i;
                        break;
                    }
                }
                VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, arcImg, VK_NULL_HANDLE};
                VkImportMemoryWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &ded,
                                                     VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, hRadImg, nullptr};
                VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp, mr.size, memIdx};
                avr = arcVk.AllocateMemory(arcDev, &mai, nullptr, &arcMem);
                if (avr == VK_SUCCESS) {
                    bvr = arcVk.BindImageMemory(arcDev, arcImg, arcMem, 0);
                }
            }
            pos += static_cast<size_t>(std::snprintf(
                s5->extraReport + pos, sizeof(s5->extraReport) - pos,
                "Arc A310 cross-GPU import of Radeon OPAQUE_WIN32 image: UUIDs/LUIDs differ, "
                "CreateImage=%d AllocateMemory(Import)=%d BindImageMemory=%d (cannot share directly without PCIe staging)\n",
                static_cast<int>(ivr), static_cast<int>(avr), static_cast<int>(bvr)));
            if (arcImg) arcVk.DestroyImage(arcDev, arcImg, nullptr);
            if (arcMem) arcVk.FreeMemory(arcDev, arcMem, nullptr);
            arcVk.DestroyDevice(arcDev, nullptr);
        }
        CloseHandle(hRadImg);
    }

    // 2) DLSS NGX support query on Radeon RX 7900 XTX (no NVIDIA GPU on this PC)
    wchar_t fullDlssDir[MAX_PATH]{};
    GetFullPathNameW(L"build\\kits\\dlss\\lib\\Windows_x86_64\\rel", MAX_PATH, fullDlssDir, nullptr);
    wchar_t fullDataDir[MAX_PATH]{};
    GetFullPathNameW(L"build\\upscale", MAX_PATH, fullDataDir, nullptr);

    const wchar_t* dlssPaths[1] = {fullDlssDir};
    NVSDK_NGX_FeatureCommonInfo commonInfo{};
    commonInfo.PathListInfo.Path = dlssPaths;
    commonInfo.PathListInfo.Length = 1;

    NVSDK_NGX_FeatureDiscoveryInfo disc{};
    disc.SDKVersion = NVSDK_NGX_Version_API;
    disc.FeatureID = NVSDK_NGX_Feature_SuperSampling;
    disc.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
    disc.Identifier.v.ProjectDesc.ProjectId = "a0f57b54-1daf-4934-90ae-c4035c19df04";
    disc.Identifier.v.ProjectDesc.EngineType = NVSDK_NGX_ENGINE_TYPE_CUSTOM;
    disc.Identifier.v.ProjectDesc.EngineVersion = "1.0.0";
    disc.ApplicationDataPath = fullDataDir;
    disc.FeatureInfo = &commonInfo;

    NVSDK_NGX_FeatureRequirement req{};
    NVSDK_NGX_Result reqRes = NVSDK_NGX_VULKAN_GetFeatureRequirements(inst, radeonPd, &disc, &req);

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &prio};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &qci, 0, nullptr, 0, nullptr, nullptr};
    VkDevice radDev = VK_NULL_HANDLE;
    vk.CreateDevice(radeonPd, &dci, nullptr, &radDev);
    VkApi radVk = vk;
    radVk.loadDevice(radDev);

    NVSDK_NGX_Result initRes = NVSDK_NGX_VULKAN_Init_with_ProjectID(
        "a0f57b54-1daf-4934-90ae-c4035c19df04", NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0.0",
        fullDataDir, inst, radeonPd, radDev, vk.GetInstanceProcAddr, vk.GetDeviceProcAddr,
        &commonInfo, NVSDK_NGX_Version_API);
    if (NVSDK_NGX_SUCCEED(initRes)) {
        NVSDK_NGX_VULKAN_Shutdown1(radDev);
    }

    pos += static_cast<size_t>(std::snprintf(
        s5->extraReport + pos, sizeof(s5->extraReport) - pos,
        "DLSS NGX on Radeon PC: GetFeatureRequirements=0x%08x (%ls) FeatureSupported=0x%x | "
        "Init_with_ProjectID=0x%08x (%ls) -> clean NOT AVAILABLE (code path compiled, marked UNTESTED)",
        static_cast<unsigned>(reqRes), GetNGXResultAsString(reqRes),
        static_cast<unsigned>(req.FeatureSupported),
        static_cast<unsigned>(initRes), GetNGXResultAsString(initRes)));

    radVk.DestroyDevice(radDev, nullptr);
    vk.DestroyInstance(inst, nullptr);
    std::atomic_ref<uint32_t>(shared->helperReady).store(1u, std::memory_order_release);
    std::atomic_ref<uint32_t>(shared->helperFramesDone).store(1u, std::memory_order_release);
    return 0;
}

int runStep5Helper(uint64_t shmHandleVal, uint64_t startEventVal) {
    HANDLE hMap = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shmHandleVal));
    HANDLE hStart = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(startEventVal));
    auto* s5 = static_cast<Step5Shared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Step5Shared)));
    if (!s5 || s5->base.magic != kHandshakeMagic) return 2;
    if (hStart) WaitForSingleObject(hStart, 15000);

    int rc = 1;
    if (s5->method == static_cast<uint32_t>(Step5Method::Fsr4)) {
        rc = runStep5Fsr4Helper(s5);
    } else if (s5->method == static_cast<uint32_t>(Step5Method::XeSS)) {
        rc = runStep5XeSSHelper(s5);
    } else if (s5->method == static_cast<uint32_t>(Step5Method::ProbeArcAndDlss)) {
        rc = runStep5ProbeArcAndDlssHelper(s5);
    }
    UnmapViewOfFile(s5);
    return rc;
}

#endif // defined(_WIN64)

bool runStep5MethodCase(const wchar_t* selfPath, Step5Method method, uint32_t qualityPreset,
                        uint32_t renderW, uint32_t renderH, uint32_t upscaleW, uint32_t upscaleH,
                        const char* caseLabel, bool printHeaderInfo) {
    BridgeVk bvk;
    if (!bvk.init(false, false)) return false;

    SharedImageObj imgs[kNumImages]{};
    HANDLE localImgHandles[kNumImages]{};
    for (uint32_t i = 0; i < kNumImages; ++i) {
        const uint32_t iw = (i == 4) ? upscaleW : renderW;
        const uint32_t ih = (i == 4) ? upscaleH : renderH;
        if (!bvk.createOrImportImage(kImgFormats[i], iw, ih, true, nullptr, imgs[i], &localImgHandles[i])) {
            return false;
        }
    }

    VkSemaphore timeline = VK_NULL_HANDLE;
    HANDLE localSemHandle = nullptr;
    if (!bvk.createTimelineSemaphore(true, nullptr, timeline, &localSemHandle)) return false;

    VkDescriptorSetLayoutBinding bindA[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindA[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    ComputePipe pipeSynth{};
    if (!bvk.createComputePipe(g_spv_synth_scene, sizeof(g_spv_synth_scene),
                               bindA, 4, sizeof(PushSynthScene), pipeSynth)) {
        return false;
    }

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize};
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    bvk.vk.CreateDescriptorPool(bvk.dev, &dpci, nullptr, &dpool);

    VkDescriptorSet dset = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 1, &pipeSynth.dsl};
    bvk.vk.AllocateDescriptorSets(bvk.dev, &dsai, &dset);

    VkDescriptorImageInfo dii[4]{};
    VkWriteDescriptorSet writes[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        dii[i] = {VK_NULL_HANDLE, imgs[i].view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dset, i, 0, 1,
                     VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dii[i], nullptr, nullptr};
    }
    bvk.vk.UpdateDescriptorSets(bvk.dev, 4, writes, 0, nullptr);

    constexpr uint32_t kHostSlots = 2;
    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                 VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, bvk.queueFamily};
    VkCommandPool cpool = VK_NULL_HANDLE;
    bvk.vk.CreateCommandPool(bvk.dev, &cpci, nullptr, &cpool);

    VkCommandBuffer allCmds[2 + kHostSlots]{};
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                     cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2 + kHostSlots};
    bvk.vk.AllocateCommandBuffers(bvk.dev, &cbai, allCmds);
    VkCommandBuffer initCmd = allCmds[0];
    VkCommandBuffer readCmd = allCmds[1];
    VkCommandBuffer* cmdA = &allCmds[2];

    {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(initCmd, &bi);
        VkImageMemoryBarrier imbs[kNumImages]{};
        for (uint32_t i = 0; i < kNumImages; ++i) {
            imbs[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            imbs[i].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
            imbs[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            imbs[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            imbs[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imbs[i].image = imgs[i].image;
            imbs[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        bvk.vk.CmdPipelineBarrier(initCmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                  0, 0, nullptr, 0, nullptr, kNumImages, imbs);
        bvk.vk.EndCommandBuffer(initCmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &initCmd, 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &si, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);
    }

    VkFence fences[kHostSlots]{};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.CreateFence(bvk.dev, &fci, nullptr, &fences[i]);

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                     0, sizeof(Step5Shared), nullptr);
    HANDLE hStart = CreateEventW(&sa, TRUE, FALSE, nullptr);
    auto* s5 = static_cast<Step5Shared*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Step5Shared)));
    std::memset(s5, 0, sizeof(*s5));
    BridgeShared* shared = &s5->base;
    shared->magic = kHandshakeMagic;
    shared->totalFrames = (method == Step5Method::ProbeArcAndDlss) ? 1u : kStep5Total;
    s5->method = static_cast<uint32_t>(method);
    s5->qualityPreset = qualityPreset;
    s5->renderW = renderW;
    s5->renderH = renderH;
    s5->upscaleW = upscaleW;
    s5->upscaleH = upscaleH;

    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    wchar_t helperPath[MAX_PATH]{};
    std::wcsncpy(helperPath, selfPath, MAX_PATH - 1);
    wchar_t* pos = std::wcsstr(helperPath, L"_x86.exe");
    std::wcscpy(pos, L"_x64.exe");

    wchar_t cmdLine[512]{};
    std::swprintf(cmdLine, 512, L"\"%ls\" --helper --step 5 --shm 0x%llx --ready 0x%llx",
                  helperPath,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hMap)),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hStart)));

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(helperPath, cmdLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);

    for (uint32_t i = 0; i < kNumImages; ++i) {
        if (method == Step5Method::ProbeArcAndDlss && i > 0) {
            CloseHandle(localImgHandles[i]);
            continue;
        }
        HANDLE hDup = nullptr;
        DuplicateHandle(GetCurrentProcess(), localImgHandles[i], pi.hProcess, &hDup,
                        0, FALSE, DUPLICATE_SAME_ACCESS);
        CloseHandle(localImgHandles[i]);
        shared->imgHandles[i] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hDup));
    }
    if (method != Step5Method::ProbeArcAndDlss) {
        HANDLE hSemDup = nullptr;
        DuplicateHandle(GetCurrentProcess(), localSemHandle, pi.hProcess, &hSemDup,
                        0, FALSE, DUPLICATE_SAME_ACCESS);
        shared->semHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hSemDup));
    }
    CloseHandle(localSemHandle);

    MemoryBarrier();
    SetEvent(hStart);

    while (std::atomic_ref<uint32_t>(shared->helperReady).load(std::memory_order_acquire) == 0u) {
        if (std::atomic_ref<uint32_t>(shared->helperFailed).load(std::memory_order_acquire) != 0u ||
            WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            ERRF("[x86] Step 5 helper failed during init for %s\n", caseLabel);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return false;
        }
        Sleep(1);
    }

    bool ok = true;
    if (method == Step5Method::ProbeArcAndDlss) {
        WaitForSingleObject(pi.hProcess, 10000);
        LOGF("%s\n", s5->extraReport);
    } else {
        const uint32_t gx = (renderW + 15u) / 16u;
        const uint32_t gy = (renderH + 15u) / 16u;

        for (uint32_t n = 0; n < kStep5Total; ++n) {
            const uint32_t s = n % kHostSlots;
            bvk.vk.WaitForFences(bvk.dev, 1, &fences[s], VK_TRUE, 5000000000ull);
            bvk.vk.ResetFences(bvk.dev, 1, &fences[s]);

            const float jx = haltonSeq((n % 32u) + 1u, 2u) - 0.5f;
            const float jy = haltonSeq((n % 32u) + 1u, 3u) - 0.5f;

            FrameRingSlot local{};
            local.frameIndex = n + 1u;
            local.renderWidth = renderW;
            local.renderHeight = renderH;
            local.upscaleWidth = upscaleW;
            local.upscaleHeight = upscaleH;
            local.jitterX = jx;
            local.jitterY = jy;
            local.frameTimeMs = 16.667f;
            local.reset = (n == 0u) ? 1u : 0u;
            local.stride = 1u;

            auto& ringSlot = shared->ring[n % kRingSize];
            ringSlot = local;
            std::atomic_ref<uint64_t>(ringSlot.sequence).store(static_cast<uint64_t>(n) + 1ull,
                                                               std::memory_order_release);

            VkCommandBuffer ca = cmdA[s];
            bvk.vk.ResetCommandBuffer(ca, 0);
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
            bvk.vk.BeginCommandBuffer(ca, &bi);
            cmdComputeBarrier(bvk.vk, ca,
                              VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                              VK_ACCESS_SHADER_WRITE_BIT);
            bvk.vk.CmdBindPipeline(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeSynth.pipeline);
            bvk.vk.CmdBindDescriptorSets(ca, VK_PIPELINE_BIND_POINT_COMPUTE, pipeSynth.layout, 0, 1, &dset, 0, nullptr);
            PushSynthScene pcs{local.frameIndex, renderW, renderH, jx, jy, 2.5f, 0.75f};
            bvk.vk.CmdPushConstants(ca, pipeSynth.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcs), &pcs);
            bvk.vk.CmdDispatch(ca, gx, gy, 1);
            cmdComputeBarrier(bvk.vk, ca,
                              VK_ACCESS_SHADER_WRITE_BIT,
                              VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            bvk.vk.EndCommandBuffer(ca);

            const uint64_t waitBeforeA = 2ull * n;
            const uint64_t sigAfterA   = 2ull * n + 1ull;
            VkTimelineSemaphoreSubmitInfo tssiA{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO, nullptr,
                                                (n > 0) ? 1u : 0u, (n > 0) ? &waitBeforeA : nullptr,
                                                1u, &sigAfterA};
            VkPipelineStageFlags stageAll = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            VkSubmitInfo siA{VK_STRUCTURE_TYPE_SUBMIT_INFO, &tssiA,
                             (n > 0) ? 1u : 0u, (n > 0) ? &timeline : nullptr,
                             (n > 0) ? &stageAll : nullptr, 1, &ca, 1, &timeline};
            bvk.vk.QueueSubmit(bvk.queue, 1, &siA, fences[s]);
        }

        const uint64_t finalVal = 2ull * kStep5Total;
        VkSemaphoreWaitInfo swi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, nullptr, 0, 1, &timeline, &finalVal};
        bvk.vk.WaitSemaphores(bvk.dev, &swi, 10000000000ull);
        WaitForSingleObject(pi.hProcess, 10000);

        // Read back 64x64 center patch of shared outColor (2560x1440 RGBA16F) to prove valid output pixels
        constexpr uint32_t kPatch = 64;
        constexpr VkDeviceSize kPatchBytes = kPatch * kPatch * 4 * sizeof(uint16_t);
        VkBuffer rbBuf = VK_NULL_HANDLE;
        VkDeviceMemory rbMem = VK_NULL_HANDLE;
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, kPatchBytes,
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
        bvk.vk.CreateBuffer(bvk.dev, &bci, nullptr, &rbBuf);
        VkMemoryRequirements bmr{};
        bvk.vk.GetBufferMemoryRequirements(bvk.dev, rbBuf, &bmr);
        uint32_t hostIdx = bvk.findMemType(
            bmr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkMemoryAllocateInfo bmai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, bmr.size, hostIdx};
        bvk.vk.AllocateMemory(bvk.dev, &bmai, nullptr, &rbMem);
        bvk.vk.BindBufferMemory(bvk.dev, rbBuf, rbMem, 0);

        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        bvk.vk.BeginCommandBuffer(readCmd, &bi);
        VkBufferImageCopy bic{};
        bic.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bic.imageOffset = {static_cast<int32_t>(upscaleW / 2 - kPatch / 2),
                           static_cast<int32_t>(upscaleH / 2 - kPatch / 2), 0};
        bic.imageExtent = {kPatch, kPatch, 1};
        bvk.vk.CmdCopyImageToBuffer(readCmd, imgs[4].image, VK_IMAGE_LAYOUT_GENERAL, rbBuf, 1, &bic);
        bvk.vk.EndCommandBuffer(readCmd);
        VkSubmitInfo rsi{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &readCmd, 0, nullptr};
        bvk.vk.QueueSubmit(bvk.queue, 1, &rsi, VK_NULL_HANDLE);
        bvk.vk.QueueWaitIdle(bvk.queue);

        uint16_t* px = nullptr;
        bvk.vk.MapMemory(bvk.dev, rbMem, 0, kPatchBytes, 0, reinterpret_cast<void**>(&px));
        uint32_t nanInf = 0, nonZero = 0;
        double sumLum = 0.0;
        for (uint32_t i = 0; i < kPatch * kPatch; ++i) {
            float r = fp16ToFloat(px[i * 4 + 0]);
            float g = fp16ToFloat(px[i * 4 + 1]);
            float b = fp16ToFloat(px[i * 4 + 2]);
            if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
                ++nanInf;
            } else {
                float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                if (lum > 0.001f) ++nonZero;
                sumLum += lum;
            }
        }
        const double meanLum = sumLum / static_cast<double>(kPatch * kPatch);
        bvk.vk.UnmapMemory(bvk.dev, rbMem);
        bvk.vk.DestroyBuffer(bvk.dev, rbBuf, nullptr);
        bvk.vk.FreeMemory(bvk.dev, rbMem, nullptr);

        const double tickToUs = static_cast<double>(shared->helperTimestampPeriodNs) / 1000.0;
        std::vector<double> gpuUs;
        gpuUs.reserve(kStep5Measure);
        for (uint32_t n = kStep5Warmup; n < kStep5Total; ++n) {
            const uint64_t t0 = s5->helperUpscaleTs[2 * n + 0];
            const uint64_t t1 = s5->helperUpscaleTs[2 * n + 1];
            gpuUs.push_back(static_cast<double>(t1 - t0) * tickToUs);
        }
        const PctStats st = calcStats(gpuUs);

        if (printHeaderInfo) {
            LOGF("  Offered versions : %s\n", s5->versionInfo);
            LOGF("  Resolution query : %s\n", s5->extraReport);
        }
        LOGF("  %-34s | provider: %-26s | GPU us (med/99%%/worst): %6.1f / %6.1f / %6.1f | API mem: %6.1f MiB (alias %5.1f MiB) | VRAM delta: %+6.1f MiB | validPx=%u/%u meanLum=%.3f\n",
             caseLabel, s5->activeProvider,
             st.p50, st.p99, st.maxVal,
             static_cast<double>(s5->apiMemoryBytes) / 1048576.0,
             static_cast<double>(s5->apiAliasableBytes) / 1048576.0,
             static_cast<double>(s5->vramDeltaBytes) / 1048576.0,
             nonZero, kPatch * kPatch, meanLum);

        ok = (shared->helperFailed == 0 && shared->helperFramesDone == kStep5Total &&
              nanInf == 0 && nonZero == kPatch * kPatch);
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    bvk.vk.DeviceWaitIdle(bvk.dev);
    for (uint32_t i = 0; i < kHostSlots; ++i) bvk.vk.DestroyFence(bvk.dev, fences[i], nullptr);
    bvk.vk.DestroyCommandPool(bvk.dev, cpool, nullptr);
    bvk.vk.DestroyDescriptorPool(bvk.dev, dpool, nullptr);
    bvk.destroyComputePipe(pipeSynth);
    bvk.vk.DestroySemaphore(bvk.dev, timeline, nullptr);
    for (uint32_t i = 0; i < kNumImages; ++i) bvk.destroyImage(imgs[i]);
    bvk.shutdown();

    UnmapViewOfFile(s5);
    CloseHandle(hStart);
    CloseHandle(hMap);
    if (hJob) CloseHandle(hJob);
    return ok;
}

int runStep5Host(const wchar_t* selfPath) {
    LOGF("=== STEP 5 REAL UPSCALERS OVER x86->x64 BRIDGE ===\n");
    bool ok = true;

    LOGF("\n[1] AMD FSR 4 (amd_fidelityfx_loader_vk.dll + amd_fidelityfx_upscaler_vk.dll)\n");
    ok = runStep5MethodCase(selfPath, Step5Method::Fsr4, 0, 2560, 1440, 2560, 1440,
                            "FSR 4 Native AA (2560x1440->1440p)", true) && ok;
    ok = runStep5MethodCase(selfPath, Step5Method::Fsr4, 1, 1707, 960, 2560, 1440,
                            "FSR 4 Quality (1707x960->1440p)", false) && ok;

    LOGF("\n[2] Intel XeSS Vulkan (libxess.dll on Radeon RX 7900 XTX)\n");
    ok = runStep5MethodCase(selfPath, Step5Method::XeSS, 0, 2560, 1440, 2560, 1440,
                            "XeSS Native AA (2560x1440->1440p)", true) && ok;
    ok = runStep5MethodCase(selfPath, Step5Method::XeSS, 1, 1707, 960, 2560, 1440,
                            "XeSS UltraQuality (1707x960->1440p)", false) && ok;
    ok = runStep5MethodCase(selfPath, Step5Method::XeSS, 2, 1506, 848, 2560, 1440,
                            "XeSS Quality 1.7x (1506x848->1440p)", false) && ok;

    LOGF("\n[3] Cross-GPU Arc A310 Share Check & NVIDIA DLSS Support Query\n");
    ok = runStep5MethodCase(selfPath, Step5Method::ProbeArcAndDlss, 0, 2560, 1440, 2560, 1440,
                            "Arc + DLSS Probe", false) && ok;

    LOGF("\nStep 5 overall: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    startWatchdog(55000);

    bool isHelper = false;
    int step = 1;
    uint32_t frames = 10000;
    uint64_t shmHandle = 0;
    uint64_t readyHandle = 0;

    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--helper") == 0) {
            isHelper = true;
        } else if (std::wcscmp(argv[i], L"--step") == 0 && i + 1 < argc) {
            step = _wtoi(argv[++i]);
        } else if (std::wcscmp(argv[i], L"--frames") == 0 && i + 1 < argc) {
            frames = static_cast<uint32_t>(_wtoi(argv[++i]));
        } else if (std::wcscmp(argv[i], L"--shm") == 0 && i + 1 < argc) {
            shmHandle = std::wcstoull(argv[++i], nullptr, 0);
        } else if (std::wcscmp(argv[i], L"--ready") == 0 && i + 1 < argc) {
            readyHandle = std::wcstoull(argv[++i], nullptr, 0);
        }
    }

    if (!isHelper) {
        wchar_t logPath[MAX_PATH]{};
        std::swprintf(logPath, MAX_PATH, L"build\\upscale\\step%d.log", step);
        g_logFile = _wfopen(logPath, L"w");
    }

    int rc = 1;
    if (step == 1) {
        if (isHelper) {
            if constexpr (sizeof(void*) != 8) rc = 10;
            else rc = runStep1Helper(shmHandle, readyHandle);
        } else {
            if constexpr (sizeof(void*) != 4) rc = 11;
            else {
                wchar_t selfPath[MAX_PATH]{};
                GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
                rc = runStep1Host(selfPath);
            }
        }
    } else if (step == 2) {
        if (isHelper) {
            if constexpr (sizeof(void*) != 8) rc = 10;
            else rc = runStep2Helper(shmHandle, readyHandle);
        } else {
            if constexpr (sizeof(void*) != 4) rc = 11;
            else {
                wchar_t selfPath[MAX_PATH]{};
                GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
                rc = runStep2Host(selfPath, frames);
            }
        }
    } else if (step == 3) {
        if (isHelper) {
            if constexpr (sizeof(void*) != 8) rc = 10;
            else rc = runStep3Helper(shmHandle, readyHandle);
        } else {
            if constexpr (sizeof(void*) != 4) rc = 11;
            else {
                wchar_t selfPath[MAX_PATH]{};
                GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
                rc = runStep3Host(selfPath);
            }
        }
    } else if (step == 4) {
        if (isHelper) {
            if constexpr (sizeof(void*) != 8) rc = 10;
            else rc = runStep4Helper(shmHandle, readyHandle);
        } else {
            if constexpr (sizeof(void*) != 4) rc = 11;
            else {
                wchar_t selfPath[MAX_PATH]{};
                GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
                rc = runStep4Host(selfPath);
            }
        }
    } else if (step == 44) {
        if constexpr (sizeof(void*) != 4) rc = 11;
        else {
            wchar_t selfPath[MAX_PATH]{};
            GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
            rc = runStep4Case(selfPath, Step4Mode::HostExitChild, "HostExitChild") ? 0 : 1;
        }
    } else if (step == 5) {
        if (isHelper) {
            if constexpr (sizeof(void*) != 8) rc = 10;
            else {
                #if defined(_WIN64)
                rc = runStep5Helper(shmHandle, readyHandle);
                #endif
            }
        } else {
            if constexpr (sizeof(void*) != 4) rc = 11;
            else {
                wchar_t selfPath[MAX_PATH]{};
                GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
                rc = runStep5Host(selfPath);
            }
        }
    } else {
        ERRF("unknown --step %d\n", step);
    }

    if (g_logFile) std::fclose(g_logFile);
    return rc;
}
