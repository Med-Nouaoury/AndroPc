// What DXVK 3.2.1 demands of a graphics driver and a phone's own one may lack, made from what every driver of Vulkan 1.3 has:
//
// load_store_op_none  Where nobody asks for a picture's old contents, they are loaded. The same result, with a little more work.
// maintenance5        Flags of 64 bits go into the 32 that were there before, and shader code into a module of its own.
//                     How large an index buffer is gets lost, so what is read behind its end may be something else than zero.
// maintenance6        Three commands in their older form. An index buffer that is not there leaves the one before in its place.
//
// Only what DXVK uses of the three, which is enough to measure what a driver is able to do. Another program may use more, and a
// game may need the two things that get lost. So all of this stays off without ANDROPC_LENT.
//
// Used by windows_vulkan.cpp, and on a PC by engine/native/missing_test.cpp.
#pragma once

#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan_core.h>

#include <algorithm>
#include <deque>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace lent {

inline bool wanted() {
    static const bool on = getenv("ANDROPC_LENT") != nullptr;
    return on;
}

// What the driver does not have. One graphics chip is all that a phone has, so this is the same for every device.
// Only the oldest of the three has another name that does the same, and then nothing has to stand in for it.
struct Missing { bool loadNone = false, five = false, six = false, noneAtAll = false; };
inline Missing missing;

constexpr const char* kLoadNone = "VK_KHR_load_store_op_none";

#define LENT_FUNCTIONS(F)                                                                                       \
    F(vkCreateGraphicsPipelines) F(vkCreateComputePipelines) F(vkCreateShaderModule) F(vkDestroyShaderModule)   \
    F(vkCreateBufferView) F(vkCreateImage) F(vkDestroyImage) F(vkGetImageSubresourceLayout)                     \
    F(vkCmdBindIndexBuffer) F(vkCmdBindDescriptorSets) F(vkCmdPushConstants) F(vkCmdBeginRendering)   \
    F(vkCmdSetDescriptorBufferOffsetsEXT)

// The driver's own functions.
inline struct {
#define F(name) PFN_##name name;
    LENT_FUNCTIONS(F)
#undef F
    PFN_vkGetPhysicalDeviceFeatures2 features;
    PFN_vkGetPhysicalDeviceProperties2 properties;
    PFN_vkGetPhysicalDeviceFormatProperties2 formats;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties families;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties2 families2;
} driver;

// Takes structures that the driver does not know out of chains, and puts them back at the end of the block. It has to be made
// after everything that the chains run through, so that this is still there then.
class Cut {
public:
    Cut() = default;
    Cut(const Cut&) = delete;
    Cut& operator=(const Cut&) = delete;
    ~Cut() {
        for (auto place = places_.rbegin(); place != places_.rend(); ++place) place->first->pNext = place->second;
    }

    template <typename Structure>
    Structure* from(const void* chain, VkStructureType type) {
        for (auto* at = static_cast<VkBaseOutStructure*>(const_cast<void*>(chain)); at->pNext; at = at->pNext) {
            if (at->pNext->sType != type) continue;
            VkBaseOutStructure* taken = at->pNext;
            at->pNext = taken->pNext;
            places_.emplace_back(at, taken);
            return reinterpret_cast<Structure*>(taken);
        }
        return nullptr;
    }

private:
    std::vector<std::pair<VkBaseOutStructure*, VkBaseOutStructure*>> places_;
};

// ---- What the driver says about itself

// Notes what is missing, and adds it to the list.
inline void offer(std::vector<VkExtensionProperties>& all) {
    auto has = [&](const char* name) { return std::any_of(all.begin(), all.end(), [&](auto& e) { return !strcmp(e.extensionName, name); }); };
    missing = {!has(kLoadNone), !has(VK_KHR_MAINTENANCE_5_EXTENSION_NAME), !has(VK_KHR_MAINTENANCE_6_EXTENSION_NAME),
               !has(kLoadNone) && !has(VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME)};
    auto add = [&](bool lacks, const char* name) {
        if (!lacks) return;
        VkExtensionProperties& own = all.emplace_back();
        own = {};
        strncpy(own.extensionName, name, sizeof(own.extensionName) - 1);
        own.specVersion = 1;
    };
    add(missing.loadNone, kLoadNone);
    add(missing.five, VK_KHR_MAINTENANCE_5_EXTENSION_NAME);
    add(missing.six, VK_KHR_MAINTENANCE_6_EXTENSION_NAME);
}

inline void VKAPI_CALL features(VkPhysicalDevice device, VkPhysicalDeviceFeatures2* out) {
    Cut cut;
    if (auto* five = missing.five ? cut.from<VkPhysicalDeviceMaintenance5FeaturesKHR>(out, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR) : nullptr) five->maintenance5 = VK_TRUE;
    if (auto* six = missing.six ? cut.from<VkPhysicalDeviceMaintenance6FeaturesKHR>(out, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR) : nullptr) six->maintenance6 = VK_TRUE;
    driver.features(device, out);
}

inline void VKAPI_CALL properties(VkPhysicalDevice device, VkPhysicalDeviceProperties2* out) {
    Cut cut;
    // The least that each of them allows.
    if (auto* five = missing.five ? cut.from<VkPhysicalDeviceMaintenance5PropertiesKHR>(out, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_PROPERTIES_KHR) : nullptr) {
        void* next = five->pNext;
        *five = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_PROPERTIES_KHR, next};
    }
    if (auto* six = missing.six ? cut.from<VkPhysicalDeviceMaintenance6PropertiesKHR>(out, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_PROPERTIES_KHR) : nullptr) {
        void* next = six->pNext;
        *six = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_PROPERTIES_KHR, next};
        six->maxCombinedImageSamplerDescriptorCount = 1;
    }
    driver.properties(device, out);
}

// Two kinds of picture came with maintenance5. A driver without it need not even know their numbers.
inline void VKAPI_CALL formats(VkPhysicalDevice device, VkFormat format, VkFormatProperties2* out) {
    if (!missing.five || (format != VK_FORMAT_A8_UNORM_KHR && format != VK_FORMAT_A1B5G5R5_UNORM_PACK16_KHR)) return driver.formats(device, format, out);
    out->formatProperties = {};
    for (auto* at = static_cast<VkBaseOutStructure*>(out->pNext); at; at = at->pNext) {
        if (at->sType != VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3) continue;
        auto* more = reinterpret_cast<VkFormatProperties3*>(at);
        more->linearTilingFeatures = more->optimalTilingFeatures = more->bufferFeatures = 0;
    }
}

// Only the first kind of queue, which draws and does all the rest. Our own driver has no other that DXVK would use, so with a
// second one the two would be compared at different work. And a driver that refuses a device has one thing less to refuse.
inline bool firstDraws(VkPhysicalDevice device) {
    uint32_t count = 1;
    VkQueueFamilyProperties first{};
    driver.families(device, &count, &first);
    return count && first.queueFlags & VK_QUEUE_GRAPHICS_BIT && first.queueFlags & VK_QUEUE_COMPUTE_BIT;
}

inline void VKAPI_CALL families(VkPhysicalDevice device, uint32_t* count, VkQueueFamilyProperties* out) {
    if (out && *count && firstDraws(device)) *count = 1;
    driver.families(device, count, out);
    if (!out && *count && firstDraws(device)) *count = 1;
}

inline void VKAPI_CALL families2(VkPhysicalDevice device, uint32_t* count, VkQueueFamilyProperties2* out) {
    if (out && *count && firstDraws(device)) *count = 1;
    driver.families2(device, count, out);
    if (!out && *count && firstDraws(device)) *count = 1;
}

// Leaves out of a request for a device what the driver would not understand. [names] are the wanted extensions.
inline void request(const VkDeviceCreateInfo& info, std::vector<const char*>& names, Cut& cut) {
    auto drop = [&](bool lacks, const char* name) {
        if (lacks) names.erase(std::remove_if(names.begin(), names.end(), [&](auto other) { return !strcmp(name, other); }), names.end());
    };
    drop(missing.loadNone, kLoadNone);
    drop(missing.five, VK_KHR_MAINTENANCE_5_EXTENSION_NAME);
    drop(missing.six, VK_KHR_MAINTENANCE_6_EXTENSION_NAME);
    if (missing.five) cut.from<void>(&info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR);
    if (missing.six) cut.from<void>(&info, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR);
    // The same thing under its first name, with the same numbers.
    if (missing.loadNone && !missing.noneAtAll &&
        std::none_of(names.begin(), names.end(), [](auto name) { return !strcmp(name, VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME); }))
        names.push_back(VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME);
}

// How many switches a structure of features has, or 0 for a kind that is not known here.
inline size_t switchesOf(VkStructureType type) {
#define KIND(structure, type) {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_##type, (sizeof(structure) - sizeof(VkBaseOutStructure)) / sizeof(VkBool32)}
    static const std::pair<VkStructureType, size_t> all[] = {
        KIND(VkPhysicalDeviceFeatures2, FEATURES_2),
        KIND(VkPhysicalDeviceVulkan11Features, VULKAN_1_1_FEATURES),
        KIND(VkPhysicalDeviceVulkan12Features, VULKAN_1_2_FEATURES),
        KIND(VkPhysicalDeviceVulkan13Features, VULKAN_1_3_FEATURES),
        KIND(VkPhysicalDeviceBorderColorSwizzleFeaturesEXT, BORDER_COLOR_SWIZZLE_FEATURES_EXT),
        KIND(VkPhysicalDeviceCustomBorderColorFeaturesEXT, CUSTOM_BORDER_COLOR_FEATURES_EXT),
        KIND(VkPhysicalDeviceDepthClipEnableFeaturesEXT, DEPTH_CLIP_ENABLE_FEATURES_EXT),
        KIND(VkPhysicalDeviceLineRasterizationFeaturesEXT, LINE_RASTERIZATION_FEATURES_EXT),
        KIND(VkPhysicalDeviceRobustness2FeaturesEXT, ROBUSTNESS_2_FEATURES_EXT),
        KIND(VkPhysicalDeviceShaderModuleIdentifierFeaturesEXT, SHADER_MODULE_IDENTIFIER_FEATURES_EXT),
        KIND(VkPhysicalDeviceTransformFeedbackFeaturesEXT, TRANSFORM_FEEDBACK_FEATURES_EXT),
        KIND(VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT, VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT),
        KIND(VkPhysicalDeviceShaderSubgroupUniformControlFlowFeaturesKHR, SHADER_SUBGROUP_UNIFORM_CONTROL_FLOW_FEATURES_KHR),
        KIND(VkPhysicalDeviceFragmentShadingRateFeaturesKHR, FRAGMENT_SHADING_RATE_FEATURES_KHR),
        KIND(VkPhysicalDeviceInlineUniformBlockFeatures, INLINE_UNIFORM_BLOCK_FEATURES),
        KIND(VkPhysicalDeviceSubgroupSizeControlFeatures, SUBGROUP_SIZE_CONTROL_FEATURES),
    };
#undef KIND
    for (auto& one : all) if (one.first == type) return one.second;
    return 0;
}

// The switches of Vulkan 1.3 one by one, as they were before that version collected them. Qualcomm's driver 512.762 refuses some
// requests with the collection although it has everything in it, see github.com/KhronosGroup/Vulkan-ValidationLayers/issues/13564.
class Apart {
public:
    explicit Apart(const VkPhysicalDeviceVulkan13Features& all) {
#define ONE(name, type, ...) add(name##_, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_##type##_FEATURES, {__VA_ARGS__})
        ONE(robust, IMAGE_ROBUSTNESS, all.robustImageAccess);
        ONE(block, INLINE_UNIFORM_BLOCK, all.inlineUniformBlock, all.descriptorBindingInlineUniformBlockUpdateAfterBind);
        ONE(cache, PIPELINE_CREATION_CACHE_CONTROL, all.pipelineCreationCacheControl);
        ONE(data, PRIVATE_DATA, all.privateData);
        ONE(demote, SHADER_DEMOTE_TO_HELPER_INVOCATION, all.shaderDemoteToHelperInvocation);
        ONE(terminate, SHADER_TERMINATE_INVOCATION, all.shaderTerminateInvocation);
        ONE(subgroups, SUBGROUP_SIZE_CONTROL, all.subgroupSizeControl, all.computeFullSubgroups);
        ONE(synchronization, SYNCHRONIZATION_2, all.synchronization2);
        ONE(astc, TEXTURE_COMPRESSION_ASTC_HDR, all.textureCompressionASTC_HDR);
        ONE(zero, ZERO_INITIALIZE_WORKGROUP_MEMORY, all.shaderZeroInitializeWorkgroupMemory);
        ONE(rendering, DYNAMIC_RENDERING, all.dynamicRendering);
        ONE(dot, SHADER_INTEGER_DOT_PRODUCT, all.shaderIntegerDotProduct);
        ONE(maintenance, MAINTENANCE_4, all.maintenance4);
#undef ONE
    }
    Apart(const Apart&) = delete;
    Apart& operator=(const Apart&) = delete;

    // Those with something switched on.
    std::vector<VkBaseOutStructure*> parts;

private:
    template <typename T>
    void add(T& one, VkStructureType type, std::initializer_list<VkBool32> switches) {
        static_assert(sizeof(T) >= sizeof(VkBaseOutStructure) + sizeof(VkBool32));
        one = {type};
        std::copy(switches.begin(), switches.end(), reinterpret_cast<VkBool32*>(reinterpret_cast<VkBaseOutStructure*>(&one) + 1));
        if (std::count(switches.begin(), switches.end(), VK_TRUE)) parts.push_back(reinterpret_cast<VkBaseOutStructure*>(&one));
    }

    VkPhysicalDeviceImageRobustnessFeatures robust_;
    VkPhysicalDeviceInlineUniformBlockFeatures block_;
    VkPhysicalDevicePipelineCreationCacheControlFeatures cache_;
    VkPhysicalDevicePrivateDataFeatures data_;
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures demote_;
    VkPhysicalDeviceShaderTerminateInvocationFeatures terminate_;
    VkPhysicalDeviceSubgroupSizeControlFeatures subgroups_;
    VkPhysicalDeviceSynchronization2Features synchronization_;
    VkPhysicalDeviceTextureCompressionASTCHDRFeatures astc_;
    VkPhysicalDeviceZeroInitializeWorkgroupMemoryFeatures zero_;
    VkPhysicalDeviceDynamicRenderingFeatures rendering_;
    VkPhysicalDeviceShaderIntegerDotProductFeatures dot_;
    VkPhysicalDeviceMaintenance4Features maintenance_;
};

// Makes a device for a driver that refused to, although it had said that it can do all that was asked for. It does not tell what
// it did not like, so each extension, each structure and, where one is refused, each of its switches is tried after the other.
// What remains is the most that it takes. [make] tries to make a device, [end] takes one down again. [told] gets what was left
// out: the name of an extension; the number of a structure's type, and of the switch in it from 0 on; or "53 in parts", which
// leaves nothing out. "everything" means that it does not even make a device with nothing in it. A program does not learn of
// all this, so it is for measuring only.
template <typename Make, typename End>
VkResult makeWithLess(const VkDeviceCreateInfo& info, Make make, End end, VkDevice* out, std::string& told) {
    std::vector<VkBaseOutStructure*> chain;
    for (auto* at = static_cast<VkBaseOutStructure*>(const_cast<void*>(info.pNext)); at; at = at->pNext) chain.push_back(at);
    const std::vector<VkBaseOutStructure*> before = chain;
    // The oldest switches can also come beside the chain. In it they are tried like all others.
    VkPhysicalDeviceFeatures2 oldest{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    if (info.pEnabledFeatures) {
        oldest.features = *info.pEnabledFeatures;
        chain.push_back(reinterpret_cast<VkBaseOutStructure*>(&oldest));
    }
    // What the others build on comes first.
    std::stable_sort(chain.begin(), chain.end(), [](auto* a, auto* b) {
        auto rank = [](auto* one) { return one->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 ? 0 : one->sType < 1000 ? 1 : 2; };
        return rank(a) < rank(b);
    });
    VkDeviceCreateInfo less = info;
    less.pNext = nullptr;
    less.pEnabledFeatures = nullptr;
    int tries = 0;
    auto works = [&] {
        VkDevice device = VK_NULL_HANDLE;
        tries++;
        const VkResult result = make(less, &device);
        if (result == VK_SUCCESS) end(device);
        return result == VK_SUCCESS;
    };
    struct alignas(8) Words { VkBool32 word[64 + 4]; };
    std::deque<Words> copies;  // which stay where they are
    std::unique_ptr<Apart> apart;
    bool any = works();
    std::vector<const char*> names;
    if (!any) {
        // Not the switches, or not only those.
        less.enabledExtensionCount = 0;
        any = works();
        for (uint32_t i = 0; i < info.enabledExtensionCount && any; i++) {
            names.push_back(info.ppEnabledExtensionNames[i]);
            less.enabledExtensionCount = static_cast<uint32_t>(names.size());
            less.ppEnabledExtensionNames = names.data();
            if (works()) continue;
            told += std::string(" ") + names.back();
            names.pop_back();
        }
        less.enabledExtensionCount = static_cast<uint32_t>(names.size());
        less.ppEnabledExtensionNames = names.data();
        if (!any) told += " everything";
    }
    VkBaseOutStructure* last = nullptr;
    auto add = [&](VkBaseOutStructure* one) {
        if (one) one->pNext = nullptr;
        if (last) last->pNext = one;
        else less.pNext = one;
    };
    for (size_t i = 0; i < chain.size() && any; i++) {
        add(chain[i]);
        if (works()) {
            last = chain[i];
            continue;
        }
        const std::string type = " " + std::to_string(chain[i]->sType);
        if (chain[i]->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES && !apart) {
            told += type + " in parts";
            apart = std::make_unique<Apart>(*reinterpret_cast<VkPhysicalDeviceVulkan13Features*>(chain[i]));
            add(nullptr);
            chain.insert(chain.begin() + std::ptrdiff_t(i) + 1, apart->parts.begin(), apart->parts.end());
            continue;
        }
        const size_t count = switchesOf(chain[i]->sType), head = sizeof(VkBaseOutStructure) / sizeof(VkBool32);
        VkBool32* const word = copies.emplace_back().word;
        memcpy(word, chain[i], sizeof(VkBaseOutStructure));
        auto* copy = reinterpret_cast<VkBaseOutStructure*>(word);
        add(copy);
        if (!count || !works()) {
            told += type;
            add(nullptr);
            continue;
        }
        const auto* wanted = reinterpret_cast<const VkBool32*>(chain[i]);
        for (size_t k = head; k < head + count; k++) {
            if (wanted[k] != VK_TRUE) continue;
            word[k] = VK_TRUE;
            if (works()) continue;
            word[k] = VK_FALSE;
            told += type + "." + std::to_string(k - head);
        }
        last = copy;
    }
    const VkResult result = make(less, out);
    told += ", after " + std::to_string(tries) + " tries";
    // The chain is the program's own.
    for (size_t i = 0; i < before.size(); i++) before[i]->pNext = i + 1 < before.size() ? before[i + 1] : nullptr;
    return result;
}

// ---- Pipelines and buffers

// Shader code that came without a module gets one until the pipeline is made.
class Modules {
public:
    explicit Modules(VkDevice device) : device_(device) {}
    Modules(const Modules&) = delete;
    Modules& operator=(const Modules&) = delete;
    ~Modules() {
        for (VkShaderModule module : made_) driver.vkDestroyShaderModule(device_, module, nullptr);
    }

    VkResult give(VkPipelineShaderStageCreateInfo& stage, Cut& cut) {
        if (stage.module) return VK_SUCCESS;
        auto* code = cut.from<VkShaderModuleCreateInfo>(&stage, VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        if (!code) return VK_SUCCESS;
        // What comes behind it belongs to the stage.
        VkShaderModuleCreateInfo alone = *code;
        alone.pNext = nullptr;
        const VkResult result = driver.vkCreateShaderModule(device_, &alone, nullptr, &stage.module);
        if (result == VK_SUCCESS) made_.push_back(stage.module);
        return result;
    }

private:
    VkDevice device_;
    std::vector<VkShaderModule> made_;
};

// Nothing was made, and the program has to see that.
inline VkResult without(VkResult result, uint32_t count, VkPipeline* out) {
    std::fill(out, out + count, VkPipeline{});
    return result;
}

// The upper half has only things that this library does not offer.
template <typename Info>
void shorten(Info& info, Cut& cut) {
    if (auto* flags = cut.from<VkPipelineCreateFlags2CreateInfoKHR>(&info, VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR))
        info.flags = static_cast<VkPipelineCreateFlags>(flags->flags);
}

inline VkResult VKAPI_CALL createGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos,
                                                   const VkAllocationCallbacks* allocator, VkPipeline* out) {
    std::vector<VkGraphicsPipelineCreateInfo> changed(infos, infos + count);
    std::vector<std::vector<VkPipelineShaderStageCreateInfo>> stages(count);
    Modules modules(device);
    Cut cut;
    for (uint32_t i = 0; i < count; i++) {
        shorten(changed[i], cut);
        if (!changed[i].stageCount) continue;
        stages[i].assign(infos[i].pStages, infos[i].pStages + infos[i].stageCount);
        for (auto& stage : stages[i]) {
            if (const VkResult result = modules.give(stage, cut); result != VK_SUCCESS) return without(result, count, out);
        }
        changed[i].pStages = stages[i].data();
    }
    return driver.vkCreateGraphicsPipelines(device, cache, count, changed.data(), allocator, out);
}

inline VkResult VKAPI_CALL createComputePipelines(VkDevice device, VkPipelineCache cache, uint32_t count, const VkComputePipelineCreateInfo* infos,
                                                  const VkAllocationCallbacks* allocator, VkPipeline* out) {
    std::vector<VkComputePipelineCreateInfo> changed(infos, infos + count);
    Modules modules(device);
    Cut cut;
    for (auto& info : changed) {
        shorten(info, cut);
        if (const VkResult result = modules.give(info.stage, cut); result != VK_SUCCESS) return without(result, count, out);
    }
    return driver.vkCreateComputePipelines(device, cache, count, changed.data(), allocator, out);
}

// Without the flags a view may be used for all that its buffer is for.
inline VkResult VKAPI_CALL createBufferView(VkDevice device, const VkBufferViewCreateInfo* info, const VkAllocationCallbacks* allocator, VkBufferView* out) {
    VkBufferViewCreateInfo changed = *info;
    Cut cut;
    cut.from<void>(&changed, VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR);
    return driver.vkCreateBufferView(device, &changed, allocator, out);
}

// Where the parts of a picture would lie that does not exist yet.
inline void VKAPI_CALL imageLayout(VkDevice device, const VkDeviceImageSubresourceInfoKHR* info, VkSubresourceLayout2KHR* out) {
    VkImage image = VK_NULL_HANDLE;
    out->subresourceLayout = {};
    if (driver.vkCreateImage(device, info->pCreateInfo, nullptr, &image) != VK_SUCCESS) return;
    driver.vkGetImageSubresourceLayout(device, image, &info->pSubresource->imageSubresource, &out->subresourceLayout);
    driver.vkDestroyImage(device, image, nullptr);
}

// ---- Commands

inline void VKAPI_CALL bindIndexBuffer(VkCommandBuffer commands, VkBuffer buffer, VkDeviceSize offset, VkDeviceSize, VkIndexType type) {
    if (buffer) driver.vkCmdBindIndexBuffer(commands, buffer, offset, type);
}

template <typename Bind>
void forEachUse(VkShaderStageFlags stages, Bind bind) {
    if (stages & VK_SHADER_STAGE_COMPUTE_BIT) bind(VK_PIPELINE_BIND_POINT_COMPUTE);
    if (stages & VK_SHADER_STAGE_ALL_GRAPHICS) bind(VK_PIPELINE_BIND_POINT_GRAPHICS);
}

inline void VKAPI_CALL bindDescriptorSets(VkCommandBuffer commands, const VkBindDescriptorSetsInfoKHR* info) {
    forEachUse(info->stageFlags, [&](VkPipelineBindPoint use) {
        driver.vkCmdBindDescriptorSets(commands, use, info->layout, info->firstSet, info->descriptorSetCount, info->pDescriptorSets,
                                       info->dynamicOffsetCount, info->pDynamicOffsets);
    });
}

inline void VKAPI_CALL setDescriptorBufferOffsets(VkCommandBuffer commands, const VkSetDescriptorBufferOffsetsInfoEXT* info) {
    forEachUse(info->stageFlags, [&](VkPipelineBindPoint use) {
        driver.vkCmdSetDescriptorBufferOffsetsEXT(commands, use, info->layout, info->firstSet, info->setCount, info->pBufferIndices, info->pOffsets);
    });
}

inline void VKAPI_CALL pushConstants(VkCommandBuffer commands, const VkPushConstantsInfoKHR* info) {
    driver.vkCmdPushConstants(commands, info->layout, info->stageFlags, info->offset, info->size, info->pValues);
}

inline void VKAPI_CALL beginRendering(VkCommandBuffer commands, const VkRenderingInfo* info) {
    std::vector<VkRenderingAttachmentInfo> colors(info->pColorAttachments, info->pColorAttachments + info->colorAttachmentCount);
    VkRenderingAttachmentInfo depth{}, stencil{};
    auto load = [](VkRenderingAttachmentInfo& one) {
        if (one.loadOp == VK_ATTACHMENT_LOAD_OP_NONE_EXT) one.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    };
    VkRenderingInfo changed = *info;
    for (auto& color : colors) load(color);
    changed.pColorAttachments = colors.data();
    if (info->pDepthAttachment) load(depth = *info->pDepthAttachment), changed.pDepthAttachment = &depth;
    if (info->pStencilAttachment) load(stencil = *info->pStencilAttachment), changed.pStencilAttachment = &stencil;
    driver.vkCmdBeginRendering(commands, &changed);
}

// ---- What to give a program that asks for a function by name, or null for the driver's own

inline PFN_vkVoidFunction ofInstance(const char* name) {
    // Always, because Wine asks before anybody has looked at what is missing.
    if (!strcmp(name, "vkGetPhysicalDeviceFeatures2") || !strcmp(name, "vkGetPhysicalDeviceFeatures2KHR")) return reinterpret_cast<PFN_vkVoidFunction>(features);
    if (!strcmp(name, "vkGetPhysicalDeviceProperties2") || !strcmp(name, "vkGetPhysicalDeviceProperties2KHR")) return reinterpret_cast<PFN_vkVoidFunction>(properties);
    if (!strcmp(name, "vkGetPhysicalDeviceQueueFamilyProperties")) return reinterpret_cast<PFN_vkVoidFunction>(families);
    if (!strcmp(name, "vkGetPhysicalDeviceQueueFamilyProperties2") || !strcmp(name, "vkGetPhysicalDeviceQueueFamilyProperties2KHR")) return reinterpret_cast<PFN_vkVoidFunction>(families2);
    if (!strcmp(name, "vkGetPhysicalDeviceFormatProperties2") || !strcmp(name, "vkGetPhysicalDeviceFormatProperties2KHR")) return reinterpret_cast<PFN_vkVoidFunction>(formats);
    return nullptr;
}

inline PFN_vkVoidFunction ofDevice(const char* name) {
    // With and without the name of who made it: some became part of Vulkan 1.3 and 1.4.
    const struct { bool lacks; const char* name; PFN_vkVoidFunction function; } all[] = {
        {missing.five, "vkCreateGraphicsPipelines", reinterpret_cast<PFN_vkVoidFunction>(createGraphicsPipelines)},
        {missing.five, "vkCreateComputePipelines", reinterpret_cast<PFN_vkVoidFunction>(createComputePipelines)},
        {missing.five, "vkCreateBufferView", reinterpret_cast<PFN_vkVoidFunction>(createBufferView)},
        {missing.five, "vkGetDeviceImageSubresourceLayout", reinterpret_cast<PFN_vkVoidFunction>(imageLayout)},
        {missing.five, "vkCmdBindIndexBuffer2", reinterpret_cast<PFN_vkVoidFunction>(bindIndexBuffer)},
        {missing.six, "vkCmdBindDescriptorSets2", reinterpret_cast<PFN_vkVoidFunction>(bindDescriptorSets)},
        {missing.six, "vkCmdSetDescriptorBufferOffsets2", reinterpret_cast<PFN_vkVoidFunction>(setDescriptorBufferOffsets)},
        {missing.six, "vkCmdPushConstants2", reinterpret_cast<PFN_vkVoidFunction>(pushConstants)},
        {missing.noneAtAll, "vkCmdBeginRendering", reinterpret_cast<PFN_vkVoidFunction>(beginRendering)},
    };
    for (auto& one : all) {
        const size_t length = strlen(one.name);
        if (one.lacks && !strncmp(name, one.name, length) && (!name[length] || !strcmp(name + length, "KHR") || !strcmp(name + length, "EXT"))) return one.function;
    }
    return nullptr;
}

}  // namespace lent
