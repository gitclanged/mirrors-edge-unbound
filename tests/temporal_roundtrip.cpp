// Standalone Windows benchmark. Build with cl /O2 /EHsc /std:c++20 /I<path-to-Vulkan-Headers/include>
// in x86 and x64 shells respectively, then run bridge32.exe bridge64.exe.
// One dedicated FP16 image, no copies, shading or vendor DLLs. Host waits here
// deliberately bound both halves of the experiment. Never run from the game.
#define WIN32_LEAN_AND_MEAN
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <vector>

namespace {
constexpr auto memoryType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr auto semaphoreType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr int warm = 32, samples = 512;
constexpr uint64_t timeout = 5000000000ull;

void require(bool ok, int line, int result = 0) {
    if (!ok) {
        fprintf(stderr,"bridge%u failed at line %d, result %d, Win32 %lu\n",
                unsigned(8*sizeof(void*)),line,result,GetLastError());
        exit(1);
    }
}
#define CHECK(x) require(!!(x),__LINE__)
#define VK(x) do { VkResult status = (x); require(status==VK_SUCCESS,__LINE__,status); } while (0)

PROCESS_INFORMATION start(const char* program, HANDLE memory, HANDLE semaphore, uint64_t luid, unsigned type) {
    // Restrict inheritance to the two opaque NT handles.
    HANDLE handles[] = {memory,semaphore};
    for (HANDLE h : handles) CHECK(SetHandleInformation(h,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT));
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
    std::vector<char> storage(bytes);
    STARTUPINFOEXA info{};
    info.StartupInfo.cb = sizeof(info);
    info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    CHECK(InitializeProcThreadAttributeList(info.lpAttributeList,1,0,&bytes));
    CHECK(UpdateProcThreadAttribute(info.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                    handles,sizeof(handles),nullptr,nullptr));
    PROCESS_INFORMATION p{};
    char args[2048];
    CHECK(sprintf_s(args,"\"%s\" %p %p %llX %u",program,memory,semaphore,luid,type)>0);
    CHECK(CreateProcessA(program,args,nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT,
                         nullptr,nullptr,&info.StartupInfo,&p));
    DeleteProcThreadAttributeList(info.lpAttributeList);
    CloseHandle(p.hThread);
    return p;
}
} // namespace

int main(int argc, char** argv) {
    setvbuf(stdout,nullptr,_IONBF,0);
    constexpr bool child = sizeof(void*)==8;
    CHECK(argc==(child ? 5 : 2));
    HMODULE loader = LoadLibraryExW(L"vulkan-1.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(loader);
    auto instanceProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader,"vkGetInstanceProcAddr"));
    CHECK(instanceProc);
    VkInstance inst{};
#define INSTANCE(name) auto name = reinterpret_cast<PFN_##name>(instanceProc(inst,#name)); CHECK(name)
    INSTANCE(vkCreateInstance);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ic.pApplicationInfo = &app;
    VK(vkCreateInstance(&ic,nullptr,&inst));
    INSTANCE(vkEnumeratePhysicalDevices);
    INSTANCE(vkGetPhysicalDeviceProperties2);
    INSTANCE(vkGetPhysicalDeviceQueueFamilyProperties);
    INSTANCE(vkGetPhysicalDeviceMemoryProperties);
    INSTANCE(vkCreateDevice);
    INSTANCE(vkGetDeviceProcAddr);
    INSTANCE(vkDestroyInstance);
    uint32_t count = 0;
    VK(vkEnumeratePhysicalDevices(inst,&count,nullptr));
    std::vector<VkPhysicalDevice> devices(count);
    VK(vkEnumeratePhysicalDevices(inst,&count,devices.data()));
    VkPhysicalDevice gpu{};
    uint64_t luid = 0;
    for (auto item : devices) {
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&id};
        vkGetPhysicalDeviceProperties2(item,&p);
        if (!id.deviceLUIDValid || p.properties.apiVersion<VK_API_VERSION_1_2) continue;
        memcpy(&luid,id.deviceLUID,sizeof(luid));
        if (child ? luid==strtoull(argv[3],nullptr,16) : p.properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            gpu = item;
            if (!child) printf("%s, adapter %llX\n",p.properties.deviceName,luid);
            break;
        }
    }
    CHECK(gpu);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,families.data());
    uint32_t family = 0;
    while (family<count && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT)) ++family;
    CHECK(family<count);
    float priority = .5f;
    VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qc.queueFamilyIndex = family;
    qc.queueCount = 1;
    qc.pQueuePriorities = &priority;
    const char* extensions[] = {"VK_KHR_external_memory_win32","VK_KHR_external_semaphore_win32"};
    VkPhysicalDeviceTimelineSemaphoreFeatures timeline{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    timeline.timelineSemaphore = VK_TRUE;
    VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&timeline};
    dc.queueCreateInfoCount = 1;
    dc.pQueueCreateInfos = &qc;
    dc.enabledExtensionCount = 2;
    dc.ppEnabledExtensionNames = extensions;
    VkDevice device{};
    VK(vkCreateDevice(gpu,&dc,nullptr,&device));
#define DEVICE(name) auto name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device,#name)); CHECK(name)
    DEVICE(vkGetDeviceQueue); DEVICE(vkCreateImage); DEVICE(vkGetImageMemoryRequirements);
    DEVICE(vkAllocateMemory); DEVICE(vkBindImageMemory); DEVICE(vkCreateSemaphore);
    DEVICE(vkGetMemoryWin32HandleKHR); DEVICE(vkGetSemaphoreWin32HandleKHR);
    DEVICE(vkImportSemaphoreWin32HandleKHR); DEVICE(vkGetSemaphoreCounterValue);
    DEVICE(vkCreateCommandPool); DEVICE(vkAllocateCommandBuffers); DEVICE(vkBeginCommandBuffer);
    DEVICE(vkCmdPipelineBarrier); DEVICE(vkEndCommandBuffer); DEVICE(vkQueueSubmit);
    DEVICE(vkCreateFence); DEVICE(vkGetFenceStatus); DEVICE(vkResetFences); DEVICE(vkDeviceWaitIdle);
    DEVICE(vkDestroyCommandPool); DEVICE(vkDestroyImage); DEVICE(vkFreeMemory);
    DEVICE(vkDestroySemaphore); DEVICE(vkDestroyFence); DEVICE(vkDestroyDevice);
    VkQueue queue{};
    vkGetDeviceQueue(device,family,0,&queue);

    VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,nullptr,memoryType};
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&ext};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    imageInfo.extent = {2560,1440,1};
    imageInfo.mipLevels = imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    VkImage image{};
    VK(vkCreateImage(device,&imageInfo,nullptr,&image));
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device,image,&req);
    VkPhysicalDeviceMemoryProperties props{};
    vkGetPhysicalDeviceMemoryProperties(gpu,&props);
    uint32_t type = child ? unsigned(atoi(argv[4])) : 0;
    while (type<props.memoryTypeCount && (!(req.memoryTypeBits&(1u<<type)) ||
           !(props.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) ++type;
    CHECK(type<props.memoryTypeCount && (!child || type==unsigned(atoi(argv[4]))));
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,nullptr,image};
    VkExportMemoryAllocateInfo send{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,&dedicated,memoryType};
    VkImportMemoryWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,&dedicated,memoryType};
    if (child) get.handle = reinterpret_cast<HANDLE>(strtoull(argv[1],nullptr,16));
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,child ? (void*)&get : (void*)&send,req.size,type};
    VkDeviceMemory memory{};
    VK(vkAllocateMemory(device,&alloc,nullptr,&memory));
    VK(vkBindImageMemory(device,image,memory,0));
    VkExportSemaphoreCreateInfo semExt{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,nullptr,semaphoreType};
    VkSemaphoreTypeCreateInfo semType{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,child ? nullptr : &semExt,
                                      VK_SEMAPHORE_TYPE_TIMELINE,0};
    VkSemaphoreCreateInfo sc{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&semType};
    VkSemaphore sem{};
    VK(vkCreateSemaphore(device,&sc,nullptr,&sem));
    PROCESS_INFORMATION helper{};
    if (child) {
        VkImportSemaphoreWin32HandleInfoKHR handle{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
        handle.semaphore = sem;
        handle.handleType = semaphoreType;
        handle.handle = reinterpret_cast<HANDLE>(strtoull(argv[2],nullptr,16));
        VK(vkImportSemaphoreWin32HandleKHR(device,&handle));
        CloseHandle(get.handle);
        CloseHandle(handle.handle);
    } else {
        HANDLE a{},b{};
        VkMemoryGetWin32HandleInfoKHR m{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,nullptr,memory,memoryType};
        VkSemaphoreGetWin32HandleInfoKHR s{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR,nullptr,sem,semaphoreType};
        VK(vkGetMemoryWin32HandleKHR(device,&m,&a));
        VK(vkGetSemaphoreWin32HandleKHR(device,&s,&b));
        helper = start(argv[1],a,b,luid,type);
        puts("Started x64 helper with image and semaphore handles");
        CloseHandle(a);
        CloseHandle(b);
    }

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,nullptr,0,family};
    VkCommandPool pool{};
    VK(vkCreateCommandPool(device,&poolInfo,nullptr,&pool));
    VkCommandBuffer cmds[3]{};
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,3};
    VK(vkAllocateCommandBuffers(device,&ca,cmds));
    for (int i=0; i<(child ? 1 : 3); ++i) {
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK(vkBeginCommandBuffer(cmds[i],&begin));
        auto barrier = [&](uint32_t src, uint32_t dst, bool initial=false) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.oldLayout = initial ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = src;
            b.dstQueueFamilyIndex = dst;
            b.image = image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdPipelineBarrier(cmds[i],VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0,0,nullptr,0,nullptr,1,&b);
        };
        if constexpr (child) {
            barrier(VK_QUEUE_FAMILY_EXTERNAL,family);
            barrier(family,VK_QUEUE_FAMILY_EXTERNAL);
        } else {
            if (i==0) barrier(family,family,true);
            if (i==1) barrier(family,VK_QUEUE_FAMILY_EXTERNAL);
            if (i==2) barrier(VK_QUEUE_FAMILY_EXTERNAL,family);
        }
        VK(vkEndCommandBuffer(cmds[i]));
    }
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence{};
    VK(vkCreateFence(device,&fc,nullptr,&fence));
    using clock = std::chrono::steady_clock;
    auto poll = [](auto ready) {
        auto limit = clock::now()+std::chrono::nanoseconds(timeout);
        while (!ready()) {
            CHECK(clock::now()<limit);
            YieldProcessor();
        }
    };
    auto submit = [&](int i, uint64_t wait, uint64_t signal) {
        // No queue ever waits on a value the other process might fail to signal.
        if (wait) {
            poll([&] {
                uint64_t value;
                VK(vkGetSemaphoreCounterValue(device,sem,&value));
                return value>=wait;
            });
        }
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkTimelineSemaphoreSubmitInfo time{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        time.waitSemaphoreValueCount = wait ? 1 : 0;
        time.pWaitSemaphoreValues = &wait;
        time.signalSemaphoreValueCount = signal ? 1 : 0;
        time.pSignalSemaphoreValues = &signal;
        VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO,&time};
        s.commandBufferCount = 1;
        s.pCommandBuffers = &cmds[i];
        s.waitSemaphoreCount = time.waitSemaphoreValueCount;
        s.pWaitSemaphores = &sem;
        s.pWaitDstStageMask = &stage;
        s.signalSemaphoreCount = time.signalSemaphoreValueCount;
        s.pSignalSemaphores = &sem;
        VK(vkQueueSubmit(queue,1,&s,signal ? VK_NULL_HANDLE : fence));
        if (!signal) {
            poll([&] {
                auto result = vkGetFenceStatus(device,fence);
                if (result==VK_NOT_READY) return false;
                VK(result);
                return true;
            });
            VK(vkResetFences(device,1,&fence));
        }
    };
    if (!child) submit(0,0,0);
    if (!child) puts("Image in GENERAL");
    std::vector<double> us;
    for (int n=0; n<warm+samples; ++n) {
        uint64_t ticket = 2*n+1;
        if (child) submit(0,ticket,ticket+1);
        else {
            auto before = clock::now();
            submit(1,0,ticket);
            submit(2,ticket+1,0);
            auto elapsed = std::chrono::duration<double,std::micro>(clock::now()-before);
            if (n==0 || n==warm-1) printf("Warm-up %d took %.2f us\n",n+1,elapsed.count());
            if (n>=warm) us.push_back(elapsed.count());
        }
    }
    VK(vkDeviceWaitIdle(device));
    if (!child) {
        CHECK(WaitForSingleObject(helper.hProcess,5000)==WAIT_OBJECT_0);
        DWORD result;
        CHECK(GetExitCodeProcess(helper.hProcess,&result) && result==0);
        CloseHandle(helper.hProcess);
        std::sort(us.begin(),us.end());
        printf("%d trips, %llu bytes, wall us mean %.2f median %.2f p95 %.2f p99 %.2f max %.2f\n",
               samples,req.size,std::accumulate(us.begin(),us.end(),0.)/samples,
               us[samples/2],us[95*samples/100],us[99*samples/100],us.back());
    }
    vkDestroyFence(device,fence,nullptr);
    vkDestroyCommandPool(device,pool,nullptr);
    vkDestroySemaphore(device,sem,nullptr);
    vkDestroyImage(device,image,nullptr);
    vkFreeMemory(device,memory,nullptr);
    vkDestroyDevice(device,nullptr);
    vkDestroyInstance(inst,nullptr);
    FreeLibrary(loader);
}
