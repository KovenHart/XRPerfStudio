// Mesure du temps GPU en Vulkan (option) : un horodatage GPU au début de l'image (xrBeginFrame) et un à
// la fin (xrEndFrame), sur la file du jeu, relus quelques images plus tard sans jamais attendre le GPU.
// Même principe qu'en Direct3D 12 (gfx_d3d12.cpp). Portable : essayé hors Windows sur SwiftShader
// (tests/vk_timer_test.cpp).
#pragma once

#include <cstdint>

#include "vk_functions.h"

namespace xrpo {

class VulkanGpuTimer {
  public:
    struct Result {
        double endTime;  // instant (CPU) passé à end()
        float gpuMs;
    };

    VulkanGpuTimer() = default;
    VulkanGpuTimer(const VulkanGpuTimer&) = delete;
    VulkanGpuTimer& operator=(const VulkanGpuTimer&) = delete;
    ~VulkanGpuTimer() { shutdown(); }

    // false si la file du jeu n'a pas d'horodatages (timestampValidBits = 0) ou en cas d'erreur.
    bool init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device, uint32_t queueFamily,
              uint32_t queueIndex);
    void shutdown();
    bool active() const { return m_active; }

    void begin();
    void end(double now);
    // Mesures terminées, de la plus ancienne à la plus récente ; jamais bloquant.
    int collect(Result* out, int capacity);
    // Plus aucun repère ; les envois en cours finissent seuls (waitIdle les attend).
    void stop() { m_active = false; }
    void waitIdle();

    const char* error() const { return m_error; }

  private:
    static constexpr int kSlots = 8;
    struct Slot {
        VkCommandBuffer beginCb = VK_NULL_HANDLE, endCb = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;  // signalée par l'envoi de fin (le début, envoyé avant, est fini aussi)
        bool begun = false, tainted = false, pending = false, valid = false;
        double endTime = 0.0;
    };
    bool fail(const char* what);
    bool record(VkCommandBuffer cb, uint32_t query, bool reset);
    bool submit(VkCommandBuffer cb, VkFence fence);

    VkFunctions m_vk;
    VkCommandPool m_pool = VK_NULL_HANDLE;
    VkQueryPool m_queries = VK_NULL_HANDLE;
    Slot m_slots[kSlots];
    int m_write = 0, m_read = 0;
    double m_periodNs = 1.0;  // durée d'un tic (timestampPeriod)
    uint64_t m_mask = ~0ull;  // bits valides des horodatages
    bool m_active = false;
    char m_error[160] = {};
};

}  // namespace xrpo
