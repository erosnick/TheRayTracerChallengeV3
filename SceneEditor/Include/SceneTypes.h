#pragma once

#include "../../Chapter10.Patterns/Perlin.h"

#include "../../ModelImport/Model.h"
#include "Environment.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace scene_editor
{
    inline constexpr std::array<float, 3> kCornflowerBlue{
        100.0f / 255.0f, 149.0f / 255.0f, 237.0f / 255.0f
    };

    inline constexpr float kMinScale = 0.001f;
    inline constexpr float kGridExtent = 200.0f;
    inline constexpr float kNearPlane = 0.05f;
    inline constexpr float kFarPlane = 500.0f;

    enum class ObjectType
    {
        Sphere,
        Plane,
        Cube,
        Mesh
    };

    enum class PatternType
    {
        Stripe,
        Gradient,
        Ring,
        Checkers
    };

    class Transform
    {
    public:
        glm::vec3& Position();
        glm::vec3& Rotation();
        glm::vec3& Scale();
        const glm::vec3& Position() const;
        const glm::vec3& Rotation() const;
        const glm::vec3& Scale() const;
        glm::mat4 Matrix() const;
        bool SetMatrix(const glm::mat4& matrix);

    private:
        glm::vec3 position_{0.0f};
        glm::vec3 rotation_{0.0f};
        glm::vec3 scale_{1.0f};
    };

    class SurfacePattern
    {
    public:
        bool& Enabled();
        bool Enabled() const;
        raytracer::Perlin& Noise() { return noise_; }
        const raytracer::Perlin& Noise() const { return noise_; }
        PatternType& Type();
        PatternType Type() const;
        glm::vec3& A();
        glm::vec3& B();
        const glm::vec3& A() const;
        const glm::vec3& B() const;
        Transform& GetTransform();
        const Transform& GetTransform() const;

    private:
        bool enabled_ = false;
        raytracer::Perlin noise_;
        PatternType type_ = PatternType::Stripe;
        glm::vec3 a_{1.0f};
        glm::vec3 b_{0.0f};
        Transform transform_;
    };

    class SurfaceMaterial
    {
    public:
        glm::vec3& Color();
        const glm::vec3& Color() const;
        float& Ambient();
        float& Diffuse();
        float& Specular();
        float& Shininess();
        float& Reflective();
        float& Transparency();
        float& RefractiveIndex();
        bool& PbrEnabled();
        float& Metallic();
        float& Roughness();
        float Ambient() const;
        float Diffuse() const;
        float Specular() const;
        float Shininess() const;
        float Reflective() const;
        float Transparency() const;
        float RefractiveIndex() const;
        bool PbrEnabled() const;
        float Metallic() const;
        float Roughness() const;
        SurfacePattern& Pattern();
        const SurfacePattern& Pattern() const;

    private:
        glm::vec3 color_{1.0f};
        float ambient_ = 0.1f;
        float diffuse_ = 0.9f;
        float specular_ = 0.9f;
        float shininess_ = 200.0f;
        float reflective_ = 0.0f;
        float transparency_ = 0.0f;
        float refractiveIndex_ = 1.0f;
        bool pbrEnabled_ = false;
        float metallic_ = 0.0f;
        float roughness_ = 0.5f;
        SurfacePattern pattern_;
    };

    class PointLight
    {
    public:
        glm::vec3& Position();
        glm::vec3& Intensity();
        const glm::vec3& Position() const;
        const glm::vec3& Intensity() const;
        bool& RasterShadows();
        bool RasterShadows() const;

    private:
        glm::vec3 position_{-6.0f, 9.0f, 6.0f};
        glm::vec3 intensity_{1.0f};
        bool rasterShadows_ = true;
    };

    struct ObjMeshData;

    class SceneObject
    {
    public:
        std::uint64_t Id() const;
        ObjectType Type() const;
        std::string& Name();
        const std::string& Name() const;
        bool& Visible();
        bool Visible() const;
        Transform& GetTransform();
        const Transform& GetTransform() const;
        SurfaceMaterial& Material();
        const SurfaceMaterial& Material() const;
        glm::vec3& Color();
        const glm::vec3& Color() const;
        float& Radius();
        float Radius() const;
        glm::vec2& PlaneSize();
        const glm::vec2& PlaneSize() const;
        void SetPart(const std::string& path, std::size_t index, const model::Parts& parts);
        std::size_t PartIndex() const;
        const std::shared_ptr<const model::Part>& Geometry() const;
        void SetObj(const std::string& path, const ObjMeshData& data);
        const std::string& ModelPath() const;
        const std::vector<glm::vec3>& MeshPositions() const;
        const std::vector<glm::vec3>& MeshNormals() const;
        const std::vector<std::uint32_t>& MeshIndices() const;

    private:
        friend class Scene;
        std::uint64_t id_ = 0;
        ObjectType type_ = ObjectType::Sphere;
        std::string name_;
        bool visible_ = true;
        Transform transform_;
        SurfaceMaterial material_;
        float radius_ = 1.0f;
        glm::vec2 planeSize_{20.0f, 20.0f};
        std::string modelPath_;
        std::size_t partIndex_ = 0;
        std::shared_ptr<const model::Part> geometry_;
        std::vector<glm::vec3> meshPositions_;
        std::vector<glm::vec3> meshNormals_;
        std::vector<std::uint32_t> meshIndices_;
    };

    class Camera
    {
    public:
        glm::vec3& Position();
        glm::vec3& Target();
        const glm::vec3& Position() const;
        const glm::vec3& Target() const;
        glm::vec3& Up() { return up_; }
        const glm::vec3& Up() const { return up_; }
        glm::ivec2& Resolution() { return resolution_; }
        const glm::ivec2& Resolution() const { return resolution_; }
        float Speed() const { return moveSpeed_; }
        float& Fov();
        float Fov() const;
        glm::mat4 View() const;
        glm::mat4 Projection(float aspect) const;
        void Reset();
        void Look(float deltaX, float deltaY);
        void Move(float forward, float right, float up, float deltaTime);
        void Zoom(float distance);
        void AdjustSpeed(float delta);

    private:
        glm::vec3 position_{0.0f, 3.0f, 8.0f};
        glm::vec3 target_{0.0f};
        glm::vec3 up_{0.0f, 1.0f, 0.0f};
        glm::ivec2 resolution_{1280, 720};
        float fov_ = 55.0f;
        float moveSpeed_ = 5.0f;
    };

    class Scene
    {
    public:
        class Snapshot
        {
        private:
            friend class Scene;
            std::vector<SceneObject> objects_;
            std::uint64_t selectedId_ = 0;
            std::uint64_t nextId_ = 1;
            glm::vec3 lightPosition_{0.0f};
            glm::vec3 lightIntensity_{1.0f};
            bool lightSelected_ = false;
            bool rasterShadows_ = true;
            Environment environment_;
        };

        SceneObject& Add(ObjectType type);
        void DeleteSelected();

        Snapshot Capture() const;
        void Restore(const Snapshot& snapshot);
        bool Matches(const Snapshot& snapshot) const;
        bool SameContent(const Scene& saved) const;

        const std::vector<SceneObject>& Objects() const;
        SceneObject* Find(std::uint64_t id);
        const SceneObject* Find(std::uint64_t id) const;
        bool Rename(std::uint64_t id, const std::string& name);

        std::uint64_t SelectedId() const;
        void Select(std::uint64_t id);
        bool LightSelected() const;
        void SelectLight();
        void ClearSelection();
        PointLight& Light();
        const PointLight& Light() const;
        Environment& GetEnvironment() { return environment_; }
        const Environment& GetEnvironment() const { return environment_; }

    private:
        bool SameObjects(const std::vector<SceneObject>& saved) const;
        std::string NextName(ObjectType type) const;

        std::vector<SceneObject> objects_;
        PointLight light_;
        Environment environment_;
        std::uint64_t selectedId_ = 0;
        std::uint64_t nextId_ = 1;
        bool lightSelected_ = false;
    };

    const char* ObjectTypeName(ObjectType type);
    const char* PatternTypeName(PatternType type);
}



