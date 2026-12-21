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

#include <array>
#include <cassert>
#include <format>
#include <print>
#include <string>
#include <vector>
#include <vulkan/vulkan_core.h>

#define UTIL_CHECK(expr) util::check(#expr, __FILE__, __LINE__, (expr))

namespace util {
    void check(const char *expression, const char *file, int line, VkResult result) {
        if (result != VK_SUCCESS) {
            std::print(stderr, "{}:{}: [ERROR]: Vulkan call {} failed.\n", file, line, expression);
            std::exit(result);
        }
    }
    void check(const char *expression, const char *file, int line, bool result) {
        if (!result) {
            std::print(stderr, "{}:{}: [ERROR]: The expression {} is false.\n", file, line, expression);
            std::exit(result);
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

struct Texture {
    VmaAllocation allocation;
    VkImage image;
    VkImageView view;
    VkSampler sampler;
};

struct App_Vulkan_Context {
    VkInstance instance;
    VkDebugUtilsMessengerEXT debugMessenger;
    std::vector<VkPhysicalDevice> physicalDevices;
    VkPhysicalDevice physicalDevice;
    VkDevice device;
    VkQueue queue;
    uint32_t queueFamilyIndex;
    VmaAllocator allocator;
    VkSurfaceKHR surface;
    VkSwapchainCreateInfoKHR swapchainCI;
    VkSwapchainKHR swapchain;
    std::vector<VkImage> swapchainImages;
    std::vector<VkImageView> swapchainImageViews;
    VkImageCreateInfo depthImageCI;
    VmaAllocation depthImageAllocation;
    VkImage depthImage;
    VkFormat depthFormat;
    VkImageView depthImageView;
    Shader_Data_Buffer shaderDataBuffers[MAX_FRAMES_IN_FLIGHT];
    VkCommandBuffer commandBuffers[MAX_FRAMES_IN_FLIGHT];
    VkFence fences[MAX_FRAMES_IN_FLIGHT];
    VkSemaphoreCreateInfo semaphoreCI;
    VkSemaphore imageAcquiredSemaphores[MAX_FRAMES_IN_FLIGHT];
    std::vector<VkSemaphore> renderCompleteSemaphores;
    VkCommandPool commandPool;
    VkDescriptorPool descriptorPool;
    VkDescriptorSetLayout descriptorSetLayoutTex;
    VkDescriptorSet descriptorSetTex;
    VkPipelineLayout pipelineLayout;
    VkPipeline pipeline;

    static constexpr VkFormat imageFormat = VK_FORMAT_B8G8R8A8_SRGB;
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

struct Suzanne {
    std::vector<Suzanne_Vertex> vertices;
    std::vector<uint16_t> indices;
    VmaAllocation vertexBufferAllocation;
    VkBuffer vertexBuffer;
    Suzanne_Shader_Data shaderData;
    VkShaderModule shaderModule;
};

VKAPI_ATTR VkBool32 VKAPI_CALL myVkDebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type,
    VkDebugUtilsMessengerCallbackDataEXT const* callbackData,
    void* userData)
{
    const char *severityCstr;
    switch (severity) {
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT: severityCstr = "VERBOSE"; break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:    severityCstr = "INFO";    break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT: severityCstr = "WARNING"; break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:   severityCstr = "ERROR";   break;
        default: severityCstr = nullptr;
    }

    const char *typeCstr;
    switch (type) {
        case VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT:                typeCstr = "GENERAL";                break;
        case VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT:             typeCstr = "VALIDATION";             break;
        case VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT:            typeCstr = "PERFORMANCE";            break;
        case VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT: typeCstr = "DEVICE_ADDRESS_BINDING"; break;
        default: typeCstr = nullptr;
    }

    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        std::println(stderr, "[VK_VALIDATION][{}] {}", severityCstr, callbackData->pMessage);
    }

    return VK_FALSE;
}

int main() {
    UTIL_CHECK(SDL_Init(SDL_INIT_VIDEO));
    UTIL_CHECK(SDL_Vulkan_LoadLibrary(nullptr));
    UTIL_CHECK(volkInitialize() == VK_SUCCESS);

    App_Vulkan_Context vk = {};

    // Instance
    {
        uint32_t instanceExtensionsCount = 0;
        char const* const* instanceExtensions = SDL_Vulkan_GetInstanceExtensions(&instanceExtensionsCount);

        char const* layers[] = { "VK_LAYER_KHRONOS_validation" };

        std::vector<const char*> extensions(instanceExtensions, instanceExtensions + instanceExtensionsCount);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

        VkApplicationInfo appInfo = {
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "How To Vulkan",
            .apiVersion = VK_API_VERSION_1_3,
        };
        VkInstanceCreateInfo instanceCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = &appInfo,
            .enabledLayerCount = std::size(layers),
            .ppEnabledLayerNames = layers,
            .enabledExtensionCount = (uint32_t)extensions.size(),
            .ppEnabledExtensionNames = extensions.data(),
        };
        UTIL_CHECK(vkCreateInstance(&instanceCreateInfo, nullptr, &vk.instance));
        volkLoadInstance(vk.instance);

        VkDebugUtilsMessengerCreateInfoEXT debugInfo = {
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity =
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType =
                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
            .pfnUserCallback = myVkDebugCallback,
        };
        UTIL_CHECK(vkCreateDebugUtilsMessengerEXT(vk.instance, &debugInfo, nullptr, &vk.debugMessenger));
    }

    // Device selection
    {
        uint32_t physicalDeviceCount = 0;
        UTIL_CHECK(vkEnumeratePhysicalDevices(vk.instance, &physicalDeviceCount, nullptr));
        vk.physicalDevices.resize(physicalDeviceCount);
        UTIL_CHECK(vkEnumeratePhysicalDevices(vk.instance, &physicalDeviceCount, vk.physicalDevices.data()));

        // NOTE: For simplicity pick the first GPU. In a more complex codebase, this would try to select the discrete GPU.
        uint32_t physicalDeviceIndex = 0;
        vk.physicalDevice = vk.physicalDevices[physicalDeviceIndex];

        VkPhysicalDeviceProperties2 deviceProperties = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        };
        vkGetPhysicalDeviceProperties2(vk.physicalDevice, &deviceProperties);
        std::print("[INFO]: Selected device: {}\n", deviceProperties.properties.deviceName);

        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physicalDevice, &queueFamilyCount, nullptr);
        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(vk.physicalDevice, &queueFamilyCount, queueFamilies.data());
        for (size_t i = 0; i < queueFamilies.size(); ++i) {
            if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                vk.queueFamilyIndex = i;
                break;
            }
        }
        UTIL_CHECK(SDL_Vulkan_GetPresentationSupport(vk.instance, vk.physicalDevice, vk.queueFamilyIndex));

        constexpr float queueFamilyPriority = 1.0f;
        VkDeviceQueueCreateInfo queueCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = vk.queueFamilyIndex,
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
            .samplerAnisotropy = VK_TRUE,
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

        vkGetDeviceQueue(vk.device, vk.queueFamilyIndex, 0, &vk.queue);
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

        VkSurfaceCapabilitiesKHR surfaceCaps = {};
        UTIL_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physicalDevice, vk.surface, &surfaceCaps));

        VkExtent2D swapchainExtent = surfaceCaps.currentExtent;
        if (swapchainExtent.width == 0xFFFFFFFF) {
            auto [w, h] = Window_Size::get(window);
            swapchainExtent = { .width = static_cast<uint32_t>(w), .height = static_cast<uint32_t>(h) };
        }

        vk.swapchainCI = {
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = vk.surface,
            .minImageCount = surfaceCaps.minImageCount,
            .imageFormat = vk.imageFormat,
            .imageColorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR,
            .imageExtent = { .width = swapchainExtent.width, .height = swapchainExtent.height },
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        };
        UTIL_CHECK(vkCreateSwapchainKHR(vk.device, &vk.swapchainCI, nullptr, &vk.swapchain));

        uint32_t imageCount = 0;
        UTIL_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &imageCount, nullptr));

        vk.swapchainImages.resize(imageCount);
        UTIL_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &imageCount, vk.swapchainImages.data()));

        vk.swapchainImageViews.resize(imageCount);
        VkImageViewCreateInfo viewCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk.imageFormat,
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
        vk.depthFormat = VK_FORMAT_UNDEFINED;
        for (VkFormat format : depthFormats) {
            VkFormatProperties2 formatProperties = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2 };
            vkGetPhysicalDeviceFormatProperties2(vk.physicalDevice, format, &formatProperties);
            if (formatProperties.formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                vk.depthFormat = format;
                break;
            }
        }
        assert(vk.depthFormat != VK_FORMAT_UNDEFINED);

        Window_Size windowSize = Window_Size::get(window);
        vk.depthImageCI = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = vk.depthFormat,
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
        UTIL_CHECK(vmaCreateImage(vk.allocator, &vk.depthImageCI, &allocCreateInfo, &vk.depthImage, &vk.depthImageAllocation, nullptr));
        vmaSetAllocationName(vk.allocator, vk.depthImageAllocation, "vk.depthImageAllocation");
        VkImageViewCreateInfo depthViewCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = vk.depthImage,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk.depthFormat,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        UTIL_CHECK(vkCreateImageView(vk.device, &depthViewCreateInfo, nullptr, &vk.depthImageView));
    }

    // Loading models
    Suzanne suzanne = {};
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
        vmaSetAllocationName(vk.allocator, suzanne.vertexBufferAllocation, "suzanne.vertexBufferAllocation");
        memcpy(vertexBufferAllocInfo.pMappedData, suzanne.vertices.data(), vertexBufferSize);
        memcpy((uint8_t*)vertexBufferAllocInfo.pMappedData + vertexBufferSize, suzanne.indices.data(), indexBufferSize);

        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
            VkBufferCreateInfo shadersBufferCreateInfo = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size = sizeof(Suzanne_Shader_Data),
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
            vmaSetAllocationName(vk.allocator, vk.shaderDataBuffers[i].allocation, "vk.shaderDataBuffers[i].allocation");
      		VkBufferDeviceAddressInfo bufferDeviceAddressInfo = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                .buffer = vk.shaderDataBuffers[i].buffer,
            };
    		vk.shaderDataBuffers[i].deviceAddress = vkGetBufferDeviceAddress(vk.device, &bufferDeviceAddressInfo);
        }
    }

    // Synchronization Objects
    {
        vk.semaphoreCI = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        };
        VkFenceCreateInfo fenceCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT,
        };
        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
            UTIL_CHECK(vkCreateFence(vk.device, &fenceCreateInfo, nullptr, &vk.fences[i]));
            UTIL_CHECK(vkCreateSemaphore(vk.device, &vk.semaphoreCI, nullptr, &vk.imageAcquiredSemaphores[i]));
        }
        vk.renderCompleteSemaphores.resize(vk.swapchainImages.size());
        for (auto& semaphore : vk.renderCompleteSemaphores) {
            UTIL_CHECK(vkCreateSemaphore(vk.device, &vk.semaphoreCI, nullptr, &semaphore));
        }
    }

    // Command pool
    {
        VkCommandPoolCreateInfo commandPoolCI = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex = vk.queueFamilyIndex,
        };
        UTIL_CHECK(vkCreateCommandPool(vk.device, &commandPoolCI, nullptr, &vk.commandPool));

        VkCommandBufferAllocateInfo commandBufferAllocCI = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = vk.commandPool,
            .commandBufferCount = MAX_FRAMES_IN_FLIGHT,
        };
        UTIL_CHECK(vkAllocateCommandBuffers(vk.device, &commandBufferAllocCI, vk.commandBuffers));
    }

    // Loading textures
    Texture textures[SUZANNE_MODEL_COUNT];
    VkDescriptorImageInfo textureDescriptors[SUZANNE_MODEL_COUNT];
    {
        for (size_t textureIndex = 0; textureIndex < std::size(textures); ++textureIndex) {
            ktxTexture *textureKtx = nullptr;
            std::string filename = std::format("assets/suzanne{}.ktx", textureIndex);
            KTX_error_code ret = ktxTexture_CreateFromNamedFile(filename.c_str(), KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &textureKtx);
            assert(ret == KTX_SUCCESS);

            VkImageCreateInfo texImgCI = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = ktxTexture_GetVkFormat(textureKtx),
                .extent = {
                    .width = textureKtx->baseWidth,
                    .height = textureKtx->baseHeight,
                    .depth = 1,
                },
                .mipLevels = textureKtx->numLevels,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            VmaAllocationCreateInfo texImageAllocCI = { .usage = VMA_MEMORY_USAGE_AUTO };
            UTIL_CHECK(vmaCreateImage(vk.allocator, &texImgCI, &texImageAllocCI, &textures[textureIndex].image, &textures[textureIndex].allocation, nullptr));
            vmaSetAllocationName(vk.allocator, textures[textureIndex].allocation, std::format("textures[{}].allocation", textureIndex).c_str());

            VkImageViewCreateInfo texViewCI = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = textures[textureIndex].image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = texImgCI.format,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .levelCount = textureKtx->numLevels,
                    .layerCount = 1,
                }
            };
            UTIL_CHECK(vkCreateImageView(vk.device, &texViewCI, nullptr, &textures[textureIndex].view));

            // NOTE: This is the reason why the following code is tedious:
            //   Unlike buffers, we can't simply memcpy data to an image.
            //   That's because optimal tiling stores texels in a hardware-specific layout and we have no way to convert to that.
            //   Instead we have to create an intermediate buffer that we copy the data to, and then issue a command to the GPU
            //   that copies this buffer to the image, doing the conversion in turn.

            // Creating a buffer into which the raw texture data is written.
            VkBuffer imgSrcBuffer = {};
            VmaAllocation imgSrcAllocation = {};
            VkBufferCreateInfo imgSrcBufferCI = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size = (uint32_t)textureKtx->dataSize,
                .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            };
            VmaAllocationCreateInfo imgSrcAllocCI = {
                .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT,
                .usage = VMA_MEMORY_USAGE_AUTO,
            };
            VmaAllocationInfo imgSrcAllocInfo = {};
            UTIL_CHECK(vmaCreateBuffer(vk.allocator, &imgSrcBufferCI, &imgSrcAllocCI, &imgSrcBuffer, &imgSrcAllocation, &imgSrcAllocInfo));
            vmaSetAllocationName(vk.allocator, imgSrcAllocation, std::format("imgSrcAllocation[{}]", textureIndex).c_str());
            memcpy(imgSrcAllocInfo.pMappedData, textureKtx->pData, textureKtx->dataSize);

            // Creating a fence, used to wait for the command buffer to finish execution.
            VkFenceCreateInfo fenceOneTimeCI = {
                .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            };
            VkFence fenceOneTime = {};
            UTIL_CHECK(vkCreateFence(vk.device, &fenceOneTimeCI, nullptr, &fenceOneTime));

            // Creating a command buffer, for uploading the image data to the GPU.
            VkCommandBuffer cbOneTime = {};
            VkCommandBufferAllocateInfo cbOneTimeAllocInfo = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = vk.commandPool,
                .commandBufferCount = 1,
            };
            UTIL_CHECK(vkAllocateCommandBuffers(vk.device, &cbOneTimeAllocInfo, &cbOneTime));

            // The start of recording commands into the buffer.
            VkCommandBufferBeginInfo cbOneTimeBI = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            };
            UTIL_CHECK(vkBeginCommandBuffer(cbOneTime, &cbOneTimeBI));

            // See https://docs.vulkan.org/spec/latest/chapters/resources.html#resources-image-layouts
            // The layout specifies what operations are possible with an image.
            // Changing the image layout is done via a pipeline barrier.
            //
            //   This barrier transitions all mip levels of the texture image from the initial
            //   undefined layout to a layout that allows us to transfer data to it.
            VkImageMemoryBarrier2 barrierTexImage = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                .srcAccessMask = VK_ACCESS_2_NONE,
                .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .image = textures[textureIndex].image,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .levelCount = textureKtx->numLevels,
                    .layerCount = 1,
                },
            };
            VkDependencyInfo barrierTexInfo = {
                .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .imageMemoryBarrierCount = 1,
                .pImageMemoryBarriers = &barrierTexImage,
            };
            vkCmdPipelineBarrier2(cbOneTime, &barrierTexInfo);

            // Copying the specified regions from the image source buffer into the texture image.
            std::vector<VkBufferImageCopy> copyRegions(textureKtx->numLevels);
            for (uint32_t level = 0; level < textureKtx->numLevels; level++) {
                ktx_size_t mipOffset = 0;
                KTX_error_code ret = ktxTexture_GetImageOffset(textureKtx, level, 0, 0, &mipOffset);
                copyRegions[level] = {
                    .bufferOffset = mipOffset,
                    .imageSubresource = {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .mipLevel = (uint32_t)level,
                        .layerCount = 1,
                    },
                    .imageExtent = {
                        .width = textureKtx->baseWidth >> level,
                        .height = textureKtx->baseHeight >> level,
                        .depth = 1,
                    },
                };
            }
            vkCmdCopyBufferToImage(
                cbOneTime,
                imgSrcBuffer,
                textures[textureIndex].image,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                (uint32_t)copyRegions.size(), copyRegions.data()
            );

            // This pipeline barrier transitions the mip levels from transfer
            // destination to a layout we can read from in our shader.
            VkImageMemoryBarrier2 barrierTexRead = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .newLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                .image = textures[textureIndex].image,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .levelCount = textureKtx->numLevels,
                    .layerCount = 1,
                },
            };
            barrierTexInfo.pImageMemoryBarriers = &barrierTexRead;
            vkCmdPipelineBarrier2(cbOneTime, &barrierTexInfo);

            // The end of recording commands into the command buffer.
            UTIL_CHECK(vkEndCommandBuffer(cbOneTime));

            // Submitting the command buffer and waiting for it to finish.
            VkCommandBufferSubmitInfo cbOneTimeSubmitInfo = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                .commandBuffer = cbOneTime,
            };
            VkSubmitInfo2 oneTimeSI = {
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .commandBufferInfoCount = 1,
                .pCommandBufferInfos = &cbOneTimeSubmitInfo,
            };
            UTIL_CHECK(vkQueueSubmit2(vk.queue, 1, &oneTimeSI, fenceOneTime));
            UTIL_CHECK(vkWaitForFences(vk.device, 1, &fenceOneTime, VK_TRUE, UINT64_MAX));

            // After submitting the command buffer the source image buffer and the fence can be cleaned up.
            vkDestroyFence(vk.device, fenceOneTime, nullptr);
            vmaDestroyBuffer(vk.allocator, imgSrcBuffer, imgSrcAllocation);

            VkSamplerCreateInfo samplerCI = {
                .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .magFilter = VK_FILTER_LINEAR,
                .minFilter = VK_FILTER_LINEAR,
                .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
                .anisotropyEnable = VK_TRUE,
                .maxAnisotropy = 8.0f, // 8 is a widely supported value for max anisotropy.
                .maxLod = (float)textureKtx->numLevels,
            };
            UTIL_CHECK(vkCreateSampler(vk.device, &samplerCI, nullptr, &textures[textureIndex].sampler));

            textureDescriptors[textureIndex] = VkDescriptorImageInfo{
                .sampler = textures[textureIndex].sampler,
                .imageView = textures[textureIndex].view,
                .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
            };
            ktxTexture_Destroy(textureKtx);
        }

        // The descriptor set layout defines the interface between the application and the shader.
        // The bindings flags are used to enable a variable number of descriptors (one per texture), as part of descriptor indexing.
        // Each image corresponds to one sampler. This is specified in the descriptor type.
        //   NOTE: This is fine for this app, but in some cases it is preferred to separate them:
        //     - To save memory when there are many textures.
        //     - To be able to dynamically use different sampling options.
        // Textures are expected to only be accessed in the fragment shader. That is specified in the stage flags.
        VkDescriptorBindingFlags descVariableFlag = VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;
        VkDescriptorSetLayoutBindingFlagsCreateInfo descBindingFlags = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
            .bindingCount = 1,
            .pBindingFlags = &descVariableFlag,
        };
        VkDescriptorSetLayoutBinding descLayoutBindingTex = {
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = (uint32_t)std::size(textures),
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
        VkDescriptorSetLayoutCreateInfo descLayoutTexCI = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = &descBindingFlags,
            .bindingCount = 1,
            .pBindings = &descLayoutBindingTex,
        };
        UTIL_CHECK(vkCreateDescriptorSetLayout(vk.device, &descLayoutTexCI, nullptr, &vk.descriptorSetLayoutTex));

        // The number of descriptor types must be specified here upfront.
        //   In this case one descriptor per combined image and sampler.
        // We also have to specify how many *descriptor sets* (not descriptors) we want to allocate via maxSets.
        //   It's one, because with descriptor indexing, we use an array of combined image and samplers.
        //   It's also only ever accessed by the GPU, so there is no need to duplicate it per maximum frames in flight.
        //
        // NOTE: Getting pool size right is important, as allocations beyond the requested counts will fail.
        VkDescriptorPoolSize poolSize = {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = (uint32_t)std::size(textures),
        };
        VkDescriptorPoolCreateInfo descPoolCI = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1,
            .poolSizeCount = 1,
            .pPoolSizes = &poolSize,
        };
        UTIL_CHECK(vkCreateDescriptorPool(vk.device, &descPoolCI, nullptr, &vk.descriptorPool));

        // Allocating the descriptor set from the  pool.
        // While the descriptor set layout defines the interface, the descriptor contains the actual descriptor data.
        // The reason that layouts and sets are split is because you can mix layouts and re-use them for different descriptor sets.
        uint32_t variableDescCount = std::size(textures);
        VkDescriptorSetVariableDescriptorCountAllocateInfo variableDescCountAI = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO_EXT,
            .descriptorSetCount = 1,
            .pDescriptorCounts = &variableDescCount,
        };
        VkDescriptorSetAllocateInfo texDescSetAlloc = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = &variableDescCountAI,
            .descriptorPool = vk.descriptorPool,
            .descriptorSetCount = 1,
            .pSetLayouts = &vk.descriptorSetLayoutTex,
        };
        UTIL_CHECK(vkAllocateDescriptorSets(vk.device, &texDescSetAlloc, &vk.descriptorSetTex));

        // The allocated descriptor set is uninitialized and needs to be backed with data before accessing it in a shader.
        VkWriteDescriptorSet writeDescSet = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = vk.descriptorSetTex,
            .dstBinding = 0,
            .descriptorCount = (uint32_t)std::size(textureDescriptors),
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = textureDescriptors,
        };
        vkUpdateDescriptorSets(vk.device, 1, &writeDescSet, 0, nullptr);
    }

    // Shaders
    {
        // Initializing slang shader compiler for shader compilation at runtime.
        Slang::ComPtr<slang::IGlobalSession> slangGlobalSession = nullptr;
        slang::createGlobalSession(slangGlobalSession.writeRef());

        // Configuring and creating the slang session.
        slang::TargetDesc slangTargets[] = {
            slang::TargetDesc{
                .format = SLANG_SPIRV,
                .profile = slangGlobalSession->findProfile("spirv_1_4"),
            },
        };
        slang::CompilerOptionEntry slangOptions[] = {
            {
                .name = slang::CompilerOptionName::EmitSpirvDirectly,
                .value = { .kind = slang::CompilerOptionValueKind::Int, .intValue0 = 1 },
            },
        };
        slang::SessionDesc slangSessionDesc = {
            .targets = slangTargets,
            .targetCount = (SlangInt)std::size(slangTargets),
            .defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR,
            .compilerOptionEntries = slangOptions,
            .compilerOptionEntryCount = (uint32_t)std::size(slangOptions),
        };
        Slang::ComPtr<slang::ISession> slangSession;
        slangGlobalSession->createSession(slangSessionDesc, slangSession.writeRef());

        // Loading the shader source code and compiling it into a spirv slang module.
        Slang::ComPtr<slang::IModule> slangModule(slangSession->loadModuleFromSource("triangle", "assets/shader.slang", nullptr, nullptr));
        Slang::ComPtr<ISlangBlob> spirv;
        slangModule->getTargetCode(0, spirv.writeRef());

        // Creating the shader module.
        VkShaderModuleCreateInfo shaderModuleCI = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = spirv->getBufferSize(),
            .pCode = (uint32_t*)spirv->getBufferPointer(),
        };
        UTIL_CHECK(vkCreateShaderModule(vk.device, &shaderModuleCI, nullptr, &suzanne.shaderModule));
    }

    // Graphics Pipeline
    {
        // Creating a pipeline layout.
        // This defines the interface between the pipeline and the shaders.
        VkPushConstantRange pushConstantRange = {
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT, // Stages that will use push constants.
            .size = sizeof(VkDeviceAddress), // Size in bytes of the push constant memory. In this case to pass a pointer to the shader data buffer.
        };
        VkPipelineLayoutCreateInfo pipelineLayoutCI = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &vk.descriptorSetLayoutTex, // Interface to shader resources. In this case, just for textures.
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &pushConstantRange,
        };
        UTIL_CHECK(vkCreatePipelineLayout(vk.device, &pipelineLayoutCI, nullptr, &vk.pipelineLayout));

        // Information about the layout in memory of the vertices.
        VkVertexInputBindingDescription vertexBinding = {
             .binding = 0,
             .stride = sizeof(Suzanne_Vertex),
             .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
        };
        VkVertexInputAttributeDescription vertexAttributes[] = {
            { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Suzanne_Vertex, position) },
            { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Suzanne_Vertex, normal)   },
            { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT,    .offset = offsetof(Suzanne_Vertex, uv)       },
        };

        // Pipeline States/Stages information.
        VkPipelineVertexInputStateCreateInfo vertexInputState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1,
            .pVertexBindingDescriptions = &vertexBinding,
            .vertexAttributeDescriptionCount = (uint32_t)std::size(vertexAttributes),
            .pVertexAttributeDescriptions = vertexAttributes,
        };
        VkPipelineInputAssemblyStateCreateInfo inputAssemblyState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        };
        VkPipelineShaderStageCreateInfo shaderStages[] = {
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_VERTEX_BIT,
                .module = suzanne.shaderModule,
                .pName = "main",
            },
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                .module = suzanne.shaderModule,
                .pName = "main",
            }
        };
        VkPipelineViewportStateCreateInfo viewportState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount = 1,
        };
        VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamicState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = std::size(dynamicStates),
            .pDynamicStates = dynamicStates,
        };
        VkPipelineDepthStencilStateCreateInfo depthStencilState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE,
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL, // Fragments closer to the viewer pass the depth test.
        };
        VkPipelineRenderingCreateInfo renderingCI = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
            .colorAttachmentCount = 1,
            .pColorAttachmentFormats = &vk.imageFormat,
            .depthAttachmentFormat = vk.depthFormat,
        };
        VkPipelineColorBlendAttachmentState blendAttachment = {
            .colorWriteMask = 0xF,
        };
        VkPipelineColorBlendStateCreateInfo colorBlendState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1,
            .pAttachments = &blendAttachment,
        };
        VkPipelineRasterizationStateCreateInfo rasterizationState = {
             .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
             .lineWidth = 1.0f,
        };
        VkPipelineMultisampleStateCreateInfo multisampleState = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        };

        // Creating the pipeline with all of the previous information.
        VkGraphicsPipelineCreateInfo pipelineCI = {
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = &renderingCI,
            .stageCount = std::size(shaderStages),
            .pStages = shaderStages,
            .pVertexInputState = &vertexInputState,
            .pInputAssemblyState = &inputAssemblyState,
            .pViewportState = &viewportState,
            .pRasterizationState = &rasterizationState,
            .pMultisampleState = &multisampleState,
            .pDepthStencilState = &depthStencilState,
            .pColorBlendState = &colorBlendState,
            .pDynamicState = &dynamicState,
            .layout = vk.pipelineLayout,
        };
        UTIL_CHECK(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &pipelineCI, nullptr, &vk.pipeline));
    }

    uint64_t lastTime = SDL_GetTicks();
    glm::vec3 camPos = {0.f, 0.f, -8.f};
    glm::vec3 objectRotations[SUZANNE_MODEL_COUNT] = {};
    uint32_t frameIndex = 0;
    uint32_t imageIndex = 0;
    bool quit = false;

    while (!quit) {
        // Wait on the fence of the last frame, so that the GPU finishes submitting it.
        UTIL_CHECK(vkWaitForFences(vk.device, 1, &vk.fences[frameIndex], true, UINT64_MAX));
        UTIL_CHECK(vkResetFences(vk.device, 1, &vk.fences[frameIndex]));

        Window_Size windowSize = Window_Size::get(window);

        // Acquiring (asking for) the next image in the swapchain.
        bool shouldUpdateSwapchain = false;
        VkResult acquireResult = vkAcquireNextImageKHR(vk.device, vk.swapchain, UINT64_MAX, vk.imageAcquiredSemaphores[frameIndex], VK_NULL_HANDLE, &imageIndex);
        if (acquireResult < VK_SUCCESS) {
            if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
                shouldUpdateSwapchain = true;
            } else {
                std::print(stderr, "{}:{}: [ERROR]: Vulkan call {} failed.\n", __FILE__, __LINE__, "vkAcquireNextImageKHR");
                std::exit(acquireResult);
            }
        }

        // Updating shader data
        suzanne.shaderData.projection = glm::perspective(glm::radians(45.0f), (float)windowSize.w / (float)windowSize.h, 0.1f, 32.0f);
        suzanne.shaderData.view = glm::translate(glm::mat4(1.0f), camPos);
        for (int i = 0; i < 3; i++) {
            glm::vec3 instancePos = {(float)(i - 1) * 3.0f, 0.0f, 0.0f};
            suzanne.shaderData.model[i] = glm::translate(glm::mat4(1.0f), instancePos) * glm::mat4_cast(glm::quat(objectRotations[i]));
        }
        memcpy(vk.shaderDataBuffers[frameIndex].allocationInfo.pMappedData, &suzanne.shaderData, sizeof(Suzanne_Shader_Data));

        // Recording into the command buffer.
        VkCommandBuffer cb = vk.commandBuffers[frameIndex];
        UTIL_CHECK(vkResetCommandBuffer(cb, 0));
        VkCommandBufferBeginInfo cbBI = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        UTIL_CHECK(vkBeginCommandBuffer(cb, &cbBI));
        VkImageMemoryBarrier2 outputBarriers[2] = {
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                .srcAccessMask = 0,
                .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
                .image = vk.swapchainImages[imageIndex],
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .levelCount = 1,
                    .layerCount = 1,
                },
            },
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                .srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
                .dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
                .image = vk.depthImage,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
                    .levelCount = 1,
                    .layerCount = 1,
                },
            },
        };
        VkDependencyInfo barrierDependencyInfo = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = std::size(outputBarriers),
            .pImageMemoryBarriers = outputBarriers,
        };
        vkCmdPipelineBarrier2(cb, &barrierDependencyInfo);
        VkRenderingAttachmentInfo colorAttachmentInfo = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = vk.swapchainImageViews[imageIndex],
            .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {
                .color = { 0.1f, 0.1f, 0.1f, 1.0f },
            },
        };
        VkRenderingAttachmentInfo depthAttachmentInfo = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = vk.depthImageView,
            .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .clearValue = {
                .depthStencil = { .depth = 1.0f,  .stencil = 0 },
            },
        };
        VkRenderingInfo renderingInfo = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {
                .extent = {
                    .width = (uint32_t)windowSize.w,
                    .height = (uint32_t)windowSize.h,
                },
            },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &colorAttachmentInfo,
            .pDepthAttachment = &depthAttachmentInfo,
        };
        vkCmdBeginRendering(cb, &renderingInfo);
        VkViewport viewport = {
            .width = (float)windowSize.w,
            .height = (float)windowSize.h,
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        vkCmdSetViewport(cb, 0, 1, &viewport);
        VkRect2D scissor = {
            .extent = {
                .width = (uint32_t)windowSize.w,
                .height = (uint32_t)windowSize.h,
            },
        };
        vkCmdSetScissor(cb, 0, 1, &scissor);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipeline);
        VkDeviceSize vertexBufferOffset = 0;
        VkDeviceSize vertexBufferSize = sizeof(*suzanne.vertices.data()) * suzanne.vertices.size();
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.pipelineLayout, 0, 1, &vk.descriptorSetTex, 0, nullptr);
        vkCmdBindVertexBuffers(cb, 0, 1, &suzanne.vertexBuffer, &vertexBufferOffset);
        vkCmdBindIndexBuffer(cb, suzanne.vertexBuffer, vertexBufferSize, VK_INDEX_TYPE_UINT16);
        vkCmdPushConstants(cb, vk.pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(VkDeviceAddress), &vk.shaderDataBuffers[frameIndex].deviceAddress);
        vkCmdDrawIndexed(cb, suzanne.indices.size(), 3, 0, 0, 0);
        vkCmdEndRendering(cb);
        VkImageMemoryBarrier2 barrierPresent = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccessMask = 0,
            .oldLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .image = vk.swapchainImages[imageIndex],
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        VkDependencyInfo barrierPresentDependencyInfo = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrierPresent,
        };
        vkCmdPipelineBarrier2(cb, &barrierPresentDependencyInfo);
        vkEndCommandBuffer(cb);

        // Submitting the command buffer.
        VkSemaphoreSubmitInfo waitSemaphoreInfo = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = vk.imageAcquiredSemaphores[frameIndex],
            .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        };
        VkCommandBufferSubmitInfo commandBufferSubmitInfo = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = cb,
        };
        VkSemaphoreSubmitInfo signalSemaphoreInfo = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = vk.renderCompleteSemaphores[imageIndex],
            .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        };
        VkSubmitInfo2 submitInfo = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .waitSemaphoreInfoCount = 1,
            .pWaitSemaphoreInfos = &waitSemaphoreInfo,
            .commandBufferInfoCount = 1,
            .pCommandBufferInfos = &commandBufferSubmitInfo,
            .signalSemaphoreInfoCount = 1,
            .pSignalSemaphoreInfos = &signalSemaphoreInfo,
        };
        UTIL_CHECK(vkQueueSubmit2(vk.queue, 1, &submitInfo, vk.fences[frameIndex]));
        frameIndex = (frameIndex + 1) % MAX_FRAMES_IN_FLIGHT;

        // Presenting the current image.
        VkPresentInfoKHR presentInfo = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &vk.renderCompleteSemaphores[imageIndex],
            .swapchainCount = 1,
            .pSwapchains = &vk.swapchain,
            .pImageIndices = &imageIndex,
        };
        VkResult presentResult = vkQueuePresentKHR(vk.queue, &presentInfo);
        if (presentResult < VK_SUCCESS) {
            if (presentResult == VK_ERROR_OUT_OF_DATE_KHR) {
                shouldUpdateSwapchain = true;
            } else {
                std::print(stderr, "{}:{}: [ERROR]: Vulkan call {} failed.\n", __FILE__, __LINE__, "vkAcquireNextImageKHR");
                std::exit(presentResult);
            }
        }

        // Polling events.
        float elapsedTime = (SDL_GetTicks() - lastTime) / 1000.0f;
        lastTime = SDL_GetTicks();
        for (SDL_Event event; SDL_PollEvent(&event);) {
            if (event.type == SDL_EVENT_QUIT) {
                quit = true;
                break;
            }
            switch (event.type) {
                case SDL_EVENT_MOUSE_MOTION: {
                    // Rotate the selected object with mouse drag.
                    if (event.button.button == SDL_BUTTON_LEFT) {
                        objectRotations[suzanne.shaderData.selectedInstanceIndex].x -= (float)event.motion.yrel * elapsedTime;
                        objectRotations[suzanne.shaderData.selectedInstanceIndex].y += (float)event.motion.xrel * elapsedTime;
                    }
                } break;
                case SDL_EVENT_MOUSE_WHEEL: {
                    // Zooming with the mouse wheel.
                    camPos.z += (float)event.wheel.y * elapsedTime * 10.0f;
                } break;
                case SDL_EVENT_KEY_DOWN: {
                    // Selecting the active model instance with + and - keys.
                    if (event.key.key == SDLK_PLUS || event.key.key == SDLK_KP_PLUS) {
                        suzanne.shaderData.selectedInstanceIndex = (suzanne.shaderData.selectedInstanceIndex < 2)
                            ? suzanne.shaderData.selectedInstanceIndex + 1 : 0;
                    }
                    if (event.key.key == SDLK_MINUS || event.key.key == SDLK_KP_MINUS) {
                        suzanne.shaderData.selectedInstanceIndex = (suzanne.shaderData.selectedInstanceIndex > 0)
                            ? suzanne.shaderData.selectedInstanceIndex - 1 : SUZANNE_MODEL_COUNT - 1;
                    }
                } break;
                case SDL_EVENT_WINDOW_RESIZED: {
                    shouldUpdateSwapchain = true;
                } break;
            }
        }

        if (shouldUpdateSwapchain) {
            UTIL_CHECK(vkDeviceWaitIdle(vk.device));

            VkSurfaceCapabilitiesKHR surfaceCaps = {};
            UTIL_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physicalDevice, vk.surface, &surfaceCaps));

            Window_Size windowSize = Window_Size::get(window);
            vk.swapchainCI.oldSwapchain = vk.swapchain;
            vk.swapchainCI.imageExtent = { .width = (uint32_t)windowSize.w, .height = (uint32_t)windowSize.h };
            UTIL_CHECK(vkCreateSwapchainKHR(vk.device, &vk.swapchainCI, nullptr, &vk.swapchain));

            uint32_t imageCount = vk.swapchainImages.size();
            for (uint32_t i = 0; i < imageCount; i++) {
                vkDestroyImageView(vk.device, vk.swapchainImageViews[i], nullptr);
            }
            UTIL_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &imageCount, nullptr));

            vk.swapchainImages.resize(imageCount);
            UTIL_CHECK(vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &imageCount, vk.swapchainImages.data()));

            vk.swapchainImageViews.resize(imageCount);
            for (uint32_t i = 0; i < imageCount; i++) {
                VkImageViewCreateInfo viewCI = {
                    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                    .image = vk.swapchainImages[i],
                    .viewType = VK_IMAGE_VIEW_TYPE_2D,
                    .format = vk.imageFormat,
                    .subresourceRange = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1 },
                };
                UTIL_CHECK(vkCreateImageView(vk.device, &viewCI, nullptr, &vk.swapchainImageViews[i]));
            }

            for (auto& semaphore : vk.renderCompleteSemaphores) {
                vkDestroySemaphore(vk.device, semaphore, nullptr);
            }

            vk.renderCompleteSemaphores.resize(imageCount);
            for (auto& semaphore : vk.renderCompleteSemaphores) {
                UTIL_CHECK(vkCreateSemaphore(vk.device, &vk.semaphoreCI, nullptr, &semaphore));
            }

            vkDestroySwapchainKHR(vk.device, vk.swapchainCI.oldSwapchain, nullptr);
            vmaDestroyImage(vk.allocator, vk.depthImage, vk.depthImageAllocation);
            vkDestroyImageView(vk.device, vk.depthImageView, nullptr);

            vk.depthImageCI.extent = { .width = (uint32_t)windowSize.w, .height = (uint32_t)windowSize.h, .depth = 1 };
            VmaAllocationCreateInfo allocCI = {
                .flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT,
                .usage = VMA_MEMORY_USAGE_AUTO,
            };
            UTIL_CHECK(vmaCreateImage(vk.allocator, &vk.depthImageCI, &allocCI, &vk.depthImage, &vk.depthImageAllocation, nullptr));
            vmaSetAllocationName(vk.allocator, vk.depthImageAllocation, "vk.depthImageAllocation");

            VkImageViewCreateInfo viewCI = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = vk.depthImage,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = vk.depthFormat,
                .subresourceRange = { .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = 1 },
            };
            UTIL_CHECK(vkCreateImageView(vk.device, &viewCI, nullptr, &vk.depthImageView));
        }
    }

    // Cleanup.
    UTIL_CHECK(vkDeviceWaitIdle(vk.device));
	for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
		vkDestroyFence(vk.device, vk.fences[i], nullptr);
		vkDestroySemaphore(vk.device, vk.imageAcquiredSemaphores[i], nullptr);
		vmaDestroyBuffer(vk.allocator, vk.shaderDataBuffers[i].buffer, vk.shaderDataBuffers[i].allocation);
	}
	for (size_t i = 0; i < vk.renderCompleteSemaphores.size(); i++) {
		vkDestroySemaphore(vk.device, vk.renderCompleteSemaphores[i], nullptr);
	}
	vmaDestroyImage(vk.allocator, vk.depthImage, vk.depthImageAllocation);
	vkDestroyImageView(vk.device, vk.depthImageView, nullptr);
	for (size_t i = 0; i < vk.swapchainImageViews.size(); i++) {
		vkDestroyImageView(vk.device, vk.swapchainImageViews[i], nullptr);
	}
	vmaDestroyBuffer(vk.allocator, suzanne.vertexBuffer, suzanne.vertexBufferAllocation);
	for (size_t i = 0; i < std::size(textures); i++) {
		vkDestroyImageView(vk.device, textures[i].view, nullptr);
		vkDestroySampler(vk.device, textures[i].sampler, nullptr);
		vmaDestroyImage(vk.allocator, textures[i].image, textures[i].allocation);
	}
	vkDestroyDescriptorSetLayout(vk.device, vk.descriptorSetLayoutTex, nullptr);
	vkDestroyDescriptorPool(vk.device, vk.descriptorPool, nullptr);
	vkDestroyPipelineLayout(vk.device, vk.pipelineLayout, nullptr);
	vkDestroyPipeline(vk.device, vk.pipeline, nullptr);
	vkDestroySwapchainKHR(vk.device, vk.swapchain, nullptr);
	vkDestroySurfaceKHR(vk.instance, vk.surface, nullptr);
	vkDestroyCommandPool(vk.device, vk.commandPool, nullptr);
	vkDestroyShaderModule(vk.device, suzanne.shaderModule, nullptr);
	vmaDestroyAllocator(vk.allocator);
	SDL_DestroyWindow(window);
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	SDL_Quit();
	vkDestroyDevice(vk.device, nullptr);
	vkDestroyDebugUtilsMessengerEXT(vk.instance, vk.debugMessenger, nullptr);
	vkDestroyInstance(vk.instance, nullptr);

    return 0;
}
