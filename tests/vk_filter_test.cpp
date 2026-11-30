// Essai des filtres d'image Vulkan (VulkanImageFilter) hors Windows, sur un pilote logiciel (SwiftShader) :
//   g++ -std=c++17 -I layer/src -I layer/external/vulkan tests/vk_filter_test.cpp layer/src/vk_filter.cpp -ldl -o vk_filter_test
//   VK_ICD_FILENAMES=<dossier de chrome>/vk_swiftshader_icd.json ./vk_filter_test
// Le shader SPIR-V (même source que Direct3D) tourne sur une vraie image ; le résultat est comparé, pixel
// par pixel, au même calcul fait en C++ (image_filter_core.hlsli avec tests/shader_shim.h). Deux cas :
// RGBA UNORM, une zone ; BGRA sRGB en tableau de deux tranches, une zone par tranche (comme un jeu
// qui rend les deux yeux dans une seule swapchain).
#include <dlfcn.h>
#include <unistd.h>

#include <cassert>
#include <cmath>
#include <cstring>
#include <vector>

#include "shader_shim.h"
namespace shader {
#include "../layer/src/image_filter_core.hlsli"
}
#include "vk_filter.h"

using namespace xrpo;

#define LOAD_I(name) auto name = reinterpret_cast<PFN_##name>(gipa(instance, #name)); assert(name)
#define LOAD_D(name) auto name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name)); assert(name)

static float SrgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

int main() {
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!lib) { std::printf("libvulkan absente : essai ignore\n"); return 0; }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    if (createInstance(&ici, nullptr, &instance) != VK_SUCCESS) { std::printf("pas de pilote Vulkan : essai ignore\n"); return 0; }
    LOAD_I(vkEnumeratePhysicalDevices); LOAD_I(vkGetPhysicalDeviceQueueFamilyProperties); LOAD_I(vkCreateDevice);
    LOAD_I(vkGetDeviceProcAddr); LOAD_I(vkGetPhysicalDeviceMemoryProperties);
    uint32_t n = 1;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    vkEnumeratePhysicalDevices(instance, &n, &phys);
    uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qf(qn); vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, qf.data());
    uint32_t family = 0; while (family < qn && !(qf[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    float prio = 1.f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qci.queueFamilyIndex = family; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    VkDevice device = VK_NULL_HANDLE;
    assert(vkCreateDevice(phys, &dci, nullptr, &device) == VK_SUCCESS);
    LOAD_D(vkCreateImage); LOAD_D(vkGetImageMemoryRequirements); LOAD_D(vkAllocateMemory); LOAD_D(vkBindImageMemory);
    LOAD_D(vkCreateCommandPool); LOAD_D(vkAllocateCommandBuffers); LOAD_D(vkBeginCommandBuffer); LOAD_D(vkEndCommandBuffer);
    LOAD_D(vkCmdPipelineBarrier); LOAD_D(vkCmdCopyBufferToImage); LOAD_D(vkCmdCopyImageToBuffer); LOAD_D(vkQueueSubmit);
    LOAD_D(vkQueueWaitIdle); LOAD_D(vkGetDeviceQueue); LOAD_D(vkCreateBuffer); LOAD_D(vkGetBufferMemoryRequirements);
    LOAD_D(vkBindBufferMemory); LOAD_D(vkMapMemory); LOAD_D(vkResetCommandBuffer); LOAD_D(vkDestroyDevice);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    auto memType = [&](uint32_t bits, VkMemoryPropertyFlags f) { for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & f) == f) return i; assert(false); return 0u; };
    VkQueue queue; vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = family;
    VkCommandPool pool; vkCreateCommandPool(device, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; cai.commandPool = pool; cai.commandBufferCount = 1;
    VkCommandBuffer cb; vkAllocateCommandBuffers(device, &cai, &cb);
    auto run = [&](auto record) {
        vkResetCommandBuffer(cb, 0);
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(cb, &cbi);
        record(); vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
        assert(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS); vkQueueWaitIdle(queue);
    };

    VulkanImageFilter filter;
    if (!filter.init(gipa, instance, phys, device, family, 0)) { std::printf("init : %s\n", filter.error()); return 1; }

    // Réglages : couleurs seulement (pas de netteté ni de débandage, qui lisent le voisinage : le calcul C++
    // ci-dessous ne prend que le pixel lui-même).
    ImageSettings settings;
    settings.mode = 1;
    settings.brightness = 20;
    settings.contrast = 30;
    settings.saturation = 40;
    settings.vibrance = 20;
    settings.temperature = 10;
    settings.shadows = 15;
    const ImageFilterParams params = ImageParamsFrom(settings);

    struct Case { VkFormat format; bool bgra, srgb; uint32_t layers; };
    const Case cases[] = {{VK_FORMAT_R8G8B8A8_UNORM, false, false, 1}, {VK_FORMAT_B8G8R8A8_SRGB, true, true, 2}};
    const uint32_t W = 48, H = 32;
    for (const Case& c : cases) {
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = c.format; ii.extent = {W, H, 1}; ii.mipLevels = 1; ii.arrayLayers = c.layers;
        ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VkImage image; assert(vkCreateImage(device, &ii, nullptr, &image) == VK_SUCCESS);
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(device, image, &mr);
        VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize = mr.size; mai.memoryTypeIndex = memType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkDeviceMemory imem; assert(vkAllocateMemory(device, &mai, nullptr, &imem) == VK_SUCCESS); vkBindImageMemory(device, image, imem, 0);
        const VkDeviceSize bytes = VkDeviceSize(W) * H * 4 * c.layers;
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = bytes; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VkBuffer buf; assert(vkCreateBuffer(device, &bi, nullptr, &buf) == VK_SUCCESS);
        vkGetBufferMemoryRequirements(device, buf, &mr);
        mai.allocationSize = mr.size; mai.memoryTypeIndex = memType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkDeviceMemory bmem; assert(vkAllocateMemory(device, &mai, nullptr, &bmem) == VK_SUCCESS); vkBindBufferMemory(device, buf, bmem, 0);
        uint8_t* data = nullptr; vkMapMemory(device, bmem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&data));
        // Motif : dégradés et couleurs variées, alpha propre à chaque pixel.
        std::vector<uint8_t> original(bytes);
        for (uint32_t l = 0; l < c.layers; ++l)
            for (uint32_t y = 0; y < H; ++y)
                for (uint32_t x = 0; x < W; ++x) {
                    uint8_t* p = &original[((l * H + y) * W + x) * 4];
                    p[0] = uint8_t(20 + x * 4 + l * 30); p[1] = uint8_t(40 + y * 6); p[2] = uint8_t((x * 7 + y * 3) % 200 + 30); p[3] = uint8_t(100 + x);
                }
        std::memcpy(data, original.data(), bytes);
        auto barrier = [&](VkImageLayout from, VkImageLayout to) {
            VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            b.oldLayout = from; b.newLayout = to; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = image; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, c.layers};
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        };
        VkBufferImageCopy region = {}; region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, c.layers}; region.imageExtent = {W, H, 1};
        run([&] {
            barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            vkCmdCopyBufferToImage(cb, buf, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        });

        // Zones : tranche 0 (et 1), en retrait des bords.
        VulkanImageFilter::Zone zones[2];
        zones[0] = {0, 6, 4, 30, 20};
        zones[1] = {1, 10, 2, 24, 26};
        const int count = static_cast<int>(c.layers);
        VulkanImageFilter::Result r = filter.apply(image, c.format, W, H, zones, count, params);
        assert(r == VulkanImageFilter::Result::Ok);
        filter.waitIdle();

        run([&] {
            barrier(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &region);
        });
        int bad = 0, changed = 0;
        for (uint32_t l = 0; l < c.layers; ++l)
            for (uint32_t y = 0; y < H; ++y)
                for (uint32_t x = 0; x < W; ++x) {
                    const uint8_t* src = &original[((l * H + y) * W + x) * 4];
                    const uint8_t* got = &data[((l * H + y) * W + x) * 4];
                    const VulkanImageFilter::Zone& z = zones[l];
                    uint8_t want[4];
                    std::memcpy(want, src, 4);
                    if (x >= z.x && x < z.x + z.width && y >= z.y && y < z.y + z.height) {
                        // Comme le shader : valeurs linéaires lues (sRGB décodé), passées en gamma, filtrées, rendues en linéaire.
                        const int ri = c.bgra ? 2 : 0, bi2 = c.bgra ? 0 : 2;
                        float lin[3] = {src[ri] / 255.f, src[1] / 255.f, src[bi2] / 255.f};
                        if (c.srgb) for (float& v : lin) v = SrgbToLinear(v);
                        shader::float3 e = shader::ToGamma(shader::float3(lin[0], lin[1], lin[2]));
                        shader::float3 out = shader::FilterPixel(e, e, e, e, e, e, e, e, e, e, e, e, e, 0.f, e, e, params.sharpenMode, params.sharpenAmount,
                                                                 params.sharpenLimit, params.deband, params.hdr, params.clarity, params.black, params.white,
                                                                 params.brightness, params.contrast, params.saturation, params.vibrance, params.gammaInverse,
                                                                 params.shadows, params.temperature, params.colorblind);
                        // Écriture : sRGB ré-encode (donc on compare aux valeurs gamma) ; UNORM stocke le linéaire.
                        shader::float3 stored = c.srgb ? out : shader::ToLinear(out);
                        want[ri] = uint8_t(std::lround(std::min(1.f, std::max(0.f, stored.x)) * 255.f));
                        want[1] = uint8_t(std::lround(std::min(1.f, std::max(0.f, stored.y)) * 255.f));
                        want[bi2] = uint8_t(std::lround(std::min(1.f, std::max(0.f, stored.z)) * 255.f));
                        if (std::memcmp(src, got, 3) != 0) ++changed;
                    }
                    for (int k = 0; k < 4; ++k)
                        if (std::abs(int(got[k]) - int(want[k])) > 2) {
                            if (bad++ < 6)
                                std::printf("format %d tranche %u pixel %u,%u : %u %u %u %u au lieu de %u %u %u %u\n", int(c.format), l, x, y, got[0], got[1], got[2],
                                            got[3], want[0], want[1], want[2], want[3]);
                            break;
                        }
                }
        std::printf("format %d : %d pixels filtres, %d ecarts\n", int(c.format), changed, bad);
        assert(changed > 400 * count);
        assert(bad == 0);
    }
    // Format refusé (flottant) : rien n'est fait.
    VulkanImageFilter::Zone z = {0, 0, 0, 4, 4};
    assert(filter.apply(reinterpret_cast<VkImage>(uintptr_t(1)), VK_FORMAT_R16G16B16A16_SFLOAT, 8, 8, &z, 1, params) == VulkanImageFilter::Result::Refused);
    filter.shutdown();
    vkDestroyDevice(device, nullptr);
    std::printf("tests des filtres Vulkan : OK\n");
    return 0;
}
