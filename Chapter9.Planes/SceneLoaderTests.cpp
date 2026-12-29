#include "SceneLoader.h"

#include <catch_amalgamated.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace raytracer;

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

SCENARIO("glTF loads indexed and unindexed primitives with independent materials")
{
    const auto folder = std::filesystem::path(__FILE__).parent_path().parent_path();
    const auto scene = loadScene(folder / "SceneEditor/gltf_scene.yaml");
    const auto& objects = scene.world.objects();
    REQUIRE(objects.size() == 12);
    CHECK(objects.front()->material().color() == Color(0.2, 0.55, 0.9));
    CHECK(objects.back()->material().color() == Color(0.95, 0.4, 0.08));
    const auto hits = scene.world.intersect(Ray(point(0.2, 3, 0), vector(0, -1, 0)));
    REQUIRE(hits.size() == 2);
    CHECK(hits.front().t() == 2);
}
