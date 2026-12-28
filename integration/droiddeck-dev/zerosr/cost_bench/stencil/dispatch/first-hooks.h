bool crop_case=false, pure_transfer=false;
#ifndef __ANDROID__
// For branch coverage on llvmpipe, substitute only the identity seen by
// the selector. Physical feature and format queries always reach Vulkan.
int injected=1;
VKAPI_ATTR void VKAPI_CALL selected_properties(VkPhysicalDevice physical, VkPhysicalDeviceProperties2* p){
    vkGetPhysicalDeviceProperties2(physical,p);
    if(!p->pNext || static_cast<VkBaseOutStructure*>(p->pNext)->sType!=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES)
        return;
    auto* d=static_cast<VkPhysicalDeviceDriverProperties*>(p->pNext);
    if(!injected)return;
    std::strcpy(p->properties.deviceName,injected==4?"Adreno 710":"Adreno (TM) 740");
    d->driverID=injected==2?VK_DRIVER_ID_MESA_TURNIP:VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    p->properties.driverVersion=injected==2?109457507u:2150252597u-int(injected==3);
}
#endif
