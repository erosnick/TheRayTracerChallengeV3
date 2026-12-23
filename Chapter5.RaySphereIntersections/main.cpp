#include "Shapes.h"
#include "../Chapter2.Canvas/Canvas.h"
#include "../Chapter3.Matrices/Matrix.h"
#include "../Chapter4.Transformations/Transformations.h"

#include <filesystem>
#include <iostream>
#include <numbers>

namespace
{
constexpr std::size_t canvasPixels = 100;
constexpr double wallSize = 7.0;
constexpr double wallZ = 10.0;
constexpr raytracer::Tuple rayOrigin = raytracer::point(0, 0, -5);
constexpr raytracer::Color red(1, 0, 0);

constexpr double quarterTurn = std::numbers::pi / 2.0;
}

int main()
{
    using namespace raytracer;

    Canvas canvas(canvasPixels, canvasPixels);
    Sphere sphere;
    const double pixelSize = wallSize / static_cast<double>(canvasPixels);
    const double half = wallSize / 2.0;

    // Scaling
    sphere.setTransform(scaling(1.0, 0.5, 1.0));

	sphere.setTransform(scaling(0.5, 1.0, 1.0));

    sphere.setTransform(rotationZ(quarterTurn) * scaling(0.5, 1.0, 1.0));

	sphere.setTransform(shearing(1.0, 0, 0, 0, 0, 0) * scaling(0.5, 1.0, 1.0));

    // Cast one ray through the center of every canvas pixel.
    for (std::size_t y = 0; y < canvasPixels; ++y)
    {
        const double worldY = half - pixelSize * static_cast<double>(y);

        for (std::size_t x = 0; x < canvasPixels; ++x)
        {
            const double worldX = -half + pixelSize * static_cast<double>(x);
            const Tuple position = point(worldX, worldY, wallZ);
            const Tuple direction = normalize(position - rayOrigin);
            const Ray ray(rayOrigin, direction);
            const Intersections intersections = sphere.intersect(ray);
            const auto intersection = hit(intersections);

            if (intersection)
            {
                canvas.writePixel(x, y, red);
            }
        }
    }

    const std::filesystem::path outputPath = "sphere.ppm";
    canvas.writePpm(outputPath);
    std::cout << "Wrote " << outputPath << '\n';
    return 0;
}
