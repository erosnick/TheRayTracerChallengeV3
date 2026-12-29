#include "Lighting.h"

#include <catch_amalgamated.hpp>
#include <numbers>

using namespace raytracer;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double tolerance = 1e-4;
constexpr double diagonal = std::numbers::sqrt2 / 2.0;
}

SCENARIO("A point light has a position and intensity")
{
    const Color intensity(1, 1, 1);
    const Tuple position = point(0, 0, 0);
    const PointLight light = pointLight(position, intensity);

    CHECK(light.position() == position);
    CHECK(light.intensity() == intensity);
}

SCENARIO("The default material")
{
    const Material material;

    CHECK(material.color() == Color(1, 1, 1));
    CHECK(material.ambient() == 0.1);
    CHECK(material.diffuse() == 0.9);
    CHECK(material.specular() == 0.9);
    CHECK(material.shininess() == 200.0);
    CHECK(!material.pbrEnabled());
    CHECK(material.metallic() == 0.0);
    CHECK(material.roughness() == 0.5);
}

SCENARIO("PBR lighting uses metallic and roughness")
{
    Material phong;
    Material pbr = phong;
    pbr.setPbrEnabled(true);
    pbr.setColor(Color(0.8, 0.1, 0.02));
    pbr.setMetallic(0.85);
    pbr.setRoughness(0.25);

    const PointLight light(point(0, 0, -10), Color(1, 1, 1));
    const Tuple position = point(0, 0, 0);
    const Tuple eye = vector(0, 0, -1);
    const Tuple normal = vector(0, 0, -1);
    const Color phongResult = lighting(phong, light, position, eye, normal);
    const Color pbrResult = lighting(pbr, light, position, eye, normal);

    CHECK(!(pbrResult == phongResult));
    CHECK(pbrResult.red() >= 0.0);
    CHECK(pbrResult.green() >= 0.0);
    CHECK(pbrResult.blue() >= 0.0);
}

SCENARIO("Reflectivity for the default material")
{
    CHECK(Material().reflective() == 0.0);
}

SCENARIO("Transparency and Refractive Index for the default material")
{
    const Material material;

    CHECK(material.transparency() == 0.0);
    CHECK(material.refractiveIndex() == 1.0);
}

SCENARIO("Lighting with the eye between the light and the surface")
{
    const Material material;
    const PointLight light(point(0, 0, -10), Color(1, 1, 1));

    CHECK(lighting(material, light, point(0, 0, 0), vector(0, 0, -1),
                   vector(0, 0, -1)) == Color(1.9, 1.9, 1.9));
}

SCENARIO("Lighting with the eye between light and surface, eye offset 45°")
{
    const Material material;
    const PointLight light(point(0, 0, -10), Color(1, 1, 1));

    CHECK(lighting(material, light, point(0, 0, 0), vector(0, diagonal, -diagonal),
                   vector(0, 0, -1)) == Color(1, 1, 1));
}

SCENARIO("Lighting with eye opposite surface, light offset 45°")
{
    const Material material;
    const PointLight light(point(0, 10, -10), Color(1, 1, 1));
    const Color result = lighting(material, light, point(0, 0, 0), vector(0, 0, -1),
                                   vector(0, 0, -1));

    CHECK_THAT(result.red(), WithinAbs(0.7364, tolerance));
    CHECK_THAT(result.green(), WithinAbs(0.7364, tolerance));
    CHECK_THAT(result.blue(), WithinAbs(0.7364, tolerance));
}

SCENARIO("Lighting with eye in the path of the reflection vector")
{
    const Material material;
    const PointLight light(point(0, 10, -10), Color(1, 1, 1));
    const Color result = lighting(material, light, point(0, 0, 0),
                                  vector(0, -diagonal, -diagonal), vector(0, 0, -1));

    CHECK_THAT(result.red(), WithinAbs(1.6364, tolerance));
    CHECK_THAT(result.green(), WithinAbs(1.6364, tolerance));
    CHECK_THAT(result.blue(), WithinAbs(1.6364, tolerance));
}

SCENARIO("Lighting with the light behind the surface")
{
    const Material material;
    const PointLight light(point(0, 0, 10), Color(1, 1, 1));

    CHECK(lighting(material, light, point(0, 0, 0), vector(0, 0, -1),
                   vector(0, 0, -1)) == Color(0.1, 0.1, 0.1));
}

SCENARIO("Lighting with the surface in shadow")
{
    const Material material;
    const PointLight light(point(0, 0, -10), Color(1, 1, 1));

    CHECK(lighting(material, light, point(0, 0, 0), vector(0, 0, -1),
                   vector(0, 0, -1), true) == Color(0.1, 0.1, 0.1));
}

SCENARIO("Lighting with a pattern applied")
{
    Material material;
    const StripePattern pattern(Color(1, 1, 1), Color(0, 0, 0));
    material.setPattern(pattern);
    material.setAmbient(1.0);
    material.setDiffuse(0.0);
    material.setSpecular(0.0);

    const PointLight light(point(0, 0, -10), Color(1, 1, 1));
    const Tuple eye = vector(0, 0, -1);
    const Tuple normal = vector(0, 0, -1);

    CHECK(lighting(material, light, point(0.9, 0, 0), eye, normal) == Color(1, 1, 1));
    CHECK(lighting(material, light, point(1.1, 0, 0), eye, normal) == Color(0, 0, 0));
}
