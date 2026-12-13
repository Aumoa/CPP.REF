#pragma once

#include "Camera.h"
#include "EditorWindow.h"
#include "EngineOverlay.h"
#include "TransformGizmo.h"
#include "ViewportWindows.generated.h"
#include <exception>

namespace libe
{
    class Scene;
    class CameraComponent;
    class PlaySession;

    LIBECLASS()
    class SceneViewWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        void Prepare(const std::shared_ptr<FontFace>& font);
        bool ClickAnimationPreview(float x, float y);
        bool IsAnimationPreviewPlaying() const noexcept;
        bool BeginLook(const MouseButtonEvent& button) noexcept;
        bool IsLooking() const noexcept;
        void EndLook() noexcept;
        void RotateCamera(const MouseMoveEvent& pointer);
        void RotateCamera(float dx, float dy);
        const Transformf& GetCameraPose() const noexcept;

        bool HandleGizmoInput(const PlatformEvent& event, InputCapture& capture, SceneEdits& history);
        bool HandleGizmoShortcut(Key key) noexcept;
        std::optional<SharedPtr<Actor>> Pick(Scene& scene, const SharedPtr<Actor>& selected, int32_t x, int32_t y);
        std::optional<Vector3f> FindPlacement(Scene& scene, int32_t x, int32_t y) const;
        void ResetGizmo() noexcept;
        virtual void OnDeactivate() override;

        std::optional<OverlayView> UpdateView(const InputState& input, float deltaTime,
            const SharedPtr<Actor>& selected, std::optional<Vector2f> pointer, bool isEditing, bool& paintDirty);
        virtual void PaintContent(SlatePaintContext& draws) const override;

    private:
        SlateRect GetAnimationPreviewBounds() const noexcept;
        void MoveCamera(const KeyboardState& keyboard, float deltaTime);
        Camera m_camera;
        Transformf m_pose
        {
            .Position = Vector3f(0.0f, 3.0f, 6.0f),
            .Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.20f),
        };
        TransformGizmo m_gizmo;
        MouseMoveEvent m_lookPoint;
        float m_yaw = 0.0f;
        float m_pitch = -0.20f;
        bool m_isLooking = false;
        SharedPtr<TextBlock> m_animationPreviewLabel;
        double m_animationPreviewSeconds = 0.0;
        bool m_isAnimationPreviewPlaying = false;
        bool m_showsAnimationPreview = true;
    };

    LIBECLASS()
    class GameViewWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        void Prepare(const std::shared_ptr<FontFace>& font);
        void SetCamera(const SharedRef<CameraComponent>& camera) noexcept;
        std::optional<OverlayView> UpdateView(const SharedPtr<Scene>& scene, bool& paintDirty);
        void ClearInputView() noexcept;
        void CancelUiInput(bool clearKeyboard = true) noexcept;
        std::exception_ptr TakeUiInputFailure() noexcept;
        bool RouteUiInput(Scene& scene, const PlatformEvent& event);
        bool RoutePointer(Scene& scene, PlaySession* session, const PlatformEvent& event, const MouseMoveEvent& pointer);
        virtual void OnDeactivate() override;
        virtual void PaintContent(SlatePaintContext& draws) const override;

    private:
        bool TryArrangeUi(GameViewport& ui) const noexcept;
        SharedPtr<const CameraComponent> FindCamera(const SharedPtr<Scene>& scene);
        WeakPtr<const CameraComponent> m_camera;
        std::optional<RenderView> m_inputView;
        SharedPtr<TextBlock> m_noCameraLabel;
        bool m_hasCamera = false;
        WeakPtr<GameViewport> m_gameUi;
        mutable std::exception_ptr m_uiInputFailure;
    };
}
