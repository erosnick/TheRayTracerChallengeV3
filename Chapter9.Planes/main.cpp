#include "SceneLoader.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <atomic>
#include <thread>
#include <vector>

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

void render(const Camera& camera, const ShadowWorld& world, bool multithreaded)
{
    Canvas canvas(camera.horizontalSize(), camera.verticalSize());
    const auto start = std::chrono::steady_clock::now();
    const std::size_t totalRows = camera.verticalSize();

    const auto renderRow = [&](std::size_t y)
    {
        for (std::size_t x = 0; x < camera.horizontalSize(); ++x)
        {
            canvas.writePixel(x, y, world.colorAt(camera.rayForPixel(x, y)));
        }
    };

    if (!multithreaded)
    {
        for (std::size_t y = 0; y < totalRows; ++y)
        {
            renderRow(y);
            printProgress(y + 1, totalRows, start);
        }
    }
    else
    {
        std::atomic<std::size_t> nextRow = 0;
        std::atomic<std::size_t> completedRows = 0;
        const unsigned hardwareThreads = std::thread::hardware_concurrency();
        const std::size_t threadCount = std::min(
            totalRows, static_cast<std::size_t>(std::max(1u, hardwareThreads)));
        std::vector<std::thread> workers;
        workers.reserve(threadCount);

        for (std::size_t i = 0; i < threadCount; ++i)
        {
            workers.emplace_back([&]
            {
                while (true)
                {
                    const std::size_t row = nextRow.fetch_add(1);
                    if (row >= totalRows)
                    {
                        return;
                    }

                    renderRow(row);
                    completedRows.fetch_add(1);
                }
            });
        }

        while (completedRows.load() < totalRows)
        {
            printProgress(completedRows.load(), totalRows, start);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        for (std::thread& worker : workers)
        {
            worker.join();
        }
    }

    printProgress(totalRows, totalRows, start);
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
    bool multithreaded = true;
    std::filesystem::path scenePath = "scene.yaml";

    for (int i = 1; i < argc; ++i)
    {
        if (std::string(argv[i]) == "--single-thread")
        {
            multithreaded = false;
        }
        else
        {
            scenePath = argv[i];
        }
    }

    if (argc == 1 && !std::filesystem::exists(scenePath))
    {
        scenePath = "Chapter7.MakingAScene/scene.yaml";
    }

    LoadedScene scene = loadScene(scenePath);
    render(*scene.camera, scene.world, multithreaded);
    return 0;
}
