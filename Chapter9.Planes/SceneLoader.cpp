#include "SceneLoader.h"

#include "../Chapter4.Transformations/Transformations.h"
#include "../Chapter10.Patterns/Patterns.h"

#include <algorithm>
#define _CRT_SECURE_NO_WARNINGS
#pragma warning(disable: 4996)
#define FAST_OBJ_IMPLEMENTATION
#include "../ThirdParty/fast_obj/fast_obj.h"

#include <cmath>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace raytracer
{
namespace
{
struct PatternData
{
    std::string type;
    Color a = Color(0, 0, 0);
    Color b = Color(0, 0, 0);
    Matrix<4> transform = Matrix<4>::identity();
    Perlin perlin;
    bool hasA = false;
    bool hasB = false;
};

struct ObjectData
{
    std::string type = "sphere";
    std::string model;
    Color color = Color(1, 1, 1);
    double ambient = 0.1;
    double diffuse = 0.9;
    double specular = 0.9;
    double shininess = 200.0;
    double reflective = 0.0;
    double transparency = 0.0;
    double refractiveIndex = 1.0;
    bool pbrEnabled = false;
    double metallic = 0.0;
    double roughness = 0.5;
    double planeWidth = 0.0;
    double planeDepth = 0.0;
    bool hasSize = false;
    Matrix<4> transform = Matrix<4>::identity();
    PatternData pattern;
    bool hasPattern = false;
};

std::string trim(const std::string& value)
{
    const std::size_t first = value.find_first_not_of(" 	");
    if (first == std::string::npos)
    {
        return {};
    }

    const std::size_t last = value.find_last_not_of(" 	");
    return value.substr(first, last - first + 1);
}

std::vector<double> numbers(const std::string& value)
{
    const std::size_t open = value.find('[');
    const std::size_t close = value.find(']', open);
    if (open == std::string::npos || close == std::string::npos)
    {
        throw std::runtime_error("Expected a YAML number list");
    }

    std::vector<double> result;
    std::stringstream stream(value.substr(open + 1, close - open - 1));
    std::string token;

    while (std::getline(stream, token, ','))
    {
        result.push_back(std::stod(trim(token)));
    }

    return result;
}

Tuple tuple3(const std::string& value, bool isPoint)
{
    const std::vector<double> values = numbers(value);
    if (values.size() != 3)
    {
        throw std::runtime_error("Expected three coordinates");
    }

    return isPoint ? point(values[0], values[1], values[2])
                   : vector(values[0], values[1], values[2]);
}

Color color(const std::string& value)
{
    const std::vector<double> values = numbers(value);
    if (values.size() != 3)
    {
        throw std::runtime_error("Expected three color channels");
    }

    return {values[0], values[1], values[2]};
}

std::pair<double, double> size(const std::string& value)
{
    const std::vector<double> values = numbers(value);
    if (values.size() != 2)
    {
        throw std::runtime_error("Expected two plane dimensions");
    }

    return {values[0], values[1]};
}

double scalar(const std::string& value)
{
    const std::size_t colon = value.find(':');
    return std::stod(trim(value.substr(colon + 1)));
}

Matrix<4> transformStep(const std::string& key, const std::string& value)
{
    if (key == "rotate_x" || key == "rotate_y" || key == "rotate_z")
    {
        const double radians = std::stod(value);

        if (key == "rotate_x")
        {
            return rotationX(radians);
        }
        if (key == "rotate_y")
        {
            return rotationY(radians);
        }

        return rotationZ(radians);
    }

    const std::vector<double> values = numbers(value);
    if (values.size() != 3)
    {
        throw std::runtime_error("Expected three transform values");
    }

    if (key == "translate")
    {
        return translation(values[0], values[1], values[2]);
    }
    if (key == "scale")
    {
        return scaling(values[0], values[1], values[2]);
    }
    throw std::runtime_error("Unknown transform operation: " + key);
}

void applyObject(ObjectData& object, const std::string& key, const std::string& value)
{
    if (key == "model")
    {
        object.model = value;
    }
    else if (key == "color")
    {
        object.color = color(value);
    }
    else if (key == "ambient")
    {
        object.ambient = scalar("x:" + value);
    }
    else if (key == "diffuse")
    {
        object.diffuse = scalar("x:" + value);
    }
    else if (key == "specular")
    {
        object.specular = scalar("x:" + value);
    }
    else if (key == "shininess")
    {
        object.shininess = scalar("x:" + value);
    }
    else if (key == "reflective")
    {
        object.reflective = scalar("x:" + value);
    }
    else if (key == "transparency")
    {
        object.transparency = scalar("x:" + value);
    }
    else if (key == "refractiveIndex")
    {
        object.refractiveIndex = scalar("x:" + value);
    }
    else if (key == "pbrEnabled")
    {
        if (value != "true" && value != "false")
        {
            throw std::runtime_error("Expected a PBR boolean");
        }
        object.pbrEnabled = value == "true";
    }
    else if (key == "metallic")
    {
        object.metallic = scalar("x:" + value);
    }
    else if (key == "roughness")
    {
        object.roughness = scalar("x:" + value);
    }
    else if (key == "size")
    {
        const auto dimensions = size(value);
        object.planeWidth = dimensions.first;
        object.planeDepth = dimensions.second;
        object.hasSize = true;
    }
    else if (key == "translate" || key == "scale"
        || key == "rotate_x" || key == "rotate_y" || key == "rotate_z")
    {
        object.transform = object.transform * transformStep(key, value);
    }
}

void applyPattern(PatternData& pattern, const std::string& key, const std::string& value)
{
    if (key == "type")
    {
        pattern.type = value;
    }
    else if (key == perlinKey)
    {
        if (value != "true" && value != "false")
        {
            throw std::runtime_error("Expected a Perlin boolean");
        }
        pattern.perlin.enabled() = value == "true";
    }
    else if (key == strengthKey || key == frequencyKey)
    {
        std::size_t end = 0;
        const float number = std::stof(value, &end);
        float& parameter = key == strengthKey ? pattern.perlin.strength() : pattern.perlin.frequency();
        parameter = number;
        if (end != value.size() || !pattern.perlin.valid())
        {
            throw std::runtime_error("Invalid Perlin parameter: " + key);
        }
    }
    else if (key == "a")
    {
        pattern.a = color(value);
        pattern.hasA = true;
    }
    else if (key == "b")
    {
        pattern.b = color(value);
        pattern.hasB = true;
    }
    else
    {
        throw std::runtime_error("Unknown pattern property: " + key);
    }
}

std::shared_ptr<const Pattern> makePattern(const PatternData& data)
{
    if (data.type.empty() || !data.hasA || !data.hasB)
    {
        throw std::runtime_error("Pattern requires a type and two colors");
    }

    std::shared_ptr<Pattern> pattern;
    if (data.type == "stripe")
    {
        pattern = std::make_shared<StripePattern>(data.a, data.b);
    }
    else if (data.type == "gradient")
    {
        pattern = std::make_shared<GradientPattern>(data.a, data.b);
    }
    else if (data.type == "ring")
    {
        pattern = std::make_shared<RingPattern>(data.a, data.b);
    }
    else if (data.type == "checkers")
    {
        pattern = std::make_shared<CheckersPattern>(data.a, data.b);
    }
    else
    {
        throw std::runtime_error("Unknown pattern type: " + data.type);
    }

    pattern->perlin() = data.perlin;
    pattern->setTransform(data.transform);
    return pattern;
}
}

LoadedScene loadScene(const std::filesystem::path& path)
{
    std::ifstream input(path);
    if (!input)
    {
        throw std::runtime_error("Unable to open scene file: " + path.string());
    }

    bool editorCamera = false;
    std::size_t horizontalSize = 0;
    std::size_t verticalSize = 0;
    double fieldOfView = 0;
    Tuple from = point(0, 0, 0);
    Tuple to = point(0, 0, 0);
    Tuple up = vector(0, 1, 0);
    Tuple lightPosition = point(0, 0, 0);
    Color lightIntensity(1, 1, 1);
    std::vector<ObjectData> objects;
    ObjectData* currentObject = nullptr;
    bool inTransform = false;
    bool inPattern = false;
    bool inPatternTransform = false;
    std::string line;

    while (std::getline(input, line))
    {
        const std::size_t indentation = line.find_first_not_of(" \t");
        line = trim(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        if (line == "camera:")
        {
            currentObject = nullptr;
            inTransform = false;
            inPattern = false;
            continue;
        }
        if (line == "light:")
        {
            currentObject = nullptr;
            inTransform = false;
            inPattern = false;
            continue;
        }
        if (line == "objects:")
        {
            currentObject = nullptr;
            inTransform = false;
            inPattern = false;
            continue;
        }
        if (line.rfind("- type:", 0) == 0)
        {
            objects.emplace_back();
            currentObject = &objects.back();
            currentObject->type = trim(line.substr(7));
            inTransform = false;
            inPattern = false;
            continue;
        }
        if (currentObject && line == "pattern:" && indentation == 4)
        {
            currentObject->hasPattern = true;
            inPattern = true;
            inPatternTransform = false;
            inTransform = false;
            continue;
        }

        if (currentObject && inPattern && indentation <= 4)
        {
            inPattern = false;
            inPatternTransform = false;
        }

        if (currentObject && inPattern)
        {
            if (line == "transform:" && indentation == 6)
            {
                inPatternTransform = true;
                continue;
            }

            const std::size_t colon = line.find(':');
            if (colon == std::string::npos)
            {
                continue;
            }

            const std::string key = trim(line.substr(0, colon));
            const std::string value = trim(line.substr(colon + 1));
            const std::string operation = key.rfind("- ", 0) == 0 ? trim(key.substr(2)) : key;

            if (inPatternTransform && indentation >= 8)
            {
                currentObject->pattern.transform = currentObject->pattern.transform
                    * transformStep(operation, value);
                continue;
            }

            inPatternTransform = false;
            applyPattern(currentObject->pattern, key, value);
            continue;
        }

        if (currentObject && line == "transform:" && indentation == 4)
        {
            inTransform = true;
            continue;
        }

        const std::size_t colon = line.find(':');
        if (colon == std::string::npos)
        {
            continue;
        }

        const std::string key = trim(line.substr(0, colon));
        const std::string value = trim(line.substr(colon + 1));
        const std::string operation = key.rfind("- ", 0) == 0 ? trim(key.substr(2)) : key;

        if (currentObject && inTransform)
        {
            if (indentation >= 6)
            {
                applyObject(*currentObject, operation, value);
                continue;
            }

            inTransform = false;
        }

        if (currentObject)
        {
            applyObject(*currentObject, operation, value);
        }
        else if (key == "version")
        {
            editorCamera = value == "1";
        }
        else if (key == "horizontal_size")
        {
            horizontalSize = static_cast<std::size_t>(std::stoul(value));
        }
        else if (key == "vertical_size")
        {
            verticalSize = static_cast<std::size_t>(std::stoul(value));
        }
        else if (key == "field_of_view")
        {
            fieldOfView = std::stod(value);
        }
        else if (key == "from")
        {
            from = tuple3(value, true);
        }
        else if (key == "to")
        {
            to = tuple3(value, true);
        }
        else if (key == "up")
        {
            up = tuple3(value, false);
        }
        else if (key == "position")
        {
            lightPosition = tuple3(value, true);
        }
        else if (key == "intensity")
        {
            lightIntensity = color(value);
        }
    }

    if (horizontalSize == 0 || verticalSize == 0 || fieldOfView <= 0)
    {
        throw std::runtime_error("Scene camera is incomplete");
    }

    LoadedScene scene;
    scene.camera = std::make_unique<Camera>(horizontalSize, verticalSize, fieldOfView);
    auto view = viewTransform(from, to, up);
    if (editorCamera)
    {
        // Match GLM's unit axes and compensate for rayForPixel's reversed X.
        const double axisLength = magnitude(vector(view(0, 0), view(0, 1), view(0, 2)));
        if (!std::isfinite(axisLength) || axisLength <= 0.0)
        {
            throw std::runtime_error("Invalid editor camera orientation");
        }

        const double scale = 1.0 / axisLength;
        view = scaling(-scale, scale, 1) * view;
    }
    scene.camera->setTransform(view);
    scene.world.setLight(pointLight(lightPosition, lightIntensity));

    for (const ObjectData& data : objects)
    {
        Material material;
        material.setColor(data.color);
        material.setAmbient(data.ambient);
        material.setDiffuse(data.diffuse);
        material.setSpecular(data.specular);
        material.setShininess(data.shininess);
        material.setReflective(data.reflective);
        material.setTransparency(data.transparency);
        material.setRefractiveIndex(data.refractiveIndex);
        material.setPbrEnabled(data.pbrEnabled);
        material.setMetallic(std::clamp(data.metallic, 0.0, 1.0));
        material.setRoughness(std::clamp(data.roughness, 0.04, 1.0));
        if (data.hasPattern)
        {
            material.setPattern(makePattern(data.pattern));
        }

        if (data.type == "plane")
        {
            const bool finite = data.hasSize && data.planeWidth > 0 && data.planeDepth > 0;
            Plane plane = finite
                ? Plane(data.planeWidth * 0.5, data.planeDepth * 0.5)
                : Plane();
            plane.setMaterial(material);
            const auto transform = finite
                ? data.transform * scaling(data.planeWidth, 1, data.planeDepth)
                : data.transform;
            plane.setTransform(transform);
            scene.world.addObject(std::move(plane));
            continue;
        }

        if (data.type == "sphere")
        {
            Sphere sphere;
            sphere.setMaterial(material);
            sphere.setTransform(data.transform);
            scene.world.addObject(std::move(sphere));
            continue;
        }

        if (data.type == "cube")
        {
            Cube cube;
            cube.setMaterial(material);
            cube.setTransform(data.transform);
            scene.world.addObject(std::move(cube));
            continue;
        }

        if (data.type == "obj" || data.type == "mesh")
        {
            const auto modelPath = path.parent_path() / data.model;
            fastObjMesh* mesh = fast_obj_read(modelPath.string().c_str());
            if (!mesh)
            {
                throw std::runtime_error("Unable to load OBJ: " + modelPath.string());
            }
            const auto materialForFace = [&](unsigned int face)
            {
                Material result = material;
                if (mesh->material_count == 0 || mesh->face_materials[face] >= mesh->material_count)
                {
                    return result;
                }
                const auto& source = mesh->materials[mesh->face_materials[face]];
                result.setColor(Color(source.Kd[0], source.Kd[1], source.Kd[2]));
                result.setAmbient((source.Ka[0] + source.Ka[1] + source.Ka[2]) / 3.0);
                result.setSpecular((source.Ks[0] + source.Ks[1] + source.Ks[2]) / 3.0);
                result.setShininess(source.Ns);
                result.setTransparency(1.0 - source.d);
                result.setRefractiveIndex(source.Ni > 0.0 ? source.Ni : 1.0);
                return result;
            };
            for (unsigned int face = 0, offset = 0; face < mesh->face_count; ++face)
            {
                const unsigned int count = mesh->face_vertices[face];
                if (count >= 3)
                {
                    const auto makePoint = [&](unsigned int index)
                    {
                        return point(mesh->positions[index * 3], mesh->positions[index * 3 + 1],
                            mesh->positions[index * 3 + 2]);
                    };
                    const auto first = mesh->indices[offset];
                    for (unsigned int corner = 1; corner + 1 < count; ++corner)
                    {
                        const auto second = mesh->indices[offset + corner];
                        const auto third = mesh->indices[offset + corner + 1];
                        Triangle triangle(makePoint(first.p), makePoint(second.p), makePoint(third.p));
                        triangle.setMaterial(materialForFace(face));
                        triangle.setTransform(data.transform);
                        scene.world.addObject(std::move(triangle));
                    }
                }
                offset += count;
            }
            fast_obj_destroy(mesh);
            continue;
        }

        throw std::runtime_error("Unknown scene object type: " + data.type);
    }

    return scene;
}
}
