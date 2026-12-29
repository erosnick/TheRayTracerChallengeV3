#pragma once

#include "../Chapter7.MakingAScene/World.h"

namespace raytracer
{
class ShadowWorld : public World
{
public:
    ShadowWorld() = default;
    explicit ShadowWorld(const World& world);

    bool isShadowed(const Tuple& point) const;
    Color shadeHit(const HitComputations& computations, int remaining = 5) const;
    Color colorAt(const Ray& ray, int remaining = 5) const;
    Color reflectedColor(const HitComputations& computations, int remaining = 5) const;
    Color refractedColor(const HitComputations& computations, int remaining = 5) const;

private:
    double lightVisibility(const Tuple& point) const;
};
}
