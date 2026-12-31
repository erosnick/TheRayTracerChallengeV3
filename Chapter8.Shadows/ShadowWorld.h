#pragma once

#include "../Chapter7.MakingAScene/World.h"
#include "../SceneEditor/Include/Environment.h"

#include <filesystem>
#include <memory>

namespace raytracer
{
struct LoadedScene;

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
    friend LoadedScene loadScene(const std::filesystem::path& path, bool withIbl);

    double lightVisibility(const Tuple& point) const;
    Color sampleEnvironment(const Tuple& direction, int map, double lod = 0.0) const;

    std::shared_ptr<const scene_editor::IblData> environment_;
    scene_editor::Environment environmentSettings_;
};
}
