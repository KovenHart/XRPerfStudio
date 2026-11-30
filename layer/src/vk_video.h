// Vidéo en Vulkan, partie portable : copie de zones d'images du jeu (une tranche, niveau 0) vers des images
// de destination (les textures Direct3D 11 partagées avec l'enregistreur, importées dans Vulkan par
// video_producer.cpp), par la file du jeu, avec une fence Vulkan par slot. Essayée hors Windows sur
// SwiftShader avec des images ordinaires (tests/vk_video_test.cpp).
//
// Les images du jeu sont attendues, et rendues, en COLOR_ATTACHMENT_OPTIMAL (règle OpenXR) ; les images de
// destination sont entièrement réécrites (contenu précédent ignoré) puis rendues en GENERAL et cédées à
// l'extérieur (VK_QUEUE_FAMILY_EXTERNAL) quand `external` est vrai, pour être lues par Direct3D 11.
#pragma once

#include <cstdint>

#include "vk_functions.h"

namespace xrpo {

class VulkanVideoCopier {
  public:
    static constexpr int kMaxSlots = 8;
    struct Copy {
        VkImage source = VK_NULL_HANDLE;
        uint32_t slice = 0, x = 0, y = 0, width = 0, height = 0;
        VkImage target = VK_NULL_HANDLE;  // de la taille de la zone, copiée en haut à gauche
    };

    VulkanVideoCopier() = default;
    VulkanVideoCopier(const VulkanVideoCopier&) = delete;
    VulkanVideoCopier& operator=(const VulkanVideoCopier&) = delete;
    ~VulkanVideoCopier() { shutdown(); }

    bool init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device, uint32_t queueFamily,
              uint32_t queueIndex, int slots, bool external);
    void shutdown();
    // Copies du slot (un seul envoi). false si le slot est encore occupé ou en cas d'erreur.
    bool copy(int slot, const Copy* copies, int count);
    // Fence du dernier envoi du slot (pour l'attendre sur un autre fil) ; VK_NULL_HANDLE si aucun.
    VkFence fence(int slot) const { return slot >= 0 && slot < m_slots && m_pending[slot] ? m_fences[slot] : VK_NULL_HANDLE; }
    // true si le dernier envoi du slot est terminé (ou s'il n'y en a pas) ; remet la fence à zéro.
    bool done(int slot);
    void waitIdle();

    const VkFunctions& functions() const { return m_vk; }
    const char* error() const { return m_error; }

  private:
    bool fail(const char* what);

    VkFunctions m_vk;
    bool m_external = false;
    int m_slots = 0;
    VkCommandPool m_pool = VK_NULL_HANDLE;
    VkCommandBuffer m_commands[kMaxSlots] = {};
    VkFence m_fences[kMaxSlots] = {};
    bool m_pending[kMaxSlots] = {};
    char m_error[160] = {};
};

}  // namespace xrpo
