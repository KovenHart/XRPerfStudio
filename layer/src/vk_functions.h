// Fonctions Vulkan du périphérique du jeu, chargées à la main (VK_NO_PROTOTYPES) pour les filtres d'image
// et la copie vidéo. Portable (aucun en-tête Windows) ; la copie du panneau a son propre jeu (vk_upload.h).
#pragma once

#include <cstdint>
#include <cstdio>
#include <mutex>

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

namespace xrpo {

// Une file Vulkan ne supporte pas deux envois simultanés : tous nos envois sur la file du jeu (panneau,
// filtres, vidéo, mesure du temps GPU) passent par ce verrou, quel que soit le fil d'exécution.
inline std::mutex& VulkanSubmitLock() {
    static std::mutex lock;
    return lock;
}

// X(nom) : fonctions du périphérique ; toutes obligatoires.
#define XRPO_VK_DEVICE_FUNCTIONS(X)                                                                   \
    X(vkGetDeviceQueue) X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers)    \
    X(vkFreeCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkResetCommandBuffer)     \
    X(vkCmdPipelineBarrier) X(vkCmdCopyImage) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass)           \
    X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdSetViewport)         \
    X(vkCmdSetScissor) X(vkCmdDraw) X(vkQueueSubmit) X(vkCreateFence) X(vkDestroyFence)               \
    X(vkGetFenceStatus) X(vkResetFences) X(vkWaitForFences) X(vkCreateImage) X(vkDestroyImage)        \
    X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory)          \
    X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateFramebuffer) X(vkDestroyFramebuffer)         \
    X(vkCreateRenderPass) X(vkDestroyRenderPass) X(vkCreateShaderModule) X(vkDestroyShaderModule)     \
    X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines)                 \
    X(vkDestroyPipeline) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)               \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets)                  \
    X(vkUpdateDescriptorSets) X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkCmdResetQueryPool)        \
    X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults)

struct VkFunctions {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    VkPhysicalDeviceMemoryProperties memory = {};
    PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr = nullptr;
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
#define XRPO_VK_MEMBER(name) PFN_##name name = nullptr;
    XRPO_VK_DEVICE_FUNCTIONS(XRPO_VK_MEMBER)
#undef XRPO_VK_MEMBER

    // Charge tout ; false (et `error` rempli) si une fonction manque.
    bool load(PFN_vkGetInstanceProcAddr gipa, VkInstance inst, VkPhysicalDevice phys, VkDevice dev, uint32_t family, uint32_t queueIndex,
              char* error, size_t errorSize) {
        if (!gipa || !inst || !phys || !dev) {
            std::snprintf(error, errorSize, "liaison Vulkan incomplete");
            return false;
        }
        vkGetInstanceProcAddr = gipa;
        instance = inst;
        physicalDevice = phys;
        device = dev;
        queueFamily = family;
        vkGetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(inst, "vkGetDeviceProcAddr"));
        const auto memoryProperties =
            reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa(inst, "vkGetPhysicalDeviceMemoryProperties"));
        if (!vkGetDeviceProcAddr || !memoryProperties) {
            std::snprintf(error, errorSize, "vkGetDeviceProcAddr introuvable");
            return false;
        }
        memoryProperties(phys, &memory);
#define XRPO_VK_LOAD(name)                                                              \
    name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(dev, #name));               \
    if (!name) {                                                                        \
        std::snprintf(error, errorSize, "%s introuvable", #name);                       \
        return false;                                                                   \
    }
        XRPO_VK_DEVICE_FUNCTIONS(XRPO_VK_LOAD)
#undef XRPO_VK_LOAD
        vkGetDeviceQueue(dev, family, queueIndex, &queue);
        if (!queue) {
            std::snprintf(error, errorSize, "file Vulkan du jeu introuvable");
            return false;
        }
        return true;
    }

    // Fonction facultative du périphérique (extension) : nullptr si absente.
    template <typename Fn>
    Fn optional(const char* name) const {
        return vkGetDeviceProcAddr ? reinterpret_cast<Fn>(vkGetDeviceProcAddr(device, name)) : nullptr;
    }

    int memoryType(uint32_t typeBits, VkMemoryPropertyFlags wanted) const {
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
            if ((typeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) return static_cast<int>(i);
        return -1;
    }
};

}  // namespace xrpo
