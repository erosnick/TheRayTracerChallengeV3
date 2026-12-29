#include "Rhi.h"

#include "ComputeRenderer.h"
#include "Dx12Renderer.h"
#include "Renderer.h"

namespace scene_editor
{
    namespace
    {
        class OpenGlRaster final : public IViewportBackend
        {
        public:
            bool Init(std::string& error) override { return renderer_.Init(error); }
            void Shutdown() override { renderer_.Shutdown(); }
            void Resize(int width, int height) override { renderer_.Resize(width, height); }
            void Render(const Scene& scene, const Camera& camera) override
            {
                renderer_.Render(scene, camera);
            }
            std::uintptr_t Texture() const override
            {
                return static_cast<std::uintptr_t>(renderer_.Texture());
            }
            bool Pick(const Scene& scene, const Camera& camera,
                      const glm::vec2& mouse, const glm::vec2& origin,
                      const glm::vec2& size, std::uint64_t& id) const override
            {
                return renderer_.Pick(scene, camera, mouse, origin, size, id);
            }

        private:
            Renderer renderer_;
        };

        class OpenGlRay final : public IViewportBackend
        {
        public:
            bool Init(std::string& error) override { return renderer_.Init(error); }
            void Shutdown() override { renderer_.Shutdown(); }
            void Resize(int width, int height) override { renderer_.Resize(width, height); }
            void Render(const Scene& scene, const Camera& camera) override
            {
                renderer_.Render(scene, camera);
            }
            std::uintptr_t Texture() const override
            {
                return static_cast<std::uintptr_t>(renderer_.Texture());
            }

        private:
            ComputeRenderer renderer_;
        };
    }

    const char* RenderBackendName(RenderBackend backend)
    {
        switch (backend)
        {
        case RenderBackend::OpenGL:
            return "OpenGL + GLSL";
        case RenderBackend::Dx12Raster:
            return "DX12 Raster + GLSL";
        case RenderBackend::Dx12RayTracing:
            return "DX12 Raster + DXR";
        }
        return "Unknown";
    }

    std::unique_ptr<IViewportBackend> CreateRasterBackend(RenderBackend backend)
    {
        if (backend == RenderBackend::OpenGL)
        {
            return std::make_unique<OpenGlRaster>();
        }
        // 两种 DX12 配置的左视口都走光栅管线，只有右视口可启用 DXR。
        return std::make_unique<Dx12Renderer>(false);
    }

    std::unique_ptr<IViewportBackend> CreateRayBackend(RenderBackend backend)
    {
        if (backend == RenderBackend::OpenGL || backend == RenderBackend::Dx12Raster)
        {
            return std::make_unique<OpenGlRay>();
        }
        return std::make_unique<Dx12Renderer>(true);
    }
}
