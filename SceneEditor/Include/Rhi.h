#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <glm/vec2.hpp>

#include "SceneTypes.h"

namespace scene_editor
{
    enum class RenderBackend
    {
        OpenGL,
        Dx12Raster,
        Dx12RayTracing,
        VulkanRaster,
        VulkanCompute,
        VulkanRayTracing
    };

    const char* RenderBackendName(RenderBackend backend);

    // The editor consumes a display texture through ImGui. API-specific
    // resources stay inside a backend and are converted to this handle.
    class IViewportBackend
    {
    public:
        virtual ~IViewportBackend() = default;
        virtual bool Init(std::string& error) = 0;
        virtual void Shutdown() = 0;
        virtual void Resize(int width, int height) = 0;
        virtual void Render(const Scene& scene, const Camera& camera) = 0;
        virtual std::uintptr_t Texture() const = 0;
        virtual bool Pick(const Scene& scene, const Camera& camera,
                          const glm::vec2& mouse, const glm::vec2& origin,
                          const glm::vec2& size, std::uint64_t& id) const
        {
            return false;
        }
    };

    std::unique_ptr<IViewportBackend> CreateRasterBackend(RenderBackend backend);
    std::unique_ptr<IViewportBackend> CreateRayBackend(RenderBackend backend);
}
