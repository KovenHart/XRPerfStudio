#include "vk_filter.h"

#include <cstring>

#include "image_filter_vk_spirv.h"

namespace xrpo {

bool VulkanImageFilter::fail(const char* what) {
    std::snprintf(m_error, sizeof(m_error), "%s", what);
    return false;
}

bool VulkanImageFilter::Supported(VkFormat f) {
    switch (f) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
            return true;
        default:
            return false;
    }
}

bool VulkanImageFilter::init(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device,
                             uint32_t queueFamily, uint32_t queueIndex) {
    shutdown();
    m_error[0] = 0;
    if (!m_vk.load(gipa, instance, physicalDevice, device, queueFamily, queueIndex, m_error, sizeof(m_error))) return false;
    VkDevice d = m_vk.device;

    VkCommandPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily;
    if (m_vk.vkCreateCommandPool(d, &poolInfo, nullptr, &m_pool) != VK_SUCCESS) return fail("vkCreateCommandPool a echoue");
    for (Frame& frame : m_frames) {
        VkCommandBufferAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocInfo.commandPool = m_pool;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        VkFenceCreateInfo fenceInfo = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (m_vk.vkAllocateCommandBuffers(d, &allocInfo, &frame.commands) != VK_SUCCESS ||
            m_vk.vkCreateFence(d, &fenceInfo, nullptr, &frame.fence) != VK_SUCCESS)
            return fail("commandes Vulkan des filtres non creees");
    }

    VkShaderModuleCreateInfo moduleInfo = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    moduleInfo.codeSize = sizeof(kImageFilterVsSpirv);
    moduleInfo.pCode = kImageFilterVsSpirv;
    if (m_vk.vkCreateShaderModule(d, &moduleInfo, nullptr, &m_vs) != VK_SUCCESS) return fail("shader des filtres refuse (sommets)");
    moduleInfo.codeSize = sizeof(kImageFilterPsSpirv);
    moduleInfo.pCode = kImageFilterPsSpirv;
    if (m_vk.vkCreateShaderModule(d, &moduleInfo, nullptr, &m_ps) != VK_SUCCESS) return fail("shader des filtres refuse (pixels)");

    // Ensemble 0, liaison 0 : la copie de la zone (texture lue avec Load, sans échantillonneur).
    VkDescriptorSetLayoutBinding binding = {};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo setInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = 1;
    setInfo.pBindings = &binding;
    if (m_vk.vkCreateDescriptorSetLayout(d, &setInfo, nullptr, &m_setLayout) != VK_SUCCESS) return fail("vkCreateDescriptorSetLayout a echoue");
    VkPushConstantRange range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ImageFilterParams)};
    VkPipelineLayoutCreateInfo layoutInfo = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &m_setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    if (m_vk.vkCreatePipelineLayout(d, &layoutInfo, nullptr, &m_layout) != VK_SUCCESS) return fail("vkCreatePipelineLayout a echoue");
    VkDescriptorPoolSize poolSize = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1};
    VkDescriptorPoolCreateInfo descriptorPoolInfo = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    descriptorPoolInfo.maxSets = 1;
    descriptorPoolInfo.poolSizeCount = 1;
    descriptorPoolInfo.pPoolSizes = &poolSize;
    if (m_vk.vkCreateDescriptorPool(d, &descriptorPoolInfo, nullptr, &m_descriptorPool) != VK_SUCCESS) return fail("vkCreateDescriptorPool a echoue");
    VkDescriptorSetAllocateInfo allocSet = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocSet.descriptorPool = m_descriptorPool;
    allocSet.descriptorSetCount = 1;
    allocSet.pSetLayouts = &m_setLayout;
    if (m_vk.vkAllocateDescriptorSets(d, &allocSet, &m_set) != VK_SUCCESS) return fail("vkAllocateDescriptorSets a echoue");
    m_ready = true;
    return true;
}

void VulkanImageFilter::waitIdle() {
    if (!m_vk.device) return;
    for (Frame& frame : m_frames) {
        if (!frame.pending) continue;
        m_vk.vkWaitForFences(m_vk.device, 1, &frame.fence, VK_TRUE, 1000000000ull);
        m_vk.vkResetFences(m_vk.device, 1, &frame.fence);
        frame.pending = false;
    }
}

void VulkanImageFilter::releaseTargets() {
    for (Target& t : m_targets) {
        if (t.framebuffer) m_vk.vkDestroyFramebuffer(m_vk.device, t.framebuffer, nullptr);
        if (t.view) m_vk.vkDestroyImageView(m_vk.device, t.view, nullptr);
    }
    m_targets.clear();
}

void VulkanImageFilter::releaseWork() {
    if (m_workView) m_vk.vkDestroyImageView(m_vk.device, m_workView, nullptr);
    if (m_work) m_vk.vkDestroyImage(m_vk.device, m_work, nullptr);
    if (m_workMemory) m_vk.vkFreeMemory(m_vk.device, m_workMemory, nullptr);
    m_workView = VK_NULL_HANDLE;
    m_work = VK_NULL_HANDLE;
    m_workMemory = VK_NULL_HANDLE;
    m_workFormat = VK_FORMAT_UNDEFINED;
    m_workWidth = m_workHeight = 0;
    m_workUsed = false;
}

void VulkanImageFilter::shutdown() {
    if (!m_vk.device) return;
    VkDevice d = m_vk.device;
    waitIdle();
    releaseTargets();
    releaseWork();
    for (Pipeline& p : m_pipelines) {
        if (p.pipeline) m_vk.vkDestroyPipeline(d, p.pipeline, nullptr);
        if (p.renderPass) m_vk.vkDestroyRenderPass(d, p.renderPass, nullptr);
    }
    m_pipelines.clear();
    if (m_descriptorPool) m_vk.vkDestroyDescriptorPool(d, m_descriptorPool, nullptr);
    if (m_layout) m_vk.vkDestroyPipelineLayout(d, m_layout, nullptr);
    if (m_setLayout) m_vk.vkDestroyDescriptorSetLayout(d, m_setLayout, nullptr);
    if (m_vs) m_vk.vkDestroyShaderModule(d, m_vs, nullptr);
    if (m_ps) m_vk.vkDestroyShaderModule(d, m_ps, nullptr);
    for (Frame& frame : m_frames) {
        if (frame.fence) m_vk.vkDestroyFence(d, frame.fence, nullptr);
        if (frame.commands) m_vk.vkFreeCommandBuffers(d, m_pool, 1, &frame.commands);
        frame = Frame();
    }
    if (m_pool) m_vk.vkDestroyCommandPool(d, m_pool, nullptr);
    m_pool = VK_NULL_HANDLE;
    m_descriptorPool = VK_NULL_HANDLE;
    m_set = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_setLayout = VK_NULL_HANDLE;
    m_vs = m_ps = VK_NULL_HANDLE;
    m_ready = false;
    m_vk = VkFunctions();
}

// Passe de rendu et pipeline pour le format de l'image du jeu (le contenu est conservé : LOAD).
const VulkanImageFilter::Pipeline* VulkanImageFilter::pipelineFor(VkFormat format) {
    for (const Pipeline& p : m_pipelines)
        if (p.format == format) return &p;
    Pipeline p;
    p.format = format;
    VkAttachmentDescription attachment = {};
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference reference = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &reference;
    VkRenderPassCreateInfo passInfo = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    passInfo.attachmentCount = 1;
    passInfo.pAttachments = &attachment;
    passInfo.subpassCount = 1;
    passInfo.pSubpasses = &subpass;
    if (m_vk.vkCreateRenderPass(m_vk.device, &passInfo, nullptr, &p.renderPass) != VK_SUCCESS) {
        fail("vkCreateRenderPass a echoue");
        return nullptr;
    }

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = m_vs;
    stages[0].pName = "VsFilter";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m_ps;
    stages[1].pName = "PsFilter";
    VkPipelineVertexInputStateCreateInfo vertexInput = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blendAttachment = {};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    VkGraphicsPipelineCreateInfo pipelineInfo = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &assembly;
    pipelineInfo.pViewportState = &viewport;
    pipelineInfo.pRasterizationState = &raster;
    pipelineInfo.pMultisampleState = &multisample;
    pipelineInfo.pColorBlendState = &blend;
    pipelineInfo.pDynamicState = &dynamic;
    pipelineInfo.layout = m_layout;
    pipelineInfo.renderPass = p.renderPass;
    if (m_vk.vkCreateGraphicsPipelines(m_vk.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &p.pipeline) != VK_SUCCESS) {
        m_vk.vkDestroyRenderPass(m_vk.device, p.renderPass, nullptr);
        fail("pipeline des filtres refuse");
        return nullptr;
    }
    m_pipelines.push_back(p);
    return &m_pipelines.back();
}

// Vue (une tranche, niveau 0) et framebuffer d'une image du jeu, gardés tant que l'image sert.
const VulkanImageFilter::Target* VulkanImageFilter::targetFor(VkImage image, uint32_t slice, VkFormat format, uint32_t width, uint32_t height) {
    for (const Target& t : m_targets)
        if (t.image == image && t.slice == slice && t.format == format && t.width == width && t.height == height) return &t;
    // (Au-delà de 64 vues, apply() repart de zéro avant d'enregistrer ses commandes.)
    const Pipeline* pipeline = pipelineFor(format);
    if (!pipeline) return nullptr;
    Target t;
    t.image = image;
    t.slice = slice;
    t.format = format;
    t.width = width;
    t.height = height;
    VkImageViewCreateInfo viewInfo = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, slice, 1};
    if (m_vk.vkCreateImageView(m_vk.device, &viewInfo, nullptr, &t.view) != VK_SUCCESS) {
        fail("vue de l'image du jeu refusee");
        return nullptr;
    }
    VkFramebufferCreateInfo fbInfo = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbInfo.renderPass = pipeline->renderPass;
    fbInfo.attachmentCount = 1;
    fbInfo.pAttachments = &t.view;
    fbInfo.width = width;
    fbInfo.height = height;
    fbInfo.layers = 1;
    if (m_vk.vkCreateFramebuffer(m_vk.device, &fbInfo, nullptr, &t.framebuffer) != VK_SUCCESS) {
        m_vk.vkDestroyImageView(m_vk.device, t.view, nullptr);
        fail("framebuffer refuse");
        return nullptr;
    }
    m_targets.push_back(t);
    return &m_targets.back();
}

// Image de travail au format du jeu, au moins de la taille de la zone (agrandie au besoin, jamais réduite).
bool VulkanImageFilter::ensureWork(VkFormat format, uint32_t width, uint32_t height) {
    if (m_work && m_workFormat == format && m_workWidth >= width && m_workHeight >= height) return true;
    const uint32_t w = m_work && m_workFormat == format && m_workWidth > width ? m_workWidth : width;
    const uint32_t h = m_work && m_workFormat == format && m_workHeight > height ? m_workHeight : height;
    waitIdle();
    releaseWork();
    VkImageCreateInfo imageInfo = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = format;
    imageInfo.extent = {w, h, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (m_vk.vkCreateImage(m_vk.device, &imageInfo, nullptr, &m_work) != VK_SUCCESS) return fail("image de travail refusee");
    VkMemoryRequirements req = {};
    m_vk.vkGetImageMemoryRequirements(m_vk.device, m_work, &req);
    const int type = m_vk.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = req.size;
    allocInfo.memoryTypeIndex = static_cast<uint32_t>(type < 0 ? 0 : type);
    if (type < 0 || m_vk.vkAllocateMemory(m_vk.device, &allocInfo, nullptr, &m_workMemory) != VK_SUCCESS ||
        m_vk.vkBindImageMemory(m_vk.device, m_work, m_workMemory, 0) != VK_SUCCESS) {
        releaseWork();
        return fail("memoire de l'image de travail non allouee");
    }
    VkImageViewCreateInfo viewInfo = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = m_work;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (m_vk.vkCreateImageView(m_vk.device, &viewInfo, nullptr, &m_workView) != VK_SUCCESS) {
        releaseWork();
        return fail("vue de l'image de travail refusee");
    }
    m_workFormat = format;
    m_workWidth = w;
    m_workHeight = h;
    m_workUsed = false;
    // Aucune commande en cours (waitIdle ci-dessus) : l'ensemble de descripteurs peut être réécrit.
    VkDescriptorImageInfo imageDesc = {VK_NULL_HANDLE, m_workView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = m_set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    write.pImageInfo = &imageDesc;
    m_vk.vkUpdateDescriptorSets(m_vk.device, 1, &write, 0, nullptr);
    return true;
}

VulkanImageFilter::Result VulkanImageFilter::apply(VkImage image, VkFormat format, uint32_t width, uint32_t height, const Zone* zones, int count,
                                                   const ImageFilterParams& params) {
    if (!m_ready) return Result::Error;
    if (!image || !zones || count <= 0) return Result::Error;
    if (!Supported(format)) return Result::Refused;
    // Jeu de commandes libre ? Sinon, image non filtrée (jamais d'attente).
    Frame& frame = m_frames[m_next];
    if (frame.pending) {
        if (m_vk.vkGetFenceStatus(m_vk.device, frame.fence) == VK_NOT_READY) return Result::Busy;
        m_vk.vkResetFences(m_vk.device, 1, &frame.fence);
        frame.pending = false;
    }
    uint32_t workW = 0, workH = 0;
    for (int i = 0; i < count; ++i) {
        if (zones[i].width == 0 || zones[i].height == 0 || zones[i].x + zones[i].width > width || zones[i].y + zones[i].height > height) return Result::Error;
        if (zones[i].width > workW) workW = zones[i].width;
        if (zones[i].height > workH) workH = zones[i].height;
    }
    if (!ensureWork(format, workW, workH)) return Result::Error;
    // Jeu qui recrée ses swapchains : au-delà de 64 vues, on repart de zéro (commandes finies d'abord ; pas
    // pendant l'enregistrement, qui peut déjà utiliser une vue de cette image).
    if (m_targets.size() + static_cast<size_t>(count) > 64) {
        waitIdle();
        releaseTargets();
    }
    const Pipeline* pipeline = pipelineFor(format);
    if (!pipeline) return Result::Error;

    VkCommandBuffer cb = frame.commands;
    if (m_vk.vkResetCommandBuffer(cb, 0) != VK_SUCCESS) return Result::Error;
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (m_vk.vkBeginCommandBuffer(cb, &begin) != VK_SUCCESS) return Result::Error;

    for (int i = 0; i < count; ++i) {
        const Zone& z = zones[i];
        const Target* target = targetFor(image, z.slice, format, width, height);
        if (!target) {
            m_vk.vkEndCommandBuffer(cb);
            return Result::Error;
        }
        // 1. Image du jeu (cette tranche) en source de copie ; image de travail en destination (son contenu
        //    précédent ne compte plus ; elle a pu être lue par le rendu précédent, sur la même file).
        VkImageMemoryBarrier barriers[2] = {{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}, {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}};
        barriers[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barriers[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barriers[0].srcQueueFamilyIndex = barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[0].image = image;
        barriers[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, z.slice, 1};
        barriers[1].srcAccessMask = m_workUsed ? VK_ACCESS_SHADER_READ_BIT : 0;
        barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barriers[1].srcQueueFamilyIndex = barriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[1].image = m_work;
        barriers[1].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        m_vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 2, barriers);
        VkImageCopy copy = {};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, z.slice, 1};
        copy.srcOffset = {static_cast<int32_t>(z.x), static_cast<int32_t>(z.y), 0};
        copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.extent = {z.width, z.height, 1};
        m_vk.vkCmdCopyImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_work, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        // 2. Retour : image du jeu en cible de rendu, image de travail lue par le shader.
        barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barriers[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barriers[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barriers[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        m_vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                                  nullptr, 0, nullptr, 2, barriers);
        m_workUsed = true;

        // 3. Rendu plein cadre dans la zone (fenêtre d'affichage et ciseaux = la zone).
        VkRenderPassBeginInfo pass = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass = pipeline->renderPass;
        pass.framebuffer = target->framebuffer;
        pass.renderArea.offset = {static_cast<int32_t>(z.x), static_cast<int32_t>(z.y)};
        pass.renderArea.extent = {z.width, z.height};
        m_vk.vkCmdBeginRenderPass(cb, &pass, VK_SUBPASS_CONTENTS_INLINE);
        m_vk.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
        m_vk.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &m_set, 0, nullptr);
        ImageFilterParams p = params;
        p.originX = static_cast<float>(z.x);
        p.originY = static_cast<float>(z.y);
        p.width = static_cast<float>(z.width);
        p.height = static_cast<float>(z.height);
        m_vk.vkCmdPushConstants(cb, m_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
        VkViewport viewport = {static_cast<float>(z.x), static_cast<float>(z.y), static_cast<float>(z.width), static_cast<float>(z.height), 0.f, 1.f};
        VkRect2D scissor = {{static_cast<int32_t>(z.x), static_cast<int32_t>(z.y)}, {z.width, z.height}};
        m_vk.vkCmdSetViewport(cb, 0, 1, &viewport);
        m_vk.vkCmdSetScissor(cb, 0, 1, &scissor);
        m_vk.vkCmdDraw(cb, 3, 1, 0, 0);
        m_vk.vkCmdEndRenderPass(cb);
    }
    if (m_vk.vkEndCommandBuffer(cb) != VK_SUCCESS) return Result::Error;
    VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cb;
    {
        std::lock_guard<std::mutex> lock(VulkanSubmitLock());
        if (m_vk.vkQueueSubmit(m_vk.queue, 1, &submit, frame.fence) != VK_SUCCESS) return Result::Error;
    }
    frame.pending = true;
    m_next = (m_next + 1) % kRing;
    return Result::Ok;
}

}  // namespace xrpo
