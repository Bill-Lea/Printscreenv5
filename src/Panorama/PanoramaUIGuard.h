#pragma once
#include <chrono>
#include <cstdint>

// ============================================================
// PanoramaUIGuard — group-level HUD suppression (spec §12.4)
//
// One guard per panorama group:
//   - Acquire():  hide UI (UIController::HideAll + MenuEventSink
//                 SetMenusHidden(true)), wait until AreHidden()
//                 and RE::UI::IsShowingMenus() read false, then
//                 wait settleFrames presented frames so no
//                 pre-hide frame can be captured.
//   - VerifyBeforeFrame(): per-frame §12.4.3 check; counts
//                 re-hides; returns false past the budget
//                 (UI_VISIBILITY_CHANGED).
//   - Restore():  idempotent; MenuEventSink SetMenusHidden(false)
//                 + UIController::RestoreAll. UIController saves
//                 the previous showMenus value, so a user who had
//                 the UI off ("tm") keeps it off afterwards.
//
// All engine touch happens on the main thread via GameThread.
// The guard itself is not thread-safe: single owner (the
// panorama controller / self-test).
// ============================================================
class PanoramaUIGuard
{
public:
    // timeoutMs: hide/verify budget (§12.4.3 default 2000)
    // settleFrames: frames to wait after verified hide
    // maxRehides:   re-apply budget (§12.4.3 default 2)
    PanoramaUIGuard(std::uint32_t a_timeoutMs = 2000,
                    std::uint32_t a_settleFrames = 2,
                    std::uint32_t a_maxRehides = 2);

    // True: UI hidden & verified & settled. False: UI_SUPPRESSION_FAILED
    // (no camera state has been touched at this point, per §12.4.3).
    bool Acquire();

    // True: safe to capture the next frame (UI still hidden).
    // False: UI was re-enabled and the budget is exhausted.
    bool VerifyBeforeFrame();

    // Count of times the UI was re-enabled and successfully re-hidden
    // during this group (metadata: reported per-request).
    std::uint32_t RehideCount() const { return rehides_; }

    // Idempotent restore. Safe to call multiple times, on failure, and
    // from a destructor path.
    void Restore();

    ~PanoramaUIGuard() { Restore(); }

    PanoramaUIGuard(const PanoramaUIGuard&)            = delete;
    PanoramaUIGuard& operator=(const PanoramaUIGuard&) = delete;

private:
    bool HideAndVerify();   // hide + readback verify (no settle)

    std::uint32_t timeoutMs_;
    std::uint32_t settleFrames_;
    std::uint32_t maxRehides_;
    std::uint32_t rehides_{ 0 };
    bool          acquired_{ false };
    bool          restored_{ false };
};
