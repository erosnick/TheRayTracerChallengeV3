#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <utility>

#define GLM_ENABLE_EXPERIMENTAL
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>

#include "EditorApp.h"
#include "ObjLoader.h"

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <glad/gl.h>
#include <glm/exponential.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>

#include "MaterialPresets.h"
#include "SceneYaml.h"
#include "RenderLog.h"
#include <glm/gtx/quaternion.hpp>

namespace scene_editor
{
    namespace
    {
        constexpr int kWindowWidth = 1280;
        constexpr int kWindowHeight = 720;
        constexpr float kBaseFontSize = 16.0f;
        constexpr char kWindowTitle[] = "Ray Tracer Scene Editor";
        constexpr char kDirtyWindowTitle[] = "* Ray Tracer Scene Editor";
        constexpr float kMinViewportSize = 2.0f;
        constexpr float kDragStep = 0.05f;
        constexpr float kFineStep = 0.01f;
        constexpr float kMaxSize = 1000.0f;
        constexpr auto kClamp = ImGuiSliderFlags_AlwaysClamp;
        // Screen-space handles remain pickable when the camera lies on an axis plane.
        constexpr auto kScaleTool = ImGuizmo::SCALEU;
        constexpr char kScene[] = "Scene";
        constexpr char kViewport[] = "Viewport";
        constexpr char kRayTraceViewport[] = "Ray Trace";
        constexpr char kInspector[] = "Inspector";
        constexpr char kConsole[] = "Console";
        constexpr std::size_t kConsoleLimit = 512;
        constexpr float kConsoleFraction = 0.32f;
        constexpr glm::vec3 kLightAxis(0.0f, -1.0f, 0.0f);
        constexpr char kUnsavedPopup[] = "Unsaved changes";
        constexpr char kDeletePopup[] = "Delete object?";
        constexpr std::size_t kHistoryLimit = 50;
        constexpr float kZoomDistance = 0.5f;
        constexpr char kFpsFormat[] = "%s  |  %.1f FPS";
        constexpr float kFpsOverlayMargin = 8.0f;
        constexpr float kFpsOverlayPadding = 5.0f;
        constexpr float kFpsOverlayRounding = 4.0f;
        constexpr ImU32 kFpsOverlayBackground = IM_COL32(0, 0, 0, 160);
        constexpr float kLightMarkerRadius = 7.0f;
        constexpr float kLightPickRadius = 12.0f;
        constexpr ImU32 kLightMarkerColor = IM_COL32(255, 224, 96, 230);
        constexpr ImU32 kLightSelectedColor = IM_COL32(255, 153, 32, 255);
        constexpr float kVisibilityIconRadius = 7.0f;
        constexpr ImU32 kVisibilityIconColor = IM_COL32(150, 220, 220, 255);
        constexpr ImU32 kHiddenIconColor = IM_COL32(120, 130, 145, 220);

        struct Palette
        {
            const char* name;
            std::array<ImU32, 8> colors;
        };

        constexpr ImU32 Rgb(int red, int green, int blue)
        {
            return IM_COL32(red, green, blue, 255);
        }

        constexpr Palette kPalettes[] = {
            {"Soft", {
                Rgb(240, 143, 133), Rgb(243, 180, 115), Rgb(237, 208, 116), Rgb(163, 206, 138),
                Rgb(99, 196, 179), Rgb(120, 182, 230), Rgb(170, 154, 227), Rgb(228, 147, 182)
            }},
            {"Cool", {
                Rgb(135, 200, 172), Rgb(97, 186, 186), Rgb(115, 198, 219), Rgb(120, 170, 220),
                Rgb(137, 146, 205), Rgb(169, 160, 207), Rgb(184, 182, 209), Rgb(166, 187, 201)
            }},
            {"Vivid", {
                Rgb(243, 94, 103), Rgb(255, 145, 60), Rgb(247, 197, 52), Rgb(144, 200, 76),
                Rgb(32, 186, 158), Rgb(66, 143, 238), Rgb(154, 105, 223), Rgb(236, 100, 160)
            }}
        };

        void DrawSwatches(const Palette& palette)
        {
            constexpr float firstCenter = 58.0f;
            constexpr float pitch = 11.0f;
            constexpr float radius = 4.5f;
            float x = ImGui::GetItemRectMin().x + firstCenter;
            const float y = ImGui::GetItemRectMin().y + ImGui::GetItemRectSize().y * 0.5f;
            auto* draw = ImGui::GetWindowDrawList();
            for (const auto color : palette.colors)
            {
                draw->AddCircleFilled({x, y}, radius, ImGui::GetColorU32(color));
                x += pitch;
            }
        }

        bool VisibilityButton(bool visible)
        {
            const float size = ImGui::GetFrameHeight();
            const bool clicked = ImGui::InvisibleButton("##visibility", {size, size});
            const auto min = ImGui::GetItemRectMin();
            const auto max = ImGui::GetItemRectMax();
            const ImVec2 center{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};
            const ImU32 color = visible ? kVisibilityIconColor : kHiddenIconColor;
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddEllipse(center, {kVisibilityIconRadius, kVisibilityIconRadius * 0.58f},
                             color, 0.0f, 0, 1.5f);
            if (visible)
            {
                draw->AddCircleFilled(center, 2.2f, color);
            }
            else
            {
                draw->AddLine({center.x - 7.0f, center.y - 7.0f},
                              {center.x + 7.0f, center.y + 7.0f}, color, 1.5f);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(visible ? "Hide object" : "Show object");
            }
            return clicked;
        }

        void DrawFps(const ImVec2& origin, const char* path)
        {
            char label[64]{};
            std::snprintf(label, std::size(label), kFpsFormat, path, ImGui::GetIO().Framerate);
            const ImVec2 textSize = ImGui::CalcTextSize(label);
            const ImVec2 min{origin.x + kFpsOverlayMargin, origin.y + kFpsOverlayMargin};
            const ImVec2 max{min.x + textSize.x + kFpsOverlayPadding * 2,
                             min.y + textSize.y + kFpsOverlayPadding * 2};
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(min, max, kFpsOverlayBackground, kFpsOverlayRounding);
            draw->AddText({min.x + kFpsOverlayPadding, min.y + kFpsOverlayPadding},
                          ImGui::GetColorU32(ImGuiCol_Text), label);
        }

        void SetupStyle()
        {
            auto& io = ImGui::GetIO();
            auto& style = ImGui::GetStyle();
            wchar_t folder[MAX_PATH]{};
            if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_FONTS, nullptr, SHGFP_TYPE_CURRENT, folder)))
            {
                const auto font = std::filesystem::path(folder) / L"msyh.ttc";
                if (std::filesystem::exists(font))
                {
                    const auto utf8 = font.u8string();
                    io.Fonts->AddFontFromFileTTF(reinterpret_cast<const char*>(utf8.c_str()), 16.0f);
                }
            }
            style.WindowPadding = {12, 10};
            style.FramePadding = {8, 5};
            style.ItemSpacing = {7, 6};
            style.FrameRounding = 4;
            style.TabRounding = 4;
            style.GrabRounding = 3;
            style.ScrollbarSize = 10;
            style.WindowMenuButtonPosition = ImGuiDir_None;

            auto* colors = style.Colors;
            colors[ImGuiCol_WindowBg] = {0.105f, 0.119f, 0.145f, 1};
            colors[ImGuiCol_TitleBg] = {0.076f, 0.087f, 0.107f, 1};
            colors[ImGuiCol_TitleBgActive] = colors[ImGuiCol_TitleBg];
            colors[ImGuiCol_TabSelected] = colors[ImGuiCol_WindowBg];
            colors[ImGuiCol_TabDimmedSelected] = colors[ImGuiCol_WindowBg];
            colors[ImGuiCol_FrameBg] = {0.165f, 0.19f, 0.225f, 1};
            colors[ImGuiCol_Button] = {0.19f, 0.23f, 0.28f, 1};
            colors[ImGuiCol_ButtonHovered] = {0.23f, 0.36f, 0.45f, 1};
            colors[ImGuiCol_Header] = {0.12f, 0.33f, 0.39f, 1};
            colors[ImGuiCol_CheckMark] = {0.29f, 0.83f, 0.84f, 1};
            colors[ImGuiCol_TabSelectedOverline] = colors[ImGuiCol_CheckMark];
            colors[ImGuiCol_TextDisabled] = {0.61f, 0.67f, 0.74f, 1};
        }

        void ToolButton(const char* label, ImGuizmo::OPERATION tool, ImGuizmo::OPERATION& active)
        {
            ImGui::SameLine();
            const auto color = active == tool ? ImGuiCol_Header : ImGuiCol_Button;
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(color));
            if (ImGui::Button(label))
            {
                active = tool;
            }
            ImGui::PopStyleColor();
        }

        float Axis(ImGuiKey positive, ImGuiKey negative)
        {
            return float(ImGui::IsKeyDown(positive)) - float(ImGui::IsKeyDown(negative));
        }
    }

    bool EditorApp::Init(std::string& error)
    {
        if (!glfwInit())
        {
            error = "GLFW 初始化失败";
            return false;
        }

        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        window_ = glfwCreateWindow(kWindowWidth, kWindowHeight, kWindowTitle, nullptr, nullptr);
        if (window_ == nullptr)
        {
            error = "窗口创建失败";
            glfwTerminate();
            return false;
        }
        glfwSetWindowSizeLimits(window_, 1024, 600, GLFW_DONT_CARE, GLFW_DONT_CARE);
        glfwMakeContextCurrent(window_);
        glfwSwapInterval(1);

        if (gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress)) == 0)
        {
            error = "GLAD 加载 OpenGL 函数失败";
            Shutdown();
            return false;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.ConfigDpiScaleFonts = true;
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();
        SetupStyle();
        baseStyle_ = ImGui::GetStyle();
        UpdateDpiScale();
        if (!ImGui_ImplGlfw_InitForOpenGL(window_, true) || !ImGui_ImplOpenGL3_Init("#version 450 core"))
        {
            error = "ImGui OpenGL 后端初始化失败";
            Shutdown();
            return false;
        }

        renderErrorSink = [this](const std::string& message)
        {
            // 持续失败的帧只记录一次，清空日志或切换后端后可再次报告。
            if (renderErrors_.insert(message).second)
            {
                Log(message, true);
            }
        };
        Log(std::string("OpenGL context ") + reinterpret_cast<const char*>(glGetString(GL_VERSION)));
        if (!SelectBackend(RenderBackend::OpenGL, error))
        {
            Shutdown();
            return false;
        }

        return true;
    }

    int EditorApp::Run()
    {
        while (!glfwWindowShouldClose(window_))
        {
            if (glfwGetWindowAttrib(window_, GLFW_ICONIFIED))
            {
                glfwWaitEvents();
                continue;
            }
            glfwPollEvents();
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            UpdateDpiScale();
            ImGui::NewFrame();
            ImGuizmo::BeginFrame();

            if (glfwWindowShouldClose(window_))
            {
                glfwSetWindowShouldClose(window_, GLFW_FALSE);
                closeRequested_ = true;
            }

            DrawUi();

            ImGui::Render();
            int displayWidth = 0;
            int displayHeight = 0;
            glfwGetFramebufferSize(window_, &displayWidth, &displayHeight);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, displayWidth, displayHeight);
            glClearColor(0.06f, 0.07f, 0.09f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(window_);
        }
        return 0;
    }

    void EditorApp::Shutdown()
    {
        renderErrorSink = {};
        if (ImGui::GetCurrentContext())
        {
            if (rasterBackend_)
            {
                rasterBackend_->Shutdown();
                rasterBackend_.reset();
            }
            if (rayBackend_)
            {
                rayBackend_->Shutdown();
                rayBackend_.reset();
            }
            if (ImGui::GetIO().BackendRendererUserData)
            {
                ImGui_ImplOpenGL3_Shutdown();
            }
            if (ImGui::GetIO().BackendPlatformUserData)
            {
                ImGui_ImplGlfw_Shutdown();
            }
            ImGui::DestroyContext();
        }
        if (window_ != nullptr)
        {
            glfwDestroyWindow(window_);
            window_ = nullptr;
        }
        glfwTerminate();
    }

    bool EditorApp::SelectBackend(RenderBackend backend, std::string& error)
    {
        auto raster = CreateRasterBackend(backend);
        auto ray = CreateRayBackend(backend);
        const auto name = std::string(RenderBackendName(backend));
        const bool rasterReady = raster->Init(error);
        if (!rasterReady || !ray->Init(error))
        {
            error = name + (rasterReady ? " ray tracing - " : " raster - ") + error;
            raster->Shutdown();
            ray->Shutdown();
            return false;
        }

        if (rasterBackend_)
        {
            rasterBackend_->Shutdown();
        }
        if (rayBackend_)
        {
            rayBackend_->Shutdown();
        }
        rasterBackend_ = std::move(raster);
        rayBackend_ = std::move(ray);
        backend_ = backend;
        renderErrors_.clear();
        SetStatus(name + " initialized");
        return true;
    }

    void EditorApp::DrawUi()
    {
        HandleShortcuts();

        const bool dirty = IsDirty();
        if (dirty != titleDirty_)
        {
            glfwSetWindowTitle(window_, dirty ? kDirtyWindowTitle : kWindowTitle);
            titleDirty_ = dirty;
        }

        // A drag can finish outside the viewport or while its tab is hidden.
        if (flying_ && !ImGui::IsMouseDown(ImGuiMouseButton_Right))
        {
            flying_ = false;
            glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        }
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);
        constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar
            | ImGuiWindowFlags_NoCollapse
            | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoBringToFrontOnFocus
            | ImGuiWindowFlags_NoNavFocus
            | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar
            | ImGuiWindowFlags_MenuBar;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("EditorDockSpace", nullptr, hostFlags);
        ImGui::PopStyleVar();

        if (closeRequested_)
        {
            closeRequested_ = false;
            AskClose();
        }

        if (ImGui::BeginMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::MenuItem("New Scene"))
                {
                    AskNewScene();
                }
                if (ImGui::MenuItem("Open Scene"))
                {
                    AskOpenScene();
                }
                if (ImGui::MenuItem("Save", "Ctrl+S"))
                {
                    SaveScene();
                }
                if (ImGui::MenuItem("Save As", "Ctrl+Shift+S"))
                {
                    SceneFile(true);
                }
                ImGui::Separator();
                if (ImGui::BeginMenu("Import"))
                {
                    if (ImGui::MenuItem("OBJ..."))
                    {
                        ObjFile();
                    }
                    if (ImGui::MenuItem("glTF..."))
                    {
                        GltfFile();
                    }
                    ImGui::EndMenu();
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }

        DrawToolbar();
        DrawUnsavedPopup();
        const ImGuiID dockId = ImGui::GetID("EditorDockSpaceId");
        auto size = ImGui::GetContentRegionAvail();
        size.y -= ImGui::GetTextLineHeightWithSpacing();
        SetupDock(dockId, size);
        ImGui::DockSpace(dockId, size);
        ImGui::TextDisabled("RMB  Look     WASD  Fly     Q / E  Down / Up     Wheel  Zoom     RMB + Wheel  Speed  %.2f", camera_.Speed());
        ImGui::SameLine(0, 30);
        ImGui::TextUnformatted(status_.c_str());
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", status_.c_str());
        }
        ImGui::End();

        DrawScenePanel();
        DrawViewport();
        DrawRayTraceViewport();
        if (ImGuizmo::IsUsingAny() && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            ImGuizmo::Enable(false);
            ImGuizmo::Enable(true);
        }
        if (gizmoEditing_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            FinishEdit();
            gizmoEditing_ = false;
        }

        DrawInspector();
        DrawConsole();
        DrawDeletePopup();
    }

    void EditorApp::UpdateDpiScale()
    {
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        glfwGetWindowContentScale(window_, &scaleX, &scaleY);
        const float scale = std::max(scaleX, scaleY);
        if (scale <= 0.0f || scale == dpiScale_)
        {
            return;
        }

        auto& style = ImGui::GetStyle();
        style = baseStyle_;
        style.ScaleAllSizes(scale);
        dpiScale_ = scale;
    }

    void EditorApp::SetupDock(ImGuiID dockId, const ImVec2& size)
    {
        if (dockReady_ || size.x <= 0 || size.y <= 0)
        {
            return;
        }

        constexpr float sceneWidth = 218;
        constexpr float inspectorWidth = 320;
        ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockId, size);

        ImGuiID center = dockId;
        const auto bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down,
            kConsoleFraction, nullptr, &center);
        ImGui::DockBuilderDockWindow(kConsole, bottom);
        const auto left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, sceneWidth / size.x, nullptr, &center);
        const auto right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right,
            inspectorWidth / (size.x - sceneWidth), nullptr, &center);
        ImGui::DockBuilderDockWindow(kScene, left);
        ImGui::DockBuilderDockWindow(kInspector, right);
        ImGuiID rayTrace = 0;
        ImGuiID viewport = 0;
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.5f, &rayTrace, &viewport);
        ImGui::DockBuilderDockWindow(kViewport, viewport);
        ImGui::DockBuilderDockWindow(kRayTraceViewport, rayTrace);
        ImGui::DockBuilderFinish(dockId);
        dockReady_ = true;
    }

    void EditorApp::DrawToolbar()
    {
        ImGui::BeginDisabled(undo_.empty());
        if (ImGui::Button("Undo"))
        {
            Undo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redo_.empty());
        if (ImGui::Button("Redo"))
        {
            Redo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 12);

        if (IsDirty())
        {
            ImGui::TextColored({1.0f, 0.75f, 0.25f, 1.0f}, "*");
            ImGui::SetItemTooltip("Unsaved changes");
            ImGui::SameLine();
        }

        if (ImGui::Button("New Scene"))
        {
            AskNewScene();
        }
        ImGui::SameLine();
        if (ImGui::Button("Open Scene"))
        {
            AskOpenScene();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save"))
        {
            SaveScene();
        }
        ImGui::SameLine();
        if (ImGui::Button("Save As"))
        {
            SceneFile(true);
        }

        constexpr float gap = 24.0f;
        ImGui::SameLine(0, gap);
        if (ImGui::Button("+ Sphere"))
        {
            AddObject(ObjectType::Sphere);
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Plane"))
        {
            AddObject(ObjectType::Plane);
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Cube"))
        {
            AddObject(ObjectType::Cube);
        }
        ImGui::SameLine();
        if (ImGui::Button("+ OBJ"))
        {
            ObjFile();
        }
        ImGui::SameLine();
        if (ImGui::Button("+ glTF"))
        {
            GltfFile();
        }

        ImGui::SameLine();
        DrawPalette();

        ImGui::SameLine(0, gap);
        ImGui::SetNextItemWidth(180.0f);
        if (ImGui::BeginCombo("##RenderBackend", RenderBackendName(backend_)))
        {
            for (const auto backend : {RenderBackend::OpenGL,
                                       RenderBackend::Dx12Raster,
                                       RenderBackend::Dx12RayTracing,
                                       RenderBackend::VulkanCompute,
                                       RenderBackend::VulkanRayTracing})
            {
                const bool selected = backend == backend_;
                if (ImGui::Selectable(RenderBackendName(backend), selected))
                {
                    if (!selected)
                    {
                        std::string error;
                        if (!SelectBackend(backend, error))
                        {
                            SetStatus(error, true);
                        }
                    }
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Select the raster and ray tracing RHI backends.");

        // Wrap the gizmo controls together on narrow windows.
        constexpr float gizmoWidth = 375.0f;
        const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (rightEdge - ImGui::GetItemRectMax().x >= gap + gizmoWidth)
        {
            ImGui::SameLine(0, gap);
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Gizmo");
        ImGui::BeginDisabled(flying_ || ImGuizmo::IsUsingAny());
        ToolButton("Move", ImGuizmo::TRANSLATE, gizmoOperation_);
        ImGui::BeginDisabled(scene_.LightSelected() && scene_.Light().Type() == LightType::Point);
        ToolButton("Rotate", ImGuizmo::ROTATE, gizmoOperation_);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(scene_.LightSelected());
        ToolButton("Scale", kScaleTool, gizmoOperation_);
        ImGui::EndDisabled();
        ImGui::SameLine(0, gap);
        const bool scaling = gizmoOperation_ == kScaleTool;
        ImGui::BeginDisabled(scaling);
        if (ImGui::RadioButton("Local", scaling || gizmoMode_ == ImGuizmo::LOCAL))
        {
            gizmoMode_ = ImGuizmo::LOCAL;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("World", !scaling && gizmoMode_ == ImGuizmo::WORLD))
        {
            gizmoMode_ = ImGuizmo::WORLD;
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }

    void EditorApp::DrawPalette()
    {
        ImGui::Checkbox("Random Color", &randomColor_);
        ImGui::SetItemTooltip("Use the palette for new spheres and planes.");
        ImGui::SameLine();
        ImGui::BeginDisabled(!randomColor_);
        constexpr float paletteWidth = 172.0f;
        ImGui::SetNextItemWidth(paletteWidth);
        if (ImGui::BeginCombo("##Palette", kPalettes[palette_].name))
        {
            for (std::size_t i = 0; i < std::size(kPalettes); ++i)
            {
                const auto& palette = kPalettes[i];
                if (ImGui::Selectable(palette.name, i == palette_) && i != palette_)
                {
                    palette_ = i;
                    remainingColors_.clear();
                }
                DrawSwatches(palette);
            }
            ImGui::EndCombo();
        }
        DrawSwatches(kPalettes[palette_]);
        ImGui::EndDisabled();
    }

    void EditorApp::DrawScenePanel()
    {
        ImGui::Begin(kScene);
        ImGui::SeparatorText("Camera");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragInt2("##output", &camera_.Resolution().x, 1, 1, 32768, "%d", kClamp);
        ImGui::SetItemTooltip("Output width and height");
        ImGui::DragFloat("FOV", &camera_.Fov(), 0.25f, 1, 179, "%.1f deg", kClamp);
        if (ImGui::Button("Reset view"))
        {
            camera_.Reset();
            SetStatus("Reset camera");
        }

        int bounces = scene_.RayBounces();
        const auto bounceBefore = scene_.Capture();
        ImGui::TextUnformatted("Ray bounces");
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##RayBounces", &bounces, kMinBounces, kMaxBounces, "%d", kClamp))
        {
            scene_.SetRayBounces(bounces);
        }
        TrackItem(bounceBefore);
        ImGui::SetItemTooltip("Reflection and refraction after the camera ray");

        ImGui::SeparatorText("Light");
        if (ImGui::Selectable(kLightLabels[static_cast<int>(scene_.Light().Type())], scene_.LightSelected()))
        {
            scene_.SelectLight();
            gizmoOperation_ = ImGuizmo::TRANSLATE;
        }
        ImGui::SetNextItemWidth(-1);
        const auto lightBefore = scene_.Capture();
        ImGui::DragFloat3("##light", &scene_.Light().Position().x, kDragStep, 0, 0, "%.2f");
        TrackItem(lightBefore);
        ImGui::SetItemTooltip("Position X / Y / Z");
        ImGui::SetNextItemWidth(-1);
        const auto intensityBefore = scene_.Capture();
        ImGui::ColorEdit3("##intensity", &scene_.Light().Intensity().x, ImGuiColorEditFlags_Float);
        TrackItem(intensityBefore);

        ImGui::SeparatorText("Objects");
        for (const auto& item : scene_.Objects())
        {
            auto* object = scene_.Find(item.Id());
            if (!object)
            {
                continue;
            }

            const auto idLabel = std::to_string(object->Id());
            ImGui::PushID(idLabel.c_str());
            const auto before = scene_.Capture();
            const float iconWidth = ImGui::GetFrameHeight();
            const float rowWidth = std::max(0.0f,
                ImGui::GetContentRegionAvail().x - iconWidth - ImGui::GetStyle().ItemSpacing.x);
            const bool selected = object->Id() == scene_.SelectedId();
            if (object->Id() == renameId_)
            {
                ImGui::SetNextItemWidth(rowWidth);
                if (renameFocus_)
                {
                    ImGui::SetKeyboardFocusHere();
                    renameFocus_ = false;
                }
                const bool submitted = ImGui::InputText("##rename", renameBuffer_.data(),
                    renameBuffer_.size(), ImGuiInputTextFlags_EnterReturnsTrue
                    | ImGuiInputTextFlags_AutoSelectAll);
                if (submitted)
                {
                    CommitRename();
                }
                else if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
                {
                    CancelRename();
                }
            }
            else
            {
                const bool clicked = ImGui::Selectable(object->Name().c_str(), selected, 0,
                                                       {rowWidth, 0.0f});
                if (clicked)
                {
                    CancelRename();
                    scene_.Select(object->Id());
                }
                if (ImGui::IsItemHovered()
                    && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                {
                    scene_.Select(object->Id());
                    BeginRename();
                }
            }
            ImGui::SameLine();
            if (VisibilityButton(object->Visible()))
            {
                object->Visible() = !object->Visible();
                BeginEdit(before);
                FinishEdit();
            }
            ImGui::PopID();
        }
        ImGui::End();
    }

    void EditorApp::DrawViewport()
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool visible = ImGui::Begin(kViewport, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        if (!visible || size.x < kMinViewportSize || size.y < kMinViewportSize)
        {
            ImGui::End();
            return;
        }

        if (!RenderView(rasterBackend_.get(), size, "Raster"))
        {
            ImGui::TextUnformatted("Viewport framebuffer unavailable");
            ImGui::End();
            return;
        }

        ImGui::Image(static_cast<ImTextureID>(rasterBackend_->Texture()), size, {0, 1}, {1, 0});
        const bool hovered = ImGui::IsItemHovered();
        DrawLightMarker(origin, size);
        DrawGizmo(origin, size);
        HandleViewportInput(hovered, origin, size);
        DrawFps(origin, backend_ == RenderBackend::OpenGL ? "OpenGL Raster"
            : backend_ == RenderBackend::VulkanCompute
                || backend_ == RenderBackend::VulkanRayTracing ? "Vulkan Raster" : "DX12 Raster");
        ImGui::End();
    }

    void EditorApp::DrawRayTraceViewport()
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool visible = ImGui::Begin(kRayTraceViewport,
            nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::GetContentRegionAvail();
        if (!visible || size.x < kMinViewportSize || size.y < kMinViewportSize)
        {
            ImGui::End();
            return;
        }

        if (!RenderView(rayBackend_.get(), size, "Ray trace"))
        {
            ImGui::TextUnformatted("Compute output unavailable");
            ImGui::End();
            return;
        }

        ImGui::Image(static_cast<ImTextureID>(rayBackend_->Texture()), size, {0, 1}, {1, 0});
        DrawLightMarker(origin, size);
        DrawFps(origin, backend_ == RenderBackend::Dx12RayTracing ? "DXR"
            : backend_ == RenderBackend::VulkanCompute ? "Vulkan Compute"
            : backend_ == RenderBackend::VulkanRayTracing ? "Vulkan Ray Tracing" : "GLSL Compute");
        ImGui::End();
    }

    bool EditorApp::RenderView(IViewportBackend* backend, const ImVec2& size, const char* name)
    {
        if (!backend)
        {
            return false;
        }

        try
        {
            // Resize 会重建纹理。必须先渲染，再交给 ImGui 采样。
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            backend->Resize(static_cast<int>(size.x * scale.x), static_cast<int>(size.y * scale.y));
            if (!backend->Texture())
            {
                return false;
            }

            backend->Render(scene_, camera_);
            return true;
        }
        catch (const std::exception& error)
        {
            ReportRenderError(std::string(name) + " - " + error.what());
            return false;
        }
    }

    void EditorApp::SetStatus(std::string message, bool error)
    {
        status_ = message;
        Log(std::move(message), error);
    }

    void EditorApp::Log(std::string message, bool error)
    {
        if (console_.size() == kConsoleLimit)
        {
            console_.pop_front();
        }

        console_.push_back({ImGui::GetTime(), std::move(message), error});
    }

    void EditorApp::DrawConsole()
    {
        if (!ImGui::Begin(kConsole))
        {
            ImGui::End();
            return;
        }

        if (ImGui::SmallButton("Clear"))
        {
            console_.clear();
            renderErrors_.clear();
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &consoleScroll_);

        if (ImGui::BeginChild("Log"))
        {
            constexpr ImVec4 kErrorColor(1.0f, 0.48f, 0.42f, 1.0f);
            for (const auto& line : console_)
            {
                ImGui::TextDisabled("[%7.2f]", line.time);
                ImGui::SameLine();
                if (line.error)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
                }
                ImGui::TextUnformatted(line.message.c_str());
                if (line.error)
                {
                    ImGui::PopStyleColor();
                }
            }
            if (consoleScroll_ && !console_.empty())
            {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::EndChild();
        ImGui::End();
    }

    void EditorApp::DrawEnvironment()
    {
        ImGui::SeparatorText("Environment IBL");
        auto& environment = scene_.GetEnvironment();
        const auto environmentBefore = scene_.Capture();
        ImGui::Checkbox("Enabled##Environment", &environment.Enabled());
        TrackItem(environmentBefore);
        ImGui::Checkbox("Show HDRI background", &environment.Background());
        TrackItem(environmentBefore);
        ImGui::DragFloat("Environment intensity", &environment.Intensity(), 0.01f, 0.0f,
            kIblMaxIntensity, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        TrackItem(environmentBefore);
        ImGui::DragFloat("Environment rotation", &environment.Rotation(), 0.01f,
            -6.28318f, 6.28318f, "%.2f rad", ImGuiSliderFlags_AlwaysClamp);
        TrackItem(environmentBefore);
        ImGui::DragFloat("Environment exposure", &environment.Exposure(), 0.01f,
            -kIblMaxExposure, kIblMaxExposure, "%.2f EV", ImGuiSliderFlags_AlwaysClamp);
        TrackItem(environmentBefore);
        if (ImGui::Button("Load HDRI EXR"))
        {
            EnvironmentFile();
        }
        ImGui::TextWrapped("%s", environment.Path().c_str());
    }

    void EditorApp::DrawLight()
    {
        auto& light = scene_.Light();
        int type = static_cast<int>(light.Type());
        const auto typeBefore = scene_.Capture();
        if (ImGui::Combo("Type", &type, kLightLabels, kLightCount))
        {
            FinishEdit();
            BeginEdit(typeBefore);
            light.SetType(static_cast<LightType>(type));
            gizmoOperation_ = light.Type() == LightType::Directional
                ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
            FinishEdit();
            SetStatus(std::string("Light type - ") + kLightLabels[type]);
        }

        ImGui::SeparatorText("Transform");
        const auto positionBefore = scene_.Capture();
        ImGui::DragFloat3("Position", &light.Position().x, kDragStep, 0, 0, "%.2f");
        TrackItem(positionBefore);
        if (light.Type() == LightType::Directional)
        {
            ImGui::SetItemTooltip("Marker position only");
        }
        if (light.Type() != LightType::Point)
        {
            // 通过偏航和俯仰编辑单位方向，无需手动归一化。
            const auto& d = light.Direction();
            const auto directionBefore = scene_.Capture();
            glm::vec2 angles = glm::degrees(glm::vec2(std::atan2(d.x, d.z),
                std::asin(std::clamp(d.y, -1.0f, 1.0f))));
            if (ImGui::DragFloat2("Yaw / Pitch", &angles.x, 0.5f, -180.0f, 180.0f, "%.1f deg", kClamp))
            {
                angles.y = std::clamp(angles.y, -90.0f, 90.0f);
                const auto radians = glm::radians(angles);
                const float horizontal = std::cos(radians.y);
                light.SetDirection({std::sin(radians.x) * horizontal, std::sin(radians.y),
                    std::cos(radians.x) * horizontal});
            }
            TrackItem(directionBefore);
        }

        ImGui::SeparatorText("Light");
        const auto intensityBefore = scene_.Capture();
        ImGui::ColorEdit3("Intensity", &light.Intensity().x, ImGuiColorEditFlags_Float);
        TrackItem(intensityBefore);
        if (light.Type() == LightType::Spot)
        {
            constexpr float kConeStep = 0.25f;
            const auto coneBefore = scene_.Capture();
            float inner = light.InnerCone();
            if (ImGui::DragFloat("Inner cone", &inner, kConeStep, 0.0f, light.OuterCone() - kConeGap,
                "%.1f deg", kClamp))
            {
                light.SetCone(inner, light.OuterCone());
            }
            TrackItem(coneBefore);

            const auto outerBefore = scene_.Capture();
            float outer = light.OuterCone();
            if (ImGui::DragFloat("Outer cone", &outer, kConeStep, light.InnerCone() + kConeGap,
                kMaxOuterCone, "%.1f deg", kClamp))
            {
                light.SetCone(light.InnerCone(), outer);
            }
            TrackItem(outerBefore);
        }

        const auto shadowBefore = scene_.Capture();
        ImGui::Checkbox("Raster Shadows", &light.RasterShadows());
        TrackItem(shadowBefore);
    }

    void EditorApp::DrawInspector()
    {
        ImGui::Begin(kInspector);
        if (scene_.LightSelected())
        {
            DrawLight();
            DrawEnvironment();
            ImGui::End();
            return;
        }

        auto* object = scene_.Find(scene_.SelectedId());
        if (!object)
        {
            ImGui::TextDisabled("No selection");
            ImGui::TextWrapped("Add a sphere, plane or cube, or select an object or light.");
            DrawEnvironment();
            ImGui::End();
            return;
        }

        const auto before = scene_.Capture();
        ImGui::TextUnformatted(object->Name().c_str());
        ImGui::TextDisabled("%s %llu", ObjectTypeName(object->Type()), object->Id());
        const auto visibilityBefore = scene_.Capture();
        ImGui::Checkbox("Visible", &object->Visible());
        TrackItem(visibilityBefore);
        ImGui::SeparatorText("Transform");
        auto& transform = object->GetTransform();
        ImGui::DragFloat3("Position", &transform.Position().x, kDragStep, 0, 0, "%.2f");
        TrackItem(before);
        ImGui::DragFloat3("Rotation", &transform.Rotation().x, 0.5f, 0, 0, "%.1f");
        TrackItem(before);
        ImGui::DragFloat3("Scale", &transform.Scale().x, kFineStep, kMinScale, kMaxSize, "%.3f", kClamp);
        TrackItem(before);
        if (object->Type() == ObjectType::Sphere)
        {
            ImGui::DragFloat("Radius", &object->Radius(), kFineStep, kMinScale, kMaxSize, "%.3f", kClamp);
        }
        else if (object->Type() == ObjectType::Plane)
        {
            ImGui::DragFloat2("Size X / Z", &object->PlaneSize().x, kDragStep, kMinScale, kMaxSize, "%.2f", kClamp);
        }
        else
        {
            ImGui::TextDisabled("Model: %s", object->ModelPath().c_str());
        }

        ImGui::SeparatorText("Material");
        auto& material = object->Material();
        // 从当前参数识别预设，撤销和加载场景时无需单独恢复选项。
        const auto* active = std::ranges::find_if(kMaterialPresets, [&](const auto& preset)
        {
            return preset.Matches(material);
        });
        const char* preview = active != std::end(kMaterialPresets)
            ? active->Name() : material.PbrEnabled() ? "Custom" : "Select preset";
        if (ImGui::BeginCombo("PBR preset", preview))
        {
            for (const auto& preset : kMaterialPresets)
            {
                const bool selected = &preset == active;
                const bool clicked = ImGui::Selectable(preset.Name(), selected);
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
                if (!clicked || selected)
                {
                    continue;
                }

                // 每次应用整个预设只记录一次撤销。
                FinishEdit();
                BeginEdit();
                preset.Apply(material);
                FinishEdit();
            }
            ImGui::EndCombo();
        }

        ImGui::ColorEdit3("Color", &material.Color().x);
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.53f);
        ImGui::DragFloat("Ambient", &material.Ambient(), kFineStep, 0, 1, "%.2f", kClamp);
        ImGui::DragFloat("Diffuse", &material.Diffuse(), kFineStep, 0, 1, "%.2f", kClamp);
        ImGui::DragFloat("Specular", &material.Specular(), kFineStep, 0, 1, "%.2f", kClamp);
        ImGui::DragFloat("Shininess", &material.Shininess(), 1, 0, 1000, "%.1f", kClamp);
        ImGui::Checkbox("PBR", &material.PbrEnabled());
        TrackItem(before);
        if (material.PbrEnabled())
        {
            ImGui::DragFloat("Metallic", &material.Metallic(), kFineStep, 0, 1, "%.2f", kClamp);
            TrackItem(before);
            ImGui::DragFloat("Roughness", &material.Roughness(), kFineStep, 0.04f, 1, "%.2f", kClamp);
            TrackItem(before);
        }

        if (ImGui::CollapsingHeader("Pattern"))
        {
            auto& pattern = material.Pattern();
            ImGui::Checkbox("Enabled", &pattern.Enabled());
            TrackItem(before);
            if (pattern.Enabled())
            {
                constexpr const char* patternTypes[] = {"Stripe", "Gradient", "Ring", "Checkers"};
                int selectedType = static_cast<int>(pattern.Type());
                if (ImGui::Combo("Type", &selectedType, patternTypes, IM_ARRAYSIZE(patternTypes)))
                {
                    pattern.Type() = static_cast<PatternType>(selectedType);
                }
                TrackItem(before);
                ImGui::ColorEdit3("Color A", &pattern.A().x);
                TrackItem(before);
                ImGui::ColorEdit3("Color B", &pattern.B().x);
                TrackItem(before);

                auto& noise = pattern.Noise();
                ImGui::Checkbox("Perlin noise", &noise.enabled());
                TrackItem(before);
                if (noise.enabled())
                {
                    using raytracer::Perlin;
                    ImGui::DragFloat("Strength", &noise.strength(), kFineStep, 0, Perlin::maxStrength, "%.2f", kClamp);
                    TrackItem(before);
                    ImGui::DragFloat("Frequency", &noise.frequency(), kDragStep,
                        Perlin::minFrequency, Perlin::maxFrequency, "%.2f", kClamp);
                    TrackItem(before);
                }

                if (ImGui::TreeNode("Pattern transform"))
                {
                    auto& patternTransform = pattern.GetTransform();
                    ImGui::DragFloat3("Position", &patternTransform.Position().x, kDragStep, 0, 0, "%.2f");
                    TrackItem(before);
                    ImGui::DragFloat3("Rotation", &patternTransform.Rotation().x, 0.5f, 0, 0, "%.1f");
                    TrackItem(before);
                    ImGui::DragFloat3("Scale", &patternTransform.Scale().x, kFineStep, kMinScale, kMaxSize, "%.3f", kClamp);
                    TrackItem(before);
                    ImGui::TreePop();
                }
            }
        }

        ImGui::SeparatorText("Ray tracing");
        ImGui::DragFloat("Reflective", &material.Reflective(), kFineStep, 0, 1, "%.2f", kClamp);
        ImGui::DragFloat("Transparency", &material.Transparency(), kFineStep, 0, 1, "%.2f", kClamp);
        ImGui::DragFloat("Refractive index", &material.RefractiveIndex(), kFineStep, 1, 3, "%.3f", kClamp);
        ImGui::PopItemWidth();
        ImGui::Spacing();
        if (ImGui::Button("Delete object"))
        {
            AskDelete();
        }
        ImGui::End();
    }

    void EditorApp::DrawLightMarker(const ImVec2& origin, const ImVec2& size)
    {
        const auto clip = camera_.Projection(size.x / size.y) * camera_.View()
            * glm::vec4(scene_.Light().Position(), 1.0f);
        if (clip.w <= 0.0f)
        {
            return;
        }

        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (std::abs(ndc.x) > 1.0f || std::abs(ndc.y) > 1.0f || std::abs(ndc.z) > 1.0f)
        {
            return;
        }

        const ImVec2 center{
            origin.x + (ndc.x * 0.5f + 0.5f) * size.x,
            origin.y + (0.5f - ndc.y * 0.5f) * size.y
        };
        const ImU32 color = scene_.LightSelected() ? kLightSelectedColor : kLightMarkerColor;
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddCircleFilled(center, kLightMarkerRadius, color);
        draw->AddCircle(center, kLightMarkerRadius + 2.0f, IM_COL32(20, 20, 20, 220), 0, 2.0f);
        draw->AddLine({center.x - 11.0f, center.y}, {center.x + 11.0f, center.y}, color, 1.5f);
        draw->AddLine({center.x, center.y - 11.0f}, {center.x, center.y + 11.0f}, color, 1.5f);
        if (scene_.Light().Type() != LightType::Point)
        {
            const auto end = clip + camera_.Projection(size.x / size.y) * camera_.View()
                * glm::vec4(scene_.Light().Direction(), 0.0f);
            if (end.w > 0.0f)
            {
                const glm::vec2 projected = glm::vec2(end) / end.w;
                draw->AddLine(center, {origin.x + (0.5f + projected.x * 0.5f) * size.x,
                    origin.y + (0.5f - projected.y * 0.5f) * size.y}, color, 2.0f);
            }
        }
    }

    bool EditorApp::PickLight(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size) const
    {
        const auto clip = camera_.Projection(size.x / size.y) * camera_.View()
            * glm::vec4(scene_.Light().Position(), 1.0f);
        if (clip.w <= 0.0f)
        {
            return false;
        }

        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        const ImVec2 center{
            origin.x + (ndc.x * 0.5f + 0.5f) * size.x,
            origin.y + (0.5f - ndc.y * 0.5f) * size.y
        };
        const float deltaX = mouse.x - center.x;
        const float deltaY = mouse.y - center.y;
        return deltaX * deltaX + deltaY * deltaY <= kLightPickRadius * kLightPickRadius;
    }

    void EditorApp::DrawGizmo(const ImVec2& origin, const ImVec2& size)
    {
        if (scene_.LightSelected())
        {
            if (flying_)
            {
                return;
            }

            auto& light = scene_.Light();
            const auto tool = light.Type() != LightType::Point && gizmoOperation_ == ImGuizmo::ROTATE
                ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
            auto model = glm::translate(glm::mat4(1.0f), light.Position())
                * glm::mat4_cast(glm::rotation(kLightAxis, light.Direction()));
            const auto view = camera_.View();
            const auto projection = camera_.Projection(size.x / size.y);
            if (!ImGuizmo::IsUsingAny() && (projection * view * model[3]).z <= 0.001f)
            {
                return;
            }

            ImGuizmo::SetDrawlist();
            ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);
            if (!gizmoEditing_ && ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                BeginEdit();
                gizmoEditing_ = true;
            }
            if (ImGuizmo::Manipulate(&view[0][0], &projection[0][0], tool, gizmoMode_, &model[0][0]))
            {
                if (tool == ImGuizmo::ROTATE)
                {
                    light.SetDirection(glm::mat3(model) * kLightAxis);
                }
                else
                {
                    light.Position() = glm::vec3(model[3]);
                }
            }
            return;
        }

        auto* object = scene_.Find(scene_.SelectedId());
        if (!object || !object->Visible() || flying_)
        {
            return;
        }

        auto& transform = object->GetTransform();
        auto model = transform.Matrix();
        const auto view = camera_.View();
        const auto projection = camera_.Projection(size.x / size.y);
        if (!ImGuizmo::IsUsingAny() && (projection * view * model[3]).z <= 0.001f)
        {
            return;
        }

        ImGuizmo::SetDrawlist();
        ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);
        const auto mode = gizmoOperation_ == kScaleTool ? ImGuizmo::LOCAL : gizmoMode_;
        if (!gizmoEditing_ && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            BeginEdit();
            gizmoEditing_ = true;
        }
        if (!ImGuizmo::Manipulate(&view[0][0], &projection[0][0], gizmoOperation_, mode, &model[0][0]))
        {
            return;
        }

        // Only change the active component to avoid drift during repeated drags.
        if (gizmoOperation_ == ImGuizmo::TRANSLATE)
        {
            transform.Position() = glm::vec3(model[3]);
            return;
        }

        Transform edited;
        if (!edited.SetMatrix(model))
        {
            return;
        }
        if (gizmoOperation_ == ImGuizmo::ROTATE)
        {
            transform.Rotation() = edited.Rotation();
        }
        else
        {
            transform.Scale() = glm::max(edited.Scale(), glm::vec3(kMinScale));
        }
    }

    void EditorApp::HandleViewportInput(bool hovered, const ImVec2& origin, const ImVec2& size)
    {
        if (ImGuizmo::IsUsingAny())
        {
            return;
        }

        const auto& io = ImGui::GetIO();
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
        {
            flying_ = true;
            glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        }
        else if (flying_)
        {
            camera_.Look(io.MouseDelta.x, -io.MouseDelta.y);
        }

        if (!hovered && !flying_)
        {
            return;
        }

        if (io.MouseWheel != 0.0f)
        {
            if (flying_)
            {
                camera_.AdjustSpeed(io.MouseWheel);
            }
            else
            {
                camera_.Zoom(io.MouseWheel * kZoomDistance);
            }
        }
        if (!flying_ && ImGui::IsMouseDown(ImGuiMouseButton_Middle))
        {
            constexpr float panStep = 0.002f;
            camera_.Move(0.0f, -io.MouseDelta.x, io.MouseDelta.y, panStep);
        }
        if (!flying_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            const ImVec2 mouse{io.MousePos.x, io.MousePos.y};
            if (PickLight(mouse, origin, size))
            {
                CancelRename();
                scene_.SelectLight();
                gizmoOperation_ = ImGuizmo::TRANSLATE;
            }
            else
            {
                std::uint64_t id = 0;
                if (rasterBackend_)
                {
                    rasterBackend_->Pick(scene_, camera_, {mouse.x, mouse.y},
                        {origin.x, origin.y}, {size.x, size.y}, id);
                }
                CancelRename();
                scene_.Select(id);
            }
        }

        if (io.WantTextInput || ImGui::IsAnyItemActive() || io.KeyCtrl || io.KeyAlt)
        {
            return;
        }
        const float forward = (scene_.SelectedId() != 0 || scene_.LightSelected()) && !flying_
            ? 0.0f : Axis(ImGuiKey_W, ImGuiKey_S);
        const auto right = Axis(ImGuiKey_D, ImGuiKey_A);
        const auto up = Axis(ImGuiKey_E, ImGuiKey_Q);
        constexpr float maxStep = 0.05f;
        camera_.Move(forward, right, up, std::min(io.DeltaTime, maxStep));
    }

    void EditorApp::AddObject(ObjectType type)
    {
        auto& object = scene_.Add(type);
        if (randomColor_)
        {
            object.Color() = NextColor();
        }
        SetStatus(std::string("Added ") + ObjectTypeName(type));
    }

    bool EditorApp::GltfFile()
    {
        wchar_t buffer[1024]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = glfwGetWin32Window(window_);
        dialog.lpstrFile = buffer;
        dialog.nMaxFile = static_cast<DWORD>(std::size(buffer));
        dialog.lpstrFilter = L"glTF files\0*.gltf;*.glb\0All files\0*.*\0";
        dialog.lpstrDefExt = L"gltf";
        dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&dialog))
        {
            return false;
        }

        const std::filesystem::path path(buffer);
        try
        {
            const auto parts = model::Load(path);
            for (std::size_t i = 0; i < parts.size(); ++i)
            {
                scene_.Add(ObjectType::Mesh).SetPart(path.string(), i, parts);
            }
            SetStatus("Added glTF " + path.filename().string());
            return true;
        }
        catch (const std::exception& exception)
        {
            SetStatus(exception.what(), true);
            return false;
        }
    }

    bool EditorApp::EnvironmentFile()
    {
        wchar_t buffer[1024]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = glfwGetWin32Window(window_);
        dialog.lpstrFile = buffer;
        dialog.nMaxFile = static_cast<DWORD>(std::size(buffer));
        dialog.lpstrFilter = L"OpenEXR (*.exr)\0*.exr\0All files\0*.*\0";
        dialog.lpstrDefExt = L"exr";
        dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&dialog))
        {
            return false;
        }
        std::string error;
        const auto path = std::filesystem::path(buffer);
        const auto utf8Path = path.u8string();
        const std::string fileName(utf8Path.begin(), utf8Path.end());
        if (!IblData::Load(fileName, error))
        {
            SetStatus(error, true);
            return false;
        }
        scene_.GetEnvironment().Path() = fileName;
        scene_.GetEnvironment().Enabled() = true;
        SetStatus("Loaded HDRI " + path.filename().string());
        return true;
    }

    bool EditorApp::ObjFile()
    {
        wchar_t buffer[1024]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = glfwGetWin32Window(window_);
        dialog.lpstrFile = buffer;
        dialog.nMaxFile = static_cast<DWORD>(std::size(buffer));
        dialog.lpstrFilter = L"OBJ files\0*.obj\0All files\0*.*\0";
        dialog.lpstrDefExt = L"obj";
        dialog.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&dialog))
        {
            return false;
        }

        ObjMeshData data;
        std::string error;
        const std::filesystem::path path(buffer);
        if (!LoadObj(path, data, error))
        {
            SetStatus("OBJ load failed - " + error, true);
            return false;
        }

        auto& object = scene_.Add(ObjectType::Mesh);
        object.SetObj(path.string(), data);
        SetStatus("Added OBJ " + path.filename().string());
        return true;
    }

    glm::vec3 EditorApp::NextColor()
    {
        if (remainingColors_.empty())
        {
            const auto& colors = kPalettes[palette_].colors;
            remainingColors_.assign(colors.begin(), colors.end());
            std::shuffle(remainingColors_.begin(), remainingColors_.end(), std::mt19937{std::random_device{}()});

            // Keep consecutive rounds from sharing a boundary color.
            if (remainingColors_.back() == lastColor_)
            {
                std::swap(remainingColors_.front(), remainingColors_.back());
            }
        }

        lastColor_ = remainingColors_.back();
        remainingColors_.pop_back();

        // Undo the viewport gamma correction when assigning the material.
        constexpr float gamma = 2.2f;
        const auto color = ImGui::ColorConvertU32ToFloat4(lastColor_);
        return glm::pow(glm::vec3(color.x, color.y, color.z), glm::vec3(gamma));
    }

    void EditorApp::BeginRename()
    {
        if (scene_.LightSelected())
        {
            return;
        }

        const auto* object = scene_.Find(scene_.SelectedId());
        if (!object)
        {
            return;
        }

        renameId_ = object->Id();
        renameBuffer_.fill('\0');
        std::snprintf(renameBuffer_.data(), renameBuffer_.size(), "%s", object->Name().c_str());
        renameFocus_ = true;
    }

    void EditorApp::CommitRename()
    {
        if (renameId_ == 0)
        {
            return;
        }

        const auto before = scene_.Capture();
        const std::string name(renameBuffer_.data());
        if (scene_.Rename(renameId_, name))
        {
            BeginEdit(before);
            FinishEdit();
            SetStatus("Renamed object");
            CancelRename();
        }
        else
        {
            SetStatus("Name is empty or already used", true);
        }
    }

    void EditorApp::CancelRename()
    {
        renameId_ = 0;
        renameFocus_ = false;
        renameBuffer_.fill('\0');
    }

    void EditorApp::NewScene()
    {
        renderErrors_.clear();
        scene_ = Scene{};
        camera_ = Camera{};
        scenePath_ = kDefaultScene;
        scenePathLinked_ = false;
        ClearHistory();
        flying_ = false;
        glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        MarkSaved();
        SetStatus("New scene");
    }

    void EditorApp::AskNewScene()
    {
        AskUnsaved(PendingAction::NewScene);
    }

    void EditorApp::AskOpenScene()
    {
        AskUnsaved(PendingAction::OpenScene);
    }

    void EditorApp::AskClose()
    {
        if (pendingAction_ != PendingAction::None)
        {
            return;
        }

        if (!IsDirty())
        {
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
            return;
        }

        AskUnsaved(PendingAction::CloseApp);
    }

    void EditorApp::AskUnsaved(PendingAction action)
    {
        if (!IsDirty())
        {
            FinishPending(action);
            return;
        }

        pendingAction_ = action;
        ImGui::OpenPopup(kUnsavedPopup);
    }

    void EditorApp::FinishPending(PendingAction action)
    {
        switch (action)
        {
        case PendingAction::NewScene:
            NewScene();
            break;
        case PendingAction::OpenScene:
            SceneFile(false);
            break;
        case PendingAction::CloseApp:
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
            break;
        case PendingAction::None:
            break;
        }
    }

    void EditorApp::HandleShortcuts()
    {
        const auto& io = ImGui::GetIO();
        if (renameId_ != 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            CancelRename();
            return;
        }
        if (io.WantTextInput || ImGui::IsAnyItemActive()
            || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup))
        {
            return;
        }

        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))
        {
            SceneFile(true);
            return;
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false))
        {
            SaveScene();
            return;
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false))
        {
            Undo();
            return;
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false))
        {
            Redo();
            return;
        }

        if (ImGui::IsKeyPressed(ImGuiKey_F2, false))
        {
            BeginRename();
            return;
        }

        if ((scene_.SelectedId() == 0 && !scene_.LightSelected()) || flying_)
        {
            return;
        }
        if (scene_.LightSelected())
        {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false))
            {
                gizmoOperation_ = ImGuizmo::TRANSLATE;
            }
            else if (scene_.Light().Type() != LightType::Point
                && ImGui::IsKeyPressed(ImGuiKey_R, false))
            {
                gizmoOperation_ = ImGuizmo::ROTATE;
            }
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_W, false))
        {
            gizmoOperation_ = ImGuizmo::TRANSLATE;
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_S, false))
        {
            gizmoOperation_ = kScaleTool;
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_R, false))
        {
            gizmoOperation_ = ImGuizmo::ROTATE;
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        {
            AskDelete();
        }
    }

    void EditorApp::DrawDeletePopup()
    {
        if (!ImGui::BeginPopupModal(kDeletePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            return;
        }

        const auto* object = scene_.Find(deleteId_);
        if (!object)
        {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }

        ImGui::Text("Delete %s %llu?", ObjectTypeName(object->Type()), object->Id());
        ImGui::Separator();
        if (ImGui::Button("Delete", {100, 0}))
        {
            DeletePending();
        }
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {100, 0}))
        {
            deleteId_ = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void EditorApp::DrawUnsavedPopup()
    {
        if (!ImGui::BeginPopupModal(kUnsavedPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            return;
        }

        switch (pendingAction_)
        {
        case PendingAction::NewScene:
            ImGui::TextUnformatted("Save changes before creating a new scene?");
            break;
        case PendingAction::OpenScene:
            ImGui::TextUnformatted("Save changes before opening another scene?");
            break;
        case PendingAction::CloseApp:
            ImGui::TextUnformatted("Save changes before closing the editor?");
            break;
        case PendingAction::None:
            break;
        }
        ImGui::Separator();
        const ImVec2 buttonSize{100, 0};
        const bool saveClicked = ImGui::Button("Save", buttonSize);
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        const bool discard = ImGui::Button("Discard", buttonSize);
        ImGui::SameLine();
        const bool cancel = ImGui::Button("Cancel", buttonSize);

        const auto action = pendingAction_;
        const bool saved = saveClicked && SaveScene();
        const bool proceed = saved || discard;
        if (proceed || cancel)
        {
            pendingAction_ = PendingAction::None;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
        if (proceed)
        {
            FinishPending(action);
        }
    }

    void EditorApp::AskDelete()
    {
        const auto id = scene_.SelectedId();
        if (id == 0 || scene_.Find(id) == nullptr)
        {
            return;
        }

        deleteId_ = id;
        ImGui::OpenPopup(kDeletePopup);
    }

    void EditorApp::DeletePending()
    {
        if (scene_.Find(deleteId_) != nullptr)
        {
            CancelRename();
            BeginEdit();
            scene_.Select(deleteId_);
            scene_.DeleteSelected();
            FinishEdit();
            SetStatus("Object deleted");
        }
        deleteId_ = 0;
        ImGui::CloseCurrentPopup();
    }

    void EditorApp::BeginEdit()
    {
        if (!edit_)
        {
            edit_ = scene_.Capture();
        }
    }

    void EditorApp::BeginEdit(const Scene::Snapshot& before)
    {
        if (!edit_)
        {
            edit_ = before;
        }
    }

    void EditorApp::FinishEdit()
    {
        if (!edit_)
        {
            return;
        }

        auto before = std::move(*edit_);
        edit_.reset();
        if (scene_.Matches(before))
        {
            return;
        }

        undo_.push_back(std::move(before));
        if (undo_.size() > kHistoryLimit)
        {
            undo_.erase(undo_.begin());
        }
        redo_.clear();
        const auto* object = scene_.Find(scene_.SelectedId());
        Log(scene_.LightSelected() ? "Edited light" : object
            ? "Edited " + object->Name() : "Edited scene");
    }

    void EditorApp::Undo()
    {
        FinishEdit();
        if (undo_.empty())
        {
            return;
        }

        auto current = scene_.Capture();
        auto before = std::move(undo_.back());
        undo_.pop_back();
        redo_.push_back(std::move(current));
        if (redo_.size() > kHistoryLimit)
        {
            redo_.erase(redo_.begin());
        }
        scene_.Restore(before);
        SetStatus("Undo");
    }

    void EditorApp::Redo()
    {
        FinishEdit();
        if (redo_.empty())
        {
            return;
        }

        auto current = scene_.Capture();
        auto after = std::move(redo_.back());
        redo_.pop_back();
        undo_.push_back(std::move(current));
        if (undo_.size() > kHistoryLimit)
        {
            undo_.erase(undo_.begin());
        }
        scene_.Restore(after);
        SetStatus("Redo");
    }

    void EditorApp::ClearHistory()
    {
        deleteId_ = 0;
        CancelRename();
        gizmoEditing_ = false;
        edit_.reset();
        undo_.clear();
        redo_.clear();
    }

    void EditorApp::TrackItem(const Scene::Snapshot& before)
    {
        if (!ImGui::IsItemActive() && !ImGui::IsItemActivated()
            && !ImGui::IsItemDeactivatedAfterEdit())
        {
            return;
        }

        BeginEdit(before);
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            FinishEdit();
        }
    }

    bool EditorApp::SceneFile(bool save)
    {
        wchar_t buffer[1024]{};
        const auto& initial = scenePath_.native();
        if (initial.size() < std::size(buffer))
        {
            std::copy(initial.begin(), initial.end(), buffer);
        }

        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = glfwGetWin32Window(window_);
        dialog.lpstrFile = buffer;
        dialog.nMaxFile = static_cast<DWORD>(std::size(buffer));
        dialog.lpstrFilter = L"YAML files\0*.yaml;*.yml\0All files\0*.*\0";
        dialog.lpstrDefExt = L"yaml";
        dialog.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR
            | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        const bool chosen = save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog);
        if (!chosen)
        {
            if (const auto code = CommDlgExtendedError())
            {
                SetStatus("File dialog error " + std::to_string(code), true);
            }
            return false;
        }

        const std::filesystem::path path(buffer);
        if (save)
        {
            return SavePath(path);
        }

        std::string error;
        if (!SceneYaml::Load(path, scene_, camera_, error))
        {
            SetStatus("Load failed - " + error, true);
            return false;
        }

        scenePath_ = path;
        scenePathLinked_ = true;
        renderErrors_.clear();
        ClearHistory();
        MarkSaved();
        const auto name = path.filename().u8string();
        SetStatus(std::string("Loaded ") + reinterpret_cast<const char*>(name.c_str()));
        return true;
    }

    bool EditorApp::SaveScene()
    {
        if (!scenePathLinked_)
        {
            return SceneFile(true);
        }

        return SavePath(scenePath_);
    }

    bool EditorApp::SavePath(const std::filesystem::path& path)
    {
        std::string error;
        if (!SceneYaml::Save(path, scene_, camera_, error))
        {
            SetStatus("Save failed - " + error, true);
            return false;
        }

        scenePath_ = path;
        scenePathLinked_ = true;
        MarkSaved();
        const auto name = path.filename().u8string();
        SetStatus(std::string("Saved ") + reinterpret_cast<const char*>(name.c_str()));
        return true;
    }

    bool EditorApp::IsDirty() const
    {
        // The YAML camera excludes navigation speed.
        return camera_.Position() != savedCamera_.Position()
            || camera_.Target() != savedCamera_.Target()
            || camera_.Up() != savedCamera_.Up()
            || camera_.Resolution() != savedCamera_.Resolution()
            || camera_.Fov() != savedCamera_.Fov()
            || !scene_.SameContent(savedScene_);
    }

    void EditorApp::MarkSaved()
    {
        savedScene_ = scene_;
        savedCamera_ = camera_;
    }
}
