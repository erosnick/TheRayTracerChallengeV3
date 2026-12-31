#include "VulkanRenderer.h"
#include "RenderLog.h"
#include "Renderer.h"
#include "ShaderFiles.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
        constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
        constexpr uint32_t kSphereSegments = 32;
        constexpr uint32_t kSphereRings = 16;
        constexpr uint32_t kMaxDraws = 2048;
        constexpr float kPi = 3.14159265358979323846f;

        glm::mat4 Model(const SceneObject& object)
        {
            const auto dimensions = object.Type() == ObjectType::Sphere
                ? glm::vec3(object.Radius())
                : object.Type() == ObjectType::Plane
                    ? glm::vec3(object.PlaneSize().x, 1.0f, object.PlaneSize().y)
                    : glm::vec3(1.0f);
            return glm::scale(object.GetTransform().Matrix(), dimensions);
        }

        VkImageMemoryBarrier ImageBarrier(VkImage image, VkImageLayout before,
            VkImageLayout after, VkAccessFlags source, VkAccessFlags destination)
        {
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.srcAccessMask = source;
            barrier.dstAccessMask = destination;
            barrier.oldLayout = before;
            barrier.newLayout = after;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            return barrier;
        }
    }

    VulkanRenderer::VulkanRenderer(VulkanPath path) : path_(path)
    {
    }

    VulkanRenderer::~VulkanRenderer()
    {
        Shutdown();
    }

    bool VulkanRenderer::Init(std::string& error)
    {
        if (!CreateDevice(error) || !CreateGeometry(error))
        {
            Shutdown();
            return false;
        }
        return true;
    }

    void VulkanRenderer::Shutdown()
    {
        if (device_ != VK_NULL_HANDLE)
        {
            vkDeviceWaitIdle(device_);
            ReleaseTarget();
            ReleaseGeometry();
            if (fence_ != VK_NULL_HANDLE) { vkDestroyFence(device_, fence_, nullptr); }
            if (commandPool_ != VK_NULL_HANDLE) { vkDestroyCommandPool(device_, commandPool_, nullptr); }
            vkDestroyDevice(device_, nullptr);
        }
        if (instance_ != VK_NULL_HANDLE)
        {
            vkDestroyInstance(instance_, nullptr);
        }
        instance_ = VK_NULL_HANDLE;
        physicalDevice_ = VK_NULL_HANDLE;
        device_ = VK_NULL_HANDLE;
        queue_ = VK_NULL_HANDLE;
        commandPool_ = VK_NULL_HANDLE;
        commandBuffer_ = VK_NULL_HANDLE;
        fence_ = VK_NULL_HANDLE;
        uniformStride_ = 0;
        glDeleteTextures(1, &displayTexture_);
        displayTexture_ = 0;
    }

    bool VulkanRenderer::CreateDevice(std::string& error)
    {
        VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        application.pApplicationName = "SceneEditor Vulkan Backend";
        application.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        application.pEngineName = "SceneEditor";
        application.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instanceInfo.pApplicationInfo = &application;
        if (vkCreateInstance(&instanceInfo, nullptr, &instance_) != VK_SUCCESS)
        {
            error = "Vulkan instance creation failed";
            return false;
        }

        uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance_, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance_, &count, devices.data());
        for (const auto candidate : devices)
        {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            uint32_t familyCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
            std::vector<VkQueueFamilyProperties> families(familyCount);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());
            for (uint32_t family = 0; family < familyCount; ++family)
            {
                constexpr VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if ((families[family].queueFlags & required) != required)
                {
                    continue;
                }
                if (physicalDevice_ == VK_NULL_HANDLE
                    || properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
                {
                    physicalDevice_ = candidate;
                    queueFamily_ = family;
                    deviceName_ = properties.deviceName;
                }
                break;
            }
            if (physicalDevice_ == candidate && properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
            {
                break;
            }
        }
        if (physicalDevice_ == VK_NULL_HANDLE)
        {
            error = "Vulkan graphics/compute queue unavailable";
            return false;
        }

        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = queueFamily_;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        // 仅硬件光追设备开启扩展，Raster/Compute 仍可在无 RT 的设备上工作。
        const char* extensions[] = {
            VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
            VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
            VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME
        };
        VkPhysicalDeviceBufferDeviceAddressFeatures addressFeatures{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationFeatures{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR rayFeatures{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        if (path_ == VulkanPath::RayTracing)
        {
            features.pNext = &addressFeatures;
            addressFeatures.pNext = &accelerationFeatures;
            accelerationFeatures.pNext = &rayFeatures;
            vkGetPhysicalDeviceFeatures2(physicalDevice_, &features);
            if (!addressFeatures.bufferDeviceAddress || !accelerationFeatures.accelerationStructure
                || !rayFeatures.rayTracingPipeline)
            {
                error = "Vulkan KHR Ray Tracing is unsupported on this device";
                return false;
            }
            // 仅启用本路径使用的特性，避免隐式依赖查询得到的其他能力。
            addressFeatures.bufferDeviceAddressCaptureReplay = VK_FALSE;
            addressFeatures.bufferDeviceAddressMultiDevice = VK_FALSE;
            accelerationFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
            accelerationFeatures.accelerationStructure = VK_TRUE;
            accelerationFeatures.pNext = &rayFeatures;
            rayFeatures = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR};
            rayFeatures.rayTracingPipeline = VK_TRUE;
            deviceInfo.pNext = &addressFeatures;
            deviceInfo.enabledExtensionCount = static_cast<uint32_t>(std::size(extensions));
            deviceInfo.ppEnabledExtensionNames = extensions;
        }
        if (vkCreateDevice(physicalDevice_, &deviceInfo, nullptr, &device_) != VK_SUCCESS)
        {
            error = "Vulkan logical device creation failed";
            return false;
        }
        vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);
        if (path_ == VulkanPath::RayTracing)
        {
#define LOAD_RT(member, name) member = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device_, #name))
            LOAD_RT(createAcceleration_, vkCreateAccelerationStructureKHR);
            LOAD_RT(destroyAcceleration_, vkDestroyAccelerationStructureKHR);
            LOAD_RT(accelerationSizes_, vkGetAccelerationStructureBuildSizesKHR);
            LOAD_RT(buildAcceleration_, vkCmdBuildAccelerationStructuresKHR);
            LOAD_RT(accelerationAddress_, vkGetAccelerationStructureDeviceAddressKHR);
            LOAD_RT(createRayPipelines_, vkCreateRayTracingPipelinesKHR);
            LOAD_RT(rayGroupHandles_, vkGetRayTracingShaderGroupHandlesKHR);
            LOAD_RT(traceRays_, vkCmdTraceRaysKHR);
#undef LOAD_RT
            if (!createAcceleration_ || !destroyAcceleration_ || !accelerationSizes_
                || !buildAcceleration_ || !accelerationAddress_ || !createRayPipelines_
                || !rayGroupHandles_ || !traceRays_)
            {
                error = "Vulkan KHR Ray Tracing entry points unavailable";
                return false;
            }
        }


        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = queueFamily_;
        if (vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_) != VK_SUCCESS)
        {
            error = "Vulkan command pool creation failed";
            return false;
        }
        VkCommandBufferAllocateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commandInfo.commandPool = commandPool_;
        commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commandInfo.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(device_, &commandInfo, &commandBuffer_) != VK_SUCCESS)
        {
            error = "Vulkan command buffer allocation failed";
            return false;
        }
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (vkCreateFence(device_, &fenceInfo, nullptr, &fence_) != VK_SUCCESS)
        {
            error = "Vulkan fence creation failed";
            return false;
        }
        return true;
    }

    bool VulkanRenderer::FindMemory(uint32_t bits, VkMemoryPropertyFlags properties, uint32_t& index) const
    {
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memory);
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
        {
            if ((bits & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & properties) == properties)
            {
                index = i;
                return true;
            }
        }
        return false;
    }

    bool VulkanRenderer::CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
        VkMemoryPropertyFlags properties, Buffer& buffer, std::string& error)
    {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device_, &info, nullptr, &buffer.handle) != VK_SUCCESS)
        {
            error = "Vulkan buffer creation failed";
            return false;
        }
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer.handle, &requirements);
        uint32_t memoryIndex = 0;
        if (!FindMemory(requirements.memoryTypeBits, properties, memoryIndex))
        {
            error = "Vulkan buffer memory type unavailable";
            ReleaseBuffer(buffer);
            return false;
        }
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryIndex;
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        if ((usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0)
        {
            allocation.pNext = &flags;
        }
        if (vkAllocateMemory(device_, &allocation, nullptr, &buffer.memory) != VK_SUCCESS
            || vkBindBufferMemory(device_, buffer.handle, buffer.memory, 0) != VK_SUCCESS)
        {
            error = "Vulkan buffer memory allocation failed";
            ReleaseBuffer(buffer);
            return false;
        }
        buffer.size = size;
        if ((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0
            && vkMapMemory(device_, buffer.memory, 0, size, 0, &buffer.mapped) != VK_SUCCESS)
        {
            error = "Vulkan buffer mapping failed";
            ReleaseBuffer(buffer);
            return false;
        }
        return true;
    }

    bool VulkanRenderer::MakeIblMap(const IblData& data, int index,
        IblTexture& texture, std::string& error)
    {
        const auto& map = data.Map(index);
        const uint32_t layers = index < 3 ? kIblFaces : 1;
        const VkFormat format = VK_FORMAT_R32G32B32A32_SFLOAT;
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.flags = index < 3 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = format;
        imageInfo.extent = {static_cast<uint32_t>(map.Size()), static_cast<uint32_t>(map.Size()), 1};
        imageInfo.mipLevels = static_cast<uint32_t>(map.Levels());
        imageInfo.arrayLayers = layers;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(device_, &imageInfo, nullptr, &texture.image) != VK_SUCCESS)
        {
            error = "Vulkan IBL image creation failed";
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, texture.image, &requirements);
        uint32_t memoryType = 0;
        if (!FindMemory(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memoryType))
        {
            error = "Vulkan IBL memory type unavailable";
            return false;
        }
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryType;
        if (vkAllocateMemory(device_, &allocation, nullptr, &texture.memory) != VK_SUCCESS
            || vkBindImageMemory(device_, texture.image, texture.memory, 0) != VK_SUCCESS)
        {
            error = "Vulkan IBL memory allocation failed";
            return false;
        }

        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = texture.image;
        viewInfo.viewType = index < 3 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
            static_cast<uint32_t>(map.Levels()), 0, layers};
        if (vkCreateImageView(device_, &viewInfo, nullptr, &texture.view) != VK_SUCCESS)
        {
            error = "Vulkan IBL image view creation failed";
            return false;
        }

        std::vector<VkBufferImageCopy> regions;
        VkDeviceSize byteCount = 0;
        for (int level = 0; level < map.Levels(); ++level)
        {
            const VkDeviceSize faceBytes = static_cast<VkDeviceSize>(map.Size(level))
                * map.Size(level) * sizeof(glm::vec4);
            regions.push_back({byteCount, 0, 0,
                {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<uint32_t>(level), 0, layers},
                {0, 0, 0}, {static_cast<uint32_t>(map.Size(level)),
                    static_cast<uint32_t>(map.Size(level)), 1}});
            byteCount += faceBytes * layers;
        }
        Buffer staging;
        if (!CreateBuffer(byteCount, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                staging, error))
        {
            return false;
        }
        VkDeviceSize offset = 0;
        for (int level = 0; level < map.Levels(); ++level)
        {
            const auto& pixels = map.Pixels(level);
            const size_t count = static_cast<size_t>(map.Size(level)) * map.Size(level) * layers;
            const size_t size = count * sizeof(glm::vec4);
            std::memcpy(static_cast<char*>(staging.mapped) + offset, pixels.data(), size);
            offset += size;
        }

        vkResetFences(device_, 1, &fence_);
        vkResetCommandBuffer(commandBuffer_, 0);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commandBuffer_, &begin);
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = texture.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
            static_cast<uint32_t>(map.Levels()), 0, layers};
        vkCmdPipelineBarrier(commandBuffer_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        vkCmdCopyBufferToImage(commandBuffer_, staging.handle, texture.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(regions.size()), regions.data());
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkPipelineStageFlags shaderStages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
            | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        if (path_ == VulkanPath::RayTracing)
        {
            shaderStages |= VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
        }
        vkCmdPipelineBarrier(commandBuffer_, VK_PIPELINE_STAGE_TRANSFER_BIT, shaderStages,
            0, 0, nullptr, 0, nullptr, 1, &barrier);
        vkEndCommandBuffer(commandBuffer_);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commandBuffer_;
        const auto submitted = vkQueueSubmit(queue_, 1, &submit, fence_) == VK_SUCCESS
            && vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
        ReleaseBuffer(staging);
        if (!submitted)
        {
            error = "Vulkan IBL upload failed";
            return false;
        }
        return true;
    }

    bool VulkanRenderer::LoadIbl(const Environment& environment, std::string& error)
    {
        if (iblData_ && iblPath_ == environment.Path())
        {
            return true;
        }

        auto data = IblData::Load(environment.Path(), error);
        if (!data)
        {
            return false;
        }
        DropIbl();
        for (int index = 0; index < kIblTextures; ++index)
        {
            if (!MakeIblMap(*data, index, iblTextures_[index], error))
            {
                DropIbl();
                return false;
            }
        }
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler.magFilter = VK_FILTER_LINEAR;
        sampler.minFilter = VK_FILTER_LINEAR;
        sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.maxLod = static_cast<float>(data->Map(2).Levels() - 1);
        if (vkCreateSampler(device_, &sampler, nullptr, &iblSampler_) != VK_SUCCESS)
        {
            error = "Vulkan IBL sampler creation failed";
            DropIbl();
            return false;
        }
        iblData_ = std::move(data);
        iblPath_ = environment.Path();
        return true;
    }

    void VulkanRenderer::DropIbl()
    {
        for (auto& texture : iblTextures_)
        {
            if (texture.view) { vkDestroyImageView(device_, texture.view, nullptr); }
            if (texture.image) { vkDestroyImage(device_, texture.image, nullptr); }
            if (texture.memory) { vkFreeMemory(device_, texture.memory, nullptr); }
            texture = {};
        }
        if (iblSampler_) { vkDestroySampler(device_, iblSampler_, nullptr); iblSampler_ = VK_NULL_HANDLE; }
        iblData_.reset();
        iblPath_.clear();
    }

    bool VulkanRenderer::CreateGeometry(std::string& error)
    {
        std::vector<Vertex> sphereVertices;
        std::vector<uint32_t> sphereIndices;
        for (uint32_t ring = 0; ring <= kSphereRings; ++ring)
        {
            const float phi = static_cast<float>(ring) / kSphereRings * kPi;
            for (uint32_t segment = 0; segment <= kSphereSegments; ++segment)
            {
                const float theta = static_cast<float>(segment) / kSphereSegments * kPi * 2.0f;
                const glm::vec3 normal(std::sin(phi) * std::cos(theta), std::cos(phi),
                    std::sin(phi) * std::sin(theta));
                sphereVertices.push_back({normal, normal});
            }
        }
        for (uint32_t ring = 0; ring < kSphereRings; ++ring)
        {
            for (uint32_t segment = 0; segment < kSphereSegments; ++segment)
            {
                const uint32_t row = kSphereSegments + 1;
                const uint32_t first = ring * row + segment;
                const uint32_t second = first + row;
                sphereIndices.insert(sphereIndices.end(),
                    {first, second, first + 1, second, second + 1, first + 1});
            }
        }
        const std::vector<Vertex> planeVertices = {
            {{-0.5f, 0.0f, -0.5f}, {0.0f, 1.0f, 0.0f}},
            {{0.5f, 0.0f, -0.5f}, {0.0f, 1.0f, 0.0f}},
            {{0.5f, 0.0f, 0.5f}, {0.0f, 1.0f, 0.0f}},
            {{-0.5f, 0.0f, 0.5f}, {0.0f, 1.0f, 0.0f}}
        };
        const std::vector<uint32_t> planeIndices = {0, 1, 2, 0, 2, 3};
        const std::vector<Vertex> cubeVertices = {
            {{-1,-1,-1},{0,0,-1}}, {{1,-1,-1},{0,0,-1}}, {{1,1,-1},{0,0,-1}}, {{-1,1,-1},{0,0,-1}},
            {{-1,-1,1},{0,0,1}}, {{-1,1,1},{0,0,1}}, {{1,1,1},{0,0,1}}, {{1,-1,1},{0,0,1}},
            {{-1,-1,-1},{-1,0,0}}, {{-1,1,-1},{-1,0,0}}, {{-1,1,1},{-1,0,0}}, {{-1,-1,1},{-1,0,0}},
            {{1,-1,-1},{1,0,0}}, {{1,-1,1},{1,0,0}}, {{1,1,1},{1,0,0}}, {{1,1,-1},{1,0,0}},
            {{-1,1,-1},{0,1,0}}, {{1,1,-1},{0,1,0}}, {{1,1,1},{0,1,0}}, {{-1,1,1},{0,1,0}},
            {{-1,-1,-1},{0,-1,0}}, {{-1,-1,1},{0,-1,0}}, {{1,-1,1},{0,-1,0}}, {{1,-1,-1},{0,-1,0}}
        };
        const std::vector<uint32_t> cubeIndices = {
            0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
            12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23
        };
        const auto upload = [&](const auto& values, VkBufferUsageFlags usage, Buffer& buffer)
        {
            if (!CreateBuffer(values.size() * sizeof(values[0]), usage,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    buffer, error))
            {
                return false;
            }
            std::memcpy(buffer.mapped, values.data(), static_cast<size_t>(buffer.size));
            return true;
        };
        if (!upload(sphereVertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, sphereVertices_)
            || !upload(sphereIndices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, sphereIndices_)
            || !upload(planeVertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, planeVertices_)
            || !upload(planeIndices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, planeIndices_)
            || !upload(cubeVertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, cubeVertices_)
            || !upload(cubeIndices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, cubeIndices_))
        {
            ReleaseGeometry();
            return false;
        }
        sphereIndexCount_ = static_cast<uint32_t>(sphereIndices.size());
        planeIndexCount_ = static_cast<uint32_t>(planeIndices.size());
        cubeIndexCount_ = static_cast<uint32_t>(cubeIndices.size());
        return true;
    }

    void VulkanRenderer::ReleaseGeometry()
    {
        for (auto& [id, mesh] : objectMeshes_)
        {
            ReleaseObjectMesh(mesh);
        }
        objectMeshes_.clear();
        ReleaseBuffer(sphereVertices_);
        ReleaseBuffer(sphereIndices_);
        ReleaseBuffer(planeVertices_);
        ReleaseBuffer(planeIndices_);
        ReleaseBuffer(cubeVertices_);
        ReleaseBuffer(cubeIndices_);
        sphereIndexCount_ = 0;
        planeIndexCount_ = 0;
        cubeIndexCount_ = 0;
    }

    bool VulkanRenderer::CreateObjectMesh(const SceneObject& object, ObjectMesh& mesh,
        std::string& error)
    {
        if (object.MeshPositions().empty() || object.MeshIndices().empty()
            || object.MeshPositions().size() != object.MeshNormals().size())
        {
            return false;
        }
        std::vector<Vertex> vertices;
        vertices.reserve(object.MeshPositions().size());
        for (std::size_t index = 0; index < object.MeshPositions().size(); ++index)
        {
            vertices.push_back({object.MeshPositions()[index], object.MeshNormals()[index]});
        }
        const auto upload = [&](const auto& values, VkBufferUsageFlags usage, Buffer& buffer)
        {
            if (!CreateBuffer(values.size() * sizeof(values[0]), usage,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    buffer, error))
            {
                return false;
            }
            std::memcpy(buffer.mapped, values.data(), static_cast<size_t>(buffer.size));
            return true;
        };
        if (!upload(vertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, mesh.vertices)
            || !upload(object.MeshIndices(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, mesh.indices))
        {
            ReleaseObjectMesh(mesh);
            return false;
        }
        mesh.path = object.ModelPath();
        mesh.source = object.Geometry();
        mesh.indexCount = static_cast<uint32_t>(object.MeshIndices().size());
        return true;
    }

    void VulkanRenderer::ReleaseObjectMesh(ObjectMesh& mesh)
    {
        ReleaseBuffer(mesh.vertices);
        ReleaseBuffer(mesh.indices);
        mesh.indexCount = 0;
        mesh.path.clear();
        mesh.source.reset();
    }

    void VulkanRenderer::UploadDisplay()
    {
        auto* pixels = static_cast<uint8_t*>(readback_.mapped);
        const size_t rowSize = static_cast<size_t>(width_) * 4;
        std::vector<uint8_t> row(rowSize);
        for (int top = 0, bottom = height_ - 1; top < bottom; ++top, --bottom)
        {
            auto* first = pixels + static_cast<size_t>(top) * rowSize;
            auto* last = pixels + static_cast<size_t>(bottom) * rowSize;
            std::memcpy(row.data(), first, rowSize);
            std::memcpy(first, last, rowSize);
            std::memcpy(last, row.data(), rowSize);
        }
        // 匹配 ImGui 的 OpenGL UV 翻转，显示纹理按底行优先上传。
        glBindTexture(GL_TEXTURE_2D, displayTexture_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    bool VulkanRenderer::CreateTarget(int width, int height, std::string& error)
    {
        width_ = width;
        height_ = height;
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
        // 每次 draw 使用动态 UBO 偏移，必须按设备对齐要求留出间隔。
        const VkDeviceSize alignment = properties.limits.minUniformBufferOffsetAlignment;
        uniformStride_ = (sizeof(Uniforms) + alignment - 1) / alignment * alignment;
        if (!CreateBuffer(uniformStride_ * kMaxDraws, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                uniforms_, error))
        {
            return false;
        }
        // 将渲染图像复制到映射内存，再上传到现有 OpenGL ImGui 纹理。
        if (!CreateBuffer(VkDeviceSize(width) * height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, readback_, error))
        {
            return false;
        }
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = kColorFormat;
        imageInfo.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
            | VK_IMAGE_USAGE_STORAGE_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device_, &imageInfo, nullptr, &colorImage_) != VK_SUCCESS)
        {
            error = "Vulkan color image creation failed";
            return false;
        }
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, colorImage_, &requirements);
        uint32_t memoryIndex = 0;
        if (!FindMemory(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memoryIndex))
        {
            error = "Vulkan color image memory unavailable";
            return false;
        }
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryIndex;
        if (vkAllocateMemory(device_, &allocation, nullptr, &colorMemory_) != VK_SUCCESS
            || vkBindImageMemory(device_, colorImage_, colorMemory_, 0) != VK_SUCCESS)
        {
            error = "Vulkan color image memory allocation failed";
            return false;
        }
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = colorImage_;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = kColorFormat;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(device_, &viewInfo, nullptr, &colorView_) != VK_SUCCESS)
        {
            error = "Vulkan color image view creation failed";
            return false;
        }

        VkImageCreateInfo depthInfo = imageInfo;
        depthInfo.format = kDepthFormat;
        depthInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (vkCreateImage(device_, &depthInfo, nullptr, &depthImage_) != VK_SUCCESS)
        {
            error = "Vulkan depth image creation failed";
            return false;
        }
        vkGetImageMemoryRequirements(device_, depthImage_, &requirements);
        if (!FindMemory(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memoryIndex))
        {
            error = "Vulkan depth image memory unavailable";
            return false;
        }
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryIndex;
        if (vkAllocateMemory(device_, &allocation, nullptr, &depthMemory_) != VK_SUCCESS
            || vkBindImageMemory(device_, depthImage_, depthMemory_, 0) != VK_SUCCESS)
        {
            error = "Vulkan depth image memory allocation failed";
            return false;
        }
        viewInfo.image = depthImage_;
        viewInfo.format = kDepthFormat;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (vkCreateImageView(device_, &viewInfo, nullptr, &depthView_) != VK_SUCCESS)
        {
            error = "Vulkan depth image view creation failed";
            return false;
        }

        const VkAttachmentDescription attachments[] = {
            {0, kColorFormat, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR,
                VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
            {0, kDepthFormat, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR,
                VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}
        };
        VkAttachmentReference colorReference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depthReference{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorReference;
        subpass.pDepthStencilAttachment = &depthReference;
        VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        passInfo.attachmentCount = 2;
        passInfo.pAttachments = attachments;
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &subpass;
        const VkSubpassDependency dependencies[] = {
            {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                    | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 0},
            {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, 0}
        };
        passInfo.dependencyCount = static_cast<uint32_t>(std::size(dependencies));
        passInfo.pDependencies = dependencies;
        if (vkCreateRenderPass(device_, &passInfo, nullptr, &renderPass_) != VK_SUCCESS)
        {
            error = "Vulkan render pass creation failed";
            return false;
        }
        const VkImageView views[] = {colorView_, depthView_};
        VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        framebufferInfo.renderPass = renderPass_;
        framebufferInfo.attachmentCount = 2;
        framebufferInfo.pAttachments = views;
        framebufferInfo.width = width;
        framebufferInfo.height = height;
        framebufferInfo.layers = 1;
        if (vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &framebuffer_) != VK_SUCCESS)
        {
            error = "Vulkan framebuffer creation failed";
            return false;
        }
        glGenTextures(1, &displayTexture_);
        glBindTexture(GL_TEXTURE_2D, displayTexture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
        if (path_ == VulkanPath::Raster)
        {
            return CreateCaptures(error) && CreatePipeline(error);
        }
        if (path_ != VulkanPath::Raster)
        {
            if (!CreateBuffer(sizeof(RayConstants), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    rayConstants_, error))
            {
                return false;
            }
            return CreateComputePipeline(error);
        }
        return false;
    }

    bool VulkanRenderer::CreateComputePipeline(std::string& error)
    {
        const VkShaderStageFlags rayStages = VK_SHADER_STAGE_RAYGEN_BIT_KHR
            | VK_SHADER_STAGE_INTERSECTION_BIT_KHR | VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR
            | VK_SHADER_STAGE_MISS_BIT_KHR;
        const auto stages = path_ == VulkanPath::RayTracing ? rayStages : VK_SHADER_STAGE_COMPUTE_BIT;
        std::vector<VkDescriptorSetLayoutBinding> bindings = {
            {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, stages, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stages, nullptr},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stages, nullptr},
            {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, stages, nullptr}
        };
        for (uint32_t binding = 5; binding <= 8; ++binding)
        {
            bindings.push_back({binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                1, stages, nullptr});
        }
        if (path_ == VulkanPath::RayTracing)
        {
            bindings.push_back({4, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, stages, nullptr});
        }
        VkDescriptorSetLayoutCreateInfo descriptorInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        descriptorInfo.bindingCount = static_cast<uint32_t>(std::size(bindings));
        descriptorInfo.pBindings = bindings.data();
        if (vkCreateDescriptorSetLayout(device_, &descriptorInfo, nullptr,
                &computeDescriptorLayout_) != VK_SUCCESS)
        {
            error = "Vulkan compute descriptor layout creation failed";
            return false;
        }
        std::vector<VkDescriptorPoolSize> poolSizes = {
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4}
        };
        if (path_ == VulkanPath::RayTracing)
        {
            poolSizes.push_back({VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1});
        }
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = static_cast<uint32_t>(std::size(poolSizes));
        poolInfo.pPoolSizes = poolSizes.data();
        if (vkCreateDescriptorPool(device_, &poolInfo, nullptr,
                &computeDescriptorPool_) != VK_SUCCESS)
        {
            error = "Vulkan compute descriptor pool creation failed";
            return false;
        }
        VkDescriptorSetAllocateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        setInfo.descriptorPool = computeDescriptorPool_;
        setInfo.descriptorSetCount = 1;
        setInfo.pSetLayouts = &computeDescriptorLayout_;
        if (vkAllocateDescriptorSets(device_, &setInfo, &computeDescriptorSet_) != VK_SUCCESS)
        {
            error = "Vulkan compute descriptor allocation failed";
            return false;
        }
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &computeDescriptorLayout_;
        if (vkCreatePipelineLayout(device_, &layoutInfo, nullptr,
                &computePipelineLayout_) != VK_SUCCESS)
        {
            error = "Vulkan compute pipeline layout creation failed";
            return false;
        }
        if (path_ == VulkanPath::RayTracing)
        {
            return CreateRayPipeline(error);
        }
        std::ifstream input(shader_files::Path(L"Vulkan/RayTrace.comp.spv"),
            std::ios::binary | std::ios::ate);
        if (!input)
        {
            error = "Vulkan compute SPIR-V file unavailable";
            return false;
        }
        const auto fileSize = input.tellg();
        if (fileSize <= 0 || fileSize % 4 != 0)
        {
            error = "Invalid Vulkan compute SPIR-V file size";
            return false;
        }
        std::vector<uint32_t> code(static_cast<size_t>(fileSize) / sizeof(uint32_t));
        input.seekg(0);
        input.read(reinterpret_cast<char*>(code.data()), fileSize);
        if (!input)
        {
            error = "Vulkan compute SPIR-V read failed";
            return false;
        }
        VkShaderModuleCreateInfo shaderInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        shaderInfo.codeSize = code.size() * sizeof(uint32_t);
        shaderInfo.pCode = code.data();
        VkShaderModule shader = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device_, &shaderInfo, nullptr, &shader) != VK_SUCCESS)
        {
            error = "Vulkan compute shader module creation failed";
            return false;
        }

        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        stage.module = shader;
        stage.pName = "main";
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.stage = stage;
        pipelineInfo.layout = computePipelineLayout_;
        const auto result = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1,
            &pipelineInfo, nullptr, &computePipeline_);
        vkDestroyShaderModule(device_, shader, nullptr);
        if (result != VK_SUCCESS)
        {
            error = "Vulkan compute pipeline creation failed";
            return false;
        }
        return true;
    }

    bool VulkanRenderer::CreatePipeline(std::string& error)
    {
        const auto readSpirv = [&](const wchar_t* relative, std::vector<char>& code)
        {
            std::ifstream input(shader_files::Path(relative), std::ios::binary | std::ios::ate);
            if (!input)
            {
                error = "Vulkan SPIR-V file unavailable";
                return false;
            }
            const auto size = input.tellg();
            if (size <= 0 || size % 4 != 0)
            {
                error = "Invalid Vulkan SPIR-V file size";
                return false;
            }
            code.resize(static_cast<size_t>(size));
            input.seekg(0);
            input.read(code.data(), size);
            return static_cast<bool>(input);
        };
        std::vector<char> vertexCode;
        std::vector<char> fragmentCode;
        if (!readSpirv(L"Vulkan/Raster.vert.spv", vertexCode)
            || !readSpirv(L"Vulkan/Raster.frag.spv", fragmentCode))
        {
            return false;
        }
        const auto createModule = [&](const std::vector<char>& code, VkShaderModule& module)
        {
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize = code.size();
            info.pCode = reinterpret_cast<const uint32_t*>(code.data());
            if (vkCreateShaderModule(device_, &info, nullptr, &module) != VK_SUCCESS)
            {
                error = "Vulkan shader module creation failed";
                return false;
            }
            return true;
        };
        VkShaderModule vertexModule = VK_NULL_HANDLE;
        VkShaderModule fragmentModule = VK_NULL_HANDLE;
        if (!createModule(vertexCode, vertexModule) || !createModule(fragmentCode, fragmentModule))
        {
            if (vertexModule) { vkDestroyShaderModule(device_, vertexModule, nullptr); }
            if (fragmentModule) { vkDestroyShaderModule(device_, fragmentModule, nullptr); }
            return false;
        }

        // 三套描述符隔离当前写入的附件，避免采样自身产生反馈环。
        const VkDescriptorSetLayoutBinding bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
        };
        VkDescriptorSetLayoutCreateInfo descriptorInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        descriptorInfo.bindingCount = static_cast<uint32_t>(std::size(bindings));
        descriptorInfo.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(device_, &descriptorInfo, nullptr, &descriptorLayout_) != VK_SUCCESS)
        {
            error = "Vulkan descriptor layout creation failed";
            vkDestroyShaderModule(device_, vertexModule, nullptr);
            vkDestroyShaderModule(device_, fragmentModule, nullptr);
            return false;
        }
        const VkDescriptorPoolSize poolSizes[] = {
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 3},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 21}
        };
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 3;
        poolInfo.poolSizeCount = static_cast<uint32_t>(std::size(poolSizes));
        poolInfo.pPoolSizes = poolSizes;
        if (vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_) != VK_SUCCESS)
        {
            error = "Vulkan descriptor pool creation failed";
            vkDestroyShaderModule(device_, vertexModule, nullptr);
            vkDestroyShaderModule(device_, fragmentModule, nullptr);
            return false;
        }
        const VkDescriptorSetLayout layouts[] = {descriptorLayout_, descriptorLayout_, descriptorLayout_};
        VkDescriptorSet sets[std::size(layouts)]{};
        VkDescriptorSetAllocateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        setInfo.descriptorPool = descriptorPool_;
        setInfo.descriptorSetCount = static_cast<uint32_t>(std::size(layouts));
        setInfo.pSetLayouts = layouts;
        if (vkAllocateDescriptorSets(device_, &setInfo, sets) != VK_SUCCESS)
        {
            error = "Vulkan descriptor allocation failed";
            vkDestroyShaderModule(device_, vertexModule, nullptr);
            vkDestroyShaderModule(device_, fragmentModule, nullptr);
            return false;
        }
        descriptorSet_ = sets[0];
        shadowSet_ = sets[1];
        captureSet_ = sets[2];
        WriteRasterSets();

        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &descriptorLayout_;
        if (vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipelineLayout_) != VK_SUCCESS)
        {
            error = "Vulkan pipeline layout creation failed";
            vkDestroyShaderModule(device_, vertexModule, nullptr);
            vkDestroyShaderModule(device_, fragmentModule, nullptr);
            return false;
        }

        const VkPipelineShaderStageCreateInfo stages[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                VK_SHADER_STAGE_VERTEX_BIT, vertexModule, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                VK_SHADER_STAGE_FRAGMENT_BIT, fragmentModule, "main", nullptr}
        };
        VkVertexInputBindingDescription vertexBinding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription attributes[] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)}
        };
        VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &vertexBinding;
        vertexInput.vertexAttributeDescriptionCount = 2;
        vertexInput.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState blendAttachment{};
        blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
            | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &blendAttachment;
        const VkDynamicState dynamicValues[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamicValues;
        VkGraphicsPipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &assembly;
        pipelineInfo.pViewportState = &viewport;
        pipelineInfo.pRasterizationState = &raster;
        pipelineInfo.pMultisampleState = &multisample;
        pipelineInfo.pDepthStencilState = &depth;
        pipelineInfo.pColorBlendState = &blend;
        pipelineInfo.pDynamicState = &dynamic;
        pipelineInfo.layout = pipelineLayout_;
        pipelineInfo.renderPass = renderPass_;
        pipelineInfo.subpass = 0;
        const auto result = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1,
            &pipelineInfo, nullptr, &pipeline_);
        if (result != VK_SUCCESS)
        {
            error = "Vulkan graphics pipeline creation failed";
            vkDestroyShaderModule(device_, vertexModule, nullptr);
            vkDestroyShaderModule(device_, fragmentModule, nullptr);
            return false;
        }
        depth.depthWriteEnable = VK_FALSE;
        depth.depthTestEnable = VK_FALSE;
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        // 网格仅混合颜色，保留背景纹理 alpha 供 ImGui 合成。
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
        const auto gridResult = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1,
            &pipelineInfo, nullptr, &gridPipeline_);
        if (gridResult != VK_SUCCESS)
        {
            error = "Vulkan grid pipeline creation failed";
            vkDestroyShaderModule(device_, vertexModule, nullptr);
            vkDestroyShaderModule(device_, fragmentModule, nullptr);
            return false;
        }
        vkDestroyShaderModule(device_, vertexModule, nullptr);
        vkDestroyShaderModule(device_, fragmentModule, nullptr);
        return true;
    }

    void VulkanRenderer::ReleasePipeline()
    {
        if (pipeline_) { vkDestroyPipeline(device_, pipeline_, nullptr); pipeline_ = VK_NULL_HANDLE; }
        if (gridPipeline_) { vkDestroyPipeline(device_, gridPipeline_, nullptr); gridPipeline_ = VK_NULL_HANDLE; }
        if (pipelineLayout_) { vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr); pipelineLayout_ = VK_NULL_HANDLE; }
        if (descriptorPool_) { vkDestroyDescriptorPool(device_, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }
        if (descriptorLayout_) { vkDestroyDescriptorSetLayout(device_, descriptorLayout_, nullptr); descriptorLayout_ = VK_NULL_HANDLE; }
        descriptorSet_ = VK_NULL_HANDLE;
        if (computePipeline_) { vkDestroyPipeline(device_, computePipeline_, nullptr); computePipeline_ = VK_NULL_HANDLE; }
        if (computePipelineLayout_) { vkDestroyPipelineLayout(device_, computePipelineLayout_, nullptr); computePipelineLayout_ = VK_NULL_HANDLE; }
        if (computeDescriptorPool_) { vkDestroyDescriptorPool(device_, computeDescriptorPool_, nullptr); computeDescriptorPool_ = VK_NULL_HANDLE; }
        if (computeDescriptorLayout_) { vkDestroyDescriptorSetLayout(device_, computeDescriptorLayout_, nullptr); computeDescriptorLayout_ = VK_NULL_HANDLE; }
        computeDescriptorSet_ = VK_NULL_HANDLE;
    }

    void VulkanRenderer::ReleaseBuffer(Buffer& buffer)
    {
        if (buffer.mapped && device_) { vkUnmapMemory(device_, buffer.memory); }
        if (buffer.handle && device_) { vkDestroyBuffer(device_, buffer.handle, nullptr); }
        if (buffer.memory && device_) { vkFreeMemory(device_, buffer.memory, nullptr); }
        buffer = {};
    }

    void VulkanRenderer::ReleaseTarget()
    {
        ReleaseRayScene();
        DropIbl();
        ReleaseBuffer(shaderTable_);
        ReleasePipeline();
        ReleaseCapture(shadowCapture_);
        ReleaseCapture(planeCapture_);
        ReleaseCapture(cubeCapture_);
        ReleaseCapture(fallbackCube_);
        ReleaseCapture(fallbackPlane_);
        if (colorSampler_) { vkDestroySampler(device_, colorSampler_, nullptr); colorSampler_ = VK_NULL_HANDLE; }
        if (shadowSampler_) { vkDestroySampler(device_, shadowSampler_, nullptr); shadowSampler_ = VK_NULL_HANDLE; }
        shadowSet_ = VK_NULL_HANDLE;
        captureSet_ = VK_NULL_HANDLE;
        if (framebuffer_) { vkDestroyFramebuffer(device_, framebuffer_, nullptr); framebuffer_ = VK_NULL_HANDLE; }
        if (renderPass_) { vkDestroyRenderPass(device_, renderPass_, nullptr); renderPass_ = VK_NULL_HANDLE; }
        if (colorView_) { vkDestroyImageView(device_, colorView_, nullptr); colorView_ = VK_NULL_HANDLE; }
        if (depthView_) { vkDestroyImageView(device_, depthView_, nullptr); depthView_ = VK_NULL_HANDLE; }
        if (colorImage_) { vkDestroyImage(device_, colorImage_, nullptr); colorImage_ = VK_NULL_HANDLE; }
        if (depthImage_) { vkDestroyImage(device_, depthImage_, nullptr); depthImage_ = VK_NULL_HANDLE; }
        if (colorMemory_) { vkFreeMemory(device_, colorMemory_, nullptr); colorMemory_ = VK_NULL_HANDLE; }
        if (depthMemory_) { vkFreeMemory(device_, depthMemory_, nullptr); depthMemory_ = VK_NULL_HANDLE; }
        ReleaseBuffer(readback_);
        ReleaseBuffer(uniforms_);
        ReleaseBuffer(rayObjects_);
        ReleaseBuffer(rayTriangles_);
        ReleaseBuffer(rayConstants_);
        glDeleteTextures(1, &displayTexture_);
        displayTexture_ = 0;
        width_ = 0;
        height_ = 0;
        computeImageInitialized_ = false;
    }

    void VulkanRenderer::Resize(int width, int height)
    {
        if (device_ == VK_NULL_HANDLE || width <= 0 || height <= 0
            || (width == width_ && height == height_)) { return; }
        vkDeviceWaitIdle(device_);
        ReleaseTarget();
        std::string error;
        if (!CreateTarget(width, height, error))
        {
            ReleaseTarget();
            throw std::runtime_error(error);
        }
    }

    void VulkanRenderer::Render(const Scene& scene, const Camera& camera)
    {
        if (!framebuffer_) { return; }
        std::string error;
        if (!LoadIbl(scene.GetEnvironment(), error))
        {
            ReportRenderError("Vulkan HDRI - " + error);
            return;
        }
        if (path_ == VulkanPath::Raster)
        {
            WriteRasterSets();
            RenderRaster(scene, camera);
            return;
        }
        RenderCompute(scene, camera);
    }

    void VulkanRenderer::RenderCompute(const Scene& scene, const Camera& camera)
    {
        if (!computePipeline_ || !computeDescriptorSet_ || !rayConstants_.mapped)
        {
            return;
        }
        std::vector<RayObject> objects;
        std::vector<RayTriangle> triangles;
        objects.reserve(scene.Objects().size());
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }
            const auto model = Model(object);
            const auto& material = object.Material();
            const auto& pattern = material.Pattern();
            const auto& noise = pattern.Noise();
            const int triangleOffset = static_cast<int>(triangles.size());
            if (object.Type() == ObjectType::Mesh)
            {
                for (std::size_t index = 0; index + 2 < object.MeshIndices().size(); index += 3)
                {
                    const auto read = [&](std::size_t offset)
                    {
                        return object.MeshPositions()[object.MeshIndices()[offset]];
                    };
                    triangles.push_back({glm::vec4(read(index), 1.0f),
                        glm::vec4(read(index + 1), 1.0f), glm::vec4(read(index + 2), 1.0f)});
                }
            }
            const int triangleCount = static_cast<int>(triangles.size()) - triangleOffset;
            const int objectType = object.Type() == ObjectType::Sphere ? 0
                : object.Type() == ObjectType::Plane ? 1
                    : object.Type() == ObjectType::Cube ? 2 : 3;
            const int patternType = pattern.Enabled() ? static_cast<int>(pattern.Type()) + 1 : 0;
            const float halfExtent = object.Type() == ObjectType::Plane ? 0.5f : 1.0f;
            objects.push_back({
                glm::inverse(model),
                glm::transpose(glm::inverse(model)),
                glm::inverse(pattern.GetTransform().Matrix()),
                pattern.GetTransform().Matrix(),
                glm::vec4(material.Color(), 1.0f),
                glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(), material.Shininess()),
                glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(), material.Roughness(), 0.0f),
                glm::vec4(pattern.A(), 1.0f),
                glm::vec4(pattern.B(), 1.0f),
                glm::vec4(halfExtent, std::abs(object.GetTransform().Scale().x), 0.0f, 0.0f),
                glm::vec4(noise.enabled() ? 1.0f : 0.0f, noise.strength(), noise.frequency(), 0.0f),
                glm::vec4(material.Reflective(), material.Transparency(), material.RefractiveIndex(), 0.0f),
                glm::ivec4(objectType, patternType, triangleOffset, triangleCount)
            });
        }

        const auto upload = [&](const auto& values, Buffer& buffer, VkBufferUsageFlags usage)
        {
            const VkDeviceSize required = std::max<VkDeviceSize>(
                values.size() * sizeof(values[0]), sizeof(values[0]));
            if (buffer.size < required)
            {
                ReleaseBuffer(buffer);
                std::string error;
                if (!CreateBuffer(required, usage,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        buffer, error))
                {
                    return false;
                }
            }
            if (!values.empty())
            {
                std::memcpy(buffer.mapped, values.data(), values.size() * sizeof(values[0]));
            }
            return true;
        };
        if (!upload(objects, rayObjects_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            || !upload(triangles, rayTriangles_, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))
        {
            return;
        }

        if (path_ == VulkanPath::RayTracing)
        {
            std::string error;
            if (!BuildRayScene(scene, error))
            {
                throw std::runtime_error(error);
            }
        }
        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const float halfView = std::tan(glm::radians(camera.Fov()) * 0.5f);
        const glm::vec3 forward = glm::normalize(camera.Target() - camera.Position());
        const glm::vec3 right = glm::normalize(glm::cross(forward, camera.Up()));
        const glm::vec3 up = glm::normalize(glm::cross(right, forward));
        const auto& environment = scene.GetEnvironment();
        const RayConstants constants{
            glm::ivec4(width_, height_, static_cast<int>(objects.size()), scene.RayBounces()),
            glm::vec4(camera.Position(), 1.0f),
            glm::vec4(forward, 0.0f),
            glm::vec4(right, 0.0f),
            glm::vec4(up, 0.0f),
            glm::vec4(halfView * std::min(1.0f, aspect), halfView / std::max(1.0f, aspect), 0.0f, 0.0f),
            scene.Light().PositionData(),
            scene.Light().IntensityData(),
            scene.Light().DirectionData(),
            glm::vec4(kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2], 1.0f),
            glm::vec4(environment.Enabled() ? 1.0f : 0.0f,
                environment.Background() ? 1.0f : 0.0f,
                environment.Intensity(), environment.Exposure()),
            glm::vec4(environment.Rotation(), 0.0f, 0.0f, 0.0f)
        };
        std::memcpy(rayConstants_.mapped, &constants, sizeof(constants));
        const VkDescriptorImageInfo outputInfo{VK_NULL_HANDLE, colorView_, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorBufferInfo objectInfo{rayObjects_.handle, 0, rayObjects_.size};
        const VkDescriptorBufferInfo triangleInfo{rayTriangles_.handle, 0, rayTriangles_.size};
        const VkDescriptorBufferInfo constantsInfo{rayConstants_.handle, 0, sizeof(RayConstants)};
        const VkDescriptorImageInfo iblInfos[] = {
            {iblSampler_, iblTextures_[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {iblSampler_, iblTextures_[1].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {iblSampler_, iblTextures_[2].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {iblSampler_, iblTextures_[3].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
        };
        const VkWriteDescriptorSet writes[] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 0, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outputInfo, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 1, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &objectInfo, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 2, 0, 1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &triangleInfo, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 3, 0, 1,
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &constantsInfo, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 5, 0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iblInfos[0], nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 6, 0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iblInfos[1], nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 7, 0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iblInfos[2], nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, computeDescriptorSet_, 8, 0, 1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iblInfos[3], nullptr, nullptr}
        };
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
        if (path_ == VulkanPath::RayTracing)
        {
            VkWriteDescriptorSetAccelerationStructureKHR acceleration{
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
            acceleration.accelerationStructureCount = 1;
            acceleration.pAccelerationStructures = &tlas_;
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.pNext = &acceleration;
            write.dstSet = computeDescriptorSet_;
            write.dstBinding = 4;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        }

        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkResetCommandBuffer(commandBuffer_, 0);
        vkBeginCommandBuffer(commandBuffer_, &begin);
        // Compute/RT 共用输出图像，写入后转为 transfer-source 供 UI readback。
        const auto shaderStage = path_ == VulkanPath::RayTracing
            ? VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        const auto before = ImageBarrier(colorImage_, computeImageInitialized_
            ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_GENERAL, computeImageInitialized_ ? VK_ACCESS_TRANSFER_READ_BIT : 0,
            VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdPipelineBarrier(commandBuffer_, computeImageInitialized_
            ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            shaderStage, 0, 0, nullptr, 0, nullptr, 1, &before);
        if (path_ == VulkanPath::RayTracing)
        {
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, computePipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR,
                computePipelineLayout_, 0, 1, &computeDescriptorSet_, 0, nullptr);
            const VkStridedDeviceAddressRegionKHR callable{};
            traceRays_(commandBuffer_, &raygenRegion_, &missRegion_, &hitRegion_, &callable,
                static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), 1);
        }
        else
        {
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE,
                computePipelineLayout_, 0, 1, &computeDescriptorSet_, 0, nullptr);
            vkCmdDispatch(commandBuffer_, static_cast<uint32_t>((width_ + 7) / 8),
                static_cast<uint32_t>((height_ + 7) / 8), 1);
        }
        const auto after = ImageBarrier(colorImage_, VK_IMAGE_LAYOUT_GENERAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        vkCmdPipelineBarrier(commandBuffer_, shaderStage,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &after);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), 1};
        vkCmdCopyImageToBuffer(commandBuffer_, colorImage_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            readback_.handle, 1, &copy);
        vkEndCommandBuffer(commandBuffer_);
        vkResetFences(device_, 1, &fence_);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commandBuffer_;
        if (vkQueueSubmit(queue_, 1, &submit, fence_) != VK_SUCCESS
            || vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        {
            throw std::runtime_error("Vulkan ray submission failed");
        }
        computeImageInitialized_ = true;
        UploadDisplay();
    }

    std::uintptr_t VulkanRenderer::Texture() const
    {
        return displayTexture_;
    }

    bool VulkanRenderer::Pick(const Scene& scene, const Camera& camera, const glm::vec2& mouse,
        const glm::vec2& origin, const glm::vec2& size, std::uint64_t& id) const
    {
        const Renderer picker;
        return picker.Pick(scene, camera, mouse, origin, size, id);
    }
}
