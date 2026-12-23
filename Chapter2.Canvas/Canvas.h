#pragma once

#include "../Chapter1.TuplesPointsVectors/Tuples.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace raytracer
{
class Canvas
{
public:
    Canvas(std::size_t width, std::size_t height);

    std::size_t width() const { return width_; }
    std::size_t height() const { return height_; }

    void writePixel(std::size_t x, std::size_t y, const Color& color);
    Color pixelAt(std::size_t x, std::size_t y) const;
    std::string toPpm() const;
    void writePpm(const std::filesystem::path& path) const;

private:
    std::size_t pixelIndex(std::size_t x, std::size_t y) const;

    std::size_t width_;
    std::size_t height_;
    std::vector<Color> pixels_;
};
}
