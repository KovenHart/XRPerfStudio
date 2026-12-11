#include "vk_timer.h"

#include <vector>

namespace xrpo {

bool VulkanGpuTimer::fail(const char* what) {
    std::snprintf(m_error, sizeof(m_error), "%s", what);
    shutdown();
    return false;
}

bool VulkanGpuTimer::init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device, uint32_t queueFamily,
                          uint32_t queueIndex) {
    shutdown();
    m_error[0] = 0;
    if (!m_vk.load(gipa, instance, physicalDevice, device, queueFamily, queueIndex, m_error, sizeof(m_error))) return false;
    const auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(instance, "vkGetPhysicalDeviceProperties"));
    const auto families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
    if (!properties || !families) return fail("proprietes de la carte illisibles");
    VkPhysicalDeviceProperties props = {};
    properties(physicalDevice, &props);
    uint32_t count = 0;
    families(physicalDevice, &count, nullptr);
    std::vector<VkQueueFamilyProperties> list(count);
    if (count) families(physicalDevice, &count, list.data());
    if (queueFamily >= count || list[queueFamily].timestampValidBits == 0 || !(props.limits.timestampPeriod > 0.f))
        return fail("pas d'horodatages sur la file du jeu");
    const uint32_t bits = list[queueFamily].timestampValidBits;
    m_mask = bits >= 64 ? ~0ull : ((1ull << bits) - 1);
    m_periodNs = props.limits.timestampPeriod;

    VkQueryPoolCreateInfo queryInfo = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = 2 * kSlots;
    if (m_vk.vkCreateQueryPool(device, &queryInfo, nullptr, &m_queries) != VK_SUCCESS) return fail("vkCreateQueryPool a echoue");
    VkCommandPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily;
    if (m_vk.vkCreateCommandPool(device, &poolInfo, nullptr, &m_pool) != VK_SUCCESS) return fail("vkCreateCommandPool a echoue");
    for (Slot& s : m_slots) {
        VkCommandBuffer cbs[2] = {};
        VkCommandBufferAllocateInfo alloc = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = m_pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 2;
        VkFenceCreateInfo fenceInfo = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (m_vk.vkAllocateCommandBuffers(device, &alloc, cbs) != VK_SUCCESS || m_vk.vkCreateFence(device, &fenceInfo, nullptr, &s.fence) != VK_SUCCESS)
            return fail("commandes de mesure non creees");
        s.beginCb = cbs[0];
        s.endCb = cbs[1];
    }
    m_write = m_read = 0;
    m_active = true;
    return true;
}

void VulkanGpuTimer::waitIdle() {
    if (!m_vk.device) return;
    for (Slot& s : m_slots) {
        if (!s.pending || !s.fence) continue;
        m_vk.vkWaitForFences(m_vk.device, 1, &s.fence, VK_TRUE, 1000000000ull);
        m_vk.vkResetFences(m_vk.device, 1, &s.fence);
        s.pending = false;
    }
}

void VulkanGpuTimer::shutdown() {
    m_active = false;
    if (!m_vk.device) return;
    waitIdle();
    for (Slot& s : m_slots) {
        if (s.fence) m_vk.vkDestroyFence(m_vk.device, s.fence, nullptr);
        s = Slot();
    }
    if (m_pool) m_vk.vkDestroyCommandPool(m_vk.device, m_pool, nullptr);  // libère aussi les commandes
    if (m_queries) m_vk.vkDestroyQueryPool(m_vk.device, m_queries, nullptr);
    m_pool = VK_NULL_HANDLE;
    m_queries = VK_NULL_HANDLE;
    m_vk = VkFunctions();
}

bool VulkanGpuTimer::record(VkCommandBuffer cb, uint32_t query, bool reset) {
    if (m_vk.vkResetCommandBuffer(cb, 0) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (m_vk.vkBeginCommandBuffer(cb, &begin) != VK_SUCCESS) return false;
    if (reset) m_vk.vkCmdResetQueryPool(cb, m_queries, query, 2);
    // Fin de pipeline : l'instant où tout le travail envoyé avant est terminé (comme EndQuery en Direct3D 12).
    m_vk.vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_queries, query);
    return m_vk.vkEndCommandBuffer(cb) == VK_SUCCESS;
}

bool VulkanGpuTimer::submit(VkCommandBuffer cb, VkFence fence) {
    VkSubmitInfo info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.commandBufferCount = cb ? 1u : 0u;
    info.pCommandBuffers = cb ? &cb : nullptr;
    std::lock_guard<std::mutex> lock(VulkanSubmitLock());
    return m_vk.vkQueueSubmit(m_vk.queue, 1, &info, fence) == VK_SUCCESS;
}

void VulkanGpuTimer::begin() {
    if (!m_active) return;
    Slot& s = m_slots[m_write];
    if (s.begun) {
        s.tainted = true;  // deuxième xrBeginFrame sans xrEndFrame : la mesure couvrirait deux images
        return;
    }
    if (s.pending) return;  // résultats pas encore relus : image non mesurée
    const uint32_t query = static_cast<uint32_t>(2 * m_write);
    if (!record(s.beginCb, query, true) || !submit(s.beginCb, VK_NULL_HANDLE)) return;
    s.begun = true;
    s.tainted = false;
}

void VulkanGpuTimer::end(double now) {
    if (!m_active) return;
    Slot& s = m_slots[m_write];
    if (!s.begun) return;
    s.begun = false;
    bool valid = !s.tainted;
    // Le début est peut-être encore sur le GPU : la fence est toujours posée derrière lui, même sans repère de fin.
    VkCommandBuffer cb = s.endCb;
    if (!record(cb, static_cast<uint32_t>(2 * m_write + 1), false)) {
        valid = false;
        cb = VK_NULL_HANDLE;
    }
    if (!submit(cb, s.fence)) {
        m_active = false;  // sans fence, impossible de savoir quand réutiliser ces commandes
        return;
    }
    s.endTime = now;
    s.valid = valid;
    s.pending = true;
    m_write = (m_write + 1) % kSlots;
}

int VulkanGpuTimer::collect(Result* out, int capacity) {
    int count = 0;
    while (m_vk.device && count < capacity) {
        Slot& s = m_slots[m_read];
        if (!s.pending || m_vk.vkGetFenceStatus(m_vk.device, s.fence) != VK_SUCCESS) break;
        m_vk.vkResetFences(m_vk.device, 1, &s.fence);
        s.pending = false;
        const uint32_t query = static_cast<uint32_t>(2 * m_read);
        m_read = (m_read + 1) % kSlots;
        if (!s.valid) continue;
        uint64_t stamps[2] = {};
        if (m_vk.vkGetQueryPoolResults(m_vk.device, m_queries, query, 2, sizeof(stamps), stamps, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
            continue;
        const uint64_t a = stamps[0] & m_mask, b = stamps[1] & m_mask;
        if (b <= a) continue;
        const double ms = static_cast<double>(b - a) * m_periodNs / 1e6;
        if (ms < 1000.0) out[count++] = {s.endTime, static_cast<float>(ms)};
    }
    return count;
}

}  // namespace xrpo
