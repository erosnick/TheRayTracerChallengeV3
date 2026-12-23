#pragma once

#include "../Chapter6.LightAndShading/Lighting.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace raytracer
{
class World
{
public:
    const std::optional<PointLight>& light() const { return light_; }
    void setLight(const PointLight& light) { light_ = light; }

    template<typename T>
    T& addObject(T object)
    {
        auto owned = std::make_shared<T>(std::move(object));
        T& result = *owned;
        objects_.push_back(std::move(owned));
        return result;
    }

    const std::vector<std::shared_ptr<Shape>>& objects() const { return objects_; }

    Intersections intersect(const Ray& ray) const;
    bool isShadowed(const Tuple& point) const;
    Color shadeHit(const HitComputations& computations, int remaining = 5) const;
    Color colorAt(const Ray& ray, int remaining = 5) const;
    Color reflectedColor(const HitComputations& computations, int remaining = 5) const;
    Color refractedColor(const HitComputations& computations, int remaining = 5) const;

private:
    std::optional<PointLight> light_;
    std::vector<std::shared_ptr<Shape>> objects_;
};

World defaultWorld();
}
