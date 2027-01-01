#pragma once

#include "../ThirdParty/glm/glm/geometric.hpp"
#include <cmath>

namespace model::detail
{
    inline glm::vec3 UnitNormal(const glm::vec3& normal)
    {
        const float squared = glm::dot(normal, normal);
        if (squared <= 0.0f || !std::isfinite(squared))
        {
            return glm::vec3(0.0f);
        }

        return normal / std::sqrt(squared);
    }

    inline glm::vec3 AlignNormal(const glm::vec3& normal, const glm::vec3& face)
    {
        const auto unit = UnitNormal(normal);
        if (unit == glm::vec3(0.0f))
        {
            return face;
        }

        // 着色法线保留平滑方向，所在半球由几何绕序决定。
        return glm::dot(unit, face) < 0.0f ? -unit : unit;
    }
}
