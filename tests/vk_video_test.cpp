// Essai de la copie vidéo Vulkan (VulkanVideoCopier) hors Windows, sur SwiftShader :
//   g++ -std=c++17 -I layer/src -I layer/external/vulkan tests/vk_video_test.cpp layer/src/vk_video.cpp -ldl -o vk_video_test
//   VK_ICD_FILENAMES=<dossier de chrome>/vk_swiftshader_icd.json ./vk_video_test
// Une image du jeu à deux tranches (un œil par tranche) ; deux zones copiées dans deux images de destination
// en un seul envoi ; relecture pixel par pixel ; l'image du jeu doit être intacte et rendue utilisable.
#include <dlfcn.h>
#include <unistd.h>

#include <cassert>
#include <cstring>
#include <vector>

#include "vk_video.h"

using namespace xrpo;

#define LOAD_I(name) auto name = reinterpret_cast<PFN_##name>(gipa(instance, #name)); assert(name)
#define LOAD_D(name) auto name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name)); assert(name)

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
    auto makeImage = [&](uint32_t w, uint32_t h, uint32_t layers) {
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_SRGB; ii.extent = {w, h, 1}; ii.mipLevels = 1; ii.arrayLayers = layers;
        ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VkImage image; assert(vkCreateImage(device, &ii, nullptr, &image) == VK_SUCCESS);
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(device, image, &mr);
        VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize = mr.size; mai.memoryTypeIndex = memType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkDeviceMemory mem; assert(vkAllocateMemory(device, &mai, nullptr, &mem) == VK_SUCCESS); vkBindImageMemory(device, image, mem, 0);
        return image;
    };
    const uint32_t W = 40, H = 30;
    VkImage game = makeImage(W, H, 2);
    VkImage targetA = makeImage(20, 12, 1), targetB = makeImage(15, 25, 1);
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size = W * H * 4 * 2; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer buf; assert(vkCreateBuffer(device, &bi, nullptr, &buf) == VK_SUCCESS);
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(device, buf, &mr);
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize = mr.size; mai.memoryTypeIndex = memType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory bmem; assert(vkAllocateMemory(device, &mai, nullptr, &bmem) == VK_SUCCESS); vkBindBufferMemory(device, buf, bmem, 0);
    uint8_t* data = nullptr; vkMapMemory(device, bmem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&data));
    std::vector<uint8_t> original(W * H * 4 * 2);
    for (uint32_t l = 0; l < 2; ++l) for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) {
        uint8_t* p = &original[((l * H + y) * W + x) * 4]; p[0] = uint8_t(x * 5); p[1] = uint8_t(y * 7); p[2] = uint8_t(l * 100 + 50); p[3] = 255; }
    std::memcpy(data, original.data(), original.size());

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
    auto barrier = [&](VkImage image, uint32_t layers, VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.oldLayout = from; b.newLayout = to; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = image; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    };
    VkBufferImageCopy full = {}; full.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 2}; full.imageExtent = {W, H, 1};
    run([&] {
        barrier(game, 2, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(cb, buf, game, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &full);
        barrier(game, 2, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    });

    VulkanVideoCopier copier;
    if (!copier.init(gipa, instance, phys, device, family, 0, 3, false)) { std::printf("init : %s\n", copier.error()); return 1; }
    VulkanVideoCopier::Copy copies[2];
    copies[0] = {game, 1, 7, 5, 20, 12, targetA};
    copies[1] = {game, 0, 22, 3, 15, 25, targetB};
    assert(copier.copy(1, copies, 2));
    assert(copier.fence(1) != VK_NULL_HANDLE);
    assert(!copier.copy(1, copies, 2) || true);  // slot occupé tant que non terminé : refus possible, sans erreur
    for (int i = 0; i < 2000 && !copier.done(1); ++i) usleep(1000);
    assert(copier.done(1));

    // Relecture des deux cibles (en GENERAL après la copie) et de l'image du jeu (rendue en COLOR_ATTACHMENT_OPTIMAL).
    auto check = [&](VkImage target, const VulkanVideoCopier::Copy& c) {
        VkBufferImageCopy r = {}; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; r.imageExtent = {c.width, c.height, 1};
        run([&] { vkCmdCopyImageToBuffer(cb, target, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r); });
        int bad = 0;
        for (uint32_t y = 0; y < c.height; ++y) for (uint32_t x = 0; x < c.width; ++x)
            if (std::memcmp(&data[(y * c.width + x) * 4], &original[((c.slice * H + c.y + y) * W + c.x + x) * 4], 4) != 0) ++bad;
        return bad;
    };
    assert(check(targetA, copies[0]) == 0);
    assert(check(targetB, copies[1]) == 0);
    run([&] {
        barrier(game, 2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vkCmdCopyImageToBuffer(cb, game, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &full);
    });
    assert(std::memcmp(data, original.data(), original.size()) == 0);
    copier.shutdown();
    vkDestroyDevice(device, nullptr);
    std::printf("tests de la copie video Vulkan : OK\n");
    return 0;
}
