#pragma once

#include "../ThirdParty/glm/glm/vec3.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace model
{
    // 每个部件只使用一种材质。编辑历史共享不可变几何数据。
    struct Part
    {
        std::vector<glm::vec3> positions;
        std::vector<glm::vec3> normals;
        std::vector<std::uint32_t> indices;
        glm::vec3 color{1.0f};
        float ambient = 0.1f;
        float diffuse = 0.9f;
        float specular = 0.9f;
        float shininess = 200.0f;
        float transparency = 0.0f;
        float ior = 1.0f;
        float metallic = 1.0f;
        float roughness = 1.0f;
    };

    using Parts = std::vector<std::shared_ptr<const Part>>;
    Parts Load(const std::filesystem::path& path);
}
