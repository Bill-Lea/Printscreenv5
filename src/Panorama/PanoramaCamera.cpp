#include "PCH.h"
#include "Panorama/PanoramaCamera.h"
#include "Panorama/GameThread.h"
#include <chrono>
#include <thread>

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

bool PanoramaCamera::SavePreEngageState(std::uint32_t a_timeoutMs)
{
    // M2.3: only the FIRST snapshot before Engage is the user's. Re-running
    // after Engage (or twice in one session) would snapshot our own state.
    if (preEngageCaptured_)
        return true;

    const bool ok = GameThread::RunOnMainThread([this]() {
        auto* pc = RE::PlayerCamera::GetSingleton();
        if (!pc)
            return;
        savedState_     = pc->currentState.get();
        hadFreeState_   = pc->IsInFreeCameraMode();
        // User's own free-cam pose ("tfc"), saved verbatim for restore.
        if (hadFreeState_) {
            auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
            if (fs) {
                haveUserFreePose_ = true;
                userFreePos_[0] = fs->translation.x;
                userFreePos_[1] = fs->translation.y;
                userFreePos_[2] = fs->translation.z;
                userFreeYawRad_       = fs->rotation.y;
                userFreePitchDownRad_ = fs->rotation.x;
            }
        }
        preEngageCaptured_ = true;
    }, a_timeoutMs);

    return ok && preEngageCaptured_;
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

        // M2.3: if SavePreEngageState ran, savedState_/hadFreeState_/
        // userFreePose already hold the USER's pre-Engage state and must
        // NOT be overwritten here — whatever IsInFreeCameraMode() reports
        // now is PanoramaFreeze::Engage's frozen free state, not the
        // user's. Acquire() only takes ownership of the sweep.
        void* saved = pc->currentState.get();   // pre-push current state
        const bool wasFreeBeforePush = pc->IsInFreeCameraMode();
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

        pivot_[0] = px;
        pivot_[1] = py;
        pivot_[2] = pz;

        seededYawDeg_   = yawRad * kRadToDeg;
        seededPitchDeg_ = pitchUp * kRadToDeg;

        if (!preEngageCaptured_) {
            // No pre-Engage snapshot (legacy call path): the pre-push current
            // state IS the user's. Kept for standalone/self-test callers.
            savedState_   = saved;
            hadFreeState_ = wasFreeBeforePush;
        }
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

bool PanoramaCamera::ReacquireAfterExternalDrop(std::uint32_t a_timeoutMs)
{
    if (!acquired_)
        return false;

    const double px = pivot_[0];
    const double py = pivot_[1];
    const double pz = pivot_[2];
    // Keep aiming at the last requested orientation (reqYawRad_/reqPitchRad_)
    // — re-deriving from the live camera would follow the snap-back.
    const double yawRad   = reqYawRad_;
    const double pitchUp  = reqPitchRad_;

    const bool ok = GameThread::RunOnMainThread([this, px, py, pz, yawRad, pitchUp]() {
        auto* pc = RE::PlayerCamera::GetSingleton();
        if (!pc)
            return;

        // M2.3: a pre-Engage snapshot owns the restore state; the state the
        // external call dropped was OUR pushed free state. Never overwrite
        // savedState_ / hadFreeState_ / the user pose here.
        void* saved = nullptr;
        if (!preEngageCaptured_)
            saved = pc->currentState.get();

        pc->PushCameraState(RE::CameraStates::kFree);

        auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
        if (!fs)
            return;

        fs->translation.x = static_cast<float>(px);
        fs->translation.y = static_cast<float>(py);
        fs->translation.z = static_cast<float>(pz);
        fs->rotation.x = static_cast<float>(-pitchUp);   // x = pitch, positive down
        fs->rotation.y = static_cast<float>(yawRad);

        if (!preEngageCaptured_) {
            savedState_   = saved;
            hadFreeState_ = false;   // the external call owned the drop; we own the re-push
        }
        acquired_    = true;
        restored_    = false;
    }, a_timeoutMs);

    return ok && acquired_;
}

void PanoramaCamera::Restore()
{
    if (restored_ || !acquired_)
        return;

    restored_ = true;   // set first: a marshalling failure must not leave us
                        // "acquired" with no restore ever retried
    // The restore must survive a hitch (loading screen, menu transition):
    // RunOnMainThread gives up after its timeout, and a single miss left the
    // free camera active forever ("exit does not reset camera"). Retry
    // until the main thread has drained our task or the budget is spent.
    constexpr int      kMaxAttempts = 5;
    constexpr uint32_t kAttemptMs   = 4000;
    for (int attempt = 1; attempt <= kMaxAttempts; ++attempt) {
        const bool ok = GameThread::RunOnMainThread([this]() {
            auto* pc = RE::PlayerCamera::GetSingleton();
            if (!pc)
                return;
            if (hadFreeState_) {
                // M2.3: the user was free-flying ("tfc") before the engage.
                // PanoramaFreeze::Release() has already toggled the frozen free
                // cam off, so free mode is gone - explicitly re-enter the saved
                // free state and re-seed the SAVED user pose verbatim
                // (position + rotation as read at SavePreEngageState; no
                // convention conversion).
                auto* saved = static_cast<RE::TESCameraState*>(savedState_);
                if (saved)
                    pc->SetState(saved);   // explicit: enter the user's free state
                auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
                if (fs && haveUserFreePose_) {
                    fs->translation.x = static_cast<float>(userFreePos_[0]);
                    fs->translation.y = static_cast<float>(userFreePos_[1]);
                    fs->translation.z = static_cast<float>(userFreePos_[2]);
                    fs->rotation.y = static_cast<float>(userFreeYawRad_);
                    fs->rotation.x = static_cast<float>(userFreePitchDownRad_);
                }
                savedState_ = nullptr;
                acquired_   = false;
                return;
            }
            auto* saved = static_cast<RE::TESCameraState*>(savedState_);
            if (saved)
                pc->SetState(saved);   // M2.3: explicit SetState restore - never
                                       // depend on the freeze's toggle having
                                       // happened to land on this state.
            savedState_ = nullptr;
            acquired_   = false;
        }, kAttemptMs);
        if (ok)
            return;
        logger::warn("PanoramaCamera: restore marshalling failed (attempt {}/{}) - retrying",
                     attempt, kMaxAttempts);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    logger::error("PanoramaCamera: restore could not run on the main thread; camera may remain in free mode");
}
