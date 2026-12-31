// Tries app/src/main/cpp/missing_parts.h on a PC, see "native.py test missing". This becomes a winevulkan.dll beside DXVK, which
// looks for that name first. It passes everything on to the PC's own driver, but hides what a phone's driver may lack, so that
// DXVK gets it from missing_parts.h. PLAYCREST_HIDE names more extensions to hide. At the end it says how often each part was
// needed, and it stops the program when something gets through that such a driver would not understand. PLAYCREST_REFUSE makes it
// refuse a device for no reason that it tells, as a phone's driver did: "49.1 1000286000" are a switch and a whole structure, and
// the name of an extension is that. With PLAYCREST_ONE_KIND all of the PC's memory looks like the chip's own, as on a phone.
// With PLAYCREST_SHADOW it shows a program its later memory (engine/later.h) as empty places that fill up 1 MB at a time when they
// are touched. The chip does not see what is written there, so that is only to find out what gets touched. Of heaps that only the chip
// uses it writes down which pieces were announced, and says when something was put where nothing had been.
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <stdio.h>
#include <string>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "missing_parts.h"

namespace {

PFN_vkGetInstanceProcAddr find;
PFN_vkGetDeviceProcAddr findInDevice;
PFN_vkCreateInstance createReal;
PFN_vkEnumerateDeviceExtensionProperties extensions;
PFN_vkCreateDevice createRealDevice;
PFN_vkGetPhysicalDeviceMemoryProperties2 memoryReal;

void VKAPI_CALL memoryOfOneKind(VkPhysicalDevice device, VkPhysicalDeviceMemoryProperties2* out) {
    memoryReal(device, out);
    for (uint32_t i = 0; i < out->memoryProperties.memoryHeapCount; i++) out->memoryProperties.memoryHeaps[i].flags |= VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
}

void refuse(const char* what) {
    fprintf(stderr, "missing: %s reached the driver\nresult=failed\n", what);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 3);
}

void understood(const void* chain) {
    for (auto* at = static_cast<const VkBaseInStructure*>(chain); at; at = at->pNext) {
        switch (static_cast<int>(at->sType)) {
            case VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR: return refuse("pipeline flags of 64 bits");
            case VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR: return refuse("buffer flags of 64 bits");
            case VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO: return refuse("shader code without a module");
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR: return refuse("maintenance5");
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR: return refuse("maintenance6");
        }
    }
}

// ---- The driver's functions as missing_parts.h calls them, with a count for each

enum Which {
#define F(name) N_##name,
    LENT_FUNCTIONS(F)
#undef F
    ALL
};
const char* const kNames[] = {
#define F(name) #name,
    LENT_FUNCTIONS(F)
#undef F
};
std::atomic<int> used[ALL];

template <int N, typename Function> struct Counted;
template <int N, typename Result, typename... Arguments>
struct Counted<N, Result(VKAPI_PTR*)(Arguments...)> {
    static inline Result(VKAPI_PTR* real)(Arguments...);
    static Result VKAPI_CALL call(Arguments... arguments) {
        used[N]++;
        (check(arguments), ...);
        return real(arguments...);
    }
    template <typename Argument> static void check(const Argument&) {}
    static void check(const VkGraphicsPipelineCreateInfo* const& info) {
        understood(info->pNext);
        for (uint32_t i = 0; i < info->stageCount; i++) understood(info->pStages[i].pNext);
    }
    static void check(const VkComputePipelineCreateInfo* const& info) { understood(info->pNext), understood(info->stage.pNext); }
    static void check(const VkBufferViewCreateInfo* const& info) { understood(info->pNext); }
    static void check(const VkRenderingInfo* const& info) {
        for (uint32_t i = 0; i < info->colorAttachmentCount; i++) if (info->pColorAttachments[i].loadOp == VK_ATTACHMENT_LOAD_OP_NONE_EXT) refuse("LOAD_OP_NONE");
        for (auto* one : {info->pDepthAttachment, info->pStencilAttachment}) if (one && one->loadOp == VK_ATTACHMENT_LOAD_OP_NONE_EXT) refuse("LOAD_OP_NONE");
    }
};

struct Report {
    ~Report() {
        fprintf(stderr, "missing parts:");
        for (int i = 0; i < ALL; i++) fprintf(stderr, " %s %d", kNames[i], used[i].load());
        fprintf(stderr, "\n");
        fflush(stderr);
    }
} report;

// ---- What DXVK calls

VkResult VKAPI_CALL createInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* allocator, VkInstance* out) {
    const VkResult result = createReal(info, allocator, out);
    if (result != VK_SUCCESS) return result;
    auto get = [&](const char* name) { return find(*out, name); };
    lent::driver.features = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(get("vkGetPhysicalDeviceFeatures2"));
    lent::driver.properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(get("vkGetPhysicalDeviceProperties2"));
    lent::driver.formats = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties2>(get("vkGetPhysicalDeviceFormatProperties2"));
    lent::driver.families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(get("vkGetPhysicalDeviceQueueFamilyProperties"));
    lent::driver.families2 = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties2>(get("vkGetPhysicalDeviceQueueFamilyProperties2"));
    extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(get("vkEnumerateDeviceExtensionProperties"));
    createRealDevice = reinterpret_cast<PFN_vkCreateDevice>(get("vkCreateDevice"));
    findInDevice = reinterpret_cast<PFN_vkGetDeviceProcAddr>(get("vkGetDeviceProcAddr"));
    return result;
}

std::vector<VkExtensionProperties> offered(VkPhysicalDevice device) {
    uint32_t count = 0;
    extensions(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> all(count);
    extensions(device, nullptr, &count, all.data());
    const char* more = getenv("PLAYCREST_HIDE");
    const std::string hidden = std::string(",VK_KHR_load_store_op_none,VK_KHR_maintenance5,VK_KHR_maintenance6,VK_KHR_maintenance7,VK_KHR_maintenance8,"
                                           "VK_KHR_maintenance9,VK_KHR_maintenance10,VK_KHR_maintenance11,VK_EXT_descriptor_heap,") + (more ? more : "") + ",";  // later ones build on these
    all.erase(std::remove_if(all.begin(), all.end(), [&](auto& e) { return hidden.find(std::string(",") + e.extensionName + ",") != std::string::npos; }), all.end());
    return all;
}

VkResult VKAPI_CALL enumerate(VkPhysicalDevice device, const char* layer, uint32_t* count, VkExtensionProperties* out) {
    if (layer) return extensions(device, layer, count, out);
    auto all = offered(device);
    lent::offer(all);
    if (out) std::copy_n(all.begin(), std::min<size_t>(*count, all.size()), out);
    *count = static_cast<uint32_t>(all.size());
    return VK_SUCCESS;
}

VkResult makeDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo& info, const VkAllocationCallbacks* allocator, VkDevice* out) {
    const char* refuses = getenv("PLAYCREST_REFUSE");
    const std::string all = std::string(" ") + (refuses ? refuses : "") + " ";
    for (uint32_t i = 0; i < info.enabledExtensionCount; i++) {
        if (all.find(std::string(" ") + info.ppEnabledExtensionNames[i] + " ") != std::string::npos) return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    for (uint32_t i = 0; i < info.queueCreateInfoCount; i++) if (info.pQueueCreateInfos[i].queueFamilyIndex) refuse("a second kind of queue");
    for (auto* at = static_cast<const VkBaseInStructure*>(info.pNext); at; at = at->pNext) {
        const std::string type = " " + std::to_string(at->sType);
        if (all.find(type + " ") != std::string::npos) return VK_ERROR_FEATURE_NOT_PRESENT;
        for (size_t i = 0; i < lent::switchesOf(at->sType); i++) {
            if (all.find(type + "." + std::to_string(i) + " ") != std::string::npos && reinterpret_cast<const VkBool32*>(at + 1)[i]) return VK_ERROR_FEATURE_NOT_PRESENT;
        }
    }
    return createRealDevice(physical, &info, allocator, out);
}

VkResult VKAPI_CALL createDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info, const VkAllocationCallbacks* allocator, VkDevice* out) {
    std::vector<const char*> names(info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
    VkDeviceCreateInfo changed = *info;
    lent::Cut cut;
    lent::request(changed, names, cut);
    understood(changed.pNext);
    changed.enabledExtensionCount = static_cast<uint32_t>(names.size());
    changed.ppEnabledExtensionNames = names.data();
    VkResult result = makeDevice(physical, changed, allocator, out);
    if (result == VK_ERROR_FEATURE_NOT_PRESENT) {
        std::string refused;
        auto end = [&](VkDevice made) { reinterpret_cast<PFN_vkDestroyDevice>(findInDevice(made, "vkDestroyDevice"))(made, allocator); };
        result = lent::makeWithLess(changed, [&](auto& less, VkDevice* made) { return makeDevice(physical, less, allocator, made); }, end, out, refused);
        fprintf(stderr, "missing: the driver refused:%s\n", refused.c_str());
    }
    fprintf(stderr, "missing: device made with %zu extensions, result %d, load none %d, maintenance5 %d, maintenance6 %d\n", names.size(), result,
           lent::missing.noneAtAll, lent::missing.five, lent::missing.six);
#define F(name)                                                                                                       \
    Counted<N_##name, PFN_##name>::real = reinterpret_cast<PFN_##name>(findInDevice(*out, #name));                    \
    lent::driver.name = Counted<N_##name, PFN_##name>::call;
    if (result == VK_SUCCESS) { LENT_FUNCTIONS(F) }
#undef F
    return result;
}

constexpr VkMemoryAllocateFlags kLater = 0x40000000;
constexpr size_t kPiece = 1 << 20;
struct Shadow {
    VkDeviceMemory memory;
    size_t size;
    char* start;
    std::set<size_t> announced;
};
std::vector<Shadow> shadows;
std::mutex shadowsLock;
PFN_vkAllocateMemory allocateReal;
PFN_vkMapMemory mapReal;
PFN_vkFlushMappedMemoryRanges announceReal;
PFN_vkFreeMemory freeReal;
PFN_vkBindImageMemory2 bindReal;
PFN_vkGetImageMemoryRequirements needsReal;
PFN_vkQueueBindSparse tilesReal;
PFN_vkBindBufferMemory2 bindBuffersReal;
PFN_vkCmdCopyBuffer2 copyReal;
PFN_vkCmdCopyImageToBuffer2 rowsReal;
PFN_vkCmdCopyQueryPoolResults timesReal;
std::map<VkBuffer, std::pair<VkDeviceMemory, VkDeviceSize>> buffers;

LONG CALLBACK touched(EXCEPTION_POINTERS* what) {
    if (what->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    char* at = reinterpret_cast<char*>(what->ExceptionRecord->ExceptionInformation[1]);
    std::lock_guard<std::mutex> lock(shadowsLock);
    for (auto& one : shadows) {
        if (!one.start || at < one.start || at >= one.start + one.size) continue;
        const size_t piece = static_cast<size_t>(at - one.start) / kPiece * kPiece;
        if (VirtualAlloc(one.start + piece, std::min(kPiece, one.size - piece), MEM_COMMIT, PAGE_READWRITE)) return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

VkResult VKAPI_CALL allocateLater(VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* allocator, VkDeviceMemory* out) {
    bool later = false;
    for (auto* at = static_cast<const VkBaseInStructure*>(info->pNext); at; at = at->pNext) {
        if (at->sType != VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO) continue;
        auto* flags = const_cast<VkMemoryAllocateFlagsInfo*>(reinterpret_cast<const VkMemoryAllocateFlagsInfo*>(at));
        later |= flags->flags & kLater;
        flags->flags &= ~kLater;  // no other driver knows it
    }
    const VkResult result = allocateReal(device, info, allocator, out);
    std::lock_guard<std::mutex> lock(shadowsLock);
    if (result == VK_SUCCESS && later && info->allocationSize >= 4 << 20) shadows.push_back({*out, static_cast<size_t>(info->allocationSize), nullptr, {}});
    return result;
}

VkResult VKAPI_CALL mapLater(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void** out) {
    std::lock_guard<std::mutex> lock(shadowsLock);
    for (auto one = shadows.rbegin(); one != shadows.rend(); ++one) {
        if (one->memory != memory) continue;
        if (!one->start) one->start = static_cast<char*>(VirtualAlloc(nullptr, one->size, MEM_RESERVE, PAGE_READWRITE));
        *out = one->start + offset;
        return one->start ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
    }
    return mapReal(device, memory, offset, size, flags, out);
}

// With the lock.
Shadow* shadowOf(VkDeviceMemory memory) {
    for (auto one = shadows.rbegin(); one != shadows.rend(); ++one) if (one->memory == memory) return &*one;
    return nullptr;
}

VkResult VKAPI_CALL announce(VkDevice device, uint32_t count, const VkMappedMemoryRange* ranges) {
    std::lock_guard<std::mutex> lock(shadowsLock);
    for (uint32_t i = 0; i < count; i++) {
        Shadow* one = shadowOf(ranges[i].memory);
        if (!one) {
            const VkResult result = announceReal(device, 1, ranges + i);
            if (result != VK_SUCCESS) return result;
            continue;
        }
        if (ranges[i].offset + ranges[i].size > one->size) fprintf(stderr, "shadow: announced past the end\n");
        for (VkDeviceSize piece = ranges[i].offset / kPiece; piece * kPiece < ranges[i].offset + ranges[i].size; piece++) one->announced.insert(piece);
    }
    return VK_SUCCESS;
}

void putThere(const char* what, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size) {
    std::lock_guard<std::mutex> lock(shadowsLock);
    const Shadow* one = shadowOf(memory);
    if (!one || one->start) return;
    size_t missing = 0;
    for (VkDeviceSize piece = offset / kPiece; piece * kPiece < offset + size; piece++) missing += !one->announced.count(piece);
    fprintf(stderr, "shadow: %s at %llu KB, %llu KB, %zu pieces not announced\n", what, offset >> 10, size >> 10, missing);
}

VkResult VKAPI_CALL bindImages(VkDevice device, uint32_t count, const VkBindImageMemoryInfo* infos) {
    for (uint32_t i = 0; i < count; i++) {
        VkMemoryRequirements needs{};
        needsReal(device, infos[i].image, &needs);
        putThere("a picture", infos[i].memory, infos[i].memoryOffset, needs.size);
    }
    return bindReal(device, count, infos);
}

VkResult VKAPI_CALL bindBuffers(VkDevice device, uint32_t count, const VkBindBufferMemoryInfo* infos) {
    std::lock_guard<std::mutex> lock(shadowsLock);
    for (uint32_t i = 0; i < count; i++) buffers[infos[i].buffer] = {infos[i].memory, infos[i].memoryOffset};
    return bindBuffersReal(device, count, infos);
}

// What the chip writes into a buffer has to have a place before.
void writes(const char* what, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size) {
    std::pair<VkDeviceMemory, VkDeviceSize> where{};
    {
        std::lock_guard<std::mutex> lock(shadowsLock);
        where = buffers[buffer];
    }
    if (where.first) putThere(what, where.first, where.second + offset, size);
}

void VKAPI_CALL copyBuffer(VkCommandBuffer list, const VkCopyBufferInfo2* info) {
    for (uint32_t i = 0; i < info->regionCount; i++) writes("a copy", info->dstBuffer, info->pRegions[i].dstOffset, info->pRegions[i].size);
    copyReal(list, info);
}

void VKAPI_CALL copyRows(VkCommandBuffer list, const VkCopyImageToBufferInfo2* info) {
    // At least the first row.
    for (uint32_t i = 0; i < info->regionCount; i++) writes("rows", info->dstBuffer, info->pRegions[i].bufferOffset, info->pRegions[i].imageExtent.width);
    rowsReal(list, info);
}

void VKAPI_CALL copyTimes(VkCommandBuffer list, VkQueryPool pool, uint32_t first, uint32_t count, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize stride,
                          VkQueryResultFlags flags) {
    writes("times", buffer, offset, count * stride);
    timesReal(list, pool, first, count, buffer, offset, stride, flags);
}

VkResult VKAPI_CALL bindTiles(VkQueue queue, uint32_t count, const VkBindSparseInfo* infos, VkFence fence) {
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t j = 0; j < infos[i].bufferBindCount; j++) {
            const auto& all = infos[i].pBufferBinds[j];
            for (uint32_t k = 0; k < all.bindCount; k++) if (all.pBinds[k].memory) putThere("tiles", all.pBinds[k].memory, all.pBinds[k].memoryOffset, all.pBinds[k].size);
        }
    }
    return tilesReal(queue, count, infos, fence);
}

void VKAPI_CALL freeLater(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* allocator) {
    {
        std::lock_guard<std::mutex> lock(shadowsLock);
        for (size_t i = 0; i < shadows.size(); i++) {
            if (shadows[i].memory != memory || shadows[i].start) continue;
            fprintf(stderr, "shadow: a heap of %zu pieces, announced %zu:", shadows[i].size / kPiece, shadows[i].announced.size());
            for (size_t piece : shadows[i].announced) fprintf(stderr, " %zu", piece);
            fprintf(stderr, "\n");
            shadows.erase(shadows.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    freeReal(device, memory, allocator);
}

PFN_vkVoidFunction VKAPI_CALL inDevice(VkDevice device, const char* name) {
    if (getenv("PLAYCREST_SHADOW")) {
        static const void* handler = AddVectoredExceptionHandler(1, touched);
        if (handler && !strcmp(name, "vkAllocateMemory")) {
            allocateReal = reinterpret_cast<PFN_vkAllocateMemory>(findInDevice(device, name));
            return reinterpret_cast<PFN_vkVoidFunction>(allocateLater);
        }
        if (handler && !strcmp(name, "vkMapMemory")) {
            mapReal = reinterpret_cast<PFN_vkMapMemory>(findInDevice(device, name));
            return reinterpret_cast<PFN_vkVoidFunction>(mapLater);
        }
#define HOOK(function, real, ours)                                                    \
    if (handler && !strcmp(name, #function)) {                                        \
        real = reinterpret_cast<PFN_##function>(findInDevice(device, name));          \
        return reinterpret_cast<PFN_vkVoidFunction>(ours);                            \
    }
        needsReal = reinterpret_cast<PFN_vkGetImageMemoryRequirements>(findInDevice(device, "vkGetImageMemoryRequirements"));
        HOOK(vkFlushMappedMemoryRanges, announceReal, announce)
        HOOK(vkFreeMemory, freeReal, freeLater)
        HOOK(vkBindImageMemory2, bindReal, bindImages)
        HOOK(vkQueueBindSparse, tilesReal, bindTiles)
        HOOK(vkBindBufferMemory2, bindBuffersReal, bindBuffers)
        HOOK(vkCmdCopyBuffer2, copyReal, copyBuffer)
        HOOK(vkCmdCopyImageToBuffer2, rowsReal, copyRows)
        HOOK(vkCmdCopyQueryPoolResults, timesReal, copyTimes)
#undef HOOK
    }
    if (auto own = lent::ofDevice(name)) return own;
    return findInDevice(device, name);
}

}  // namespace

extern "C" __declspec(dllexport) PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* name) {
    if (!find) {
        find = reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(LoadLibraryA("vulkan-1.dll"), "vkGetInstanceProcAddr")));
        createReal = reinterpret_cast<PFN_vkCreateInstance>(find(nullptr, "vkCreateInstance"));
    }
    if (!strcmp(name, "vkGetInstanceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(vkGetInstanceProcAddr);
    if (!strcmp(name, "vkCreateInstance")) return reinterpret_cast<PFN_vkVoidFunction>(createInstance);
    if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return reinterpret_cast<PFN_vkVoidFunction>(enumerate);
    if (!strcmp(name, "vkCreateDevice")) return reinterpret_cast<PFN_vkVoidFunction>(createDevice);
    if (!strcmp(name, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(inDevice);
    if (!strcmp(name, "vkGetPhysicalDeviceMemoryProperties2") && getenv("PLAYCREST_ONE_KIND")) {
        memoryReal = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(find(instance, name));
        return reinterpret_cast<PFN_vkVoidFunction>(memoryOfOneKind);
    }
    if (auto own = lent::ofInstance(name)) return own;
    return find(instance, name);
}
