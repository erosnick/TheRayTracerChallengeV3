#pragma once

#include <array>
#include <deque>
#include <unordered_set>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include "Rhi.h"
#include "SceneTypes.h"

namespace scene_editor
{
    class EditorApp
    {
    public:
        bool Init(std::string& error);
        int Run();
        void Shutdown();

    private:
        enum class PendingAction
        {
            None,
            NewScene,
            OpenScene,
            CloseApp
        };

        void DrawUi();
        void UpdateDpiScale();
        void SetupDock(ImGuiID dockId, const ImVec2& size);
        void DrawToolbar();
        void DrawPalette();
        void DrawScenePanel();
        void DrawViewport();
        void DrawRayTraceViewport();
        void DrawInspector();
        void DrawConsole();
        void DrawLight();
        void SetStatus(std::string message, bool error = false);
        void Log(std::string message, bool error = false);
        bool RenderView(IViewportBackend* backend, const ImVec2& size, const char* name);
        void DrawEnvironment();
        void DrawGizmo(const ImVec2& origin, const ImVec2& size);
        void DrawLightMarker(const ImVec2& origin, const ImVec2& size);
        void HandleViewportInput(bool hovered, const ImVec2& origin, const ImVec2& size);
        bool PickLight(const ImVec2& mouse, const ImVec2& origin, const ImVec2& size) const;
        void HandleShortcuts();
        void DrawUnsavedPopup();
        void DrawDeletePopup();
        bool SelectBackend(RenderBackend backend, std::string& error);
        void AddObject(ObjectType type);
        bool ObjFile();
        bool GltfFile();
        bool EnvironmentFile();
        glm::vec3 NextColor();
        void BeginRename();
        void CommitRename();
        void CancelRename();
        bool SceneFile(bool save);
        bool SaveScene();
        bool SavePath(const std::filesystem::path& path);
        void NewScene();
        void AskNewScene();
        void AskOpenScene();
        void AskClose();
        void AskUnsaved(PendingAction action);
        void FinishPending(PendingAction action);
        void AskDelete();
        void DeletePending();
        void BeginEdit();
        void BeginEdit(const Scene::Snapshot& before);
        void FinishEdit();
        void Undo();
        void Redo();
        void ClearHistory();
        void TrackItem(const Scene::Snapshot& before);
        bool IsDirty() const;
        void MarkSaved();

        static constexpr char kDefaultScene[] = "scene.yaml";
        GLFWwindow* window_ = nullptr;
        Scene scene_;
        Scene savedScene_;
        Camera camera_;
        Camera savedCamera_;
        std::unique_ptr<IViewportBackend> rasterBackend_;
        std::unique_ptr<IViewportBackend> rayBackend_;
        RenderBackend backend_ = RenderBackend::OpenGL;
        ImGuiStyle baseStyle_;
        ImGuizmo::OPERATION gizmoOperation_ = ImGuizmo::TRANSLATE;
        ImGuizmo::MODE gizmoMode_ = ImGuizmo::LOCAL;
        std::filesystem::path scenePath_ = kDefaultScene;
        struct ConsoleLine
        {
            double time;
            std::string message;
            bool error;
        };
        std::string status_;
        std::deque<ConsoleLine> console_;
        std::unordered_set<std::string> renderErrors_;
        bool consoleScroll_ = true;
        PendingAction pendingAction_ = PendingAction::None;
        bool randomColor_ = false;
        bool scenePathLinked_ = false;
        bool closeRequested_ = false;
        bool titleDirty_ = false;
        float dpiScale_ = 0.0f;
        std::size_t palette_ = 0;
        std::vector<ImU32> remainingColors_;
        ImU32 lastColor_ = 0;

        std::vector<Scene::Snapshot> undo_;
        std::vector<Scene::Snapshot> redo_;
        std::optional<Scene::Snapshot> edit_;
        std::uint64_t deleteId_ = 0;
        bool dockReady_ = false;
        bool flying_ = false;
        bool gizmoEditing_ = false;
        std::uint64_t renameId_ = 0;
        std::array<char, 128> renameBuffer_{};
        bool renameFocus_ = false;
    };
}
