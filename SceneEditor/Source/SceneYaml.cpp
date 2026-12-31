#include "SceneYaml.h"
#include "ObjLoader.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

#define NOMINMAX
#include <windows.h>

#include <glm/gtc/matrix_transform.hpp>
#include <yaml-cpp/yaml.h>

namespace scene_editor
{
    namespace
    {
        constexpr int kSceneVersion = 1;
        constexpr char kSphere[] = "sphere";
        constexpr char kPlane[] = "plane";
        constexpr char kCube[] = "cube";
        constexpr char kObj[] = "obj";
        constexpr char kGltf[] = "gltf";
        constexpr char kTranslate[] = "translate";
        constexpr char kScale[] = "scale";
        constexpr const char* kRotations[] = {"rotate_x", "rotate_y", "rotate_z"};

        template<int N>
        YAML::Node Vector(const glm::vec<N, float>& value)
        {
            YAML::Node node(YAML::NodeType::Sequence);
            node.SetStyle(YAML::EmitterStyle::Flow);
            for (int i = 0; i < N; ++i)
            {
                node.push_back(value[i]);
            }
            return node;
        }

        float Number(const YAML::Node& node)
        {
            const float value = node.as<float>();
            if (!std::isfinite(value))
            {
                throw YAML::RepresentationException(node.Mark(), "Expected a finite number");
            }
            return value;
        }

        void Read(const YAML::Node& node, float& value)
        {
            if (node)
            {
                value = Number(node);
            }
        }

        template<int N>
        void Read(const YAML::Node& node, glm::vec<N, float>& value)
        {
            if (!node)
            {
                return;
            }
            if (!node.IsSequence() || node.size() != N)
            {
                throw YAML::RepresentationException(node.Mark(), "Invalid vector length");
            }

            for (int i = 0; i < N; ++i)
            {
                value[i] = Number(node[i]);
            }
        }

        YAML::Node WriteTransform(const Transform& transform, const glm::vec3& scale)
        {
            YAML::Node steps(YAML::NodeType::Sequence);
            steps[0][kTranslate] = Vector(transform.Position());
            const auto angles = glm::radians(transform.Rotation());
            for (int axis = 2; axis >= 0; --axis)
            {
                if (angles[axis] != 0.0f)
                {
                    steps[steps.size()][kRotations[axis]] = angles[axis];
                }
            }
            steps[steps.size()][kScale] = Vector(scale);
            return steps;
        }

        YAML::Node WriteTransform(const Transform& transform)
        {
            return WriteTransform(transform, transform.Scale());
        }

        YAML::Node WriteObject(const SceneObject& object, const std::filesystem::path& folder)
        {
            const bool sphere = object.Type() == ObjectType::Sphere;
            const bool mesh = object.Type() == ObjectType::Mesh;
            const bool cube = object.Type() == ObjectType::Cube;
            const auto& material = object.Material();
            YAML::Node node;
            node["type"] = sphere ? kSphere : cube ? kCube : mesh ? (object.Geometry() ? kGltf : kObj) : kPlane;
            node["name"] = object.Name();
            node["visible"] = object.Visible();
            node["color"] = Vector(material.Color());
            node["ambient"] = material.Ambient();
            node["diffuse"] = material.Diffuse();
            node["specular"] = material.Specular();
            node["shininess"] = material.Shininess();
            node["reflective"] = material.Reflective();
            node["transparency"] = material.Transparency();
            node["refractiveIndex"] = material.RefractiveIndex();
            node["pbrEnabled"] = material.PbrEnabled();
            node["metallic"] = material.Metallic();
            node["roughness"] = material.Roughness();

            const auto& pattern = material.Pattern();
            if (pattern.Enabled())
            {
                auto patternNode = node["pattern"];
                patternNode["type"] = PatternTypeName(pattern.Type());
                patternNode["a"] = Vector(pattern.A());
                patternNode["b"] = Vector(pattern.B());
                patternNode["transform"] = WriteTransform(pattern.GetTransform());

                const auto& noise = pattern.Noise();
                if (noise != raytracer::Perlin{})
                {
                    patternNode[raytracer::perlinKey] = noise.enabled();
                    patternNode[raytracer::strengthKey] = noise.strength();
                    patternNode[raytracer::frequencyKey] = noise.frequency();
                }
            }

            const auto& transform = object.GetTransform();
            auto scale = transform.Scale();
            if (sphere)
            {
                // Chapter 8 renders a unit sphere. Keep its effective scale in the operation list.
                node["radius"] = object.Radius();
                scale *= object.Radius();
            }
            else if (mesh)
            {
                const std::filesystem::path file(object.ModelPath());
                const auto relative = file.is_absolute() ? file.lexically_relative(folder) : file;
                node["model"] = (relative.empty() ? file : relative).generic_string();
                if (object.Geometry())
                {
                    node["part"] = object.PartIndex();
                }
            }
            else if (!cube)
            {
                node["size"] = Vector(object.PlaneSize());
            }

            node["transform"] = WriteTransform(transform, scale);
            return node;
        }

        glm::mat4 ApplyStep(const glm::mat4& model, const YAML::Node& step)
        {
            if (!step.IsMap() || step.size() != 1)
            {
                throw YAML::RepresentationException(step.Mark(), "Expected one transform operation");
            }

            const auto key = step.begin()->first.as<std::string>();
            const auto value = step[key];
            if (key == kTranslate || key == kScale)
            {
                glm::vec3 v;
                Read(value, v);
                return key == kTranslate ? glm::translate(model, v) : glm::scale(model, v);
            }

            for (int axis = 0; axis < 3; ++axis)
            {
                if (key == kRotations[axis])
                {
                    return glm::rotate(model, Number(value), glm::mat3(1.0f)[axis]);
                }
            }
            throw YAML::RepresentationException(step.Mark(), "Unknown transform " + key);
        }

        void ReadTransform(const YAML::Node& node, Transform& transform)
        {
            if (!node)
            {
                return;
            }

            if (node.IsMap())
            {
                // Early editor files stored a TRS map in degrees.
                Read(node["position"], transform.Position());
                Read(node["rotation"], transform.Rotation());
                Read(node[kScale], transform.Scale());
            }
            else if (node.IsSequence())
            {
                glm::mat4 model(1.0f);
                for (const auto& step : node)
                {
                    model = ApplyStep(model, step);
                }
                if (!transform.SetMatrix(model))
                {
                    throw YAML::RepresentationException(node.Mark(), "Unsupported transform or zero scale");
                }
            }
            else
            {
                throw YAML::RepresentationException(node.Mark(), "Invalid transform");
            }

            for (int axis = 0; axis < 3; ++axis)
            {
                const float scale = transform.Scale()[axis];
                if (!std::isfinite(scale) || scale <= 0.0f || !std::isfinite(transform.Position()[axis]))
                {
                    throw YAML::RepresentationException(node.Mark(), "Invalid position or scale");
                }
            }
        }

        void ReadPattern(const YAML::Node& node, SurfacePattern& pattern)
        {
            if (!node)
            {
                return;
            }
            if (!node.IsMap() || !node["type"] || !node["a"] || !node["b"])
            {
                throw YAML::RepresentationException(node.Mark(), "Pattern requires a type and two colors");
            }

            const auto type = node["type"].as<std::string>();
            if (type == "stripe")
            {
                pattern.Type() = PatternType::Stripe;
            }
            else if (type == "gradient")
            {
                pattern.Type() = PatternType::Gradient;
            }
            else if (type == "ring")
            {
                pattern.Type() = PatternType::Ring;
            }
            else if (type == "checkers")
            {
                pattern.Type() = PatternType::Checkers;
            }
            else
            {
                throw YAML::RepresentationException(node["type"].Mark(), "Unknown pattern " + type);
            }

            Read(node["a"], pattern.A());
            Read(node["b"], pattern.B());
            ReadTransform(node["transform"], pattern.GetTransform());

            auto& noise = pattern.Noise();
            noise.enabled() = node[raytracer::perlinKey].as<bool>(false);
            Read(node[raytracer::strengthKey], noise.strength());
            Read(node[raytracer::frequencyKey], noise.frequency());
            if (!noise.valid())
            {
                throw YAML::RepresentationException(node.Mark(), "Invalid Perlin strength or frequency");
            }
            pattern.Enabled() = true;
        }

        void ReadProperties(const YAML::Node& node, Scene& scene, SceneObject& object,
                            const std::string& suffix = {});

        void ReadObject(const YAML::Node& node, Scene& scene,
                        const std::filesystem::path& basePath)
        {
            const auto type = node["type"].as<std::string>();
            const bool sphere = type == kSphere || type == "Sphere";
            const bool cube = type == kCube || type == "Cube";
            const bool mesh = type == kObj || type == "mesh" || type == "OBJ";
            const bool gltf = type == kGltf || type == "glTF";
            if (!sphere && !cube && !mesh && !gltf && type != kPlane && type != "Plane")
            {
                throw YAML::RepresentationException(node.Mark(), "Unknown object " + type);
            }

            if (gltf)
            {
                const auto path = std::filesystem::absolute(basePath / node["model"].as<std::string>()).lexically_normal();
                const auto parts = model::Load(path);
                const auto first = node["part"].as<std::size_t>(0);
                if (first >= parts.size())
                {
                    throw std::runtime_error("Invalid model part");
                }

                // 未指定 part 时导入全模型，保存时逐部件记录覆盖值。
                const auto end = node["part"] ? first + 1 : parts.size();
                for (auto i = first; i < end; ++i)
                {
                    auto& object = scene.Add(ObjectType::Mesh);
                    object.SetPart(path.string(), i, parts);
                    ReadProperties(node, scene, object, end - first > 1 ? " " + std::to_string(i + 1) : "");
                }
                return;
            }

            auto& object = scene.Add(sphere ? ObjectType::Sphere
                : cube ? ObjectType::Cube : mesh ? ObjectType::Mesh : ObjectType::Plane);
            if (mesh)
            {
                const auto model = node["model"].as<std::string>("");
                if (model.empty())
                {
                    throw YAML::RepresentationException(node.Mark(), "OBJ requires model");
                }
                ObjMeshData data;
                std::string loadError;
                if (!LoadObj(basePath / model, data, loadError))
                {
                    throw YAML::RepresentationException(node.Mark(), loadError);
                }
                object.SetObj(std::filesystem::absolute(basePath / model).lexically_normal().string(), data);
            }
            ReadProperties(node, scene, object);
        }

        void ReadProperties(const YAML::Node& node, Scene& scene, SceneObject& object,
                            const std::string& suffix)
        {
            const bool sphere = object.Type() == ObjectType::Sphere;
            if (const auto name = node["name"])
            {
                const auto value = name.as<std::string>();
                if (!scene.Rename(object.Id(), value + suffix))
                {
                    throw YAML::RepresentationException(name.Mark(), "Invalid or duplicate object name");
                }
            }
            object.Visible() = node["visible"].as<bool>(true);
            Read(node["radius"], object.Radius());
            Read(node["size"], object.PlaneSize());
            if (object.Radius() <= 0.0f || glm::any(glm::lessThanEqual(object.PlaneSize(), glm::vec2(0))))
            {
                throw YAML::RepresentationException(node.Mark(), "Invalid object dimensions");
            }
            ReadTransform(node["transform"], object.GetTransform());
            if (sphere && node["transform"] && node["transform"].IsSequence())
            {
                object.GetTransform().Scale() /= object.Radius();
            }

            const auto values = node["material"] ? node["material"] : node;
            auto& material = object.Material();
            Read(values["color"], material.Color());
            Read(values["ambient"], material.Ambient());
            Read(values["diffuse"], material.Diffuse());
            Read(values["specular"], material.Specular());
            Read(values["shininess"], material.Shininess());
            Read(values["reflective"], material.Reflective());
            Read(values["transparency"], material.Transparency());
            Read(values["refractiveIndex"], material.RefractiveIndex());
            material.PbrEnabled() = values["pbrEnabled"].as<bool>(material.PbrEnabled());
            Read(values["metallic"], material.Metallic());
            Read(values["roughness"], material.Roughness());
            material.Metallic() = std::clamp(material.Metallic(), 0.0f, 1.0f);
            material.Roughness() = std::clamp(material.Roughness(), 0.04f, 1.0f);
            ReadPattern(node["pattern"] ? node["pattern"] : values["pattern"], material.Pattern());
        }

        void ReadCamera(const YAML::Node& node, Camera& camera)
        {
            if (!node)
            {
                return;
            }

            Read(node["from"] ? node["from"] : node["position"], camera.Position());
            Read(node["to"] ? node["to"] : node["target"], camera.Target());
            Read(node["up"], camera.Up());
            if (const auto width = node["horizontal_size"])
            {
                camera.Resolution().x = width.as<int>();
            }
            if (const auto height = node["vertical_size"])
            {
                camera.Resolution().y = height.as<int>();
            }
            if (node["field_of_view"])
            {
                camera.Fov() = glm::degrees(Number(node["field_of_view"]));
            }
            else
            {
                Read(node["fov"], camera.Fov());
            }

            constexpr float minAxisLength = 1e-6f;
            const auto right = glm::cross(camera.Target() - camera.Position(), camera.Up());
            if (camera.Resolution().x <= 0 || camera.Resolution().y <= 0
                || camera.Fov() <= 0.0f || camera.Fov() >= 180.0f
                || !(glm::length(right) > minAxisLength))
            {
                throw YAML::RepresentationException(node.Mark(), "Invalid camera dimensions, FOV or orientation");
            }
        }

        void WriteFile(const std::filesystem::path& path, const YAML::Emitter& yaml)
        {
            // Replace only after the complete file has reached the destination volume.
            wchar_t temp[MAX_PATH]{};
            const auto folder = std::filesystem::absolute(path).parent_path();
            if (!GetTempFileNameW(folder.c_str(), L"rts", 0, temp))
            {
                throw std::runtime_error("Cannot create a temporary scene file");
            }

            try
            {
                std::ofstream output;
                output.exceptions(std::ios::badbit | std::ios::failbit);
                output.open(std::filesystem::path(temp), std::ios::binary);
                output << yaml.c_str() << '\n';
                output.close();
                std::filesystem::rename(temp, path);
            }
            catch (...)
            {
                DeleteFileW(temp);
                throw;
            }
        }
    }

    bool SceneYaml::Save(const std::filesystem::path& path, const Scene& scene, const Camera& camera, std::string& error)
    {
        error.clear();
        try
        {
            YAML::Node root;
            root["version"] = kSceneVersion;
            auto view = root["camera"];
            view["horizontal_size"] = camera.Resolution().x;
            view["vertical_size"] = camera.Resolution().y;
            view["field_of_view"] = glm::radians(camera.Fov());
            view["from"] = Vector(camera.Position());
            view["to"] = Vector(camera.Target());
            view["up"] = Vector(camera.Up());
            root[kRayBouncesKey] = scene.RayBounces();
            root["light"]["type"] = std::string(kLightNames[static_cast<int>(scene.Light().Type())]);
            root["light"]["direction"] = Vector(scene.Light().Direction());
            root["light"]["inner_cone"] = scene.Light().InnerCone();
            root["light"]["outer_cone"] = scene.Light().OuterCone();
            root["light"]["position"] = Vector(scene.Light().Position());
            root["light"]["intensity"] = Vector(scene.Light().Intensity());
            root["light"]["raster_shadows"] = scene.Light().RasterShadows();
            const auto& environment = scene.GetEnvironment();
            root["environment"]["enabled"] = environment.Enabled();
            root["environment"]["background"] = environment.Background();
            root["environment"]["intensity"] = environment.Intensity();
            root["environment"]["rotation"] = environment.Rotation();
            root["environment"]["exposure"] = environment.Exposure();
            const auto& environmentName = environment.Path();
            const auto environmentFile = std::filesystem::path(std::u8string(
                reinterpret_cast<const char8_t*>(environmentName.data()), environmentName.size()));
            const auto environmentPath = environmentFile.is_absolute()
                ? environmentFile.lexically_relative(std::filesystem::absolute(path).parent_path())
                : environmentFile;
            const auto utf8Path = (environmentPath.empty() ? environmentFile : environmentPath).generic_u8string();
            root["environment"]["file"] = std::string(utf8Path.begin(), utf8Path.end());

            YAML::Node objects(YAML::NodeType::Sequence);
            for (const auto& object : scene.Objects())
            {
                objects.push_back(WriteObject(object, std::filesystem::absolute(path).parent_path()));
            }
            root["objects"] = objects;

            YAML::Emitter yaml;
            yaml << root;
            if (!yaml.good())
            {
                throw std::runtime_error(yaml.GetLastError());
            }
            WriteFile(path, yaml);
            return true;
        }
        catch (const std::exception& exception)
        {
            error = exception.what();
            return false;
        }
    }

    bool SceneYaml::Load(const std::filesystem::path& path, Scene& scene, Camera& camera, std::string& error)
    {
        error.clear();
        try
        {
            std::ifstream input(path, std::ios::binary);
            if (!input)
            {
                throw std::runtime_error("Cannot open scene");
            }

            const auto root = YAML::Load(input);
            if (!root.IsMap() || !root["objects"].IsSequence())
            {
                throw std::runtime_error("Expected a scene with an objects list");
            }
            if (root["version"] && root["version"].as<int>() != kSceneVersion)
            {
                throw std::runtime_error("Unsupported scene version");
            }

            // Parse into temporary state so an invalid object leaves the current scene intact.
            Scene loaded;
            Camera view;
            ReadCamera(root["camera"], view);
            loaded.SetRayBounces(root[kRayBouncesKey].as<int>(kDefaultBounces));
            if (const auto light = root["light"])
            {
                Read(light["position"], loaded.Light().Position());
                Read(light["intensity"], loaded.Light().Intensity());
                loaded.Light().RasterShadows() = light["raster_shadows"].as<bool>(true);
                const auto type = light["type"].as<std::string>(std::string(kLightNames[0]));
                const auto* match = std::find(std::begin(kLightNames), std::end(kLightNames), type);
                if (match == std::end(kLightNames))
                {
                    throw YAML::RepresentationException(light.Mark(), "Invalid light type");
                }
                loaded.Light().SetType(static_cast<LightType>(match - kLightNames));
                auto direction = loaded.Light().Direction();
                Read(light["direction"], direction);
                loaded.Light().SetDirection(direction);
                float inner = loaded.Light().InnerCone();
                float outer = loaded.Light().OuterCone();
                Read(light["inner_cone"], inner);
                Read(light["outer_cone"], outer);
                loaded.Light().SetCone(inner, outer);
            }
            if (const auto environment = root["environment"])
            {
                auto& settings = loaded.GetEnvironment();
                settings.Enabled() = environment["enabled"].as<bool>(settings.Enabled());
                settings.Background() = environment["background"].as<bool>(settings.Background());
                settings.Intensity() = environment["intensity"].as<float>(settings.Intensity());
                settings.Rotation() = environment["rotation"].as<float>(settings.Rotation());
                settings.Exposure() = environment["exposure"].as<float>(settings.Exposure());
                const auto fileName = environment["file"].as<std::string>(settings.Path());
                // 内置资源随程序分发，自定义 EXR 相对于场景解析。
                if (fileName != kDefaultHdri)
                {
                    const std::filesystem::path file(std::u8string_view(
                        reinterpret_cast<const char8_t*>(fileName.data()), fileName.size()));
                    const auto resolved = file.is_absolute() ? file
                        : std::filesystem::absolute(path.parent_path() / file).lexically_normal();
                    const auto utf8Path = resolved.u8string();
                    settings.Path().assign(utf8Path.begin(), utf8Path.end());
                }
            }

            for (const auto& node : root["objects"])
            {
                ReadObject(node, loaded, path.parent_path());
            }
            loaded.ClearSelection();
            scene = std::move(loaded);
            camera = view;
            return true;
        }
        catch (const std::exception& exception)
        {
            error = exception.what();
            return false;
        }
    }
}
