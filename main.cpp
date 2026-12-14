#include <vulkan/vulkan.h>
#include <volk/volk.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vma/vk_mem_alloc.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "slang/slang.h"
#include "slang/slang-com-ptr.h"
#include <ktx.h>
#include <ktxvulkan.h>
#include <tiny_obj_loader.h>

#include <vector>
#include <array>
#include <string>
#include <print>
#include <filesystem>

#define UTIL_CHECK(expr) util::check(#expr, __FILE__, __LINE__, (expr))

namespace util {
    void check(const char *expression, const char *file, int line, VkResult result) {
        if (result != VK_SUCCESS) {
            std::print(stderr, "{}:{}: [ERROR]: Vulkan call {} failed.\n", file, line, expression);
            std::exit(result);
        } else {
#ifndef NDEBUG
            std::print("[INFO]: {} succeeded.\n", expression);
#endif
        }
    }
    void check(const char *expression, const char *file, int line, bool result) {
        if (!result) {
            std::print(stderr, "{}:{}: [ERROR]: The expression {} is false.\n", file, line, expression);
            std::exit(result);
        } else {
#ifndef NDEBUG
            std::print("[INFO]: {} succeeded.\n", expression);
#endif
        }
    }
};

constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;

struct Shader_Data_Buffer {
    VmaAllocation allocation;
    VmaAllocationInfo allocationInfo;
    VkBuffer buffer;
    VkDeviceAddress deviceAddress;
};

struct App_Vulkan_Context {
    VkInstance instance;
    VkPhysicalDevice physicalDevice;
    VkDevice device;
    VkQueue queue;
    VmaAllocator allocator;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    std::vector<VkImage> swapchainImages;
    std::vector<VkImageView> swapchainImageViews;
    VmaAllocation depthImageAllocation;
    VkImage depthImage;
    VkImageView depthImageView;
    Shader_Data_Buffer shaderDataBuffers[MAX_FRAMES_IN_FLIGHT];
    VkCommandBuffer commandBuffers[MAX_FRAMES_IN_FLIGHT];
    VkFence fences[MAX_FRAMES_IN_FLIGHT];
    VkSemaphore imageAcquiredSemaphores[MAX_FRAMES_IN_FLIGHT];
    std::vector<VkSemaphore> renderCompleteSemaphores;
};

struct Window_Size {
    int w;
    int h;

    static Window_Size get(SDL_Window *window) {
        Window_Size result = {};
        UTIL_CHECK(SDL_GetWindowSize(window, &result.w, &result.h));
        return result;
    }
};

constexpr uint32_t SUZANNE_MODEL_COUNT = 3;

struct Suzanne_Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
};

struct Suzanne_Shader_Data {
    glm::mat4 projection;
    glm::mat4 view;
    glm::mat4 model[SUZANNE_MODEL_COUNT];
    glm::vec4 lightPosition = {0.f, -10.f, 10.f, 0.f};
    uint32_t selectedInstanceIndex = 1;
};

struct Suzzane {
    std::vector<Suzanne_Vertex> vertices;
    std::vector<uint16_t> indices;
    VmaAllocation vertexBufferAllocation;
    VkBuffer vertexBuffer;
    Suzanne_Shader_Data shaderData;
};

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

    std::vector<VkPhysicalDevice> physicalDevices;

    // Device selection
    {
        uint32_t physicalDeviceCount = 0;
        UTIL_CHECK(vkEnumeratePhysicalDevices(vk.instance, &physicalDeviceCount, nullptr));
        physicalDevices.resize(physicalDeviceCount);
        UTIL_CHECK(vkEnumeratePhysicalDevices(vk.instance, &physicalDeviceCount, physicalDevices.data()));

        // NOTE: For simplicity pick the first GPU. In a more complex codebase, this would try to select the discrete GPU.
        uint32_t physicalDeviceIndex = 0;
        vk.physicalDevice = physicalDevices[physicalDeviceIndex];

        VkPhysicalDeviceProperties2 deviceProperties = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        };
        vkGetPhysicalDeviceProperties2(vk.physicalDevice, &deviceProperties);
        std::print("[INFO]: Selected device: {}\n", deviceProperties.properties.deviceName);

        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physicalDevice, &queueFamilyCount, nullptr);
        std::vector<VkQueueFamilyProperties> queueFamilies;
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physicalDevice, &queueFamilyCount, queueFamilies.data());
        uint32_t queueFamilyIndex = 0;
        for (size_t i = 0; i < queueFamilies.size(); ++i) {
            if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                queueFamilyIndex = i;
                break;
            }
        }
        UTIL_CHECK(SDL_Vulkan_GetPresentationSupport(vk.instance, vk.physicalDevice, queueFamilyIndex));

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
        UTIL_CHECK(vkCreateDevice(vk.physicalDevice, &deviceCreateInfo, nullptr, &vk.device));

        vkGetDeviceQueue(vk.device, queueFamilyIndex, 0, &vk.queue);
    }

    // Setting up VMA
    {
        VmaVulkanFunctions vkFunctions = {
            .vkGetInstanceProcAddr = vkGetInstanceProcAddr,
            .vkGetDeviceProcAddr = vkGetDeviceProcAddr,
            .vkCreateImage = vkCreateImage,
        };
        VmaAllocatorCreateInfo allocatorCreateInfo = {
            .flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT,
            .physicalDevice = vk.physicalDevice,
            .device = vk.device,
            .pVulkanFunctions = &vkFunctions,
            .instance = vk.instance,
        };
        UTIL_CHECK(vmaCreateAllocator(&allocatorCreateInfo, &vk.allocator));
    }

    SDL_Window *window = nullptr;

    // Window and surface creation
    {
        window = SDL_CreateWindow("howtovulkan", 640, 480, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
        UTIL_CHECK(SDL_Vulkan_CreateSurface(window, vk.instance, nullptr, &vk.surface));

        VkSurfaceCapabilitiesKHR surfaceCapabilities = {};
        UTIL_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physicalDevice, vk.surface, &surfaceCapabilities));

        VkExtent2D swapchainExtent = surfaceCapabilities.currentExtent;
        if (swapchainExtent.width == 0xFFFFFFFF) {
            auto [w, h] = Window_Size::get(window);
            swapchainExtent = { .width = static_cast<uint32_t>(w), .height = static_cast<uint32_t>(h) };
        }
        constexpr VkFormat imageFormat = VK_FORMAT_B8G8R8A8_SRGB;

        VkSwapchainCreateInfoKHR swapchainCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = vk.surface,
            .minImageCount = surfaceCapabilities.minImageCount,
            .imageFormat = imageFormat,
            .imageColorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR,
            .imageExtent = { .width = swapchainExtent.width, .height = swapchainExtent.height },
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        };
        UTIL_CHECK(vkCreateSwapchainKHR(vk.device, &swapchainCreateInfo, nullptr, &vk.swapchain));

        uint32_t imageCount = 0;
        UTIL_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &imageCount, nullptr));

        vk.swapchainImages.resize(imageCount);
        UTIL_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &imageCount, vk.swapchainImages.data()));

        vk.swapchainImageViews.resize(imageCount);
        VkImageViewCreateInfo viewCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = imageFormat,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        for (uint32_t i = 0; i < imageCount; ++i) {
            viewCreateInfo.image = vk.swapchainImages[i];
            UTIL_CHECK(vkCreateImageView(vk.device, &viewCreateInfo, nullptr, &vk.swapchainImageViews[i]));
        }
    }

    // Depth attachment
    {
        // NOTE: These formats are guaranteed by the spec to be available as depth attachments
        constexpr VkFormat depthFormats[] = {
            VK_FORMAT_D32_SFLOAT_S8_UINT,
            VK_FORMAT_D24_UNORM_S8_UINT,
        };
        VkFormat depthFormat = VK_FORMAT_UNDEFINED;
        for (VkFormat format : depthFormats) {
            VkFormatProperties2 formatProperties = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2 };
            vkGetPhysicalDeviceFormatProperties2(vk.physicalDevice, format, &formatProperties);
            if (formatProperties.formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                depthFormat = format;
                break;
            }
        }
        assert(depthFormat != VK_FORMAT_UNDEFINED);

        Window_Size windowSize = Window_Size::get(window);
        VkImageCreateInfo depthImageCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = depthFormat,
            .extent = {
                .width = static_cast<uint32_t>(windowSize.w),
                .height = static_cast<uint32_t>(windowSize.h),
                .depth = 1,
            },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        VmaAllocationCreateInfo allocCreateInfo = {
            .flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT,
            .usage = VMA_MEMORY_USAGE_AUTO,
        };
        UTIL_CHECK(vmaCreateImage(vk.allocator, &depthImageCreateInfo, &allocCreateInfo, &vk.depthImage, &vk.depthImageAllocation, nullptr));
        VkImageViewCreateInfo depthViewCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = vk.depthImage,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = depthFormat,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        UTIL_CHECK(vkCreateImageView(vk.device, &depthViewCreateInfo, nullptr, &vk.depthImageView));
    }

    // Loading models
    Suzzane suzanne = {};
    {
        tinyobj::attrib_t attrib;
        std::vector<tinyobj::shape_t> shapes;
        std::vector<tinyobj::material_t> materials;
        std::string warning;
        std::string error;
        bool obj_ok = tinyobj::LoadObj(&attrib, &shapes, &materials, &warning, &error, "assets/suzanne.obj", "assets");
        if (!warning.empty()) {
            std::print(stderr, "[WARNING]: {}\n", warning);
        }
        if (!error.empty()) {
            std::print(stderr, "[ERROR]: {}\n", error);
            std::exit(1);
        }
        UTIL_CHECK(obj_ok);

        const VkDeviceSize indexCount = shapes[0].mesh.indices.size();
        for (const tinyobj::index_t& index : shapes[0].mesh.indices) {
            Suzanne_Vertex vertex = {
                .position = {
                    attrib.vertices[index.vertex_index * 3 + 0],
                    attrib.vertices[index.vertex_index * 3 + 1],
                    attrib.vertices[index.vertex_index * 3 + 2],
                },
                .normal = {
                    attrib.normals[index.normal_index * 3 + 0],
                    attrib.normals[index.normal_index * 3 + 1],
                    attrib.normals[index.normal_index * 3 + 2],
                },
                .uv = {
                    attrib.texcoords[index.texcoord_index * 2 + 0],
                    attrib.texcoords[index.texcoord_index * 2 + 1],
                },
            };

            // NOTE: Adjusting the inputs to Vulkan's coordinate system.
            vertex.position.y *= -1.f;
            vertex.normal.y *= -1.f;
            vertex.uv.y = 1.f - vertex.uv.y;

            suzanne.vertices.push_back(vertex);
            suzanne.indices.push_back(suzanne.indices.size());
        }
        const VkDeviceSize vertexBufferSize = sizeof(*suzanne.vertices.data()) * suzanne.vertices.size();
        const VkDeviceSize indexBufferSize = sizeof(*suzanne.indices.data()) * suzanne.indices.size();
        VkBufferCreateInfo bufferCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = vertexBufferSize + indexBufferSize,
            .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
        };

        VmaAllocationCreateInfo vertexBufferAllocCreateInfo = {
            .flags =
                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT |
                VMA_ALLOCATION_CREATE_MAPPED_BIT,
            .usage = VMA_MEMORY_USAGE_AUTO,
        };
        VmaAllocationInfo vertexBufferAllocInfo = {};
        UTIL_CHECK(vmaCreateBuffer(vk.allocator, &bufferCreateInfo, &vertexBufferAllocCreateInfo, &suzanne.vertexBuffer, &suzanne.vertexBufferAllocation, &vertexBufferAllocInfo));
        memcpy(vertexBufferAllocInfo.pMappedData, suzanne.vertices.data(), suzanne.vertices.size());
        memcpy((uint8_t*)vertexBufferAllocInfo.pMappedData + vertexBufferSize, suzanne.indices.data(), suzanne.indices.size());

        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
            VkBufferCreateInfo shadersBufferCreateInfo = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size = sizeof(*vk.shaderDataBuffers),
                .usage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            };
            VmaAllocationCreateInfo shadersBufferAllocationCreateInfo = {
                .flags =
                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                    VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT |
                    VMA_ALLOCATION_CREATE_MAPPED_BIT,
                .usage = VMA_MEMORY_USAGE_AUTO,
            };
            UTIL_CHECK(vmaCreateBuffer(
                vk.allocator,
                &shadersBufferCreateInfo,
                &shadersBufferAllocationCreateInfo,
                &vk.shaderDataBuffers[i].buffer,
                &vk.shaderDataBuffers[i].allocation,
                &vk.shaderDataBuffers[i].allocationInfo
            ));
      		VkBufferDeviceAddressInfo bufferDeviceAddressInfo = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                .buffer = vk.shaderDataBuffers[i].buffer,
            };
    		vk.shaderDataBuffers[i].deviceAddress = vkGetBufferDeviceAddress(vk.device, &bufferDeviceAddressInfo);
        }
    }

    // Synchronization Objects
    {
        VkSemaphoreCreateInfo semaphoreCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        };
        VkFenceCreateInfo fenceCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT,
        };
        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
            UTIL_CHECK(vkCreateFence(vk.device, &fenceCreateInfo, nullptr, &vk.fences[i]));
            UTIL_CHECK(vkCreateSemaphore(vk.device, &semaphoreCreateInfo, nullptr, &vk.imageAcquiredSemaphores[i]));
        }
        vk.renderCompleteSemaphores.resize(vk.swapchainImages.size());
        for (auto& semaphore : vk.renderCompleteSemaphores) {
            UTIL_CHECK(vkCreateSemaphore(vk.device, &semaphoreCreateInfo, nullptr, &semaphore));
        }
    }

    return 0;
}
