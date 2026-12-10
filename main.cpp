#define VOLK_IMPLEMENTATION
#include <vulkan/vulkan.h>
#include <volk/volk.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vector>
#include <array>
#include <string>
#include <format>
#include <iostream>
#include <filesystem>
#define VMA_IMPLEMENTATION
#include <vma/vk_mem_alloc.h>
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "slang/slang.h"
#include "slang/slang-com-ptr.h"
#include <ktx.h>
#include <ktxvulkan.h>
#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>

namespace util {
    static void check(const char *expression, const char *file, int line, const VkResult result) {
        if (result != VK_SUCCESS) {
            std::cerr << std::format("{}:{}: Vulkan call failed {}", file, line, expression);
            std::exit(result);
        }
    }
    static void check(const char *expression, const char *file, int line, const bool result) {
        if (!result) {
            std::cerr << std::format("{}:{}: The expression {} is false.", file, line, expression);
            std::exit(result);
        }
    }
};

#define UTIL_CHECK(expr) util::check(#expr, __FILE__, __LINE__, (expr))

namespace {
    struct App_Vulkan_Context {
        VkInstance instance;
        VkDevice device;
        VkQueue queue;
    };
}

int main() {
    UTIL_CHECK(SDL_Init(SDL_INIT_VIDEO));
    UTIL_CHECK(SDL_Vulkan_LoadLibrary(nullptr));
    UTIL_CHECK(volkInitialize() == VK_SUCCESS);

    App_Vulkan_Context vk = {};

    // Instance
    {
        VkApplicationInfo appInfo = {
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "How To Vulkan",
            .apiVersion = VK_API_VERSION_1_3,
        };
        uint32_t instanceExtensionsCount = 0;
        char const* const* instanceExtensions = SDL_Vulkan_GetInstanceExtensions(&instanceExtensionsCount);
        const VkInstanceCreateInfo instanceCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = &appInfo,
            .enabledExtensionCount = instanceExtensionsCount,
            .ppEnabledExtensionNames = instanceExtensions,
        };
        UTIL_CHECK(vkCreateInstance(&instanceCreateInfo, nullptr, &vk.instance));
        volkLoadInstance(vk.instance);
    }

    // Device selection
    {
        uint32_t physicalDeviceCount = 0;
        UTIL_CHECK(vkEnumeratePhysicalDevices(vk.instance, &physicalDeviceCount, nullptr));
        std::vector<VkPhysicalDevice> physicalDevices(physicalDeviceCount);
        UTIL_CHECK(vkEnumeratePhysicalDevices(vk.instance, &physicalDeviceCount, physicalDevices.data()));

        uint32_t physicalDeviceIndex = 0;
        VkPhysicalDeviceProperties2 deviceProperties = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        };
        vkGetPhysicalDeviceProperties2(physicalDevices[physicalDeviceIndex], &deviceProperties);
        std::cout << std::format("Selected device: {}\n", deviceProperties.properties.deviceName);

        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physicalDevices[physicalDeviceIndex], &queueFamilyCount, nullptr);
        std::vector<VkQueueFamilyProperties> queueFamilies;
        vkGetPhysicalDeviceQueueFamilyProperties(physicalDevices[physicalDeviceIndex], &queueFamilyCount, queueFamilies.data());
        uint32_t queueFamilyIndex = 0;
        for (size_t i = 0; i < queueFamilies.size(); ++i) {
            if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                queueFamilyIndex = i;
                break;
            }
        }
        UTIL_CHECK(SDL_Vulkan_GetPresentationSupport(vk.instance, physicalDevices[physicalDeviceIndex], queueFamilyIndex));

        constexpr float queueFamilyPriority = 1.0f;
        VkDeviceQueueCreateInfo queueCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = queueFamilyIndex,
            .queueCount = 1,
            .pQueuePriorities = &queueFamilyPriority,
        };

        const char *deviceExtensionsNames[] = {
            VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        };

        VkPhysicalDeviceVulkan12Features enabledVk12Features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
            .descriptorIndexing = true,
            .shaderSampledImageArrayNonUniformIndexing = true,
            .descriptorBindingVariableDescriptorCount = true,
            .runtimeDescriptorArray = true,
            .bufferDeviceAddress = true
        };
        VkPhysicalDeviceVulkan13Features enabledVk13Features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
            .pNext = &enabledVk12Features,
            .synchronization2 = true,
            .dynamicRendering = true,
        };
        VkPhysicalDeviceFeatures enabledVk10Features = {
            .samplerAnisotropy = VK_TRUE
        };

        VkDeviceCreateInfo deviceCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = &enabledVk13Features,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queueCreateInfo,
            .enabledExtensionCount = std::size(deviceExtensionsNames),
            .ppEnabledExtensionNames = deviceExtensionsNames,
            .pEnabledFeatures = &enabledVk10Features,
        };
        UTIL_CHECK(vkCreateDevice(physicalDevices[physicalDeviceIndex], &deviceCreateInfo, nullptr, &vk.device));

        vkGetDeviceQueue(vk.device, queueFamilyIndex, 0, &vk.queue);
    }

    return 0;
}
