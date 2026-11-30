// Filtres d'image en Vulkan : même shader que Direct3D (image_filter_*.hlsli, compilé en SPIR-V :
// image_filter_vk_spirv.h), même principe : la zone de l'œil est copiée dans une image de travail, puis un
// rendu plein cadre la réécrit dans l'image du jeu. Portable (essayé hors Windows sur SwiftShader).
//
// Les commandes passent par la file du jeu, seulement pendant xrReleaseSwapchainImage ou xrEndFrame, où
// la spécification OpenXR garantit que le jeu ne s'en sert pas. Jamais d'attente : si les trois jeux de
// commandes sont encore en cours, l'image n'est pas filtrée (Busy).
#pragma once

#include <cstdint>
#include <vector>

#include "image_params.h"
#include "vk_functions.h"

namespace xrpo {

class VulkanImageFilter {
  public:
    enum class Result {
        Ok,
        Busy,     // les commandes précédentes ne sont pas finies : image non filtrée cette fois
        Refused,  // format non pris en charge
        Error,    // erreur : filtres arrêtés pour la session
    };
    struct Zone {
        uint32_t slice = 0, x = 0, y = 0, width = 0, height = 0;
    };

    VulkanImageFilter() = default;
    VulkanImageFilter(const VulkanImageFilter&) = delete;
    VulkanImageFilter& operator=(const VulkanImageFilter&) = delete;
    ~VulkanImageFilter() { shutdown(); }

    bool init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device, uint32_t queueFamily,
              uint32_t queueIndex);
    void shutdown();

    // Filtre les zones d'une image du jeu (`width` x `height`, `format` de la swapchain, en
    // COLOR_ATTACHMENT_OPTIMAL comme à la libération, rendue dans cette disposition). Origine et taille
    // des zones remplies ici dans les paramètres.
    Result apply(VkImage image, VkFormat format, uint32_t width, uint32_t height, const Zone* zones, int count, const ImageFilterParams& params);
    // Attend la fin des commandes en cours (une seconde au plus).
    void waitIdle();
    // Oublie les vues sur les images du jeu (swapchain détruite : une poignée peut resservir à une autre image).
    void forgetTargets() {
        waitIdle();
        releaseTargets();
    }

    // 8 bits RGBA ou BGRA (UNORM ou sRGB) et 10 bits A2B10G10R10 ; pas les flottants (valeurs au-delà de 1).
    static bool Supported(VkFormat format);
    const char* error() const { return m_error; }

  private:
    struct Pipeline {
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkRenderPass renderPass = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    struct Target {  // vue et framebuffer d'une tranche d'une image du jeu
        VkImage image = VK_NULL_HANDLE;
        uint32_t slice = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
        uint32_t width = 0, height = 0;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };
    static constexpr int kRing = 3;
    struct Frame {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool pending = false;
    };

    bool fail(const char* what);
    const Pipeline* pipelineFor(VkFormat format);
    const Target* targetFor(VkImage image, uint32_t slice, VkFormat format, uint32_t width, uint32_t height);
    bool ensureWork(VkFormat format, uint32_t width, uint32_t height);
    void releaseWork();
    void releaseTargets();

    VkFunctions m_vk;
    bool m_ready = false;
    char m_error[160] = {};
    VkCommandPool m_pool = VK_NULL_HANDLE;
    Frame m_frames[kRing];
    int m_next = 0;
    VkShaderModule m_vs = VK_NULL_HANDLE, m_ps = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    std::vector<Pipeline> m_pipelines;
    std::vector<Target> m_targets;
    // Image de travail : copie de la zone, lue par le shader.
    VkImage m_work = VK_NULL_HANDLE;
    VkDeviceMemory m_workMemory = VK_NULL_HANDLE;
    VkImageView m_workView = VK_NULL_HANDLE;
    VkFormat m_workFormat = VK_FORMAT_UNDEFINED;
    uint32_t m_workWidth = 0, m_workHeight = 0;
    bool m_workUsed = false;  // déjà lue par un rendu (sinon : disposition UNDEFINED)
};

}  // namespace xrpo
