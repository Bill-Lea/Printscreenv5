#include "PCH.h"
#include "Panorama/PanoramaCamera.h"
#include "Panorama/GameThread.h"

// ============================================================
// PanoramaCamera (spec §9, §4.2) — implementation
//
// Mechanism: PlayerCamera::PushCameraState(kFree) enters the
// engine's free-camera state (the "tfc" state). Phase 1 proved
// the free cam is a pure pivot (T1.5) — rotation never moves the
// optical center.
//
// MEASURED CONVENTIONS (three in-game runs + Phase 1 tfc dump;
// §9.2 discipline — every claim below is backed by data):
//
//   FreeCameraState::rotation (BSTPoint2, radians):
//     x = PITCH, POSITIVE DOWN (write +30° -> fwd_z = -0.5 in
//        run 3; write -30° -> fwd_z = +0.5; zero -> level).
//     y = YAW (rotation.y writes left pitch unchanged — the only
//        remaining DOF). SIGN/ORIGIN NOT YET MEASURED: the next
//        self-test writes known yaws and reads the true forward
//        to fit the mapping.
//
//   Camera axes (decoded from the Phase 1 tfc calibration dump):
//     world.rotate COLUMNS are [forward, up, right] — column 0
//     is the true 3D forward (unit; carries pitch). ROW 2 is the
//     PITCH VECTOR (sinP, cosP, 0) — yaw-blind; the original
//     "row 2 = forward" interpretation (runs 1-2 readbacks) was
//     wrong and is what produced the false compass-yaw reading.
//     worldToCam rows = [2/(r-l)·right, 2/(t-b)·up, fwd, fwd] —
//     frustum-scaled; column extraction from it is contaminated.
//
// SEEDING: PushCameraState does NOT seed the free state (run 2:
// origin position, level north = engine defaults). We seed
// translation + rotation ourselves from the live camera.
// ============================================================

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kDegToRad = kPi / 180.0;
    constexpr double kRadToDeg = 180.0 / kPi;
    constexpr double kMaxPitchDeg = 85.0;   // until T1.6 measures the clamp

    double Clamp1(double v) { return std::max(-1.0, std::min(1.0, v)); }

    double NormalizeAngleRad(double a_rad)
    {
        double d = std::fmod(a_rad + kPi, 2.0 * kPi);
        if (d < 0) d += 2.0 * kPi;
        return d - kPi;
    }
}

bool PanoramaCamera::Acquire(std::uint32_t a_timeoutMs)
{
    if (acquired_)
        return true;

    const bool ok = GameThread::RunOnMainThread([this, a_timeoutMs]() {
        auto* pc = RE::PlayerCamera::GetSingleton();
        if (!pc)
            return;

        // Live camera transform BEFORE the push: pivot + seed orientation.
        auto* cam = RE::Main::WorldRootCamera();
        if (!cam)
            return;
        const auto& wt = cam->world;

        const double px = wt.translate.x;
        const double py = wt.translate.y;
        const double pz = wt.translate.z;

        // TRUE forward = world.rotate column 0 (measured; carries pitch).
        const double fx = wt.rotate.entry[0][0];
        const double fy = wt.rotate.entry[1][0];
        const double fz = wt.rotate.entry[2][0];

        const double pitchUp = std::asin(Clamp1(fz));
        // Yaw seed: MEASURED convention (self-test run 5): writing
        // rotation.y = y produces fwd = (sin(y), cos(y)) — so the seed is
        // yaw = atan2(fx, fy).
        const double yawRad = std::atan2(fx, fy);

        auto saved = pc->currentState;

        // If we were already in free mode (user "tfc"), the push below is a
        // no-op state-wise; we still take ownership of rotation only.
        hadFreeState_ = pc->IsInFreeCameraMode();

        pc->PushCameraState(RE::CameraStates::kFree);

        auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
        if (!fs)
            return;

        // ---- Seed (PushCameraState does NOT do this) ----
        // Pivot rule (§4.2): position set ONCE here, never touched again.
        fs->translation.x = static_cast<float>(px);
        fs->translation.y = static_cast<float>(py);
        fs->translation.z = static_cast<float>(pz);
        // x = pitch, positive DOWN -> write -pitchUp.
        fs->rotation.x = static_cast<float>(-pitchUp);
        fs->rotation.y = static_cast<float>(yawRad);

        reqYawRad_   = yawRad;
        reqPitchRad_ = pitchUp;

        seededYawDeg_   = yawRad * kRadToDeg;
        seededPitchDeg_ = pitchUp * kRadToDeg;

        savedState_  = saved.get();
        acquired_    = true;
        restored_    = false;
    }, a_timeoutMs);

    return ok && acquired_;
}

bool PanoramaCamera::AimTo(double a_yawDeg, double a_pitchUpDeg)
{
    if (!acquired_ || restored_)
        return false;

    // Compass-hypothesis yaw (radians, written to rotation.y; measured next).
    const double yawRad = NormalizeAngleRad(a_yawDeg * kDegToRad);
    const double pitchUp = std::max(-kMaxPitchDeg,
                             std::min(kMaxPitchDeg, a_pitchUpDeg));

    const bool ok = GameThread::RunOnMainThread([this, yawRad, pitchUp]() {
        auto* pc = RE::PlayerCamera::GetSingleton();
        if (!pc || !pc->IsInFreeCameraMode())
            return;
        auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
        if (!fs)
            return;
        // Pivot rule (§4.2): rotation only — translation never touched.
        // Measured: rotation.x = pitch, POSITIVE DOWN; rotation.y = yaw.
        fs->rotation.y = static_cast<float>(yawRad);
        fs->rotation.x = static_cast<float>(-pitchUp * kDegToRad);
        reqYawRad_     = yawRad;
        reqPitchRad_   = pitchUp * kDegToRad;
    });

    return ok;
}

PanoramaCamera::Snapshot PanoramaCamera::Verify()
{
    Snapshot s;
    if (!acquired_ || restored_)
        return s;

    GameThread::RunOnMainThread([&s, this]() {
        // State's own rotation readback (diagnostic; pitch reported
        // up-positive = -rotation.x, yaw as written).
        auto* pc = RE::PlayerCamera::GetSingleton();
        if (pc && pc->IsInFreeCameraMode()) {
            auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
            if (fs) {
                s.hasStateRotation = true;
                s.stateYawDeg = NormalizeAngleRad(
                    static_cast<double>(fs->rotation.y)) * kRadToDeg;
                s.statePitchDeg = -NormalizeAngleRad(
                    static_cast<double>(fs->rotation.x)) * kRadToDeg;
            }
        }

        auto* cam = RE::Main::WorldRootCamera();
        if (!cam)
            return;
        const auto& wt = cam->world;

        s.position[0] = wt.translate.x;
        s.position[1] = wt.translate.y;
        s.position[2] = wt.translate.z;

        // MEASURED axis layout: world.rotate columns = [forward, up, right].
        // Column 0 = true 3D forward (carries pitch); column 1 = up.
        s.forward[0] = wt.rotate.entry[0][0];
        s.forward[1] = wt.rotate.entry[1][0];
        s.forward[2] = wt.rotate.entry[2][0];
        s.up[0] = wt.rotate.entry[0][1];
        s.up[1] = wt.rotate.entry[1][1];
        s.up[2] = wt.rotate.entry[2][1];

        s.yawDeg   = reqYawRad_ * kRadToDeg;
        s.pitchDeg = reqPitchRad_ * kRadToDeg;

        // MEASURED conventions (self-test runs 4–5):
        //   fwd = (sin(yaw)·cosP, cos(yaw)·cosP, sin(pitchUp))
        //   (writing rotation.y = yaw reproduces this to ~1e-6).
        const double cp = std::cos(reqPitchRad_);
        s.valid = true;
        s.assumedForward[0] = std::sin(reqYawRad_) * cp;
        s.assumedForward[1] = std::cos(reqYawRad_) * cp;
        s.assumedForward[2] = std::sin(reqPitchRad_);
    });

    return s;
}

void PanoramaCamera::Restore()
{
    if (restored_ || !acquired_)
        return;

    GameThread::RunOnMainThread([this]() {
        auto* pc = RE::PlayerCamera::GetSingleton();
        if (!pc)
            return;
        if (hadFreeState_) {
            // User was already free-flying ("tfc"): leave the free state
            // active but with our last rotation (least surprise).
            return;
        }
        auto* saved = static_cast<RE::TESCameraState*>(savedState_);
        if (saved)
            pc->SetState(saved);
        savedState_ = nullptr;
        acquired_   = false;
    });
    restored_ = true;
}
