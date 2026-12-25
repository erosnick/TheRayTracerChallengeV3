#include "Canvas.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace raytracer
{
namespace
{
constexpr int ppmMaxChannel = 255;
constexpr std::size_t ppmLineLimit = 70;
constexpr double ppmGamma = 2.2;
constexpr Color black(0, 0, 0);

std::size_t checkedArea(std::size_t width, std::size_t height)
{
    if (width == 0 || height == 0)
    {
        throw std::invalid_argument("Canvas dimensions must be positive");
    }

    if (width > std::numeric_limits<std::size_t>::max() / height)
    {
        throw std::length_error("Canvas dimensions are too large");
    }

    return width * height;
}

int ppmChannel(double value)
{
    if (std::isnan(value))
    {
        return 0;
    }

    const double linear = std::clamp(value, 0.0, 1.0);
    const double encoded = std::pow(linear, 1.0 / ppmGamma);
    return static_cast<int>(std::round(encoded * ppmMaxChannel));
}

void appendChannel(std::string& ppm, double value, std::size_t& lineLength)
{
    const std::string token = std::to_string(ppmChannel(value));

    // Wrap before the next token to keep channel values intact.
    if (lineLength + 1 + token.size() > ppmLineLimit)
    {
        ppm += '\n';
        lineLength = 0;
    }

    if (lineLength != 0)
    {
        ppm += ' ';
        ++lineLength;
    }

    ppm += token;
    lineLength += token.size();
}
}

Canvas::Canvas(std::size_t width, std::size_t height)
    : width_(width), height_(height), pixels_(checkedArea(width, height), black)
{
}

void Canvas::writePixel(std::size_t x, std::size_t y, const Color& color)
{
    pixels_.at(pixelIndex(x, y)) = color;
}

Color Canvas::pixelAt(std::size_t x, std::size_t y) const
{
    return pixels_.at(pixelIndex(x, y));
}

std::string Canvas::toPpm() const
{
    std::string ppm = "P3\n" + std::to_string(width_) + ' ' + std::to_string(height_)
        + '\n' + std::to_string(ppmMaxChannel) + '\n';

    for (std::size_t y = 0; y < height_; ++y)
    {
        // Start each canvas row on a new PPM line.
        std::size_t lineLength = 0;

        for (std::size_t x = 0; x < width_; ++x)
        {
            const Color color = pixelAt(x, y);
            appendChannel(ppm, color.red(), lineLength);
            appendChannel(ppm, color.green(), lineLength);
            appendChannel(ppm, color.blue(), lineLength);
        }

        ppm += '\n';
    }

    return ppm;
}

void Canvas::writePpm(const std::filesystem::path& path) const
{
    std::ofstream output(path, std::ios::binary);

    if (!output)
    {
        throw std::runtime_error("Unable to open PPM output file");
    }

    output << toPpm();

    if (!output)
    {
        throw std::runtime_error("Unable to write PPM output file");
    }

    output.close();

    if (output.fail())
    {
        throw std::runtime_error("Unable to close PPM output file");
    }
}

std::size_t Canvas::pixelIndex(std::size_t x, std::size_t y) const
{
    if (x >= width_ || y >= height_)
    {
        throw std::out_of_range("Pixel lies outside the canvas");
    }

    return y * width_ + x;
}
}
