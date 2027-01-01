#include "Model.h"
#include "Normals.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
#define CGLTF_IMPLEMENTATION
#include "../ThirdParty/cgltf/cgltf.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include "../ThirdParty/glm/glm/glm.hpp"
#include <algorithm>
#include <stdexcept>

namespace model
{
    namespace
    {
        glm::vec3 ReadVec(const cgltf_accessor& source, cgltf_size index)
        {
            float v[3]{};
            if (index >= source.count || source.type != cgltf_type_vec3
                || !cgltf_accessor_read_float(&source, index, v, 3))
            {
                throw std::runtime_error("Invalid glTF vertex");
            }
            return {v[0], v[1], v[2]};
        }

        void ReadMaterial(const cgltf_material& source, Part& part)
        {
            // 保留 PBR 参数，同时为 Phong 路径提供近似值。
            const auto& pbr = source.pbr_metallic_roughness;
            const auto& color = pbr.base_color_factor;
            part.color = {color[0], color[1], color[2]};
            part.metallic = pbr.metallic_factor;
            part.roughness = pbr.roughness_factor;
            constexpr float dielectric = 0.04f;
            constexpr float minRoughness = 0.05f;
            const float roughness = std::max(minRoughness, pbr.roughness_factor);
            part.diffuse = 1.0f - pbr.metallic_factor;
            part.specular = dielectric + (1.0f - dielectric) * pbr.metallic_factor;
            part.shininess = std::max(1.0f, 2.0f / (roughness * roughness) - 2.0f);
            if (source.alpha_mode == cgltf_alpha_mode_blend)
            {
                part.transparency = 1.0f - color[3];
            }
            if (source.has_transmission)
            {
                part.transparency = std::max(part.transparency, source.transmission.transmission_factor);
            }
            if (source.has_ior)
            {
                part.ior = source.ior.ior;
            }
        }

        void ReadPrimitive(const cgltf_primitive& primitive, const glm::mat4& world, Parts& parts)
        {
            const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
            const auto* normals = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
            if (primitive.type != cgltf_primitive_type_triangles || !positions)
            {
                return;
            }

            auto part = std::make_shared<Part>();
            if (primitive.material)
            {
                ReadMaterial(*primitive.material, *part);
            }

            // 将节点层级烘焙到模型空间。镜像节点要反转绕序。
            const glm::mat3 linear(world);
            const float determinant = glm::determinant(linear);
            if (determinant == 0.0f)
            {
                return;
            }
            const auto normalMatrix = glm::transpose(glm::inverse(linear));
            const auto count = primitive.indices ? primitive.indices->count : positions->count;
            for (cgltf_size i = 0; i + 2 < count; i += 3)
            {
                glm::vec3 p[3], n[3];
                for (cgltf_size j = 0; j < 3; ++j)
                {
                    const auto k = i + (determinant < 0.0f ? 2 - j : j);
                    const auto index = primitive.indices
                        ? cgltf_accessor_read_index(primitive.indices, k) : k;
                    p[j] = glm::vec3(world * glm::vec4(ReadVec(*positions, index), 1.0f));
                    if (normals)
                    {
                        n[j] = normalMatrix * ReadVec(*normals, index);
                    }
                }

                const auto face = detail::UnitNormal(glm::cross(p[1] - p[0], p[2] - p[0]));
                if (face == glm::vec3(0.0f))
                {
                    continue;
                }

                for (int j = 0; j < 3; ++j)
                {
                    part->indices.push_back(static_cast<std::uint32_t>(part->positions.size()));
                    part->positions.push_back(p[j]);
                    part->normals.push_back(normals ? detail::AlignNormal(n[j], face) : face);
                }
            }
            if (!part->indices.empty())
            {
                parts.push_back(std::move(part));
            }
        }

        void ReadNode(const cgltf_node& node, Parts& parts)
        {
            if (node.mesh)
            {
                glm::mat4 world;
                cgltf_node_transform_world(&node, &world[0][0]);
                for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i)
                {
                    ReadPrimitive(node.mesh->primitives[i], world, parts);
                }
            }
            for (cgltf_size i = 0; i < node.children_count; ++i)
            {
                ReadNode(*node.children[i], parts);
            }
        }
    }

    Parts Load(const std::filesystem::path& path)
    {
        cgltf_options options{};
        cgltf_data* raw = nullptr;
        const auto name = path.string();
        const auto result = cgltf_parse_file(&options, name.c_str(), &raw);
        std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
        if (result != cgltf_result_success
            || cgltf_load_buffers(&options, raw, name.c_str()) != cgltf_result_success
            || cgltf_validate(raw) != cgltf_result_success)
        {
            throw std::runtime_error("Cannot load glTF: " + name);
        }

        Parts parts;
        const auto* scene = data->scene ? data->scene : data->scenes;
        if (scene)
        {
            for (cgltf_size i = 0; i < scene->nodes_count; ++i)
            {
                ReadNode(*scene->nodes[i], parts);
            }
        }
        else
        {
            for (cgltf_size i = 0; i < data->nodes_count; ++i)
            {
                if (!data->nodes[i].parent)
                {
                    ReadNode(data->nodes[i], parts);
                }
            }
        }
        if (parts.empty())
        {
            throw std::runtime_error("No glTF triangles: " + name);
        }
        return parts;
    }
}
