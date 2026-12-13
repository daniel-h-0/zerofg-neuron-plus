#pragma once

#include <vulkan/vulkan.h>

namespace probe {
void start(VkCommandBuffer, bool reuse, VkImage forward, VkImage reverse, uint32_t w, uint32_t h);
void plane(VkCommandBuffer, VkImage previous, VkImage current, uint32_t w, uint32_t h);
bool exchange(VkCommandBuffer);
bool finest(VkCommandBuffer, VkImage, VkImage, VkBuffer, int, bool);
void solved(VkCommandBuffer);
}  // namespace probe
