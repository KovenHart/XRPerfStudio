// Filtres d'image pour Vulkan : même source que Direct3D (image_filter_core.hlsli et image_filter_entry.hlsli),
// compilée en SPIR-V par glslang (tools/build_vk_shaders.sh), résultat inclus dans image_filter_vk_spirv.h.
#define XRPO_VULKAN 1
#include "image_filter_core.hlsli"
#include "image_filter_entry.hlsli"
