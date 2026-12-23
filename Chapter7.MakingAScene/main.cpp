#include "../Chapter2.Canvas/Canvas.h"
#include "../Chapter3.Matrices/Matrix.h"
#include "../Chapter4.Transformations/Transformations.h"
#include "../Chapter5.RaySphereIntersections/Shapes.h"
#include "../Chapter6.LightAndShading/Lighting.h"

#include <filesystem>
#include <iostream>
#include <numbers>

namespace
{
	constexpr std::size_t canvasPixels = 400;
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

	auto material = Material();
	material.setColor(Color(1.0, 0.2, 1.0));

	sphere.setMaterial(material);

	sphere.setTransform(scaling(1.0, 0.5, 1.0));

	auto lightPosition = point(-10.0, 10.0, -10.0);
	auto lightColor = Color(1.0, 1.0, 1.0);
	auto light = pointLight(lightPosition, lightColor);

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
				auto point = ray.position(intersection->t());
				auto normal = sphere.normalAt(point);
				auto eye = -ray.direction();

				auto color = lighting(intersection->object().material(), light, point, eye, normal);

				canvas.writePixel(x, y, color);
			}
		}
	}

	const std::filesystem::path outputPath = "sphere.ppm";
	canvas.writePpm(outputPath);
	std::cout << "Wrote " << outputPath << '\n';
	return 0;
}
