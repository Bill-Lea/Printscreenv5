#include "PCH.h"
#include "Panorama/PanoramaUIGuard.h"
#include "Panorama/GameThread.h"
#include "ui/UIController.h"
#include "ui/MenuEventSink.h"
#include <chrono>

// ============================================================
// PanoramaUIGuard (spec §12.4) — implementation notes
//
// - Hide/restore are ALWAYS marshalled to the main thread, even
//   though UIController writes a plain bool; this keeps ordering
//   with other queued tasks correct (§12.4.2 ordering rule).
// - The verify loop reads back AreHidden() AND
//   RE::UI::IsShowingMenus() until both agree the UI is hidden
//   (§12.4.3). Both reads happen on the main thread for a
//   consistent view.
// - Settle frames: Phase 2 has no frame-present hook yet, so the
//   wait is a time-based approximation (kApproxFrameMs per
//   settle frame at ~60fps). Phase 4 replaces this with a real
//   presented-frame count from the acquisition loop.
// ============================================================
namespace
{
    constexpr std::uint32_t kPollIntervalMs = 10;
    constexpr std::uint32_t kApproxFrameMs  = 17;  // ~60 fps
}

PanoramaUIGuard::PanoramaUIGuard(std::uint32_t a_timeoutMs,
                                std::uint32_t a_settleFrames,
                                std::uint32_t a_maxRehides)
    : timeoutMs_(a_timeoutMs)
    , settleFrames_(a_settleFrames)
    , maxRehides_(a_maxRehides)
{
}

bool PanoramaUIGuard::HideAndVerify()
{
    // Hide + verify entirely on the main thread, bounded by the caller's
    // timeout. MenuEventSink::SetMenusHidden(true) keeps the pause-menu
    // cancel protection active while the UI is ours (§12.4.1).
    const bool ok = GameThread::RunOnMainThread([]() {
        UIController::GetSingleton().HideAll();
        MenuEventSink::GetSingleton()->SetMenusHidden(true);
    }, timeoutMs_);
    if (!ok)
        return false;

    // Readback verification loop (§12.4.3). UIController::AreHidden()
    // mirrors our own write; RE::UI::IsShowingMenus() is the engine's
    // actual flag — both must agree.
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeoutMs_);
    while (std::chrono::steady_clock::now() < deadline) {
        const bool hidden = UIController::GetSingleton().AreHidden() &&
                            !RE::UI::GetSingleton()->IsShowingMenus();
        if (hidden)
            return true;
        std::this_thread::sleep_for(
            std::chrono::milliseconds(kPollIntervalMs));
    }
    return false;
}

bool PanoramaUIGuard::Acquire()
{
    if (acquired_)
        return true;  // idempotent

    if (!HideAndVerify())
        return false;  // UI_SUPPRESSION_FAILED — nothing was touched

    // Settle wait so no frame rendered before the hide is captured.
    // Time-based approximation until Phase 4 provides presented-frame
    // counting (documented deviation, see header).
    std::this_thread::sleep_for(
        std::chrono::milliseconds(settleFrames_ * kApproxFrameMs));

    acquired_ = true;
    restored_ = false;
    return true;
}

bool PanoramaUIGuard::VerifyBeforeFrame()
{
    if (!acquired_ || restored_)
        return false;

    if (!RE::UI::GetSingleton()->IsShowingMenus())
        return true;  // nominal path: still hidden

    // UI was re-enabled by someone else (§12.4.3 steps 1-4).
    if (rehides_ >= maxRehides_)
        return false;  // UI_VISIBILITY_CHANGED

    if (!HideAndVerify())
        return false;  // could not re-apply within budget

    std::this_thread::sleep_for(
        std::chrono::milliseconds(settleFrames_ * kApproxFrameMs));

    ++rehides_;
    return !RE::UI::GetSingleton()->IsShowingMenus();
}

void PanoramaUIGuard::Restore()
{
    if (restored_)
        return;
    restored_ = true;

    // MenuEventSink flag first: once cleared, the sink's pause-menu
    // cancel path is disarmed for our UI state (§12.4.1/§12.4.4).
    GameThread::RunOnMainThread([]() {
        MenuEventSink::GetSingleton()->SetMenusHidden(false);
        UIController::GetSingleton().RestoreAll();
    });
    acquired_ = false;
}
