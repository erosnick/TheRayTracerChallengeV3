#include "Canvas.h"

#include <catch_amalgamated.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

using raytracer::Canvas;
using raytracer::Color;

SCENARIO("Creating a canvas")
{
    const Canvas canvas(10, 20);
    const Color black(0, 0, 0);

    REQUIRE(canvas.width() == 10);
    REQUIRE(canvas.height() == 20);

    for (std::size_t y = 0; y < canvas.height(); ++y)
    {
        for (std::size_t x = 0; x < canvas.width(); ++x)
        {
            CAPTURE(x, y);
            CHECK(canvas.pixelAt(x, y) == black);
        }
    }
}

SCENARIO("Writing pixels to a canvas")
{
    Canvas canvas(10, 20);
    const Color red(1, 0, 0);

    canvas.writePixel(2, 3, red);

    CHECK(canvas.pixelAt(2, 3) == red);
}

SCENARIO("Constructing the PPM header")
{
    const Canvas canvas(5, 3);

    CHECK(canvas.toPpm().starts_with("P3\n5 3\n255\n"));
}

SCENARIO("Constructing the PPM pixel data")
{
    Canvas canvas(5, 3);
    canvas.writePixel(0, 0, Color(1.5, 0, 0));
    canvas.writePixel(2, 1, Color(0, 0.5, 0));
    canvas.writePixel(4, 2, Color(-0.5, 0, 1));

    CHECK(canvas.toPpm() ==
          "P3\n5 3\n255\n"
          "255 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n"
          "0 0 0 0 0 0 0 186 0 0 0 0 0 0 0\n"
          "0 0 0 0 0 0 0 0 0 0 0 0 0 0 255\n");
}

SCENARIO("Splitting long lines in PPM files")
{
    Canvas canvas(10, 2);
    const Color color(1, 0.8, 0.6);

    for (std::size_t y = 0; y < canvas.height(); ++y)
    {
        for (std::size_t x = 0; x < canvas.width(); ++x)
        {
            canvas.writePixel(x, y, color);
        }
    }

    CHECK(canvas.toPpm() ==
          "P3\n10 2\n255\n"
          "255 230 202 255 230 202 255 230 202 255 230 202 255 230 202 255 230\n"
          "202 255 230 202 255 230 202 255 230 202 255 230 202\n"
          "255 230 202 255 230 202 255 230 202 255 230 202 255 230 202 255 230\n"
          "202 255 230 202 255 230 202 255 230 202 255 230 202\n");
}

SCENARIO("Applying the PPM gamma curve to linear canvas colors")
{
    Canvas canvas(1, 1);
    const Color linear(0.25, 0.5, 0.75);
    canvas.writePixel(0, 0, linear);

    CHECK(canvas.pixelAt(0, 0) == linear);
    CHECK(canvas.toPpm() == "P3\n1 1\n255\n136 186 224\n");
}

SCENARIO("PPM files are terminated by a newline character")
{
    const Canvas canvas(5, 3);

    CHECK(canvas.toPpm().ends_with('\n'));
}

SCENARIO("Writing a PPM file to disk")
{
    const Canvas canvas(2, 1);
    const auto path = std::filesystem::temp_directory_path() / "raytracer_canvas_test.ppm";

    canvas.writePpm(path);

    std::string contents;

    {
        std::ifstream input(path, std::ios::binary);
        std::ostringstream stream;
        stream << input.rdbuf();
        contents = stream.str();
        input.close();
    }

    std::filesystem::remove(path);

    CHECK(contents == canvas.toPpm());
}
