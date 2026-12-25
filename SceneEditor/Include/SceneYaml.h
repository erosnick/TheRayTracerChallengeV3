#pragma once

#include <filesystem>
#include <string>

#include "SceneTypes.h"

namespace scene_editor
{
    class SceneYaml
    {
    public:
        static bool Save(const std::filesystem::path& path, const Scene& scene, const Camera& camera, std::string& error);
        static bool Load(const std::filesystem::path& path, Scene& scene, Camera& camera, std::string& error);
    };
}
