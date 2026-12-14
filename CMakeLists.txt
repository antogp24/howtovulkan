cmake_minimum_required(VERSION 4.4 FATAL_ERROR)
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(FetchContent)

set(NAME howtovulkan)
project(${NAME})

if(NOT IS_DIRECTORY $ENV{VULKAN_SDK})
  message(WARNING "Vulkan SDK not detected")
else()
  message(STATUS "Found Vulkan SDK in $ENV{VULKAN_SDK}")
endif()

if(DEFINED ENV{VULKAN_SDK})
  list(APPEND CMAKE_PREFIX_PATH "$ENV{VULKAN_SDK}")
endif()

# SDL3, Volk, VMA, glm and Slang are taken from the SDK
include_directories(SYSTEM $ENV{VULKAN_SDK}/include)
# These are not part of the SDK
include_directories(external/tinyobj)
include_directories(external/ktx/include)
include_directories(external/ktx/other_include)

find_package (Vulkan REQUIRED)

if(NOT WIN32)
  FetchContent_Declare(GLM
    GIT_REPOSITORY https://github.com/g-truc/glm
    GIT_TAG 1.0
    GIT_SHALLOW ON
    EXCLUDE_FROM_ALL
    SYSTEM
  )
  FetchContent_MakeAvailable(GLM)
endif()

find_package(SDL3 CONFIG)

if(NOT SDL3_FOUND)
  message(STATUS "SDL3 not found, fetching")
  FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL
    GIT_TAG release-3.4.8
  )
  FetchContent_MakeAvailable(SDL3)
endif()

set(KTX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/ktx)
set(KTX_SOURCES
  ${KTX_DIR}/lib/texture.c
  ${KTX_DIR}/lib/hashlist.c
  ${KTX_DIR}/lib/checkheader.c
  ${KTX_DIR}/lib/swap.c
  ${KTX_DIR}/lib/memstream.c
  ${KTX_DIR}/lib/filestream.c
  ${KTX_DIR}/lib/vkloader.c
)
add_library(ktx STATIC ${KTX_SOURCES})
target_include_directories(ktx SYSTEM PUBLIC
  ${KTX_DIR}/include
  ${KTX_DIR}/other_include
)

if(TARGET Vulkan::Vulkan)
  target_link_libraries(ktx PUBLIC Vulkan::Vulkan)
elseif (APPLE)
  target_link_libraries(ktx PUBLIC $ENV{VULKAN_SDK}/lib/libvulkan.dylib)
elseif (NOT WIN32)
  target_link_libraries(ktx PUBLIC $ENV{VULKAN_SDK}/lib/libvulkan.so)
endif()

find_library(Slang_LIBRARY
  NAMES slang slang-compiler
  HINTS "$ENV{VULKAN_SDK}/lib"
  REQUIRED
)

if(WIN32)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DVK_USE_PLATFORM_WIN32_KHR")
elseif(LINUX)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DVK_USE_PLATFORM_WAYLAND_KHR")
endif()
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -DNOMINMAX -D_USE_MATH_DEFINES")
if(MSVC)
  SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /EHsc")
endif()

add_executable(${NAME}
  main.cpp
  implementations.cpp
  assets/shader.slang
)
target_compile_definitions(${NAME} PRIVATE
  VK_NO_PROTOTYPES
  GLM_FORCE_RADIANS
  GLM_FORCE_DEPTH_ZERO_TO_ONE
)
if(WIN32)
  target_compile_definitions(${NAME} PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
set_target_properties(${NAME} PROPERTIES
  DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  CXX_SCAN_FOR_MODULES OFF
)
target_compile_features(${NAME} PRIVATE cxx_std_23)
target_link_libraries(${NAME} PRIVATE SDL3::SDL3 ktx ${Slang_LIBRARY})
if(NOT WIN32)
  target_link_libraries(${NAME} PRIVATE glm::glm-header-only)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  target_compile_options(${NAME} PRIVATE -ftime-trace)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  target_compile_options(${NAME} PRIVATE -ftime-report)
endif()
target_precompile_headers(${NAME} PRIVATE
  <vulkan/vulkan.h>
  <volk/volk.h>
  <vma/vk_mem_alloc.h>
  <SDL3/SDL.h>
  <SDL3/SDL_vulkan.h>
  <slang/slang.h>
  <slang/slang-com-ptr.h>
  <glm/glm.hpp>
  <glm/gtc/matrix_transform.hpp>
  <glm/gtc/quaternion.hpp>
  <ktx.h>
  <ktxvulkan.h>
  <tiny_obj_loader.h>

  <vector>
  <array>
  <string>
  <print>
  <filesystem>
)

if(CMAKE_BUILD_TYPE STREQUAL "Release")
  add_custom_command(TARGET ${NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy
      $<TARGET_FILE:SDL3::SDL3-shared>
      $<TARGET_FILE_DIR:${NAME}>
    VERBATIM
  )
endif()
