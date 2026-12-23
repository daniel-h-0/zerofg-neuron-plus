// The queue contract used by framegen_neuron.cpp in DroidDeck c83d4bc.
#pragma once
#define VKP_QUEUE_FRAMES 6
int vkp_queue_supported(void);
int vkp_pass_can_queue(void);
VkFence vkp_pass_queue(void);
