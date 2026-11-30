// Essai de VulkanUploader hors Windows, sur un pilote Vulkan logiciel (SwiftShader, livré avec Chromium) :
//   g++ -std=c++17 -I layer/src -I layer/external/vulkan tests/vk_upload_test.cpp layer/src/vk_upload.cpp -ldl -o vk_upload_test
//   VK_ICD_FILENAMES=<dossier de chrome>/vk_swiftshader_icd.json ./vk_upload_test
// Une image de swapchain simulée (64 x 48, remplie de bleu, en COLOR_ATTACHMENT_OPTIMAL comme dans OpenXR)
// reçoit un panneau de 40 x 30 ; on relit l'image : le coin copié, le reste intact, la disposition rendue.
#include <dlfcn.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "vk_upload.h"

using namespace xrpo;

#define LOAD_I(name) auto name = reinterpret_cast<PFN_##name>(gipa(instance, #name)); assert(name)
#define LOAD_D(name) auto name = reinterpret_cast<PFN_##name>(gdpa(device, #name)); assert(name)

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
    LOAD_I(vkGetDeviceProcAddr); LOAD_I(vkGetPhysicalDeviceMemoryProperties); LOAD_I(vkGetPhysicalDeviceProperties);
    uint32_t n = 1;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    vkEnumeratePhysicalDevices(instance, &n, &phys);
    assert(phys);
    VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(phys, &pp);
    std::printf("pilote : %s\n", pp.deviceName);
    uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qf(qn); vkGetPhysicalDeviceQueueFamilyProperties(phys, &qn, qf.data());
    uint32_t family = 0; while (family < qn && !(qf[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    assert(family < qn);
    float prio = 1.f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qci.queueFamilyIndex = family; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    VkDevice device = VK_NULL_HANDLE;
    assert(vkCreateDevice(phys, &dci, nullptr, &device) == VK_SUCCESS);
    auto gdpa = vkGetDeviceProcAddr;
    LOAD_D(vkCreateImage); LOAD_D(vkGetImageMemoryRequirements); LOAD_D(vkAllocateMemory); LOAD_D(vkBindImageMemory);
    LOAD_D(vkCreateCommandPool); LOAD_D(vkAllocateCommandBuffers); LOAD_D(vkBeginCommandBuffer); LOAD_D(vkEndCommandBuffer);
    LOAD_D(vkCmdPipelineBarrier); LOAD_D(vkCmdClearColorImage); LOAD_D(vkCmdCopyImageToBuffer); LOAD_D(vkQueueSubmit);
    LOAD_D(vkQueueWaitIdle); LOAD_D(vkGetDeviceQueue); LOAD_D(vkCreateBuffer); LOAD_D(vkGetBufferMemoryRequirements);
    LOAD_D(vkBindBufferMemory); LOAD_D(vkMapMemory); LOAD_D(vkResetCommandBuffer); LOAD_D(vkDestroyDevice);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    auto memType = [&](uint32_t bits, VkMemoryPropertyFlags f) { for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & f) == f) return i; assert(false); return 0u; };

    // Image de « swapchain » 64 x 48.
    const int W = 64, H = 48;
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM; ii.extent = {W, H, 1}; ii.mipLevels = 1; ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImage image; assert(vkCreateImage(device, &ii, nullptr, &image) == VK_SUCCESS);
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(device, image, &mr);
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize = mr.size; mai.memoryTypeIndex = memType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory imem; assert(vkAllocateMemory(device, &mai, nullptr, &imem) == VK_SUCCESS); vkBindImageMemory(device, image, imem, 0);

    // Tampon de relecture.
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = W * H * 4; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer rb; assert(vkCreateBuffer(device, &bi, nullptr, &rb) == VK_SUCCESS);
    vkGetBufferMemoryRequirements(device, rb, &mr);
    mai.allocationSize = mr.size; mai.memoryTypeIndex = memType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory rmem; assert(vkAllocateMemory(device, &mai, nullptr, &rmem) == VK_SUCCESS); vkBindBufferMemory(device, rb, rmem, 0);
    uint8_t* readback = nullptr; vkMapMemory(device, rmem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&readback));

    VkQueue queue; vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = family;
    VkCommandPool pool; vkCreateCommandPool(device, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; cai.commandPool = pool; cai.commandBufferCount = 1;
    VkCommandBuffer cb; vkAllocateCommandBuffers(device, &cai, &cb);
    auto barrier = [&](VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.oldLayout = from; b.newLayout = to; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = image; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    };
    auto run = [&](auto record) {
        vkResetCommandBuffer(cb, 0);
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; vkBeginCommandBuffer(cb, &cbi);
        record(); vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
        assert(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS); vkQueueWaitIdle(queue);
    };
    // Comme une image de swapchain OpenXR : remplie (bleu) puis en COLOR_ATTACHMENT_OPTIMAL.
    run([&] {
        barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue blue = {}; blue.float32[2] = 1.f; blue.float32[3] = 1.f;
        VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blue, 1, &range);
        barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    });

    // Copie d'un « panneau » de 40 x 30 : chaque pixel a une valeur propre.
    const int PW = 40, PH = 30;
    std::vector<uint8_t> panel(PW * PH * 4);
    for (int y = 0; y < PH; ++y) for (int x = 0; x < PW; ++x) { uint8_t* p = &panel[(y * PW + x) * 4]; p[0] = uint8_t(x * 6); p[1] = uint8_t(y * 8); p[2] = uint8_t(x + y); p[3] = 200; }

    VulkanUploader up;
    assert(up.init(gipa, instance, phys, device, family, 0));
    assert(up.upload(0, image, panel.data(), PW, PH) == VulkanUploader::Result::Ok);
    // Tant que le GPU n'a pas fini, le même slot répond « occupé » ; l'autre slot reste libre.
    for (int i = 0; i < 2000 && up.busy(0); ++i) usleep(1000);  // 2 s au plus
    assert(!up.busy(0));
    assert(!up.busy(1));
    // Deuxième copie, plus petite, sur le même slot (le tampon n'est pas réalloué).
    std::vector<uint8_t> small(8 * 4 * 4, 0xAB);
    assert(up.upload(0, image, small.data(), 8, 4) == VulkanUploader::Result::Ok);
    up.waitIdle();
    assert(!up.busy(0));

    // Relecture : l'image est rendue en COLOR_ATTACHMENT_OPTIMAL par upload ; on la passe en source de copie.
    run([&] {
        barrier(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy r = {}; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.imageExtent = {W, H, 1};
        vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb, 1, &r);
    });
    int bad = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const uint8_t* got = readback + (y * W + x) * 4;
            uint8_t want[4];
            if (x < 8 && y < 4) { want[0] = want[1] = want[2] = want[3] = 0xAB; }
            else if (x < PW && y < PH) std::memcpy(want, &panel[(y * PW + x) * 4], 4);
            else { want[0] = 0; want[1] = 0; want[2] = 255; want[3] = 255; }
            if (std::memcmp(got, want, 4) != 0 && bad++ < 5)
                std::printf("pixel %d,%d : %u %u %u %u au lieu de %u %u %u %u\n", x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
        }
    assert(bad == 0);
    uint8_t luid[8];
    std::printf("LUID %s\n", up.deviceLuid(luid) ? "connu" : "inconnu (normal hors Windows)");
    up.shutdown();
    vkDestroyDevice(device, nullptr);
    std::printf("tests de la copie Vulkan : OK\n");
    return 0;
}
