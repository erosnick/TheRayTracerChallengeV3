#include "Dx12Renderer.h"
#include "RenderLog.h"
#include "ShaderFiles.h"
#include "PointShadows.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace scene_editor
{
    namespace
    {
        // 该结构与 RayTrace.hlsl 中的 RayObject 保持字段顺序和 16 字节对齐。
        // 矩阵用于把世界射线变换到物体空间。material 保留 Phong 字段，
        // pbr 按 enabled/metallic/roughness/保留位布局，二者直接供 DXR 读取。
        struct RayObjectGpu
        {
            glm::mat4 model;
            glm::mat4 inverseModel;
            glm::mat4 normalModel;
            glm::vec4 color;
            glm::vec4 material;
            glm::vec4 pbr;
            glm::vec4 optical;
            glm::vec4 typeData;
            glm::mat4 inversePattern;
            glm::mat4 patternTransform;
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 patternData;
        };

        // 相机常量与 HLSL CameraData 一一对应。viewport.z 存放可见物体数量，
        // 其余字段用于生成主射线和计算直接光照。
        struct RayCameraGpu
        {
            glm::vec4 origin;
            glm::vec4 forward;
            glm::vec4 right;
            glm::vec4 up;
            glm::vec4 viewport; // 像平面半宽、半高、对象数、弹射上限。
            glm::vec4 light;
            glm::vec4 intensity;
            glm::vec4 lightDirection;
            glm::vec4 background;
            glm::vec4 iblData;
            glm::vec4 iblRotation;
        };

        struct RayTriangleGpu
        {
            glm::vec4 a;
            glm::vec4 b;
            glm::vec4 c;
        };

        constexpr std::size_t kRasterBufferSize = 768;
        constexpr UINT kReflectionSize = 256;
        // t0 是阴影，t1-t4 是 IBL，反射贴图追加为 t5 和 t6。
        constexpr UINT kReflectionSrvStart = 1 + kIblTextures;
        constexpr UINT kRasterSrvCount = kReflectionSrvStart + 2;
        // 反射目标由一张平面贴图和六个 Cubemap 面组成。
        constexpr UINT kCaptureCount = 1 + kShadowFaces;

        struct RasterConstantsGpu
        {
            glm::mat4 mvp;
            glm::mat4 model;
            glm::vec4 color;
            glm::vec4 material;
            glm::vec4 pbr;
            glm::vec4 lightPosition;
            glm::vec4 intensity;
            // eye.w 与 HLSL uEye.w 对应，1 表示辅助网格。
            glm::vec4 eye;
            glm::mat4 inversePattern;
            glm::mat4 patternTransform;
            glm::vec4 patternA;
            glm::vec4 patternB;
            glm::vec4 patternData;
            // x 启用，y 距离上限，z 面分辨率，w 近平面，与 HLSL 对齐。
            glm::vec4 shadow;
            glm::vec4 iblData;
            glm::vec4 iblRotation;
            glm::vec4 skyPass;
            glm::mat4 inverseViewProjection;
            // 顺序与 HLSL RootConstants 对齐，供平面投影和反射混合使用。
            glm::mat4 reflectionViewProjection;
            glm::vec4 optical;
            glm::vec4 clipPlane;
            glm::vec4 lightDirection;
            glm::mat4 directionalShadow;
        };
        static_assert(sizeof(RasterConstantsGpu) <= kRasterBufferSize);

        // 第一版 DXR 使用覆盖场景的保守 AABB。
        // 命中着色器从结构化缓冲区读取对象，并执行球体或有限平面求交，
        // 因此场景数据格式不依赖加速结构的几何布局。


        glm::mat4 Model(const SceneObject& object)
        {
            // 场景对象的基础变换不包含原始几何尺寸，DX12 在这里补上半径或平面尺寸。
            const auto dimensions = object.Type() == ObjectType::Sphere
                ? glm::vec3(object.Radius())
                : object.Type() == ObjectType::Plane
                    ? glm::vec3(object.PlaneSize().x, 1.0f, object.PlaneSize().y)
                    : glm::vec3(1.0f);
            return glm::scale(object.GetTransform().Matrix(), dimensions);
        }

        void Store(std::vector<std::uint32_t>& values, std::size_t offset,
                   const void* data, std::size_t bytes)
        {
            // 根常量按 DWORD 数组提交，offset 以 DWORD 为单位。
            std::memcpy(values.data() + offset, data, bytes);
        }

        D3D12_RESOURCE_DESC BufferDesc(UINT64 size)
        {
            // 创建线性缓冲描述，上传堆、加速结构和 readback 都复用该布局。
            D3D12_RESOURCE_DESC description{};
            description.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            description.Width = size;
            description.Height = 1;
            description.DepthOrArraySize = 1;
            description.MipLevels = 1;
            description.Format = DXGI_FORMAT_UNKNOWN;
            description.SampleDesc = {1, 0};
            description.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            return description;
        }

        D3D12_RESOURCE_DESC TextureDesc(DXGI_FORMAT format, UINT width, UINT height,
                                        D3D12_RESOURCE_FLAGS flags)
        {
            // 创建二维离屏纹理描述，flags 由光栅 RTV 或 DXR UAV 使用方决定。
            D3D12_RESOURCE_DESC description{};
            description.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            description.Width = width;
            description.Height = height;
            description.DepthOrArraySize = 1;
            description.MipLevels = 1;
            description.Format = format;
            description.SampleDesc = {1, 0};
            description.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            description.Flags = flags;
            return description;
        }

        D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,
                                          D3D12_RESOURCE_STATES before,
                                          D3D12_RESOURCE_STATES after)
        {
            // 统一生成资源状态转换屏障，避免每个渲染路径重复填写结构体。
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = resource;
            barrier.Transition.StateBefore = before;
            barrier.Transition.StateAfter = after;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            return barrier;
        }
    }

    Dx12Renderer::Dx12Renderer(bool rayTracing)
        : rayTracing_(rayTracing)
    {
    }

    bool Dx12Renderer::Init(std::string& error)
    {
        // 先初始化 CPU 拾取器，再创建 DX12 资源。任一步失败都走统一清理路径。
        if (!picker_.Init(error))
        {
            Shutdown();
            return false;
        }

        if (!CreateDevice(error))
        {
            Shutdown();
            return false;
        }
        if (!CreatePipeline(error))
        {
            Shutdown();
            return false;
        }
        if ((!rayTracing_ && !CreateShadowMap(error)) || !CreateMeshes(error)
            || (rayTracing_ && (!CreateRayPipeline(error) || !CreateRayResources(error))))
        {
            Shutdown();
            return false;
        }

        // DXR 需要硬件特性检查。UI 通过初始化失败信息拒绝不支持 DXR 的适配器。
        if (rayTracing_ && !rayTracingSupported_)
        {
            error = "当前适配器不支持 DXR";
            Shutdown();
            return false;
        }
        return true;
    }

    void Dx12Renderer::Shutdown()
    {
        // 先等待 GPU，再释放资源。这样 readback、命令列表和描述符不会被并发访问。
        WaitGpu();
        ReleaseTarget();
        sphere_ = {};
        plane_ = {};
        cube_ = {};
        objectMeshes_.clear();
        rasterConstantBuffers_.clear();
        picker_.Shutdown();
        shadowScene_.reset();
        shadowMap_.Reset();
        shadowDsvHeap_.Reset();
        shadowSrvHeap_.Reset();
        shadowPipeline_.Reset();
        gridPipeline_.Reset();
        pipeline_.Reset();
        rootSignature_.Reset();
        rayObjectBuffer_.Reset();
        rayTlasScratch_.Reset();
        rayTlas_.Reset();
        rayInstanceBuffer_.Reset();
        rayBlasScratch_.Reset();
        rayBlas_.Reset();
        rayAabbBuffer_.Reset();
        rayShaderTable_.Reset();
        rayUavHeap_.Reset();
        rayProperties_.Reset();
        rayState_.Reset();
        rayRootSignature_.Reset();
        rayDevice_.Reset();
        if (dxcModule_ != nullptr)
        {
            FreeLibrary(dxcModule_);
            dxcModule_ = nullptr;
        }
        commandList_.Reset();
        allocator_.Reset();
        queue_.Reset();
        fence_.Reset();
        device_.Reset();
        factory_.Reset();
        if (fenceEvent_ != nullptr)
        {
            CloseHandle(fenceEvent_);
            fenceEvent_ = nullptr;
        }
        if (displayTexture_ != 0)
        {
            glDeleteTextures(1, &displayTexture_);
            displayTexture_ = 0;
        }
    }

    void Dx12Renderer::Resize(int width, int height)
    {
        // 视口尺寸改变时重建 DX12 目标和对应的 OpenGL 显示纹理。
        if (width <= 0 || height <= 0 || (width == width_ && height == height_))
        {
            return;
        }
        std::string error;
        if (!CreateTarget(width, height, error))
        {
            if (!error.empty()) { ReportRenderError(error); }
            ReleaseTarget();
        }
    }

    void Dx12Renderer::Render(const Scene& scene, const Camera& camera)
    {
        // 上帧已等待 GPU 完成，可释放已删除对象的缓存。
        std::erase_if(objectMeshes_, [&scene](const auto& entry)
        {
            const auto* object = scene.Find(entry.first);
            return !object || object->Type() != ObjectType::Mesh;
        });

#if defined(_DEBUG)
        if (shader_files::Changed(L"DX12/Raster.hlsl", rasterStamp_))
        {
            std::string error;
            if (!CreatePipeline(error))
            {
                ReportRenderError("DX12 Raster Shader reload failed: " + error);
            }
        }
        if (rayTracing_ && shader_files::Changed(L"DX12/RayTrace.hlsl", rayStamp_))
        {
            std::string error;
            if (!CreateRayPipeline(error))
            {
                ReportRenderError("DXR Shader reload failed: " + error);
            }
        }
#endif

        std::string iblError;
        if (!UploadIbl(scene.GetEnvironment(), iblError))
        {
            ReportRenderError("DX12 IBL load failed: " + iblError);
        }

        // 一个后端同时支持图形 PSO 和 DXR 两条路径，输出接口保持一致。
        if (rayTracing_)
        {
            RenderRay(scene, camera);
            return;
        }
        if (!colorTarget_ || !depthTarget_ || !readback_ || width_ <= 0 || height_ <= 0)
        {
            return;
        }

        // 光栅路径每帧录制新的命令列表，并把离屏颜色复制到 readback。
        allocator_->Reset();
        commandList_->Reset(allocator_.Get(), pipeline_.Get());
        rasterConstantBuffers_.clear();
        RenderShadows(scene, camera);
        ID3D12DescriptorHeap* shadowHeaps[] = {shadowSrvHeap_.Get()};
        commandList_->SetDescriptorHeaps(1, shadowHeaps);
        commandList_->SetPipelineState(pipeline_.Get());
        // 先生成反射贴图，再把同一描述符堆用于主视口采样。
        RenderCaptures(scene, camera);

        if (colorState_ != D3D12_RESOURCE_STATE_RENDER_TARGET)
        {
            const auto barrier = Transition(colorTarget_.Get(), colorState_,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            commandList_->ResourceBarrier(1, &barrier);
            colorState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }

        const auto rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        const auto dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
        commandList_->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        const float background[] = {kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2], 1.0f};
        commandList_->ClearRenderTargetView(rtv, background, 0, nullptr);
        commandList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_),
            static_cast<float>(height_), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, width_, height_};
        commandList_->RSSetViewports(1, &viewport);
        commandList_->RSSetScissorRects(1, &scissor);
        commandList_->SetGraphicsRootSignature(rootSignature_.Get());
        commandList_->SetGraphicsRootDescriptorTable(1, shadowSrvHeap_->GetGPUDescriptorHandleForHeapStart());
        commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        const auto view = camera.View();
        const auto projection = camera.Projection(static_cast<float>(width_)
            / static_cast<float>(height_));
        if (iblData_ && scene.GetEnvironment().Enabled() && scene.GetEnvironment().Background())
        {
            DrawSky(view, projection, scene.GetEnvironment(), camera.Position());
        }
        DrawGrid(camera, view, projection);
        commandList_->SetPipelineState(pipeline_.Get());
        for (const auto& object : scene.Objects())
        {
            if (object.Visible())
            {
                DrawObject(object, scene, camera, view, projection);
            }
        }

        // ImGui 最终读取的是 OpenGL 纹理，因此必须在提交前转换并复制颜色目标。
        const auto barrier = Transition(colorTarget_.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        commandList_->ResourceBarrier(1, &barrier);
        colorState_ = D3D12_RESOURCE_STATE_COPY_SOURCE;

        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = colorTarget_.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = readback_.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        UINT rows = 0;
        UINT64 rowSize = 0;
        UINT64 totalSize = 0;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0,
            &destination.PlacedFootprint, &rows, &rowSize, &totalSize);
        commandList_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        commandList_->Close();
        ID3D12CommandList* lists[] = {commandList_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();
        UploadDisplayTexture();
    }

    std::uintptr_t Dx12Renderer::Texture() const
    {
        // IViewportBackend 只暴露显示纹理句柄，编辑器无需知道后端类型。
        return static_cast<std::uintptr_t>(displayTexture_);
    }

    bool Dx12Renderer::Pick(const Scene& scene, const Camera& camera,
                            const glm::vec2& mouse, const glm::vec2& origin,
                            const glm::vec2& size, std::uint64_t& id) const
    {
        // DX12 图像和 OpenGL 图像共用选择结果，保证编辑器交互一致。
        return picker_.Pick(scene, camera, mouse, origin, size, id);
    }

    bool Dx12Renderer::CreateDevice(std::string& error)
    {
        // 优先枚举第一块硬件适配器，跳过软件适配器；创建失败时让 D3D12 自行选择。
        if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_))))
        {
            error = "DXGI 工厂创建失败";
            return false;
        }

        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        for (UINT index = 0;
             factory_->EnumAdapters1(index, &adapter) != DXGI_ERROR_NOT_FOUND;
             ++index)
        {
            DXGI_ADAPTER_DESC1 description{};
            adapter->GetDesc1(&description);
            if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            {
                adapter.Reset();
                continue;
            }
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_1,
                IID_PPV_ARGS(&device_))))
            {
                break;
            }
            adapter.Reset();
        }
        if (!device_ && FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_1,
            IID_PPV_ARGS(&device_))))
        {
            error = "DX12 设备创建失败";
            return false;
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
        if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,
            &options, sizeof(options))))
        {
            rayTracingSupported_ = options.RaytracingTier
                >= D3D12_RAYTRACING_TIER_1_0;
        }
        if (rayTracing_ && !rayTracingSupported_)
        {
            error = "当前适配器不支持 DXR";
            return false;
        }
        if (rayTracing_ && FAILED(device_.As(&rayDevice_)))
        {
            error = "DXR 设备接口创建失败";
            return false;
        }

        D3D12_COMMAND_QUEUE_DESC queueDescription{};
        // 所有光栅、复制和 DXR 命令共用一个 direct 队列和一个 fence。
        queueDescription.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(device_->CreateCommandQueue(&queueDescription,
            IID_PPV_ARGS(&queue_)))
            || FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&allocator_)))
            || FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                allocator_.Get(), nullptr, IID_PPV_ARGS(&commandList_)))
            || FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                IID_PPV_ARGS(&fence_))))
        {
            error = "DX12 命令队列创建失败";
            return false;
        }
        commandList_->Close();
        fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (fenceEvent_ == nullptr)
        {
            error = "DX12 Fence 事件创建失败";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::CreatePipeline(std::string& error)
    {
        // 光栅根签名使用根 CBV，Pattern 参数较多，放入常量缓冲更清晰。
        Microsoft::WRL::ComPtr<ID3D12RootSignature> candidateRoot;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> candidatePipeline;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> candidateGrid;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> candidateShadow;
        D3D12_ROOT_PARAMETER parameter{};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameter.Descriptor.ShaderRegister = 0;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        // b0 对象常量，t0 阴影 Cubemap，s0 最近点采样用于手动 PCF 比较。
        D3D12_DESCRIPTOR_RANGE shadowRange{};
        shadowRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        shadowRange.NumDescriptors = kRasterSrvCount;
        D3D12_ROOT_PARAMETER parameters[2]{parameter, {}};
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable = {1, &shadowRange};
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        samplers[0].AddressU = samplers[0].AddressV = samplers[0].AddressW
            = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
        samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        samplers[1] = samplers[0];
        samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[1].ShaderRegister = 1;
        const D3D12_ROOT_SIGNATURE_DESC description{
            static_cast<UINT>(std::size(parameters)), parameters,
            static_cast<UINT>(std::size(samplers)), samplers,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT
        };
        Microsoft::WRL::ComPtr<ID3DBlob> serialized;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        if (FAILED(D3D12SerializeRootSignature(&description,
            D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &diagnostics)))
        {
            error = diagnostics ? static_cast<const char*>(diagnostics->GetBufferPointer())
                : "DX12 根签名序列化失败";
            return false;
        }
        if (FAILED(device_->CreateRootSignature(0, serialized->GetBufferPointer(),
            serialized->GetBufferSize(), IID_PPV_ARGS(&candidateRoot))))
        {
            error = "DX12 根签名创建失败";
            return false;
        }

        Microsoft::WRL::ComPtr<IDxcBlob> vertexShader;
        Microsoft::WRL::ComPtr<IDxcBlob> pixelShader;
        Microsoft::WRL::ComPtr<IDxcBlob> shadowShader;
        if (!Compile(L"DX12/Raster.hlsl", L"VSMain", L"vs_6_3", vertexShader, error)
            || !Compile(L"DX12/Raster.hlsl", L"PSMain", L"ps_6_3", pixelShader, error)
            || !Compile(L"DX12/Raster.hlsl", L"ShadowPS", L"ps_6_3", shadowShader, error))
        {
            return false;
        }

        const D3D12_INPUT_ELEMENT_DESC input[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};
        // PSO 固定为不剔除的三角形列表，以便平面双面可见并匹配编辑器预览。
        pipeline.pRootSignature = candidateRoot.Get();
        pipeline.VS = {vertexShader->GetBufferPointer(), vertexShader->GetBufferSize()};
        pipeline.PS = {pixelShader->GetBufferPointer(), pixelShader->GetBufferSize()};
        D3D12_BLEND_DESC blend{};
        blend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.BlendState = blend;
        D3D12_RASTERIZER_DESC rasterizer{};
        rasterizer.FillMode = D3D12_FILL_MODE_SOLID;
        rasterizer.CullMode = D3D12_CULL_MODE_NONE;
        rasterizer.FrontCounterClockwise = FALSE;
        rasterizer.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
        rasterizer.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        rasterizer.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        rasterizer.DepthClipEnable = TRUE;
        rasterizer.MultisampleEnable = FALSE;
        rasterizer.AntialiasedLineEnable = FALSE;
        rasterizer.ForcedSampleCount = 0;
        rasterizer.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
        pipeline.RasterizerState = rasterizer;
        pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        D3D12_DEPTH_STENCIL_DESC depthStencil{};
        depthStencil.DepthEnable = TRUE;
        depthStencil.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        depthStencil.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        depthStencil.StencilEnable = FALSE;
        pipeline.DepthStencilState = depthStencil;
        pipeline.InputLayout = {input, static_cast<UINT>(std::size(input))};
        pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.NumRenderTargets = 1;
        pipeline.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        pipeline.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

        // 单采样也受掩码控制。零初始化会屏蔽全部绘制，只留下清屏色。
        pipeline.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;
        pipeline.SampleDesc = {1, 0};
        if (FAILED(device_->CreateGraphicsPipelineState(&pipeline,
            IID_PPV_ARGS(&candidatePipeline))))
        {
            error = "DX12 图形管线创建失败";
            return false;
        }
        // 天空和网格共用无深度写入的 PSO，网格以透明度叠加。
        pipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        auto& overlayBlend = pipeline.BlendState.RenderTarget[0];
        overlayBlend.BlendEnable = TRUE;
        overlayBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        overlayBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        overlayBlend.BlendOp = D3D12_BLEND_OP_ADD;
        overlayBlend.SrcBlendAlpha = D3D12_BLEND_ZERO;
        overlayBlend.DestBlendAlpha = D3D12_BLEND_ONE;
        overlayBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        if (FAILED(device_->CreateGraphicsPipelineState(&pipeline,
            IID_PPV_ARGS(&candidateGrid))))
        {
            error = "DX12 网格管线创建失败";
            return false;
        }
        // 深度通道使用径向距离，无颜色附件，六个面共享同一 PSO。
        pipeline.BlendState = blend;
        pipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        pipeline.NumRenderTargets = 0;
        pipeline.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
        pipeline.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        pipeline.PS = {shadowShader->GetBufferPointer(), shadowShader->GetBufferSize()};
        if (FAILED(device_->CreateGraphicsPipelineState(&pipeline, IID_PPV_ARGS(&candidateShadow))))
        {
            error = "DX12 shadow pipeline creation failed";
            return false;
        }
        shadowPipeline_ = std::move(candidateShadow);
        shadowScene_.reset();
        rootSignature_ = std::move(candidateRoot);
        pipeline_ = std::move(candidatePipeline);
        gridPipeline_ = std::move(candidateGrid);
        shader_files::Stamp(L"DX12/Raster.hlsl", rasterStamp_);
        return true;
    }

    Dx12Renderer::Mesh* Dx12Renderer::MeshFor(const SceneObject& object)
    {
        if (object.Type() == ObjectType::Sphere)
        {
            return &sphere_;
        }
        if (object.Type() == ObjectType::Plane)
        {
            return &plane_;
        }
        if (object.Type() == ObjectType::Cube)
        {
            return &cube_;
        }
        auto& mesh = objectMeshes_[object.Id()];
        if (mesh.modelPath != object.ModelPath() || mesh.source.lock() != object.Geometry())
        {
            mesh = {};
            mesh.source = object.Geometry();
        }
        if (!mesh.vertexBuffer)
        {
            std::string error;
            if (!CreateObjectMesh(object, mesh, error))
            {
                return nullptr;
            }
        }
        return &mesh;
    }

    bool Dx12Renderer::UploadIbl(const Environment& environment, std::string& error)
    {
        if (!environment.Enabled())
        {
            return true;
        }

        const auto data = IblData::Load(environment.Path(), error);
        if (!data)
        {
            return false;
        }
        if (data == iblData_)
        {
            return true;
        }

        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> uploadAllocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> uploadList;
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&uploadAllocator)))
            || FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                uploadAllocator.Get(), nullptr, IID_PPV_ARGS(&uploadList))))
        {
            error = "DX12 IBL 命令列表创建失败";
            return false;
        }

        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, kIblTextures> uploads;
        for (int index = 0; index < kIblTextures; ++index)
        {
            const auto& map = data->Map(index);
            const int faces = index == 3 ? 1 : kIblFaces;
            const UINT levels = static_cast<UINT>(map.Levels());
            const UINT subresourceCount = levels * static_cast<UINT>(faces);
            D3D12_RESOURCE_DESC texture{};
            texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texture.Width = static_cast<UINT64>(map.Size());
            texture.Height = static_cast<UINT>(map.Size());
            texture.DepthOrArraySize = static_cast<UINT16>(faces);
            texture.MipLevels = static_cast<UINT16>(levels);
            texture.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            texture.SampleDesc.Count = 1;
            texture.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

            D3D12_HEAP_PROPERTIES defaultHeap{};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
                    &texture, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                    IID_PPV_ARGS(&iblMaps_[index]))))
            {
                error = "DX12 IBL 纹理创建失败";
                return false;
            }

            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(subresourceCount);
            std::vector<UINT> rows(subresourceCount);
            std::vector<UINT64> rowSizes(subresourceCount);
            UINT64 uploadSize = 0;
            device_->GetCopyableFootprints(&texture, 0, subresourceCount, 0,
                footprints.data(), rows.data(), rowSizes.data(), &uploadSize);
            D3D12_RESOURCE_DESC uploadDescription{};
            uploadDescription.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            uploadDescription.Width = uploadSize;
            uploadDescription.Height = 1;
            uploadDescription.DepthOrArraySize = 1;
            uploadDescription.MipLevels = 1;
            uploadDescription.SampleDesc.Count = 1;
            uploadDescription.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            D3D12_HEAP_PROPERTIES uploadHeap{};
            uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE,
                    &uploadDescription, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    IID_PPV_ARGS(&uploads[index]))))
            {
                error = "DX12 IBL 上传缓冲创建失败";
                return false;
            }

            std::uint8_t* mapped = nullptr;
            if (FAILED(uploads[index]->Map(0, nullptr, reinterpret_cast<void**>(&mapped))))
            {
                error = "DX12 IBL 上传缓冲映射失败";
                return false;
            }
            for (int face = 0; face < faces; ++face)
            {
                for (UINT level = 0; level < levels; ++level)
                {
                    const UINT subresource = static_cast<UINT>(face) * levels + level;
                    const int size = map.Size(static_cast<int>(level));
                    const auto* source = map.Pixels(static_cast<int>(level)).data()
                        + static_cast<std::size_t>(face) * size * size;
                    for (UINT row = 0; row < rows[subresource]; ++row)
                    {
                        const auto destination = mapped + footprints[subresource].Offset
                            + static_cast<std::size_t>(row) * footprints[subresource].Footprint.RowPitch;
                        std::memcpy(destination, source + static_cast<std::size_t>(row) * size,
                            static_cast<std::size_t>(rowSizes[subresource]));
                    }

                    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
                    sourceLocation.pResource = uploads[index].Get();
                    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    sourceLocation.PlacedFootprint = footprints[subresource];
                    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
                    destinationLocation.pResource = iblMaps_[index].Get();
                    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    destinationLocation.SubresourceIndex = subresource;
                    uploadList->CopyTextureRegion(&destinationLocation, 0, 0, 0,
                        &sourceLocation, nullptr);
                }
            }
            uploads[index]->Unmap(0, nullptr);

            const auto barrier = Transition(iblMaps_[index].Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            uploadList->ResourceBarrier(1, &barrier);
        }

        if (FAILED(uploadList->Close()))
        {
            error = "DX12 IBL 命令列表关闭失败";
            return false;
        }
        ID3D12CommandList* lists[] = {uploadList.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();

        const auto stride = device_->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (int index = 0; index < kIblTextures; ++index)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (index == 3)
            {
                view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                view.Texture2D.MipLevels = static_cast<UINT>(data->Map(index).Levels());
            }
            else
            {
                view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                view.TextureCube.MipLevels = static_cast<UINT>(data->Map(index).Levels());
            }
            const auto createView = [&](ID3D12DescriptorHeap* heap)
            {
                if (!heap)
                {
                    return;
                }
                auto handle = heap->GetCPUDescriptorHandleForHeapStart();
                handle.ptr += stride * static_cast<SIZE_T>(index + 1);
                device_->CreateShaderResourceView(iblMaps_[index].Get(), &view, handle);
            };
            createView(shadowSrvHeap_.Get());
            createView(rayUavHeap_.Get());
        }
        iblData_ = data;
        return true;
    }

    bool Dx12Renderer::CreateShadowMap(std::string& error)
    {
        auto description = TextureDesc(DXGI_FORMAT_R32_TYPELESS, kShadowSize, kShadowSize,
            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        description.DepthOrArraySize = kShadowFaces;
        const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        D3D12_CLEAR_VALUE clear{};
        clear.Format = DXGI_FORMAT_D32_FLOAT;
        clear.DepthStencil.Depth = 1.0f;
        const D3D12_DESCRIPTOR_HEAP_DESC dsvHeap{D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
            kShadowFaces, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        const D3D12_DESCRIPTOR_HEAP_DESC srvHeap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
            kRasterSrvCount, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &description,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&shadowMap_)))
            || FAILED(device_->CreateDescriptorHeap(&dsvHeap, IID_PPV_ARGS(&shadowDsvHeap_)))
            || FAILED(device_->CreateDescriptorHeap(&srvHeap, IID_PPV_ARGS(&shadowSrvHeap_))))
        {
            error = "DX12 shadow resources creation failed";
            return false;
        }
        auto handle = shadowDsvHeap_->GetCPUDescriptorHandleForHeapStart();
        const auto stride = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        for (int face = 0; face < kShadowFaces; ++face)
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
            dsv.Format = DXGI_FORMAT_D32_FLOAT;
            dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
            dsv.Texture2DArray.FirstArraySlice = face;
            dsv.Texture2DArray.ArraySize = 1;
            device_->CreateDepthStencilView(shadowMap_.Get(), &dsv, handle);
            handle.ptr += stride;
        }
        // 六个 DSV 写入数组切片，一个 Cube SRV 供主 Pass 查询。
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.TextureCube.MipLevels = 1;
        device_->CreateShaderResourceView(shadowMap_.Get(), &srv,
            shadowSrvHeap_->GetCPUDescriptorHandleForHeapStart());
        return true;
    }

    void Dx12Renderer::RenderShadows(const Scene& scene, const Camera& camera)
    {
        if (!scene.Light().RasterShadows() || (shadowScene_ && scene.Matches(*shadowScene_)))
        {
            return;
        }
        shadowFar_ = ShadowFar(scene);
        const auto projection = glm::perspective(glm::radians(90.0f), 1.0f, kShadowNear, shadowFar_);
        auto views = ShadowViews(scene.Light().Position());
        const bool directional = scene.Light().Type() == LightType::Directional;
        if (directional)
        {
            directionalShadow_ = DirectionalShadow(scene);
            views[0] = glm::mat4(1.0f);
        }
        const auto& shadowProjection = directional ? directionalShadow_ : projection;
        const auto writable = Transition(shadowMap_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_DEPTH_WRITE);
        commandList_->ResourceBarrier(1, &writable);
        commandList_->SetPipelineState(shadowPipeline_.Get());
        commandList_->SetGraphicsRootSignature(rootSignature_.Get());
        commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(kShadowSize),
            static_cast<float>(kShadowSize), 0, 1};
        const D3D12_RECT scissor{0, 0, kShadowSize, kShadowSize};
        commandList_->RSSetViewports(1, &viewport);
        commandList_->RSSetScissorRects(1, &scissor);
        auto dsv = shadowDsvHeap_->GetCPUDescriptorHandleForHeapStart();
        const auto stride = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        shadowPass_ = true;
        for (int face = 0; face < (directional ? 1 : kShadowFaces); ++face)
        {
            commandList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            commandList_->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
            for (const auto& object : scene.Objects())
            {
                if (!object.Visible() || object.Material().Transparency() > 0.0f)
                {
                    continue;
                }
                DrawObject(object, scene, camera, views[face], shadowProjection);
            }
            dsv.ptr += stride;
        }
        shadowPass_ = false;
        // 必须结束所有面的深度写入后，才能在主 Pass 作为 Cube SRV 读取。
        const auto readable = Transition(shadowMap_.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        commandList_->ResourceBarrier(1, &readable);
        shadowScene_ = scene.Capture();
    }

    void Dx12Renderer::RenderCaptures(const Scene& scene, const Camera& camera)
    {
        // 首个可反射平面与球体各生成一份贴图，避免读写同一目标形成递归。
        const SceneObject* plane = nullptr;
        const SceneObject* sphere = nullptr;
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible() || object.Material().Reflective() <= 0.0f) { continue; }
            if (!plane && object.Type() == ObjectType::Plane) { plane = &object; }
            if (!sphere && object.Type() == ObjectType::Sphere) { sphere = &object; }
        }
        planeReflectionId_ = plane && planeCapture_.color ? plane->Id() : 0;
        cubeReflectionId_ = sphere && cubeCapture_.color ? sphere->Id() : 0;
        reflectionViewProjection_ = glm::mat4(1.0f);
        clipPlane_ = glm::vec4(0.0f);
        const auto projection = camera.Projection(static_cast<float>(width_) / height_);

        if (planeReflectionId_ != 0)
        {
            const auto model = Model(*plane);
            const auto point = glm::vec3(model * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
            auto normal = glm::normalize(glm::mat3(glm::transpose(glm::inverse(model)))
                * glm::vec3(0.0f, 1.0f, 0.0f));
            if (glm::dot(camera.Position() - point, normal) < 0.0f) { normal = -normal; }
            const auto reflectPoint = [&](const glm::vec3& value)
            {
                return value - 2.0f * glm::dot(value - point, normal) * normal;
            };
            const auto eye = reflectPoint(camera.Position());
            const auto target = reflectPoint(camera.Target());
            const auto up = glm::normalize(camera.Up()
                - 2.0f * glm::dot(camera.Up(), normal) * normal);
            if (glm::length(target - eye) > 0.00001f
                && glm::length(glm::cross(target - eye, up)) > 0.00001f)
            {
                // 镜像相机负责投影，裁剪平面移除平面背后的场景部分。
                const auto view = glm::lookAt(eye, target, up);
                reflectionViewProjection_ = projection * view;
                clipPlane_ = glm::vec4(normal, -glm::dot(normal, point));
                // 捕获目标在像素着色器可读与渲染目标之间往返切换。
                const auto writable = Transition(planeCapture_.color.Get(),
                    planeCapture_.colorState, D3D12_RESOURCE_STATE_RENDER_TARGET);
                commandList_->ResourceBarrier(1, &writable);
                planeCapture_.colorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
                auto rtv = captureRtvHeap_->GetCPUDescriptorHandleForHeapStart();
                auto dsv = captureDsvHeap_->GetCPUDescriptorHandleForHeapStart();
                DrawCapture(scene, camera, view, projection, eye, plane->Id(), clipPlane_,
                    planeCapture_.width, planeCapture_.height, rtv, dsv);
                const auto readable = Transition(planeCapture_.color.Get(),
                    planeCapture_.colorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                commandList_->ResourceBarrier(1, &readable);
                planeCapture_.colorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            }
            else
            {
                planeReflectionId_ = 0;
                clipPlane_ = glm::vec4(0.0f);
            }
        }

        if (cubeReflectionId_ != 0)
        {
            // 从球心沿六个方向各绘制一次，生成动态环境 Cubemap。
            const auto center = glm::vec3(Model(*sphere) * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
            const auto cubeProjection = glm::perspective(glm::radians(90.0f), 1.0f,
                kNearPlane, kFarPlane);
            const auto views = ShadowViews(center);
            const auto writable = Transition(cubeCapture_.color.Get(), cubeCapture_.colorState,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            commandList_->ResourceBarrier(1, &writable);
            cubeCapture_.colorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
            auto rtv = captureRtvHeap_->GetCPUDescriptorHandleForHeapStart();
            auto dsv = captureDsvHeap_->GetCPUDescriptorHandleForHeapStart();
            const auto rtvStride = device_->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            const auto dsvStride = device_->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            rtv.ptr += rtvStride;
            dsv.ptr += dsvStride;
            for (int face = 0; face < kShadowFaces; ++face)
            {
                DrawCapture(scene, camera, views[face], cubeProjection, center,
                    sphere->Id(), glm::vec4(0.0f), cubeCapture_.width,
                    cubeCapture_.height, rtv, dsv);
                rtv.ptr += rtvStride;
                dsv.ptr += dsvStride;
            }
            const auto readable = Transition(cubeCapture_.color.Get(), cubeCapture_.colorState,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            commandList_->ResourceBarrier(1, &readable);
            cubeCapture_.colorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        }
        capturePass_ = false;
        clipPlane_ = glm::vec4(0.0f);
    }

    void Dx12Renderer::DrawCapture(const Scene& scene, const Camera& camera,
                                   const glm::mat4& view, const glm::mat4& projection,
                                   const glm::vec3& eye, std::uint64_t excludedId,
                                   const glm::vec4& clipPlane, UINT width, UINT height,
                                   D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                                   D3D12_CPU_DESCRIPTOR_HANDLE dsv)
    {
        // 捕获通道绘制天空和其余物体，不采样反射目标以避免反馈。
        capturePass_ = true;
        clipPlane_ = clipPlane;
        const float background[] = {kCornflowerBlue[0], kCornflowerBlue[1],
            kCornflowerBlue[2], 1.0f};
        commandList_->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        commandList_->ClearRenderTargetView(rtv, background, 0, nullptr);
        commandList_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width),
            static_cast<float>(height), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        commandList_->RSSetViewports(1, &viewport);
        commandList_->RSSetScissorRects(1, &scissor);
        commandList_->SetGraphicsRootSignature(rootSignature_.Get());
        commandList_->SetGraphicsRootDescriptorTable(1,
            shadowSrvHeap_->GetGPUDescriptorHandleForHeapStart());
        commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const auto& environment = scene.GetEnvironment();
        if (iblData_ && environment.Enabled() && environment.Background())
        {
            DrawSky(view, projection, environment, eye);
        }
        commandList_->SetPipelineState(pipeline_.Get());
        for (const auto& object : scene.Objects())
        {
            if (object.Visible() && object.Id() != excludedId)
            {
                DrawObject(object, scene, camera, view, projection);
            }
        }
        capturePass_ = false;
    }

    bool Dx12Renderer::CreateRayPipeline(std::string& error)
    {
        // DXR 状态对象包含一条 ray-generation、一组 miss 和一个程序化命中组。
        Microsoft::WRL::ComPtr<IDxcBlob> library;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> candidateRoot;
        Microsoft::WRL::ComPtr<ID3D12StateObject> candidateState;
        Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> candidateProperties;
        Microsoft::WRL::ComPtr<ID3D12Resource> candidateTable;
        if (!Compile(L"DX12/RayTrace.hlsl", nullptr, L"lib_6_3", library, error))
        {
            return false;
        }

        D3D12_DESCRIPTOR_RANGE outputRange{};
        outputRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        outputRange.NumDescriptors = 1;
        D3D12_DESCRIPTOR_RANGE environmentRange{};
        environmentRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        environmentRange.NumDescriptors = kIblTextures;
        environmentRange.BaseShaderRegister = 3;
        D3D12_ROOT_PARAMETER parameters[6]{};
        // 根参数顺序与 RenderRay 一致，环境图从 t3 开始绑定。
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable.NumDescriptorRanges = 1;
        parameters[0].DescriptorTable.pDescriptorRanges = &outputRange;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[1].Descriptor.ShaderRegister = 0;
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[2].Descriptor.ShaderRegister = 1;
        parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[3].Descriptor.ShaderRegister = 2;
        parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[4].Constants.Num32BitValues = 40;
        parameters[4].Constants.ShaderRegister = 0;
        parameters[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[5].DescriptorTable = {1, &environmentRange};
        D3D12_STATIC_SAMPLER_DESC environmentSampler{};
        environmentSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        environmentSampler.AddressU = environmentSampler.AddressV = environmentSampler.AddressW
            = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        environmentSampler.MaxLOD = D3D12_FLOAT32_MAX;
        environmentSampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        environmentSampler.ShaderRegister = 0;
        const D3D12_ROOT_SIGNATURE_DESC rootDescription{
            static_cast<UINT>(std::size(parameters)), parameters, 1, &environmentSampler,
            D3D12_ROOT_SIGNATURE_FLAG_NONE
        };
        Microsoft::WRL::ComPtr<ID3DBlob> serialized;
        Microsoft::WRL::ComPtr<ID3DBlob> diagnostics;
        if (FAILED(D3D12SerializeRootSignature(&rootDescription,
            D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &diagnostics)))
        {
            error = diagnostics ? static_cast<const char*>(diagnostics->GetBufferPointer())
                : "DXR 根签名序列化失败";
            return false;
        }
        if (FAILED(device_->CreateRootSignature(0, serialized->GetBufferPointer(),
            serialized->GetBufferSize(), IID_PPV_ARGS(&candidateRoot))))
        {
            error = "DXR 根签名创建失败";
            return false;
        }

        const D3D12_EXPORT_DESC exports[] = {
            {L"RayGen", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"Miss", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"ShadowMiss", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"ClosestHit", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"Intersection", nullptr, D3D12_EXPORT_FLAG_NONE},
            {L"ShadowAnyHit", nullptr, D3D12_EXPORT_FLAG_NONE}
        };
        const D3D12_DXIL_LIBRARY_DESC libraryDescription{
            {library->GetBufferPointer(), library->GetBufferSize()},
            static_cast<UINT>(std::size(exports)), exports
        };
        const D3D12_HIT_GROUP_DESC hitGroup{
            L"HitGroup", D3D12_HIT_GROUP_TYPE_PROCEDURAL_PRIMITIVE,
            L"ShadowAnyHit", L"ClosestHit", L"Intersection"
        };
        const D3D12_RAYTRACING_SHADER_CONFIG shaderConfig{32, 16};
        const D3D12_GLOBAL_ROOT_SIGNATURE globalRoot{candidateRoot.Get()};
        const D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig{2};
        // 最大递归深度为 2，对应当前着色器的一次反射/折射近似。
        D3D12_STATE_SUBOBJECT subobjects[5]{};
        subobjects[0] = {D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &libraryDescription};
        subobjects[1] = {D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP, &hitGroup};
        subobjects[2] = {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &shaderConfig};
        subobjects[3] = {D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &globalRoot};
        subobjects[4] = {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pipelineConfig};
        const D3D12_STATE_OBJECT_DESC stateDescription{
            D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE,
            static_cast<UINT>(std::size(subobjects)), subobjects
        };
        if (FAILED(rayDevice_->CreateStateObject(&stateDescription,
            IID_PPV_ARGS(&candidateState)))
            || FAILED(candidateState.As(&candidateProperties)))
        {
            error = "DXR 状态对象创建失败";
            return false;
        }

        const UINT identifierSize = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
        // Shader Table 由四个固定大小记录组成，顺序与 DispatchRays 描述一致。
        rayRecordSize_ = (identifierSize + D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT - 1)
            & ~(D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT - 1);
        std::vector<std::uint8_t> table(rayRecordSize_ * 4);
        const auto copyIdentifier = [&](UINT index, const wchar_t* name)
        {
            const void* identifier = candidateProperties->GetShaderIdentifier(name);
            if (identifier == nullptr)
            {
                return false;
            }
            std::memcpy(table.data() + static_cast<std::size_t>(index) * rayRecordSize_,
                identifier, identifierSize);
            return true;
        };
        if (!copyIdentifier(0, L"RayGen") || !copyIdentifier(1, L"Miss")
            || !copyIdentifier(2, L"ShadowMiss") || !copyIdentifier(3, L"HitGroup"))
        {
            error = "DXR Shader 标识符获取失败";
            return false;
        }
        if (!CreateBuffer(table.data(), table.size(), candidateTable, error))
        {
            return false;
        }

        rayRootSignature_ = std::move(candidateRoot);
        rayState_ = std::move(candidateState);
        rayProperties_ = std::move(candidateProperties);
        rayShaderTable_ = std::move(candidateTable);
        rayRecordSize_ = (identifierSize + D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT - 1)
            & ~(D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT - 1);
        shader_files::Stamp(L"DX12/RayTrace.hlsl", rayStamp_);
        return true;
    }

    bool Dx12Renderer::CreateRayResources(std::string& error)
    {
        // 当前版本只创建一个覆盖场景的 AABB。
        // 这让 DXR 调度和自定义求交先跑通，独立对象 AABB/BVH 留待后续优化。
        D3D12_RAYTRACING_AABB bounds{-500.0f, -500.0f, -500.0f,
            500.0f, 500.0f, 500.0f};
        if (!CreateBuffer(&bounds, sizeof(bounds), rayAabbBuffer_, error))
        {
            return false;
        }
        D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
        geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_PROCEDURAL_PRIMITIVE_AABBS;
        geometry.AABBs.AABBCount = 1;
        geometry.AABBs.AABBs.StartAddress = rayAabbBuffer_->GetGPUVirtualAddress();
        geometry.AABBs.AABBs.StrideInBytes = sizeof(D3D12_RAYTRACING_AABB);
        geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS bottomInputs{};
        // BLAS 只描述这个程序化 AABB，不承载球体和平面的真实三角形。
        bottomInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        bottomInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        bottomInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        bottomInputs.NumDescs = 1;
        bottomInputs.pGeometryDescs = &geometry;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO bottomInfo{};
        rayDevice_->GetRaytracingAccelerationStructurePrebuildInfo(&bottomInputs, &bottomInfo);
        const D3D12_HEAP_PROPERTIES defaultHeap{D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const auto createAsBuffer = [&](UINT64 size, D3D12_RESOURCE_STATES state,
                                        Microsoft::WRL::ComPtr<ID3D12Resource>& resource)
        {
            auto description = BufferDesc(size);
            description.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            return SUCCEEDED(device_->CreateCommittedResource(&defaultHeap,
                D3D12_HEAP_FLAG_NONE, &description, state, nullptr,
                IID_PPV_ARGS(&resource)));
        };
        if (!createAsBuffer(bottomInfo.ScratchDataSizeInBytes,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, rayBlasScratch_)
            || !createAsBuffer(bottomInfo.ResultDataMaxSizeInBytes,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, rayBlas_))
        {
            error = "DXR BLAS 缓冲创建失败";
            return false;
        }
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        // TLAS 通过一个实例引用 BLAS。实际对象索引由结构化对象缓冲区提供。
        instance.Transform[0][0] = 1.0f;
        instance.Transform[1][1] = 1.0f;
        instance.Transform[2][2] = 1.0f;
        instance.InstanceMask = 0xff;
        instance.AccelerationStructure = rayBlas_->GetGPUVirtualAddress();
        if (!CreateBuffer(&instance, sizeof(instance), rayInstanceBuffer_, error))
        {
            return false;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS topInputs{};
        topInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        topInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        topInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        topInputs.NumDescs = 1;
        topInputs.InstanceDescs = rayInstanceBuffer_->GetGPUVirtualAddress();
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO topInfo{};
        rayDevice_->GetRaytracingAccelerationStructurePrebuildInfo(&topInputs, &topInfo);
        if (!createAsBuffer(topInfo.ScratchDataSizeInBytes,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, rayTlasScratch_)
            || !createAsBuffer(topInfo.ResultDataMaxSizeInBytes,
                D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, rayTlas_))
        {
            error = "DXR TLAS 缓冲创建失败";
            return false;
        }

        allocator_->Reset();
        commandList_->Reset(allocator_.Get(), nullptr);
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;
        if (FAILED(commandList_.As(&rayList)))
        {
            error = "DXR 命令列表接口创建失败";
            return false;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC bottomBuild{};
        // BLAS 必须先完成，再用 UAV barrier 保证 TLAS 读取到完整结果。
        bottomBuild.Inputs = bottomInputs;
        bottomBuild.ScratchAccelerationStructureData = rayBlasScratch_->GetGPUVirtualAddress();
        bottomBuild.DestAccelerationStructureData = rayBlas_->GetGPUVirtualAddress();
        rayList->BuildRaytracingAccelerationStructure(&bottomBuild, 0, nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = rayBlas_.Get();
        rayList->ResourceBarrier(1, &barrier);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC topBuild{};
        topBuild.Inputs = topInputs;
        topBuild.ScratchAccelerationStructureData = rayTlasScratch_->GetGPUVirtualAddress();
        topBuild.DestAccelerationStructureData = rayTlas_->GetGPUVirtualAddress();
        rayList->BuildRaytracingAccelerationStructure(&topBuild, 0, nullptr);
        rayList->Close();
        ID3D12CommandList* lists[] = {commandList_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();

        const D3D12_DESCRIPTOR_HEAP_DESC heapDescription{
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1 + kIblTextures,
            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0
        };
        if (FAILED(device_->CreateDescriptorHeap(&heapDescription,
            IID_PPV_ARGS(&rayUavHeap_))))
        {
            error = "DXR UAV 描述符堆创建失败";
            return false;
        }
        rayDescriptorStride_ = device_->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return true;
    }

    bool Dx12Renderer::CreateMeshes(std::string& error)
    {
        // 光栅路径使用共享单位球网格和单位平面网格，对象尺寸由 Model() 补齐。
        std::vector<Vertex> sphereVertices;
        std::vector<std::uint32_t> sphereIndices;
        for (int ring = 0; ring <= kSphereRings; ++ring)
        {
            // 经纬线采样生成平滑法线球体，避免每个场景对象重复分配网格。
            const float v = static_cast<float>(ring) / static_cast<float>(kSphereRings);
            const float phi = v * kPi;
            for (int segment = 0; segment <= kSphereSegments; ++segment)
            {
                const float u = static_cast<float>(segment)
                    / static_cast<float>(kSphereSegments);
                const float theta = u * kPi * 2.0f;
                const glm::vec3 normal(std::sin(phi) * std::cos(theta),
                    std::cos(phi), std::sin(phi) * std::sin(theta));
                sphereVertices.push_back({normal, normal});
            }
        }
        for (int ring = 0; ring < kSphereRings; ++ring)
        {
            for (int segment = 0; segment < kSphereSegments; ++segment)
            {
                const std::uint32_t row = kSphereSegments + 1;
                const std::uint32_t first = static_cast<std::uint32_t>(ring) * row
                    + static_cast<std::uint32_t>(segment);
                const std::uint32_t second = first + row;
                sphereIndices.insert(sphereIndices.end(),
                    {first, second, first + 1, second, second + 1, first + 1});
            }
        }
        const std::vector<Vertex> planeVertices = {
            {{-kPlaneHalfExtent, 0.0f, -kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{ kPlaneHalfExtent, 0.0f, -kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{ kPlaneHalfExtent, 0.0f,  kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}},
            {{-kPlaneHalfExtent, 0.0f,  kPlaneHalfExtent}, {0.0f, 1.0f, 0.0f}}
        };
        const std::vector<std::uint32_t> planeIndices = {0, 1, 2, 0, 2, 3};
        const std::vector<Vertex> cubeVertices = {
            {{-1, -1, -1}, {0, 0, -1}}, {{1, -1, -1}, {0, 0, -1}},
            {{1, 1, -1}, {0, 0, -1}}, {{-1, 1, -1}, {0, 0, -1}},
            {{-1, -1, 1}, {0, 0, 1}}, {{-1, 1, 1}, {0, 0, 1}},
            {{1, 1, 1}, {0, 0, 1}}, {{1, -1, 1}, {0, 0, 1}},
            {{-1, -1, -1}, {-1, 0, 0}}, {{-1, 1, -1}, {-1, 0, 0}},
            {{-1, 1, 1}, {-1, 0, 0}}, {{-1, -1, 1}, {-1, 0, 0}},
            {{1, -1, -1}, {1, 0, 0}}, {{1, -1, 1}, {1, 0, 0}},
            {{1, 1, 1}, {1, 0, 0}}, {{1, 1, -1}, {1, 0, 0}},
            {{-1, 1, -1}, {0, 1, 0}}, {{1, 1, -1}, {0, 1, 0}},
            {{1, 1, 1}, {0, 1, 0}}, {{-1, 1, 1}, {0, 1, 0}},
            {{-1, -1, -1}, {0, -1, 0}}, {{-1, -1, 1}, {0, -1, 0}},
            {{1, -1, 1}, {0, -1, 0}}, {{1, -1, -1}, {0, -1, 0}}
        };
        const std::vector<std::uint32_t> cubeIndices = {
            0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7,
            8, 9, 10, 8, 10, 11, 12, 13, 14, 12, 14, 15,
            16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23
        };
        if (!CreateBuffer(sphereVertices.data(), sphereVertices.size() * sizeof(Vertex),
            sphere_.vertexBuffer, error)
            || !CreateBuffer(sphereIndices.data(), sphereIndices.size() * sizeof(std::uint32_t),
                sphere_.indexBuffer, error)
            || !CreateBuffer(planeVertices.data(), planeVertices.size() * sizeof(Vertex),
                plane_.vertexBuffer, error)
            || !CreateBuffer(planeIndices.data(), planeIndices.size() * sizeof(std::uint32_t),
                plane_.indexBuffer, error)
            || !CreateBuffer(cubeVertices.data(), cubeVertices.size() * sizeof(Vertex),
                cube_.vertexBuffer, error)
            || !CreateBuffer(cubeIndices.data(), cubeIndices.size() * sizeof(std::uint32_t),
                cube_.indexBuffer, error))
        {
            return false;
        }
        sphere_.vertexView = {sphere_.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(sphereVertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        sphere_.indexView = {sphere_.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(sphereIndices.size() * sizeof(std::uint32_t)),
            DXGI_FORMAT_R32_UINT};
        sphere_.indexCount = static_cast<UINT>(sphereIndices.size());
        plane_.vertexView = {plane_.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(planeVertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        plane_.indexView = {plane_.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(planeIndices.size() * sizeof(std::uint32_t)), DXGI_FORMAT_R32_UINT};
        plane_.indexCount = static_cast<UINT>(planeIndices.size());
        cube_.vertexView = {cube_.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(cubeVertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        cube_.indexView = {cube_.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(cubeIndices.size() * sizeof(std::uint32_t)), DXGI_FORMAT_R32_UINT};
        cube_.indexCount = static_cast<UINT>(cubeIndices.size());
        return true;
    }

    bool Dx12Renderer::CreateObjectMesh(const SceneObject& object, Mesh& mesh,
                                        std::string& error)
    {
        if (object.MeshPositions().empty() || object.MeshIndices().empty()
            || object.MeshPositions().size() != object.MeshNormals().size())
        {
            error = "OBJ mesh has no valid vertices";
            return false;
        }

        std::vector<Vertex> vertices;
        vertices.reserve(object.MeshPositions().size());
        for (std::size_t index = 0; index < object.MeshPositions().size(); ++index)
        {
            vertices.push_back({object.MeshPositions()[index], object.MeshNormals()[index]});
        }
        if (!CreateBuffer(vertices.data(), vertices.size() * sizeof(Vertex),
            mesh.vertexBuffer, error)
            || !CreateBuffer(object.MeshIndices().data(),
                object.MeshIndices().size() * sizeof(std::uint32_t),
                mesh.indexBuffer, error))
        {
            return false;
        }
        mesh.vertexView = {mesh.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(vertices.size() * sizeof(Vertex)), sizeof(Vertex)};
        mesh.indexView = {mesh.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(object.MeshIndices().size() * sizeof(std::uint32_t)),
            DXGI_FORMAT_R32_UINT};
        mesh.indexCount = static_cast<UINT>(object.MeshIndices().size());
        mesh.modelPath = object.ModelPath();
        return true;
    }

    bool Dx12Renderer::CreateTarget(int width, int height, std::string& error)
    {
        // 同时创建两类目标：DX12 离屏纹理用于渲染，OpenGL 纹理用于 ImGui 显示。
        ReleaseTarget();
        width_ = width;
        height_ = height;
        pixels_.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        if (displayTexture_ == 0)
        {
            glGenTextures(1, &displayTexture_);
        }
        glBindTexture(GL_TEXTURE_2D, displayTexture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA,
            GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);

        // DXR 需要 UAV，光栅路径只需要 RTV；两条路径共用颜色资源。
        const auto texture = TextureDesc(DXGI_FORMAT_R8G8B8A8_UNORM, width, height,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET
            | (rayTracing_ ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                           : D3D12_RESOURCE_FLAG_NONE));
        const D3D12_HEAP_PROPERTIES defaultHeap{D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const float clear[] = {kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2], 1.0f};
        const D3D12_CLEAR_VALUE clearValue{DXGI_FORMAT_R8G8B8A8_UNORM, {clear[0], clear[1], clear[2], clear[3]}};
        const auto initialState = rayTracing_ ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
            : D3D12_RESOURCE_STATE_RENDER_TARGET;
        if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
            &texture, initialState, &clearValue,
            IID_PPV_ARGS(&colorTarget_))))
        {
            return false;
        }
        const auto depth = TextureDesc(DXGI_FORMAT_D24_UNORM_S8_UINT, width, height,
            D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        const D3D12_CLEAR_VALUE depthValue{DXGI_FORMAT_D24_UNORM_S8_UINT, {1.0f, 0}};
        if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
            &depth, D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthValue,
            IID_PPV_ARGS(&depthTarget_))))
        {
            return false;
        }
        const D3D12_DESCRIPTOR_HEAP_DESC rtvDescription{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1,
            D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        const D3D12_DESCRIPTOR_HEAP_DESC dsvDescription{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1,
            D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(device_->CreateDescriptorHeap(&rtvDescription,
            IID_PPV_ARGS(&rtvHeap_)))
            || FAILED(device_->CreateDescriptorHeap(&dsvDescription,
                IID_PPV_ARGS(&dsvHeap_))))
        {
            return false;
        }
        rtvStride_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        device_->CreateRenderTargetView(colorTarget_.Get(), nullptr,
            rtvHeap_->GetCPUDescriptorHandleForHeapStart());
        device_->CreateDepthStencilView(depthTarget_.Get(), nullptr,
            dsvHeap_->GetCPUDescriptorHandleForHeapStart());
        if (rayTracing_ && rayUavHeap_)
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            device_->CreateUnorderedAccessView(colorTarget_.Get(), nullptr, &uav,
                rayUavHeap_->GetCPUDescriptorHandleForHeapStart());
        }

        // readback 资源使用行跨度对齐后的大小，上传时逐行剥离 padding。
        UINT64 readbackSize = 0;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0, nullptr, nullptr,
            nullptr, &readbackSize);
        const D3D12_HEAP_PROPERTIES readbackHeap{D3D12_HEAP_TYPE_READBACK,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const auto readbackDescription = BufferDesc(readbackSize);
        if (FAILED(device_->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE,
            &readbackDescription, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(&readback_))))
        {
            return false;
        }
        if (!rayTracing_ && !CreateCaptureTargets(error))
        {
            return false;
        }
        colorState_ = initialState;
        return true;
    }

    bool Dx12Renderer::CreateCaptureTargets(std::string& error)
    {
        // 平面贴图匹配视口尺寸，球体 Cubemap 限制分辨率以控制每帧开销。
        const auto cubeSize = std::max(1u, std::min({kReflectionSize,
            static_cast<UINT>(width_), static_cast<UINT>(height_)}));
        const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const float background[] = {kCornflowerBlue[0], kCornflowerBlue[1],
            kCornflowerBlue[2], 1.0f};
        const D3D12_CLEAR_VALUE colorClear{DXGI_FORMAT_R8G8B8A8_UNORM,
            {background[0], background[1], background[2], background[3]}};
        const D3D12_CLEAR_VALUE depthClear{DXGI_FORMAT_D24_UNORM_S8_UINT, {1.0f, 0}};
        const D3D12_DESCRIPTOR_HEAP_DESC rtvDescription{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
            kCaptureCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        const D3D12_DESCRIPTOR_HEAP_DESC dsvDescription{D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
            kCaptureCount, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(device_->CreateDescriptorHeap(&rtvDescription,
                IID_PPV_ARGS(&captureRtvHeap_)))
            || FAILED(device_->CreateDescriptorHeap(&dsvDescription,
                IID_PPV_ARGS(&captureDsvHeap_))))
        {
            error = "DX12 反射描述符堆创建失败";
            return false;
        }

        const auto createTarget = [&](RasterCapture& target, UINT width, UINT height,
                                      UINT slices, UINT rtvIndex, UINT srvIndex)
        {
            auto color = TextureDesc(DXGI_FORMAT_R8G8B8A8_UNORM, width, height,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            color.DepthOrArraySize = static_cast<UINT16>(slices);
            if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                    &color, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &colorClear,
                    IID_PPV_ARGS(&target.color))))
            {
                error = "DX12 反射颜色目标创建失败";
                return false;
            }

            auto depth = TextureDesc(DXGI_FORMAT_D24_UNORM_S8_UINT, width, height,
                D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
            depth.DepthOrArraySize = static_cast<UINT16>(slices);
            if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                    &depth, D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear,
                    IID_PPV_ARGS(&target.depth))))
            {
                error = "DX12 反射深度目标创建失败";
                return false;
            }

            auto rtv = captureRtvHeap_->GetCPUDescriptorHandleForHeapStart();
            rtv.ptr += rtvIndex * device_->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            auto dsv = captureDsvHeap_->GetCPUDescriptorHandleForHeapStart();
            dsv.ptr += rtvIndex * device_->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            for (UINT face = 0; face < slices; ++face)
            {
                D3D12_RENDER_TARGET_VIEW_DESC rtvView{};
                D3D12_DEPTH_STENCIL_VIEW_DESC dsvView{};
                if (slices == 1)
                {
                    rtvView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                    dsvView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                }
                else
                {
                    rtvView.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                    rtvView.Texture2DArray.FirstArraySlice = face;
                    rtvView.Texture2DArray.ArraySize = 1;
                    dsvView.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                    dsvView.Texture2DArray.FirstArraySlice = face;
                    dsvView.Texture2DArray.ArraySize = 1;
                }
                rtvView.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                dsvView.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
                device_->CreateRenderTargetView(target.color.Get(), &rtvView, rtv);
                device_->CreateDepthStencilView(target.depth.Get(), &dsvView, dsv);
                rtv.ptr += device_->GetDescriptorHandleIncrementSize(
                    D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                dsv.ptr += device_->GetDescriptorHandleIncrementSize(
                    D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (slices == 1)
            {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Texture2D.MipLevels = 1;
            }
            else
            {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                srv.TextureCube.MipLevels = 1;
            }
            auto handle = shadowSrvHeap_->GetCPUDescriptorHandleForHeapStart();
            // SRV 偏移与 Raster.hlsl 的 t5/t6 声明一致。
            handle.ptr += srvIndex * device_->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            device_->CreateShaderResourceView(target.color.Get(), &srv, handle);
            target.colorState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            target.width = width;
            target.height = height;
            return true;
        };

        if (!createTarget(planeCapture_, static_cast<UINT>(width_),
                static_cast<UINT>(height_), 1, 0, kReflectionSrvStart)
            || !createTarget(cubeCapture_, cubeSize, cubeSize, kShadowFaces, 1,
                kReflectionSrvStart + 1))
        {
            return false;
        }
        return true;
    }

    bool Dx12Renderer::CreateBuffer(const void* data, UINT64 size,
                                    Microsoft::WRL::ComPtr<ID3D12Resource>& buffer,
                                    std::string& error)
    {
        // 小型静态数据使用 upload heap，CPU 写入后可直接被 GPU 读取。
        const D3D12_HEAP_PROPERTIES uploadHeap{D3D12_HEAP_TYPE_UPLOAD,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        const auto description = BufferDesc(size);
        if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE,
            &description, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            IID_PPV_ARGS(&buffer))))
        {
            error = "DX12 几何缓冲创建失败";
            return false;
        }
        void* mapped = nullptr;
        const D3D12_RANGE range{0, 0};
        if (FAILED(buffer->Map(0, &range, &mapped)))
        {
            error = "DX12 几何缓冲映射失败";
            return false;
        }
        std::memcpy(mapped, data, static_cast<std::size_t>(size));
        buffer->Unmap(0, nullptr);
        return true;
    }

    bool Dx12Renderer::LoadDxc(std::string& error)
    {
        if (dxcModule_ != nullptr)
        {
            return true;
        }

        dxcModule_ = LoadLibraryW(L"dxcompiler.dll");
        if (dxcModule_ == nullptr)
        {
            dxcModule_ = LoadLibraryW(L"C:\\Program Files (x86)\\Windows Kits\\10\\Redist\\D3D\\x64\\dxcompiler.dll");
        }
        if (dxcModule_ == nullptr)
        {
            error = "DXC 运行库缺失，无法编译 HLSL";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::Compile(const wchar_t* relative, const wchar_t* entry,
                               const wchar_t* target, Microsoft::WRL::ComPtr<IDxcBlob>& bytecode,
                               std::string& error)
    {
        if (!LoadDxc(error))
        {
            return false;
        }

        std::string text;
        std::filesystem::file_time_type stamp;
        if (!shader_files::Read(relative, text, stamp, error))
        {
            return false;
        }

        Microsoft::WRL::ComPtr<IDxcUtils> utils;
        Microsoft::WRL::ComPtr<IDxcCompiler3> compiler;
        if (FAILED(DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils)))
            || FAILED(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))))
        {
            error = "DXC 接口创建失败";
            return false;
        }

        Microsoft::WRL::ComPtr<IDxcBlobEncoding> source;
        if (FAILED(utils->CreateBlob(text.data(), static_cast<UINT32>(text.size()),
            DXC_CP_UTF8, &source)))
        {
            error = "HLSL 源码缓冲创建失败";
            return false;
        }
        const DxcBuffer buffer{source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_UTF8};
        const wchar_t* rasterArguments[] = {
            L"-E", entry, L"-T", target, L"-HV", L"2021", L"-O3"
        };
        const wchar_t* libraryArguments[] = {L"-T", target, L"-HV", L"2021", L"-O3"};
        LPCWSTR* arguments = entry ? rasterArguments : libraryArguments;
        const UINT32 count = entry ? static_cast<UINT32>(std::size(rasterArguments))
            : static_cast<UINT32>(std::size(libraryArguments));
        Microsoft::WRL::ComPtr<IDxcResult> result;
        if (FAILED(compiler->Compile(&buffer, arguments, count,
            nullptr, IID_PPV_ARGS(&result))))
        {
            error = "DXC 编译调用失败";
            return false;
        }

        HRESULT status = S_OK;
        result->GetStatus(&status);
        Microsoft::WRL::ComPtr<IDxcBlobUtf8> diagnostics;
        result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&diagnostics), nullptr);
        if (FAILED(status))
        {
            error = diagnostics ? diagnostics->GetStringPointer() : "HLSL 编译失败";
            return false;
        }
        if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&bytecode), nullptr)))
        {
            error = "HLSL 字节码获取失败";
            return false;
        }
        return true;
    }

    bool Dx12Renderer::BuildRayScene(const Scene& scene, std::string& error)
    {
        // 每帧把可见对象转换为 GPU 结构，确保变换和材质修改立即反映到 DXR 视口。
        std::vector<RayObjectGpu> objects;
        std::vector<RayTriangleGpu> triangles;
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }
            // inverse 用于世界射线到对象空间的求交，normal 用逆转置保持法线正确。
            const auto model = Model(object);
            const auto inverse = glm::inverse(model);
            const auto normal = glm::transpose(inverse);
            const auto& material = object.Material();
            const auto& pattern = material.Pattern();
            const auto& noise = pattern.Noise();
            const float gradientRepeats = std::abs(object.GetTransform().Scale().x);
            const auto triangleOffset = static_cast<std::uint32_t>(triangles.size());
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
            const auto triangleCount = static_cast<std::uint32_t>(triangles.size())
                - triangleOffset;
            objects.push_back({
                model,
                inverse,
                normal,
                glm::vec4(object.Color(), 1.0f),
                glm::vec4(material.Ambient(), material.Diffuse(),
                    material.Specular(), material.Shininess()),
                glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(),
                    material.Roughness(), 0.0f),
                glm::vec4(material.Reflective(), material.Transparency(),
                    material.RefractiveIndex(), 0.0f),
                glm::vec4(static_cast<float>(object.Type()),
                    0.0f, static_cast<float>(triangleOffset), static_cast<float>(triangleCount)),
                glm::inverse(pattern.GetTransform().Matrix()),
                pattern.GetTransform().Matrix(),
                glm::vec4(pattern.A(), gradientRepeats),
                glm::vec4(pattern.B(), noise.frequency()),
                glm::vec4(pattern.Enabled() ? 1.0f : 0.0f,
                    static_cast<float>(pattern.Type()) + 1.0f
                        + (object.Type() == ObjectType::Plane ? 4.0f : 0.0f),
                    noise.enabled() ? 1.0f : 0.0f, noise.strength())
            });
        }
        if (objects.empty())
        {
            // SRV 需要有效地址。着色器仍收到实际对象数 0。
            objects.push_back({glm::mat4(1.0f), glm::mat4(1.0f), glm::mat4(1.0f),
                glm::vec4(0.0f), glm::vec4(0.0f), glm::vec4(0.0f), glm::vec4(0.0f),
                glm::vec4(0.0f),
                glm::mat4(1.0f), glm::mat4(1.0f), glm::vec4(0.0f), glm::vec4(0.0f),
                glm::vec4(0.0f)});
        }
        if (!CreateBuffer(objects.data(), objects.size() * sizeof(RayObjectGpu),
            rayObjectBuffer_, error))
        {
            return false;
        }
        const RayTriangleGpu placeholder{};
        const void* triangleData = triangles.empty() ? &placeholder : triangles.data();
        const std::size_t triangleBytes = triangles.empty()
            ? sizeof(placeholder) : triangles.size() * sizeof(RayTriangleGpu);
        return CreateBuffer(triangleData, triangleBytes, rayTriangleBuffer_, error);
    }

    void Dx12Renderer::RenderRay(const Scene& scene, const Camera& camera)
    {
        // DXR 每帧重建对象缓冲，录制 DispatchRays，再走同一条 readback 上传路径。
        if (!colorTarget_ || !readback_ || width_ <= 0 || height_ <= 0)
        {
            return;
        }
        std::string error;
        if (!BuildRayScene(scene, error))
        {
            return;
        }
        allocator_->Reset();
        commandList_->Reset(allocator_.Get(), nullptr);
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;
        if (FAILED(commandList_.As(&rayList)))
        {
            return;
        }
        if (colorState_ != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            const auto barrier = Transition(colorTarget_.Get(), colorState_,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            rayList->ResourceBarrier(1, &barrier);
            colorState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        }
        const auto uav = rayUavHeap_->GetGPUDescriptorHandleForHeapStart();
        ID3D12DescriptorHeap* heaps[] = {rayUavHeap_.Get()};
        // 根参数绑定顺序必须与 CreateRayPipeline 的根签名保持一致。
        rayList->SetDescriptorHeaps(1, heaps);
        rayList->SetPipelineState1(rayState_.Get());
        rayList->SetComputeRootSignature(rayRootSignature_.Get());
        rayList->SetComputeRootDescriptorTable(0, uav);
        rayList->SetComputeRootShaderResourceView(1, rayTlas_->GetGPUVirtualAddress());
        rayList->SetComputeRootShaderResourceView(2, rayObjectBuffer_->GetGPUVirtualAddress());
        rayList->SetComputeRootShaderResourceView(3, rayTriangleBuffer_->GetGPUVirtualAddress());
        auto environmentHandle = rayUavHeap_->GetGPUDescriptorHandleForHeapStart();
        environmentHandle.ptr += rayDescriptorStride_;
        rayList->SetComputeRootDescriptorTable(5, environmentHandle);

        // 使用编辑器相机的正交基生成视锥射线，保持两个视口的视角一致。
        const auto forward = glm::normalize(camera.Target() - camera.Position());
        const auto right = glm::normalize(glm::cross(forward, camera.Up()));
        const auto up = glm::normalize(glm::cross(right, forward));
        // FOV 对应长边，与 CPU 和 GLSL 保持一致。
        const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
        const float halfView = std::tan(glm::radians(camera.Fov()) * 0.5f);
        const float halfWidth = halfView * std::min(1.0f, aspect);
        const float halfHeight = halfView / std::max(1.0f, aspect);
        RayCameraGpu constants{};
        constants.origin = glm::vec4(camera.Position(), 1.0f);
        constants.forward = glm::vec4(forward, 0.0f);
        constants.right = glm::vec4(right, 0.0f);
        constants.up = glm::vec4(up, 0.0f);
        const auto objectCount = std::count_if(scene.Objects().begin(), scene.Objects().end(),
            [](const SceneObject& object) { return object.Visible(); });
        constants.viewport = glm::vec4(halfWidth, halfHeight,
            static_cast<float>(objectCount), static_cast<float>(scene.RayBounces()));
        constants.light = scene.Light().PositionData();
        constants.intensity = scene.Light().IntensityData();
        constants.lightDirection = scene.Light().DirectionData();
        constants.background = glm::vec4(kCornflowerBlue[0], kCornflowerBlue[1],
            kCornflowerBlue[2], 1.0f);
        constants.iblData = glm::vec4(iblData_ && scene.GetEnvironment().Enabled() ? 1.0f : 0.0f,
            scene.GetEnvironment().Background() ? 1.0f : 0.0f,
            scene.GetEnvironment().Intensity(), scene.GetEnvironment().Exposure());
        constants.iblRotation = glm::vec4(scene.GetEnvironment().Rotation(), 0.0f, 0.0f, 0.0f);
        rayList->SetComputeRoot32BitConstants(4, 40, &constants, 0);

        // Shader Table 记录顺序：RayGen、Miss、ShadowMiss、HitGroup。
        D3D12_DISPATCH_RAYS_DESC dispatch{};
        const auto tableAddress = rayShaderTable_->GetGPUVirtualAddress();
        dispatch.RayGenerationShaderRecord = {tableAddress, rayRecordSize_};
        dispatch.MissShaderTable = {tableAddress + rayRecordSize_, rayRecordSize_ * 2, rayRecordSize_};
        dispatch.HitGroupTable = {tableAddress + rayRecordSize_ * 3, rayRecordSize_, rayRecordSize_};
        dispatch.Width = static_cast<UINT>(width_);
        dispatch.Height = static_cast<UINT>(height_);
        dispatch.Depth = 1;
        rayList->DispatchRays(&dispatch);
        // UAV 写入完成后转换为复制源，再复用 CPU readback 通道。
        const auto barrier = Transition(colorTarget_.Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        rayList->ResourceBarrier(1, &barrier);
        colorState_ = D3D12_RESOURCE_STATE_COPY_SOURCE;

        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = colorTarget_.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = readback_.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0,
            &destination.PlacedFootprint, nullptr, nullptr, nullptr);
        rayList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        rayList->Close();
        ID3D12CommandList* lists[] = {commandList_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        WaitGpu();
        UploadDisplayTexture();
    }

    void Dx12Renderer::ReleaseTarget()
    {
        // 目标尺寸变化或关闭时释放与视口大小相关的资源。
        WaitGpu();
        rasterConstantBuffers_.clear();
        ReleaseCaptureTargets();
        readback_.Reset();
        depthTarget_.Reset();
        colorTarget_.Reset();
        dsvHeap_.Reset();
        rtvHeap_.Reset();
        width_ = 0;
        height_ = 0;
        colorState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
        pixels_.clear();
    }

    void Dx12Renderer::ReleaseCaptureTargets()
    {
        planeCapture_ = {};
        cubeCapture_ = {};
        captureRtvHeap_.Reset();
        captureDsvHeap_.Reset();
        reflectionViewProjection_ = glm::mat4(1.0f);
        clipPlane_ = glm::vec4(0.0f);
        planeReflectionId_ = 0;
        cubeReflectionId_ = 0;
        capturePass_ = false;
    }

    void Dx12Renderer::ReleaseDevice()
    {
        Shutdown();
    }

    void Dx12Renderer::DrawGrid(const Camera& camera, const glm::mat4& view,
                                const glm::mat4& projection)
    {
        RasterConstantsGpu values{};
        values.model = glm::scale(glm::mat4(1.0f), glm::vec3(kGridExtent, 1.0f, kGridExtent));
        values.mvp = projection * view * values.model;
        values.eye = glm::vec4(camera.Position(), 1.0f);

        std::array<std::uint8_t, kRasterBufferSize> bytes{};
        std::memcpy(bytes.data(), &values, sizeof(values));
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;
        std::string error;
        if (!CreateBuffer(bytes.data(), bytes.size(), constantBuffer, error))
        {
            return;
        }

        // 与对象常量一起保留到 fence 完成，避免 GPU 读取已释放资源。
        rasterConstantBuffers_.push_back(constantBuffer);
        commandList_->SetPipelineState(gridPipeline_.Get());
        commandList_->SetGraphicsRootConstantBufferView(0, constantBuffer->GetGPUVirtualAddress());
        commandList_->IASetVertexBuffers(0, 1, &plane_.vertexView);
        commandList_->IASetIndexBuffer(&plane_.indexView);
        commandList_->DrawIndexedInstanced(plane_.indexCount, 1, 0, 0, 0);
    }

    void Dx12Renderer::DrawSky(const glm::mat4& view, const glm::mat4& projection,
                               const Environment& environment,
                               const glm::vec3& eye)
    {
        RasterConstantsGpu values{};
        values.eye = glm::vec4(eye, 0.0f);
        values.iblData = glm::vec4(1.0f, 1.0f, environment.Intensity(), environment.Exposure());
        values.iblRotation = glm::vec4(environment.Rotation(), 0.0f, 0.0f, 0.0f);
        values.skyPass.x = 1.0f;
        values.inverseViewProjection = glm::inverse(projection * view);

        std::array<std::uint8_t, kRasterBufferSize> bytes{};
        std::memcpy(bytes.data(), &values, sizeof(values));
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;
        std::string error;
        if (!CreateBuffer(bytes.data(), bytes.size(), constantBuffer, error))
        {
            return;
        }

        rasterConstantBuffers_.push_back(constantBuffer);
        commandList_->SetPipelineState(gridPipeline_.Get());
        commandList_->SetGraphicsRootConstantBufferView(0, constantBuffer->GetGPUVirtualAddress());
        commandList_->IASetVertexBuffers(0, 1, &plane_.vertexView);
        commandList_->DrawInstanced(3, 1, 0, 0);
    }

    void Dx12Renderer::DrawObject(const SceneObject& object, const Scene& scene,
                                  const Camera& camera, const glm::mat4& view,
                                  const glm::mat4& projection)
    {
        // 每个对象使用独立的常量缓冲，避免录制多个 Draw 后数据互相覆盖。
        const auto model = Model(object);
        const auto mvp = projection * view * model;
        const auto& pattern = object.Material().Pattern();
        const auto& material = object.Material();
        const auto& noise = pattern.Noise();
        const float gradientRepeats = std::abs(object.GetTransform().Scale().x);
        RasterConstantsGpu values{
            mvp,
            model,
            glm::vec4(object.Color(), object.Id() == scene.SelectedId() ? 1.0f : 0.0f),
            glm::vec4(material.Ambient(), material.Diffuse(), material.Specular(),
                material.Shininess()),
            glm::vec4(material.PbrEnabled() ? 1.0f : 0.0f, material.Metallic(),
                material.Roughness(), 0.0f),
            scene.Light().PositionData(),
            scene.Light().IntensityData(),
            glm::vec4(camera.Position(), 0.0f),
            glm::inverse(pattern.GetTransform().Matrix()),
            pattern.GetTransform().Matrix(),
            glm::vec4(pattern.A(), gradientRepeats),
            glm::vec4(pattern.B(), noise.frequency()),
            glm::vec4(pattern.Enabled() ? 1.0f : 0.0f,
                static_cast<float>(pattern.Type()) + 1.0f
                    + (object.Type() == ObjectType::Plane ? 4.0f : 0.0f),
                noise.enabled() ? 1.0f : 0.0f, noise.strength()),
            glm::vec4(!shadowPass_ && scene.Light().RasterShadows() ? 1.0f : 0.0f,
                shadowFar_, static_cast<float>(kShadowSize), kShadowNear),
            glm::vec4(iblData_ && scene.GetEnvironment().Enabled() ? 1.0f : 0.0f,
                scene.GetEnvironment().Background() ? 1.0f : 0.0f,
                scene.GetEnvironment().Intensity(), scene.GetEnvironment().Exposure()),
            glm::vec4(scene.GetEnvironment().Rotation(), 0.0f, 0.0f, 0.0f),
            glm::vec4(0.0f),
            glm::inverse(projection * view)
        };
        const bool planeReflection = !capturePass_ && object.Id() == planeReflectionId_;
        const bool cubeReflection = !capturePass_ && object.Id() == cubeReflectionId_;
        values.reflectionViewProjection = reflectionViewProjection_;
        // x 是混合权重，y/z 选择平面或球体，w 禁用捕获通道中的递归采样。
        values.optical = glm::vec4(planeReflection || cubeReflection
                ? material.Reflective() : 0.0f,
            planeReflection ? 1.0f : 0.0f, cubeReflection ? 1.0f : 0.0f,
            capturePass_ ? 1.0f : 0.0f);
        values.clipPlane = clipPlane_;
        values.lightDirection = scene.Light().DirectionData();
        values.directionalShadow = directionalShadow_;

        std::array<std::uint8_t, kRasterBufferSize> bytes{};
        std::memcpy(bytes.data(), &values, sizeof(values));
        Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer;
        std::string error;
        if (!CreateBuffer(bytes.data(), bytes.size(), constantBuffer, error))
        {
            return;
        }
        rasterConstantBuffers_.push_back(constantBuffer);

        const auto* mesh = MeshFor(object);
        if (!mesh)
        {
            return;
        }
        commandList_->SetGraphicsRootConstantBufferView(0,
            constantBuffer->GetGPUVirtualAddress());
        commandList_->IASetVertexBuffers(0, 1, &mesh->vertexView);
        commandList_->IASetIndexBuffer(&mesh->indexView);
        commandList_->DrawIndexedInstanced(mesh->indexCount, 1, 0, 0, 0);
    }

    void Dx12Renderer::UploadDisplayTexture()
    {
        // readback 行跨度通常大于 width * 4，必须逐行复制到紧凑像素数组。
        D3D12_TEXTURE_COPY_LOCATION location{};
        location.pResource = readback_.Get();
        location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        const auto description = colorTarget_->GetDesc();
        device_->GetCopyableFootprints(&description, 0, 1, 0,
            &location.PlacedFootprint, nullptr, nullptr, nullptr);

        // 最后一行可能没有尾部填充，按实际缓冲区大小映射，避免 Map 越界。
        const D3D12_RANGE range{0, static_cast<SIZE_T>(readback_->GetDesc().Width)};
        void* mapped = nullptr;
        if (FAILED(readback_->Map(0, &range, &mapped)))
        {
            return;
        }
        const auto rowSize = static_cast<std::size_t>(width_) * 4;
        for (int row = 0; row < height_; ++row)
        {
            std::memcpy(pixels_.data() + static_cast<std::size_t>(row) * rowSize,
                static_cast<const std::uint8_t*>(mapped)
                    + static_cast<std::size_t>(row) * location.PlacedFootprint.Footprint.RowPitch,
                rowSize);
        }
        readback_->Unmap(0, nullptr);

        // 这里是 DX12 到现有 ImGui/OpenGL 显示链路的唯一桥接点。
        glBindTexture(GL_TEXTURE_2D, displayTexture_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGBA,
            GL_UNSIGNED_BYTE, pixels_.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void Dx12Renderer::WaitGpu()
    {
        // 提交 fence 并同步等待，保证下一次重建或映射不会读到未完成的数据。
        if (!queue_ || !fence_ || fenceEvent_ == nullptr)
        {
            return;
        }
        ++fenceValue_;
        queue_->Signal(fence_.Get(), fenceValue_);
        if (fence_->GetCompletedValue() < fenceValue_)
        {
            fence_->SetEventOnCompletion(fenceValue_, fenceEvent_);
            WaitForSingleObject(fenceEvent_, INFINITE);
        }
    }

    glm::mat4 Dx12Renderer::Model(const SceneObject& object)
    {
        return scene_editor::Model(object);
    }
}
