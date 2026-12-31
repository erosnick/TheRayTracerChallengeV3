#include "Environment.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <glm/geometric.hpp>
#include <glm/common.hpp>

#define NOMINMAX
#include <Windows.h>

#define TINYEXR_IMPLEMENTATION
#define TINYEXR_USE_OPENMP 0
#include "../../ThirdParty/tinyexr/tinyexr.h"

namespace scene_editor
{
    namespace
    {
        std::filesystem::path FilePath(const std::string& value)
        {
            const std::filesystem::path path(std::u8string(
                reinterpret_cast<const char8_t*>(value.data()), value.size()));
            if (value != kDefaultHdri)
            {
                return path;
            }

            // 内置 HDRI 随程序分发，路径不受启动目录影响。
            std::wstring executable(32768, L'\0');
            const DWORD length = GetModuleFileNameW(nullptr, executable.data(),
                static_cast<DWORD>(executable.size()));
            if (length == 0 || length >= executable.size())
            {
                return {};
            }
            executable.resize(length);
            return std::filesystem::path(executable).parent_path() / path;
        }

        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kEpsilon = 0.00001f;
        constexpr int kSkySize = 512;
        constexpr int kDiffuseSize = 16;
        constexpr int kSpecularSize = 256;
        constexpr int kSpecularLevels = 9;
        constexpr int kLutSize = 128;
        constexpr int kSamples = 128;
        constexpr std::size_t kMaxFileBytes = 512ULL * 1024 * 1024;
        constexpr std::size_t kMaxPixels = 64ULL * 1024 * 1024;

        constexpr std::array kMapSizes{kSkySize, kDiffuseSize, kSpecularSize, kLutSize};
        constexpr int kSpecularMap = 2;
        constexpr int kBrdfMap = 3;
        constexpr std::uint64_t kCacheVersion = 1;
        constexpr std::uint64_t kHashOffset = 14695981039346656037ULL;
        constexpr std::uint64_t kHashPrime = 1099511628211ULL;

        struct CacheFile
        {
            std::filesystem::path path;
            std::u8string source;
            std::array<std::uint64_t, 4> stamp{};
        };

        CacheFile FindCache(const std::filesystem::path& file)
        {
            std::error_code status;
            const auto modified = std::filesystem::last_write_time(file, status);
            if (status)
            {
                return {};
            }

            const auto bytes = std::filesystem::file_size(file, status);
            if (status || bytes > kMaxFileBytes)
            {
                return {};
            }

            const auto absolute = std::filesystem::weakly_canonical(file, status);
            if (status)
            {
                return {};
            }

            constexpr wchar_t kCacheRoot[] = L"LOCALAPPDATA";
            const DWORD capacity = GetEnvironmentVariableW(kCacheRoot, nullptr, 0);
            if (capacity == 0)
            {
                return {};
            }

            std::wstring local(capacity, L'\0');
            const DWORD length = GetEnvironmentVariableW(kCacheRoot, local.data(), capacity);
            if (length == 0 || length >= capacity)
            {
                return {};
            }

            local.resize(length);
            auto source = absolute.generic_u8string();
            // 同名 EXR 可来自不同目录，使用规范路径区分缓存。
            std::uint64_t hash = kHashOffset;
            for (const auto value : source)
            {
                hash = (hash ^ value) * kHashPrime;
            }

            return {std::filesystem::path(local) / L"TheRayTracerChallenge" / L"IblCache"
                / (std::to_wstring(hash) + L".bin"), source,
                {kCacheVersion, bytes, static_cast<std::uint64_t>(modified.time_since_epoch().count()),
                    source.size()}};
        }

        bool CheckStamp(std::istream& stream, const CacheFile& cache)
        {
            decltype(CacheFile::stamp) stamp{};
            stream.read(reinterpret_cast<char*>(stamp.data()), sizeof(stamp));
            if (!stream || stamp != cache.stamp)
            {
                return false;
            }

            std::u8string source(cache.source.size(), u8'\0');
            stream.read(reinterpret_cast<char*>(source.data()), source.size());
            return stream && source == cache.source;
        }

        glm::vec2 Hammersley(unsigned index)
        {
            unsigned bits = index;
            bits = (bits << 16) | (bits >> 16);
            bits = ((bits & 0x55555555u) << 1) | ((bits & 0xAAAAAAAAu) >> 1);
            bits = ((bits & 0x33333333u) << 2) | ((bits & 0xCCCCCCCCu) >> 2);
            bits = ((bits & 0x0F0F0F0Fu) << 4) | ((bits & 0xF0F0F0F0u) >> 4);
            bits = ((bits & 0x00FF00FFu) << 8) | ((bits & 0xFF00FF00u) >> 8);
            constexpr float kInverseBits = 1.0f / 4294967296.0f;
            return {float(index) / kSamples, float(bits) * kInverseBits};
        }

        glm::vec3 CubeDirection(int face, int x, int y, int size)
        {
            const float u = 2.0f * (x + 0.5f) / size - 1.0f;
            const float v = 2.0f * (y + 0.5f) / size - 1.0f;
            const glm::vec3 directions[] = {{1,-v,-u}, {-1,-v,u}, {u,1,v},
                {u,-1,-v}, {u,-v,1}, {-u,-v,-1}};
            return glm::normalize(directions[face]);
        }

        glm::mat3 Basis(const glm::vec3& normal)
        {
            const auto axis = std::abs(normal.y) < 0.99f ? glm::vec3(0,1,0) : glm::vec3(1,0,0);
            const auto tangent = glm::normalize(glm::cross(axis, normal));
            return {tangent, glm::cross(normal, tangent), normal};
        }

        glm::vec3 GgxHalf(glm::vec2 xi, float roughness)
        {
            const float alpha = roughness * roughness;
            const float cosine = std::sqrt((1.0f - xi.y) / (1.0f + (alpha * alpha - 1.0f) * xi.y));
            const float sine = std::sqrt(std::max(0.0f, 1.0f - cosine * cosine));
            const float phi = 2.0f * kPi * xi.x;
            return {std::cos(phi) * sine, std::sin(phi) * sine, cosine};
        }

        // 经度环绕、纬度钳制。EXR 行从全景顶部开始，不能做 sRGB 解码。
        glm::vec3 SampleEquirect(const std::vector<glm::vec4>& pixels, int width, int height, glm::vec2 uv)
        {
            const float x = uv.x * width - 0.5f;
            const float y = uv.y * height - 0.5f;
            const int ix = static_cast<int>(std::floor(x));
            const int iy = static_cast<int>(std::floor(y));
            const auto read = [&](int px, int py)
            {
                px = (px % width + width) % width;
                py = std::clamp(py, 0, height - 1);
                return glm::vec3(pixels[std::size_t(py) * width + px]);
            };
            return glm::mix(glm::mix(read(ix, iy), read(ix + 1, iy), x - ix),
                glm::mix(read(ix, iy + 1), read(ix + 1, iy + 1), x - ix), y - iy);
        }

        glm::vec2 EnvUv(const glm::vec3& direction)
        {
            return {std::atan2(direction.z, direction.x) / (2.0f * kPi) + 0.5f,
                std::acos(std::clamp(direction.y, -1.0f, 1.0f)) / kPi};
        }

        glm::vec4 IntegrateBrdf(float nv, float roughness)
        {
            const glm::vec3 view(std::sqrt(1.0f - nv * nv), 0, nv);
            const float k = roughness * roughness * 0.5f;
            glm::vec2 sum(0);
            for (int index = 0; index < kSamples; ++index)
            {
                const auto half = GgxHalf(Hammersley(index), roughness);
                const float vh = std::max(glm::dot(view, half), 0.0f);
                const auto light = 2.0f * vh * half - view;
                if (light.z <= 0.0f)
                {
                    continue;
                }
                const float geometry = nv / (nv * (1.0f - k) + k)
                    * light.z / (light.z * (1.0f - k) + k);
                const float visible = geometry * vh / std::max(half.z * nv, kEpsilon);
                const float fresnel = std::pow(1.0f - vh, 5.0f);
                sum += glm::vec2(1.0f - fresnel, fresnel) * visible;
            }
            return {sum / float(kSamples), 0, 1};
        }
    }

    int IblMap::Size(int level) const
    {
        return std::max(1, size_ >> level);
    }

    glm::vec3 IblData::Sample(int index, const glm::vec3& direction, float lod) const
    {
        const auto& map = maps_.at(index);
        const auto ray = glm::normalize(direction);
        const auto magnitude = glm::abs(ray);
        int face = 0;
        float u = 0.0f;
        float v = 0.0f;
        if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z)
        {
            face = ray.x >= 0.0f ? 0 : 1;
            u = ray.x >= 0.0f ? -ray.z / magnitude.x : ray.z / magnitude.x;
            v = -ray.y / magnitude.x;
        }
        else if (magnitude.y >= magnitude.z)
        {
            face = ray.y >= 0.0f ? 2 : 3;
            u = ray.x / magnitude.y;
            v = ray.y >= 0.0f ? ray.z / magnitude.y : -ray.z / magnitude.y;
        }
        else
        {
            face = ray.z >= 0.0f ? 4 : 5;
            u = ray.z >= 0.0f ? ray.x / magnitude.z : -ray.x / magnitude.z;
            v = -ray.y / magnitude.z;
        }
        const int level = std::clamp(static_cast<int>(std::round(lod)), 0, map.Levels() - 1);
        const int size = map.Size(level);
        const float x = (u * 0.5f + 0.5f) * size - 0.5f;
        const float y = (v * 0.5f + 0.5f) * size - 0.5f;
        const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, size - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, size - 1);
        const int x1 = std::min(x0 + 1, size - 1);
        const int y1 = std::min(y0 + 1, size - 1);
        const auto& pixels = map.Pixels(level);
        const auto read = [&](int px, int py)
        {
            return glm::vec3(pixels[(std::size_t(face) * size + py) * size + px]);
        };
        return glm::mix(glm::mix(read(x0, y0), read(x1, y0), x - std::floor(x)),
            glm::mix(read(x0, y1), read(x1, y1), x - std::floor(x)), y - std::floor(y));
    }

    glm::vec2 IblData::SampleBrdf(float normalDotView, float roughness) const
    {
        const auto& map = maps_[3];
        const int size = map.Size();
        const float x = std::clamp(normalDotView, 0.0f, 1.0f) * size - 0.5f;
        const float y = std::clamp(roughness, 0.0f, 1.0f) * size - 0.5f;
        const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, size - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, size - 1);
        const int x1 = std::min(x0 + 1, size - 1);
        const int y1 = std::min(y0 + 1, size - 1);
        const auto& pixels = map.Pixels();
        const auto read = [&](int px, int py)
        {
            return glm::vec2(pixels[std::size_t(py) * size + px]);
        };
        return glm::mix(glm::mix(read(x0, y0), read(x1, y0), x - std::floor(x)),
            glm::mix(read(x0, y1), read(x1, y1), x - std::floor(x)), y - std::floor(y));
    }

    std::shared_ptr<const IblData> IblData::Load(const std::string& path, std::string& error)
    {
        static std::mutex mutex;
        static std::string cachedPath;
        static std::shared_ptr<const IblData> cached;
        std::lock_guard lock(mutex);
        error.clear();
        if (cached && path == cachedPath)
        {
            return cached;
        }
        const auto file = FilePath(path);
        const auto cache = FindCache(file);
        auto data = std::make_shared<IblData>();
        std::ifstream input(cache.path, std::ios::binary);
        if (!CheckStamp(input, cache) || !data->ReadCache(input))
        {
            input.close();
            if (!data->Build(file, error))
            {
                return {};
            }

            // 临时文件写完后替换缓存。多进程读取时只会看到完整版本。
            if (!cache.path.empty() && FindCache(file).stamp == cache.stamp)
            {
                std::error_code status;
                std::filesystem::create_directories(cache.path.parent_path(), status);
                auto temporary = cache.path;
                temporary += std::to_wstring(GetCurrentProcessId()) + L".tmp";
                std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
                output.write(reinterpret_cast<const char*>(cache.stamp.data()), sizeof(cache.stamp));
                output.write(reinterpret_cast<const char*>(cache.source.data()), cache.source.size());
                data->WriteCache(output);
                output.close();
                if (!output || !MoveFileExW(temporary.c_str(), cache.path.c_str(), MOVEFILE_REPLACE_EXISTING))
                {
                    std::filesystem::remove(temporary, status);
                }
            }
        }
        cachedPath = path;
        cached = data;
        return data;
    }

    bool IblData::ReadCache(std::istream& stream)
    {
        static_assert(sizeof(glm::vec4) == 4 * sizeof(float));
        for (int index = 0; index < kIblTextures; ++index)
        {
            auto& map = maps_[index];
            map.size_ = kMapSizes[index];
            map.faces_ = index == kBrdfMap ? 1 : kIblFaces;
            map.pixels_.resize(index == kSpecularMap ? kSpecularLevels : 1);
            for (int level = 0; level < map.Levels(); ++level)
            {
                const int size = map.Size(level);
                auto& pixels = map.pixels_[level];
                pixels.resize(std::size_t(size) * size * map.faces_);
                stream.read(reinterpret_cast<char*>(pixels.data()), pixels.size() * sizeof(glm::vec4));
                if (!stream)
                {
                    return false;
                }
            }
        }
        return stream.peek() == std::char_traits<char>::eof();
    }

    void IblData::WriteCache(std::ostream& stream) const
    {
        for (const auto& map : maps_)
        {
            for (const auto& pixels : map.pixels_)
            {
                stream.write(reinterpret_cast<const char*>(pixels.data()), pixels.size() * sizeof(glm::vec4));
            }
        }
    }

    bool IblData::Build(const std::filesystem::path& file, std::string& error)
    {
        std::error_code status;
        const auto bytes = std::filesystem::file_size(file, status);
        if (status || bytes > kMaxFileBytes)
        {
            error = "Cannot read EXR or file exceeds 512 MiB";
            return false;
        }
        std::ifstream stream(file, std::ios::binary);
        std::vector<unsigned char> encoded(std::istreambuf_iterator<char>(stream), {});
        EXRVersion version{};
        EXRHeader header;
        InitEXRHeader(&header);
        const char* message = nullptr;
        if (ParseEXRVersionFromMemory(&version, encoded.data(), encoded.size()) != TINYEXR_SUCCESS
            || version.multipart || version.non_image
            || ParseEXRHeaderFromMemory(&header, &version, encoded.data(), encoded.size(), &message) != TINYEXR_SUCCESS)
        {
            error = message ? message : "Unsupported EXR";
            FreeEXRErrorMessage(message);
            FreeEXRHeader(&header);
            return false;
        }
        const auto width = std::int64_t(header.data_window.max_x) - header.data_window.min_x + 1;
        const auto height = std::int64_t(header.data_window.max_y) - header.data_window.min_y + 1;
        FreeEXRHeader(&header);
        if (width <= 0 || height <= 0 || width != height * 2 || width * height > kMaxPixels)
        {
            error = "Expected a 2:1 equirectangular EXR up to 64 megapixels";
            return false;
        }
        float* decoded = nullptr;
        int w = 0, h = 0;
        if (LoadEXRFromMemory(&decoded, &w, &h, encoded.data(), encoded.size(), &message) != TINYEXR_SUCCESS)
        {
            error = message ? message : "EXR decode failed";
            FreeEXRErrorMessage(message);
            return false;
        }
        std::unique_ptr<float, decltype(&std::free)> owner(decoded, &std::free);
        std::vector<std::vector<glm::vec4>> pyramid(1);
        pyramid.front().resize(std::size_t(w) * h);
        for (std::size_t pixel = 0; pixel < pyramid.front().size(); ++pixel)
        {
            auto& value = pyramid.front()[pixel];
            for (int channel = 0; channel < 3; ++channel)
            {
                const float sample = decoded[pixel * 4 + channel];
                value[channel] = std::isfinite(sample) ? std::max(0.0f, sample) : 0.0f;
            }
            value.w = 1.0f;
        }
        owner.reset();
        // 来源 mip 用于 GGX 采样足迹，减少高亮小区域造成的噪点。
        for (int level = 1; (w >> level) > 0 && (h >> level) > 0; ++level)
        {
            const int pw = std::max(1, w >> (level - 1));
            const int ph = std::max(1, h >> (level - 1));
            const int mw = std::max(1, w >> level), mh = std::max(1, h >> level);
            std::vector<glm::vec4> pixels(std::size_t(mw) * mh);
            for (int y = 0; y < mh; ++y)
            {
                for (int x = 0; x < mw; ++x)
                {
                    glm::vec4 sum(0);
                    for (int dy = 0; dy < 2; ++dy)
                    {
                        for (int dx = 0; dx < 2; ++dx)
                        {
                            sum += pyramid.back()[std::size_t(std::min(y * 2 + dy, ph - 1)) * pw
                                + std::min(x * 2 + dx, pw - 1)];
                        }
                    }
                    pixels[std::size_t(y) * mw + x] = sum * 0.25f;
                }
            }
            pyramid.push_back(std::move(pixels));
        }
        const auto sample = [&](const glm::vec3& direction, float lod)
        {
            const auto uv = EnvUv(direction);
            lod = std::clamp(lod, 0.0f, float(pyramid.size() - 1));
            const int low = static_cast<int>(lod);
            const int high = std::min(low + 1, int(pyramid.size() - 1));
            return glm::mix(SampleEquirect(pyramid[low], std::max(1,w >> low), std::max(1,h >> low), uv),
                SampleEquirect(pyramid[high], std::max(1,w >> high), std::max(1,h >> high), uv), lod - low);
        };
        for (int mapIndex = 0; mapIndex < kIblTextures; ++mapIndex)
        {
            auto& map = maps_[mapIndex];
            map.size_ = kMapSizes[mapIndex];
            map.faces_ = mapIndex == kBrdfMap ? 1 : kIblFaces;
            map.pixels_.clear();
            const int levels = mapIndex == kSpecularMap ? kSpecularLevels : 1;
            for (int level = 0; level < levels; ++level)
            {
                const int size = map.Size(level);
                const float roughness = levels == 1 ? 0 : float(level) / (levels - 1);
                std::array<glm::vec3, kSamples> samples;
                for (int index = 0; index < kSamples; ++index)
                {
                    const auto xi = Hammersley(index);
                    const float phi = 2.0f * kPi * xi.x;
                    samples[index] = mapIndex == 1
                        ? glm::vec3(std::cos(phi) * std::sqrt(xi.y), std::sin(phi) * std::sqrt(xi.y), std::sqrt(1-xi.y))
                        : GgxHalf(xi, roughness);
                }
                std::vector<glm::vec4> pixels(std::size_t(size) * size * map.faces_);
                for (int face = 0; face < map.faces_; ++face)
                {
                    for (int y = 0; y < size; ++y)
                    {
                        for (int x = 0; x < size; ++x)
                        {
                            auto& value = pixels[(std::size_t(face) * size + y) * size + x];
                            if (mapIndex == 3)
                            {
                                value = IntegrateBrdf((x + 0.5f) / size, (y + 0.5f) / size);
                                continue;
                            }
                            const auto normal = CubeDirection(face, x, y, size);
                            if (mapIndex == 0 || (mapIndex == 2 && level == 0))
                            {
                                value = {sample(normal, 0), 1};
                                continue;
                            }
                            const auto basis = Basis(normal);
                            glm::vec3 sum(0);
                            float weight = 0;
                            for (const auto& local : samples)
                            {
                                const auto half = basis * local;
                                const auto light = mapIndex == 1 ? half : 2.0f * glm::dot(normal,half) * half - normal;
                                const float nl = std::max(glm::dot(normal,light), 0.0f);
                                if (nl <= 0)
                                {
                                    continue;
                                }
                                float lod = 0;
                                if (mapIndex == 2)
                                {
                                    const float alpha = roughness * roughness;
                                    const float denominator = local.z * local.z * (alpha * alpha - 1) + 1;
                                    const float pdf = std::max(alpha * alpha / (4 * kPi * denominator * denominator), kEpsilon);
                                    const float texelArea = 4 * kPi / (float(w) * h);
                                    lod = std::max(0.0f, 0.5f * std::log2(1 / (kSamples * pdf * texelArea)));
                                }
                                const float sampleWeight = mapIndex == 1 ? 1 : nl;
                                sum += sample(light,lod) * sampleWeight;
                                weight += sampleWeight;
                            }
                            // 余弦重要性采样直接返回 E/pi，材质漫反射无需再次除 pi。
                            value = {sum / std::max(weight,kEpsilon),1};
                        }
                    }
                }
                map.pixels_.push_back(std::move(pixels));
            }
        }
        return true;
    }
}
