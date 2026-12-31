#define NOMINMAX
#define GLFW_INCLUDE_NONE
#include "Rhi.h"
#include "SceneYaml.h"
#include "ObjLoader.h"
#include "ShaderFiles.h"
#include <filesystem>
#include <iterator>
#include <glm/gtc/matrix_transform.hpp>
#include <fstream>
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <array>
#include <chrono>
#include <algorithm>
#include <string>
using namespace scene_editor;
constexpr int kWidth = 960;
constexpr int kHeight = 720;
constexpr int kShadowDifference = 20;
using Pixels = std::vector<unsigned char>;
void Check(bool value, const char* message)
{
    if (!value)
    {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}
Pixels Render(IViewportBackend& backend, const Scene& scene, const Camera& camera)
{
    backend.Render(scene, camera);
    Pixels pixels(kWidth * kHeight * 4);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(backend.Texture()));
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    Check(glGetError() == GL_NO_ERROR, "GPU errors");
    return pixels;
}
void Save(const std::string& name, const Pixels& pixels)
{
    FILE* file = std::fopen(name.c_str(), "wb");
    Check(file != nullptr, "Image file");
    std::fprintf(file, "P6\n%d %d\n255\n", kWidth, kHeight);
    for (int y = kHeight - 1; y >= 0; --y)
    {
        for (int x = 0; x < kWidth; ++x)
        {
            std::fwrite(pixels.data() + (y * kWidth + x) * 4, 1, 3, file);
        }
    }
    std::fclose(file);
}
int Center(const Pixels& pixels)
{
    return pixels[(kHeight / 2 * kWidth + kWidth / 2) * 4];
}
// 仅统计镜面本身，隔离主视图局部光照与捕获通道的变化。
void CheckReflection(IViewportBackend& backend, Scene scene, const Camera& camera,
    std::uint64_t mirrorId, const std::string& name)
{
    auto& material = scene.Find(mirrorId)->Material();
    material.Reflective() = 1.0f;
    material.Ambient() = material.Diffuse() = material.Specular() = 0.0f;
    const auto shadow = Render(backend, scene, camera);
    scene.Light().RasterShadows() = false;
    const auto lit = Render(backend, scene, camera);
    int changed = 0;
    constexpr int kPixelStep = 2;
    for (int y = 0; y < kHeight; y += kPixelStep)
    {
        for (int x = 0; x < kWidth; x += kPixelStep)
        {
            std::uint64_t picked = 0;
            if (!backend.Pick(scene, camera, {x + 0.5f, kHeight - y - 0.5f},
                {0,0}, {kWidth,kHeight}, picked) || picked != mirrorId)
            {
                continue;
            }
            const auto offset = (y * kWidth + x) * 4;
            if (shadow[offset] != lit[offset])
            {
                ++changed;
            }
        }
    }
    std::printf("%s shadow changes %d mirror samples\n", name.c_str(), changed);
    Check(changed > 0, "Reflection capture receives shadows");
    Save(name + ".ppm", shadow);
    Save(name + "-lit.ppm", lit);
}

#if defined(_DEBUG)
// 只修改探针 exe 旁的副本，失败编译必须保留旧画面。
void CheckReload(IViewportBackend& backend, const Scene& scene,
    const Camera& camera, bool dx12)
{
    const auto path = shader_files::Path(dx12 ? L"DX12/Raster.hlsl" : L"OpenGL/Shadow.frag");
    std::ifstream input(path, std::ios::binary);
    const std::string original(std::istreambuf_iterator<char>(input), {});
    input.close();
    const auto baseline = Render(backend, scene, camera);
    const auto write = [&](const std::string& text)
    {
        std::ofstream file(path, std::ios::binary);
        file << text;
        file.close();
        static int revision = 0;
        std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now()
            + std::chrono::seconds(++revision));
    };
    write(original + "\ninvalid shader syntax\n");
    const auto failed = Render(backend, scene, camera);
    write(original);
    Check(failed == baseline, "Failed reload keeps old pipeline");
    Check(Render(backend, scene, camera) == baseline, "Reload recovery");
    std::string changed = original;
    const std::string expression = dx12
        ? "return length(input.worldPosition - uLightPosition.xyz) / uShadow.y;"
        : "gl_FragDepth = length(vWorldPosition - uLight) / uShadowFar;";
    const auto position = changed.find(expression);
    Check(position != std::string::npos, "Shadow source expression");
    changed.replace(position, expression.size(), dx12 ? "return 1.0;" : "gl_FragDepth = 1.0;");
    write(changed);
    const auto reloaded = Render(backend, scene, camera);
    write(original);
    Check(reloaded != baseline, "Successful reload changes shadow output");
    Check(Render(backend, scene, camera) == baseline, "Restored shader invalidates cache");
    std::puts("Shader reload failure, recovery and cache invalidation passed");
}
#endif

// 用同步完成时间比较缓存帧和更新帧，不作为跨机器性能结论。
void Benchmark(IViewportBackend& backend, Scene scene, const Camera& camera)
{
    constexpr int kFrames = 12;
    const auto measure = [&](bool update)
    {
        const auto start = std::chrono::steady_clock::now();
        for (int frame = 0; frame < kFrames; ++frame)
        {
            if (update)
            {
                scene.Light().Position().x += 0.01f;
            }
            backend.Render(scene, camera);
            glFinish();
        }
        return std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count() / kFrames;
    };
    backend.Render(scene, camera);
    glFinish();
    const auto cached = measure(false);
    const auto updated = measure(true);
    std::printf("Cached %.3f ms, updated %.3f ms\n", cached, updated);
}

// 凸立方体的受光面不应自阴影；排除轮廓和面边界后检查条纹。
void CheckShadowBias(IViewportBackend& backend, const std::string& name)
{
    Scene scene;
    Camera camera;
    auto& cube = scene.Add(ObjectType::Cube);
    cube.GetTransform().Position() = {1.5f, 1, 0};
    cube.GetTransform().Rotation().y = 20;
    cube.Material().Specular() = 0;
    scene.ClearSelection();
    scene.Light().Position() = {-3, 6, 3};
    camera.Position() = {4.5f, 3, 5.5f};
    camera.Target() = cube.GetTransform().Position();
    const auto shadow = Render(backend, scene, camera);
    scene.Light().RasterShadows() = false;
    const auto lit = Render(backend, scene, camera);
    Save(name + "-self-shadow.ppm", shadow);
    Save(name + "-self-lit.ppm", lit);

    constexpr int kEdgeRadius = 3;
    constexpr int kColorTolerance = 3;
    constexpr int kMaxBadPixels = 20;
    int bad = 0;
    int maximum = 0;
    for (int y = kEdgeRadius; y < kHeight - kEdgeRadius; ++y)
    {
        for (int x = kEdgeRadius; x < kWidth - kEdgeRadius; ++x)
        {
            const int offset = (y * kWidth + x) * 4;
            bool interior = true;
            for (int dy = -kEdgeRadius; dy <= kEdgeRadius; dy += kEdgeRadius)
            {
                for (int dx = -kEdgeRadius; dx <= kEdgeRadius; dx += kEdgeRadius)
                {
                    const int neighbor = ((y + dy) * kWidth + x + dx) * 4;
                    interior &= std::abs(int(lit[offset]) - int(lit[neighbor])) <= kColorTolerance;
                }
            }
            if (!interior) { continue; }
            const int delta = int(lit[offset]) - int(shadow[offset]);
            maximum = std::max(maximum, delta);
            if (delta > kColorTolerance) { ++bad; }
        }
    }
    std::printf("%s self-shadow bad pixels %d, max delta %d\n", name.c_str(), bad, maximum);
    std::fflush(stdout);
    Check(bad <= kMaxBadPixels, "Convex face self-shadow stripes");
}

// 以射线阴影为参照，检查掠射角下接触阴影内部的漏光。
void CheckShadowContact(IViewportBackend& backend, const std::string& name)
{
    auto ray = CreateRayBackend(RenderBackend::OpenGL);
    std::string error;
    Check(ray->Init(error), error.c_str());
    ray->Resize(kWidth, kHeight);
    constexpr float kGroundColor = 0.8f;
    constexpr float kAmbient = 0.1f;
    constexpr int kInteriorRadius = 3;
    constexpr int kColorTolerance = 2;
    constexpr int kLeakTolerance = 8;
    constexpr int kMaxLeaks = 30;
    constexpr float kContactWidth = 0.2f;
    const int shadowColor = int(std::round(std::pow(kGroundColor * kAmbient, 1.0f / 2.2f) * 255));
    for (const float height : {1.0f, 0.2f})
    {
        Scene scene;
        Camera camera;
        auto& ground = scene.Add(ObjectType::Plane);
        ground.PlaneSize() = {18, 18};
        ground.Color() = glm::vec3(kGroundColor);
        ground.Material().Specular() = 0;
        const auto groundId = ground.Id();
        auto& cube = scene.Add(ObjectType::Cube);
        cube.GetTransform().Position().y = height;
        cube.GetTransform().Scale() = {1, height, 1};
        cube.GetTransform().Rotation().y = 20;
        cube.Color() = {0.7f, 0.35f, 0.15f};
        cube.Material().Specular() = 0;
        scene.ClearSelection();
        scene.Light().Position() = {-3, 1.25f, 3};
        camera.Position() = {4.5f, 3, 6};
        camera.Target() = {0, 0.5f, 0};
        const auto inverseProjection = glm::inverse(camera.Projection(float(kWidth) / kHeight));
        const auto inverseView = glm::inverse(camera.View());
        const auto inverseCube = glm::inverse(cube.GetTransform().Matrix());
        const auto raster = Render(backend, scene, camera);
        const auto reference = Render(*ray, scene, camera);
        const auto label = name + "-contact-" + std::to_string(int(height * 100));
        Save(label + ".ppm", raster);
        Save(label + "-ray.ppm", reference);
        int leaks = 0;
        for (int y = kInteriorRadius; y < kHeight - kInteriorRadius; ++y)
        {
            for (int x = kInteriorRadius; x < kWidth - kInteriorRadius; ++x)
            {
                const int offset = (y * kWidth + x) * 4;
                if (std::abs(int(reference[offset]) - shadowColor) > kColorTolerance
                    || int(raster[offset]) <= shadowColor + kLeakTolerance) { continue; }
                bool interior = true;
                for (int dy = -kInteriorRadius; dy <= kInteriorRadius; dy += kInteriorRadius)
                {
                    for (int dx = -kInteriorRadius; dx <= kInteriorRadius; dx += kInteriorRadius)
                    {
                        const int neighbor = ((y + dy) * kWidth + x + dx) * 4;
                        interior &= std::abs(int(reference[neighbor]) - shadowColor) <= kColorTolerance;
                    }
                }
                if (!interior) { continue; }
                const auto nearPoint = inverseProjection * glm::vec4(
                    (x + 0.5f) * 2.0f / kWidth - 1.0f, (y + 0.5f) * 2.0f / kHeight - 1.0f, -1, 1);
                const auto direction = glm::mat3(inverseView) * glm::vec3(nearPoint) / nearPoint.w;
                const auto point = camera.Position() - direction * (camera.Position().y / direction.y);
                const auto local = glm::vec3(inverseCube * glm::vec4(point, 1));
                const auto edge = glm::max(glm::abs(glm::vec2(local.x, local.z)) - 1.0f, glm::vec2(0));
                // 只测接触带，远处 PCF 软边不等同于硬阴影漏光。
                if (glm::length(edge) > kContactWidth) { continue; }
                std::uint64_t picked = 0;
                if (backend.Pick(scene, camera, {x + 0.5f, kHeight - y - 0.5f},
                    {0, 0}, {kWidth, kHeight}, picked) && picked == groundId) { ++leaks; }
            }
        }
        std::printf("%s contact shadow leaks %d\n", label.c_str(), leaks);
        std::fflush(stdout);
        Check(leaks <= kMaxLeaks, "Grazing contact shadow detached");
    }
    ray->Shutdown();
}

int main(int argc, char** argv)
{
    Check(argc == 2, "Expected repository root");
    const std::string root = argv[1];
    Check(glfwInit() != 0, "GLFW");
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    auto* window = glfwCreateWindow(64, 64, "Shadow validation", nullptr, nullptr);
    Check(window != nullptr, "Window");
    glfwMakeContextCurrent(window);
    glfwSwapInterval(0);
    Check(gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress)) != 0, "GL loader");
    std::printf("GPU %s\n", glGetString(GL_RENDERER));
    constexpr glm::vec3 axes[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    constexpr glm::vec3 rotations[] = {{0,0,-90},{0,0,90},{0,0,0},{180,0,0},{90,0,0},{-90,0,0}};
    for (const auto api : {RenderBackend::OpenGL, RenderBackend::Dx12Raster, RenderBackend::VulkanCompute})
    {
        auto backend = CreateRasterBackend(api);
        const std::string name = api == RenderBackend::OpenGL ? "gl"
            : api == RenderBackend::Dx12Raster ? "dx12" : "vulkan";
        std::string error;
        std::printf("Initializing %s\n", name.c_str()); std::fflush(stdout);
        const bool initialized = backend->Init(error);
        Check(initialized, error.c_str());
        backend->Resize(kWidth, kHeight);
        CheckShadowBias(*backend, name);
        CheckShadowContact(*backend, name);
        for (int face = 0; face < 6; ++face)
        {
            Scene scene;
            Camera camera;
            scene.Light().Position() = {0,0,0};
            auto& floor = scene.Add(ObjectType::Plane);
            floor.PlaneSize() = {8,8};
            floor.GetTransform().Position() = axes[face] * 4.0f;
            floor.GetTransform().Rotation() = rotations[face];
            floor.Material().Specular() = 0.0f;
            auto& blocker = scene.Add(ObjectType::Sphere);
            blocker.Radius() = 0.5f;
            blocker.GetTransform().Position() = axes[face] * 2.0f;
            const auto blockerId = blocker.Id();
            camera.Position() = axes[face] * 3.0f;
            camera.Target() = axes[face] * 4.0f;
            camera.Up() = face == 2 || face == 3 ? glm::vec3(0,0,1) : glm::vec3(0,1,0);
            const auto shadow = Render(*backend, scene, camera);
            scene.Light().RasterShadows() = false;
            const auto lit = Render(*backend, scene, camera);
            std::printf("%s face %d center shadow %d lit %d\n", name.c_str(), face, Center(shadow), Center(lit));
            std::fflush(stdout);
            Save(name + "-face-" + std::to_string(face) + ".ppm", shadow);
            Check(Center(shadow) + kShadowDifference < Center(lit), "Six-face shadow");
            scene.Light().RasterShadows() = true;
            Check(Render(*backend, scene, camera) == shadow, "Cache reuse after toggle");
            scene.Find(blockerId)->Material().Transparency() = 1.0f;
            Check(Center(Render(*backend, scene, camera)) == Center(lit), "Transparent caster excluded");
            scene.Find(blockerId)->Material().Transparency() = 0.0f;
            scene.Find(blockerId)->Visible() = false;
            Check(Center(Render(*backend, scene, camera)) == Center(lit), "Hidden caster excluded");
        }
        Scene scene;
        Camera camera;
        scene.Light().Position() = {-3,6,3};
        camera.Position() = {7,6,10};
        camera.Target() = {0,0.5f,0};
        auto& floor = scene.Add(ObjectType::Plane);
        floor.PlaneSize() = {14,14};
        floor.Color() = {0.8f,0.8f,0.8f};
        floor.Material().Specular() = 0.0f;
        auto& sphere = scene.Add(ObjectType::Sphere);
        sphere.GetTransform().Position() = {-1.5f,1,0};
        sphere.Color() = {0.3f,0.7f,0.4f};
        auto& cube = scene.Add(ObjectType::Cube);
        cube.GetTransform().Position() = {1.5f,1,0};
        cube.GetTransform().Rotation().y = 20;
        cube.Color() = {0.7f,0.35f,0.15f};
        scene.ClearSelection();
        camera.Resolution() = {kWidth, kHeight};
        const auto shadow = Render(*backend, scene, camera);
        Save(name + "-shadows.ppm", shadow);
        Check(Render(*backend, scene, camera) == shadow, "Static cache stable");
        Check(SceneYaml::Save("validation.yaml", scene, camera, error), error.c_str());
        Benchmark(*backend, scene, camera);
#if defined(_DEBUG)
        if (api != RenderBackend::VulkanCompute)
        {
            CheckReload(*backend, scene, camera, api == RenderBackend::Dx12Raster);
        }
#endif
        // 三种 Raster 后端都必须通过平面反射和动态 Cubemap 检查。
        CheckReflection(*backend, scene, camera, scene.Objects()[1].Id(), (name + "-cube-reflection"));
        auto& wall = scene.Add(ObjectType::Plane);
        wall.GetTransform().Position() = {0,3,-3};
        wall.GetTransform().Rotation() = {90,0,0};
        wall.PlaneSize() = {14,8};
        wall.Material().Specular() = 0;
        scene.Light().Position() = {-3,3,3};
        scene.ClearSelection();
        CheckReflection(*backend, scene, camera, scene.Objects()[0].Id(), (name + "-plane-reflection"));
        scene.Select(wall.Id());
        scene.DeleteSelected();
        scene.Light().Position() = {-3,6,3};
        scene.ClearSelection();

        scene.Light().RasterShadows() = false;
        Save(name + "-no-shadows.ppm", Render(*backend, scene, camera));
        scene.Light().RasterShadows() = true;
        const auto state = scene.Capture();
        scene.Light().RasterShadows() = false;
        Check(!scene.Matches(state), "Shadow option marks scene dirty");
        scene.Restore(state);
        Check(scene.Light().RasterShadows(), "Shadow option snapshot restore");
        Check(SceneYaml::Save(name + ".yaml", scene, camera, error), error.c_str());
        Scene restored;
        Camera restoredCamera;
        Check(SceneYaml::Load(name + ".yaml", restored, restoredCamera, error), error.c_str());
        Check(restored.Light().RasterShadows(), "Shadow YAML enabled roundtrip");
        scene.Light().RasterShadows() = false;
        Check(SceneYaml::Save(name + ".yaml", scene, camera, error), error.c_str());
        Check(SceneYaml::Load(name + ".yaml", restored, restoredCamera, error), error.c_str());
        Check(!restored.Light().RasterShadows(), "Shadow YAML disabled roundtrip");
        scene.Light().RasterShadows() = true;
        scene.Light().Position().x += 3.0f;
        Check(Render(*backend, scene, camera) != shadow, "Moving light invalidates depth");
        scene.Restore(state);
        Check(Render(*backend, scene, camera) == shadow, "Light snapshot restores depth");
        const auto savedId = scene.Objects()[1].Id();
        scene.Find(savedId)->GetTransform().Position().x += 2.0f;
        Check(Render(*backend, scene, camera) != shadow, "Moving caster invalidates depth");
        scene.Restore(state);
        scene.Select(savedId);
        scene.DeleteSelected();
        Check(Render(*backend, scene, camera) != shadow, "Deleted caster invalidates depth");
        scene.Restore(state);
        Check(Render(*backend, scene, camera) == shadow, "Undo restores shadow");
        backend->Resize(kWidth + 1, kHeight + 1);
        backend->Render(scene, camera);
        backend->Resize(kWidth, kHeight);
        Check(Render(*backend, scene, camera) == shadow, "Resize preserves cached depth");
        auto changedCamera = camera;
        changedCamera.Position().x += 1.0f;
        Check(Render(*backend, scene, changedCamera) != shadow, "Camera moves with cached depth");
        Check(Render(*backend, scene, camera) == shadow, "Camera restore");

        // 检查接收面的 PBR、透明度和旧 YAML 默认值。
        auto& receiver = scene.Find(scene.Objects()[0].Id())->Material();
        receiver.PbrEnabled() = true;
        receiver.Metallic() = 0.0f;
        receiver.Roughness() = 0.6f;
        const auto pbr = Render(*backend, scene, camera);
        scene.Light().RasterShadows() = false;
        Check(Render(*backend, scene, camera) != pbr, "PBR shadow");
        scene.Light().RasterShadows() = true;
        receiver.Transparency() = 0.8f;
        const auto transparentReceiver = Render(*backend, scene, camera);
        Save(name + "-transparent-receiver.ppm", transparentReceiver);
        Save(name + "-pbr-reference.ppm", pbr);
        int receiverDelta = 0;
        for (int y = 0; y < kHeight; ++y)
        {
            for (int x = 0; x < kWidth; ++x)
            {
                const int index = (y * kWidth + x) * 4;
                const int delta = std::abs(int(pbr[index]) - int(transparentReceiver[index]));
                if (delta == 0) { continue; }
                std::uint64_t picked = 0;
                // 透明接收面仍应接收阴影；它不再向其他表面投影。
                if (backend->Pick(scene, camera, {x + 0.5f, kHeight - y - 0.5f},
                    {0, 0}, {kWidth, kHeight}, picked) && picked == scene.Objects()[0].Id())
                {
                    bool interior = true;
                    constexpr glm::vec2 offsets[] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}};
                    for (const auto& offset : offsets)
                    {
                        interior &= backend->Pick(scene, camera,
                            glm::vec2(x + 0.5f, kHeight - y - 0.5f) + offset,
                            {0, 0}, {kWidth, kHeight}, picked) && picked == scene.Objects()[0].Id();
                    }
                    if (interior) { receiverDelta = std::max(receiverDelta, delta); }
                }
            }
        }
        std::printf("%s transparent receiver max delta %d\n", name.c_str(), receiverDelta);
        Check(receiverDelta == 0, "Transparent receiver keeps shadows");
        Save(name + "-pbr.ppm", pbr);
        std::ofstream legacy(name + "-legacy.yaml");
        legacy << "light:\n  position: [0, 4, 0]\nobjects: []\n";
        legacy.close();
        Check(SceneYaml::Load(name + "-legacy.yaml", restored, restoredCamera, error), "Old YAML");
        Check(restored.Light().RasterShadows(), "Old YAML defaults on");
        Check(restored.Light().Type() == LightType::Point, "Old YAML defaults to point light");
        Check(restored.RayBounces() == kDefaultBounces, "Old YAML keeps bounce depth");

        const auto legacyState = restored.Capture();
        restored.Light().SetType(LightType::Spot);
        restored.Light().SetDirection({1.0f, 0.0f, 0.0f});
        restored.Light().SetCone(12.0f, 25.0f);
        restored.SetRayBounces(2);
        const auto activeLight = restored.Light();
        Check(!restored.Matches(legacyState), "Lighting settings mark scene dirty");
        Check(SceneYaml::Save(name + "-lighting.yaml", restored, restoredCamera, error), error.c_str());
        restored.Restore(legacyState);
        Check(restored.Matches(legacyState), "Restore light and bounce settings");
        Check(SceneYaml::Load(name + "-lighting.yaml", restored, restoredCamera, error), error.c_str());
        Check(restored.Light() == activeLight && restored.RayBounces() == 2, "Lighting YAML roundtrip");
        Check(SceneYaml::Load(root + "/SceneEditor/gltf_scene.yaml", restored, restoredCamera, error), "Load model scene");
        Save(name + "-gltf.ppm", Render(*backend, restored, restoredCamera));

        // 从不同几何生成阴影，并覆盖 Cubemap 接缝方向。
        const auto parts = model::Load(root + "/SceneEditor/models/cube.gltf");
        ObjMeshData obj;
        Check(LoadObj(root + "/SceneEditor/models/cube.obj", obj, error), "OBJ test model");
        constexpr glm::vec3 directions[] = {{1,1,0}, {-1,1,0}, {0,1,1}, {1,0,1}};
        for (const auto& raw : directions)
        {
            const auto axis = glm::normalize(raw);
            Scene seam;
            Camera seamCamera;
            seam.Light().Position() = {0,0,0};
            auto& plane = seam.Add(ObjectType::Plane);
            plane.PlaneSize() = {8,8};
            const auto rotateAxis = glm::normalize(glm::cross(glm::vec3(0,1,0), axis));
            const auto model = glm::translate(glm::mat4(1), axis * 4.0f)
                * glm::rotate(glm::mat4(1), std::acos(glm::dot(glm::vec3(0,1,0), axis)), rotateAxis);
            Check(plane.GetTransform().SetMatrix(model), "Seam receiver transform");
            plane.Material().Specular() = 0;
            auto& caster = seam.Add(ObjectType::Sphere);
            caster.GetTransform().Position() = axis * 2.0f;
            caster.Radius() = 0.5f;
            seamCamera.Position() = axis * 3.0f;
            seamCamera.Target() = axis * 4.0f;
            const auto seamShadow = Render(*backend, seam, seamCamera);
            seam.Light().RasterShadows() = false;
            const auto seamLit = Render(*backend, seam, seamCamera);
            Check(Center(seamShadow) + kShadowDifference < Center(seamLit), "Cubemap seam shadow");
        }
        for (int type = 0; type < 4; ++type)
        {
            Scene meshScene;
            Camera meshCamera;
            meshScene.Light().Position() = {0,0,0};
            auto& plane = meshScene.Add(ObjectType::Plane);
            plane.GetTransform().Position().y = 4;
            plane.PlaneSize() = {8,8};
            plane.Material().Specular() = 0;
            auto& caster = meshScene.Add(type == 0 ? ObjectType::Cube
                : type == 1 ? ObjectType::Plane : ObjectType::Mesh);
            if (type == 2)
            {
                caster.SetObj(root + "/SceneEditor/models/cube.obj", obj);
            }
            if (type == 3)
            {
                caster.SetPart(root + "/SceneEditor/models/cube.gltf", 0, parts);
            }
            caster.GetTransform().Position() = {0,2,0};
            caster.GetTransform().Scale() = {0.4f,0.4f,0.4f};
            caster.PlaneSize() = {2,2};
            meshScene.ClearSelection();
            meshCamera.Position() = {0,3,0};
            meshCamera.Target() = {0,4,0};
            meshCamera.Up() = {0,0,1};
            const auto blocked = Render(*backend, meshScene, meshCamera);
            meshScene.Light().RasterShadows() = false;
            const auto clear = Render(*backend, meshScene, meshCamera);
            Check(Center(blocked) + kShadowDifference < Center(clear), "Cube Plane OBJ glTF shadow");
            Save(name + "-caster-" + std::to_string(type) + ".ppm", blocked);
        }
        backend->Shutdown();
    }
    // 同一 YAML 验证四条光追路径与光栅开关隔离。
    Scene validation;
    Camera validationCamera;
    std::string error;
    Check(SceneYaml::Load("validation.yaml", validation, validationCamera, error), error.c_str());
    for (const auto api : {RenderBackend::OpenGL, RenderBackend::Dx12RayTracing,
        RenderBackend::VulkanCompute, RenderBackend::VulkanRayTracing})
    {
        auto backend = CreateRayBackend(api);
        Check(backend->Init(error), error.c_str());
        backend->Resize(kWidth, kHeight);
        const auto image = Render(*backend, validation, validationCamera);
        const char* name = api == RenderBackend::OpenGL ? "glsl.ppm"
            : api == RenderBackend::Dx12RayTracing ? "dxr.ppm"
            : api == RenderBackend::VulkanCompute ? "vulkan-compute.ppm" : "vulkan-rt.ppm";
        Save(name, image);
        validation.Light().RasterShadows() = false;
        Check(Render(*backend, validation, validationCamera) == image, "Raster toggle leaves ray tracing unchanged");
        validation.Light().RasterShadows() = true;
        backend->Shutdown();
    }
    glfwDestroyWindow(window);
    glfwTerminate();
    std::puts("All shadow checks passed");
}
