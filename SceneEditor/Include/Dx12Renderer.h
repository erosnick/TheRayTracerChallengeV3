#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <d3d12.h>
#include <dxcapi.h>
#include <dxgi1_6.h>
#include <glad/gl.h>
#include <glm/mat4x4.hpp>
#include <Windows.h>
#include <wrl/client.h>

#include "Rhi.h"
#include "Renderer.h"
#include "Environment.h"

namespace scene_editor
{
    // DX12 后端把图像渲染到离屏纹理，再复制到 CPU 并上传到 OpenGL 纹理。
    // 这样 ImGui 仍使用现有 OpenGL 绘制路径，后端只负责生成视口图像。
    class Dx12Renderer final : public IViewportBackend
    {
    public:
        explicit Dx12Renderer(bool rayTracing);

        bool Init(std::string& error) override;
        void Shutdown() override;
        void Resize(int width, int height) override;
        void Render(const Scene& scene, const Camera& camera) override;
        std::uintptr_t Texture() const override;
        bool Pick(const Scene& scene, const Camera& camera,
                  const glm::vec2& mouse, const glm::vec2& origin,
                  const glm::vec2& size, std::uint64_t& id) const override;

    private:
        struct Vertex
        {
            // 顶点布局与 Raster.hlsl 的 POSITION/NORMAL 输入一致。
            glm::vec3 position;
            glm::vec3 normal;
        };

        struct Mesh
        {
            std::string modelPath;
            std::weak_ptr<const model::Part> source;
            // 球体和平面各保留一份静态网格，实例变换由每次绘制的根常量提供。
            Microsoft::WRL::ComPtr<ID3D12Resource> vertexBuffer;
            Microsoft::WRL::ComPtr<ID3D12Resource> indexBuffer;
            D3D12_VERTEX_BUFFER_VIEW vertexView{};
            D3D12_INDEX_BUFFER_VIEW indexView{};
            UINT indexCount = 0;
        };

        struct RasterCapture
        {
            Microsoft::WRL::ComPtr<ID3D12Resource> color;
            Microsoft::WRL::ComPtr<ID3D12Resource> depth;
            D3D12_RESOURCE_STATES colorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            UINT width = 0;
            UINT height = 0;
        };

        static constexpr int kSphereSegments = 48;
        static constexpr int kSphereRings = 24;
        static constexpr float kSphereHalfExtent = 1.0f;
        static constexpr float kPlaneHalfExtent = 0.5f;
        static constexpr float kCubeHalfExtent = 1.0f;
        static constexpr float kPi = 3.14159265358979323846f;

        bool CreateDevice(std::string& error);
        bool CreatePipeline(std::string& error);
        bool CreateShadowMap(std::string& error);
        bool CreateCaptureTargets(std::string& error);
        void RenderShadows(const Scene& scene, const Camera& camera);
        void RenderCaptures(const Scene& scene, const Camera& camera);
        void DrawCapture(const Scene& scene, const Camera& camera,
                         const glm::mat4& view, const glm::mat4& projection,
                         const glm::vec3& eye, std::uint64_t excludedId,
                         const glm::vec4& clipPlane, UINT width, UINT height,
                         D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv);
        bool UploadIbl(const Environment& environment, std::string& error);
        Mesh* MeshFor(const SceneObject& object);
        bool CreateRayPipeline(std::string& error);
        bool CreateMeshes(std::string& error);
        bool CreateObjectMesh(const SceneObject& object, Mesh& mesh, std::string& error);
        bool CreateTarget(int width, int height, std::string& error);
        bool CreateBuffer(const void* data, UINT64 size,
                          Microsoft::WRL::ComPtr<ID3D12Resource>& buffer,
                          std::string& error);
        bool Compile(const wchar_t* relative, const wchar_t* entry, const wchar_t* target,
                     Microsoft::WRL::ComPtr<IDxcBlob>& bytecode, std::string& error);
        bool LoadDxc(std::string& error);
        bool CreateRayResources(std::string& error);
        bool BuildRayScene(const Scene& scene, std::string& error);
        void RenderRay(const Scene& scene, const Camera& camera);
        void ReleaseTarget();
        void ReleaseCaptureTargets();
        void ReleaseDevice();
        void DrawGrid(const Camera& camera, const glm::mat4& view, const glm::mat4& projection);
        void DrawSky(const glm::mat4& view, const glm::mat4& projection,
                     const Environment& environment,
                     const glm::vec3& eye);
        void DrawObject(const SceneObject& object, const Scene& scene, const Camera& camera,
                        const glm::mat4& view, const glm::mat4& projection);
        void UploadDisplayTexture();
        void WaitGpu();
        static glm::mat4 Model(const SceneObject& object);

        Microsoft::WRL::ComPtr<ID3D12Resource> shadowMap_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> shadowDsvHeap_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> shadowSrvHeap_;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> shadowPipeline_;
        std::optional<Scene::Snapshot> shadowScene_;
        float shadowFar_ = 1.0f;
        glm::mat4 directionalShadow_{1.0f};
        bool shadowPass_ = false;
        RasterCapture planeCapture_;
        RasterCapture cubeCapture_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> captureRtvHeap_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> captureDsvHeap_;
        D3D12_GPU_DESCRIPTOR_HANDLE rasterSrvStart_{};
        glm::mat4 reflectionViewProjection_{1.0f};
        glm::vec4 clipPlane_{};
        std::uint64_t planeReflectionId_ = 0;
        std::uint64_t cubeReflectionId_ = 0;
        bool capturePass_ = false;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, kIblTextures> iblMaps_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> iblHeap_;
        std::shared_ptr<const IblData> iblData_;
        bool rayTracing_ = false;
        bool rayTracingSupported_ = false;
        HMODULE dxcModule_ = nullptr;
        std::filesystem::file_time_type rasterStamp_{};
        std::filesystem::file_time_type rayStamp_{};
        int width_ = 0;
        int height_ = 0;
        GLuint displayTexture_ = 0;
        std::vector<std::uint8_t> pixels_;
        // 每次 DrawObject 使用独立的常量缓冲，避免后续绘制覆盖前一对象的数据。
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> rasterConstantBuffers_;

        // DX12 设备和命令提交对象。
        Microsoft::WRL::ComPtr<IDXGIFactory6> factory_;
        Microsoft::WRL::ComPtr<ID3D12Device> device_;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue_;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator_;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commandList_;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
        HANDLE fenceEvent_ = nullptr;
        UINT64 fenceValue_ = 0;

        // 光栅化离屏目标、深度目标和 readback 资源。
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> dsvHeap_;
        UINT rtvStride_ = 0;
        Microsoft::WRL::ComPtr<ID3D12Resource> colorTarget_;
        Microsoft::WRL::ComPtr<ID3D12Resource> depthTarget_;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback_;
        D3D12_RESOURCE_STATES colorState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;

        // 光栅管线使用传统图形 PSO，DXR 管线使用 State Object。
        Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> gridPipeline_;
        Microsoft::WRL::ComPtr<ID3D12Device5> rayDevice_;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> rayRootSignature_;
        Microsoft::WRL::ComPtr<ID3D12StateObject> rayState_;
        Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> rayProperties_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rayUavHeap_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayShaderTable_;
        // DXR 资源。当前版本用一个覆盖场景的 AABB 触发自定义求交，
        // 实际球体和平面数据存放在 rayObjectBuffer_ 中。
        Microsoft::WRL::ComPtr<ID3D12Resource> rayAabbBuffer_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayBlas_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayBlasScratch_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayInstanceBuffer_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayTlas_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayTlasScratch_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayObjectBuffer_;
        Microsoft::WRL::ComPtr<ID3D12Resource> rayTriangleBuffer_;
        UINT rayRecordSize_ = 0;
        UINT rayDescriptorStride_ = 0;
        Mesh sphere_;
        Mesh plane_;
        Mesh cube_;
        std::unordered_map<std::uint64_t, Mesh> objectMeshes_;
        // 拾取复用编辑器已有的 CPU 求交逻辑，避免为 DX12 维护第二套输入规则。
        Renderer picker_;
    };
}
