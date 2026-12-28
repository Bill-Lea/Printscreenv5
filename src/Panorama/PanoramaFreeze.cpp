#include "PCH.h"
#include "Panorama/PanoramaFreeze.h"
#include "Panorama/GameThread.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>

// ============================================================
// PanoramaFreeze — implementation.
//
//   - M2.1 ORDERED ENGAGE: toggling while free mode is active inverts
//     the mode ("tfc" semantics), so Engage() never calls the toggle from
//     a free state. Sequence (all main-thread):
//       snapshot original pivot -> drop free state -> toggle frozen free
//       cam from the normal state -> re-seed original pivot.
//     §30 discipline: entry points verified in the pinned CommonLib tree
//     (e7863a7). Everything is observed, never assumed (§9.2).
// ============================================================

namespace
{
    // M2.2: raised from 0.01 to 5.0 units. In-game verification
    // (2026-12-19 run, M2.1 build) proved tfc-freeze pins actors to within
    // ~3 units of residual idle drift (max displacement 2.92 units across
    // 32 matched actors) that the engine does not eliminate. 5 units
    // accepts that drift while still catching any genuine unfreeze
    // (the 2026-12-18 failure showed 1468 units when the toggle dropped
    // the state). Bill's acceptance decision, close-out 2026-12-19.
    constexpr double kActorToleranceDefault = 5.0;   // units; M2.2 acceptance

    // Release must outlast a hitch: giving up leaves the world frozen.
    constexpr std::uint32_t kReleaseTimeoutMs = 10000;

    // True from just before our engaging toggle until Release() has run.
    std::atomic<bool> g_engaged{ false };
    // Main::freezeTime as it was before Engage (true if the user had already
    // typed "tfc 1"). Written and read on the main thread only.
    bool g_timeWasFrozen = false;
}

namespace PanoramaFreeze
{
    Engagement Engage()
    {
        Engagement e;
        e.callExecuted = GameThread::RunOnMainThread([&]() {
            auto* pc = RE::PlayerCamera::GetSingleton();
            if (!pc) {
                e.error = "PLAYER_CAMERA_MISSING";
                return;
            }
            auto* main = RE::Main::GetSingleton();
            if (!main) {
                e.error = "MAIN_MISSING";
                return;
            }

            // ---- M2.1 step 1: snapshot the ORIGINAL pivot + true forward
            // (world.rotate column 0, Phase 2 measured convention) from
            // the live WorldRootCamera BEFORE any state change.
            double px = 0, py = 0, pz = 0;
            double fx = 0, fy = 0, fz = 0;
            if (auto* wc = RE::Main::WorldRootCamera()) {
                const auto& wt = wc->world;
                px = wt.translate.x; py = wt.translate.y; pz = wt.translate.z;
                fx = wt.rotate.entry[0][0];
                fy = wt.rotate.entry[1][0];
                fz = wt.rotate.entry[2][0];
            } else {
                e.error = "WORLD_CAMERA_MISSING";
                return;
            }

            // ---- M2.1 step 2: drop any active free state (ours or the
            // user's "tfc"). ToggleFreeCameraMode only ENGAGES the frozen
            // free cam from a normal state; called from a free state it
            // inverts the mode instead (console toggle semantics).
            g_timeWasFrozen = main->GetRuntimeData().freezeTime;
            g_engaged.store(true);   // from here on Release() has work to do
            e.wasFreeBefore = pc->IsInFreeCameraMode();
            if (e.wasFreeBefore)
                pc->ToggleFreeCameraMode(false);

            // ---- M2.1 step 3: toggle the frozen free cam ON from the
            // normal state (the engine's own "tfc 1" path — the time-freeze
            // flag is set by the engine on the state it enters).
            pc->ToggleFreeCameraMode(true);

            e.stillFreeCamera = pc->IsInFreeCameraMode();
            if (!e.stillFreeCamera) {
                e.error = "FREE_CAM_NOT_ACTIVE_AFTER_TOGGLE";
                return;
            }

            // The free camera alone does not stop the world; Main::freezeTime
            // does. The toggle should have set it - make sure that it is set.
            main->GetRuntimeData().freezeTime = true;
            e.timeFrozen = true;

            // ---- M2.1 step 4: re-seed the ORIGINAL pivot (the toggle
            // enters unseeded — PushCameraState run-2 verified). Yaw from
            // atan2(fx, fy), pitch-up from asin(fz) — PanoramaCamera's
            // measured conventions (x = pitch, positive DOWN).
            auto* fs = static_cast<RE::FreeCameraState*>(pc->currentState.get());
            if (!fs) {
                e.error = "FREE_STATE_MISSING_AFTER_TOGGLE";
                return;
            }
            const double pitchUp = std::asin(std::max(-1.0, std::min(1.0, fz)));
            const double yawRad   = std::atan2(fx, fy);
            fs->translation.x = static_cast<float>(px);
            fs->translation.y = static_cast<float>(py);
            fs->translation.z = static_cast<float>(pz);
            fs->rotation.x = static_cast<float>(-pitchUp);
            fs->rotation.y = static_cast<float>(yawRad);
            e.pivotSeeded = true;
            e.error.clear();
        });
        if (!e.callExecuted && e.error.empty())
            e.error = "MAIN_THREAD_TIMEOUT";
        return e;
    }

    bool Release()
    {
        if (!g_engaged.load())
            return true;   // nothing of ours to release

        return GameThread::RunOnMainThread([]() {
            if (!g_engaged.exchange(false))
                return;
            // ToggleFreeCameraMode is a TOGGLE: called when the free camera is
            // already off it would switch it ON. Only call it to leave.
            auto* pc = RE::PlayerCamera::GetSingleton();
            if (pc && pc->IsInFreeCameraMode())
                pc->ToggleFreeCameraMode(false);
            if (auto* main = RE::Main::GetSingleton())
                main->GetRuntimeData().freezeTime = g_timeWasFrozen;
        }, kReleaseTimeoutMs);
    }

    bool IsFrozen()
    {
        bool frozen = false;
        const bool ran = GameThread::RunOnMainThread([&]() {
            auto* pc = RE::PlayerCamera::GetSingleton();
            auto* main = RE::Main::GetSingleton();
            frozen = pc && main && pc->IsInFreeCameraMode() &&
                     main->GetRuntimeData().freezeTime;
        });
        return ran && frozen;
    }

    std::vector<ActorSample> SampleActors(std::uint32_t a_max)
    {
        std::vector<ActorSample> out;
        if (a_max == 0)
            return out;
        GameThread::RunOnMainThread([&]() {
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl)
                return;
            out.reserve(a_max);
            pl->ForAllActors([&](RE::Actor* a_actor) {
                if (!a_actor)
                    return RE::BSContainer::ForEachResult::kContinue;
                ActorSample s;
                s.formID = a_actor->formID;
                const auto& p = a_actor->GetPosition();
                s.x = p.x; s.y = p.y; s.z = p.z;
                out.push_back(s);
                return out.size() < a_max
                    ? RE::BSContainer::ForEachResult::kContinue
                    : RE::BSContainer::ForEachResult::kStop;
            });
        });
        return out;
    }

    Delta CompareActors(const std::vector<ActorSample>& a_before,
                        const std::vector<ActorSample>& a_after,
                        double a_tolerance)
    {
        Delta d;
        if (!(a_tolerance > 0.0))
            a_tolerance = kActorToleranceDefault;   // M2.2: 5.0 units (idle-drift acceptance)
        std::map<std::uint32_t, const ActorSample*> before;
        for (const auto& s : a_before)
            before[s.formID] = &s;
        for (const auto& a : a_after) {
            auto it = before.find(a.formID);
            if (it == before.end())
                continue;   // actor appeared/disappeared between probes
            ++d.matched;
            const ActorSample* b = it->second;
            const double dx = a.x - b->x, dy = a.y - b->y, dz = a.z - b->z;
            const double disp = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (disp > d.maxDisplacement)
                d.maxDisplacement = disp;
            if (disp > a_tolerance)
                ++d.moved;
        }
        return d;
    }

    std::string SampleJson(const std::vector<ActorSample>& a_probe)
    {
        std::string j = "[";
        char buf[96];
        for (std::size_t i = 0; i < a_probe.size(); ++i) {
            const auto& s = a_probe[i];
            std::snprintf(buf, sizeof(buf), "%s{\"formID\":%u,\"pos\":[%.3f,%.3f,%.3f]}",
                          i ? "," : "", s.formID, s.x, s.y, s.z);
            j += buf;
        }
        j += "]";
        return j;
    }
}
