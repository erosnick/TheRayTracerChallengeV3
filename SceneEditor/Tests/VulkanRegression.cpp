#include "VulkanRegression.h"
#include "Rhi.h"
#include "SceneYaml.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr int kWidth = 320;
        constexpr int kHeight = 240;
        constexpr std::uint8_t kOpaqueAlpha = 255;
        constexpr double kRayTolerance = 0.25;
        constexpr std::size_t kMinChanged = 50;
        using Pixels = std::vector<std::uint8_t>;

        void Require(bool value, const std::string& message)
        {
            if (!value) { throw std::runtime_error(message); }
        }

        Pixels Frame(IViewportBackend& renderer, const Scene& scene, const Camera& camera)
        {
            renderer.Render(scene, camera);
            glFinish();
            Pixels pixels(kWidth * kHeight * 4);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(renderer.Texture()));
            glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            glBindTexture(GL_TEXTURE_2D, 0);
            Require(glGetError() == GL_NO_ERROR, "Display texture read failed");
            return pixels;
        }

        void SaveFrame(const std::filesystem::path& path, const Pixels& pixels)
        {
            std::ofstream output(path, std::ios::binary);
            output << "P6\n" << kWidth << ' ' << kHeight << "\n255\n";
            // UI 纹理自下而上，PPM 按顶行优先写入。
            for (int y = kHeight - 1; y >= 0; --y)
            {
                for (int x = 0; x < kWidth; ++x)
                {
                    const auto offset = (y * kWidth + x) * 4;
                    output.write(reinterpret_cast<const char*>(pixels.data() + offset), 3);
                }
            }
            Require(output.good(), "Cannot write test image " + path.string());
        }

        double Difference(const Pixels& left, const Pixels& right)
        {
            double sum = 0.0;
            for (std::size_t index = 0; index < left.size(); index += 4)
            {
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    sum += std::abs(int(left[index + channel]) - int(right[index + channel]));
                }
            }
            return sum / (kWidth * kHeight * 3);
        }

        void RequireChange(const Pixels& left, const Pixels& right, const char* name)
        {
            std::size_t changed = 0;
            for (std::size_t index = 0; index < left.size(); index += 4)
            {
                const int delta = std::abs(int(left[index]) - int(right[index]))
                    + std::abs(int(left[index + 1]) - int(right[index + 1]))
                    + std::abs(int(left[index + 2]) - int(right[index + 2]));
                if (delta > 3) { ++changed; }
            }
            std::cout << name << " changed pixels " << changed << '\n';
            Require(changed >= kMinChanged, std::string(name) + " did not update");
        }

        void CheckOpaqueAlpha(const Pixels& pixels, const char* name)
        {
            for (std::size_t index = 3; index < pixels.size(); index += 4)
            {
                Require(pixels[index] == kOpaqueAlpha,
                    std::string(name) + " changed background alpha");
            }
        }

        Pixels CheckRays(IViewportBackend& hardware, IViewportBackend& compute,
            const Scene& scene, const Camera& camera, const std::filesystem::path& folder,
            const std::string& name)
        {
            const auto result = Frame(hardware, scene, camera);
            const auto reference = Frame(compute, scene, camera);
            const double error = Difference(result, reference);
            std::cout << name << " RT/Compute RGB MAE " << error << '\n';
            Require(error <= kRayTolerance, name + " RT/Compute mismatch");
            SaveFrame(folder / (name + "-rt.ppm"), result);
            SaveFrame(folder / (name + "-compute.ppm"), reference);
            return result;
        }

        Scene LoadScene(const char* path, Camera& camera)
        {
            Scene scene;
            std::string error;
            Require(SceneYaml::Load(path, scene, camera, error), error);
            scene.ClearSelection();
            return scene;
        }

        void CheckIblBackground(const std::filesystem::path& folder)
        {
            Scene scene;
            Camera camera;
            auto& environment = scene.GetEnvironment();
            Require(environment.Enabled() && environment.Background(), "New scene HDRI disabled");
            camera.Position() = {3.0f, 6.0f, 8.0f};
            camera.Target() = {0.0f, 1.0f, 0.0f};
            environment.Rotation() = glm::radians(90.0f);

            const auto draw = [&](RenderBackend backend, bool rayTrace, const char* name)
            {
                auto renderer = rayTrace ? CreateRayBackend(backend) : CreateRasterBackend(backend);
                std::string error;
                Require(renderer->Init(error), error);
                renderer->Resize(kWidth, kHeight);
                auto pixels = Frame(*renderer, scene, camera);
                SaveFrame(folder / name, pixels);
                return pixels;
            };

            std::string error;
            const auto yamlPath = folder / "ibl-empty.yaml";
            Require(SceneYaml::Save(yamlPath, scene, camera, error), error);
            Scene restored;
            Camera restoredView;
            Require(SceneYaml::Load(yamlPath, restored, restoredView, error), error);
            Require(restored.GetEnvironment() == environment, "Default HDRI YAML round-trip failed");

            const auto reference = draw(RenderBackend::OpenGL, true, "ibl-glsl.ppm");
            environment.Enabled() = false;
            const auto disabled = draw(RenderBackend::OpenGL, true, "ibl-disabled.ppm");
            RequireChange(reference, disabled, "IBL switch");
            environment.Enabled() = true;
            // 网格只覆盖少量像素。分别检查画面两半，捕捉取景失真和蓝色底面。
            const auto check = [&](const Pixels& pixels, const char* name)
            {
                constexpr int kChannelTolerance = 2;
                constexpr double kMinMatch = 0.70;
                for (const int start : {0, kHeight / 2})
                {
                    int matches = 0;
                    for (int y = start; y < start + kHeight / 2; ++y)
                    {
                        for (int x = 0; x < kWidth; ++x)
                        {
                            const auto i = (y * kWidth + x) * 4;
                            if (std::max({std::abs(int(pixels[i]) - int(reference[i])),
                                    std::abs(int(pixels[i + 1]) - int(reference[i + 1])),
                                    std::abs(int(pixels[i + 2]) - int(reference[i + 2]))})
                                    <= kChannelTolerance)
                            {
                                ++matches;
                            }
                        }
                    }
                    const double ratio = double(matches) / (kWidth * (kHeight / 2));
                    std::cout << name << (start == 0 ? " lower " : " upper ") << ratio << '\n';
                    Require(ratio >= kMinMatch, std::string(name) + " HDRI framing or grid mismatch");
                }
            };

            check(draw(RenderBackend::OpenGL, false, "ibl-opengl.ppm"), "OpenGL");
            check(draw(RenderBackend::Dx12RayTracing, false, "ibl-dx12.ppm"), "DX12");
            const auto dxr = draw(RenderBackend::Dx12RayTracing, true, "ibl-dxr.ppm");
            const auto errorToGlsl = Difference(dxr, reference);
            std::cout << "Empty scene DXR/GLSL RGB MAE " << errorToGlsl << '\n';
            Require(errorToGlsl < kRayTolerance, "DXR empty HDRI mismatch");
            const auto vulkanRaster = draw(RenderBackend::VulkanCompute, false, "ibl-vulkan-raster.ppm");
            CheckOpaqueAlpha(vulkanRaster, "Vulkan Raster");
            check(vulkanRaster, "Vulkan Raster");
            check(draw(RenderBackend::VulkanCompute, true, "ibl-vulkan-compute.ppm"), "Vulkan Compute");
            check(draw(RenderBackend::VulkanRayTracing, true, "ibl-vulkan-rt.ppm"), "Vulkan RT");
        }

        void CheckBlends(IViewportBackend& dxr, IViewportBackend& compute,
            const std::filesystem::path& folder)
        {
            constexpr float ambient = 0.2f;
            constexpr float glassIor = 1.52f;
            constexpr float gamma = 2.2f;
            constexpr glm::vec3 baseColor(0.25f, 0.35f, 0.45f);
            constexpr glm::vec3 background(kCornflowerBlue[0], kCornflowerBlue[1], kCornflowerBlue[2]);
            constexpr float weights[] = {0.0f, 0.5f, 1.0f};
            constexpr int centerOffset = (kHeight / 2 * kWidth + kWidth / 2) * 4;
            Scene scene;
            scene.GetEnvironment().Enabled() = false;
            auto& plane = scene.Add(ObjectType::Plane);
            plane.PlaneSize() = {12.0f, 12.0f};
            auto& material = plane.Material();
            material.Color() = baseColor;
            material.Ambient() = ambient;
            material.Diffuse() = 0.0f;
            material.Specular() = 0.0f;
            material.RefractiveIndex() = glassIor;
            // 光源放在平面背面，隔离直接光照，仅测试表面与背景的混合。
            scene.Light().Position() = {0.0f, -6.0f, 0.0f};
            scene.ClearSelection();
            Camera camera;
            camera.Position() = {0.0f, 3.0f, 5.0f};
            camera.Target() = glm::vec3(0.0f);
            const auto forward = glm::normalize(camera.Target() - camera.Position());
            const auto right = glm::normalize(glm::cross(forward, camera.Up()));
            const auto up = glm::cross(right, forward);
            const float halfWidth = std::tan(glm::radians(camera.Fov()) * 0.5f);
            const float halfHeight = halfWidth * kHeight / kWidth;
            const auto direction = glm::normalize(forward + right * (halfWidth / kWidth)
                + up * (halfHeight / kHeight));
            const float ratio = (1.0f - glassIor) / (1.0f + glassIor);
            const float fresnel = ratio * ratio + (1.0f - ratio * ratio)
                * std::pow(1.0f + direction.y, 5.0f);

            for (const bool pbr : {false, true})
            {
                material.PbrEnabled() = pbr;
                for (const float reflective : weights)
                {
                    material.Reflective() = reflective;
                    for (const float transparent : weights)
                    {
                        material.Transparency() = transparent;
                        const auto result = Frame(dxr, scene, camera);
                        const auto reference = Frame(compute, scene, camera);
                        const auto name = std::string(pbr ? "pbr" : "phong")
                            + "-r" + std::to_string(int(reflective * 100))
                            + "-t" + std::to_string(int(transparent * 100));
                        const double error = Difference(result, reference);
                        std::cout << name << " DXR/GL RGB MAE " << error << '\n';
                        Require(error <= kRayTolerance, name + " blend mismatch");

                        const bool useFresnel = reflective > 0.0f && transparent > 0.0f;
                        const float optical = reflective * (useFresnel ? fresnel : 1.0f)
                            + transparent * (useFresnel ? 1.0f - fresnel : 1.0f);
                        const float surface = pbr ? std::max(0.0f, 1.0f - optical) : 1.0f;
                        const auto linear = baseColor * (ambient * surface) + background * optical;
                        for (int channel = 0; channel < 3; ++channel)
                        {
                            const float expected = std::pow(std::clamp(linear[channel], 0.0f, 1.0f),
                                1.0f / gamma) * 255.0f;
                            Require(std::abs(result[centerOffset + channel] - expected) <= 1.0f,
                                name + " analytic blend mismatch");
                        }
                        SaveFrame(folder / (name + "-dxr.ppm"), result);
                        SaveFrame(folder / (name + "-gl.ppm"), reference);
                    }
                }
            }

            // 对向镜面至少完成六次表面着色，检测递归深度不一致。
            Scene mirrors;
            for (const float y : {-1.0f, 1.0f})
            {
                auto& mirror = mirrors.Add(ObjectType::Plane);
                mirror.PlaneSize() = {200.0f, 200.0f};
                mirror.GetTransform().Position().y = y;
                mirror.Material() = material;
                mirror.Material().PbrEnabled() = false;
                mirror.Material().Reflective() = 1.0f;
                mirror.Material().Transparency() = 0.0f;
            }
            mirrors.ClearSelection();
            camera.Position() = glm::vec3(0.0f);
            camera.Target() = {0.0f, -1.0f, -1.0f};
            CheckRays(dxr, compute, mirrors, camera, folder, "mirror-depth");

            // 同折射率隔离介质切换，仅检查多分支路径是否被累计数量截断。
            for (const auto& object : mirrors.Objects())
            {
                auto& surface = mirrors.Find(object.Id())->Material();
                surface.Transparency() = 1.0f;
                surface.RefractiveIndex() = 1.0f;
            }
            const auto surface = mirrors.Objects().front().Material();
            auto& layer = mirrors.Add(ObjectType::Plane);
            layer.PlaneSize() = {200.0f, 200.0f};
            layer.GetTransform().Position().y = -2.0f;
            layer.Material() = surface;
            mirrors.ClearSelection();
            camera.Target() = {0.0f, -1.0f, -5.0f};
            camera.Fov() = 15.0f;
            CheckRays(dxr, compute, mirrors, camera, folder, "branch-count");
        }

        void CheckCubeFaces(IViewportBackend& raster, IViewportBackend& hardware,
            const std::filesystem::path& folder)
        {
            constexpr glm::vec3 directions[] = {
                {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}
            };
            constexpr glm::vec3 colors[] = {
                {1,0,0}, {0,1,0}, {0,0,1}, {1,1,0}, {1,0,1}, {0,1,1}
            };
            constexpr float roomExtent = 6.0f;
            constexpr float cameraDistance = 4.0f;
            constexpr int centerOffset = (kHeight / 2 * kWidth + kWidth / 2) * 4;
            Scene scene;
            scene.GetEnvironment().Enabled() = false;
            scene.Add(ObjectType::Sphere).Material().Reflective() = 1.0f;
            scene.Find(scene.Objects()[0].Id())->Material().Ambient() = 0.0f;
            scene.Find(scene.Objects()[0].Id())->Material().Diffuse() = 0.0f;
            scene.Find(scene.Objects()[0].Id())->Material().Specular() = 0.0f;
            // 六面各用一种纯色，中心反射颜色可直接验证面顺序和上下方向。
            for (std::size_t face = 0; face < std::size(directions); ++face)
            {
                auto& wall = scene.Add(ObjectType::Plane);
                wall.PlaneSize() = glm::vec2(roomExtent * 2.0f);
                wall.GetTransform().Position() = directions[face] * roomExtent;
                if (face < 2) { wall.GetTransform().Rotation().z = 90.0f; }
                if (face >= 4) { wall.GetTransform().Rotation().x = 90.0f; }
                wall.Color() = colors[face];
                wall.Material().Ambient() = 1.0f;
                wall.Material().Diffuse() = 0.0f;
                wall.Material().Specular() = 0.0f;
            }
            scene.ClearSelection();
            Camera camera;
            camera.Target() = glm::vec3(0.0f);
            for (std::size_t face = 0; face < std::size(directions); ++face)
            {
                camera.Position() = directions[face] * cameraDistance;
                camera.Up() = face == 2 || face == 3 ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
                const auto captured = Frame(raster, scene, camera);
                const auto traced = Frame(hardware, scene, camera);
                for (int channel = 0; channel < 3; ++channel)
                {
                    const int expected = static_cast<int>(colors[face][channel] * 255.0f);
                    Require(std::abs(int(captured[centerOffset + channel]) - expected) <= 1,
                        "Cubemap face direction mismatch " + std::to_string(face));
                    Require(std::abs(int(traced[centerOffset + channel]) - expected) <= 1,
                        "RT room reference mismatch " + std::to_string(face));
                }
                SaveFrame(folder / ("cubeface-" + std::to_string(face) + ".ppm"), captured);
            }
            std::cout << "Six Cubemap face directions passed\n";
        }

        void CheckRaster(IViewportBackend& raster, const std::filesystem::path& folder)
        {
            Camera camera;
            auto scene = LoadScene("SceneEditor/Tests/VulkanFeatures.yaml", camera);
            const auto initial = Frame(raster, scene, camera);
            SaveFrame(folder / "raster-all.ppm", initial);
            const auto saved = scene.Capture();
            for (const auto& object : scene.Objects())
            {
                scene.Find(object.Id())->Material().Reflective() = 0.0f;
            }
            const auto plain = Frame(raster, scene, camera);
            const auto noReflection = scene.Capture();
            SaveFrame(folder / "raster-no-reflection.ppm", plain);

            // 分别开启反射，排除直接光照变化对测试的影响。
            for (const auto type : {ObjectType::Plane, ObjectType::Sphere})
            {
                scene.Restore(noReflection);
                for (const auto& object : scene.Objects())
                {
                    if (object.Type() != type) { continue; }
                    scene.Find(object.Id())->Material().Reflective() = 1.0f;
                    break;
                }
                const char* name = type == ObjectType::Plane ? "plane-reflection" : "dynamic-cubemap";
                const auto reflected = Frame(raster, scene, camera);
                RequireChange(plain, reflected, name);
                SaveFrame(folder / (std::string(name) + ".ppm"), reflected);
                auto* source = scene.Find(scene.Objects()[2].Id());
                source->GetTransform().Position().z += 3.0f;
                const auto updated = Frame(raster, scene, camera);
                SaveFrame(folder / (std::string(name) + "-moved.ppm"), updated);
                scene.Restore(noReflection);
                scene.Find(scene.Objects()[2].Id())->GetTransform().Position().z += 3.0f;
                const auto movedPlain = Frame(raster, scene, camera);
                auto isolated = updated;
                // 屏蔽直接可见几何和阴影变化，只检查反射接收面内的更新。
                for (std::size_t index = 0; index < plain.size(); index += 4)
                {
                    if (std::equal(plain.begin() + index, plain.begin() + index + 3,
                            movedPlain.begin() + index)) { continue; }
                    std::copy_n(reflected.begin() + index, 4, isolated.begin() + index);
                }
                RequireChange(reflected, isolated, name);
            }

            scene.Restore(saved);
            auto* source = scene.Find(scene.Objects()[2].Id());
            source->GetTransform().Position().z += 3.0f;
            const auto moved = Frame(raster, scene, camera);
            RequireChange(initial, moved, "raster-transform");
            SaveFrame(folder / "raster-moved.ppm", moved);
            scene.Restore(saved);
            Require(initial == Frame(raster, scene, camera), "Raster capture restore mismatch");

            // 透明度在光栅主通道中不参与着色，仅停止该物体写入阴影图。
            Scene shadows;
            auto& ground = shadows.Add(ObjectType::Plane);
            ground.GetTransform().Position().y = -1.0f;
            ground.PlaneSize() = {12.0f, 12.0f};
            ground.Material().Specular() = 0.0f;
            auto& caster = shadows.Add(ObjectType::Cube);
            caster.Material().Specular() = 0.0f;
            shadows.ClearSelection();
            shadows.Light().Position() = {-3.0f, 6.0f, 4.0f};
            const auto shadowed = Frame(raster, shadows, camera);
            caster.Material().Transparency() = 1.0f;
            const auto unshadowed = Frame(raster, shadows, camera);
            RequireChange(shadowed, unshadowed, "point-shadow");
            Require(Difference(shadowed, unshadowed) > 0.1, "Shadow difference too small");
            SaveFrame(folder / "raster-shadow.ppm", shadowed);
            SaveFrame(folder / "raster-no-shadow.ppm", unshadowed);

            scene = Scene{};
            Frame(raster, scene, camera);
            scene = LoadScene("SceneEditor/gltf_scene.yaml", camera);
            Frame(raster, scene, camera);
            scene = LoadScene("SceneEditor/obj_scene.yaml", camera);
            Frame(raster, scene, camera);
        }
    }

    int RunVulkanTests(const char* outputPath, bool iblOnly)
    {
        Require(glfwInit() == GLFW_TRUE, "GLFW initialization failed");
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        auto* window = glfwCreateWindow(kWidth, kHeight, "Vulkan regression", nullptr, nullptr);
        if (!window)
        {
            glfwTerminate();
            std::cerr << "Test context creation failed\n";
            return 1;
        }
        glfwMakeContextCurrent(window);
        const auto close = [&]() { glfwDestroyWindow(window); glfwTerminate(); };
        if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress)))
        {
            close();
            return 1;
        }

        try
        {
            const std::filesystem::path folder(outputPath);
            std::filesystem::create_directories(folder);
            if (iblOnly)
            {
                CheckIblBackground(folder);
                close();
                return 0;
            }

            auto hardware = CreateRayBackend(RenderBackend::VulkanRayTracing);
            auto compute = CreateRayBackend(RenderBackend::VulkanCompute);
            auto raster = CreateRasterBackend(RenderBackend::VulkanCompute);
            std::string error;
            for (auto* renderer : {hardware.get(), compute.get(), raster.get()})
            {
                Require(renderer->Init(error), error);
                renderer->Resize(kWidth / 2, kHeight / 2);
                renderer->Resize(kWidth, kHeight);
            }

            Camera camera;
            for (const auto* path : {"SceneEditor/cornell_box.yaml", "SceneEditor/pbr_presets.yaml",
                     "SceneEditor/obj_scene.yaml", "SceneEditor/gltf_scene.yaml"})
            {
                const auto scene = LoadScene(path, camera);
                CheckRays(*hardware, *compute, scene, camera, folder, std::filesystem::path(path).stem().string());
            }

            auto scene = LoadScene("SceneEditor/Tests/VulkanFeatures.yaml", camera);
            const auto saved = scene.Capture();
            const auto initial = CheckRays(*hardware, *compute, scene, camera, folder, "features");
            Require(initial == Frame(*hardware, scene, camera), "Cached RT scene changed");
            auto* object = scene.Find(scene.Objects()[2].Id());
            const auto objectId = object->Id();
            object->GetTransform().Position() += glm::vec3(1.0f, 0.2f, 1.5f);
            object->GetTransform().Scale() = {-0.8f, 1.3f, 0.6f};
            object->GetTransform().Rotation().y += 25.0f;
            RequireChange(initial, CheckRays(*hardware, *compute, scene, camera, folder, "transform"), "rt-transform");
            scene.Find(objectId)->Visible() = false;
            CheckRays(*hardware, *compute, scene, camera, folder, "hidden");
            scene.Restore(saved);
            scene.Light().Position() = {4.0f, 7.0f, -2.0f};
            RequireChange(initial, CheckRays(*hardware, *compute, scene, camera, folder, "light"), "rt-light");
            scene.Restore(saved);
            auto* glass = scene.Find(scene.Objects()[1].Id());
            glass->Material().PbrEnabled() = false;
            glass->Material().Reflective() = 0.1f;
            glass->Material().Transparency() = 1.0f;
            glass->Material().RefractiveIndex() = 1.52f;
            glass->Material().Ambient() = 0.0f;
            glass->Material().Diffuse() = 0.0f;
            const auto transparent = CheckRays(*hardware, *compute, scene, camera, folder, "refraction");
            glass->Material().Transparency() = 0.0f;
            RequireChange(transparent, CheckRays(*hardware, *compute, scene, camera, folder, "opaque"), "refraction");
            scene.Restore(saved);
            for (const auto type : {PatternType::Stripe, PatternType::Gradient, PatternType::Ring, PatternType::Checkers})
            {
                auto& pattern = scene.Find(scene.Objects()[1].Id())->Material().Pattern();
                pattern.Enabled() = true;
                pattern.Type() = type;
                pattern.Noise().enabled() = true;
                pattern.GetTransform().Scale() = {0.3f, 0.6f, 0.4f};
                CheckRays(*hardware, *compute, scene, camera, folder, "perlin-" + std::to_string(int(type)));
            }
            scene.Restore(saved);
            scene.Select(objectId);
            scene.DeleteSelected();
            CheckRays(*hardware, *compute, scene, camera, folder, "deleted");
            scene = Scene{};
            const auto empty = CheckRays(*hardware, *compute, scene, camera, folder, "empty");
            RequireChange(initial, empty, "rt-new-scene");
            scene.Restore(saved);
            Require(initial == Frame(*hardware, scene, camera), "RT scene reload mismatch");
            CheckRaster(*raster, folder);
            CheckCubeFaces(*raster, *hardware, folder);
            auto dxr = CreateRayBackend(RenderBackend::Dx12RayTracing);
            auto gl = CreateRayBackend(RenderBackend::OpenGL);
            for (auto* renderer : {dxr.get(), gl.get()})
            {
                Require(renderer->Init(error), error);
                renderer->Resize(kWidth, kHeight);
            }
            CheckBlends(*dxr, *gl, folder);
            scene = LoadScene("SceneEditor/Tests/VulkanFeatures.yaml", camera);
            CheckRays(*dxr, *gl, scene, camera, folder, "dxr-features");
            for (auto* renderer : {dxr.get(), gl.get()}) { renderer->Shutdown(); }
            for (auto* renderer : {hardware.get(), compute.get(), raster.get()}) { renderer->Shutdown(); }
            std::cout << "Vulkan regression passed\n";
        }
        catch (const std::exception& exception)
        {
            std::cerr << exception.what() << '\n';
            close();
            return 1;
        }
        close();
        return 0;
    }
}
