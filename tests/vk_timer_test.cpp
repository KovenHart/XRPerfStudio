// Essai de la mesure du temps GPU en Vulkan (VulkanGpuTimer) hors Windows, sur SwiftShader :
//   g++ -std=c++17 -I layer/src -I layer/external/vulkan tests/vk_timer_test.cpp layer/src/vk_timer.cpp -ldl -o vk_timer_test
//   VK_ICD_FILENAMES=<dossier de chrome>/vk_swiftshader_icd.json ./vk_timer_test
// Images "du jeu" simulées : début, travail (effacement d'une grande image, plus long à chaque fois), fin ;
// les résultats arrivent dans l'ordre, sans attente ; image abandonnée (deux débuts) non mesurée ; arrêt.
#include <dlfcn.h>
#include <unistd.h>

#include <cassert>
#include <cstring>
#include <vector>

#include "vk_timer.h"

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
    LOAD_D(vkCmdPipelineBarrier); LOAD_D(vkCmdClearColorImage); LOAD_D(vkQueueSubmit); LOAD_D(vkQueueWaitIdle); LOAD_D(vkGetDeviceQueue);
    LOAD_D(vkResetCommandBuffer); LOAD_D(vkDestroyDevice);
    VkQueue queue; vkGetDeviceQueue(device, family, 0, &queue);

    if (qf[family].timestampValidBits == 0) { std::printf("pas d'horodatages sur ce pilote : essai ignore\n"); return 0; }

    // Grande image effacée par le "jeu" entre début et fin.
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM; ii.extent = {2048, 2048, 1}; ii.mipLevels = 1; ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage image; assert(vkCreateImage(device, &ii, nullptr, &image) == VK_SUCCESS);
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(device, image, &mr);
    uint32_t type = 0; while (!(mr.memoryTypeBits & (1u << type))) ++type;
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize = mr.size; mai.memoryTypeIndex = type;
    VkDeviceMemory mem; assert(vkAllocateMemory(device, &mai, nullptr, &mem) == VK_SUCCESS); vkBindImageMemory(device, image, mem, 0);
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = family;
    VkCommandPool pool; vkCreateCommandPool(device, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; cai.commandPool = pool; cai.commandBufferCount = 1;
    VkCommandBuffer cb; vkAllocateCommandBuffers(device, &cai, &cb);
    auto gameWork = [&](int clears) {
        vkResetCommandBuffer(cb, 0);
        VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkBeginCommandBuffer(cb, &bi);
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = image; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkClearColorValue color = {{0.2f, 0.4f, 0.6f, 1.f}};
        for (int i = 0; i < clears; ++i) vkCmdClearColorImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &b.subresourceRange);
        vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
        assert(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS);
    };

    VulkanGpuTimer timer;
    assert(timer.init(gipa, instance, phys, device, family, 0));
    assert(timer.active());
    VulkanGpuTimer::Result results[16];
    int total = 0;
    std::vector<VulkanGpuTimer::Result> all;
    // 6 images de plus en plus lourdes ; la 4e est abandonnée (deux débuts de suite).
    for (int frame = 0; frame < 6; ++frame) {
        timer.begin();
        if (frame == 3) timer.begin();
        gameWork(1 + frame * 4);
        timer.end(frame);
        vkQueueWaitIdle(queue);  // le "jeu" attend son image, nous jamais
        const int c = timer.collect(results, 16);
        for (int i = 0; i < c; ++i) all.push_back(results[i]);
        total += c;
    }
    for (int tries = 0; tries < 200 && total < 5; ++tries) {
        usleep(5000);
        const int c = timer.collect(results, 16);
        for (int i = 0; i < c; ++i) all.push_back(results[i]);
        total += c;
    }
    std::printf("%d mesures :", total);
    for (auto& r : all) std::printf(" [%g] %.3f ms", r.endTime, r.gpuMs);
    std::printf("\n");
    assert(total == 5);  // l'image 3 n'est pas comptée
    for (size_t i = 0; i < all.size(); ++i) {
        assert(all[i].gpuMs > 0.f && all[i].gpuMs < 1000.f);
        if (i > 0) assert(all[i].endTime > all[i - 1].endTime);
        assert(all[i].endTime != 3.0);
    }
    assert(all.back().gpuMs > all.front().gpuMs);  // plus de travail, plus de temps

    // Plus de 8 images sans relecture : les images en trop ne sont pas mesurées, rien n'est perdu ni bloqué.
    for (int frame = 10; frame < 30; ++frame) { timer.begin(); gameWork(1); timer.end(frame); }
    vkQueueWaitIdle(queue);
    int late = 0;
    for (int tries = 0; tries < 50; ++tries) { late += timer.collect(results, 16); usleep(2000); }
    assert(late == 8);
    std::printf("apres 20 images sans relecture : %d mesures (8 emplacements)\n", late);

    timer.stop();
    timer.begin(); gameWork(1); timer.end(99);
    vkQueueWaitIdle(queue);
    assert(timer.collect(results, 16) == 0);
    timer.shutdown();
    vkDestroyDevice(device, nullptr);
    std::printf("OK\n");
    return 0;
}
