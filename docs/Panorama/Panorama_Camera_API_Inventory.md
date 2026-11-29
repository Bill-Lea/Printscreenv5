# Panorama Camera API Inventory

**§30.1 initial deliverable** — CommonLibSSE-NG facilities for Phases 1–2
**Pin:** `e7863a71523a2896c92ea9d3105c0d121dcdba0d` (6.4.0) — all entries below verified against the pinned headers in `build/_deps/commonlibsse-src/include`
**Date:** 2026-11-25 · **Author:** 2Bob

Legend: **V** = verified in pinned header; **U** = unverified behavior, requires in-game proof (Phase 1/2).

## 1. Locating the Active Rendering Camera

| API | Status | Notes |
|---|---|---|
| `RE::Main::WorldRootCamera()` → `NiCamera*` | V (`RE/M/Main.h`) | Primary rendering camera; `worldToCam`, frustum, port live here. Calibration reads this. |
| `RE::Main::WorldRootNode()` → `SceneGraph*` | V | Scene root if node traversal is needed. |
| `RE::PlayerCamera::GetSingleton()` | V | Player camera state machine (`RE/P/PlayerCamera.h`). |
| `PlayerCamera::cameraStates[CameraStates::kTotal]`, `currentState` (via `TESCamera`) | V | State inspection; `QCameraEquals()`, `IsCurrentState(se, vr)`. |

## 2. FOV (existing, read-only) — reuse as-is

| API | Status | Notes |
|---|---|---|
| `PlayerCamera::worldFOV` (0x13C) / `firstPersonFOV` (0x140), degrees | V | Already wrapped by `src/capture/GameCamera.cpp` (`GetHorizontalFOVDegrees`). |
| `PlayerCamera::GetRuntimeData2().yaw` (0x154, radians) | V | Target heading + per-state offset; set by `UpdateYaw()`. **U** for our write path — we do not plan to use it. |

## 3. Projection / Intrinsics Ground Truth (Phase 1)

| API | Status | Notes |
|---|---|---|
| `NiCamera::worldToCam[4][4]` (`RUNTIME_DATA`, offset 0x110/0) | V | World→view matrix. Row-major Gamebryo convention — must be confirmed numerically in Phase 1 (spec §9.2: don't assume interchangeability). |
| `NiCamera::GetRuntimeData2().viewFrustum` (`NiFrustum{fLeft,fRight,fTop,fBottom,fNear,fFar,bOrtho}`) | V (`RE/N/NiFrustum.h`) | Frustum half-angles/distances → derive HFOV/VFOV. Note: `fLeft/fRight/fTop/fBottom` are angle tangents × near in NetImmerpe convention — **U**, Phase 1 verifies against requested FOV. |
| `NiCamera::GetRuntimeData2().port` (`NiRect<float>`) | V | Viewport rectangle. |
| `NiCamera::GetRuntimeData2().minNearPlaneDist / maxFarNearRatio / lodAdjust` | V | Clipping metadata for §8.2. |
| `NiCamera::world` (`NiTransform` from `NiAVObject`, offset 0x07C) | V | Camera world position + rotate — optical-center ground truth. |
| `NiCamera::WorldPtToScreenPt3(...)` / static overload with matrix+port | V | Engine's own world→screen projection; excellent cross-check for calibration. |
| `NiCamera::WindowPointToRay(x, y, origin, dir, w, h)` | V | Screen→ray; useful to sanity-check our inverse reprojection direction conventions. |
| `NiCamera::PointInFrustum / NodeInFrustum` | V | Optional planner cross-checks. |
| Explicit projection matrix field | **absent** | Audit item 14.3: derive from frustum + port; cross-validate with captures. |

## 4. Camera Orientation / Write Path (Phase 2)

| API | Status | Notes |
|---|---|---|
| `PlayerCamera::PushCameraState(CameraState)` | V | Candidate vehicle: push free-camera state for the group, pop/restore after. **U** for push-while-our-own-state interplay. |
| `CameraStates::kFirstPerson=0, kFree, kThirdPerson` (SE/AE flat enum) | V | Index shifting handled by the SE/AE overload of `IsCurrentState`. |
| `RE::FreeCameraState` (`RE/F/FreeCameraState.h`): `translation` (NiPoint3, 0x30), `rotation` (BSTPoint2<float>, 0x3C yaw/pitch), `useRunSpeed`, `lockToZPlane`, `Begin/End/Update/GetRotation/GetTranslation` | V | Fixed-position rotation vehicle. **U**: optical-center fix (pivot = camera node origin), rotation direction/sign of yaw/pitch, clamping behavior (console `tfc` clamps pitch ~±85° — pole behavior may need the Phase 2 approach of direct `NiTransform` manipulation on the camera node if clamps bite). |
| `TESCamera::SetState(TESCameraState*)` / `currentState` setter | V | Alternative: swap states directly. **U** interaction with the input handler. |
| `TESCamera::cameraRoot` (`NiPointer<NiNode>`), `SetCameraRoot()` virtual | V | Direct node transform manipulation route if state classes clamp; must preserve/restore. |
| `NiAVObject::local/world` (`NiTransform{rotate:NiMatrix3, translate, scale}`), `SetAppCulled(bool)`, `GetAppCulled()` | V | Transform read/write primitives; `SetAppCulled` = player-model hiding candidate (§12.5). **U** which node set (1st-person arms vs 3rd-person body). |
| `NiMatrix3` / `NiQuaternion` (`RE/N/NiQuaternion.h`, wxyz order, `FromRotation`, `Dot`, `Correct`) | V | Orientation math; Gamebryo conventions to be confirmed in Phase 1. |

## 5. UI / Menu Facilities (verified, reuse)

| API | Status |
|---|---|
| `RE::UI::GetSingleton()`, `showMenus` via `UIController::HideAll/RestoreAll/AreHidden` | V (code-verified) |
| `RE::UI::IsShowingMenus()` | V (referenced by spec §12.4.3; present in pinned `RE/U/UI.h`) |
| `MenuEventSink::SetMenusHidden/AreMenusHidden/IsGamePaused/SetCaptureToken/ClearCaptureToken` | V (code-verified) |
| `SKSE::GetTaskInterface()->AddTask()` | V (existing call sites) |

## 6. Console-adjacent (avoid if possible)

`ConsoleCommandQueue` exists but camera/UI work goes through native APIs above; no console commands planned (spec §12.4.1 forbids console-command UI hiding; `tfc` is not used because we need programmatic state, not toggles).

## 7. Phase 1 Proof List (calibration diagnostics to measure in-game)

1. `WorldRootCamera()->worldToCam` vs `PlayerCamera`-derived view: which is the capture camera.
2. Frustum `fLeft/fRight/fTop/fBottom` semantic (tan × near?) → effective HFOV/VFOV vs requested `fov`.
3. `port` rect vs backbuffer/desktop-duplication dimensions (letterboxing, upscaling).
4. Roll presence: `worldToCam` up-vector vs world up at rest.
5. Free-camera push/pop round trip: state, translation, orientation restoration; pitch clamp limits.
6. Frames between an orientation write and its appearance in `AcquireNextFrame` output (settle calibration).
7. `SetAppCulled` on player 1st/3rd person nodes: which node IDs hide which geometry, and clean restore.
