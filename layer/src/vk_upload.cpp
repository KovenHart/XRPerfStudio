#include "vk_upload.h"

#include "vk_functions.h"  // VulkanSubmitLock

#include <cstdio>
#include <cstring>

namespace xrpo {

bool VulkanUploader::fail(const char* what) {
    std::snprintf(m_error, sizeof(m_error), "%s", what);
    return false;
}

bool VulkanUploader::load(PFN_vkGetInstanceProcAddr gipa, VkInstance instance) {
    m_getDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
    m_getMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa(instance, "vkGetPhysicalDeviceMemoryProperties"));
    // Facultative (Vulkan 1.1, ou l'extension de la 1.0) : seulement pour l'identifiant de la carte.
    m_getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2"));
    if (!m_getProperties2)
        m_getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2KHR"));
    if (!m_getDeviceProcAddr || !m_getMemoryProperties) return fail("vkGetDeviceProcAddr ou vkGetPhysicalDeviceMemoryProperties introuvable");

#define XRPO_VK_DEVICE(member, name)                                                         \
    member = reinterpret_cast<PFN_##name>(m_getDeviceProcAddr(m_device, #name));             \
    if (!member) return fail(#name " introuvable");
    XRPO_VK_DEVICE(m_getDeviceQueue, vkGetDeviceQueue)
    XRPO_VK_DEVICE(m_createCommandPool, vkCreateCommandPool)
    XRPO_VK_DEVICE(m_destroyCommandPool, vkDestroyCommandPool)
    XRPO_VK_DEVICE(m_allocateCommandBuffers, vkAllocateCommandBuffers)
    XRPO_VK_DEVICE(m_freeCommandBuffers, vkFreeCommandBuffers)
    XRPO_VK_DEVICE(m_beginCommandBuffer, vkBeginCommandBuffer)
    XRPO_VK_DEVICE(m_endCommandBuffer, vkEndCommandBuffer)
    XRPO_VK_DEVICE(m_resetCommandBuffer, vkResetCommandBuffer)
    XRPO_VK_DEVICE(m_cmdPipelineBarrier, vkCmdPipelineBarrier)
    XRPO_VK_DEVICE(m_cmdCopyBufferToImage, vkCmdCopyBufferToImage)
    XRPO_VK_DEVICE(m_queueSubmit, vkQueueSubmit)
    XRPO_VK_DEVICE(m_createFence, vkCreateFence)
    XRPO_VK_DEVICE(m_destroyFence, vkDestroyFence)
    XRPO_VK_DEVICE(m_getFenceStatus, vkGetFenceStatus)
    XRPO_VK_DEVICE(m_resetFences, vkResetFences)
    XRPO_VK_DEVICE(m_waitForFences, vkWaitForFences)
    XRPO_VK_DEVICE(m_createBuffer, vkCreateBuffer)
    XRPO_VK_DEVICE(m_destroyBuffer, vkDestroyBuffer)
    XRPO_VK_DEVICE(m_getBufferMemoryRequirements, vkGetBufferMemoryRequirements)
    XRPO_VK_DEVICE(m_allocateMemory, vkAllocateMemory)
    XRPO_VK_DEVICE(m_freeMemory, vkFreeMemory)
    XRPO_VK_DEVICE(m_bindBufferMemory, vkBindBufferMemory)
    XRPO_VK_DEVICE(m_mapMemory, vkMapMemory)
    XRPO_VK_DEVICE(m_unmapMemory, vkUnmapMemory)
#undef XRPO_VK_DEVICE
    return true;
}

bool VulkanUploader::init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device,
                          uint32_t queueFamilyIndex, uint32_t queueIndex) {
    shutdown();
    m_error[0] = 0;
    if (!gipa || !instance || !physicalDevice || !device) return fail("liaison Vulkan incomplete");
    m_device = device;
    if (!load(gipa, instance)) {
        m_device = VK_NULL_HANDLE;
        return false;
    }
    m_getMemoryProperties(physicalDevice, &m_memory);

    if (m_getProperties2) {
        VkPhysicalDeviceIDProperties id = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 props = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        props.pNext = &id;
        m_getProperties2(physicalDevice, &props);
        if (id.deviceLUIDValid) {
            std::memcpy(m_luid, id.deviceLUID, sizeof(m_luid));
            m_luidValid = true;
        }
    }

    m_getDeviceQueue(device, queueFamilyIndex, queueIndex, &m_queue);
    if (!m_queue) {
        m_device = VK_NULL_HANDLE;
        return fail("file Vulkan du jeu introuvable");
    }

    VkCommandPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamilyIndex;
    if (m_createCommandPool(device, &poolInfo, nullptr, &m_pool) != VK_SUCCESS) {
        m_device = VK_NULL_HANDLE;
        return fail("vkCreateCommandPool a echoue");
    }
    for (Slot& slot : m_slots) {
        VkCommandBufferAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocInfo.commandPool = m_pool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        VkFenceCreateInfo fenceInfo = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (m_allocateCommandBuffers(device, &allocInfo, &slot.commands) != VK_SUCCESS ||
            m_createFence(device, &fenceInfo, nullptr, &slot.fence) != VK_SUCCESS) {
            shutdown();
            return fail("ressources Vulkan de la copie non creees");
        }
    }
    return true;
}

void VulkanUploader::shutdown() {
    if (!m_device) return;
    waitIdle();
    for (Slot& slot : m_slots) {
        freeBuffer(slot);
        if (slot.fence) m_destroyFence(m_device, slot.fence, nullptr);
        if (slot.commands) m_freeCommandBuffers(m_device, m_pool, 1, &slot.commands);
        slot = Slot();
    }
    if (m_pool) m_destroyCommandPool(m_device, m_pool, nullptr);
    m_pool = VK_NULL_HANDLE;
    m_queue = VK_NULL_HANDLE;
    m_device = VK_NULL_HANDLE;
}

int VulkanUploader::memoryType(uint32_t typeBits, VkMemoryPropertyFlags wanted) const {
    for (uint32_t i = 0; i < m_memory.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (m_memory.memoryTypes[i].propertyFlags & wanted) == wanted) return static_cast<int>(i);
    return -1;
}

void VulkanUploader::freeBuffer(Slot& slot) {
    if (slot.mapped) m_unmapMemory(m_device, slot.memory);
    if (slot.buffer) m_destroyBuffer(m_device, slot.buffer, nullptr);
    if (slot.memory) m_freeMemory(m_device, slot.memory, nullptr);
    slot.buffer = VK_NULL_HANDLE;
    slot.memory = VK_NULL_HANDLE;
    slot.mapped = nullptr;
    slot.size = 0;
}

// Tampon intermédiaire visible du processeur, agrandi au besoin (jamais réduit).
bool VulkanUploader::ensureBuffer(Slot& slot, VkDeviceSize size) {
    if (slot.size >= size) return true;
    freeBuffer(slot);
    VkBufferCreateInfo bufferInfo = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = size;
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (m_createBuffer(m_device, &bufferInfo, nullptr, &slot.buffer) != VK_SUCCESS) return fail("vkCreateBuffer a echoue");
    VkMemoryRequirements req = {};
    m_getBufferMemoryRequirements(m_device, slot.buffer, &req);
    const int type = memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type < 0) {
        freeBuffer(slot);
        return fail("aucune memoire visible du processeur");
    }
    VkMemoryAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = req.size;
    allocInfo.memoryTypeIndex = static_cast<uint32_t>(type);
    if (m_allocateMemory(m_device, &allocInfo, nullptr, &slot.memory) != VK_SUCCESS ||
        m_bindBufferMemory(m_device, slot.buffer, slot.memory, 0) != VK_SUCCESS ||
        m_mapMemory(m_device, slot.memory, 0, VK_WHOLE_SIZE, 0, &slot.mapped) != VK_SUCCESS) {
        freeBuffer(slot);
        return fail("memoire du tampon de copie non allouee");
    }
    slot.size = size;
    return true;
}

bool VulkanUploader::busy(int slot) {
    if (!m_device || slot < 0 || slot >= kSlots) return false;
    Slot& s = m_slots[slot];
    if (!s.pending) return false;
    if (m_getFenceStatus(m_device, s.fence) == VK_NOT_READY) return true;
    m_resetFences(m_device, 1, &s.fence);
    s.pending = false;
    return false;
}

void VulkanUploader::waitIdle() {
    if (!m_device) return;
    for (Slot& s : m_slots) {
        if (!s.pending) continue;
        m_waitForFences(m_device, 1, &s.fence, VK_TRUE, 1000000000ull);
        m_resetFences(m_device, 1, &s.fence);
        s.pending = false;
    }
}

bool VulkanUploader::deviceLuid(uint8_t out[8]) const {
    if (!m_luidValid) return false;
    std::memcpy(out, m_luid, sizeof(m_luid));
    return true;
}

VulkanUploader::Result VulkanUploader::upload(int slot, VkImage image, const uint8_t* pixels, int width, int height) {
    if (!m_device || slot < 0 || slot >= kSlots || !image || !pixels || width <= 0 || height <= 0) return Result::Error;
    if (busy(slot)) return Result::Busy;
    Slot& s = m_slots[slot];
    const VkDeviceSize size = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4u;
    if (!ensureBuffer(s, size)) return Result::Error;
    std::memcpy(s.mapped, pixels, static_cast<size_t>(size));

    if (m_resetCommandBuffer(s.commands, 0) != VK_SUCCESS) return Result::Error;
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (m_beginCommandBuffer(s.commands, &begin) != VK_SUCCESS) return Result::Error;

    // Disposition des images de swapchain OpenXR : COLOR_ATTACHMENT_OPTIMAL à l'acquisition comme à la
    // libération. Passage en destination de copie le temps de la copie (le reste de l'image est conservé).
    VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    m_cmdPipelineBarrier(s.commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);

    VkBufferImageCopy region = {};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;  // lignes contiguës
    region.bufferImageHeight = 0;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    m_cmdCopyBufferToImage(s.commands, s.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    m_cmdPipelineBarrier(s.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &barrier);
    if (m_endCommandBuffer(s.commands) != VK_SUCCESS) return Result::Error;

    VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &s.commands;
    {
        std::lock_guard<std::mutex> lock(VulkanSubmitLock());
        if (m_queueSubmit(m_queue, 1, &submit, s.fence) != VK_SUCCESS) return Result::Error;
    }
    s.pending = true;
    return Result::Ok;
}

}  // namespace xrpo
