#include "../Chapter2.Canvas/Canvas.h"
#include "../Chapter3.Matrices/Matrix.h"
#include "../Chapter4.Transformations/Transformations.h"
#include "../Chapter5.RaySphereIntersections/Shapes.h"
#include "../Chapter6.LightAndShading/Lighting.h"
#include "Camera.h"
#include "World.h"

#include <filesystem>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <string>

namespace
{
	constexpr double quarterTurn = std::numbers::pi / 2.0;
	constexpr std::size_t progressBarWidth = 40;

	void printProgress(std::size_t completedRows, std::size_t totalRows,
		std::chrono::steady_clock::time_point start)
	{
		const std::size_t percent = completedRows * 100 / totalRows;
		const std::size_t filled = completedRows * progressBarWidth / totalRows;
		const double elapsed = std::chrono::duration<double>(
			std::chrono::steady_clock::now() - start).count();

		std::cout << '\r' << '[' << std::string(filled, '#')
			<< std::string(progressBarWidth - filled, ' ')
			<< "] " << std::setw(3) << percent << "% "
			<< std::fixed << std::setprecision(1) << elapsed << " s"
			<< std::flush;
	}
}

using namespace raytracer;

void render(const Camera& camera, const World& world)
{
	Canvas canvas(camera.horizontalSize(), camera.verticalSize());
	const auto start = std::chrono::steady_clock::now();

    for (std::size_t y = 0; y < camera.verticalSize(); ++y)
	{
        for (std::size_t x = 0; x < camera.horizontalSize(); ++x)
		{
            const Ray ray = camera.rayForPixel(x, y);
            const Color color = world.colorAt(ray);

			canvas.writePixel(x, y, color);
		}

		printProgress(y + 1, camera.verticalSize(), start);
	}

	std::cout << '\n';
	const std::filesystem::path outputPath = "sphere.ppm";
	canvas.writePpm(outputPath);
	const double elapsed = std::chrono::duration<double>(
		std::chrono::steady_clock::now() - start).count();
	std::cout << "Wrote " << outputPath << " in "
		<< std::fixed << std::setprecision(2) << elapsed << " s\n";
}

int main()
{
	Camera camera(800, 400, std::numbers::pi / 3.0);
    camera.setTransform(viewTransform(point(0, 1.5, -5), point(0, 1, 0), vector(0, 1, 0)));

	Sphere floor;

	auto floorMaterial = Material();
	floorMaterial.setColor(Color(1.0, 0.9, 0.9));
	floorMaterial.setSpecular(0);

	floor.setMaterial(floorMaterial);
	floor.setTransform(scaling(10.0, 0.1, 10.0));

	auto leftWall = Sphere();

	leftWall.setTransform(translation(0, 0, 5) * rotationY(-std::numbers::pi / 4) * rotationX(std::numbers::pi / 2) * scaling(10, 0.01, 10));

	auto leftWallMaterial = Material();
	leftWallMaterial = floorMaterial;

	auto rightWall = Sphere();
	rightWall.setTransform(translation(0, 0, 5) * rotationY(std::numbers::pi / 4) * rotationX(std::numbers::pi / 2) * scaling(10, 0.01, 10));

	auto rightWallMaterial = floorMaterial;

	auto middleSphere = Sphere();

	middleSphere.setTransform(translation(-0.5, 1, 0.5));

	auto middleSphereMaterial = Material();
	middleSphereMaterial.setColor(Color(0.1, 1, 0.5));
	middleSphereMaterial.setDiffuse(0.7);
	middleSphereMaterial.setSpecular(0.3);

	middleSphere.setMaterial(middleSphereMaterial);

	auto leftSphere = Sphere();

	leftSphere.setTransform(translation(-1.5, 0.33, -0.75) * scaling(0.33, 0.33, 0.33));

	auto leftSphereMaterial = Material();
	leftSphereMaterial.setColor(Color(1, 0.8, 0.1));
	leftSphereMaterial.setDiffuse(0.7);
	leftSphereMaterial.setSpecular(0.3);

	leftSphere.setMaterial(leftSphereMaterial);

	auto rightSphere = Sphere();

	rightSphere.setTransform(translation(1.5, 0.5, -0.5) * scaling(0.5, 0.5, 0.5));

	auto rightSphereMaterial = Material();
	rightSphereMaterial.setColor(Color(0.5, 1.0, 0.1));
	rightSphereMaterial.setDiffuse(0.7);
	rightSphereMaterial.setSpecular(0.3);

	rightSphere.setMaterial(rightSphereMaterial);


	World world;

    world.setLight(pointLight(point(-10, 10, -10), Color(1, 1, 1)));
	world.addObject(floor);
	world.addObject(leftWall);
	world.addObject(rightWall);
	world.addObject(leftSphere);
	world.addObject(middleSphere);
	world.addObject(rightSphere);

	render(camera, world);

	return 0;
}
