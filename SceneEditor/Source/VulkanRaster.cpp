#include "VulkanRenderer.h"
#include "PointShadows.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <glm/gtc/matrix_transform.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr uint32_t kCubeFaces = 6;
        constexpr uint32_t kRasterShadowSize = 1024;
        constexpr uint32_t kMaxCubeSize = 512;
        constexpr uint32_t kRasterPassCount = kCubeFaces * 2 + 2;
        constexpr float kRasterShadowNear = 0.05f;
        constexpr float kClipEpsilon = 0.001f;
        constexpr float kGamma = 2.2f;
        constexpr float kCubeFov = 90.0f;
        constexpr float kGridMarker = -1.0f;
        enum class RasterPass { Main, Shadow, Capture };

        constexpr glm::vec3 kDirections[] = {
            {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
        };
        constexpr glm::vec3 kUps[] = {
            {0,-1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {0,-1,0}, {0,-1,0}
        };

        glm::mat4 RasterModel(const SceneObject& object)
        {
            const auto size = object.Type() == ObjectType::Sphere
                ? glm::vec3(object.Radius()) : object.Type() == ObjectType::Plane
                    ? glm::vec3(object.PlaneSize().x, 1.0f, object.PlaneSize().y) : glm::vec3(1.0f);
            return glm::scale(object.GetTransform().Matrix(), size);
        }

        glm::mat4 VulkanProjection(const glm::mat4& projection, bool flipY)
        {
            glm::mat4 conversion(1.0f);
            conversion[2][2] = 0.5f;
            conversion[3][2] = 0.5f;
            conversion[1][1] = flipY ? -1.0f : 1.0f;
            return conversion * projection;
        }

        VkClearValue PackedDistance(float distance)
        {
            const uint32_t bits = std::bit_cast<uint32_t>(distance);
            VkClearValue value{};
            for (uint32_t channel = 0; channel < 4; ++channel)
            {
                value.color.float32[channel] = static_cast<float>((bits >> (channel * 8)) & 0xff) / 255.0f;
            }
            return value;
        }
    }

    bool VulkanRenderer::CreateCapture(Capture& target, uint32_t width, uint32_t height,
        bool cube, std::string& error)
    {
        target.width = width;
        target.height = height;
        target.layers = cube ? kCubeFaces : 1;
        const auto allocateImage = [&](VkFormat format, VkImageUsageFlags usage, uint32_t layers,
            VkImageCreateFlags flags, VkImage& image, VkDeviceMemory& memory)
        {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.flags = flags;
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = format;
            info.extent = {width, height, 1};
            info.mipLevels = 1;
            info.arrayLayers = layers;
            info.samples = VK_SAMPLE_COUNT_1_BIT;
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = usage;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            if (vkCreateImage(device_, &info, nullptr, &image) != VK_SUCCESS)
            {
                error = "Vulkan capture image creation failed";
                return false;
            }
            VkMemoryRequirements requirements{};
            vkGetImageMemoryRequirements(device_, image, &requirements);
            uint32_t memoryType = 0;
            if (!FindMemory(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, memoryType))
            {
                error = "Vulkan capture memory type unavailable";
                return false;
            }
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = memoryType;
            if (vkAllocateMemory(device_, &allocation, nullptr, &memory) != VK_SUCCESS
                || vkBindImageMemory(device_, image, memory, 0) != VK_SUCCESS)
            {
                error = "Vulkan capture memory allocation failed";
                return false;
            }
            return true;
        };
        if (!allocateImage(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                target.layers, cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0, target.image, target.memory)
            || !allocateImage(VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                1, 0, target.depth, target.depthMemory))
        {
            return false;
        }
        const auto createView = [&](VkImage image, VkFormat format, VkImageAspectFlags aspect,
            VkImageViewType type, uint32_t first, uint32_t layers, VkImageView& view)
        {
            VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            info.image = image;
            info.viewType = type;
            info.format = format;
            info.subresourceRange = {aspect, 0, 1, first, layers};
            if (vkCreateImageView(device_, &info, nullptr, &view) != VK_SUCCESS)
            {
                error = "Vulkan capture view creation failed";
                return false;
            }
            return true;
        };
        if (!createView(target.image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT,
                cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D, 0, target.layers, target.view)
            || !createView(target.depth, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_VIEW_TYPE_2D, 0, 1, target.depthView))
        {
            return false;
        }
        target.faces.resize(target.layers);
        target.framebuffers.resize(target.layers);
        for (uint32_t face = 0; face < target.layers; ++face)
        {
            if (!createView(target.image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_VIEW_TYPE_2D, face, 1, target.faces[face]))
            {
                return false;
            }
            const VkImageView attachments[] = {target.faces[face], target.depthView};
            VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            info.renderPass = renderPass_;
            info.attachmentCount = static_cast<uint32_t>(std::size(attachments));
            info.pAttachments = attachments;
            info.width = width;
            info.height = height;
            info.layers = 1;
            if (vkCreateFramebuffer(device_, &info, nullptr, &target.framebuffers[face]) != VK_SUCCESS)
            {
                error = "Vulkan capture framebuffer creation failed";
                return false;
            }
        }
        return true;
    }

    bool VulkanRenderer::CreateCaptures(std::string& error)
    {
        const auto cubeSize = std::min<uint32_t>(kMaxCubeSize, std::min(width_, height_));
        if (!CreateCapture(shadowCapture_, kRasterShadowSize, kRasterShadowSize, true, error)
            || !CreateCapture(planeCapture_, width_, height_, false, error)
            || !CreateCapture(cubeCapture_, cubeSize, cubeSize, true, error)
            || !CreateCapture(fallbackCube_, 1, 1, true, error)
            || !CreateCapture(fallbackPlane_, 1, 1, false, error))
        {
            return false;
        }
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler.magFilter = VK_FILTER_LINEAR;
        sampler.minFilter = VK_FILTER_LINEAR;
        sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (vkCreateSampler(device_, &sampler, nullptr, &colorSampler_) != VK_SUCCESS)
        {
            error = "Vulkan reflection sampler creation failed";
            return false;
        }
        // 距离以 float 位模式存入 RGBA8，必须逐样本比较，不能先线性插值位模式。
        sampler.magFilter = VK_FILTER_NEAREST;
        sampler.minFilter = VK_FILTER_NEAREST;
        if (vkCreateSampler(device_, &sampler, nullptr, &shadowSampler_) != VK_SUCCESS)
        {
            error = "Vulkan shadow sampler creation failed";
            return false;
        }
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkResetCommandBuffer(commandBuffer_, 0);
        vkBeginCommandBuffer(commandBuffer_, &begin);
        const Capture* targets[] = {&shadowCapture_, &planeCapture_, &cubeCapture_, &fallbackCube_, &fallbackPlane_};
        for (const auto* target : targets)
        {
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.image = target->image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, target->layers};
            vkCmdPipelineBarrier(commandBuffer_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
            const VkClearColorValue black{{0.0f, 0.0f, 0.0f, 1.0f}};
            vkCmdClearColorImage(commandBuffer_, target->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                &black, 1, &barrier.subresourceRange);
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(commandBuffer_, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
        vkEndCommandBuffer(commandBuffer_);
        vkResetFences(device_, 1, &fence_);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commandBuffer_;
        if (vkQueueSubmit(queue_, 1, &submit, fence_) != VK_SUCCESS
            || vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        {
            error = "Vulkan capture initialization failed";
            return false;
        }
        return true;
    }

    void VulkanRenderer::ReleaseCapture(Capture& target)
    {
        for (auto framebuffer : target.framebuffers)
        {
            if (framebuffer) { vkDestroyFramebuffer(device_, framebuffer, nullptr); }
        }
        for (auto face : target.faces)
        {
            if (face) { vkDestroyImageView(device_, face, nullptr); }
        }
        if (target.view) { vkDestroyImageView(device_, target.view, nullptr); }
        if (target.depthView) { vkDestroyImageView(device_, target.depthView, nullptr); }
        if (target.image) { vkDestroyImage(device_, target.image, nullptr); }
        if (target.depth) { vkDestroyImage(device_, target.depth, nullptr); }
        if (target.memory) { vkFreeMemory(device_, target.memory, nullptr); }
        if (target.depthMemory) { vkFreeMemory(device_, target.depthMemory, nullptr); }
        target = {};
    }

    void VulkanRenderer::WriteRasterSets()
    {
        const VkDescriptorSet sets[] = {descriptorSet_, shadowSet_, captureSet_};
        for (size_t index = 0; index < std::size(sets); ++index)
        {
            const VkDescriptorBufferInfo buffer{uniforms_.handle, 0, sizeof(Uniforms)};
            const VkDescriptorImageInfo images[] = {
                {shadowSampler_, index == 1 ? fallbackCube_.view : shadowCapture_.view,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {colorSampler_, index == 0 ? planeCapture_.view : fallbackPlane_.view,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {colorSampler_, index == 0 ? cubeCapture_.view : fallbackCube_.view,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {iblSampler_, iblTextures_[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {iblSampler_, iblTextures_[1].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {iblSampler_, iblTextures_[2].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {iblSampler_, iblTextures_[3].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
            };
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = sets[index];
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            write.pBufferInfo = &buffer;
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
            for (uint32_t binding = 1; binding <= 3; ++binding)
            {
                write.dstBinding = binding;
                write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                write.pBufferInfo = nullptr;
                write.pImageInfo = &images[binding - 1];
                vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
            }
            if (iblSampler_)
            {
                for (uint32_t binding = 4; binding <= 7; ++binding)
                {
                    write.dstBinding = binding;
                    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                    write.pBufferInfo = nullptr;
                    write.pImageInfo = &images[binding - 1];
                    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
                }
            }
        }
    }

    void VulkanRenderer::DrawMesh(const SceneObject* object)
    {
        const Buffer* vertices = &planeVertices_;
        const Buffer* indices = &planeIndices_;
        uint32_t count = planeIndexCount_;
        if (object && object->Type() == ObjectType::Sphere)
        {
            vertices = &sphereVertices_;
            indices = &sphereIndices_;
            count = sphereIndexCount_;
        }
        else if (object && object->Type() == ObjectType::Cube)
        {
            vertices = &cubeVertices_;
            indices = &cubeIndices_;
            count = cubeIndexCount_;
        }
        else if (object && object->Type() == ObjectType::Mesh)
        {
            const auto& mesh = objectMeshes_.at(object->Id());
            vertices = &mesh.vertices;
            indices = &mesh.indices;
            count = mesh.indexCount;
        }
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &vertices->handle, &offset);
        vkCmdBindIndexBuffer(commandBuffer_, indices->handle, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(commandBuffer_, count, 1, 0, 0, 0);
    }

    void VulkanRenderer::RenderRaster(const Scene& scene, const Camera& camera)
    {
        if (!pipeline_) { return; }
        // 一帧最多 6 阴影面 + 1 平面反射 + 6 球面反射 + 1 主视图。
        const auto required = uniformStride_ * (scene.Objects().size() + 1) * kRasterPassCount;
        if (required > std::numeric_limits<uint32_t>::max())
        {
            throw std::runtime_error("Vulkan dynamic uniform offsets exceed 32 bits");
        }
        if (required > uniforms_.size)
        {
            ReleaseBuffer(uniforms_);
            std::string error;
            if (!CreateBuffer(required, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    uniforms_, error))
            {
                throw std::runtime_error(error);
            }
            WriteRasterSets();
        }
        for (auto it = objectMeshes_.begin(); it != objectMeshes_.end();)
        {
            const auto* object = scene.Find(it->first);
            if (object && object->Type() == ObjectType::Mesh && it->second.path == object->ModelPath()
                && it->second.source.lock() == object->Geometry()
                && it->second.indexCount == object->MeshIndices().size())
            {
                ++it;
                continue;
            }
            ReleaseObjectMesh(it->second);
            it = objectMeshes_.erase(it);
        }
        const SceneObject* plane = nullptr;
        const SceneObject* sphere = nullptr;
        std::vector<const SceneObject*> objects;
        float shadowFar = kRasterShadowNear + 1.0f;
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible()) { continue; }
            if (object.Type() == ObjectType::Mesh)
            {
                auto& mesh = objectMeshes_[object.Id()];
                std::string error;
                if (!mesh.indexCount && !CreateObjectMesh(object, mesh, error))
                {
                    throw std::runtime_error(error.empty() ? "Invalid Vulkan raster mesh" : error);
                }
            }
            objects.push_back(&object);
            if (object.Material().Reflective() > 0.0f)
            {
                if (!plane && object.Type() == ObjectType::Plane) { plane = &object; }
                if (!sphere && object.Type() == ObjectType::Sphere) { sphere = &object; }
            }
            const auto model = RasterModel(object);
            const auto include = [&](const glm::vec3& point)
            {
                const glm::vec3 world = model * glm::vec4(point, 1.0f);
                shadowFar = std::max(shadowFar, glm::length(world - scene.Light().Position()) + 1.0f);
            };
            if (object.Type() == ObjectType::Mesh)
            {
                for (const auto& point : object.MeshPositions()) { include(point); }
                continue;
            }
            const auto extent = object.Type() == ObjectType::Plane
                ? glm::vec3(0.5f, 0.0f, 0.5f) : glm::vec3(1.0f);
            for (int corner = 0; corner < 8; ++corner)
            {
                include(extent * glm::vec3((corner & 1) ? 1.0f : -1.0f,
                    (corner & 2) ? 1.0f : -1.0f, (corner & 4) ? 1.0f : -1.0f));
            }
        }
        const bool directional = scene.Light().Type() == LightType::Directional;
        const auto directionalShadow = directional ? DirectionalShadow(scene) : glm::mat4(1.0f);
        const auto projection = VulkanProjection(camera.Projection(static_cast<float>(width_) / height_), true);
        glm::mat4 reflectionProjection(1.0f);
        glm::vec4 clipPlane(0.0f);
        glm::vec3 reflectionEye(0.0f);
        if (plane)
        {
            const auto model = RasterModel(*plane);
            const glm::vec3 point = model * glm::vec4(0, 0, 0, 1);
            auto normal = glm::normalize(glm::mat3(glm::transpose(glm::inverse(model))) * glm::vec3(0, 1, 0));
            if (glm::dot(camera.Position() - point, normal) < 0.0f) { normal = -normal; }
            const auto reflectPoint = [&](const glm::vec3& value)
            {
                return value - 2.0f * glm::dot(value - point, normal) * normal;
            };
            reflectionEye = reflectPoint(camera.Position());
            const auto reflectedUp = camera.Up() - 2.0f * glm::dot(camera.Up(), normal) * normal;
            reflectionProjection = projection * glm::lookAt(reflectionEye, reflectPoint(camera.Target()), reflectedUp);
            clipPlane = glm::vec4(normal, -glm::dot(normal, point));
        }
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkResetCommandBuffer(commandBuffer_, 0);
        vkBeginCommandBuffer(commandBuffer_, &begin);
        uint32_t drawIndex = 0;
        const auto bind = [&](const Uniforms& data, VkDescriptorSet set)
        {
            const auto offset = static_cast<uint32_t>(uniformStride_ * drawIndex++);
            std::memcpy(static_cast<char*>(uniforms_.mapped) + offset, &data, sizeof(data));
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipelineLayout_, 0, 1, &set, 1, &offset);
        };
        const auto drawPass = [&](VkFramebuffer framebuffer, uint32_t width, uint32_t height,
            const glm::mat4& viewProjection, const glm::vec3& eye, RasterPass pass,
            std::uint64_t excluded, bool clip, bool clearOnly = false)
        {
            const glm::vec3 background(kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2]);
            const auto clearColor = pass == RasterPass::Capture
                ? glm::pow(background, glm::vec3(kGamma)) : background;
            VkClearValue clears[2]{};
            clears[0].color = {{clearColor.r, clearColor.g, clearColor.b, 1.0f}};
            clears[1].depthStencil = {1.0f, 0};
            if (pass == RasterPass::Shadow) { clears[0] = PackedDistance(shadowFar); }
            VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            info.renderPass = renderPass_;
            info.framebuffer = framebuffer;
            info.renderArea.extent = {width, height};
            info.clearValueCount = static_cast<uint32_t>(std::size(clears));
            info.pClearValues = clears;
            vkCmdBeginRenderPass(commandBuffer_, &info, VK_SUBPASS_CONTENTS_INLINE);
            if (clearOnly)
            {
                vkCmdEndRenderPass(commandBuffer_);
                return;
            }
            const VkViewport viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
            const VkRect2D scissor{{0, 0}, {width, height}};
            vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
            vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
            Uniforms base{};
            base.viewProjection = viewProjection;
            base.inverseViewProjection = glm::inverse(viewProjection);
            base.reflectionProjection = reflectionProjection;
            base.lightPosition = scene.Light().PositionData();
            base.intensity = scene.Light().IntensityData();
            base.lightDirection = scene.Light().DirectionData();
            base.directionalShadow = directionalShadow;
            base.eye = glm::vec4(eye, 1);
            base.flags = glm::vec4(0, 0, static_cast<float>(pass), clip ? 1 : 0);
            base.clipPlane = clipPlane;
            base.shadow = glm::vec4(kRasterShadowNear, shadowFar, 2.0f / kRasterShadowSize,
                scene.Light().RasterShadows() ? 1 : 0);
            const auto& environment = scene.GetEnvironment();
            base.iblData = glm::vec4(environment.Enabled() ? 1.0f : 0.0f,
                environment.Background() ? 1.0f : 0.0f,
                environment.Intensity(), environment.Exposure());
            base.iblRotation = glm::vec4(environment.Rotation(), 0, 0, 0);
            if (pass != RasterPass::Shadow && environment.Enabled() && environment.Background())
            {
                auto sky = base;
                sky.flags.y = 1.0f;
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline_);
                bind(sky, pass == RasterPass::Capture ? captureSet_ : descriptorSet_);
                vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
            }
            if (pass == RasterPass::Main)
            {
                auto grid = base;
                grid.model = glm::scale(glm::mat4(1.0f), glm::vec3(kGridExtent, 1, kGridExtent));
                grid.inverseModel = glm::inverse(grid.model);
                grid.color = glm::vec4(background, 1);
                grid.material.x = kGridMarker;
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline_);
                bind(grid, descriptorSet_);
                DrawMesh(nullptr);
            }
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
            for (const auto* object : objects)
            {
                if (object->Id() == excluded) { continue; }
                const auto& material = object->Material();
                // 与已有光栅阴影分支一致，透明表面不写入硬阴影距离图。
                if (pass == RasterPass::Shadow && material.Transparency() > 0.0f) { continue; }
                auto values = base;
                const auto& pattern = material.Pattern();
                const auto& noise = pattern.Noise();
                values.model = RasterModel(*object);
                values.inverseModel = glm::inverse(values.model);
                values.gradientTransform = pattern.GetTransform().Matrix();
                values.inversePattern = glm::inverse(values.gradientTransform);
                values.color = glm::vec4(object->Color(), 1);
                values.material = glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(), material.Shininess());
                values.pbr = glm::vec4(material.PbrEnabled() ? 1 : 0, material.Metallic(), material.Roughness(), 0);
                values.patternA = glm::vec4(pattern.A(), 1);
                values.patternB = glm::vec4(pattern.B(), 1);
                values.gradient = glm::vec4(object->Type() == ObjectType::Plane ? 0.5f : 1.0f,
                    std::abs(object->GetTransform().Scale().x),
                    pattern.Enabled() ? static_cast<int>(pattern.Type()) + 1 : 0,
                    object->Type() == ObjectType::Plane ? 1 : 0);
                values.perlin = glm::vec4(noise.enabled() ? 1 : 0, noise.strength(), noise.frequency(), 0);
                values.flags.x = pass == RasterPass::Main && object->Id() == scene.SelectedId() ? 1.0f : 0.0f;
                values.optical = glm::vec4(material.Reflective(),
                    pass == RasterPass::Main && object == plane ? 1 : 0,
                    pass == RasterPass::Main && object == sphere ? 1 : 0, 0);
                bind(values, pass == RasterPass::Shadow ? shadowSet_
                    : pass == RasterPass::Capture ? captureSet_ : descriptorSet_);
                DrawMesh(object);
            }
            vkCmdEndRenderPass(commandBuffer_);
        };
        const auto readyToSample = [&](const Capture& target)
        {
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = target.image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, target.layers};
            vkCmdPipelineBarrier(commandBuffer_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        };
        // Cubemap 的 t 轴约定与 2D 视口相反，此处不额外翻转投影 Y。
        const auto shadowProjection = VulkanProjection(glm::perspective(glm::radians(kCubeFov),
            1.0f, kRasterShadowNear, shadowFar), false);
        for (uint32_t face = 0; face < kCubeFaces; ++face)
        {
            const auto view = glm::lookAt(scene.Light().Position(), scene.Light().Position() + kDirections[face], kUps[face]);
            // 正交深度存于 +X。其余面只清空，使整张 Cube 可切换为采样状态。
            const auto viewProjection = directional
                ? VulkanProjection(directionalShadow, false) : shadowProjection * view;
            drawPass(shadowCapture_.framebuffers[face], shadowCapture_.width, shadowCapture_.height,
                viewProjection, scene.Light().Position(), RasterPass::Shadow, 0, false, directional && face != 0);
        }
        readyToSample(shadowCapture_);
        if (plane)
        {
            drawPass(planeCapture_.framebuffers[0], planeCapture_.width, planeCapture_.height,
                reflectionProjection, reflectionEye, RasterPass::Capture, plane->Id(), true);
            readyToSample(planeCapture_);
        }
        if (sphere)
        {
            const glm::vec3 center = RasterModel(*sphere) * glm::vec4(0, 0, 0, 1);
            const auto cubeProjection = VulkanProjection(glm::perspective(glm::radians(kCubeFov),
                1.0f, kNearPlane, kFarPlane), false);
            for (uint32_t face = 0; face < kCubeFaces; ++face)
            {
                drawPass(cubeCapture_.framebuffers[face], cubeCapture_.width, cubeCapture_.height,
                    cubeProjection * glm::lookAt(center, center + kDirections[face], kUps[face]),
                    center, RasterPass::Capture, sphere->Id(), false);
            }
            readyToSample(cubeCapture_);
        }
        drawPass(framebuffer_, width_, height_, projection * camera.View(), camera.Position(), RasterPass::Main, 0, false);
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
            throw std::runtime_error("Vulkan raster submission failed");
        }
        UploadDisplay();
    }
}
