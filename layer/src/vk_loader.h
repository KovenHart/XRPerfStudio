// Vulkan côté Windows : le chargeur du jeu (vulkan-1.dll, déjà chargé par le jeu ou par le runtime pour
// lui) et la conversion des poignées d'images, passées comme `void*` dans le reste de la layer.
#pragma once

#include <windows.h>

#include <cstdint>
#include <mutex>
#include <vector>

#include "xr.h"

#include <vulkan/vulkan_win32.h>  // après windows.h (types Win32)

namespace xrpo {

inline HMODULE VulkanLoaderModule() { return GetModuleHandleW(L"vulkan-1.dll"); }

inline PFN_vkGetInstanceProcAddr VulkanLoaderGipa() {
    HMODULE loader = VulkanLoaderModule();
    return loader ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(loader, "vkGetInstanceProcAddr"))) : nullptr;
}

// Fonction exportée par le chargeur (fonctions d'instance qui prennent un VkPhysicalDevice : le chargeur
// retrouve l'instance tout seul).
template <typename Fn>
Fn VulkanLoaderExport(const char* name) {
    HMODULE loader = VulkanLoaderModule();
    return loader ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(loader, name))) : nullptr;
}

#if UINTPTR_MAX > 0xFFFFFFFFu
inline VkImage AsVkImage(void* p) { return (VkImage)(uintptr_t)p; }
inline void* FromVkImage(VkImage image) { return (void*)(uintptr_t)image; }
#else
// Jeu 32 bits : une image Vulkan est un entier de 64 bits, plus grand qu'un pointeur. Le reste de la layer
// passe les images comme `void*` : on lui donne un numéro (1, 2, ...) dans une table des images vues.
namespace detail {
inline std::mutex& VkImageTableLock() {
    static std::mutex lock;
    return lock;
}
inline std::vector<VkImage>& VkImageTable() {
    static std::vector<VkImage> table;
    return table;
}
}  // namespace detail
inline void* FromVkImage(VkImage image) {
    if (!image) return nullptr;
    std::lock_guard<std::mutex> lock(detail::VkImageTableLock());
    std::vector<VkImage>& t = detail::VkImageTable();
    for (size_t i = 0; i < t.size(); ++i)
        if (t[i] == image) return (void*)(uintptr_t)(i + 1);
    if (t.size() >= 65536) return nullptr;  // garde-fou : un jeu ne crée pas autant d'images de swapchain
    t.push_back(image);
    return (void*)(uintptr_t)t.size();
}
inline VkImage AsVkImage(void* p) {
    const uintptr_t n = (uintptr_t)p;
    if (n == 0) return VK_NULL_HANDLE;
    std::lock_guard<std::mutex> lock(detail::VkImageTableLock());
    const std::vector<VkImage>& t = detail::VkImageTable();
    return n <= t.size() ? t[n - 1] : VK_NULL_HANDLE;
}
#endif

}  // namespace xrpo
