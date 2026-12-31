#pragma once

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec4.hpp>

namespace scene_editor
{
    // 数值与 Raster 和 Ray Trace 的常量缓冲一致。
    enum class LightType
    {
        Point,
        Directional,
        Spot
    };

    inline constexpr std::string_view kLightNames[] = {"point", "directional", "spot"};
    inline constexpr const char* kLightLabels[] = {"Point Light", "Directional Light", "Spot Light"};
    inline constexpr int kLightCount = static_cast<int>(std::size(kLightNames));
    inline constexpr float kMinOuterCone = 1.0f;
    inline constexpr float kMaxOuterCone = 89.0f;
    inline constexpr float kConeGap = 0.5f;
    inline constexpr float kDefaultInnerCone = 20.0f;
    inline constexpr float kDefaultOuterCone = 30.0f;

    class SceneLight
    {
    public:
        glm::vec3& Position() { return position_; }
        const glm::vec3& Position() const { return position_; }
        glm::vec3& Intensity() { return intensity_; }
        const glm::vec3& Intensity() const { return intensity_; }
        bool& RasterShadows() { return rasterShadows_; }
        bool RasterShadows() const { return rasterShadows_; }

        LightType Type() const { return type_; }
        void SetType(LightType type) { type_ = type; }
        const glm::vec3& Direction() const { return direction_; }
        void SetDirection(const glm::vec3& direction)
        {
            const float length = glm::length(direction);
            if (std::isfinite(length) && length > 0.0f)
            {
                direction_ = direction / length;
            }
        }

        float InnerCone() const { return innerCone_; }
        float OuterCone() const { return outerCone_; }
        void SetCone(float inner, float outer)
        {
            if (!std::isfinite(inner) || !std::isfinite(outer))
            {
                return;
            }

            outerCone_ = std::clamp(outer, kMinOuterCone, kMaxOuterCone);
            innerCone_ = std::clamp(inner, 0.0f, outerCone_ - kConeGap);
        }

        // w 分别编码类型、内锥余弦和外锥余弦。
        glm::vec4 PositionData() const { return {position_, static_cast<float>(type_)}; }
        glm::vec4 IntensityData() const { return {intensity_, std::cos(glm::radians(innerCone_))}; }
        glm::vec4 DirectionData() const { return {direction_, std::cos(glm::radians(outerCone_))}; }
        bool operator==(const SceneLight&) const = default;

    private:
        LightType type_ = LightType::Point;
        glm::vec3 position_{-6.0f, 9.0f, 6.0f};
        glm::vec3 intensity_{1.0f};
        glm::vec3 direction_{0.0f, -1.0f, 0.0f};
        float innerCone_ = kDefaultInnerCone;
        float outerCone_ = kDefaultOuterCone;
        bool rasterShadows_ = true;
    };

    inline constexpr char kRayBouncesKey[] = "ray_bounces";
    inline constexpr int kDefaultBounces = 5;
    inline constexpr int kMinBounces = 0;
    inline constexpr int kMaxBounces = 8;
}
