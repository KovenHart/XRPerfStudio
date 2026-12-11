// Affichage en Vulkan : la copie elle-même est dans vk_upload.cpp (portable, essayée hors Windows) ;
// ici, le lien avec OpenXR (images de nos swapchains) et le chargeur Vulkan du jeu.
#include <cstring>
#include <vector>

#include "gfx.h"
#include "log.h"
#include "vk_timer.h"
#include "vk_upload.h"

namespace xrpo {

namespace {

class GfxVulkan final : public Gfx {
  public:
    bool init(const XrGraphicsBindingVulkanKHR& binding) {
        // Le chargeur Vulkan est déjà chargé par le jeu (ou par le runtime pour lui) : on prend le sien.
        HMODULE loader = GetModuleHandleW(L"vulkan-1.dll");
        if (!loader) {
            Log("Vulkan : vulkan-1.dll n'est pas charge dans le jeu.");
            return false;
        }
        const auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(loader, "vkGetInstanceProcAddr")));
        if (!m_upload.init(gipa, binding.instance, binding.physicalDevice, binding.device, binding.queueFamilyIndex, binding.queueIndex)) {
            Log("Vulkan : copie du panneau impossible (%s).", m_upload.error());
            return false;
        }
        m_gipa = gipa;
        m_binding = binding;
        m_binding.next = nullptr;
        return true;
    }

    const char* name() const override { return "Vulkan"; }
    bool vulkan() const override { return true; }

    bool enumerateImages(const NextFunctions& next, XrSwapchain swapchain, int slot) override {
        if (slot < 0 || slot >= kSwapchains) return false;
        uint32_t count = 0;
        if (XR_FAILED(next.EnumerateSwapchainImages(swapchain, 0, &count, nullptr)) || count == 0) return false;
        std::vector<XrSwapchainImageVulkanKHR> images(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
        if (XR_FAILED(next.EnumerateSwapchainImages(swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()))))
            return false;
        m_images[slot].clear();
        for (uint32_t i = 0; i < count; ++i) m_images[slot].push_back(images[i].image);
        return true;
    }

    UploadResult upload(int slot, uint32_t imageIndex, const uint8_t* pixels, int width, int height) override {
        if (slot < 0 || slot >= kSwapchains || imageIndex >= m_images[slot].size()) return UploadResult::Error;
        switch (m_upload.upload(slot, m_images[slot][imageIndex], pixels, width, height)) {
            case VulkanUploader::Result::Ok: return UploadResult::Ok;
            case VulkanUploader::Result::Busy: return UploadResult::Busy;
            default:
                if (!m_errorLogged) {
                    m_errorLogged = true;
                    Log("Vulkan : copie du panneau en echec (%s).", m_upload.error());
                }
                return UploadResult::Error;
        }
    }

    bool busy(int slot) override { return m_upload.busy(slot); }
    void waitIdle() override {
        m_upload.waitIdle();
        m_timer.waitIdle();
    }

    // Mesure du temps GPU (option) : horodatages sur la file du jeu (vk_timer.cpp).
    bool enableTiming() override {
        if (m_timer.active()) return true;
        if (!m_timer.init(m_gipa, m_binding.instance, m_binding.physicalDevice, m_binding.device, m_binding.queueFamilyIndex, m_binding.queueIndex)) {
            Log("Vulkan : mesure du temps GPU impossible (%s).", m_timer.error());
            return false;
        }
        return true;
    }
    void timingBegin() override { m_timer.begin(); }
    void timingEnd(double now) override { m_timer.end(now); }
    int timingCollect(GpuTiming* out, int capacity) override {
        VulkanGpuTimer::Result results[16];
        if (capacity > 16) capacity = 16;
        const int count = m_timer.collect(results, capacity);
        for (int i = 0; i < count; ++i) out[i] = {results[i].endTime, results[i].gpuMs};
        return count;
    }
    void stopTiming() override { m_timer.stop(); }

    bool adapterLuid(LUID& luid) override {
        uint8_t bytes[8];
        if (!m_upload.deviceLuid(bytes)) return false;
        static_assert(sizeof(LUID) == 8, "LUID");
        memcpy(&luid, bytes, sizeof(bytes));
        return true;
    }

  private:
    VulkanUploader m_upload;
    VulkanGpuTimer m_timer;
    PFN_vkGetInstanceProcAddr m_gipa = nullptr;
    XrGraphicsBindingVulkanKHR m_binding = {XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    std::vector<VkImage> m_images[kSwapchains];
    bool m_errorLogged = false;
};

}  // namespace

Gfx* CreateGfxVulkan(const XrGraphicsBindingVulkanKHR& binding) {
    auto* gfx = new GfxVulkan();
    if (!gfx->init(binding)) {
        delete gfx;
        return nullptr;
    }
    return gfx;
}

}  // namespace xrpo
