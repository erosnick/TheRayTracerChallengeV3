#include "SceneLoader.h"

#include "../Chapter4.Transformations/Transformations.h"

#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace raytracer
{
namespace
{
struct ObjectData
{
    std::string type = "sphere";
    Color color = Color(1, 1, 1);
    double diffuse = 0.9;
    double specular = 0.9;
    Matrix<4> transform = Matrix<4>::identity();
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
    if (key == "color")
    {
        object.color = color(value);
    }
    else if (key == "diffuse")
    {
        object.diffuse = scalar("x:" + value);
    }
    else if (key == "specular")
    {
        object.specular = scalar("x:" + value);
    }
    else if (key == "translate" || key == "scale"
        || key == "rotate_x" || key == "rotate_y" || key == "rotate_z")
    {
        object.transform = object.transform * transformStep(key, value);
    }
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
    std::string line;

    while (std::getline(input, line))
    {
        line = trim(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        if (line == "camera:")
        {
            currentObject = nullptr;
            inTransform = false;
            continue;
        }
        if (line == "light:")
        {
            currentObject = nullptr;
            inTransform = false;
            continue;
        }
        if (line == "objects:")
        {
            currentObject = nullptr;
            inTransform = false;
            continue;
        }
        if (line.rfind("- type:", 0) == 0)
        {
            objects.emplace_back();
            currentObject = &objects.back();
            currentObject->type = trim(line.substr(7));
            inTransform = false;
            continue;
        }
        if (line == "transform:")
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
            applyObject(*currentObject, operation, value);
            continue;
        }

        inTransform = false;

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
        material.setDiffuse(data.diffuse);
        material.setSpecular(data.specular);

        if (data.type == "plane")
        {
            Plane plane;
            plane.setMaterial(material);
            plane.setTransform(data.transform);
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

        throw std::runtime_error("Unknown scene object type: " + data.type);
    }

    return scene;
}
}
