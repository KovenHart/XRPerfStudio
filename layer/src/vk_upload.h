// Copie d'un tampon mémoire (le panneau, la montre, la fenêtre capturée) vers une image Vulkan de
// notre swapchain OpenXR. Partie portable de l'affichage en Vulkan (voir gfx_vulkan.cpp) : aucun
// en-tête Windows ni OpenXR, pour pouvoir l'essayer hors Windows sur un pilote logiciel.
//
// Tout passe par le périphérique et la file du jeu (ceux de la session OpenXR). D'après la
// spécification OpenXR, le jeu ne se sert pas de cette file pendant xrEndFrame, xrBeginFrame,
// l'acquisition et la libération des images : c'est là, et seulement là, que la layer y soumet.
// Les fonctions Vulkan sont chargées à la main (VK_NO_PROTOTYPES) : la layer ne dépend pas de
// vulkan-1.dll tant que le jeu ne l'utilise pas.
#pragma once

#include <cstdint>

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

namespace xrpo {

class VulkanUploader {
  public:
    static constexpr int kSlots = 2;  // comme Gfx::kSwapchains : panneau et montre, fenêtre capturée

    enum class Result {
        Ok,
        Busy,   // la copie précédente de ce slot n'est pas terminée : réessayer à l'image suivante
        Error,
    };

    VulkanUploader() = default;
    VulkanUploader(const VulkanUploader&) = delete;
    VulkanUploader& operator=(const VulkanUploader&) = delete;
    ~VulkanUploader() { shutdown(); }

    // `getInstanceProcAddr` : celle du chargeur Vulkan du jeu. Retourne false (avec `error` rempli) si
    // une fonction ou une ressource manque.
    bool init(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device,
              uint32_t queueFamilyIndex, uint32_t queueIndex);
    void shutdown();

    // Copie `width` x `height` pixels de 4 octets (lignes contiguës, déjà dans l'ordre d'octets de
    // l'image) dans le coin supérieur gauche de `image`. L'image est attendue, et rendue, dans la
    // disposition COLOR_ATTACHMENT_OPTIMAL, celle des images de swapchain OpenXR.
    Result upload(int slot, VkImage image, const uint8_t* pixels, int width, int height);
    // true tant que la copie précédente vers `slot` n'a pas été exécutée par le GPU.
    bool busy(int slot);
    // Attend la fin des copies en cours (une seconde au plus).
    void waitIdle();
    // Identifiant Windows (LUID) de la carte, s'il est connu.
    bool deviceLuid(uint8_t out[8]) const;

    const char* error() const { return m_error; }

  private:
    struct Slot {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
        VkDeviceSize size = 0;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool pending = false;
    };

    bool load(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance);
    bool ensureBuffer(Slot& slot, VkDeviceSize size);
    void freeBuffer(Slot& slot);
    int memoryType(uint32_t typeBits, VkMemoryPropertyFlags wanted) const;
    bool fail(const char* what);

    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    VkCommandPool m_pool = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties m_memory = {};
    uint8_t m_luid[8] = {};
    bool m_luidValid = false;
    Slot m_slots[kSlots];
    char m_error[160] = {};

    // Fonctions du périphérique (et deux de l'instance), chargées par init.
    PFN_vkGetDeviceProcAddr m_getDeviceProcAddr = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties m_getMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 m_getProperties2 = nullptr;
    PFN_vkGetDeviceQueue m_getDeviceQueue = nullptr;
    PFN_vkCreateCommandPool m_createCommandPool = nullptr;
    PFN_vkDestroyCommandPool m_destroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers m_allocateCommandBuffers = nullptr;
    PFN_vkFreeCommandBuffers m_freeCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer m_beginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer m_endCommandBuffer = nullptr;
    PFN_vkResetCommandBuffer m_resetCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier m_cmdPipelineBarrier = nullptr;
    PFN_vkCmdCopyBufferToImage m_cmdCopyBufferToImage = nullptr;
    PFN_vkQueueSubmit m_queueSubmit = nullptr;
    PFN_vkCreateFence m_createFence = nullptr;
    PFN_vkDestroyFence m_destroyFence = nullptr;
    PFN_vkGetFenceStatus m_getFenceStatus = nullptr;
    PFN_vkResetFences m_resetFences = nullptr;
    PFN_vkWaitForFences m_waitForFences = nullptr;
    PFN_vkCreateBuffer m_createBuffer = nullptr;
    PFN_vkDestroyBuffer m_destroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements m_getBufferMemoryRequirements = nullptr;
    PFN_vkAllocateMemory m_allocateMemory = nullptr;
    PFN_vkFreeMemory m_freeMemory = nullptr;
    PFN_vkBindBufferMemory m_bindBufferMemory = nullptr;
    PFN_vkMapMemory m_mapMemory = nullptr;
    PFN_vkUnmapMemory m_unmapMemory = nullptr;
};

}  // namespace xrpo
