#pragma once

#include <cmath>

#include "SceneTypes.h"

namespace scene_editor
{
    class MaterialPreset
    {
    public:
        constexpr MaterialPreset(const char* name, glm::vec3 color, float metallic,
                                 float roughness, float reflective = 0.0f,
                                 float transparency = 0.0f, float ior = 1.0f)
            : name_(name), color_(color), metallic_(metallic), roughness_(roughness),
              reflective_(reflective), transparency_(transparency), ior_(ior)
        {
        }

        const char* Name() const { return name_; }

        bool Matches(const SurfaceMaterial& material) const
        {
            if (!material.PbrEnabled() || material.Pattern().Enabled())
            {
                return false;
            }

            // 容许 YAML 中十进制参数的舍入误差。
            const auto sameScalar = [](float a, float b)
            {
                constexpr float tolerance = 1e-5f;
                return std::abs(a - b) <= tolerance;
            };
            const auto& color = material.Color();
            return sameScalar(color.r, color_.r) && sameScalar(color.g, color_.g) && sameScalar(color.b, color_.b)
                && sameScalar(material.Metallic(), metallic_) && sameScalar(material.Roughness(), roughness_)
                && sameScalar(material.Reflective(), reflective_) && sameScalar(material.Transparency(), transparency_)
                && sameScalar(material.RefractiveIndex(), ior_);
        }

        void Apply(SurfaceMaterial& material) const
        {
            // 关闭着色图案，保留颜色、变换和噪声设置。
            material.Pattern().Enabled() = false;
            material.PbrEnabled() = true;
            material.Color() = color_;
            material.Metallic() = metallic_;
            material.Roughness() = roughness_;

            // 切换到不透明材质时清除玻璃的光学参数。
            material.Reflective() = reflective_;
            material.Transparency() = transparency_;
            material.RefractiveIndex() = ior_;
        }

    private:
        const char* name_;
        glm::vec3 color_;
        float metallic_;
        float roughness_;
        float reflective_;
        float transparency_;
        float ior_;
    };

    // RGB 为线性值。透明度和反射权重沿用现有光追混合。
    inline constexpr MaterialPreset kMaterialPresets[] = {
        {"Steel",   {0.56f, 0.57f, 0.58f}, 1.0f, 0.30f},
        {"Copper",  {0.95f, 0.64f, 0.54f}, 1.0f, 0.25f},
        {"Glass",   {1.00f, 1.00f, 1.00f}, 0.0f, 0.04f, 1.0f, 1.0f, 1.52f},
        {"Wood",    {0.28f, 0.12f, 0.05f}, 0.0f, 0.65f},
        {"Plastic", {0.04f, 0.18f, 0.55f}, 0.0f, 0.35f},
        {"Stone",   {0.29f, 0.26f, 0.22f}, 0.0f, 0.85f},
    };
}
