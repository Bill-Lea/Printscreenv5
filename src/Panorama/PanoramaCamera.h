#pragma once
#include <cmath>
#include <cstdint>

// ============================================================
// PanoramaCamera — fixed-pivot camera control (spec §9, §4.2)
//
// Phase 1 findings this builds on (Panorama_Calibration_Report):
//   - WorldRootCamera is a pure pivot: rotation never translates
//     the optical center (T1.5, risk R1 closed).
//   - Free camera keeps zero roll through yaw/pitch changes;
//     rotation is yaw-then-pitch Euler.
//   - Frustum values are tan(halfAngle) (convention B).
//
// Mechanism (Phase 0 audit / plan §3 decision 1):
//   Acquire()  pushes PlayerCamera's free-camera state (kFree) via
//              PushCameraState, snapshotting the previous current
//              state for restoration. The free state's translation
//              member is seeded from the live camera's world
//              position, rotation from yaw/pitch angles derived
//              from the live camera matrix.
//   AimTo(yawDeg, pitchDeg)
//              sets the free state's rotation (BSTPoint2 radians:
//              x=yaw, y=pitch) on the main thread. Position is
//              never touched after Acquire — pivot-only rotation
//              (§4.2).
//   Verify()   reads back the WorldRootCamera world transform and
//              compares position + orientation against the
//              request (exit gate: pos deviation ≤0.01 units,
//              orientation error ≤0.05°).
//   Restore()  idempotent: pops the free state back to the
//              snapshotted state (game-thread task).
//
// Thread model (spec §9.4): every engine access goes through
// GameThread::RunOnMainThread. The controller calls from its own
// worker; Verify is callable from any thread.
// ============================================================
class PanoramaCamera
{
public:
    struct Snapshot
    {
        bool   valid{ false };
        double position[3]{ 0, 0, 0 };
        double forward[3]{ 0, 0, 0 };   // unit world-space forward
        double up[3]{ 0, 0, 0 };
        double assumedForward[3]{ 0, 0, 0 };  // yaw/pitch→fwd per assumed convention (§9.2 caveat)
        double yawDeg{ 0 };
        double pitchDeg{ 0 };

        // Direct FreeCameraState::rotation readback (diagnostics for the
        // pitch-write question; measured convention, degrees).
        bool   hasStateRotation{ false };
        double stateYawDeg{ 0 };
        double statePitchDeg{ 0 };
    };

    // Push free-camera state. Returns false if the PlayerCamera is
    // missing or the push could not be marshalled in time.
    bool Acquire(std::uint32_t a_timeoutMs = 2000);

    // Aim at absolute yaw/pitch (degrees). Returns false if the
    // state was not acquired or marshalling failed. Position is
    // NOT modified — pivot-only (§4.2).
    bool AimTo(double a_yawDeg, double a_pitchDeg);

    // Read back the live WorldRootCamera transform. Returns
    // valid=false when no camera exists (main menu).
    Snapshot Verify();

    // Idempotent restore of the pre-acquire camera state.
    void Restore();

    // M2.3: snapshot the user's ORIGINAL camera state BEFORE
    // PanoramaFreeze::Engage() runs. Engage drops a user free state and
    // re-enters free mode itself, so a snapshot taken at Acquire() time
    // would record OUR frozen free state, never the user's (this is the
    // hadFreeState_ misattribution: Acquire saw Engage's free state and
    // "restored" nothing). Call this BEFORE Engage(); Acquire/Restore then
    // treat this snapshot — not the freeze's state — as the restore target.
    // Saves the current state object (SetState restore) plus, when the user
    // was already free-flying ("tfc"), their free-cam pose, which Restore
    // re-seeds verbatim.
    bool SavePreEngageState(std::uint32_t a_timeoutMs = 2000);

    // Re-push + re-seed the free state after an EXTERNAL call dropped it
    // (M1: ToggleFreeCameraMode(true) may toggle the state away rather than
    // only freeze time — console "tfc" semantics; observed, not assumed).
    // Same seeding as Acquire, from the CURRENT live camera transform, so the
    // pivot stays where the (possibly re-pushed) camera is. Returns false if
    // the re-push or seeding failed.
    bool ReacquireAfterExternalDrop(std::uint32_t a_timeoutMs = 2000);

    bool IsAcquired() const { return acquired_; }

    // World heading / pitch (degrees, measured convention) of the live
    // camera at Acquire - the view direction the sweep is centred on.
    double SeededYawDeg() const { return seededYawDeg_; }
    double SeededPitchDeg() const { return seededPitchDeg_; }

    PanoramaCamera() = default;

    ~PanoramaCamera() { Restore(); }

    PanoramaCamera(const PanoramaCamera&)            = delete;
    PanoramaCamera& operator=(const PanoramaCamera&) = delete;

private:
    // Yaw/pitch (radians) currently requested (for Verify deltas).
    double reqYawRad_{ 0 };
    double reqPitchRad_{ 0 };

    // Seed orientation captured at Acquire (degrees) — the sweep's
    // "center" reference when the caller doesn't specify one.
    double seededYawDeg_{ 0 };
    double seededPitchDeg_{ 0 };

    // Pivot locked at Acquire (§4.2). ReacquireAfterExternalDrop re-seeds
    // THIS position, never the live camera's (a dropped free state may have
    // snapped the view camera back to the player — re-reading it would move
    // the pivot and defeat the pivot-drift gate).
    double pivot_[3]{ 0, 0, 0 };

    // Saved pre-acquire state for restoration.
    void*   savedState_{ nullptr };   // RE::TESCameraState* (opaque; typed in .cpp)
    bool    hadFreeState_{ false };
    bool    acquired_{ false };
    bool    restored_{ false };

    // M2.3 pre-Engage snapshot: true once SavePreEngageState ran. While
    // set, Acquire/ReacquireAfterExternalDrop never overwrite savedState_/
    // hadFreeState_ — the state they observe is our own freeze, not the
    // user's.
    bool    preEngageCaptured_{ false };

    // User's free-cam pose at snapshot time (hadFreeState_ true): restored
    // verbatim so "tfc" users return to their own viewpoint instead of our
    // last sweep orientation.
    bool    haveUserFreePose_{ false };
    double  userFreePos_[3]{ 0, 0, 0 };
    double  userFreeYawRad_{ 0 };      // rotation.y as-is
    double  userFreePitchDownRad_{ 0 }; // rotation.x as-is (positive DOWN)

    // The user's VIEW inside the saved state. Re-entering a third-person
    // state is not enough: the engine resets the orbit around the player and
    // the zoom when the state begins, so the camera came back behind the
    // player instead of where the user had put it. Saved before Engage,
    // written back by Restore. Raw engine values, no conversion.
    struct UserView
    {
        bool   valid{ false };              // actor angles + camera direction read
        float  actorPitch{ 0 };             // PlayerCharacter data.angle.x
        float  actorYaw{ 0 };               // PlayerCharacter data.angle.z
        double forward[3]{ 0, 0, 0 };       // rendered view direction (check only)
        double position[3]{ 0, 0, 0 };      // rendered camera position (check only)

        bool   thirdPerson{ false };        // the fields below are valid
        float  freeRotX{ 0 }, freeRotY{ 0 };
        bool   freeRotEnabled{ false };
        float  targetYaw{ 0 }, currentYaw{ 0 };
        float  targetZoom{ 0 }, currentZoom{ 0 }, savedZoom{ 0 }, pitchZoom{ 0 };
    };
    UserView userView_;

    void SaveUserView();                    // main thread only
    void ApplyUserView();                   // main thread only
    void VerifyRestoredView();              // worker thread; re-applies if needed
};
