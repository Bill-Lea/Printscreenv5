#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ============================================================
// PanoramaFreeze (spec §4.5 Frozen Simulation, M1) — engine
// bridge for the simulation freeze + its diagnostics.
//
// M1 assessment (pipeline_output\Printscreenv5\M1_Freeze_Assessment.md):
//   - Primary mechanism: PlayerCamera::ToggleFreeCameraMode(bool
//     a_freezeTime) (pinned PlayerCamera.h:145) — the engine's own
//     "tfc <freeze>" path. Verified in the pinned CommonLib tree
//     (e7863a7); spec §30: no other API is invented.
//   - M2.1 ORDERED ENGAGE (fixes the M1 drop): toggling while a free
//     state is active INVERTS the mode (console "tfc" semantics), so the
//     freeze can never be engaged from our own pushed state. Engage()
//     therefore performs the verified sequence itself:
//       1. snapshot the ORIGINAL pivot from the live WorldRootCamera
//          (position + true forward, rotate column 0) BEFORE any toggle;
//       2. drop any active free state (ours or the user's "tfc");
//       3. toggle the frozen free cam ON from the normal state — the
//          engine's own "tfc 1" path, so the time-freeze flag is set by
//          the engine on the state it enters;
//       4. re-seed that state with the original pivot (the toggle enters
//          unseeded, like PushCameraState — Phase 2 run-2 verified).
//     The caller runs this BEFORE PanoramaCamera::Acquire, which then
//     takes ownership of the already-frozen free state (no-op push,
//     re-seed from the live camera == the same pivot).
//   - Honest metadata: stillFreeCamera/pivotSeeded report what was
//     actually achieved; the capture stage re-verifies per frame and
//     writes simulationFrozen=false the moment the freeze is not
//     observably active (§24 metadata must not lie).
//   - Hazard A (freeze must not stop presentation) and Hazard B
//     (a working freeze may starve the pixel-hash stagnation gate)
//     are measured by the capture stage's gate + FreezeDiag.json, not
//     decided here. Both hazards were closed by the 2026-12-19 in-game
//     run: presentation continues under a genuine freeze and frames
//     stay distinct (stagnationStreakMax = 0), so the gate is enforcing
//     again in freeze mode (M2.2). Actor comparison default tolerance
//     is 5.0 units (residual idle drift under tfc-freeze is ~3 units).
//
// Threading: every engine touch marshals via GameThread.
// CompareActors/SampleJson are engine-free (testable).
// ============================================================
namespace PanoramaFreeze
{
    struct ActorSample
    {
        std::uint32_t formID{ 0 };
        double x{ 0 }, y{ 0 }, z{ 0 };
    };

    struct Engagement
    {
        bool callExecuted{ false };       // the main-thread sequence ran
        bool wasFreeBefore{ false };     // a free state was active at entry (dropped by us)
        bool stillFreeCamera{ false };   // IsInFreeCameraMode() observed AFTER the sequence
        bool timeFrozen{ false };        // Main::freezeTime is set (this is what stops the world)
        bool pivotSeeded{ false };       // frozen free state re-seeded with the ORIGINAL pivot
        std::string error;                // empty, or why the sequence did not run/complete
    };

    // M2.1 ordered engage (see header comment): snapshot pivot -> drop
    // free state -> toggle frozen free cam from the normal state ->
    // re-seed the original pivot. Runs BEFORE PanoramaCamera::Acquire.
    Engagement Engage();

    // Release the freeze: leaves the free camera if it is still active and
    // puts Main::freezeTime back to its pre-Engage value. Idempotent, and a
    // no-op when Engage() never ran. Call it BEFORE PanoramaCamera::Restore,
    // which may re-enter the user's own free camera. Returns false if the
    // main thread did not run it in time (calling again retries).
    bool Release();

    // Cheap main-thread readback: free camera active AND time frozen.
    bool IsFrozen();

    // Sample up to a_max actors' positions via ProcessLists::ForAllActors.
    std::vector<ActorSample> SampleActors(std::uint32_t a_max);

    struct Delta
    {
        std::uint32_t matched{ 0 };   // actors present in both probes
        std::uint32_t moved{ 0 };     // displacement > tolerance
        double maxDisplacement{ 0 }; // units, across matched actors
    };

    // Engine-free comparison of two probes, matched by formID.
    Delta CompareActors(const std::vector<ActorSample>& a_before,
                        const std::vector<ActorSample>& a_after,
                        double a_tolerance);

    // Engine-free JSON array of a probe (diagnostics only).
    std::string SampleJson(const std::vector<ActorSample>& a_probe);
}
