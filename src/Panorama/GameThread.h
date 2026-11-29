#pragma once
#include <chrono>
#include <functional>
#include <future>
#include <memory>

// ============================================================
// GameThread — main-thread identity + bounded marshalling
//
// The pinned SKSE TaskInterface exposes no thread-id query, so the
// main-thread ID is captured once at plugin load (SKSE loads plugins
// on the main game thread). Two capabilities:
//
//   IsOnMainThread()      — am I the thread that drains the SKSE task
//                           queue? (also the thread SkyUI MCM events
//                           and Papyrus VM dispatch run on)
//   RunOnMainThread(fn, timeoutMs)
//                         — run fn on the main thread; if already
//                           there, run inline (no queue, no deadlock);
//                           otherwise AddTask + bounded future wait.
//
// Phase 2 (Camera Control, spec §9.4): camera state may only be
// touched on the game thread; this helper is the marshalling
// boundary used by PanoramaCamera / PanoramaUIGuard.
// ============================================================
namespace GameThread
{
    void SetMainThreadId(unsigned int a_id);
    bool IsOnMainThread();

    // Returns true if fn ran (inline or queued) within the timeout.
    // fn must be self-contained; exceptions escaping fn are caught
    // here (reported as not-run only if they prevent completion).
    bool RunOnMainThread(std::function<void()> a_fn,
                         std::uint32_t a_timeoutMs = 2000);
}
