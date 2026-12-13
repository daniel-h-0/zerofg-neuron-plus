cmake_minimum_required(VERSION 3.22)
project(neuron_check LANGUAGES C CXX)
set(NEURON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Directory containing adaptive/")
set(LAB_DIR "" CACHE PATH "Path to an external lab source tree")
set(NEURON_HEIGHT "720" CACHE STRING "Source height")
if(NOT NEURON_HEIGHT MATCHES "^(720|1080)$")
  message(FATAL_ERROR "Select 720 or 1080")
endif()
if(NOT EXISTS "${NEURON_DIR}/adaptive/pipeline.h" OR NOT EXISTS "${LAB_DIR}/src/core/runner.h")
  message(FATAL_ERROR "Check the Neuron+ checkout and set LAB_DIR to the external testbed")
endif()
if(ANDROID)
  message(FATAL_ERROR "Use a desktop toolchain for the offline comparison")
endif()
if(NOT EXISTS "${LAB_DIR}/src/core/rc3_runner.cc")
  message(FATAL_ERROR "This lab does not expose the expected profile factory")
endif()
# The stock target stays in its own build directory. Rename the factory
# only in its defining translation unit, leaving every call site intact.
add_subdirectory("${LAB_DIR}" lab EXCLUDE_FROM_ALL)
set_property(SOURCE "${LAB_DIR}/src/core/rc3_runner.cc" TARGET_DIRECTORY ztb
             APPEND PROPERTY COMPILE_DEFINITIONS "CreateRunner=CreateStockRunner")
target_sources(ztb PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/endpoint.cpp")
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/endpoint.cpp" TARGET_DIRECTORY ztb
             APPEND PROPERTY COMPILE_DEFINITIONS "RESIDENT_HEIGHT=${NEURON_HEIGHT}")
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/endpoint.cpp" TARGET_DIRECTORY ztb
             APPEND PROPERTY INCLUDE_DIRECTORIES "${NEURON_DIR}")

add_executable(neuron_contract endpoint.cpp contract.cpp)
target_compile_features(neuron_contract PRIVATE cxx_std_17)
target_compile_definitions(neuron_contract PRIVATE RESIDENT_HEIGHT=${NEURON_HEIGHT} VK_NO_PROTOTYPES)
target_include_directories(neuron_contract PRIVATE "${LAB_DIR}/src" "${NEURON_DIR}")
target_link_libraries(neuron_contract PRIVATE zerofg)
enable_testing()
add_test(NAME endpoints COMMAND neuron_contract)

# Generate continuous synthetic clips using the lab renderer. This optional
# target has no dependency on the Android or Hexagon SDKs.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(neuron_clip EXCLUDE_FROM_ALL clip.cpp
    "${LAB_DIR}/src/core/scene.cc"
    "${LAB_DIR}/src/core/renderer.cc"
    "${LAB_DIR}/src/core/vk_context.cc"
    "${LAB_DIR}/src/platform/linux/platform_linux.cc")
  # The lab target generates the raycast header in its own build directory.
  add_dependencies(neuron_clip ztb)
  target_include_directories(neuron_clip PRIVATE $<TARGET_PROPERTY:ztb,INCLUDE_DIRECTORIES>)
  target_compile_definitions(neuron_clip PRIVATE VK_NO_PROTOTYPES)
  target_compile_features(neuron_clip PRIVATE cxx_std_17)
  target_link_libraries(neuron_clip PRIVATE zerofg dl pthread)
endif()
