#include "vk_video.h"

namespace xrpo {

bool VulkanVideoCopier::fail(const char* what) {
    std::snprintf(m_error, sizeof(m_error), "%s", what);
    return false;
}

bool VulkanVideoCopier::init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device, uint32_t queueFamily,
                             uint32_t queueIndex, int slots, bool external) {
    shutdown();
    m_error[0] = 0;
    if (slots <= 0 || slots > kMaxSlots) return fail("nombre de slots invalide");
    if (!m_vk.load(gipa, instance, physicalDevice, device, queueFamily, queueIndex, m_error, sizeof(m_error))) return false;
    m_external = external;
    m_slots = slots;
    VkCommandPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily;
    if (m_vk.vkCreateCommandPool(device, &poolInfo, nullptr, &m_pool) != VK_SUCCESS) return fail("vkCreateCommandPool a echoue");
    for (int i = 0; i < slots; ++i) {
        VkCommandBufferAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocInfo.commandPool = m_pool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        VkFenceCreateInfo fenceInfo = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (m_vk.vkAllocateCommandBuffers(device, &allocInfo, &m_commands[i]) != VK_SUCCESS ||
            m_vk.vkCreateFence(device, &fenceInfo, nullptr, &m_fences[i]) != VK_SUCCESS)
            return fail("commandes Vulkan de la video non creees");
    }
    return true;
}

void VulkanVideoCopier::waitIdle() {
    if (!m_vk.device) return;
    for (int i = 0; i < m_slots; ++i) {
        if (!m_pending[i]) continue;
        m_vk.vkWaitForFences(m_vk.device, 1, &m_fences[i], VK_TRUE, 1000000000ull);
        m_vk.vkResetFences(m_vk.device, 1, &m_fences[i]);
        m_pending[i] = false;
    }
}

void VulkanVideoCopier::shutdown() {
    if (!m_vk.device) return;
    waitIdle();
    for (int i = 0; i < m_slots; ++i) {
        if (m_fences[i]) m_vk.vkDestroyFence(m_vk.device, m_fences[i], nullptr);
        if (m_commands[i]) m_vk.vkFreeCommandBuffers(m_vk.device, m_pool, 1, &m_commands[i]);
        m_fences[i] = VK_NULL_HANDLE;
        m_commands[i] = VK_NULL_HANDLE;
        m_pending[i] = false;
    }
    if (m_pool) m_vk.vkDestroyCommandPool(m_vk.device, m_pool, nullptr);
    m_pool = VK_NULL_HANDLE;
    m_slots = 0;
    m_vk = VkFunctions();
}

bool VulkanVideoCopier::done(int slot) {
    if (slot < 0 || slot >= m_slots) return false;
    if (!m_pending[slot]) return true;
    if (m_vk.vkGetFenceStatus(m_vk.device, m_fences[slot]) == VK_NOT_READY) return false;
    m_vk.vkResetFences(m_vk.device, 1, &m_fences[slot]);
    m_pending[slot] = false;
    return true;
}

bool VulkanVideoCopier::copy(int slot, const Copy* copies, int count) {
    if (!m_vk.device || slot < 0 || slot >= m_slots || !copies || count <= 0) return false;
    if (!done(slot)) return false;
    VkCommandBuffer cb = m_commands[slot];
    if (m_vk.vkResetCommandBuffer(cb, 0) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (m_vk.vkBeginCommandBuffer(cb, &begin) != VK_SUCCESS) return false;
    for (int i = 0; i < count; ++i) {
        const Copy& c = copies[i];
        if (!c.source || !c.target || c.width == 0 || c.height == 0) {
            m_vk.vkEndCommandBuffer(cb);
            return false;
        }
        // Source : la tranche passe en source de copie ; cible : réécrite entièrement (UNDEFINED).
        VkImageMemoryBarrier barriers[2] = {{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}, {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}};
        barriers[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barriers[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barriers[0].srcQueueFamilyIndex = barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[0].image = c.source;
        barriers[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, c.slice, 1};
        barriers[1].srcAccessMask = 0;
        barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barriers[1].srcQueueFamilyIndex = barriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[1].image = c.target;
        barriers[1].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        m_vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
        VkImageCopy region = {};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, c.slice, 1};
        region.srcOffset = {static_cast<int32_t>(c.x), static_cast<int32_t>(c.y), 0};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {c.width, c.height, 1};
        m_vk.vkCmdCopyImage(cb, c.source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        // Retour : source en COLOR_ATTACHMENT_OPTIMAL ; cible en GENERAL, cédée à Direct3D 11 si partagée.
        barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barriers[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barriers[1].dstAccessMask = 0;
        barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barriers[1].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        if (m_external) {
            barriers[1].srcQueueFamilyIndex = m_vk.queueFamily;
            barriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
        }
        m_vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                                  nullptr, 0, nullptr, 2, barriers);
    }
    if (m_vk.vkEndCommandBuffer(cb) != VK_SUCCESS) return false;
    VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cb;
    {
        std::lock_guard<std::mutex> lock(VulkanSubmitLock());
        if (m_vk.vkQueueSubmit(m_vk.queue, 1, &submit, m_fences[slot]) != VK_SUCCESS) return false;
    }
    m_pending[slot] = true;
    return true;
}

}  // namespace xrpo
