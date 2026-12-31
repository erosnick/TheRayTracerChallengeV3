#include "SceneTypes.h"
#include "ObjLoader.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr float kCameraSensitivity = 0.18f;
        constexpr float kMinMoveSpeed = 0.25f;
        constexpr float kMaxMoveSpeed = 100.0f;
        constexpr float kSpeedStep = 1.0f;

        bool Same(const glm::vec3& left, const glm::vec3& right)
        {
            return left.x == right.x && left.y == right.y && left.z == right.z;
        }

        bool Same(const glm::vec2& left, const glm::vec2& right)
        {
            return left.x == right.x && left.y == right.y;
        }
    }

    glm::vec3& Transform::Position() { return position_; }
    glm::vec3& Transform::Rotation() { return rotation_; }
    glm::vec3& Transform::Scale() { return scale_; }
    const glm::vec3& Transform::Position() const { return position_; }
    const glm::vec3& Transform::Rotation() const { return rotation_; }
    const glm::vec3& Transform::Scale() const { return scale_; }

    glm::mat4 Transform::Matrix() const
    {
        // Match ImGuizmo's column-major rotation order.
        const auto r = glm::radians(rotation_);
        const auto model = glm::translate(glm::mat4(1.0f), position_) * glm::eulerAngleZYX(r.z, r.y, r.x);
        return glm::scale(model, scale_);
    }

    bool Transform::SetMatrix(const glm::mat4& matrix)
    {
        constexpr float tolerance = 0.0001f;
        glm::mat4 rotation = matrix;
        glm::vec3 scale;
        for (int axis = 0; axis < 3; ++axis)
        {
            scale[axis] = glm::length(matrix[axis]);
            if (!std::isfinite(scale[axis]) || scale[axis] <= 0.0f)
            {
                return false;
            }
            rotation[axis] /= scale[axis];
        }

        // A TRS inspector cannot represent shear or a mirrored basis.
        const auto basis = glm::mat3(rotation);
        if (glm::determinant(basis) <= 0.0f
            || std::abs(glm::dot(basis[0], basis[1])) > tolerance
            || std::abs(glm::dot(basis[1], basis[2])) > tolerance
            || std::abs(glm::dot(basis[2], basis[0])) > tolerance)
        {
            return false;
        }

        glm::vec3 radians;
        glm::extractEulerAngleZYX(rotation, radians.z, radians.y, radians.x);
        position_ = glm::vec3(matrix[3]);
        rotation_ = glm::degrees(radians);
        scale_ = scale;
        return true;
    }

    bool& SurfacePattern::Enabled() { return enabled_; }
    bool SurfacePattern::Enabled() const { return enabled_; }
    PatternType& SurfacePattern::Type() { return type_; }
    PatternType SurfacePattern::Type() const { return type_; }
    glm::vec3& SurfacePattern::A() { return a_; }
    glm::vec3& SurfacePattern::B() { return b_; }
    const glm::vec3& SurfacePattern::A() const { return a_; }
    const glm::vec3& SurfacePattern::B() const { return b_; }
    Transform& SurfacePattern::GetTransform() { return transform_; }
    const Transform& SurfacePattern::GetTransform() const { return transform_; }

    glm::vec3& SurfaceMaterial::Color() { return color_; }
    const glm::vec3& SurfaceMaterial::Color() const { return color_; }
    float& SurfaceMaterial::Ambient() { return ambient_; }
    float& SurfaceMaterial::Diffuse() { return diffuse_; }
    float& SurfaceMaterial::Specular() { return specular_; }
    float& SurfaceMaterial::Shininess() { return shininess_; }
    float& SurfaceMaterial::Reflective() { return reflective_; }
    float& SurfaceMaterial::Transparency() { return transparency_; }
    float& SurfaceMaterial::RefractiveIndex() { return refractiveIndex_; }
    bool& SurfaceMaterial::PbrEnabled() { return pbrEnabled_; }
    float& SurfaceMaterial::Metallic() { return metallic_; }
    float& SurfaceMaterial::Roughness() { return roughness_; }
    float SurfaceMaterial::Ambient() const { return ambient_; }
    float SurfaceMaterial::Diffuse() const { return diffuse_; }
    float SurfaceMaterial::Specular() const { return specular_; }
    float SurfaceMaterial::Shininess() const { return shininess_; }
    float SurfaceMaterial::Reflective() const { return reflective_; }
    float SurfaceMaterial::Transparency() const { return transparency_; }
    float SurfaceMaterial::RefractiveIndex() const { return refractiveIndex_; }
    bool SurfaceMaterial::PbrEnabled() const { return pbrEnabled_; }
    float SurfaceMaterial::Metallic() const { return metallic_; }
    float SurfaceMaterial::Roughness() const { return roughness_; }
    SurfacePattern& SurfaceMaterial::Pattern() { return pattern_; }
    const SurfacePattern& SurfaceMaterial::Pattern() const { return pattern_; }

    glm::vec3& PointLight::Position() { return position_; }
    glm::vec3& PointLight::Intensity() { return intensity_; }
    const glm::vec3& PointLight::Position() const { return position_; }
    const glm::vec3& PointLight::Intensity() const { return intensity_; }
    bool& PointLight::RasterShadows() { return rasterShadows_; }
    bool PointLight::RasterShadows() const { return rasterShadows_; }

    std::uint64_t SceneObject::Id() const { return id_; }
    ObjectType SceneObject::Type() const { return type_; }
    std::string& SceneObject::Name() { return name_; }
    const std::string& SceneObject::Name() const { return name_; }
    bool& SceneObject::Visible() { return visible_; }
    bool SceneObject::Visible() const { return visible_; }
    Transform& SceneObject::GetTransform() { return transform_; }
    const Transform& SceneObject::GetTransform() const { return transform_; }
    SurfaceMaterial& SceneObject::Material() { return material_; }
    const SurfaceMaterial& SceneObject::Material() const { return material_; }
    glm::vec3& SceneObject::Color() { return material_.Color(); }
    const glm::vec3& SceneObject::Color() const { return material_.Color(); }
    float& SceneObject::Radius() { return radius_; }
    float SceneObject::Radius() const { return radius_; }
    glm::vec2& SceneObject::PlaneSize() { return planeSize_; }
    const glm::vec2& SceneObject::PlaneSize() const { return planeSize_; }
    void SceneObject::SetPart(const std::string& path, std::size_t index, const model::Parts& parts)
    {
        geometry_ = parts.at(index);
        modelPath_ = path;
        partIndex_ = index;
        material_.Color() = geometry_->color;
        material_.Ambient() = geometry_->ambient;
        material_.Diffuse() = geometry_->diffuse;
        material_.Specular() = geometry_->specular;
        material_.Shininess() = geometry_->shininess;
        material_.Transparency() = geometry_->transparency;
        material_.RefractiveIndex() = geometry_->ior;
        material_.PbrEnabled() = true;
        material_.Metallic() = geometry_->metallic;
        material_.Roughness() = geometry_->roughness;
    }

    std::size_t SceneObject::PartIndex() const { return partIndex_; }
    const std::shared_ptr<const model::Part>& SceneObject::Geometry() const { return geometry_; }

    void SceneObject::SetObj(const std::string& path, const ObjMeshData& data)
    {
        // OBJ 独占数组，glTF 共享部件，对外统一只读。
        geometry_.reset();
        partIndex_ = 0;
        modelPath_ = path;
        material_ = data.material;
        meshPositions_.clear();
        meshNormals_.clear();
        meshPositions_.reserve(data.vertices.size());
        meshNormals_.reserve(data.vertices.size());
        for (const auto& vertex : data.vertices)
        {
            meshPositions_.push_back(vertex.position);
            meshNormals_.push_back(vertex.normal);
        }
        meshIndices_ = data.indices;
    }

    const std::string& SceneObject::ModelPath() const { return modelPath_; }
    const std::vector<glm::vec3>& SceneObject::MeshPositions() const { return geometry_ ? geometry_->positions : meshPositions_; }
    const std::vector<glm::vec3>& SceneObject::MeshNormals() const { return geometry_ ? geometry_->normals : meshNormals_; }
    const std::vector<std::uint32_t>& SceneObject::MeshIndices() const { return geometry_ ? geometry_->indices : meshIndices_; }

    glm::vec3& Camera::Position() { return position_; }
    glm::vec3& Camera::Target() { return target_; }
    const glm::vec3& Camera::Position() const { return position_; }
    const glm::vec3& Camera::Target() const { return target_; }
    float& Camera::Fov() { return fov_; }
    float Camera::Fov() const { return fov_; }

    glm::mat4 Camera::View() const
    {
        return glm::lookAt(position_, target_, up_);
    }

    glm::mat4 Camera::Projection(float aspect) const
    {
        // Chapter 7 defines the field of view on the longer image axis.
        const float halfView = std::tan(glm::radians(fov_) * 0.5f);
        const float vertical = 2.0f * std::atan(halfView / std::max(1.0f, aspect));
        return glm::perspective(vertical, aspect, kNearPlane, kFarPlane);
    }

    void Camera::Reset()
    {
        const Camera initial;
        position_ = initial.position_;
        target_ = initial.target_;
        up_ = initial.up_;
        moveSpeed_ = initial.moveSpeed_;
    }

    void Camera::Look(float deltaX, float deltaY)
    {
        // Rebuilding a stationary view can round the saved target.
        if (deltaX == 0.0f && deltaY == 0.0f)
        {
            return;
        }

        constexpr float pitchLimit = glm::radians(89.0f);
        const glm::vec3 up = glm::normalize(up_);
        const glm::vec3 forward = target_ - position_;
        const float pitch = std::asin(glm::clamp(glm::dot(glm::normalize(forward), up), -1.0f, 1.0f));
        const float next = std::clamp(pitch + glm::radians(deltaY * kCameraSensitivity), -pitchLimit, pitchLimit);

        // Rotate the loaded view directly, including its up vector.
        const glm::vec3 right = glm::normalize(glm::cross(forward, up));
        const auto yaw = glm::rotate(glm::mat4(1.0f), glm::radians(-deltaX * kCameraSensitivity), up);
        target_ = position_ + glm::mat3(glm::rotate(yaw, next - pitch, right)) * forward;
    }

    void Camera::Move(float forward, float right, float up, float deltaTime)
    {
        const glm::vec3 direction = glm::normalize(target_ - position_);
        const glm::vec3 rightAxis = glm::normalize(glm::cross(direction, up_));
        const auto motion = direction * forward + rightAxis * right + glm::normalize(up_) * up;
        const auto offset = motion * moveSpeed_ * deltaTime;
        position_ += offset;
        target_ += offset;
    }

    void Camera::Zoom(float distance)
    {
        const glm::vec3 direction = glm::normalize(target_ - position_);
        const auto offset = direction * distance;
        position_ += offset;
        target_ += offset;
    }

    void Camera::AdjustSpeed(float delta)
    {
        moveSpeed_ = std::clamp(moveSpeed_ + delta * kSpeedStep, kMinMoveSpeed, kMaxMoveSpeed);
    }

    SceneObject& Scene::Add(ObjectType type)
    {
        SceneObject object;
        object.id_ = nextId_++;
        object.type_ = type;
        object.name_ = NextName(type);
        object.material_.Color() = type == ObjectType::Sphere
            ? glm::vec3(0.75f, 0.32f, 0.18f)
            : type == ObjectType::Plane
                ? glm::vec3(0.45f, 0.55f, 0.65f)
                : type == ObjectType::Cube ? glm::vec3(0.65f, 0.45f, 0.28f)
                : glm::vec3(0.72f, 0.72f, 0.72f);
        objects_.push_back(object);
        selectedId_ = object.id_;
        lightSelected_ = false;
        return objects_.back();
    }

    void Scene::DeleteSelected()
    {
        std::erase_if(objects_, [this](const SceneObject& object) { return object.Id() == selectedId_; });
        ClearSelection();
    }

    Scene::Snapshot Scene::Capture() const
    {
        Snapshot snapshot;
        snapshot.objects_ = objects_;
        snapshot.selectedId_ = selectedId_;
        snapshot.nextId_ = nextId_;
        snapshot.lightPosition_ = light_.Position();
        snapshot.lightIntensity_ = light_.Intensity();
        snapshot.rasterShadows_ = light_.RasterShadows();
        snapshot.environment_ = environment_;
        snapshot.lightSelected_ = lightSelected_;
        return snapshot;
    }

    void Scene::Restore(const Snapshot& snapshot)
    {
        objects_ = snapshot.objects_;
        selectedId_ = snapshot.selectedId_;
        nextId_ = snapshot.nextId_;
        light_.Position() = snapshot.lightPosition_;
        light_.Intensity() = snapshot.lightIntensity_;
        light_.RasterShadows() = snapshot.rasterShadows_;
        environment_ = snapshot.environment_;
        lightSelected_ = snapshot.lightSelected_;
    }

    bool Scene::Matches(const Snapshot& snapshot) const
    {
        return nextId_ == snapshot.nextId_
            && light_.Position() == snapshot.lightPosition_
            && light_.Intensity() == snapshot.lightIntensity_
            && light_.RasterShadows() == snapshot.rasterShadows_
            && environment_ == snapshot.environment_
            && std::ranges::equal(objects_, snapshot.objects_, {}, &SceneObject::Id, &SceneObject::Id)
            && SameObjects(snapshot.objects_);
    }

    bool Scene::SameContent(const Scene& saved) const
    {
        // Selection and object IDs are local to the editor.
        return light_.Position() == saved.light_.Position()
            && light_.Intensity() == saved.light_.Intensity()
            && light_.RasterShadows() == saved.light_.RasterShadows()
            && environment_ == saved.environment_
            && SameObjects(saved.objects_);
    }

    bool Scene::SameObjects(const std::vector<SceneObject>& objects) const
    {
        if (objects_.size() != objects.size())
        {
            return false;
        }

        for (std::size_t index = 0; index < objects_.size(); ++index)
        {
            const auto& current = objects_[index];
            const auto& saved = objects[index];
            const auto& currentTransform = current.GetTransform();
            const auto& savedTransform = saved.GetTransform();
            const auto& currentMaterial = current.Material();
            const auto& savedMaterial = saved.Material();
            if (current.type_ != saved.type_
                || current.name_ != saved.name_
                || current.visible_ != saved.visible_
                || !Same(currentTransform.Position(), savedTransform.Position())
                || !Same(currentTransform.Rotation(), savedTransform.Rotation())
                || !Same(currentTransform.Scale(), savedTransform.Scale())
                || !Same(currentMaterial.Color(), savedMaterial.Color())
                || currentMaterial.Ambient() != savedMaterial.Ambient()
                || currentMaterial.Diffuse() != savedMaterial.Diffuse()
                || currentMaterial.Specular() != savedMaterial.Specular()
                || currentMaterial.Shininess() != savedMaterial.Shininess()
                || currentMaterial.Reflective() != savedMaterial.Reflective()
                || currentMaterial.Transparency() != savedMaterial.Transparency()
                || currentMaterial.RefractiveIndex() != savedMaterial.RefractiveIndex()
                || currentMaterial.PbrEnabled() != savedMaterial.PbrEnabled()
                || currentMaterial.Metallic() != savedMaterial.Metallic()
                || currentMaterial.Roughness() != savedMaterial.Roughness()
                || currentMaterial.Pattern().Enabled() != savedMaterial.Pattern().Enabled()
                || currentMaterial.Pattern().Noise() != savedMaterial.Pattern().Noise()
                || currentMaterial.Pattern().Type() != savedMaterial.Pattern().Type()
                || !Same(currentMaterial.Pattern().A(), savedMaterial.Pattern().A())
                || !Same(currentMaterial.Pattern().B(), savedMaterial.Pattern().B())
                || !Same(currentMaterial.Pattern().GetTransform().Position(), savedMaterial.Pattern().GetTransform().Position())
                || !Same(currentMaterial.Pattern().GetTransform().Rotation(), savedMaterial.Pattern().GetTransform().Rotation())
                || !Same(currentMaterial.Pattern().GetTransform().Scale(), savedMaterial.Pattern().GetTransform().Scale())
                || current.radius_ != saved.radius_
                || !Same(current.planeSize_, saved.planeSize_)
                || current.modelPath_ != saved.modelPath_
                || current.partIndex_ != saved.partIndex_
                // 不可变部件在快照间共享，只有来源不同才比较顶点。
                || ((!current.geometry_ || current.geometry_ != saved.geometry_)
                    && (current.MeshPositions() != saved.MeshPositions()
                        || current.MeshNormals() != saved.MeshNormals()
                        || current.MeshIndices() != saved.MeshIndices())))
            {
                return false;
            }
        }

        return true;
    }

    std::string Scene::NextName(ObjectType type) const
    {
        const std::string prefix = ObjectTypeName(type);
        for (std::size_t index = 1;; ++index)
        {
            const std::string candidate = prefix + " " + std::to_string(index);
            const auto found = std::ranges::find_if(objects_, [&](const auto& object)
            {
                return object.Name() == candidate;
            });
            if (found == objects_.end())
            {
                return candidate;
            }
        }
    }

    const std::vector<SceneObject>& Scene::Objects() const { return objects_; }

    SceneObject* Scene::Find(std::uint64_t id)
    {
        for (SceneObject& object : objects_)
        {
            if (object.id_ == id)
            {
                return &object;
            }
        }
        return nullptr;
    }

    const SceneObject* Scene::Find(std::uint64_t id) const
    {
        for (const SceneObject& object : objects_)
        {
            if (object.id_ == id)
            {
                return &object;
            }
        }
        return nullptr;
    }

    bool Scene::Rename(std::uint64_t id, const std::string& name)
    {
        if (name.empty())
        {
            return false;
        }

        auto* object = Find(id);
        if (!object)
        {
            return false;
        }

        for (const auto& other : objects_)
        {
            if (other.Id() != id && other.Name() == name)
            {
                return false;
            }
        }

        object->Name() = name;
        return true;
    }

    std::uint64_t Scene::SelectedId() const { return selectedId_; }

    void Scene::Select(std::uint64_t id)
    {
        selectedId_ = Find(id) != nullptr ? id : 0;
        lightSelected_ = false;
    }

    bool Scene::LightSelected() const { return lightSelected_; }

    void Scene::SelectLight()
    {
        selectedId_ = 0;
        lightSelected_ = true;
    }

    void Scene::ClearSelection()
    {
        selectedId_ = 0;
        lightSelected_ = false;
    }

    PointLight& Scene::Light() { return light_; }
    const PointLight& Scene::Light() const { return light_; }

    const char* ObjectTypeName(ObjectType type)
    {
        if (type == ObjectType::Sphere)
        {
            return "Sphere";
        }
        if (type == ObjectType::Plane)
        {
            return "Plane";
        }
        return type == ObjectType::Cube ? "Cube" : "Mesh";
    }

    const char* PatternTypeName(PatternType type)
    {
        switch (type)
        {
        case PatternType::Stripe: return "stripe";
        case PatternType::Gradient: return "gradient";
        case PatternType::Ring: return "ring";
        case PatternType::Checkers: return "checkers";
        }
        return "stripe";
    }
}
