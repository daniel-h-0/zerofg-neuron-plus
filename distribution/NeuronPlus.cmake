# include(path/to/NeuronPlus.cmake) then target_link_libraries(app PRIVATE NeuronPlus::inline)
# The NDK toolchain can set CMAKE_SYSTEM_VERSION to 1 independently
# of its actual target. CMake's native Android support uses the system version.
set(_zfn_api "${CMAKE_SYSTEM_VERSION}")
if(DEFINED ANDROID_PLATFORM_LEVEL)
    set(_zfn_api "${ANDROID_PLATFORM_LEVEL}")
endif()
if(NOT ANDROID OR NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a" OR
   NOT _zfn_api MATCHES "^[0-9]+$" OR _zfn_api LESS 33)
    message(FATAL_ERROR "This client was built for Android arm64-v8a API 33 or later")
endif()
unset(_zfn_api)
if(NOT TARGET NeuronPlus::inline)
    add_library(NeuronPlus::inline STATIC IMPORTED GLOBAL)
    set_target_properties(NeuronPlus::inline PROPERTIES
        IMPORTED_LOCATION "${CMAKE_CURRENT_LIST_DIR}/libzfn.a"
        INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}"
        INTERFACE_LINK_LIBRARIES "android;log"
        IMPORTED_LINK_INTERFACE_LANGUAGES "CXX")
endif()
