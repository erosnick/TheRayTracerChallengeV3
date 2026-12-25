#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include "ComputeRenderer.h"
#include "Renderer.h"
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
        void DrawUi();
        void SetupDock(ImGuiID dockId, const ImVec2& size);
        void DrawToolbar();
        void DrawPalette();
        void DrawScenePanel();
        void DrawViewport();
        void DrawRayTraceViewport();
        void DrawInspector();
        void DrawGizmo(const ImVec2& origin, const ImVec2& size);
        void HandleViewportInput(bool hovered, const ImVec2& origin, const ImVec2& size);
        void HandleShortcuts();
        void DrawNewScenePopup();
        void DrawDeletePopup();
        void AddObject(ObjectType type);
        glm::vec3 NextColor();
        bool SceneFile(bool save);
        void NewScene();
        void AskNewScene();
        void AskDelete();
        void DeletePending();
        void BeginEdit();
        void BeginEdit(const Scene::Snapshot& before);
        void FinishEdit();
        void Undo();
        void Redo();
        void ClearHistory();
        void TrackTransform(const Scene::Snapshot& before);
        bool IsDirty() const;
        void MarkSaved();

        static constexpr char kDefaultScene[] = "scene.yaml";
        GLFWwindow* window_ = nullptr;
        Scene scene_;
        Scene savedScene_;
        Camera camera_;
        Camera savedCamera_;
        Renderer renderer_;
        ComputeRenderer computeRenderer_;
        ImGuizmo::OPERATION gizmoOperation_ = ImGuizmo::TRANSLATE;
        ImGuizmo::MODE gizmoMode_ = ImGuizmo::LOCAL;
        std::filesystem::path scenePath_ = kDefaultScene;
        std::string status_;
        bool randomColor_ = false;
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
    };
}
