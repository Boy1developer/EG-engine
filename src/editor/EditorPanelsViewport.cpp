#ifndef EG_ENGINE_BUILD_COMMIT
#define EG_ENGINE_BUILD_COMMIT "unknown"
#endif

#include <eg/editor/EditorPanels.hpp>
#include "EditorPanelsInternal.hpp"
#include <eg/editor/EditorInputGuards.hpp>
#include <eg/editor/EventInputMap.hpp>
#include <eg/editor/NativeFileDialog.hpp>
#include <eg/editor/StartupDiagnostics.hpp>
#include <eg/engine/AssetCopy.hpp>
#include <eg/engine/ProjectCopy.hpp>
#include <eg/engine/ProjectPaths.hpp>
#include <eg/engine/ProjectSerializer.hpp>
#include <eg/engine/Recovery.hpp>
#include <eg/engine/SceneReferences.hpp>
#include <eg/engine/SceneSerializer.hpp>
#include <eg/engine/assets/ImageData.hpp>
#include <eg/engine/assets/MaterialSerializer.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <imgui.h>
#include <ImGuizmo.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace eg::editor {

using detail::CaptureSceneSnapshot;
using detail::NumericFloat;
using detail::ToolbarFlow;

namespace {

// Applies interpolated transforms for the duration of one render call and
// restores the simulated transforms immediately after, so picking, events
// and the next tick capture only ever see real values.
struct InterpolatedRenderScope {
    InterpolatedRenderScope(eg::TransformInterpolator& interpolator, Scene& scene,
                            const float alpha)
        : m_interpolator(interpolator), m_scene(scene)
    {
        m_interpolator.Apply(m_scene, alpha);
    }
    ~InterpolatedRenderScope() { m_interpolator.Restore(m_scene); }
    InterpolatedRenderScope(const InterpolatedRenderScope&) = delete;
    InterpolatedRenderScope& operator=(const InterpolatedRenderScope&) = delete;

private:
    eg::TransformInterpolator& m_interpolator;
    Scene& m_scene;
};

// Screen-space picking radius for directional light icons in the viewport.
constexpr float kDirectionalLightIconPickRadius = 14.0F;

} // namespace

void EditorPanels::DrawViewport(Scene& scene, SceneViewportRenderer& viewport,
                                eg::render::IRenderer& renderer)
{
    // Decided in Draw (after the ticks): the ray comes from the center and
    // the editor mouse is suspended while the game holds the lock.
    const bool lockedByGame = m_cursorLockDecision.lockedByGame;
    ImGui::BeginChild("SceneViewportPanel", ImVec2(0.0F, 0.0F));
    ImGui::TextUnformatted("Scene");
    // Directional lights have no meaningful scale: while any light object
    // is in the selection, Scale/Universal are unavailable everywhere
    // (toolbar buttons, R/T shortcuts, gizmo operation, Properties).
    const bool selectionHasDirectionalLight = [&]() {
        const auto isDirectional = [&scene](const std::uint64_t id) {
            const SceneObject* object = scene.FindObject(id);
            return object != nullptr &&
                object->type == ObjectType::DirectionalLight;
        };
        if (isDirectional(m_selectedObjectId))
            return true;
        return std::any_of(m_selectedObjectIds.begin(), m_selectedObjectIds.end(),
                           isDirectional);
    }();
    if (selectionHasDirectionalLight && m_gizmoMode == GizmoMode::Scale)
        m_gizmoMode = GizmoMode::Translate;
    ToolbarFlow tools;
    const auto toolButton = [this, &tools](const char* label, const GizmoMode mode) {
        const float width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0F;
        tools.Place(width);
        if (ImGui::Selectable(label, m_gizmoMode == mode, ImGuiSelectableFlags_None,
                              ImVec2(width, 0.0F)))
            m_gizmoMode = mode;
        tools.Record();
    };
    toolButton("Q Hand", GizmoMode::Hand);
    toolButton("W Move", GizmoMode::Translate);
    toolButton("E Rotate", GizmoMode::Rotate);
    ImGui::BeginDisabled(selectionHasDirectionalLight);
    toolButton("R Scale", GizmoMode::Scale);
    ImGui::EndDisabled();
    toolButton("T Universal", GizmoMode::Universal);
    if (selectionHasDirectionalLight &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Scale is unavailable while a directional light is selected");
    tools.Place(128.0F);
    if (ImGui::Button("Add 1000 Cubes")) {
        const SceneSnapshot before = CaptureSceneSnapshot(scene);
        for (int index = 0; index < 1000; ++index) {
            SceneObject& object = scene.AddObject(ObjectType::Cube);
            const int x = index % 10;
            const int z = (index / 10) % 10;
            const int y = index / 100;
            object.transform.position = {static_cast<float>(x) * 1.5F,
                static_cast<float>(y) * 1.5F, static_cast<float>(z) * 1.5F};
        }
        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
        SetStatus("Created 1000 cubes for viewport performance profiling");
    }
    tools.Record();
    ToolbarFlow viewOptions;
    viewOptions.Place(64.0F);
    if (ImGui::Button(m_localSpace ? "Local" : "Global")) m_localSpace = !m_localSpace;
    viewOptions.Record();
    viewOptions.Place(64.0F);
    if (ImGui::Button(m_useCenterPivot ? "Center" : "Pivot")) m_useCenterPivot = !m_useCenterPivot;
    viewOptions.Record();
    viewOptions.Place(106.0F);
    if (ImGui::Button(m_camera.Projection() == CameraProjection::Perspective ? "Perspective" : "Orthographic"))
        m_camera.ToggleProjection();
    viewOptions.Record();
    viewOptions.Place(52.0F);
    ImGui::Checkbox("Grid", &m_showViewportGrid);
    viewOptions.Record();
    viewOptions.Place(60.0F);
    ImGui::Checkbox("Stats", &m_showViewportStats);
    viewOptions.Record();
    viewOptions.Place(122.0F);
    if (ImGui::Button("Camera Settings")) ImGui::OpenPopup("CameraSettingsPopup");
    viewOptions.Record();
    if (ImGui::BeginPopup("CameraSettingsPopup")) {
        CameraSettings& settings = m_camera.Settings();
        NumericFloat("Speed", settings.moveSpeed, 0.1F, 0.1F, 500.0F);
        NumericFloat("Acceleration", settings.acceleration, 0.1F, 0.1F, 100.0F);
        ImGui::Checkbox("Smoothing", &settings.smoothing);
        NumericFloat("Field of view", settings.fieldOfViewDegrees, 0.5F, 10.0F, 120.0F);
        NumericFloat("Near clip", settings.nearClip, 0.01F, 0.01F, 10.0F);
        NumericFloat("Far clip", settings.farClip, 1.0F, 10.0F, 10000.0F);
        settings.nearClip = (std::max)(settings.nearClip, 0.01F);
        settings.farClip = (std::max)(settings.farClip, settings.nearClip + 0.01F);
        NumericFloat("Orthographic size", settings.orthographicSize, 0.1F, 0.05F, 10000.0F);
        ImGui::Checkbox("Invert X", &settings.invertX);
        ImGui::Checkbox("Invert Y", &settings.invertY);
        NumericFloat("Orbit sensitivity", settings.orbitSensitivity, 0.001F, 0.001F, 0.1F, "%.4f");
        NumericFloat("Pan sensitivity", settings.panSensitivity, 0.01F, 0.01F, 10.0F);
        if (ImGui::Button("Reset Camera")) m_camera.Reset();
        ImGui::EndPopup();
    }
    viewOptions.Place(80.0F);
    if (ImGui::Button("Snapping")) ImGui::OpenPopup("SnapSettingsPopup");
    viewOptions.Record();
    if (ImGui::BeginPopup("SnapSettingsPopup")) {
        ImGui::Checkbox("Enable snap", &m_snapEnabled);
        NumericFloat("Gizmo size", m_gizmoSettings.screenSize, 0.005F, 0.03F, 0.3F, "%.4f");
        NumericFloat("Move", m_gizmoSettings.moveSnap, 0.05F, 0.01F, 100.0F);
        NumericFloat("Rotate", m_gizmoSettings.rotateSnapDegrees, 1.0F, 1.0F, 180.0F, "%.1f");
        NumericFloat("Scale", m_gizmoSettings.scaleSnap, 0.01F, 0.01F, 10.0F);
        ImGui::EndPopup();
    }
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x <= 1.0F || size.y <= 1.0F) {
        m_playViewportWidth = 0.0F;
        m_playViewportHeight = 0.0F;
        m_playViewportHovered = false;
        m_playRayValid = false;
    }
    if (size.x > 1.0F && size.y > 1.0F) {
        const ImVec2 viewportPosition = ImGui::GetCursorScreenPos();
        const ImVec2 viewportBottomRight(viewportPosition.x + size.x, viewportPosition.y + size.y);
        const bool viewportHovered = ImGui::IsWindowHovered() &&
            ImGui::IsMouseHoveringRect(viewportPosition, viewportBottomRight) &&
            !ImGui::IsAnyItemActive();
        ImGuiIO& io = ImGui::GetIO();
        // Play Input Capture: while it is on, the viewport mouse belongs to
        // the events; Alt gives it back to the editor for a moment.
        const bool playMouseCapture = m_runtimeSession.IsPlaying() &&
            !m_runtimeSession.IsPaused() && m_playMouseToEvents &&
            PlayUsesMouse() && !io.KeyAlt;
        const bool editorMouse = !playMouseCapture;
        const bool cameraInputAllowed = !io.WantTextInput && !m_addLightPopupOpen;
        const bool viewportShortcutsAllowed = eg::editor::AllowViewportShortcuts(
            viewportHovered, io.WantTextInput, ImGui::IsAnyItemActive(), m_camera.IsFlying(),
            ImGuizmo::IsOver() || ImGuizmo::IsUsing()) &&
            !m_addLightPopupOpen;
        const float deltaTime = (std::min)(io.DeltaTime, 0.1F);

        CameraInput input{};
        input.deltaTime = deltaTime;
        input.viewportHeight = size.y;
        input.viewportHovered = viewportHovered;
        input.rightPressed = editorMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        input.rightDown = editorMouse && ImGui::IsMouseDown(ImGuiMouseButton_Right);
        input.leftPressed = editorMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        input.leftDown = editorMouse && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        input.middlePressed = editorMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
        input.middleDown = editorMouse && ImGui::IsMouseDown(ImGuiMouseButton_Middle);
        input.alt = io.KeyAlt;
        input.control = io.KeyCtrl;
        input.shift = io.KeyShift;
        input.gizmoOver = ImGuizmo::IsOver();
        input.gizmoUsing = ImGuizmo::IsUsing();
        input.handTool = m_gizmoMode == GizmoMode::Hand;
        input.scroll = editorMouse && (viewportHovered || m_camera.IsFlying()) ? io.MouseWheel : 0.0F;
        // On the frame the cursor mode changes, the first raw delta is the
        // lock jump: discard it for the camera too (Play input already does).
        const bool discardMouseDelta = m_cursorLockDecision.discardNextDelta;
        input.mouseDeltaX = editorMouse
            ? (m_camera.IsFlying() ? (discardMouseDelta ? 0.0F : m_rawMouseDeltaX)
                                   : io.MouseDelta.x)
            : 0.0F;
        input.mouseDeltaY = editorMouse
            ? (m_camera.IsFlying() ? (discardMouseDelta ? 0.0F : m_rawMouseDeltaY)
                                   : io.MouseDelta.y)
            : 0.0F;
        if (cameraInputAllowed) {
            if (viewportHovered && ImGui::IsKeyPressed(ImGuiKey_F) && m_selectedObjectId != 0) {
                if (const SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
                    Vec3 boundsCenter{};
                    float boundsRadius = 0.5F;
                    if (WorldBounds(*selected, MakeBoundsProvider(), boundsCenter,
                                    boundsRadius))
                        m_camera.Focus(boundsCenter, boundsRadius);
                    else
                        m_camera.Focus(selected->transform.position, 0.5F);
                }
            }
            if (viewportShortcutsAllowed && ImGui::IsKeyPressed(ImGuiKey_P, false))
                m_camera.ToggleProjection();
            input.moveForward = ImGui::IsKeyDown(ImGuiKey_W);
            input.moveBackward = ImGui::IsKeyDown(ImGuiKey_S);
            input.moveLeft = ImGui::IsKeyDown(ImGuiKey_A);
            input.moveRight = ImGui::IsKeyDown(ImGuiKey_D);
            input.moveDown = ImGui::IsKeyDown(ImGuiKey_Q);
            input.moveUp = ImGui::IsKeyDown(ImGuiKey_E);
        }
        const bool flyingBefore = m_camera.IsFlying();
        const float yawBefore = m_camera.Yaw();
        const float pitchBefore = m_camera.Pitch();
        const Vec3 positionBefore = m_camera.Position();
        m_camera.Update(input);
        // TEMPORARY camera diagnostic (owner report: rotation breaks while
        // RMB is held and WASD is pressed, still present after two fixes;
        // remove after diagnosis). One line per relevant frame to
        // %TEMP%\eg-camera-debug.log.
        if (input.rightPressed || input.rightDown || flyingBefore || m_camera.IsFlying()) {
            static std::ofstream cameraDebugLog;
            static int cameraDebugLines = 0;
            if (!cameraDebugLog.is_open() && cameraDebugLines == 0) {
                std::error_code tempError;
                cameraDebugLog.open(
                    std::filesystem::temp_directory_path(tempError) / "eg-camera-debug.log",
                    std::ios::trunc);
                if (cameraDebugLog)
                    cameraDebugLog << "# eg-camera-debug build=" EG_ENGINE_BUILD_COMMIT
                                      " mode:N=Normal H=Hidden L=Locked keys:W1 A2 S4 D8 Q16 E32\n";
            }
            if (cameraDebugLog && cameraDebugLines < 20000) {
                const Vec3 positionAfter = m_camera.Position();
                int keyBits = 0;
                if (input.moveForward) keyBits |= 1;
                if (input.moveLeft) keyBits |= 2;
                if (input.moveBackward) keyBits |= 4;
                if (input.moveRight) keyBits |= 8;
                if (input.moveDown) keyBits |= 16;
                if (input.moveUp) keyBits |= 32;
                const char modeChar = m_cursorLockDecision.effective == eg::CursorMode::Locked
                                          ? 'L'
                                          : (m_cursorLockDecision.effective ==
                                                     eg::CursorMode::Hidden
                                                 ? 'H'
                                                 : 'N');
                char line[640];
                std::snprintf(
                    line, sizeof(line),
                    "f=%d dt=%.1f src=%s inDx=%.2f inDy=%.2f rawDx=%.2f rawDy=%.2f ioDx=%.2f "
                    "ioDy=%.2f disc=%d mode=%c R=%d/%d keys=%d scroll=%.1f spd=%.2f fly=%d->%d "
                    "yaw=%.4f->%.4f pitch=%.4f->%.4f dPos=%.3f,%.3f,%.3f rawEv=%llu\n",
                    cameraDebugLines, input.deltaTime * 1000.0F, flyingBefore ? "raw" : "io",
                    input.mouseDeltaX, input.mouseDeltaY, m_rawMouseDeltaX, m_rawMouseDeltaY,
                    io.MouseDelta.x, io.MouseDelta.y, discardMouseDelta ? 1 : 0, modeChar,
                    input.rightPressed ? 1 : 0, input.rightDown ? 1 : 0, keyBits,
                    input.scroll, m_camera.Speed(), flyingBefore ? 1 : 0,
                    m_camera.IsFlying() ? 1 : 0, yawBefore, m_camera.Yaw(), pitchBefore,
                    m_camera.Pitch(), positionAfter.x - positionBefore.x,
                    positionAfter.y - positionBefore.y, positionAfter.z - positionBefore.z,
                    static_cast<unsigned long long>(m_debugRawEvents));
                cameraDebugLog << line;
                cameraDebugLog.flush();
                ++cameraDebugLines;
            }
        }
        if (viewportShortcutsAllowed) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (command && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
                if (scene.FindObject(m_selectedObjectId) != nullptr) {
                    const SceneSnapshot before = CaptureSceneSnapshot(scene);
                    const std::uint64_t copyId = scene.DuplicateObject(m_selectedObjectId);
                    if (copyId != 0 && !m_runtimeSession.IsPlaying())
                        m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    if (copyId != 0) {
                        m_selectedObjectId = copyId;
                        m_selectedObjectIds = {copyId};
                    }
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                const std::vector<std::uint64_t> ids = m_selectedObjectIds.empty()
                    ? std::vector<std::uint64_t>{m_selectedObjectId} : m_selectedObjectIds;
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                for (const std::uint64_t id : ids) scene.RemoveObject(id);
                if (!m_runtimeSession.IsPlaying())
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                m_selectedObjectId = 0;
                m_selectedObjectIds.clear();
            }
        }

        viewport.UpdateCameraState(m_camera, size.x, size.y);
        // Remember the rectangle and the ray for the next frame's early
        // sampling (the tick sampling above runs before the viewport is
        // drawn, so it uses this frame's size with last frame's camera).
        m_playViewportX = viewportPosition.x;
        m_playViewportY = viewportPosition.y;
        m_playViewportWidth = size.x;
        m_playViewportHeight = size.y;
        m_playViewportHovered = viewportHovered;
        Vec3 playRayOrigin{};
        Vec3 playRayDirection{};
        const float rayScreenX = lockedByGame
            ? viewportPosition.x + size.x * 0.5F
            : io.MousePos.x;
        const float rayScreenY = lockedByGame
            ? viewportPosition.y + size.y * 0.5F
            : io.MousePos.y;
        m_playRayValid = m_runtimeSession.IsPlaying() && PlayRuntime() != nullptr &&
            (PlayRuntime()->Sheet().mouse.objectPick ||
             PlayRuntime()->Sheet().mouse.ground) &&
            viewport.MakeRay(rayScreenX, rayScreenY, viewportPosition.x,
                             viewportPosition.y, size.x, size.y, playRayOrigin,
                             playRayDirection);
        m_playRayOrigin[0] = playRayOrigin.x;
        m_playRayOrigin[1] = playRayOrigin.y;
        m_playRayOrigin[2] = playRayOrigin.z;
        m_playRayDirection[0] = playRayDirection.x;
        m_playRayDirection[1] = playRayDirection.y;
        m_playRayDirection[2] = playRayDirection.z;
        m_playRayComputedThisFrame = true;
        renderer.ResizeViewport(static_cast<std::uint32_t>(size.x),
                                static_cast<std::uint32_t>(size.y));
        renderer.SetAssetBasePath(AssetBaseDirectory());
        EnsureModelsUploaded(scene, renderer);
        // Between fixed ticks, draw interpolated transforms; the scope
        // restores the real ones immediately after rendering.
        std::optional<InterpolatedRenderScope> interpolated;
        if (m_runtimeSession.IsPlaying() && !m_runtimeSession.IsPaused()) {
            interpolated.emplace(m_interpolator, scene,
                                 static_cast<float>(m_runtimeSession.InterpolationAlpha()));
        }
        renderer.RenderScene(scene, m_camera);
        interpolated.reset();
        const auto textureId = reinterpret_cast<ImTextureID>(renderer.ViewportTexture());
        ImGui::Image(textureId, size);
        if (!m_runtimeSession.IsPlaying() && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("EG_LIBRARY_TEMPLATE");
                payload != nullptr && payload->DataSize == sizeof(std::uint64_t)) {
                const auto templateId = *static_cast<const std::uint64_t*>(payload->Data);
                const SceneSnapshot before = CaptureSceneSnapshot(scene);
                const std::uint64_t id = scene.Instantiate(templateId);
                if (SceneObject* object = scene.FindObject(id)) {
                    Vec3 groundPosition{};
                    if (viewport.IntersectGroundPlane(io.MousePos.x, io.MousePos.y,
                            viewportPosition.x, viewportPosition.y, size.x, size.y,
                            groundPosition))
                        object->transform.position = groundPosition;
                    m_history.PushSceneSnapshot(before, CaptureSceneSnapshot(scene));
                    m_selectedObjectId = id;
                    m_selectedObjectIds = {id};
                }
            }
            ImGui::EndDragDropTarget();
        }
        const bool viewportImageHovered = ImGui::IsItemHovered();
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(viewportPosition, viewportBottomRight, true);
        if (m_showViewportGrid) {
            constexpr int gridExtent = 24;
            for (int coordinate = -gridExtent; coordinate <= gridExtent; ++coordinate) {
                Vec3 first{};
                Vec3 second{};
                const float offset = static_cast<float>(coordinate);
                const ImU32 color = coordinate == 0 ? IM_COL32(114, 145, 170, 130)
                                                      : IM_COL32(130, 148, 166, 38);
                if (viewport.ProjectToScreen({offset, 0.0F, -gridExtent}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, first) &&
                    viewport.ProjectToScreen({offset, 0.0F, gridExtent}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, second))
                    drawList->AddLine({first.x, first.y}, {second.x, second.y}, color, 1.0F);
                if (viewport.ProjectToScreen({-gridExtent, 0.0F, offset}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, first) &&
                    viewport.ProjectToScreen({gridExtent, 0.0F, offset}, viewportPosition.x,
                        viewportPosition.y, size.x, size.y, second))
                    drawList->AddLine({first.x, first.y}, {second.x, second.y}, color, 1.0F);
            }
        }
        if (m_showViewportStats) {
            const ImGuiIO& statsIo = ImGui::GetIO();
            const eg::render::RendererStats stats = renderer.Stats();
            static const eg::EventRuntimeStats kEmptyEventStats{};
            const eg::EventRuntimeStats& eventStats = PlayRuntime() != nullptr
                ? PlayRuntime()->Stats()
                : kEmptyEventStats;
            char overlay[400]{};
            const FrameTimeSummary timing = m_frameTimeProfiler.Summary();
            std::snprintf(overlay, sizeof(overlay),
                "%.1f FPS | frame %.2f ms (avg %.2f / p95 %.2f) | objects %zu | draws %u | %s | "
                "mouse tests %llu broad %llu frames %llu | raw %llu batches %llu cursor %llu",
                statsIo.Framerate, statsIo.DeltaTime * 1000.0F, timing.averageMilliseconds,
                timing.p95Milliseconds, scene.Objects().size(), stats.drawCalls,
                renderer.ActiveBackend(),
                static_cast<unsigned long long>(eventStats.mousePickTests),
                static_cast<unsigned long long>(eventStats.mousePickBroadReject),
                static_cast<unsigned long long>(eventStats.mousePickFrames),
                static_cast<unsigned long long>(m_debugRawEvents),
                static_cast<unsigned long long>(m_debugRawBatches),
                static_cast<unsigned long long>(m_debugCursorCalls));
            const ImVec2 textPosition(viewportPosition.x + 10.0F, viewportPosition.y + 10.0F);
            const ImVec2 textSize = ImGui::CalcTextSize(overlay);
            drawList->AddRectFilled({textPosition.x - 5.0F, textPosition.y - 3.0F},
                {textPosition.x + textSize.x + 5.0F, textPosition.y + textSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(textPosition, IM_COL32(235, 240, 245, 255), overlay);
        }
        if (playMouseCapture) {
            constexpr const char* badge = "Mouse -> Events (Alt: editor)";
            const ImVec2 badgeSize = ImGui::CalcTextSize(badge);
            const ImVec2 badgePosition(viewportPosition.x + size.x - badgeSize.x - 18.0F,
                                       viewportPosition.y + 10.0F);
            drawList->AddRectFilled({badgePosition.x - 5.0F, badgePosition.y - 3.0F},
                {badgePosition.x + badgeSize.x + 5.0F, badgePosition.y + badgeSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(badgePosition, IM_COL32(235, 240, 245, 255), badge);
        }
        if (lockedByGame) {
            constexpr const char* badge = "Cursor locked - hold Alt to release";
            const ImVec2 badgeSize = ImGui::CalcTextSize(badge);
            const ImVec2 badgePosition(viewportPosition.x + size.x - badgeSize.x - 18.0F,
                                       viewportPosition.y + 32.0F);
            drawList->AddRectFilled({badgePosition.x - 5.0F, badgePosition.y - 3.0F},
                {badgePosition.x + badgeSize.x + 5.0F, badgePosition.y + badgeSize.y + 3.0F},
                IM_COL32(12, 14, 18, 190), 3.0F);
            drawList->AddText(badgePosition, IM_COL32(255, 214, 64, 255), badge);
        }
        // Directional light markers: a disc with short rays plus a whisker
        // along the travel direction, drawn in screen space only (no scene
        // geometry, no depth test). Disabled lights render dimmed.
        for (const SceneObject& object : scene.Objects()) {
            if (object.type != ObjectType::DirectionalLight)
                continue;
            Vec3 screen{};
            if (!viewport.ProjectToScreen(object.transform.position, viewportPosition.x,
                                          viewportPosition.y, size.x, size.y, screen))
                continue;
            const ImVec2 center{screen.x, screen.y};
            const bool lightEnabled = object.directionalLight.enabled;
            const ImU32 discColor = lightEnabled ? IM_COL32(255, 214, 64, 255)
                                                 : IM_COL32(140, 140, 140, 255);
            const ImU32 rayColor = lightEnabled ? IM_COL32(255, 214, 64, 220)
                                                : IM_COL32(140, 140, 140, 200);
            constexpr float discRadius = 7.0F;
            constexpr float rayInner = 10.0F;
            constexpr float rayOuter = 14.0F;
            for (int ray = 0; ray < 8; ++ray) {
                const float angle = static_cast<float>(ray) * 0.78539816F;
                const ImVec2 direction{std::cos(angle), std::sin(angle)};
                drawList->AddLine({center.x + direction.x * rayInner,
                                   center.y + direction.y * rayInner},
                                  {center.x + direction.x * rayOuter,
                                   center.y + direction.y * rayOuter},
                                  rayColor, 1.5F);
            }
            drawList->AddCircleFilled(center, discRadius, discColor);
            drawList->AddCircle(center, discRadius, IM_COL32(40, 32, 8, 255), 0, 1.5F);
            // Direction whisker: project a point one unit along the travel
            // direction and draw a short pointer from the disc edge.
            const Vec3& position = object.transform.position;
            const Vec3 travel = DirectionFromEulerDegrees(object.transform.rotation);
            Vec3 endScreen{};
            const Vec3 endWorld{position.x + travel.x, position.y + travel.y,
                                position.z + travel.z};
            if (viewport.ProjectToScreen(endWorld, viewportPosition.x, viewportPosition.y,
                                         size.x, size.y, endScreen)) {
                const float dx = endScreen.x - center.x;
                const float dy = endScreen.y - center.y;
                const float length = std::sqrt(dx * dx + dy * dy);
                if (length > 1.0e-3F) {
                    const float ux = dx / length;
                    const float uy = dy / length;
                    drawList->AddLine({center.x + ux * (discRadius + 2.0F),
                                       center.y + uy * (discRadius + 2.0F)},
                                      {center.x + ux * (rayOuter + 8.0F),
                                       center.y + uy * (rayOuter + 8.0F)},
                                      rayColor, 1.5F);
                }
            }
            // Shadow-volume box: the fitted ortho box this light covers,
            // drawn as a wireframe plus an axis line from the icon through
            // the box center, so the aim direction reads at a glance.
            if (object.directionalLight.showShadowVolume) {
                eg::Vec3 boundsMin{(std::numeric_limits<float>::max)(),
                                   (std::numeric_limits<float>::max)(),
                                   (std::numeric_limits<float>::max)()};
                eg::Vec3 boundsMax{-(std::numeric_limits<float>::max)(),
                                   -(std::numeric_limits<float>::max)(),
                                   -(std::numeric_limits<float>::max)()};
                bool haveBounds = false;
                for (const SceneObject& entry : scene.Objects()) {
                    if (entry.runtimeDead || entry.type == ObjectType::DirectionalLight)
                        continue;
                    Vec3 boundsCenter{};
                    float boundsRadius = 0.0F;
                    if (!WorldBounds(entry, MakeBoundsProvider(), boundsCenter,
                                     boundsRadius))
                        continue;
                    haveBounds = true;
                    boundsMin.x = (std::min)(boundsMin.x, boundsCenter.x - boundsRadius);
                    boundsMin.y = (std::min)(boundsMin.y, boundsCenter.y - boundsRadius);
                    boundsMin.z = (std::min)(boundsMin.z, boundsCenter.z - boundsRadius);
                    boundsMax.x = (std::max)(boundsMax.x, boundsCenter.x + boundsRadius);
                    boundsMax.y = (std::max)(boundsMax.y, boundsCenter.y + boundsRadius);
                    boundsMax.z = (std::max)(boundsMax.z, boundsCenter.z + boundsRadius);
                }
                if (!haveBounds) {
                    boundsMin = {-1.0F, -1.0F, -1.0F};
                    boundsMax = {1.0F, 1.0F, 1.0F};
                }
                const ShadowCameraFit fit = FitShadowCamera(
                    boundsMin, boundsMax, travel,
                    ShadowMapSize(object.directionalLight.shadowQuality));
                const auto toByte = [](const float component) {
                    return static_cast<int>(std::clamp(component, 0.0F, 1.0F) * 255.0F);
                };
                const ImU32 boxColor =
                    lightEnabled
                        ? IM_COL32(toByte(object.directionalLight.color.x),
                                   toByte(object.directionalLight.color.y),
                                   toByte(object.directionalLight.color.z), 150)
                        : IM_COL32(140, 140, 140, 90);
                Vec3 boxCenterScreen{};
                if (viewport.ProjectToScreen(fit.center, viewportPosition.x,
                                             viewportPosition.y, size.x, size.y,
                                             boxCenterScreen))
                    drawList->AddLine(center, {boxCenterScreen.x, boxCenterScreen.y},
                                      boxColor, 1.0F);
                const float halfDepth = (fit.farZ - fit.nearZ) * 0.5F;
                ImVec2 projected[8]{};
                bool allVisible = true;
                for (int mask = 0; mask < 8; ++mask) {
                    const float sx = (mask & 1) != 0 ? fit.halfWidth : -fit.halfWidth;
                    const float sy = (mask & 2) != 0 ? fit.halfHeight : -fit.halfHeight;
                    const float sz = (mask & 4) != 0 ? halfDepth : -halfDepth;
                    const Vec3 corner{
                        fit.center.x + fit.right.x * sx + fit.up.x * sy +
                            fit.travelDirection.x * sz,
                        fit.center.y + fit.right.y * sx + fit.up.y * sy +
                            fit.travelDirection.y * sz,
                        fit.center.z + fit.right.z * sx + fit.up.z * sy +
                            fit.travelDirection.z * sz};
                    Vec3 screenPoint{};
                    if (!viewport.ProjectToScreen(corner, viewportPosition.x,
                                                  viewportPosition.y, size.x, size.y,
                                                  screenPoint))
                        allVisible = false;
                    projected[mask] = {screenPoint.x, screenPoint.y};
                }
                if (allVisible) {
                    static constexpr int edges[][2] = {
                        {0, 1}, {0, 2}, {0, 4}, {1, 3}, {1, 5}, {2, 3},
                        {2, 6}, {3, 7}, {4, 5}, {4, 6}, {5, 7}, {6, 7}};
                    for (const auto& edge : edges)
                        drawList->AddLine(projected[edge[0]], projected[edge[1]],
                                          boxColor, 1.0F);
                }
            }
        }
        drawList->PopClipRect();
        const bool selectClick = !playMouseCapture &&
            ImGui::IsItemClicked(ImGuiMouseButton_Left);
        viewport.DrawViewGizmo(m_camera, viewportPosition.x, viewportPosition.y, size.x);
        const bool viewGizmoHovered = viewport.IsViewGizmoHovered();
        m_playViewGizmoHovered = viewGizmoHovered;
        if (viewportShortcutsAllowed) {
            const bool command = io.KeyCtrl || io.KeySuper;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_Q)) m_gizmoMode = GizmoMode::Hand;
            if (ImGui::IsKeyPressed(ImGuiKey_W)) m_gizmoMode = GizmoMode::Translate;
            if (ImGui::IsKeyPressed(ImGuiKey_E)) m_gizmoMode = GizmoMode::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R))
                m_gizmoMode = selectionHasDirectionalLight ? GizmoMode::Translate
                                                           : GizmoMode::Scale;
            if (ImGui::IsKeyPressed(ImGuiKey_T))
                m_gizmoMode = GizmoMode::Universal;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_L, false)) m_localSpace = !m_localSpace;
            if (!command && ImGui::IsKeyPressed(ImGuiKey_U, false)) m_useCenterPivot = !m_useCenterPivot;
        }
        if (SceneObject* selected = scene.FindObject(m_selectedObjectId)) {
            if (!playMouseCapture && m_gizmoMode != GizmoMode::Hand) {
                int operation = ImGuizmo::TRANSLATE;
                if (m_gizmoMode == GizmoMode::Rotate) operation = ImGuizmo::ROTATE;
                if (!selectionHasDirectionalLight && m_gizmoMode == GizmoMode::Scale)
                    operation = ImGuizmo::SCALE;
                if (m_gizmoMode == GizmoMode::Universal)
                    operation = ImGuizmo::UNIVERSAL;
                ImGuizmo::SetGizmoSizeClipSpace(m_gizmoSettings.screenSize);
                const bool usingGizmo = ImGuizmo::IsUsing();
                const bool startingGizmo = ImGuizmo::IsOver() && io.MouseClicked[ImGuiMouseButton_Left];
                if ((startingGizmo || usingGizmo) && !m_gizmoWasUsing) {
                    m_gizmoBefore.clear();
                    const std::vector<std::uint64_t> ids = m_selectedObjectIds.empty()
                        ? std::vector<std::uint64_t>{m_selectedObjectId} : m_selectedObjectIds;
                    for (const std::uint64_t id : ids) {
                        if (const SceneObject* item = scene.FindObject(id))
                            m_gizmoBefore.push_back({id, item->transform});
                    }
                }
                const bool transformChanged = viewport.Manipulate(*selected, viewportPosition.x,
                    viewportPosition.y, size.x, size.y, operation, m_localSpace,
                    m_snapEnabled || io.KeyCtrl, m_gizmoSettings.moveSnap,
                    m_gizmoSettings.rotateSnapDegrees, m_gizmoSettings.scaleSnap);
                const bool gizmoStillUsing = ImGuizmo::IsUsing();
                if (gizmoStillUsing || transformChanged) {
                    // The runtime caches bounds and collision pairs by
                    // transform stamp; an external edit must invalidate them
                    // or the event sheet keeps seeing the old transform.
                    if (m_runtimeSession.IsPlaying())
                        if (eg::EventRuntime* playRuntime = PlayRuntime())
                            playRuntime->InvalidateTransforms();
                    const Transform primaryBefore = [&]() {
                        for (const TransformState& state : m_gizmoBefore)
                            if (state.objectId == selected->id) return state.transform;
                        return selected->transform;
                    }();
                    Vec3 groupPivot = primaryBefore.position;
                    if (m_useCenterPivot && !m_gizmoBefore.empty()) {
                        groupPivot = {};
                        for (const TransformState& state : m_gizmoBefore) {
                            groupPivot.x += state.transform.position.x;
                            groupPivot.y += state.transform.position.y;
                            groupPivot.z += state.transform.position.z;
                        }
                        const float count = static_cast<float>(m_gizmoBefore.size());
                        groupPivot.x /= count;
                        groupPivot.y /= count;
                        groupPivot.z /= count;
                    }
                    for (const std::uint64_t id : m_selectedObjectIds) {
                        if (id == selected->id) continue;
                        const auto before = std::find_if(m_gizmoBefore.begin(), m_gizmoBefore.end(),
                            [id](const TransformState& state) { return state.objectId == id; });
                        if (before != m_gizmoBefore.end()) {
                            if (SceneObject* item = scene.FindObject(id))
                                viewport.ApplySelectionTransform(*item, *selected, primaryBefore,
                                                                 before->transform, groupPivot);
                        }
                    }
                    if (gizmoStillUsing) {
                        const Vec3 current = m_gizmoMode == GizmoMode::Rotate
                            ? Vec3{selected->transform.rotation.x - primaryBefore.rotation.x,
                                   selected->transform.rotation.y - primaryBefore.rotation.y,
                                   selected->transform.rotation.z - primaryBefore.rotation.z}
                            : m_gizmoMode == GizmoMode::Scale
                                ? Vec3{selected->transform.scale.x - primaryBefore.scale.x,
                                       selected->transform.scale.y - primaryBefore.scale.y,
                                       selected->transform.scale.z - primaryBefore.scale.z}
                                : Vec3{selected->transform.position.x - primaryBefore.position.x,
                                       selected->transform.position.y - primaryBefore.position.y,
                                       selected->transform.position.z - primaryBefore.position.z};
                        char deltaText[128]{};
                        std::snprintf(deltaText, sizeof(deltaText), "Delta: X %.2f  Y %.2f  Z %.2f",
                                      current.x, current.y, current.z);
                        ImGui::GetWindowDrawList()->AddText(
                            ImVec2(viewportPosition.x + 12.0F, viewportPosition.y + 46.0F),
                            IM_COL32(240, 244, 248, 255), deltaText);
                    }
                }
                const bool usingGizmoAfter = gizmoStillUsing;
                if (!usingGizmoAfter && m_gizmoWasUsing) {
                    std::vector<TransformState> after;
                    for (const TransformState& before : m_gizmoBefore) {
                        if (const SceneObject* item = scene.FindObject(before.objectId))
                            after.push_back({before.objectId, item->transform});
                    }
                    if (!m_runtimeSession.IsPlaying()) {
                        m_history.Push(m_gizmoBefore, std::move(after));
                        // Gizmo edits are transform-only and stay on this
                        // instance: position, rotation, and scale are
                        // per-instance by design (Update Library Master
                        // publishes them explicitly when wanted).
                    }
                    m_gizmoBefore.clear();
                }
                m_gizmoWasUsing = usingGizmoAfter;
            }
        }
        if (selectClick && viewportImageHovered && !viewGizmoHovered && !input.handTool &&
            !input.alt && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing()) {
            m_boxSelecting = true;
            m_boxSelectionAdditive = input.control || io.KeyShift;
            m_selectionStartX = io.MousePos.x;
            m_selectionStartY = io.MousePos.y;
        }
        if (m_boxSelecting) {
            const ImVec2 current = io.MousePos;
            const ImVec2 boxMin((std::min)(m_selectionStartX, current.x),
                                (std::min)(m_selectionStartY, current.y));
            const ImVec2 boxMax((std::max)(m_selectionStartX, current.x),
                                (std::max)(m_selectionStartY, current.y));
            if (io.MouseDown[ImGuiMouseButton_Left]) {
                ImDrawList* drawList = ImGui::GetWindowDrawList();
                drawList->AddRectFilled(boxMin, boxMax, IM_COL32(70, 145, 245, 35));
                drawList->AddRect(boxMin, boxMax, IM_COL32(100, 175, 255, 220));
            } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                const float dragX = std::abs(current.x - m_selectionStartX);
                const float dragY = std::abs(current.y - m_selectionStartY);
                if (dragX > 5.0F || dragY > 5.0F) {
                    if (!m_boxSelectionAdditive) {
                        m_selectedObjectIds.clear();
                        m_selectedObjectId = 0;
                    }
                    for (const std::uint64_t id : viewport.SelectInRectangle(
                             scene, boxMin.x, boxMin.y, boxMax.x, boxMax.y,
                             viewportPosition.x, viewportPosition.y, size.x, size.y,
                             MakeBoundsProvider())) {
                        if (std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), id) ==
                            m_selectedObjectIds.end())
                            m_selectedObjectIds.push_back(id);
                    }
                    // Directional lights have no mesh to ray-test: box
                    // selection takes them when their icon center is inside.
                    for (const SceneObject& object : scene.Objects()) {
                        if (object.type != ObjectType::DirectionalLight)
                            continue;
                        Vec3 screen{};
                        if (!viewport.ProjectToScreen(object.transform.position,
                                                      viewportPosition.x,
                                                      viewportPosition.y, size.x, size.y,
                                                      screen))
                            continue;
                        if (screen.x >= boxMin.x && screen.x <= boxMax.x &&
                            screen.y >= boxMin.y && screen.y <= boxMax.y &&
                            std::find(m_selectedObjectIds.begin(),
                                      m_selectedObjectIds.end(), object.id) ==
                                m_selectedObjectIds.end())
                            m_selectedObjectIds.push_back(object.id);
                    }
                    if (!m_selectedObjectIds.empty())
                        m_selectedObjectId = m_selectedObjectIds.back();
                } else {
                    // Icon picking wins over mesh picking inside its radius.
                    std::uint64_t hit = 0;
                    for (const SceneObject& object : scene.Objects()) {
                        if (object.type != ObjectType::DirectionalLight)
                            continue;
                        Vec3 screen{};
                        if (viewport.ProjectToScreen(object.transform.position,
                                                      viewportPosition.x,
                                                      viewportPosition.y, size.x, size.y,
                                                      screen) &&
                            std::hypot(current.x - screen.x, current.y - screen.y) <=
                                kDirectionalLightIconPickRadius) {
                            hit = object.id;
                            break;
                        }
                    }
                    if (hit == 0)
                        hit = viewport.Pick(scene, current.x, current.y,
                                            viewportPosition.x, viewportPosition.y, size.x,
                                            size.y, MakeBoundsProvider());
                    if (m_boxSelectionAdditive) {
                        const auto it = std::find(m_selectedObjectIds.begin(), m_selectedObjectIds.end(), hit);
                        if (hit != 0 && it == m_selectedObjectIds.end()) {
                            m_selectedObjectIds.push_back(hit);
                            m_selectedObjectId = hit;
                        } else if (it != m_selectedObjectIds.end()) {
                            m_selectedObjectIds.erase(it);
                            if (m_selectedObjectId == hit)
                                m_selectedObjectId = m_selectedObjectIds.empty()
                                    ? 0 : m_selectedObjectIds.back();
                        }
                    } else {
                        m_selectedObjectId = hit;
                        m_selectedObjectIds = hit == 0
                            ? std::vector<std::uint64_t>{} : std::vector<std::uint64_t>{hit};
                    }
                }
                m_boxSelecting = false;
            }
        }

        if (m_camera.SpeedOverlayVisible()) {
            const ImVec2 overlayPosition(viewportPosition.x + 12.0F, viewportPosition.y + 12.0F);
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            drawList->AddRectFilled(overlayPosition, ImVec2(overlayPosition.x + 138.0F,
                                     overlayPosition.y + 28.0F), IM_COL32(20, 24, 30, 210), 5.0F);
            char speedText[48]{};
            std::snprintf(speedText, sizeof(speedText), "Speed: %.1f", m_camera.Speed());
            drawList->AddText(ImVec2(overlayPosition.x + 8.0F, overlayPosition.y + 6.0F),
                              IM_COL32(240, 244, 248, 255), speedText);
        }
    }
    ImGui::EndChild();
}

} // namespace eg::editor
