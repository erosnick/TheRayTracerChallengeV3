#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glad/gl.h>
#include <glm/mat4x4.hpp>
#include <vulkan/vulkan.h>

#include "Rhi.h"
#include "Environment.h"

namespace scene_editor
{
    enum class VulkanPath
    {
        Raster,
        Compute,
        RayTracing
    };

    class VulkanRenderer final : public IViewportBackend
    {
    public:
        explicit VulkanRenderer(VulkanPath path);
        ~VulkanRenderer() override;

        bool Init(std::string& error) override;
        void Shutdown() override;
        void Resize(int width, int height) override;
        void Render(const Scene& scene, const Camera& camera) override;
        std::uintptr_t Texture() const override;
        bool Pick(const Scene& scene, const Camera& camera,
            const glm::vec2& mouse, const glm::vec2& origin,
            const glm::vec2& size, std::uint64_t& id) const override;

    private:
        struct Buffer
        {
            VkBuffer handle = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkDeviceSize size = 0;
            void* mapped = nullptr;
        };

        struct Vertex
        {
            glm::vec3 position;
            glm::vec3 normal;
        };

        // 对应 RasterData.glsl 的 std140 UBO，每个 draw 使用独立动态偏移。
        struct Uniforms
        {
            glm::mat4 viewProjection;
            glm::mat4 inverseViewProjection;
            glm::mat4 model;
            glm::mat4 inverseModel;
            glm::mat4 inversePattern;
            glm::mat4 gradientTransform;
            glm::mat4 reflectionProjection;
            glm::vec4 color;
            glm::vec4 lightPosition;
            glm::vec4 intensity;
            glm::vec4 material;
            glm::vec4 pbr;
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 gradient;
            glm::vec4 perlin;
            glm::vec4 eye;
            glm::vec4 flags;
            glm::vec4 clipPlane;
            glm::vec4 optical;
            glm::vec4 shadow;
            glm::vec4 iblData;
            glm::vec4 iblRotation;
            glm::vec4 lightDirection;
            glm::mat4 directionalShadow;
        };

        struct Capture
        {
            VkImage image = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
            VkImage depth = VK_NULL_HANDLE;
            VkDeviceMemory depthMemory = VK_NULL_HANDLE;
            VkImageView depthView = VK_NULL_HANDLE;
            std::vector<VkImageView> faces;
            std::vector<VkFramebuffer> framebuffers;
            uint32_t width = 0;
            uint32_t height = 0;
            uint32_t layers = 0;
        };

        struct ObjectMesh
        {
            std::string path;
            std::weak_ptr<const model::Part> source;
            Buffer vertices;
            Buffer indices;
            uint32_t indexCount = 0;
        };

        // 对应 RayScene.glsl 的 std430 SSBO，可见对象索引即 BLAS primitive ID。
        struct alignas(16) RayObject
        {
            glm::mat4 inverseModel;
            glm::mat4 normalModel;
            glm::mat4 inversePattern;
            glm::mat4 gradientTransform;
            glm::vec4 color;
            glm::vec4 material;
            glm::vec4 pbr;
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 gradient;
            glm::vec4 perlin;
            glm::vec4 optical;
            glm::ivec4 type;
        };

        struct alignas(16) RayTriangle
        {
            glm::vec4 a;
            glm::vec4 b;
            glm::vec4 c;
        };

        // Compute 与 RT 共用相机、光源和输出尺寸的 std140 UBO。
        struct alignas(16) RayConstants
        {
            glm::ivec4 resolution;
            glm::vec4 cameraPosition;
            glm::vec4 forward;
            glm::vec4 right;
            glm::vec4 up;
            glm::vec4 cameraScale;
            glm::vec4 lightPosition;
            glm::vec4 intensity;
            glm::vec4 lightDirection;
            glm::vec4 background;
            glm::vec4 iblData;
            glm::vec4 iblRotation;
        };

        struct IblTexture
        {
            VkImage image = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
        };

        bool CreateDevice(std::string& error);
        bool CreateTarget(int width, int height, std::string& error);
        bool CreatePipeline(std::string& error);
        bool CreateCaptures(std::string& error);
        bool CreateCapture(Capture& capture, uint32_t width, uint32_t height,
            bool cube, std::string& error);
        void ReleaseCapture(Capture& capture);
        void WriteRasterSets();
        void RenderRaster(const Scene& scene, const Camera& camera);
        void DrawMesh(const SceneObject* object);
        bool CreateComputePipeline(std::string& error);
        bool LoadIbl(const Environment& environment, std::string& error);
        bool MakeIblMap(const IblData& data, int index, IblTexture& texture,
            std::string& error);
        void DropIbl();
        bool CreateRayPipeline(std::string& error);
        bool BuildRayScene(const Scene& scene, std::string& error);
        bool BuildAcceleration(VkAccelerationStructureTypeKHR type,
            const VkAccelerationStructureGeometryKHR& geometry, uint32_t count,
            VkAccelerationStructureKHR& result, Buffer& storage, std::string& error);
        VkDeviceAddress Address(const Buffer& buffer) const;
        void ReleaseRayScene();
        bool CreateGeometry(std::string& error);
        bool CreateObjectMesh(const SceneObject& object, ObjectMesh& mesh, std::string& error);
        bool CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
            VkMemoryPropertyFlags properties, Buffer& buffer, std::string& error);
        bool FindMemory(uint32_t bits, VkMemoryPropertyFlags properties, uint32_t& index) const;
        void ReleaseTarget();
        void ReleaseBuffer(Buffer& buffer);
        void ReleasePipeline();
        void RenderCompute(const Scene& scene, const Camera& camera);
        void ReleaseGeometry();
        void ReleaseObjectMesh(ObjectMesh& mesh);
        void UploadDisplay();

        VulkanPath path_;
        VkInstance instance_ = VK_NULL_HANDLE;
        VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
        VkDevice device_ = VK_NULL_HANDLE;
        VkQueue queue_ = VK_NULL_HANDLE;
        uint32_t queueFamily_ = 0;
        VkCommandPool commandPool_ = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
        VkFence fence_ = VK_NULL_HANDLE;
        VkImage colorImage_ = VK_NULL_HANDLE;
        VkDeviceMemory colorMemory_ = VK_NULL_HANDLE;
        VkImageView colorView_ = VK_NULL_HANDLE;
        VkImage depthImage_ = VK_NULL_HANDLE;
        VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
        VkImageView depthView_ = VK_NULL_HANDLE;
        VkRenderPass renderPass_ = VK_NULL_HANDLE;
        VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout descriptorLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
        VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;
        VkDescriptorSet shadowSet_ = VK_NULL_HANDLE;
        VkDescriptorSet captureSet_ = VK_NULL_HANDLE;
        VkSampler colorSampler_ = VK_NULL_HANDLE;
        VkSampler shadowSampler_ = VK_NULL_HANDLE;
        VkSampler iblSampler_ = VK_NULL_HANDLE;
        std::array<IblTexture, kIblTextures> iblTextures_{};
        std::shared_ptr<const IblData> iblData_;
        std::string iblPath_;
        Capture shadowCapture_;
        Capture planeCapture_;
        Capture cubeCapture_;
        Capture fallbackCube_;
        Capture fallbackPlane_;
        VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
        VkPipeline pipeline_ = VK_NULL_HANDLE;
        VkPipeline gridPipeline_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout computeDescriptorLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool computeDescriptorPool_ = VK_NULL_HANDLE;
        VkDescriptorSet computeDescriptorSet_ = VK_NULL_HANDLE;
        VkPipelineLayout computePipelineLayout_ = VK_NULL_HANDLE;
        VkPipeline computePipeline_ = VK_NULL_HANDLE;
        PFN_vkCreateAccelerationStructureKHR createAcceleration_ = nullptr;
        PFN_vkDestroyAccelerationStructureKHR destroyAcceleration_ = nullptr;
        PFN_vkGetAccelerationStructureBuildSizesKHR accelerationSizes_ = nullptr;
        PFN_vkCmdBuildAccelerationStructuresKHR buildAcceleration_ = nullptr;
        PFN_vkGetAccelerationStructureDeviceAddressKHR accelerationAddress_ = nullptr;
        PFN_vkCreateRayTracingPipelinesKHR createRayPipelines_ = nullptr;
        PFN_vkGetRayTracingShaderGroupHandlesKHR rayGroupHandles_ = nullptr;
        PFN_vkCmdTraceRaysKHR traceRays_ = nullptr;
        VkAccelerationStructureKHR blas_ = VK_NULL_HANDLE;
        VkAccelerationStructureKHR tlas_ = VK_NULL_HANDLE;
        Buffer blasStorage_;
        Buffer tlasStorage_;
        std::vector<VkAabbPositionsKHR> cachedBounds_;
        Buffer rayBounds_;
        Buffer rayInstances_;
        Buffer rayScratch_;
        Buffer shaderTable_;
        VkStridedDeviceAddressRegionKHR raygenRegion_{};
        VkStridedDeviceAddressRegionKHR missRegion_{};
        VkStridedDeviceAddressRegionKHR hitRegion_{};
        Buffer readback_;
        Buffer uniforms_;
        Buffer rayObjects_;
        Buffer rayTriangles_;
        Buffer rayConstants_;
        Buffer sphereVertices_;
        Buffer sphereIndices_;
        Buffer planeVertices_;
        Buffer planeIndices_;
        Buffer cubeVertices_;
        Buffer cubeIndices_;
        std::unordered_map<std::uint64_t, ObjectMesh> objectMeshes_;
        VkDeviceSize uniformStride_ = 0;
        uint32_t sphereIndexCount_ = 0;
        uint32_t planeIndexCount_ = 0;
        uint32_t cubeIndexCount_ = 0;
        bool computeImageInitialized_ = false;
        VkFormat colorFormat_ = VK_FORMAT_R8G8B8A8_UNORM;
        VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
        GLuint displayTexture_ = 0;
        int width_ = 0;
        int height_ = 0;
        std::string deviceName_;
    };
}
