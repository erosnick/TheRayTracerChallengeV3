#pragma once

#include "../Chapter7.MakingAScene/Camera.h"

#include <filesystem>
#include <memory>

namespace raytracer
{
struct LoadedScene
{
    std::unique_ptr<Camera> camera;
    World world;
};

LoadedScene loadScene(const std::filesystem::path& path);
}
