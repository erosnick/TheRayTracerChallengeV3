#include "SceneLoader.h"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>

namespace
{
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
            canvas.writePixel(x, y, world.colorAt(camera.rayForPixel(x, y)));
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

int main(int argc, char* argv[])
{
    std::filesystem::path scenePath = argc > 1 ? argv[1] : "scene.yaml";

    if (argc <= 1 && !std::filesystem::exists(scenePath))
    {
        scenePath = "Chapter7.MakingAScene/scene.yaml";
    }

    LoadedScene scene = loadScene(scenePath);
    render(*scene.camera, scene.world);
    return 0;
}
