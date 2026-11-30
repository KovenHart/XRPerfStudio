// Vulkan côté Windows : le chargeur du jeu (vulkan-1.dll, déjà chargé par le jeu ou par le runtime pour
// lui) et la conversion des poignées d'images, passées comme `void*` dans le reste de la layer.
#pragma once

#include <windows.h>

#include <cstdint>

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

inline VkImage AsVkImage(void* p) { return (VkImage)(uintptr_t)p; }
inline void* FromVkImage(VkImage image) { return (void*)(uintptr_t)image; }

}  // namespace xrpo
