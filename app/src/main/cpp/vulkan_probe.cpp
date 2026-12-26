#include <jni.h>
#include <vulkan/vulkan.h>

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace {

template <typename T>
T instanceProc(VkInstance instance, const char* name) {
    return reinterpret_cast<T>(vkGetInstanceProcAddr(instance, name));
}

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (const auto& e : list) {
        if (std::strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
}

// Prefers real hardware over a software rasterizer when both are exposed.
VkPhysicalDevice pickDevice(const std::vector<VkPhysicalDevice>& devices) {
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(d, &p);
        if (p.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) return d;
    }
    return devices.front();
}

// One "key=value" per line. Empty when the phone has no usable Vulkan driver.
std::string probe() {
    uint32_t loaderVersion = VK_API_VERSION_1_0;
    auto enumerateVersion =
        instanceProc<PFN_vkEnumerateInstanceVersion>(VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    if (enumerateVersion) enumerateVersion(&loaderVersion);

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "AndroPC";
    app.apiVersion = loaderVersion >= VK_API_VERSION_1_1 ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;

    VkInstance instance = VK_NULL_HANDLE;
    if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) return {};

    std::ostringstream out;
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    if (count > 0) {
        vkEnumeratePhysicalDevices(instance, &count, devices.data());
        devices.resize(count);
    }

    if (!devices.empty()) {
        VkPhysicalDevice device = pickDevice(devices);
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(device, &props);
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(device, &features);

        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        if (extCount > 0) {
            vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, exts.data());
            exts.resize(extCount);
        }

        out << "name=" << props.deviceName << '\n'
            << "vendor=" << props.vendorID << '\n'
            << "type=" << static_cast<int>(props.deviceType) << '\n'
            << "api=" << VK_VERSION_MAJOR(props.apiVersion) << '.'
            << VK_VERSION_MINOR(props.apiVersion) << '.' << VK_VERSION_PATCH(props.apiVersion)
            << '\n';

        auto getProps2 = instanceProc<PFN_vkGetPhysicalDeviceProperties2>(
            instance, "vkGetPhysicalDeviceProperties2");
        const bool driverProps = props.apiVersion >= VK_API_VERSION_1_2 ||
                                 hasExtension(exts, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME);
        if (getProps2 && app.apiVersion >= VK_API_VERSION_1_1 &&
            props.apiVersion >= VK_API_VERSION_1_1 && driverProps) {
            VkPhysicalDeviceDriverProperties driver{
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
            props2.pNext = &driver;
            getProps2(device, &props2);
            out << "driver=" << driver.driverName << '\n';
        }

        out << "bc=" << features.textureCompressionBC << '\n'
            << "geometry=" << features.geometryShader << '\n'
            << "clipDistance=" << features.shaderClipDistance << '\n'
            << "transformFeedback=" << hasExtension(exts, "VK_EXT_transform_feedback") << '\n'
            << "robustness2="
            << (hasExtension(exts, "VK_EXT_robustness2") || hasExtension(exts, "VK_KHR_robustness2"))
            << '\n';
    }

    vkDestroyInstance(instance, nullptr);
    return out.str();
}

}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_andropc_app_device_VulkanProbe_nativeProbe(JNIEnv* env, jobject) {
    return env->NewStringUTF(probe().c_str());
}
