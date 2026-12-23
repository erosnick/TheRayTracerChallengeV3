#include "Camera.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <catch_amalgamated.hpp>
#include <numbers>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double tolerance = 1e-4;
constexpr double halfDiagonal = std::numbers::sqrt2 / 2.0;
}

SCENARIO("Constructing a camera")
{
    const Camera camera(160, 120, std::numbers::pi / 2.0);

    CHECK(camera.horizontalSize() == 160);
    CHECK(camera.verticalSize() == 120);
    CHECK(camera.fieldOfView() == std::numbers::pi / 2.0);
    CHECK(camera.transform() == Matrix<4>::identity());
}

SCENARIO("The pixel size for a horizontal canvas")
{
    const Camera camera(200, 125, std::numbers::pi / 2.0);

    CHECK_THAT(camera.pixelSize(), WithinAbs(0.01, tolerance));
}

SCENARIO("The pixel size for a vertical canvas")
{
    const Camera camera(125, 200, std::numbers::pi / 2.0);

    CHECK_THAT(camera.pixelSize(), WithinAbs(0.01, tolerance));
}

SCENARIO("Constructing a ray through the center of the canvas")
{
    const Camera camera(201, 101, std::numbers::pi / 2.0);
    const Ray ray = camera.rayForPixel(100, 50);

    CHECK(ray.origin() == point(0, 0, 0));
    CHECK(ray.direction() == vector(0, 0, -1));
}

SCENARIO("Constructing a ray through a corner of the canvas")
{
    const Camera camera(201, 101, std::numbers::pi / 2.0);
    const Ray ray = camera.rayForPixel(0, 0);

    CHECK(ray.origin() == point(0, 0, 0));
    CHECK(ray.direction() == vector(0.66519, 0.33259, -0.66851));
}

SCENARIO("Constructing a ray when the camera is transformed")
{
    Camera camera(201, 101, std::numbers::pi / 2.0);
    camera.setTransform(rotationY(std::numbers::pi / 4.0) * translation(0, -2, 5));
    const Ray ray = camera.rayForPixel(100, 50);

    CHECK(ray.origin() == point(0, 2, -5));
    CHECK(ray.direction() == vector(halfDiagonal, 0, -halfDiagonal));
}

SCENARIO("Rendering a world with a camera")
{
    const World world = defaultWorld();
    Camera camera(11, 11, std::numbers::pi / 2.0);
    camera.setTransform(viewTransform(point(0, 0, -5), point(0, 0, 0), vector(0, 1, 0)));
    const Color center = camera.render(world).pixelAt(5, 5);

    CHECK_THAT(center.red(), WithinAbs(0.38066, tolerance));
    CHECK_THAT(center.green(), WithinAbs(0.47583, tolerance));
    CHECK_THAT(center.blue(), WithinAbs(0.2855, tolerance));
}
