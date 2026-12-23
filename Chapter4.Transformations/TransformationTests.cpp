#include "Transformations.h"

#include <catch_amalgamated.hpp>
#include <numbers>

using namespace raytracer;

namespace
{
constexpr double quarterTurn = std::numbers::pi / 2.0;
constexpr double eighthTurn = quarterTurn / 2.0;
constexpr double diagonal = std::numbers::sqrt2 / 2.0;

constexpr auto shift = translation(5, -3, 2);
constexpr auto stretch = scaling(2, 3, 4);
constexpr auto shearInput = point(2, 3, 4);

constexpr auto chainInput = point(1, 0, 1);
constexpr auto chainScale = scaling(5, 5, 5);
constexpr auto chainShift = translation(10, 5, 7);
constexpr auto chainResult = point(15, 0, 7);

constexpr auto origin = point(0, 0, 0);
constexpr auto upY = vector(0, 1, 0);
}

SCENARIO("Multiplying by a translation matrix")
{
    CHECK(shift * point(-3, 4, 5) == point(2, 1, 7));
}

SCENARIO("Multiplying by the inverse of a translation matrix")
{
    CHECK(shift.inverse() * point(-3, 4, 5) == point(-8, 7, 3));
}

SCENARIO("Translation does not affect vectors")
{
    const Tuple v = vector(-3, 4, 5);

    CHECK(shift * v == v);
}

SCENARIO("A scaling matrix applied to a point")
{
    CHECK(stretch * point(-4, 6, 8) == point(-8, 18, 32));
}

SCENARIO("A scaling matrix applied to a vector")
{
    CHECK(stretch * vector(-4, 6, 8) == vector(-8, 18, 32));
}

SCENARIO("Multiplying by the inverse of a scaling matrix")
{
    CHECK(stretch.inverse() * vector(-4, 6, 8) == vector(-2, 2, 2));
}

SCENARIO("Reflection is scaling by a negative value")
{
    CHECK(scaling(-1, 1, 1) * point(2, 3, 4) == point(-2, 3, 4));
}

SCENARIO("Rotating a point around the x axis")
{
    const Tuple p = point(0, 1, 0);

    CHECK(rotationX(eighthTurn) * p == point(0, diagonal, diagonal));
    CHECK(rotationX(quarterTurn) * p == point(0, 0, 1));
}

SCENARIO("The inverse of an x-rotation rotates in the opposite direction")
{
    const auto inverse = rotationX(eighthTurn).inverse();

    CHECK(inverse * point(0, 1, 0) == point(0, diagonal, -diagonal));
}

SCENARIO("Rotating a point around the y axis")
{
    const Tuple p = point(0, 0, 1);

    CHECK(rotationY(eighthTurn) * p == point(diagonal, 0, diagonal));
    CHECK(rotationY(quarterTurn) * p == point(1, 0, 0));
}

SCENARIO("Rotating a point around the z axis")
{
    const Tuple p = point(0, 1, 0);

    CHECK(rotationZ(eighthTurn) * p == point(-diagonal, diagonal, 0));
    CHECK(rotationZ(quarterTurn) * p == point(-1, 0, 0));
}

SCENARIO("A shearing transformation moves x in proportion to y")
{
    CHECK(shearing(1, 0, 0, 0, 0, 0) * shearInput == point(5, 3, 4));
}

SCENARIO("A shearing transformation moves x in proportion to z")
{
    CHECK(shearing(0, 1, 0, 0, 0, 0) * shearInput == point(6, 3, 4));
}

SCENARIO("A shearing transformation moves y in proportion to x")
{
    CHECK(shearing(0, 0, 1, 0, 0, 0) * shearInput == point(2, 5, 4));
}

SCENARIO("A shearing transformation moves y in proportion to z")
{
    CHECK(shearing(0, 0, 0, 1, 0, 0) * shearInput == point(2, 7, 4));
}

SCENARIO("A shearing transformation moves z in proportion to x")
{
    CHECK(shearing(0, 0, 0, 0, 1, 0) * shearInput == point(2, 3, 6));
}

SCENARIO("A shearing transformation moves z in proportion to y")
{
    CHECK(shearing(0, 0, 0, 0, 0, 1) * shearInput == point(2, 3, 7));
}

SCENARIO("Individual transformations are applied in sequence")
{
    const Tuple rotated = rotationX(quarterTurn) * chainInput;
    CHECK(rotated == point(1, -1, 0));

    const Tuple scaled = chainScale * rotated;
    CHECK(scaled == point(5, -5, 0));

    CHECK(chainShift * scaled == chainResult);
}

SCENARIO("Chained transformations must be applied in reverse order")
{
    const auto transform = chainShift * chainScale * rotationX(quarterTurn);

    CHECK(transform * chainInput == chainResult);
}

SCENARIO("The transformation matrix for the default orientation")
{
    CHECK(viewTransform(origin, point(0, 0, -1), upY) == Matrix<4>::identity());
}

SCENARIO("A view transformation matrix looking in positive z direction")
{
    CHECK(viewTransform(origin, point(0, 0, 1), upY) == scaling(-1, 1, -1));
}

SCENARIO("The view transformation moves the world")
{
    CHECK(viewTransform(point(0, 0, 8), origin, upY) == translation(0, 0, -8));
}

SCENARIO("An arbitrary view transformation")
{
    const Tuple from = point(1, 3, 2);
    const Tuple to = point(4, -2, 8);
    const Tuple up = vector(1, 1, 0);
    const Matrix<4> expected({
        {-0.50709, 0.50709, 0.67612, -2.36643},
        {0.76772, 0.60609, 0.12122, -2.82843},
        {-0.35857, 0.59761, -0.71714, 0.00000},
        {0.00000, 0.00000, 0.00000, 1.00000}
    });

    CHECK(viewTransform(from, to, up) == expected);
}
