/* Run immediately before a hardware replay under the same Vulkan loader.
 * One exposed device avoids guessing which one the renderer will choose. */
#include <stdio.h>
#include <vulkan/vulkan.h>

int main(void) {
    const VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .apiVersion = VK_API_VERSION_1_2,
    };
    const VkInstanceCreateInfo create = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
    VkInstance instance;
    if (vkCreateInstance(&create, NULL, &instance) != VK_SUCCESS) {
        fputs("Vulkan instance creation failed\n", stderr);
        return 1;
    }

    uint32_t count = 1;
    VkPhysicalDevice device;
    VkResult result = vkEnumeratePhysicalDevices(instance, &count, &device);
    if (result != VK_SUCCESS || count != 1) {
        fputs("Expose one Vulkan device to the Kestrel replay\n", stderr);
        vkDestroyInstance(instance, NULL);
        return 2;
    }

    VkPhysicalDeviceDriverProperties driver = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
    };
    VkPhysicalDeviceProperties2 properties = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext = &driver,
    };
    vkGetPhysicalDeviceProperties2(device, &properties);
    vkDestroyInstance(instance, NULL);
    printf("%d\n%s\n%s\n%s\n", (int)driver.driverID, driver.driverName,
           driver.driverInfo, properties.properties.deviceName);
    return 0;
}
