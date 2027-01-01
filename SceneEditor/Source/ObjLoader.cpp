#pragma warning(disable: 4996)
#define FAST_OBJ_IMPLEMENTATION
#include "../../ThirdParty/fast_obj/fast_obj.h"

#include "ObjLoader.h"
#include "../../ModelImport/Normals.h"

namespace scene_editor
{
    namespace
    {
        glm::vec3 Position(const fastObjMesh& source, unsigned int index)
        {
            const float* value = source.positions + index * 3;
            return {value[0], value[1], value[2]};
        }

        glm::vec3 Normal(const fastObjMesh& source, unsigned int index)
        {
            const float* value = source.normals + index * 3;
            return {value[0], value[1], value[2]};
        }
    }

    bool LoadObj(const std::filesystem::path& path, ObjMeshData& mesh,
                 std::string& error)
    {
        error.clear();
        const auto pathString = path.string();
        fastObjMesh* source = fast_obj_read(pathString.c_str());
        if (!source)
        {
            error = "Cannot load OBJ: " + pathString;
            return false;
        }

        mesh = {};
        const auto materialCount = source->material_count;
        if (materialCount > 0)
        {
            const auto& material = source->materials[0];
            mesh.material.Color() = {material.Kd[0], material.Kd[1], material.Kd[2]};
            mesh.material.Ambient() = (material.Ka[0] + material.Ka[1] + material.Ka[2]) / 3.0f;
            mesh.material.Diffuse() = 1.0f;
            mesh.material.Specular() = (material.Ks[0] + material.Ks[1] + material.Ks[2]) / 3.0f;
            mesh.material.Shininess() = material.Ns;
            mesh.material.Transparency() = 1.0f - material.d;
            mesh.material.RefractiveIndex() = material.Ni > 0.0f ? material.Ni : 1.0f;
        }

        std::size_t indexOffset = 0;
        for (unsigned int face = 0; face < source->face_count; ++face)
        {
            const unsigned int count = source->face_vertices[face];
            if (count < 3)
            {
                indexOffset += count;
                continue;
            }

            const auto first = source->indices[indexOffset];
            for (unsigned int corner = 1; corner + 1 < count; ++corner)
            {
                const auto second = source->indices[indexOffset + corner];
                const auto third = source->indices[indexOffset + corner + 1];
                const glm::vec3 a = Position(*source, first.p);
                const glm::vec3 b = Position(*source, second.p);
                const glm::vec3 c = Position(*source, third.p);
                const auto faceNormal = model::detail::UnitNormal(glm::cross(b - a, c - a));
                if (faceNormal == glm::vec3(0.0f))
                {
                    continue;
                }

                const auto addVertex = [&](const fastObjIndex& index)
                {
                    const auto normal = index.n != 0 && source->normal_count > index.n
                        ? model::detail::AlignNormal(Normal(*source, index.n), faceNormal) : faceNormal;
                    mesh.vertices.push_back({Position(*source, index.p), normal});
                    mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size() - 1));
                };
                addVertex(first);
                addVertex(second);
                addVertex(third);
            }
            indexOffset += count;
        }

        fast_obj_destroy(source);
        if (mesh.indices.empty())
        {
            error = "OBJ contains no triangles: " + pathString;
            return false;
        }
        return true;
    }
}
