#pragma once

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include "SceneTypes.h"

namespace scene_editor
{
    struct ObjVertex
    {
        glm::vec3 position;
        glm::vec3 normal;
    };

    struct ObjMeshData
    {
        std::vector<ObjVertex> vertices;
        std::vector<std::uint32_t> indices;
        SurfaceMaterial material;
    };

    bool LoadObj(const std::filesystem::path& path, ObjMeshData& mesh,
                 std::string& error);
}
