#include "../Chapter10.Patterns/Patterns.h"

#include "../Chapter4.Transformations/Transformations.h"
#include "../Chapter5.RaySphereIntersections/Shapes.h"
#include "../Chapter9.Planes/SceneLoader.h"

#include <catch_amalgamated.hpp>
#include <filesystem>
#include <fstream>
#include <chrono>

using namespace raytracer;

namespace
{
constexpr Color black(0, 0, 0);
constexpr Color white(1, 1, 1);
}

SCENARIO("The CPU renderer samples the scene HDRI background")
{
    const auto root = std::filesystem::absolute(__FILE__).parent_path().parent_path();
    const auto environment = root / "SceneEditor" / "Assets" / "Environments"
        / "meadow_2_2k.exr";
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path()
        / ("ray-ibl-" + std::to_string(ticks) + ".yaml");
    {
        std::ofstream output(path);
        REQUIRE(output.good());
        output << "camera:\n"
            << "  horizontal_size: 1\n"
            << "  vertical_size: 1\n"
            << "  field_of_view: 1\n"
            << "  from: [0, 0, 0]\n"
            << "  to: [0, 0, -1]\n"
            << "  up: [0, 1, 0]\n"
            << "environment:\n"
            << "  enabled: true\n"
            << "  background: true\n"
            << "  file: '" << environment.generic_string() << "'\n"
            << "objects:\n";
    }

    const auto scene = loadScene(path, true);
    std::filesystem::remove(path);

    CHECK(scene.world.colorAt(Ray(point(0, 0, 0), vector(0, 1, 0))) != Color(
        100.0 / 255.0, 149.0 / 255.0, 237.0 / 255.0));
}

SCENARIO("The Chapter 11 loader keeps reflective materials")
{
    const auto path = std::filesystem::temp_directory_path() / "ray-reflective-scene.yaml";
    {
        std::ofstream output(path);
        output << "camera:\n"
            << "  horizontal_size: 20\n"
            << "  vertical_size: 20\n"
            << "  field_of_view: 1\n"
            << "  from: [0, 1, 5]\n"
            << "  to: [0, 0, 0]\n"
            << "  up: [0, 1, 0]\n"
            << "light:\n"
            << "  position: [0, 5, 0]\n"
            << "  intensity: [1, 1, 1]\n"
            << "objects:\n"
            << "  - type: plane\n"
            << "    reflective: 1\n"
            << "    size: [10, 10]\n";
    }

    const auto scene = loadScene(path);
    std::filesystem::remove(path);

    REQUIRE(scene.world.objects().size() == 1);
    CHECK(scene.world.objects().front()->material().reflective() == 1.0);
}

SCENARIO("Perlin perturbs pattern coordinates deterministically")
{
    TestPattern pattern;
    const Tuple sample = point(0.5, 0.5, 0.5);
    CHECK(pattern.at(sample) == Color(0.5, 0.5, 0.5));

    pattern.perlin().enabled() = true;
    CHECK(pattern.at(sample) == Color(0.45, 0.5, 0.475));
    CHECK(pattern.at(point(-0.5, 0.25, 0.75)) == Color(-0.51525946, 0.20776367, 0.7572279));
    CHECK(pattern.at(point(1, 2, 3)) == Color(1, 2, 3));

    pattern.perlin().strength() = 0;
    CHECK(pattern.at(sample) == Color(0.5, 0.5, 0.5));
}

SCENARIO("Perlin samples after both transforms and preserves the plane layer")
{
    Plane plane;
    plane.setTransform(scaling(2, 2, 2));
    TestPattern pattern;
    pattern.setTransform(scaling(2, 2, 2));
    pattern.perlin().enabled() = true;
    pattern.perlin().strength() = 0.5f;
    pattern.perlin().frequency() = 2;

    CHECK(pattern.atShape(plane, point(1, 0, 1)) == Color(0.125, 0, 0.3125));
}

SCENARIO("Creating a stripe pattern")
{
    const StripePattern pattern = stripePattern(white, black);

    CHECK(pattern.a() == white);
    CHECK(pattern.b() == black);
}

SCENARIO("A material can use a two-color pattern")
{
    Material material;
    material.setPattern(std::make_shared<StripePattern>(white, black));

    CHECK(material.colorAt(point(0.9, 0, 0)) == white);
    CHECK(material.colorAt(point(1.1, 0, 0)) == black);
}

SCENARIO("A stripe pattern is constant in y")
{
    const StripePattern pattern = stripePattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0, 1, 0)) == white);
    CHECK(pattern.at(point(0, 2, 0)) == white);
}

SCENARIO("A stripe pattern is constant in z")
{
    const StripePattern pattern = stripePattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0, 0, 1)) == white);
    CHECK(pattern.at(point(0, 0, 2)) == white);
}

SCENARIO("A stripe pattern alternates in x")
{
    const StripePattern pattern = stripePattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0.9, 0, 0)) == white);
    CHECK(pattern.at(point(1, 0, 0)) == black);
    CHECK(pattern.at(point(-0.1, 0, 0)) == black);
    CHECK(pattern.at(point(-1, 0, 0)) == black);
    CHECK(pattern.at(point(-1.1, 0, 0)) == white);
}

SCENARIO("Stripes with an object transformation")
{
    Sphere object;
    object.setTransform(scaling(2, 2, 2));
    const StripePattern pattern = stripePattern(white, black);

    CHECK(pattern.atShape(object, point(1.5, 0, 0)) == white);
}

SCENARIO("Stripes with a pattern transformation")
{
    const Sphere object;
    StripePattern pattern = stripePattern(white, black);
    pattern.setTransform(scaling(2, 2, 2));

    CHECK(pattern.atShape(object, point(1.5, 0, 0)) == white);
}

SCENARIO("Stripes with both an object and a pattern transformation")
{
    Sphere object;
    object.setTransform(scaling(2, 2, 2));
    StripePattern pattern = stripePattern(white, black);
    pattern.setTransform(translation(0.5, 0, 0));

    CHECK(pattern.atShape(object, point(2.5, 0, 0)) == white);
}

SCENARIO("The default pattern transformation")
{
    const TestPattern pattern = testPattern();

    CHECK(pattern.transform() == Matrix<4>::identity());
}

SCENARIO("Assigning a transformation")
{
    TestPattern pattern = testPattern();
    const Matrix<4> transform = translation(1, 2, 3);

    pattern.setTransform(transform);

    CHECK(pattern.transform() == transform);
}

SCENARIO("Materials keep independent pattern transformations")
{
    auto shared = std::make_shared<StripePattern>(white, black);
    shared->setTransform(scaling(2, 2, 2));

    Material first;
    first.setPattern(shared);
    Material second;
    second.setPattern(shared);
    Material copied = second;
    Material assigned;
    assigned = second;

    shared->setTransform(scaling(4, 4, 4));
    auto other = std::make_shared<StripePattern>(white, black);
    other->setTransform(scaling(4, 4, 4));
    first.setPattern(other);

    const Sphere shape;
    const Tuple sample = point(3, 0, 0);
    CHECK(first.colorAt(shape, sample) == white);
    CHECK(second.colorAt(shape, sample) == black);
    CHECK(copied.colorAt(shape, sample) == black);
    CHECK(assigned.colorAt(shape, sample) == black);
}

SCENARIO("A pattern with an object transformation")
{
    Sphere shape;
    shape.setTransform(scaling(2, 2, 2));
    const TestPattern pattern = testPattern();

    CHECK(pattern.atShape(shape, point(2, 3, 4)) == Color(1, 1.5, 2));
}

SCENARIO("A pattern with a pattern transformation")
{
    const Sphere shape;
    TestPattern pattern = testPattern();
    pattern.setTransform(scaling(2, 2, 2));

    CHECK(pattern.atShape(shape, point(2, 3, 4)) == Color(1, 1.5, 2));
}

SCENARIO("A pattern with both an object and a pattern transformation")
{
    Sphere shape;
    shape.setTransform(scaling(2, 2, 2));
    TestPattern pattern = testPattern();
    pattern.setTransform(translation(0.5, 1, 1.5));

    CHECK(pattern.atShape(shape, point(2.5, 3, 3.5)) == Color(0.75, 0.5, 0.25));
}

SCENARIO("A gradient linearly interpolates between colors")
{
    const GradientPattern pattern = gradientPattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0.25, 0, 0)) == Color(0.75, 0.75, 0.75));
    CHECK(pattern.at(point(0.5, 0, 0)) == Color(0.5, 0.5, 0.5));
    CHECK(pattern.at(point(0.75, 0, 0)) == Color(0.25, 0.25, 0.25));
    CHECK(pattern.at(point(-0.25, 0, 0)) == Color(0.25, 0.25, 0.25));
    CHECK(pattern.at(point(1, 0, 0)) == white);
    CHECK(pattern.at(point(1.25, 0, 0)) == Color(0.75, 0.75, 0.75));
}

SCENARIO("A transformed gradient repeats at its pattern scale")
{
    const Sphere shape;
    GradientPattern pattern = gradientPattern(white, black);
    pattern.setTransform(scaling(2, 1, 1));

    CHECK(pattern.atShape(shape, point(1, 0, 0)) == Color(0.5, 0.5, 0.5));
    CHECK(pattern.atShape(shape, point(2, 0, 0)) == white);
    CHECK(pattern.atShape(shape, point(3, 0, 0)) == Color(0.5, 0.5, 0.5));

    pattern.setTransform(scaling(0.5, 1, 1));

    CHECK(pattern.atShape(shape, point(0.25, 0, 0)) == Color(0.5, 0.5, 0.5));
    CHECK(pattern.atShape(shape, point(0.5, 0, 0)) == white);
    CHECK(pattern.atShape(shape, point(-0.125, 0, 0)) == Color(0.25, 0.25, 0.25));
}

SCENARIO("A ring should extend in both x and z")
{
    const RingPattern pattern = ringPattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(1, 0, 0)) == black);
    CHECK(pattern.at(point(0, 0, 1)) == black);
    CHECK(pattern.at(point(0.708, 0, 0.708)) == black);
}

SCENARIO("Checkers should repeat in x")
{
    const CheckersPattern pattern = checkersPattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0.99, 0, 0)) == white);
    CHECK(pattern.at(point(1.01, 0, 0)) == black);
}

SCENARIO("Checkers should repeat in y")
{
    const CheckersPattern pattern = checkersPattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0, 0.99, 0)) == white);
    CHECK(pattern.at(point(0, 1.01, 0)) == black);
}

SCENARIO("Checkers should repeat in z")
{
    const CheckersPattern pattern = checkersPattern(white, black);

    CHECK(pattern.at(point(0, 0, 0)) == white);
    CHECK(pattern.at(point(0, 0, 0.99)) == white);
    CHECK(pattern.at(point(0, 0, 1.01)) == black);
}
