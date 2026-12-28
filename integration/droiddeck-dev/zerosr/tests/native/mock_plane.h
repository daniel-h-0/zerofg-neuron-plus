// The queue tests replace DMA-BUF import with a local Vulkan image. Its
// allocation can exceed the linear file size even at the same row pitch.
// Give the mock the actual allocation. Leave the importer's size checks in
// place, including the limit on additional rows.
#pragma once

static off_t mock_plane_bytes(VkDevice dev, uint32_t w, uint32_t h, VkImageTiling tiling) {
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {w, h, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = tiling;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImage image{};
    OK(vkCreateImage(dev, &ci, nullptr, &image));
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(dev, image, &req);
    vkDestroyImage(dev, image, nullptr);
    const VkDeviceSize raw = VkDeviceSize(w) * h * 4;
    return static_cast<off_t>(req.size > raw ? req.size : raw);
}
