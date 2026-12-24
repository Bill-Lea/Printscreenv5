# M1 — Open Questions

**Report-only.** No code modified. Date: 2026-12-18.
Scope: unresolved technical questions requiring runtime testing or additional investigation before M1 implementation.

## Priority decision (Bill)

1. **Priority call:** if the goal is panorama *visual quality*, the §12.3 render-target backend / temporal-median capture outranks sim freeze (TAA grid ~0.195 disagreement, exposure drift 0.60–1.28, overlays are wall-clock driven and NOT fixed by freeze). If the goal is *deterministic/repeatable* captures, M1 freeze is cheap and worth doing first.

## Runtime-measurement questions (T1.x–T6.x in the test plan)

2. **Does `ToggleFreeCameraMode(true)` keep the DD presentation loop alive?** Vanilla `tfc` behavior suggests yes; run-6 lesson forbids trusting it without pairwise pixel-hash measurement (Hazard A). UNVERIFIED.
3. **Does a frozen scene starve the stagnation gate?** If TAA converges on a static frozen scene, consecutive frames may become near-identical → current single-pair gate false-fails (Hazard B). The gate hashes only the first 1 MiB of pixels — will small TAA differences flip it? Must be measured; determines baseline-compare vs N-consecutive-identical redesign and the N value.
4. **Can the plugin's `kFreeCameraState` push coexist with the freezeTime variant**, or should the plugin drive `ToggleFreeCameraMode(true)` instead of pushing the plain free-camera state during frozen acquisition?
5. **SGTM interaction:** does `useGlobalTimeMultiplierTarget` (refreshed every frame from `bChangeTimeMultSlowly`) fight a plugin-set multiplier of 0? Does it merely slow rather than halt AI? UNVERIFIED.
6. **Animation depth:** do idle/body animation loops fully halt with game time stopped, or continue at frame level? Position-tolerance criterion may need bone/root-level measurement, not just actor origin.
7. **Physics:** do havok objects freeze under each candidate? (Dropped-object probe.)
8. **Environmental split:** which parts of water/wind/particle animation are game-time-driven (stop) vs wall-clock shader parts (continue)? Spec §4.5 predicts a partial stop — needs characterization so acceptance criteria are honest.
9. **Follower-specific behavior:** does follower AI (which the current bug shows moving during capture) respond identically to general NPC freeze under `tfc`-freeze? Specifically measure the follower's position drift across the freeze window (1 game-unit preliminary tolerance).
10. **Restore coherence:** after unfreeze, do actors resume packages/behavior cleanly, or do followers snap/teleport to catch up? What restore delay (if any) is needed before returning camera control to the player?
11. **Per-frame metadata wiring:** the exact reporting semantics for §24 `simulationFrozen` (requested / verified / refused-with-reason) — confirm Bill wants the three-state form rather than a boolean.

## Investigation questions (header/runtime probing, only if T1.x/T2.x fail)

12. **AI suspension route:** no supported global AI-suspension API was found in the pinned headers (commit e7863a7). If the primary candidates fail, is a per-actor suspension investigation authorized? (Assignment constraint: no undocumented offsets without demonstrated technical justification.)

## Scope questions

13. **M1 nomenclature:** "M1" does not appear in the spec, implementation plan, phase reports, or risk register. This assessment interprets it as the simulation-freeze / world-stabilization workstream (first unimplemented Phase 4 deferred item). Confirm, or redirect — the findings stand either way.

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
