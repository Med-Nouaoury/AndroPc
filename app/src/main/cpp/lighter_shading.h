// Lets the graphics chip work out one color for two or four pixels of a game's solid things, which saves work in heavy games.
//
// Edges keep every pixel, because the chip still decides for each pixel what covers it. Only things that write their depth
// are drawn this way: text, menus, glass, smoke and effects over the whole picture do not, and stay as fine as they were.
// So do shadow maps, which have no colors to save on.
//
// DXVK says for every draw whether depth is written, in the command buffer. Others, like VKD3D-Proton, fix it in the pipeline.
#pragma once

#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace lighter {

#define LIGHTER_FUNCTIONS(F)                                                                         \
    F(vkCreateGraphicsPipelines) F(vkBeginCommandBuffer) F(vkCmdBeginRendering) F(vkCmdSetDepthWriteEnable) \
    F(vkCmdSetFragmentShadingRateKHR)

// The driver's own functions.
inline struct {
#define F(name) PFN_##name name;
    LIGHTER_FUNCTIONS(F)
#undef F
} driver;

// How many pixels get one color, from ANDROPC_SHADING, like 2x1. Every graphics chip that can do this at all can do 2x1 and 2x2.
inline VkExtent2D asked() {
    static const VkExtent2D size = [] {
        const char* text = getenv("ANDROPC_SHADING");
        if (text && !strcmp(text, "2x1")) return VkExtent2D{2, 1};
        if (text && !strcmp(text, "2x2")) return VkExtent2D{2, 2};
        return VkExtent2D{1, 1};
    }();
    return size;
}

inline bool wanted() { return asked().width > 1; }

constexpr VkFragmentShadingRateCombinerOpKHR kKeep[2] = {VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR,
                                                         VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR};

// What a command buffer is doing.
struct Recording {
    bool world = false;    // draws into colors and depth
    bool written = false;  // draws leave their depth
    int coarse = -1;       // what the driver was told last, or -1
};

inline std::mutex recordingsLock;
inline std::unordered_map<VkCommandBuffer, Recording> recordings;

template <typename Change>
void change(VkCommandBuffer commands, Change how) {
    bool coarse;
    {
        std::lock_guard<std::mutex> guard(recordingsLock);
        Recording& now = recordings[commands];
        how(now);
        coarse = now.world && now.written;
        if (now.coarse == coarse) return;
        now.coarse = coarse;
    }
    const VkExtent2D size = coarse ? asked() : VkExtent2D{1, 1};
    driver.vkCmdSetFragmentShadingRateKHR(commands, &size, kKeep);
}

inline VkResult VKAPI_CALL beginCommandBuffer(VkCommandBuffer commands, const VkCommandBufferBeginInfo* info) {
    VkResult result = driver.vkBeginCommandBuffer(commands, info);
    {
        std::lock_guard<std::mutex> guard(recordingsLock);
        recordings[commands] = {};
    }
    // Part of a picture that another command buffer began. Nothing is known about it until it says so itself.
    if (result == VK_SUCCESS && info->flags & VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT) {
        change(commands, [&](Recording& now) {
            if (!info->pInheritanceInfo) return;
            for (auto* more = static_cast<const VkBaseInStructure*>(info->pInheritanceInfo->pNext); more; more = more->pNext) {
                if (more->sType != VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO) continue;
                auto& into = *reinterpret_cast<const VkCommandBufferInheritanceRenderingInfo*>(more);
                now.world = into.colorAttachmentCount && into.depthAttachmentFormat;
            }
        });
    }
    return result;
}

inline void VKAPI_CALL beginRendering(VkCommandBuffer commands, const VkRenderingInfo* info) {
    bool colors = false;
    for (uint32_t i = 0; i < info->colorAttachmentCount; i++) colors |= info->pColorAttachments[i].imageView != VK_NULL_HANDLE;
    const bool world = colors && info->pDepthAttachment && info->pDepthAttachment->imageView;
    change(commands, [&](Recording& now) { now.world = world; });
    driver.vkCmdBeginRendering(commands, info);
}

inline void VKAPI_CALL setDepthWriteEnable(VkCommandBuffer commands, VkBool32 on) {
    driver.vkCmdSetDepthWriteEnable(commands, on);
    change(commands, [&](Recording& now) { now.written = on; });
}

inline bool has(const VkPipelineDynamicStateCreateInfo* states, VkDynamicState wanted) {
    for (uint32_t i = 0; states && i < states->dynamicStateCount; i++) {
        if (states->pDynamicStates[i] == wanted) return true;
    }
    return false;
}

// For DXVK: the command buffer says how fine to draw.
inline VkResult VKAPI_CALL createChanging(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos,
                                          const VkAllocationCallbacks* allocator, VkPipeline* out) {
    std::vector<VkGraphicsPipelineCreateInfo> changed(infos, infos + count);
    std::deque<VkPipelineDynamicStateCreateInfo> states;
    std::deque<std::vector<VkDynamicState>> names;
    for (auto& info : changed) {
        // One that is put together from parts takes this from them.
        if (!info.stageCount) continue;
        auto& all = names.emplace_back();
        auto& state = states.emplace_back(VkPipelineDynamicStateCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO});
        if (info.pDynamicState) {
            state = *info.pDynamicState;
            all.assign(state.pDynamicStates, state.pDynamicStates + state.dynamicStateCount);
        }
        all.push_back(VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR);
        state.dynamicStateCount = static_cast<uint32_t>(all.size());
        state.pDynamicStates = all.data();
        info.pDynamicState = &state;
    }
    return driver.vkCreateGraphicsPipelines(device, cache, count, changed.data(), allocator, out);
}

// For everything else: the pipeline itself says it, when it is made for writing depth.
inline VkResult VKAPI_CALL createFixed(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos,
                                       const VkAllocationCallbacks* allocator, VkPipeline* out) {
    std::vector<VkGraphicsPipelineCreateInfo> changed(infos, infos + count);
    std::deque<VkPipelineFragmentShadingRateStateCreateInfoKHR> rates;
    for (auto& info : changed) {
        bool whole = !(info.flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR);
        for (auto* more = static_cast<const VkBaseInStructure*>(info.pNext); more; more = more->pNext) {
            whole &= more->sType != VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR &&
                     more->sType != VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT &&
                     more->sType != VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
        }
        const auto* depth = info.pDepthStencilState;
        if (!whole || !depth || !depth->depthTestEnable || !depth->depthWriteEnable) continue;
        // VKD3D-Proton can still turn writing off, for a depth buffer that is only read. The pipeline says what the game wants.
        if (has(info.pDynamicState, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE)) continue;
        if (!info.pColorBlendState || !info.pColorBlendState->attachmentCount) continue;
        auto& rate = rates.emplace_back(VkPipelineFragmentShadingRateStateCreateInfoKHR{
            VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR});
        rate.pNext = info.pNext;
        rate.fragmentSize = asked();
        rate.combinerOps[0] = kKeep[0];
        rate.combinerOps[1] = kKeep[1];
        info.pNext = &rate;
    }
    return driver.vkCreateGraphicsPipelines(device, cache, count, changed.data(), allocator, out);
}

// The function that takes the place of the driver's, or null. perDraw: the program is DXVK.
inline PFN_vkVoidFunction ours(const char* name, bool perDraw) {
    auto is = [&](const char* other) { return !strcmp(name, other); };
    if (is("vkCreateGraphicsPipelines")) return reinterpret_cast<PFN_vkVoidFunction>(perDraw ? createChanging : createFixed);
    if (!perDraw) return nullptr;
    if (is("vkBeginCommandBuffer")) return reinterpret_cast<PFN_vkVoidFunction>(beginCommandBuffer);
    if (is("vkCmdBeginRendering") || is("vkCmdBeginRenderingKHR")) return reinterpret_cast<PFN_vkVoidFunction>(beginRendering);
    if (is("vkCmdSetDepthWriteEnable") || is("vkCmdSetDepthWriteEnableEXT")) return reinterpret_cast<PFN_vkVoidFunction>(setDepthWriteEnable);
    return nullptr;
}

}  // namespace lighter
