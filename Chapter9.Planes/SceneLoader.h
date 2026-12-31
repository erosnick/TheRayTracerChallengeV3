#pragma once

#include "../Chapter8.Shadows/ShadowWorld.h"
#include "../Chapter7.MakingAScene/Camera.h"

#include "../SceneEditor/Include/Lighting.h"

#include <filesystem>
#include <memory>

namespace raytracer
{
struct LoadedScene
{
    std::unique_ptr<Camera> camera;
    ShadowWorld world;
    int rayBounces = scene_editor::kDefaultBounces;
};

LoadedScene loadScene(const std::filesystem::path& path, bool withIbl = false);
}
