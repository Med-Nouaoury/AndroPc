// Lets the graphics chip work out one color for two or four pixels of a game's solid things, which saves work in heavy games.
//
// Edges keep every pixel, because the chip still decides for each pixel what covers it. Only things that write their depth
// are drawn this way: text, menus, glass, smoke and effects over the whole picture do not, and stay as fine as they were.
// So do shadow maps, which have no colors to save on.
//
// DXVK says for every draw whether depth is written, in the command buffer. Others, like VKD3D-Proton, fix it in the pipeline.
// In both cases the size is only decided while commands are recorded, so the app can change it from one picture to the next.
#pragma once

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "live.h"

namespace lighter {

#define LIGHTER_FUNCTIONS(F)                                                                         \
    F(vkCreateGraphicsPipelines) F(vkBeginCommandBuffer) F(vkCmdBeginRendering) F(vkCmdSetDepthWriteEnable) \
    F(vkCmdSetFragmentShadingRateKHR) F(vkCmdBindPipeline) F(vkDestroyPipeline)

// The driver's own functions.
inline struct {
#define F(name) PFN_##name name;
    LIGHTER_FUNCTIONS(F)
#undef F
} driver;

// The least that the player wants, from ANDROPC_SHADING: 2x1, 2x2, or live when only the app decides. -1 for not at all.
inline int chosen() {
    static const int size = [] {
        const char* text = getenv("ANDROPC_SHADING");
        if (!text) return -1;
        return !strcmp(text, "2x1") ? 1 : !strcmp(text, "2x2") ? 2 : !strcmp(text, "live") ? 0 : -1;
    }();
    return size;
}

inline bool wanted() { return chosen() >= 0; }

// How many pixels get one color now. Every graphics chip that can do this at all can do 2x1 and 2x2.
inline VkExtent2D asked() {
    const int now = static_cast<int>(live::orders().shading.load(std::memory_order_relaxed));
    const int size = now > chosen() ? now : chosen();
    return {size >= 1 ? 2u : 1u, size >= 2 ? 2u : 1u};
}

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
    int coarse;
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

// Copies of what pipelines are made from, with the size left open.
class Opened {
public:
    explicit Opened(uint32_t count, const VkGraphicsPipelineCreateInfo* infos) : infos_(infos, infos + count) {}

    VkGraphicsPipelineCreateInfo& operator[](size_t i) { return infos_[i]; }
    const VkGraphicsPipelineCreateInfo* data() const { return infos_.data(); }

    void open(VkGraphicsPipelineCreateInfo& info) {
        auto& all = names_.emplace_back();
        auto& state = states_.emplace_back(VkPipelineDynamicStateCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO});
        if (info.pDynamicState) {
            state = *info.pDynamicState;
            all.assign(state.pDynamicStates, state.pDynamicStates + state.dynamicStateCount);
        }
        all.push_back(VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR);
        state.dynamicStateCount = static_cast<uint32_t>(all.size());
        state.pDynamicStates = all.data();
        info.pDynamicState = &state;
    }

private:
    std::vector<VkGraphicsPipelineCreateInfo> infos_;
    std::deque<VkPipelineDynamicStateCreateInfo> states_;
    std::deque<std::vector<VkDynamicState>> names_;
};

// For DXVK: the command buffer says how fine to draw.
inline VkResult VKAPI_CALL createChanging(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos,
                                          const VkAllocationCallbacks* allocator, VkPipeline* out) {
    Opened changed(count, infos);
    for (uint32_t i = 0; i < count; i++) {
        // One that is put together from parts takes this from them.
        if (infos[i].stageCount) changed.open(changed[i]);
    }
    return driver.vkCreateGraphicsPipelines(device, cache, count, changed.data(), allocator, out);
}

// The pipelines that draw solid things. Games choose one thousands of times for a picture, from several threads, so looking
// one up takes no lock. A full table only means that further pipelines are left as they are.
class Pipelines {
public:
    bool add(VkPipeline pipeline) {
        if (count_.load(std::memory_order_relaxed) > kSize / 2) return false;
        for (size_t at = start(pipeline);; at = (at + 1) % kSize) {
            uint64_t seen = slots_[at].load(std::memory_order_relaxed);
            if (seen == kEmpty || seen == kGone) {
                if (!slots_[at].compare_exchange_strong(seen, key(pipeline), std::memory_order_release)) {
                    at = (at + kSize - 1) % kSize;  // another thread took it, so look again
                    continue;
                }
                if (seen == kEmpty) count_.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
        }
    }

    bool has(VkPipeline pipeline) const { return find(pipeline) < kSize; }

    void remove(VkPipeline pipeline) {
        if (size_t at = find(pipeline); at < kSize) slots_[at].store(kGone, std::memory_order_release);
    }

private:
    static constexpr size_t kSize = 1 << 16;
    static constexpr uint64_t kEmpty = 0, kGone = 1;

    static uint64_t key(VkPipeline pipeline) { return (uint64_t)pipeline; }
    static size_t start(VkPipeline pipeline) { return (key(pipeline) * 0x9E3779B97F4A7C15ull) >> 48; }

    size_t find(VkPipeline pipeline) const {
        for (size_t at = start(pipeline);; at = (at + 1) % kSize) {
            uint64_t seen = slots_[at].load(std::memory_order_acquire);
            if (seen == key(pipeline)) return at;
            if (seen == kEmpty) return kSize;
        }
    }

    std::atomic<uint64_t> slots_[kSize] = {};
    std::atomic<size_t> count_{0};
};

inline Pipelines solid;

inline bool drawsSolid(const VkGraphicsPipelineCreateInfo& info) {
    if (info.flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR) return false;
    for (auto* more = static_cast<const VkBaseInStructure*>(info.pNext); more; more = more->pNext) {
        if (more->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR || more->sType == VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT ||
            more->sType == VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR) {
            return false;
        }
    }
    const auto* depth = info.pDepthStencilState;
    // VKD3D-Proton can still turn writing off, for a depth buffer that is only read. The pipeline says what the game wants.
    if (!depth || !depth->depthTestEnable || !depth->depthWriteEnable || has(info.pDynamicState, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE)) return false;
    return info.pColorBlendState && info.pColorBlendState->attachmentCount;
}

// For everything else: pipelines made for writing depth are remembered.
inline VkResult VKAPI_CALL createKnown(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos,
                                       const VkAllocationCallbacks* allocator, VkPipeline* out) {
    Opened changed(count, infos);
    std::vector<bool> open(count);
    for (uint32_t i = 0; i < count; i++) {
        if ((open[i] = drawsSolid(infos[i]))) changed.open(changed[i]);
    }
    VkResult result = driver.vkCreateGraphicsPipelines(device, cache, count, changed.data(), allocator, out);
    for (uint32_t i = 0; i < count; i++) {
        if (!open[i] || !out[i] || solid.add(out[i])) continue;
        // Nobody would say how fine it draws. Leave it as the program wanted it.
        driver.vkDestroyPipeline(device, out[i], allocator);
        out[i] = VK_NULL_HANDLE;
        VkResult again = driver.vkCreateGraphicsPipelines(device, cache, 1, &infos[i], allocator, &out[i]);
        if (again != VK_SUCCESS) result = again;
    }
    return result;
}

inline void VKAPI_CALL bindPipeline(VkCommandBuffer commands, VkPipelineBindPoint point, VkPipeline pipeline) {
    driver.vkCmdBindPipeline(commands, point, pipeline);
    if (point != VK_PIPELINE_BIND_POINT_GRAPHICS || !solid.has(pipeline)) return;
    const VkExtent2D size = asked();
    driver.vkCmdSetFragmentShadingRateKHR(commands, &size, kKeep);
}

inline void VKAPI_CALL destroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks* allocator) {
    // First, because the driver may give the next one the same name.
    if (pipeline) solid.remove(pipeline);
    driver.vkDestroyPipeline(device, pipeline, allocator);
}

// The function that takes the place of the driver's, or null. perDraw: the program is DXVK.
inline PFN_vkVoidFunction ours(const char* name, bool perDraw) {
    auto is = [&](const char* other) { return !strcmp(name, other); };
    if (is("vkCreateGraphicsPipelines")) return reinterpret_cast<PFN_vkVoidFunction>(perDraw ? createChanging : createKnown);
    if (!perDraw) {
        if (is("vkCmdBindPipeline")) return reinterpret_cast<PFN_vkVoidFunction>(bindPipeline);
        if (is("vkDestroyPipeline")) return reinterpret_cast<PFN_vkVoidFunction>(destroyPipeline);
        return nullptr;
    }
    if (is("vkBeginCommandBuffer")) return reinterpret_cast<PFN_vkVoidFunction>(beginCommandBuffer);
    if (is("vkCmdBeginRendering") || is("vkCmdBeginRenderingKHR")) return reinterpret_cast<PFN_vkVoidFunction>(beginRendering);
    if (is("vkCmdSetDepthWriteEnable") || is("vkCmdSetDepthWriteEnableEXT")) return reinterpret_cast<PFN_vkVoidFunction>(setDepthWriteEnable);
    return nullptr;
}

}  // namespace lighter
