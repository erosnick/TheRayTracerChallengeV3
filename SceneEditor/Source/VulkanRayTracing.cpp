#include "VulkanRenderer.h"
#include "ShaderFiles.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr uint32_t kRayGroupCount = 3;
        constexpr float kBoundsPadding = 0.0001f;

        VkDeviceSize AlignRay(VkDeviceSize value, VkDeviceSize alignment)
        {
            return (value + alignment - 1) / alignment * alignment;
        }
    }

    VkDeviceAddress VulkanRenderer::Address(const Buffer& buffer) const
    {
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = buffer.handle;
        return vkGetBufferDeviceAddress(device_, &info);
    }

    bool VulkanRenderer::CreateRayPipeline(std::string& error)
    {
        // SBT 三组依次对应 raygen、miss、procedural hit，hit 组包含 closest 与 intersection。
        const wchar_t* paths[] = {L"Vulkan/RayTrace.rgen.spv", L"Vulkan/RayTrace.rmiss.spv",
            L"Vulkan/RayTrace.rchit.spv", L"Vulkan/RayTrace.rint.spv"};
        const VkShaderStageFlagBits kinds[] = {VK_SHADER_STAGE_RAYGEN_BIT_KHR,
            VK_SHADER_STAGE_MISS_BIT_KHR, VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
            VK_SHADER_STAGE_INTERSECTION_BIT_KHR};
        std::array<VkShaderModule, std::size(paths)> modules{};
        const auto release = [&]()
        {
            for (auto module : modules)
            {
                if (module) { vkDestroyShaderModule(device_, module, nullptr); }
            }
        };
        std::array<VkPipelineShaderStageCreateInfo, std::size(paths)> stages{};
        for (size_t index = 0; index < std::size(paths); ++index)
        {
            std::ifstream input(shader_files::Path(paths[index]), std::ios::binary | std::ios::ate);
            const auto size = input ? static_cast<std::streamoff>(input.tellg()) : 0;
            if (size <= 0 || size % sizeof(uint32_t) != 0)
            {
                error = "Vulkan RT SPIR-V missing or invalid";
                release();
                return false;
            }
            std::vector<uint32_t> code(static_cast<size_t>(size) / sizeof(uint32_t));
            input.seekg(0);
            input.read(reinterpret_cast<char*>(code.data()), size);
            VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            moduleInfo.codeSize = static_cast<size_t>(size);
            moduleInfo.pCode = code.data();
            if (!input || vkCreateShaderModule(device_, &moduleInfo, nullptr, &modules[index]) != VK_SUCCESS)
            {
                error = "Vulkan RT shader creation failed";
                release();
                return false;
            }
            stages[index] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            stages[index].stage = kinds[index];
            stages[index].module = modules[index];
            stages[index].pName = "main";
        }
        std::array<VkRayTracingShaderGroupCreateInfoKHR, kRayGroupCount> groups{};
        for (auto& group : groups)
        {
            group = {VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR};
            group.generalShader = VK_SHADER_UNUSED_KHR;
            group.closestHitShader = VK_SHADER_UNUSED_KHR;
            group.anyHitShader = VK_SHADER_UNUSED_KHR;
            group.intersectionShader = VK_SHADER_UNUSED_KHR;
        }
        groups[0].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        groups[0].generalShader = 0;
        groups[1].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        groups[1].generalShader = 1;
        groups[2].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR;
        groups[2].closestHitShader = 2;
        groups[2].intersectionShader = 3;
        VkRayTracingPipelineCreateInfoKHR info{VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR};
        info.stageCount = static_cast<uint32_t>(stages.size());
        info.pStages = stages.data();
        info.groupCount = static_cast<uint32_t>(groups.size());
        info.pGroups = groups.data();
        // 路径栈留在 raygen，closest 不再次发射射线，因此硬件递归深度只需 1。
        info.maxPipelineRayRecursionDepth = 1;
        info.layout = computePipelineLayout_;
        const auto result = createRayPipelines_(device_, VK_NULL_HANDLE, VK_NULL_HANDLE,
            1, &info, nullptr, &computePipeline_);
        release();
        if (result != VK_SUCCESS)
        {
            error = "Vulkan KHR Ray Tracing pipeline creation failed";
            return false;
        }

        VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayProperties{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &rayProperties;
        vkGetPhysicalDeviceProperties2(physicalDevice_, &properties);
        const auto handleSize = rayProperties.shaderGroupHandleSize;
        const auto stride = AlignRay(handleSize, rayProperties.shaderGroupHandleAlignment);
        const auto recordSize = AlignRay(stride, rayProperties.shaderGroupBaseAlignment);
        const auto tableSize = recordSize * groups.size() + rayProperties.shaderGroupBaseAlignment;
        if (!CreateBuffer(tableSize, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR
                | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                shaderTable_, error))
        {
            return false;
        }
        std::vector<uint8_t> handles(handleSize * groups.size());
        if (rayGroupHandles_(device_, computePipeline_, 0, static_cast<uint32_t>(groups.size()),
                handles.size(), handles.data()) != VK_SUCCESS)
        {
            error = "Vulkan RT shader group handle query failed";
            return false;
        }
        const auto base = Address(shaderTable_);
        const auto aligned = AlignRay(base, rayProperties.shaderGroupBaseAlignment);
        auto* destination = static_cast<uint8_t*>(shaderTable_.mapped) + aligned - base;
        for (size_t index = 0; index < groups.size(); ++index)
        {
            std::memcpy(destination + index * recordSize, handles.data() + index * handleSize, handleSize);
        }
        raygenRegion_ = {aligned, stride, stride};
        missRegion_ = {aligned + recordSize, stride, stride};
        hitRegion_ = {aligned + recordSize * 2, stride, stride};
        return true;
    }

    bool VulkanRenderer::BuildAcceleration(VkAccelerationStructureTypeKHR type,
        const VkAccelerationStructureGeometryKHR& geometry, uint32_t count,
        VkAccelerationStructureKHR& result, Buffer& storage, std::string& error)
    {
        VkAccelerationStructureBuildGeometryInfoKHR build{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        build.type = type;
        build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        build.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        build.geometryCount = 1;
        build.pGeometries = &geometry;
        VkAccelerationStructureBuildSizesInfoKHR sizes{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        accelerationSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
            &build, &count, &sizes);
        if (!CreateBuffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR
                | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, storage, error))
        {
            return false;
        }
        VkAccelerationStructureCreateInfoKHR create{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        create.buffer = storage.handle;
        create.size = sizes.accelerationStructureSize;
        create.type = type;
        if (createAcceleration_(device_, &create, nullptr, &result) != VK_SUCCESS)
        {
            error = "Vulkan acceleration structure creation failed";
            return false;
        }
        VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationProperties{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &accelerationProperties;
        vkGetPhysicalDeviceProperties2(physicalDevice_, &properties);
        const auto alignment = accelerationProperties.minAccelerationStructureScratchOffsetAlignment;
        ReleaseBuffer(rayScratch_);
        if (!CreateBuffer(sizes.buildScratchSize + alignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
                | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                rayScratch_, error))
        {
            return false;
        }
        build.dstAccelerationStructure = result;
        build.scratchData.deviceAddress = AlignRay(Address(rayScratch_), alignment);
        VkAccelerationStructureBuildRangeInfoKHR range{};
        range.primitiveCount = count;
        const auto* ranges = &range;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkResetCommandBuffer(commandBuffer_, 0);
        vkBeginCommandBuffer(commandBuffer_, &begin);
        buildAcceleration_(commandBuffer_, 1, &build, &ranges);
        // BLAS 构建结果同时供 TLAS 构建和 RT traversal 使用。
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkCmdPipelineBarrier(commandBuffer_, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR,
            0, 1, &barrier, 0, nullptr, 0, nullptr);
        vkEndCommandBuffer(commandBuffer_);
        vkResetFences(device_, 1, &fence_);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commandBuffer_;
        if (vkQueueSubmit(queue_, 1, &submit, fence_) != VK_SUCCESS
            || vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        {
            error = "Vulkan acceleration structure build submission failed";
            return false;
        }
        return true;
    }

    bool VulkanRenderer::BuildRayScene(const Scene& scene, std::string& error)
    {
        std::vector<VkAabbPositionsKHR> bounds;
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible()) { continue; }
            auto model = object.GetTransform().Matrix();
            if (object.Type() == ObjectType::Sphere)
            {
                model = glm::scale(model, glm::vec3(object.Radius()));
            }
            if (object.Type() == ObjectType::Plane)
            {
                model = glm::scale(model, glm::vec3(object.PlaneSize().x, 1.0f, object.PlaneSize().y));
            }
            glm::vec3 lower(std::numeric_limits<float>::max());
            glm::vec3 upper(std::numeric_limits<float>::lowest());
            const auto include = [&](const glm::vec3& point)
            {
                const glm::vec3 world = model * glm::vec4(point, 1.0f);
                lower = glm::min(lower, world);
                upper = glm::max(upper, world);
            };
            if (object.Type() == ObjectType::Mesh)
            {
                for (const auto& point : object.MeshPositions()) { include(point); }
                if (object.MeshPositions().empty()) { include(glm::vec3(0.0f)); }
            }
            else
            {
                const auto extent = object.Type() == ObjectType::Plane
                    ? glm::vec3(0.5f, 0.0f, 0.5f) : glm::vec3(1.0f);
                for (int corner = 0; corner < 8; ++corner)
                {
                    include(extent * glm::vec3((corner & 1) ? 1.0f : -1.0f,
                        (corner & 2) ? 1.0f : -1.0f, (corner & 4) ? 1.0f : -1.0f));
                }
            }
            lower -= kBoundsPadding;
            upper += kBoundsPadding;
            bounds.push_back({lower.x, lower.y, lower.z, upper.x, upper.y, upper.z});
        }
        // 空场景用一个不会被 intersection 接受的占位 AABB。
        if (bounds.empty()) { bounds.push_back({0, 0, 0, kBoundsPadding, kBoundsPadding, kBoundsPadding}); }
        if (tlas_ && cachedBounds_.size() == bounds.size()
            && std::memcmp(cachedBounds_.data(), bounds.data(), bounds.size() * sizeof(bounds[0])) == 0)
        {
            return true;
        }
        ReleaseRayScene();
        const auto upload = [&](const void* data, size_t bytes, Buffer& buffer)
        {
            if (!CreateBuffer(bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
                    | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buffer, error))
            {
                return false;
            }
            std::memcpy(buffer.mapped, data, bytes);
            return true;
        };
        if (!upload(bounds.data(), bounds.size() * sizeof(bounds[0]), rayBounds_)) { return false; }
        // primitive ID 与可见对象 SSBO 的索引一致，变换后的世界 AABB 不缩放射线参数。
        VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        geometry.geometryType = VK_GEOMETRY_TYPE_AABBS_KHR;
        geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
        geometry.geometry.aabbs = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR};
        geometry.geometry.aabbs.data.deviceAddress = Address(rayBounds_);
        geometry.geometry.aabbs.stride = sizeof(bounds[0]);
        if (!BuildAcceleration(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, geometry,
                static_cast<uint32_t>(bounds.size()), blas_, blasStorage_, error)) { return false; }
        VkAccelerationStructureDeviceAddressInfoKHR address{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        address.accelerationStructure = blas_;
        VkAccelerationStructureInstanceKHR instance{};
        instance.transform.matrix[0][0] = 1.0f;
        instance.transform.matrix[1][1] = 1.0f;
        instance.transform.matrix[2][2] = 1.0f;
        instance.mask = 0xff;
        instance.accelerationStructureReference = accelerationAddress_(device_, &address);
        if (!upload(&instance, sizeof(instance), rayInstances_)) { return false; }
        geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        geometry.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
        geometry.geometry.instances.data.deviceAddress = Address(rayInstances_);
        if (!BuildAcceleration(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, geometry,
                1, tlas_, tlasStorage_, error)) { return false; }
        cachedBounds_ = std::move(bounds);
        return true;
    }

    void VulkanRenderer::ReleaseRayScene()
    {
        if (tlas_) { destroyAcceleration_(device_, tlas_, nullptr); tlas_ = VK_NULL_HANDLE; }
        if (blas_) { destroyAcceleration_(device_, blas_, nullptr); blas_ = VK_NULL_HANDLE; }
        ReleaseBuffer(tlasStorage_);
        ReleaseBuffer(blasStorage_);
        ReleaseBuffer(rayBounds_);
        ReleaseBuffer(rayInstances_);
        ReleaseBuffer(rayScratch_);
        cachedBounds_.clear();
    }
}
