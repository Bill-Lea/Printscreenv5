#include "PCH.h"
#include "Panorama/GameThread.h"
#include <atomic>
#include <condition_variable>
#include <mutex>

namespace
{
    std::atomic<unsigned int> g_mainThreadId{ 0 };

    // Hand-off state shared by the caller and the queued task.
    //
    // BUG FIX (memory corruption after a timeout): the previous version
    // returned false on timeout but left the task in the queue. Every caller
    // captures locals or `this` by reference ([&], [&s], [this]), so when the
    // main thread finally drained the queue (after a loading screen, a hitch,
    // alt-tab, a save load...) the task wrote into a stack frame or object
    // that no longer existed - silent heap/stack corruption that crashes the
    // engine later in unrelated code.
    //
    // New contract: when RunOnMainThread returns, fn has either finished or
    // will never run. On timeout the caller marks the task Abandoned if it has
    // not started; if it has already started, the caller waits for it to
    // finish (fn bodies are short reads/writes of engine state).
    struct Handoff
    {
        enum class State { kPending, kRunning, kDone, kAbandoned };

        std::mutex              mtx;
        std::condition_variable cv;
        State                   state{ State::kPending };
        bool                    ok{ false };
    };
}

namespace GameThread
{
    void SetMainThreadId(unsigned int a_id)
    {
        g_mainThreadId.store(a_id, std::memory_order_relaxed);
    }

    bool IsOnMainThread()
    {
        const auto id = g_mainThreadId.load(std::memory_order_relaxed);
        return id != 0 && id == ::GetCurrentThreadId();
    }

    bool RunOnMainThread(std::function<void()> a_fn, std::uint32_t a_timeoutMs)
    {
        if (!a_fn)
            return false;

        // Fast path: caller IS the main thread - run inline. Queuing from
        // here would self-deadlock (the task queue is drained by this very
        // thread; SkyUI MCM events run on it).
        if (IsOnMainThread()) {
            try {
                a_fn();
                return true;
            } catch (...) {
                return false;
            }
        }

        auto* task = SKSE::GetTaskInterface();
        if (!task)
            return false;

        // Shared ownership: the task may outlive this frame, but it only
        // touches fn's captures while the caller is guaranteed to be waiting.
        auto h = std::make_shared<Handoff>();

        task->AddTask([h, fn = std::move(a_fn)]() {
            {
                std::lock_guard lk(h->mtx);
                if (h->state == Handoff::State::kAbandoned)
                    return;   // caller gave up: its captures may be dead - do NOT run
                h->state = Handoff::State::kRunning;
            }

            bool ok = false;
            try {
                fn();
                ok = true;
            } catch (...) {
                ok = false;
            }

            {
                std::lock_guard lk(h->mtx);
                h->ok = ok;
                h->state = Handoff::State::kDone;
            }
            h->cv.notify_all();
        });

        std::unique_lock lk(h->mtx);
        const bool finished = h->cv.wait_for(lk, std::chrono::milliseconds(a_timeoutMs), [&] {
            return h->state == Handoff::State::kDone;
        });
        if (finished)
            return h->ok;

        if (h->state == Handoff::State::kPending) {
            // Never started: cancel it so it can never touch our captures.
            h->state = Handoff::State::kAbandoned;
            return false;
        }

        // Already running on the main thread: wait for it to finish rather
        // than return while it is still using our captures.
        h->cv.wait(lk, [&] { return h->state == Handoff::State::kDone; });
        return h->ok;
    }
}
