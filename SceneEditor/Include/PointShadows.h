#pragma once

#include <array>
#include <glm/gtc/matrix_transform.hpp>

#include "SceneTypes.h"

namespace scene_editor
{
    inline constexpr int kShadowSize = 1024;
    inline constexpr int kShadowFaces = 6;
    inline constexpr int kShadowTextureUnit = 2;
    inline constexpr float kShadowNear = 0.001f;

    // 两种 API 使用相同的 Cubemap 朝向，DX12 顶点着色器负责视口 Y 翻转。
    inline std::array<glm::mat4, kShadowFaces> ShadowViews(const glm::vec3& position)
    {
        constexpr glm::vec3 directions[] = {
            {1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
            {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
        };
        constexpr glm::vec3 ups[] = {
            {0, -1, 0}, {0, -1, 0}, {0, 0, 1},
            {0, 0, -1}, {0, -1, 0}, {0, -1, 0}
        };
        std::array<glm::mat4, kShadowFaces> views;
        for (int face = 0; face < kShadowFaces; ++face)
        {
            views[face] = glm::lookAt(position, position + directions[face], ups[face]);
        }
        return views;
    }

    // 包围投射物与接收面，共用球体、平面和网格的世界空间边界。
    template<class Visitor>
    void VisitShadowCorners(const Scene& scene, Visitor&& visit)
    {
        for (const auto& object : scene.Objects())
        {
            if (!object.Visible())
            {
                continue;
            }
            glm::vec3 low(-1.0f), high(1.0f);
            if (object.Type() == ObjectType::Plane)
            {
                high = {object.PlaneSize().x * 0.5f, 0.0f, object.PlaneSize().y * 0.5f};
                low = -high;
            }
            else if (object.Type() == ObjectType::Sphere)
            {
                high = glm::vec3(object.Radius());
                low = -high;
            }
            else if (object.Type() == ObjectType::Mesh)
            {
                if (object.MeshPositions().empty())
                {
                    continue;
                }
                low = high = object.MeshPositions().front();
                for (const auto& point : object.MeshPositions())
                {
                    low = glm::min(low, point);
                    high = glm::max(high, point);
                }
            }
            const auto model = object.GetTransform().Matrix();
            for (int corner = 0; corner < 8; ++corner)
            {
                const glm::vec3 local((corner & 1) ? high.x : low.x,
                    (corner & 2) ? high.y : low.y, (corner & 4) ? high.z : low.z);
                const auto world = glm::vec3(model * glm::vec4(local, 1.0f));
                visit(world);
            }
        }
    }

    inline float ShadowFar(const Scene& scene)
    {
        float farPlane = 1.0f;
        VisitShadowCorners(scene, [&](const glm::vec3& world)
        {
            farPlane = glm::max(farPlane, glm::distance(world, scene.Light().Position()));
        });
        constexpr float kBoundsMargin = 1.01f;
        return farPlane * kBoundsMargin;
    }

    // 正交投影沿灯光方向覆盖可见几何。方向光的位置不参与投影。
    inline glm::mat4 DirectionalShadow(const Scene& scene)
    {
        constexpr glm::vec3 kUp(0, 1, 0);
        constexpr glm::vec3 kSide(1, 0, 0);
        constexpr float kUpLimit = 0.99f;
        constexpr float kPadding = 0.1f;
        const auto direction = scene.Light().Direction();
        const auto up = glm::abs(glm::dot(kUp, direction)) < kUpLimit ? kUp : kSide;
        const auto view = glm::lookAt(glm::vec3(0.0f), direction, up);
        glm::vec3 low(0.0f), high(0.0f);
        bool first = true;
        VisitShadowCorners(scene, [&](const glm::vec3& world)
        {
            const glm::vec3 local = view * glm::vec4(world, 1.0f);
            low = first ? local : glm::min(low, local);
            high = first ? local : glm::max(high, local);
            first = false;
        });
        const auto padding = glm::max(glm::vec3(kPadding), (high - low) / float(kShadowSize));
        low -= padding;
        high += padding;
        return glm::ortho(low.x, high.x, low.y, high.y, -high.z, -low.z) * view;
    }
}
