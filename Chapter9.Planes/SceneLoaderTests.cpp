#include "SceneLoader.h"

#include <catch_amalgamated.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace raytracer;

SCENARIO("A loaded plane applies size only once")
{
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path()
        / ("ray-plane-size-" + std::to_string(ticks) + ".yaml");
    {
        std::ofstream output(path);
        REQUIRE(output.good());
        output << R"(camera:
  horizontal_size: 1
  vertical_size: 1
  field_of_view: 1
  from: [0, 1, 5]
  to: [0, 0, 0]
  up: [0, 1, 0]
objects:
  - type: plane
    size: [4, 6]
  - type: plane
    size: [4, 6]
    transform:
      - translate: [5, -1, 2]
      - scale: [2, 1, 3]
  - type: plane
)";
    }
    const auto scene = loadScene(path);
    std::filesystem::remove(path);
    const auto& objects = scene.world.objects();
    REQUIRE(objects.size() == 3);
    constexpr double edgeOffset = 0.01;
    const auto hits = [&](std::size_t index, double x, double z)
    {
        return objects[index]->intersect(Ray(point(x, 1, z), vector(0, -1, 0))).size();
    };

    // 边缘以内接受，边缘以外拒绝，尺寸再与对象缩放组合。
    CHECK(hits(0, 2 - edgeOffset, 0) == 1);
    CHECK(hits(0, 2 + edgeOffset, 0) == 0);
    CHECK(hits(0, 0, -3 + edgeOffset) == 1);
    CHECK(hits(0, 0, -3 - edgeOffset) == 0);
    CHECK(hits(1, 9 - edgeOffset, 2) == 1);
    CHECK(hits(1, 9 + edgeOffset, 2) == 0);
    CHECK(hits(1, 5, -7 + edgeOffset) == 1);
    CHECK(hits(1, 5, -7 - edgeOffset) == 0);
    CHECK(hits(2, 100, 100) == 1);
}

SCENARIO("A scene loads a transformed two-color pattern")
{
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path path = std::filesystem::temp_directory_path()
        / ("ray-pattern-" + std::to_string(ticks) + ".yaml");

    {
        std::ofstream output(path);
        REQUIRE(output.good());
        output << R"(camera:
  horizontal_size: 1
  vertical_size: 1
  field_of_view: 1
  from: [0, 0, -5]
  to: [0, 0, 0]
  up: [0, 1, 0]
light:
  position: [0, 0, -10]
  intensity: [1, 1, 1]
objects:
  - type: sphere
    pattern:
      type: stripe
      a: [1, 1, 1]
      b: [0, 0, 0]
      transform:
        - scale: [2, 2, 2]
    transform:
      - scale: [2, 2, 2]
  - type: sphere
    pattern:
      type: gradient
      a: [1, 1, 1]
      b: [0, 0, 0]
  - type: sphere
    pattern:
      type: ring
      a: [1, 1, 1]
      b: [0, 0, 0]
  - type: sphere
    pattern:
      type: checkers
      a: [1, 1, 1]
      b: [0, 0, 0]
  - type: sphere
    pattern:
      type: gradient
      a: [0, 0, 0]
      b: [1, 1, 1]
      perlin: true
      perlin_strength: 0.5
      perlin_frequency: 2
)";
    }

    const LoadedScene scene = loadScene(path);
    std::filesystem::remove(path);

    REQUIRE(scene.world.objects().size() == 5);
    const auto& objects = scene.world.objects();
    CHECK(objects[0]->material().colorAt(*objects[0], point(2.5, 0, 0)) == Color(1, 1, 1));
    CHECK(objects[1]->material().colorAt(*objects[1], point(0.5, 0, 0)) == Color(0.5, 0.5, 0.5));
    CHECK(objects[2]->material().colorAt(*objects[2], point(1, 0, 0)) == Color(0, 0, 0));
    CHECK(objects[4]->material().colorAt(*objects[4], point(0.25, 0.25, 0.25)) == Color(0.125, 0.125, 0.125));
    CHECK(objects[3]->material().colorAt(*objects[3], point(1, 0, 0)) == Color(0, 0, 0));
}

SCENARIO("A scene loads PBR materials on an OBJ triangle and a cube")
{
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto folder = std::filesystem::temp_directory_path()
        / ("ray-obj-" + std::to_string(ticks));
    std::filesystem::create_directories(folder);
    const auto objPath = folder / "triangle.obj";
    const auto scenePath = folder / "scene.yaml";
    {
        std::ofstream obj(objPath);
        REQUIRE(obj.good());
        obj << "v -1 -1 0\nv 1 -1 0\nv 0 1 0\nf 1 2 3\n";
        std::ofstream scene(scenePath);
        REQUIRE(scene.good());
        scene << "camera:\n  horizontal_size: 1\n  vertical_size: 1\n"
            << "  field_of_view: 1\n  from: [0, 0, -2]\n  to: [0, 0, 0]\n"
            << "  up: [0, 1, 0]\nlight:\n  position: [0, 0, -2]\n"
            << "  intensity: [1, 1, 1]\nobjects:\n  - type: obj\n"
            << "    model: triangle.obj\n    pbrEnabled: true\n"
            << "    metallic: 0.8\n    roughness: 0.25\n"
            << "  - type: cube\n    pbrEnabled: true\n"
            << "    metallic: 1\n    roughness: 0.3\n"
            << "    transform:\n      - translate: [3, 0, 0]\n";
    }

    const LoadedScene loaded = loadScene(scenePath);
    REQUIRE(loaded.world.objects().size() == 2);
    CHECK(loaded.world.intersect(Ray(point(0, 0, -2), vector(0, 0, 1))).size() == 1);
    CHECK(loaded.world.intersect(Ray(point(3, 0, -2), vector(0, 0, 1))).size() == 2);
    const auto& triangle = loaded.world.objects()[0]->material();
    CHECK(triangle.pbrEnabled());
    CHECK(triangle.metallic() == 0.8);
    CHECK(triangle.roughness() == 0.25);
    const auto& cube = loaded.world.objects()[1]->material();
    CHECK(cube.pbrEnabled());
    CHECK(cube.metallic() == 1.0);
    CHECK(cube.roughness() == 0.3);
    std::filesystem::remove_all(folder);
}

SCENARIO("glTF loads indexed and unindexed primitives with independent materials")
{
    const auto folder = std::filesystem::path(__FILE__).parent_path().parent_path();
    const auto scene = loadScene(folder / "SceneEditor/gltf_scene.yaml");
    const auto& objects = scene.world.objects();
    REQUIRE(objects.size() == 12);
    CHECK(objects.front()->material().color() == Color(0.2, 0.55, 0.9));
    CHECK(objects.back()->material().color() == Color(0.95, 0.4, 0.08));
    CHECK(objects.front()->material().pbrEnabled());
    CHECK(std::abs(objects.front()->material().metallic() - 0.1) < 1e-6);
    CHECK(std::abs(objects.front()->material().roughness() - 0.35) < 1e-6);
    const auto hits = scene.world.intersect(Ray(point(0.2, 3, 0), vector(0, -1, 0)));
    REQUIRE(hits.size() == 2);
    CHECK(hits.front().t() == 2);
}

SCENARIO("glTF part selection preserves YAML material overrides")
{
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path()
        / ("ray-gltf-" + std::to_string(ticks) + ".yaml");
    const auto model = std::filesystem::path(__FILE__).parent_path().parent_path()
        / "SceneEditor/models/cube.gltf";
    {
        std::ofstream output(path);
        REQUIRE(output.good());
        output << "camera:\n  horizontal_size: 1\n  vertical_size: 1\n"
            << "  field_of_view: 1\n  from: [0, 3, 0]\n  to: [0, 0, 0]\n"
            << "  up: [0, 0, 1]\nobjects:\n  - type: gltf\n"
            << "    model: \"" << model.generic_string() << "\"\n"
            << "    part: 1\n    color: [0.3, 0.6, 0.2]\n"
            << "    pbrEnabled: false\n    metallic: 0.7\n    roughness: 0.25\n";
    }

    const auto scene = loadScene(path);
    REQUIRE(scene.world.objects().size() == 2);
    for (const auto& object : scene.world.objects())
    {
        CHECK(object->material().color() == Color(0.3, 0.6, 0.2));
        CHECK_FALSE(object->material().pbrEnabled());
        CHECK(object->material().metallic() == 0.7);
        CHECK(object->material().roughness() == 0.25);
    }
    std::filesystem::remove(path);
}
