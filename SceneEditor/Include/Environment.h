#pragma once

#include <array>
#include <filesystem>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include <glm/vec4.hpp>

namespace raytracer
{
    class ShadowWorld;
}

namespace scene_editor
{
    inline constexpr char kDefaultHdri[] = "Assets/Environments/studio_wizja_02_4k.exr";
    inline constexpr int kIblFaces = 6;
    inline constexpr int kIblTextures = 4;
    inline constexpr int kIblFirstUnit = 3;
    inline constexpr float kIblMaxIntensity = 20.0f;
    inline constexpr float kIblMaxExposure = 10.0f;

    class Environment
    {
    public:
        bool& Enabled() { return enabled_; }
        bool Enabled() const { return enabled_; }
        bool& Background() { return background_; }
        bool Background() const { return background_; }
        std::string& Path() { return path_; }
        const std::string& Path() const { return path_; }
        float& Intensity() { return intensity_; }
        float Intensity() const { return intensity_; }
        float& Rotation() { return rotation_; }
        float Rotation() const { return rotation_; }
        float& Exposure() { return exposure_; }
        float Exposure() const { return exposure_; }
        bool operator==(const Environment&) const = default;

    private:
        bool enabled_ = true;
        bool background_ = true;
        std::string path_ = kDefaultHdri;
        float intensity_ = 1.0f;
        float rotation_ = 0.0f;
        float exposure_ = 0.0f;
    };

    // 预处理结果为线性 RGBA32F；Cube 每级按 +X/-X/+Y/-Y/+Z/-Z 排列。
    class IblMap
    {
    public:
        int Size(int level = 0) const;
        int Faces() const { return faces_; }
        int Levels() const { return static_cast<int>(pixels_.size()); }
        const std::vector<glm::vec4>& Pixels(int level = 0) const { return pixels_.at(level); }

    private:
        friend class IblData;
        int size_ = 0;
        int faces_ = kIblFaces;
        std::vector<std::vector<glm::vec4>> pixels_;
    };

    class IblData
    {
    public:
        // 三种 API 共用内存缓存，跨进程从磁盘读取预积分贴图。
        static std::shared_ptr<const IblData> Load(const std::string& path, std::string& error);
        const IblMap& Map(int index) const { return maps_.at(index); }
        glm::vec3 Sample(int index, const glm::vec3& direction, float lod = 0.0f) const;

    private:
        friend class raytracer::ShadowWorld;
        glm::vec2 SampleBrdf(float normalDotView, float roughness) const;
        bool Build(const std::filesystem::path& file, std::string& error);
        bool ReadCache(std::istream& stream);
        void WriteCache(std::ostream& stream) const;
        std::array<IblMap, kIblTextures> maps_;
    };
}
