// The Vulkan library that Wine loads. It passes everything on to the real graphics driver, except
// showing pictures: those go to the app through a socket (see screen_protocol.h), because a
// Windows program has no Android window of its own.
//
// ANDROPC_VULKAN  the driver to use
// ANDROPC_SCREEN  the app's socket
// ANDROPC_SHADING  see lighter_shading.h
// ANDROPC_LENT  see missing_parts.h
#define VK_NO_PROTOTYPES
#include <dlfcn.h>
#include <malloc.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "lighter_shading.h"
#include "missing_parts.h"
#include "speed_limit.h"
#include "windows_side.h"

using screen::Kind;
using screen::Message;
using side::say;

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace {

// ---- The real driver

#define DRIVER_FUNCTIONS(F)                                                                                          \
    F(vkGetDeviceProcAddr) F(vkCreateDevice) F(vkDestroyDevice) F(vkEnumerateDeviceExtensionProperties)              \
    F(vkGetPhysicalDeviceProperties) F(vkGetPhysicalDeviceMemoryProperties) F(vkGetDeviceQueue)                      \
    F(vkEnumeratePhysicalDevices) F(vkGetPhysicalDeviceFeatures2) F(vkGetPhysicalDeviceProperties2)                  \
    F(vkGetPhysicalDeviceFormatProperties2)                                                                          \
    F(vkQueueSubmit) F(vkQueueSubmit2) F(vkQueueSubmit2KHR) F(vkQueueBindSparse) F(vkQueueWaitIdle)                  \
    F(vkDeviceWaitIdle) F(vkCreateImage) F(vkDestroyImage) F(vkGetImageMemoryRequirements) F(vkBindImageMemory)      \
    F(vkCreateBuffer) F(vkDestroyBuffer) F(vkGetBufferMemoryRequirements) F(vkBindBufferMemory) F(vkAllocateMemory)  \
    F(vkFreeMemory) F(vkMapMemory) F(vkGetMemoryFdPropertiesKHR) F(vkCreateFence) F(vkDestroyFence)                  \
    F(vkWaitForFences) F(vkResetFences) F(vkCreateCommandPool) F(vkDestroyCommandPool) F(vkAllocateCommandBuffers)   \
    F(vkBeginCommandBuffer) F(vkEndCommandBuffer) F(vkCmdPipelineBarrier) F(vkCmdCopyImageToBuffer)

struct {
    PFN_vkGetInstanceProcAddr find;
    PFN_vkCreateInstance createInstance;
    PFN_vkEnumerateInstanceExtensionProperties instanceExtensions;
#define F(name) PFN_##name name;
    DRIVER_FUNCTIONS(F)
#undef F
} driver;

bool loadDriver() {
    static const bool loaded = [] {
        const char* path = getenv("ANDROPC_VULKAN");
        // The phone's driver refused a device that it should be able to make. In case it reads memory that nobody has written.
        if (lent::wanted()) mallopt(M_BIONIC_ZERO_INIT, 1);
        void* library = path ? dlopen(path, RTLD_NOW | RTLD_LOCAL) : nullptr;
        if (!library) {
            say("no graphics driver: %s", path ? dlerror() : "ANDROPC_VULKAN is not set");
            return false;
        }
        auto agree = reinterpret_cast<VkResult (*)(uint32_t*)>(dlsym(library, "vk_icdNegotiateLoaderICDInterfaceVersion"));
        uint32_t version = 5;
        if (agree) agree(&version);
        void* find = dlsym(library, "vk_icdGetInstanceProcAddr");
        if (!find) find = dlsym(library, "vkGetInstanceProcAddr");
        driver.find = reinterpret_cast<PFN_vkGetInstanceProcAddr>(find);
        if (!find) {
            say("%s is not a graphics driver", path);
            return false;
        }
        driver.createInstance = reinterpret_cast<PFN_vkCreateInstance>(driver.find(nullptr, "vkCreateInstance"));
        driver.instanceExtensions = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
            driver.find(nullptr, "vkEnumerateInstanceExtensionProperties"));
        return driver.createInstance && driver.instanceExtensions;
    }();
    return loaded;
}

template <typename Function, typename... Arguments>
std::vector<VkExtensionProperties> list(Function function, Arguments... arguments) {
    uint32_t count = 0;
    std::vector<VkExtensionProperties> all;
    if (function(arguments..., &count, nullptr) != VK_SUCCESS) return all;
    all.resize(count);
    if (function(arguments..., &count, all.data()) < VK_SUCCESS) count = 0;
    all.resize(count);
    return all;
}

bool contains(const std::vector<VkExtensionProperties>& all, const char* name) {
    return std::any_of(all.begin(), all.end(), [&](auto& e) { return !strcmp(e.extensionName, name); });
}

// Whether DirectX 12 is in use. VKD3D-Proton needs to hear when a picture was shown, or it ignores the
// limit of pictures per second. DXVK has a limit of its own that works without, and was measured without.
std::atomic<bool> tellsWhenShown{false};

// Showing pictures in ways that this library does not offer.
bool hidden(const VkExtensionProperties& extension) {
    if (tellsWhenShown) {
        for (const char* name : {VK_KHR_PRESENT_ID_EXTENSION_NAME, VK_KHR_PRESENT_WAIT_EXTENSION_NAME}) {
            if (!strcmp(extension.extensionName, name)) return false;
        }
    }
    static const char* const parts[] = {
        "_surface_maintenance1", "_swapchain_maintenance1", "_surface_protected_capabilities",
        "_xcb_surface", "_xlib_surface", "_wayland_surface", "_android_surface", "_display", "_swapchain_colorspace",
        "_present_id", "_present_wait", "_present_timing", "_present_mode_fifo_latest_ready", "_incremental_present",
        "_shared_presentable_image", "_image_compression_control_swapchain", "_hdr_metadata", "_full_screen_exclusive",
        "_direct_mode_display", "_acquire_",
    };
    return std::any_of(std::begin(parts), std::end(parts), [&](auto part) { return strstr(extension.extensionName, part); });
}

VkResult give(const std::vector<VkExtensionProperties>& all, uint32_t* count, VkExtensionProperties* out) {
    if (!out) {
        *count = static_cast<uint32_t>(all.size());
        return VK_SUCCESS;
    }
    *count = std::min(*count, static_cast<uint32_t>(all.size()));
    std::copy_n(all.begin(), *count, out);
    return *count < all.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult VKAPI_CALL enumerateInstanceExtensions(const char* layer, uint32_t* count, VkExtensionProperties* out) {
    if (!loadDriver()) return VK_ERROR_INITIALIZATION_FAILED;
    if (layer) return driver.instanceExtensions(layer, count, out);
    auto all = list(driver.instanceExtensions, layer);
    all.erase(std::remove_if(all.begin(), all.end(), hidden), all.end());
    // VKD3D-Proton calls a function of the last one without looking whether it is there.
    for (const char* name : {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME,
                             VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME}) {
        if (contains(all, name)) continue;
        VkExtensionProperties own{};
        strncpy(own.extensionName, name, sizeof(own.extensionName) - 1);
        own.specVersion = 1;
        all.push_back(own);
    }
    return give(all, count, out);
}

VkResult VKAPI_CALL enumerateDeviceExtensions(VkPhysicalDevice device, const char* layer, uint32_t* count, VkExtensionProperties* out) {
    if (layer) return driver.vkEnumerateDeviceExtensionProperties(device, layer, count, out);
    auto all = list(driver.vkEnumerateDeviceExtensionProperties, device, layer);
    all.erase(std::remove_if(all.begin(), all.end(), hidden), all.end());
    if (lent::wanted()) {
        static std::atomic_flag told = ATOMIC_FLAG_INIT;
        if (!told.test_and_set()) {
            std::string names;
            for (auto& one : all) names += std::string(" ") + one.extensionName;
            fprintf(stderr, "Playcrest: the driver has%s\n", names.c_str());
        }
        lent::offer(all);
    }
    // One side decides how fine to draw, and with this option it is ours.
    auto rates = [](auto& e) { return !strcmp(e.extensionName, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME); };
    if (lighter::wanted()) all.erase(std::remove_if(all.begin(), all.end(), rates), all.end());
    return give(all, count, out);
}

// Connections to the driver that no program uses now, by what was asked for when they were made.
//
// Closing one is not safe: the driver (Mesa) then takes over the signal SIGUSR2 for good, with a
// handler that ends the thread it reaches. Wine sends itself that signal to restore a thread's
// registers, so the game's main thread silently ended. Closed connections are kept for reuse instead.
std::mutex instancesLock;
std::unordered_map<VkInstance, std::string> usedInstances;
std::unordered_multimap<std::string, VkInstance> idleInstances;
std::vector<VkPhysicalDevice> dxvkDevices;  // the graphics chip as DXVK's connections know it
std::vector<VkPhysicalDevice> vkd3dDevices;  // and as those of VKD3D-Proton do

// Empty when the connection must not be used again.
std::string describe(const VkInstanceCreateInfo& info) {
    // More requests are attached, like where to report problems, and those belong to one part of the program.
    if (info.pNext) return "";
    const VkApplicationInfo& about = *info.pApplicationInfo;
    std::string text = std::to_string(about.apiVersion) + '/' + std::to_string(info.flags);
    for (auto name : {about.pApplicationName, about.pEngineName}) text += std::string("/") + (name ? name : "");
    text += '/' + std::to_string(about.applicationVersion) + '/' + std::to_string(about.engineVersion);
    for (uint32_t i = 0; i < info.enabledExtensionCount; i++) text += std::string("/") + info.ppEnabledExtensionNames[i];
    return text;
}

VkResult VKAPI_CALL createInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks*, VkInstance* out) {
    if (!loadDriver()) return VK_ERROR_INCOMPATIBLE_DRIVER;
    auto offered = list(driver.instanceExtensions, nullptr);
    std::vector<const char*> names;
    for (uint32_t i = 0; i < info->enabledExtensionCount; i++) {
        if (contains(offered, info->ppEnabledExtensionNames[i])) names.push_back(info->ppEnabledExtensionNames[i]);
    }
    VkInstanceCreateInfo changed = *info;
    changed.enabledExtensionCount = static_cast<uint32_t>(names.size());
    changed.ppEnabledExtensionNames = names.data();
    // A driver leaves out the functions of Vulkan 1.1 for a program that did not ask for that version.
    // On a PC the Vulkan loader still offers them, and Wine calls one without looking: its second
    // connection, for the size of the video memory, then crashed and the game waited for it forever.
    VkApplicationInfo about{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    if (info->pApplicationInfo) about = *info->pApplicationInfo;
    // Qualcomm's driver may not like two versions in one program, see lent::Apart.
    about.apiVersion = std::max(about.apiVersion, lent::wanted() ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1);
    changed.pApplicationInfo = &about;
    if (about.pEngineName && !strncmp(about.pEngineName, "vkd3d", 5)) tellsWhenShown = true;
    std::lock_guard<std::mutex> guard(instancesLock);
    std::string description = describe(changed);
    if (auto idle = idleInstances.find(description); idle != idleInstances.end()) {
        *out = idle->second;
        idleInstances.erase(idle);
        usedInstances[*out] = description;
        return VK_SUCCESS;
    }
    // Without the caller's allocator, because the connection stays when the caller is gone.
    VkResult result = driver.createInstance(&changed, nullptr, out);
    if (result != VK_SUCCESS) {
        say("the graphics driver did not start, error %d", result);
        return result;
    }
#define F(name) driver.name = reinterpret_cast<PFN_##name>(driver.find(*out, #name));
    DRIVER_FUNCTIONS(F)
#undef F
    lent::driver.features = driver.vkGetPhysicalDeviceFeatures2;
    lent::driver.properties = driver.vkGetPhysicalDeviceProperties2;
    lent::driver.formats = driver.vkGetPhysicalDeviceFormatProperties2;
    lent::driver.families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(driver.find(*out, "vkGetPhysicalDeviceQueueFamilyProperties"));
    lent::driver.families2 = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties2>(driver.find(*out, "vkGetPhysicalDeviceQueueFamilyProperties2"));
    const bool dxvk = about.pEngineName && !strcmp(about.pEngineName, "DXVK");
    if (dxvk || (about.pEngineName && !strncmp(about.pEngineName, "vkd3d", 5))) {
        auto& known = dxvk ? dxvkDevices : vkd3dDevices;
        VkPhysicalDevice chips[8];
        uint32_t count = 8;
        if (driver.vkEnumeratePhysicalDevices(*out, &count, chips) >= VK_SUCCESS) known.insert(known.end(), chips, chips + count);
    }
    usedInstances[*out] = description;
    return VK_SUCCESS;
}

void VKAPI_CALL destroyInstance(VkInstance instance, const VkAllocationCallbacks*) {
    std::lock_guard<std::mutex> guard(instancesLock);
    auto used = usedInstances.find(instance);
    if (used == usedInstances.end()) return;
    if (!used->second.empty()) idleInstances.emplace(used->second, instance);
    usedInstances.erase(used);
}

// ---- Devices

PFN_vkVoidFunction find(VkDevice device, const char* name);

struct Device {
    VkDevice handle;
    VkPhysicalDevice physical;
    VkQueue queue;
    uint32_t family;
    bool shares;  // the driver can draw into memory that the app made
    bool lighter = false, perDraw = false;  // see lighter_shading.h
    bool limitsItself = false;  // DXVK and VKD3D-Proton keep the speed limit
};

std::mutex devicesLock;
std::unordered_map<VkDevice, Device> devices;

// A queue takes work from one thread at a time, and acquiring a picture adds work of our own.
std::mutex queueLock;

VkResult VKAPI_CALL createDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                 const VkAllocationCallbacks* allocator, VkDevice* out) {
    auto offered = list(driver.vkEnumerateDeviceExtensionProperties, physical, nullptr);
    std::vector<const char*> names(info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
    bool shares = true;
    for (const char* name : {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
                             VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME}) {
        if (!contains(offered, name)) {
            shares = false;
        } else if (std::none_of(names.begin(), names.end(), [&](auto other) { return !strcmp(name, other); })) {
            names.push_back(name);
        }
    }
    VkDeviceCreateInfo changed = *info;
    lent::Cut cut;
    if (lent::wanted()) lent::request(changed, names, cut);
    VkPhysicalDeviceFragmentShadingRateFeaturesKHR rates{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
    if (lighter::wanted() && contains(offered, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &rates};
        driver.vkGetPhysicalDeviceFeatures2(physical, &features);
    }
    const bool lighter = rates.pipelineFragmentShadingRate;
    if (lighter) {
        rates.primitiveFragmentShadingRate = rates.attachmentFragmentShadingRate = VK_FALSE;
        rates.pNext = const_cast<void*>(changed.pNext);
        changed.pNext = &rates;
        names.push_back(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
    }
    changed.enabledExtensionCount = static_cast<uint32_t>(names.size());
    changed.ppEnabledExtensionNames = names.data();
    if (lent::wanted()) {
        std::string asked;
        for (uint32_t i = 0; i < changed.queueCreateInfoCount; i++) {
            auto& queues = changed.pQueueCreateInfos[i];
            asked += " " + std::to_string(queues.queueCount) + " of kind " + std::to_string(queues.queueFamilyIndex);
        }
        for (const char* name : names) asked += std::string(" ") + name;
        say("the driver is asked for queues:%s", asked.c_str());
    }
    VkResult result = driver.vkCreateDevice(physical, &changed, allocator, out);
    // Any answer, because a driver that refuses for no reason that it tells may also name a wrong one.
    if (lent::wanted() && result != VK_SUCCESS) {
        const VkResult first = result;
        result = driver.vkCreateDevice(physical, &changed, allocator, out);
        say("the driver refused, error %d, and the second time %d", first, result);
    }
    if (lent::wanted() && result != VK_SUCCESS) {
        std::string refused;
        result = lent::makeWithLess(changed, [&](auto& less, VkDevice* made) { return driver.vkCreateDevice(physical, &less, allocator, made); },
                                    [&](VkDevice made) { driver.vkDestroyDevice(made, allocator); }, out, refused);
        say("the driver refused:%s", refused.c_str());
    }
    VkPhysicalDeviceProperties about;
    driver.vkGetPhysicalDeviceProperties(physical, &about);
    say("%s, Vulkan %u.%u.%u, result %d", about.deviceName, VK_API_VERSION_MAJOR(about.apiVersion),
        VK_API_VERSION_MINOR(about.apiVersion), VK_API_VERSION_PATCH(about.apiVersion), result);
    if (result != VK_SUCCESS) return result;
    Device device{*out, physical, VK_NULL_HANDLE, info->pQueueCreateInfos[0].queueFamilyIndex, shares};
    driver.vkGetDeviceQueue(*out, device.family, 0, &device.queue);
    if (lighter::wanted()) say("lighter shading: %s", lighter ? "on" : "not possible on this graphics chip");
    if (lighter) {
#define F(name) lighter::driver.name = reinterpret_cast<PFN_##name>(driver.vkGetDeviceProcAddr(*out, #name));
        LIGHTER_FUNCTIONS(F)
#undef F
        device.lighter = true;
        live::orders().canShade = 1;
    }
    {
        std::lock_guard<std::mutex> guard(instancesLock);
        auto isOneOf = [&](const std::vector<VkPhysicalDevice>& chips) { return std::find(chips.begin(), chips.end(), physical) != chips.end(); };
        device.perDraw = isOneOf(dxvkDevices);
        device.limitsItself = device.perDraw || isOneOf(vkd3dDevices);
    }
    {
        std::lock_guard<std::mutex> guard(devicesLock);
        devices[*out] = device;
    }
    if (lent::wanted()) {
#define F(name) lent::driver.name = reinterpret_cast<PFN_##name>(find(*out, #name));
        LENT_FUNCTIONS(F)
#undef F
        say("parts lent to the driver: load none %d, maintenance5 %d, maintenance6 %d", lent::missing.noneAtAll, lent::missing.five, lent::missing.six);
    }
    return VK_SUCCESS;
}

void VKAPI_CALL destroyDevice(VkDevice device, const VkAllocationCallbacks* allocator) {
    {
        std::lock_guard<std::mutex> guard(devicesLock);
        devices.erase(device);
    }
    driver.vkDestroyDevice(device, allocator);
}

// The graphics chip refused work or got stuck, and this program will not get another picture. Read by ChipStops in GameNotes.kt.
VkResult reported(VkResult result) {
    static std::atomic_flag said = ATOMIC_FLAG_INIT;
    if (result == VK_ERROR_DEVICE_LOST && !said.test_and_set()) fprintf(stderr, "Playcrest: the graphics chip stopped\n");
    return result;
}

VkResult VKAPI_CALL queueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo* work, VkFence fence) {
    std::lock_guard<std::mutex> guard(queueLock);
    return reported(driver.vkQueueSubmit(queue, count, work, fence));
}

VkResult VKAPI_CALL queueSubmit2(VkQueue queue, uint32_t count, const VkSubmitInfo2* work, VkFence fence) {
    std::lock_guard<std::mutex> guard(queueLock);
    return reported((driver.vkQueueSubmit2 ? driver.vkQueueSubmit2 : driver.vkQueueSubmit2KHR)(queue, count, work, fence));
}

VkResult VKAPI_CALL queueBindSparse(VkQueue queue, uint32_t count, const VkBindSparseInfo* work, VkFence fence) {
    std::lock_guard<std::mutex> guard(queueLock);
    return reported(driver.vkQueueBindSparse(queue, count, work, fence));
}

VkResult VKAPI_CALL queueWaitIdle(VkQueue queue) {
    std::lock_guard<std::mutex> guard(queueLock);
    return driver.vkQueueWaitIdle(queue);
}

VkResult VKAPI_CALL deviceWaitIdle(VkDevice device) {
    std::lock_guard<std::mutex> guard(queueLock);
    return driver.vkDeviceWaitIdle(device);
}

// ---- Surfaces: every one is the app's screen

// The value only has to be different from "none".
VkResult VKAPI_CALL createSurface(VkInstance, const VkHeadlessSurfaceCreateInfoEXT*, const VkAllocationCallbacks*, VkSurfaceKHR* out) {
    *out = reinterpret_cast<VkSurfaceKHR>(new char);
    return VK_SUCCESS;
}

void VKAPI_CALL destroySurface(VkInstance, VkSurfaceKHR surface, const VkAllocationCallbacks*) {
    delete reinterpret_cast<char*>(surface);
}

VkResult VKAPI_CALL surfaceSupport(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32* out) {
    *out = VK_TRUE;
    return VK_SUCCESS;
}

constexpr uint32_t kMostPictures = 8;

VkResult VKAPI_CALL surfaceCapabilities(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR* out) {
    *out = {};
    out->minImageCount = 3;  // one on the screen, one on its way, one to draw into
    out->maxImageCount = kMostPictures;
    out->currentExtent = {UINT32_MAX, UINT32_MAX};
    out->minImageExtent = {1, 1};
    out->maxImageExtent = {8192, 8192};
    out->maxImageArrayLayers = 1;
    out->supportedTransforms = out->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    out->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    out->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    return VK_SUCCESS;
}

template <typename T, size_t N>
VkResult give(const T (&all)[N], uint32_t* count, T* out) {
    if (!out) {
        *count = N;
        return VK_SUCCESS;
    }
    *count = std::min(*count, static_cast<uint32_t>(N));
    std::copy_n(all, *count, out);
    return *count < N ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult VKAPI_CALL surfaceFormats(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkSurfaceFormatKHR* out) {
    static const VkSurfaceFormatKHR all[] = {
        {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
    };
    return give(all, count, out);
}

// The same two questions in their newer form. More can be attached to them only for extensions that are not offered here.
VkResult VKAPI_CALL surfaceCapabilities2(VkPhysicalDevice device, const VkPhysicalDeviceSurfaceInfo2KHR* info, VkSurfaceCapabilities2KHR* out) {
    return surfaceCapabilities(device, info->surface, &out->surfaceCapabilities);
}

VkResult VKAPI_CALL surfaceFormats2(VkPhysicalDevice device, const VkPhysicalDeviceSurfaceInfo2KHR* info, uint32_t* count, VkSurfaceFormat2KHR* out) {
    if (!out) return surfaceFormats(device, info->surface, count, nullptr);
    std::vector<VkSurfaceFormatKHR> all(*count);
    VkResult result = surfaceFormats(device, info->surface, count, all.data());
    for (uint32_t i = 0; i < *count; i++) out[i].surfaceFormat = all[i];
    return result;
}

VkResult VKAPI_CALL surfacePresentModes(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkPresentModeKHR* out) {
    static const VkPresentModeKHR all[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR};
    return give(all, count, out);
}

VkResult VKAPI_CALL presentRectangles(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkRect2D* out) {
    static const VkRect2D all[] = {{{0, 0}, {8192, 8192}}};
    return give(all, count, out);
}

VkResult VKAPI_CALL groupPresentCapabilities(VkDevice, VkDeviceGroupPresentCapabilitiesKHR* out) {
    memset(out->presentMask, 0, sizeof(out->presentMask));
    out->presentMask[0] = 1;
    out->modes = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;
    return VK_SUCCESS;
}

VkResult VKAPI_CALL groupSurfaceModes(VkDevice, VkSurfaceKHR, VkDeviceGroupPresentModeFlagsKHR* out) {
    *out = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;
    return VK_SUCCESS;
}

// ---- Swapchains

struct Picture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkFence drawn = VK_NULL_HANDLE;
    bool free = true;
    // Only when the driver cannot draw into the app's memory: the way of the pixels out of the image.
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory bufferMemory = VK_NULL_HANDLE;
    VkCommandBuffer copy = VK_NULL_HANDLE;
    void* from = nullptr;
    void* to = MAP_FAILED;
};

struct Swapchain {
    Device device;
    VkExtent2D extent;
    int socket = -1;
    bool shares;
    std::vector<Picture> pictures;
    VkCommandPool pool = VK_NULL_HANDLE;
    std::mutex lock;
    std::condition_variable changed;
    struct Waiting { uint32_t index; uint64_t id; };
    std::deque<Waiting> waiting;  // given to the driver, not yet to the app
    uint64_t shown = 0;  // the highest number that the program gave to a picture the app has now
    bool connected = true, closing = false;
    std::thread sender, listener;

    size_t row() const { return size_t{extent.width} * 4; }
    size_t bytes() const { return row() * extent.height; }
    void stop();
    ~Swapchain();
};

// The first memory type that is allowed and has all the wanted properties, or 32.
uint32_t memoryType(const Device& device, uint32_t allowed, VkMemoryPropertyFlags wanted) {
    VkPhysicalDeviceMemoryProperties all;
    driver.vkGetPhysicalDeviceMemoryProperties(device.physical, &all);
    for (uint32_t i = 0; i < all.memoryTypeCount; i++) {
        if ((allowed >> i & 1) && (all.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
    }
    return 32;
}

struct ImagePlan {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkImageFormatListCreateInfo formats{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
};

VkResult createSharedPicture(const Swapchain& chain, ImagePlan plan, uint32_t row, uint32_t size, int fd, Picture& picture) {
    VkSubresourceLayout layout{};
    layout.rowPitch = row;
    VkImageDrmFormatModifierExplicitCreateInfoEXT plain{VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT};
    plain.drmFormatModifier = 0;  // rows of pixels, one after the other
    plain.drmFormatModifierPlaneCount = 1;
    plain.pPlaneLayouts = &layout;
    plain.pNext = plan.info.pNext ? &plan.formats : nullptr;
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    external.pNext = &plain;
    plan.info.pNext = &external;
    plan.info.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    VkResult result = driver.vkCreateImage(chain.device.handle, &plan.info, nullptr, &picture.image);
    if (result != VK_SUCCESS) return result;

    VkMemoryRequirements needs;
    driver.vkGetImageMemoryRequirements(chain.device.handle, picture.image, &needs);
    VkMemoryFdPropertiesKHR usable{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    result = driver.vkGetMemoryFdPropertiesKHR(chain.device.handle, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &usable);
    if (result != VK_SUCCESS) return result;
    uint32_t type = memoryType(chain.device, needs.memoryTypeBits & usable.memoryTypeBits, 0);
    if (type == 32 || needs.size > size) {
        say("the app's memory does not fit: %llu of %u bytes, types %x and %x", static_cast<unsigned long long>(needs.size), size,
            needs.memoryTypeBits, usable.memoryTypeBits);
        return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    }
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dedicated.image = picture.image;
    VkImportMemoryFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, &dedicated};
    import.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    import.fd = dup(fd);  // the driver keeps it if this works
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &import, needs.size, type};
    result = driver.vkAllocateMemory(chain.device.handle, &memory, nullptr, &picture.memory);
    if (result != VK_SUCCESS) {
        close(import.fd);
        return result;
    }
    return driver.vkBindImageMemory(chain.device.handle, picture.image, picture.memory, 0);
}

VkResult createCopiedPicture(const Swapchain& chain, ImagePlan plan, uint32_t index, Picture& picture) {
    VkDevice device = chain.device.handle;
    if (plan.info.pNext) plan.info.pNext = &plan.formats;
    plan.info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkResult result = driver.vkCreateImage(device, &plan.info, nullptr, &picture.image);
    if (result != VK_SUCCESS) return result;
    VkMemoryRequirements needs;
    driver.vkGetImageMemoryRequirements(device, picture.image, &needs);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size,
                                memoryType(chain.device, needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    if ((result = driver.vkAllocateMemory(device, &memory, nullptr, &picture.memory)) != VK_SUCCESS) return result;
    if ((result = driver.vkBindImageMemory(device, picture.image, picture.memory, 0)) != VK_SUCCESS) return result;

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = chain.bytes();
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if ((result = driver.vkCreateBuffer(device, &buffer, nullptr, &picture.buffer)) != VK_SUCCESS) return result;
    driver.vkGetBufferMemoryRequirements(device, picture.buffer, &needs);
    constexpr VkMemoryPropertyFlags plain = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = memoryType(chain.device, needs.memoryTypeBits, plain | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (type == 32) type = memoryType(chain.device, needs.memoryTypeBits, plain);
    memory = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size, type};
    if ((result = driver.vkAllocateMemory(device, &memory, nullptr, &picture.bufferMemory)) != VK_SUCCESS) return result;
    if ((result = driver.vkBindBufferMemory(device, picture.buffer, picture.bufferMemory, 0)) != VK_SUCCESS) return result;
    if ((result = driver.vkMapMemory(device, picture.bufferMemory, 0, VK_WHOLE_SIZE, 0, &picture.from)) != VK_SUCCESS) return result;

    int fd = static_cast<int>(syscall(__NR_memfd_create, "andropc-picture", 1u /* MFD_CLOEXEC */));
    if (fd < 0) return VK_ERROR_OUT_OF_HOST_MEMORY;
    if (ftruncate(fd, static_cast<off_t>(chain.bytes())) == 0) {
        picture.to = mmap(nullptr, chain.bytes(), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    bool sent = picture.to != MAP_FAILED &&
                screen::send(chain.socket, {Kind::Pixels, index, static_cast<uint32_t>(chain.row()), static_cast<uint32_t>(chain.bytes())}, fd);
    close(fd);
    if (!sent) return VK_ERROR_SURFACE_LOST_KHR;

    VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, chain.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    if ((result = driver.vkAllocateCommandBuffers(device, &commands, &picture.copy)) != VK_SUCCESS) return result;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    driver.vkBeginCommandBuffer(picture.copy, &begin);
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = picture.image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    driver.vkCmdPipelineBarrier(picture.copy, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {chain.extent.width, chain.extent.height, 1};
    driver.vkCmdCopyImageToBuffer(picture.copy, picture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, picture.buffer, 1, &region);
    std::swap(barrier.oldLayout, barrier.newLayout);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = 0;
    VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    driver.vkCmdPipelineBarrier(picture.copy, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
                                1, &visible, 0, nullptr, 1, &barrier);
    return driver.vkEndCommandBuffer(picture.copy);
}

void destroyPictures(Swapchain& chain) {
    VkDevice device = chain.device.handle;
    for (Picture& p : chain.pictures) {
        driver.vkDestroyFence(device, p.drawn, nullptr);
        driver.vkDestroyBuffer(device, p.buffer, nullptr);
        driver.vkFreeMemory(device, p.bufferMemory, nullptr);
        driver.vkDestroyImage(device, p.image, nullptr);
        driver.vkFreeMemory(device, p.memory, nullptr);
        if (p.to != MAP_FAILED) munmap(p.to, chain.bytes());
    }
    chain.pictures.clear();
    driver.vkDestroyCommandPool(device, chain.pool, nullptr);
    chain.pool = VK_NULL_HANDLE;
    if (chain.socket >= 0) close(chain.socket);
    chain.socket = -1;
}

VkResult createPictures(Swapchain& chain, const ImagePlan& plan, uint32_t count) {
    chain.socket = side::connectScreen();
    if (chain.socket < 0) return VK_ERROR_SURFACE_LOST_KHR;
    if (!screen::send(chain.socket, {Kind::Create, chain.extent.width, chain.extent.height, count, chain.shares ? 0u : screen::kPixels})) {
        return VK_ERROR_SURFACE_LOST_KHR;
    }
    chain.pictures.resize(count);
    if (!chain.shares) {
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, chain.device.family};
        VkResult result = driver.vkCreateCommandPool(chain.device.handle, &pool, nullptr, &chain.pool);
        if (result != VK_SUCCESS) return result;
    }
    for (uint32_t i = 0; i < count; i++) {
        Picture& picture = chain.pictures[i];
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkResult result = driver.vkCreateFence(chain.device.handle, &fence, nullptr, &picture.drawn);
        if (result != VK_SUCCESS) return result;
        if (chain.shares) {
            Message message;
            int fd;
            if (!screen::receive(chain.socket, &message, &fd)) return VK_ERROR_SURFACE_LOST_KHR;
            if (message.kind != Kind::Memory || message.a != i || fd < 0) {
                if (fd >= 0) close(fd);
                return VK_ERROR_INVALID_EXTERNAL_HANDLE;
            }
            result = createSharedPicture(chain, plan, message.b, message.c, fd, picture);
            close(fd);
        } else {
            result = createCopiedPicture(chain, plan, i, picture);
        }
        if (result != VK_SUCCESS) return result;
    }
    return VK_SUCCESS;
}

// Gives pictures to the app once the graphics processor has finished them.
void sendPictures(Swapchain* chain) {
    std::unique_lock<std::mutex> guard(chain->lock);
    while (true) {
        chain->changed.wait(guard, [&] { return chain->closing || !chain->waiting.empty(); });
        if (chain->waiting.empty()) return;
        auto [index, id] = chain->waiting.front();
        Picture& picture = chain->pictures[index];
        guard.unlock();
        VkResult result = driver.vkWaitForFences(chain->device.handle, 1, &picture.drawn, VK_TRUE, UINT64_MAX);
        if (result != VK_SUCCESS) say("drawing failed, error %d", result);
        if (!chain->shares) memcpy(picture.to, picture.from, chain->bytes());
        bool sent = screen::send(chain->socket, {Kind::Present, index});
        guard.lock();
        chain->waiting.pop_front();
        if (!sent) picture.free = true;
        chain->shown = std::max(chain->shown, id);
        chain->changed.notify_all();
    }
}

// Hears from the app which pictures are free again, and what the player touched.
void listenToApp(Swapchain* chain) {
    Message message;
    int fd;
    while (screen::receive(chain->socket, &message, &fd)) {
        if (fd >= 0) close(fd);
        if (message.kind == Kind::Release && message.a < chain->pictures.size()) {
            std::lock_guard<std::mutex> guard(chain->lock);
            chain->pictures[message.a].free = true;
            chain->changed.notify_all();
        } else if (message.kind == Kind::Input) {
            side::takeInput(message);
        }
    }
    std::lock_guard<std::mutex> guard(chain->lock);
    chain->connected = false;
    chain->changed.notify_all();
}

void Swapchain::stop() {
    {
        std::lock_guard<std::mutex> guard(lock);
        closing = true;
        changed.notify_all();
    }
    if (sender.joinable()) sender.join();
    if (socket >= 0) shutdown(socket, SHUT_RDWR);
    if (listener.joinable()) listener.join();
}

Swapchain::~Swapchain() {
    stop();
    destroyPictures(*this);
}

VkResult VKAPI_CALL createSwapchain(VkDevice handle, const VkSwapchainCreateInfoKHR* info, const VkAllocationCallbacks*, VkSwapchainKHR* out) {
    auto chain = std::make_unique<Swapchain>();
    {
        std::lock_guard<std::mutex> guard(devicesLock);
        chain->device = devices.at(handle);
    }
    chain->extent = info->imageExtent;
    ImagePlan plan;
    plan.info.imageType = VK_IMAGE_TYPE_2D;
    plan.info.format = info->imageFormat;
    plan.info.extent = {info->imageExtent.width, info->imageExtent.height, 1};
    plan.info.mipLevels = 1;
    plan.info.arrayLayers = 1;
    plan.info.samples = VK_SAMPLE_COUNT_1_BIT;
    plan.info.tiling = VK_IMAGE_TILING_OPTIMAL;
    plan.info.usage = info->imageUsage;
    plan.info.sharingMode = info->imageSharingMode;
    plan.info.queueFamilyIndexCount = info->queueFamilyIndexCount;
    plan.info.pQueueFamilyIndices = info->pQueueFamilyIndices;
    if (info->flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) {
        plan.info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        for (auto next = static_cast<const VkBaseInStructure*>(info->pNext); next; next = next->pNext) {
            if (next->sType != VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) continue;
            plan.formats = *reinterpret_cast<const VkImageFormatListCreateInfo*>(next);
            plan.formats.pNext = nullptr;
            plan.info.pNext = &plan.formats;  // each kind of picture puts its own copy here
        }
    }
    uint32_t count = std::min(std::max(info->minImageCount, 3u), kMostPictures);
    chain->shares = chain->device.shares && !getenv("ANDROPC_COPY");
    VkResult result = createPictures(*chain, plan, count);
    if (result != VK_SUCCESS && chain->shares) {
        say("cannot draw into the app's memory, error %d; copying pictures instead", result);
        destroyPictures(*chain);
        chain->shares = false;
        result = createPictures(*chain, plan, count);
    }
    say("%u pictures of %ux%u, format %d, usage %x, %s, result %d", count, info->imageExtent.width, info->imageExtent.height,
        info->imageFormat, info->imageUsage, chain->shares ? "shared" : "copied", result);
    if (result != VK_SUCCESS) return result;
    chain->sender = std::thread(sendPictures, chain.get());
    chain->listener = std::thread(listenToApp, chain.get());
    *out = reinterpret_cast<VkSwapchainKHR>(chain.release());
    return VK_SUCCESS;
}

Swapchain* from(VkSwapchainKHR handle) { return reinterpret_cast<Swapchain*>(handle); }

void VKAPI_CALL destroySwapchain(VkDevice, VkSwapchainKHR handle, const VkAllocationCallbacks*) { delete from(handle); }

VkResult VKAPI_CALL swapchainImages(VkDevice, VkSwapchainKHR handle, uint32_t* count, VkImage* out) {
    auto& pictures = from(handle)->pictures;
    if (!out) {
        *count = static_cast<uint32_t>(pictures.size());
        return VK_SUCCESS;
    }
    *count = std::min(*count, static_cast<uint32_t>(pictures.size()));
    for (uint32_t i = 0; i < *count; i++) out[i] = pictures[i].image;
    return *count < pictures.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult VKAPI_CALL acquireNextImage(VkDevice, VkSwapchainKHR handle, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* out) {
    Swapchain& chain = *from(handle);
    uint32_t index = 0;
    {
        std::unique_lock<std::mutex> guard(chain.lock);
        auto ready = [&] {
            for (index = 0; index < chain.pictures.size(); index++) {
                if (chain.pictures[index].free) return true;
            }
            return !chain.connected;
        };
        // Ten minutes stand for "forever", which the clock cannot add up.
        auto limit = std::chrono::nanoseconds(std::min<uint64_t>(timeout, 600'000'000'000));
        if (!chain.changed.wait_for(guard, limit, ready)) return timeout ? VK_TIMEOUT : VK_NOT_READY;
        if (index == chain.pictures.size()) return VK_ERROR_SURFACE_LOST_KHR;
        chain.pictures[index].free = false;
    }
    // The picture is free now, but the caller waits for these.
    VkSubmitInfo work{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    work.signalSemaphoreCount = semaphore ? 1 : 0;
    work.pSignalSemaphores = &semaphore;
    VkResult result = queueSubmit(chain.device.queue, 1, &work, fence);
    if (result != VK_SUCCESS) {
        std::lock_guard<std::mutex> guard(chain.lock);
        chain.pictures[index].free = true;
        return result;
    }
    *out = index;
    return VK_SUCCESS;
}

VkResult VKAPI_CALL acquireNextImage2(VkDevice device, const VkAcquireNextImageInfoKHR* info, uint32_t* out) {
    return acquireNextImage(device, info->swapchain, info->timeout, info->semaphore, info->fence, out);
}

VkResult VKAPI_CALL queuePresent(VkQueue, const VkPresentInfoKHR* info) {
    side::busyThreads().picture();
    if (info->swapchainCount > 0) {
        static std::mutex lock;
        std::lock_guard<std::mutex> guard(lock);
        side::keepSpeedLimit(from(info->pSwapchains[0])->device.limitsItself);
    }
    const uint64_t* ids = nullptr;
    for (auto next = static_cast<const VkBaseInStructure*>(info->pNext); next; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_PRESENT_ID_KHR) ids = reinterpret_cast<const VkPresentIdKHR*>(next)->pPresentIds;
    }
    VkResult worst = VK_SUCCESS;
    for (uint32_t i = 0; i < info->swapchainCount; i++) {
        Swapchain& chain = *from(info->pSwapchains[i]);
        uint32_t index = info->pImageIndices[i];
        Picture& picture = chain.pictures[index];
        driver.vkResetFences(chain.device.handle, 1, &picture.drawn);
        VkSubmitInfo work{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        std::vector<VkPipelineStageFlags> stages(info->waitSemaphoreCount, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        if (i == 0) {  // one submission may wait for them, the others follow it
            work.waitSemaphoreCount = info->waitSemaphoreCount;
            work.pWaitSemaphores = info->pWaitSemaphores;
            work.pWaitDstStageMask = stages.data();
        }
        work.commandBufferCount = picture.copy ? 1 : 0;
        work.pCommandBuffers = &picture.copy;
        VkResult result = queueSubmit(chain.device.queue, 1, &work, picture.drawn);
        {
            std::lock_guard<std::mutex> guard(chain.lock);
            if (result == VK_SUCCESS) {
                chain.waiting.push_back({index, ids ? ids[i] : 0});
            } else {
                picture.free = true;
            }
            if (result == VK_SUCCESS && !chain.connected) result = VK_ERROR_SURFACE_LOST_KHR;
            chain.changed.notify_all();
        }
        if (info->pResults) info->pResults[i] = result;
        if (result != VK_SUCCESS) worst = result;
    }
    return worst;
}

VkResult VKAPI_CALL waitForPresent(VkDevice, VkSwapchainKHR handle, uint64_t id, uint64_t timeout) {
    Swapchain& chain = *from(handle);
    std::unique_lock<std::mutex> guard(chain.lock);
    auto limit = std::chrono::nanoseconds(std::min<uint64_t>(timeout, 600'000'000'000));
    if (!chain.changed.wait_for(guard, limit, [&] { return chain.shown >= id || !chain.connected; })) return VK_TIMEOUT;
    return chain.shown >= id ? VK_SUCCESS : VK_ERROR_SURFACE_LOST_KHR;
}

// ---- What Wine asks for by name

const std::unordered_map<std::string, PFN_vkVoidFunction>& ours() {
    static const auto* table = new std::unordered_map<std::string, PFN_vkVoidFunction>{
#define F(name, function) {#name, reinterpret_cast<PFN_vkVoidFunction>(static_cast<PFN_##name>(function))},
        F(vkCreateInstance, createInstance)
        F(vkDestroyInstance, destroyInstance)
        F(vkEnumerateInstanceExtensionProperties, enumerateInstanceExtensions)
        F(vkEnumerateDeviceExtensionProperties, enumerateDeviceExtensions)
        F(vkCreateDevice, createDevice)
        F(vkDestroyDevice, destroyDevice)
        F(vkQueueSubmit, queueSubmit)
        F(vkQueueSubmit2, queueSubmit2)
        F(vkQueueSubmit2KHR, queueSubmit2)
        F(vkQueueBindSparse, queueBindSparse)
        F(vkQueueWaitIdle, queueWaitIdle)
        F(vkDeviceWaitIdle, deviceWaitIdle)
        F(vkCreateHeadlessSurfaceEXT, createSurface)
        F(vkDestroySurfaceKHR, destroySurface)
        F(vkGetPhysicalDeviceSurfaceSupportKHR, surfaceSupport)
        F(vkGetPhysicalDeviceSurfaceCapabilitiesKHR, surfaceCapabilities)
        F(vkGetPhysicalDeviceSurfaceFormatsKHR, surfaceFormats)
        F(vkGetPhysicalDeviceSurfaceCapabilities2KHR, surfaceCapabilities2)
        F(vkGetPhysicalDeviceSurfaceFormats2KHR, surfaceFormats2)
        F(vkGetPhysicalDeviceSurfacePresentModesKHR, surfacePresentModes)
        F(vkGetPhysicalDevicePresentRectanglesKHR, presentRectangles)
        F(vkGetDeviceGroupPresentCapabilitiesKHR, groupPresentCapabilities)
        F(vkGetDeviceGroupSurfacePresentModesKHR, groupSurfaceModes)
        F(vkCreateSwapchainKHR, createSwapchain)
        F(vkDestroySwapchainKHR, destroySwapchain)
        F(vkGetSwapchainImagesKHR, swapchainImages)
        F(vkAcquireNextImageKHR, acquireNextImage)
        F(vkAcquireNextImage2KHR, acquireNextImage2)
        F(vkQueuePresentKHR, queuePresent)
        F(vkWaitForPresentKHR, waitForPresent)
#undef F
    };
    return *table;
}

// The driver would take our surfaces for its own here. Wine manages without these.
bool isMissing(const char* name) {
    static const char* const names[] = {
        "vkGetPhysicalDeviceSurfaceCapabilities2EXT", "vkWaitForPresent2KHR",
        "vkReleaseSwapchainImagesKHR", "vkReleaseSwapchainImagesEXT",
    };
    return std::any_of(std::begin(names), std::end(names), [&](auto other) { return !strcmp(name, other); });
}

// Of the driver, or of what stands in front of it here.
PFN_vkVoidFunction find(VkDevice device, const char* name) {
    if (lighter::wanted()) {
        std::lock_guard<std::mutex> guard(devicesLock);
        auto known = devices.find(device);
        if (known != devices.end() && known->second.lighter) {
            if (auto function = lighter::ours(name, known->second.perDraw)) return function;
        }
    }
    return driver.vkGetDeviceProcAddr && !isMissing(name) ? driver.vkGetDeviceProcAddr(device, name) : nullptr;
}

}  // namespace

EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char* name) {
    if (!strcmp(name, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(vkGetDeviceProcAddr);
    auto own = ours().find(name);
    if (own != ours().end()) return own->second;
    if (lent::wanted()) {
        if (auto function = lent::ofDevice(name)) return function;
    }
    return find(device, name);
}

EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* name) {
    if (!strcmp(name, "vkGetInstanceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(vkGetInstanceProcAddr);
    if (!strcmp(name, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(vkGetDeviceProcAddr);
    auto own = ours().find(name);
    if (own != ours().end()) return own->second;
    if (lent::wanted()) {
        if (auto function = lent::ofInstance(name)) return function;
    }
    return loadDriver() && !isMissing(name) ? driver.find(instance, name) : nullptr;
}
