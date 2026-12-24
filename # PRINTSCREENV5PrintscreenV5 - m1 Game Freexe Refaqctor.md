# PRINTSCREENV5
## M1 — Simulation Freeze and World Stabilization
### Technical Investigation Assignment

**Assigned to:** 2Bob  
**Project:** PrintscreenV5  
**Project directory:** `C:\CodePackages\PrintscreenV5`  
**Target runtime:** Skyrim SE/AE 1.6.1170  
**SKSE:** 2.2.6  
**CommonLibSSE-NG:** v6.4.0  
**Pinned commit:** `e7863a71523a2896c92ea9d3105c0d121dcdba0d`

**Assignment type:** Inspection and technical assessment ONLY.

---

# 1. OBJECTIVE

Investigate the existing PrintscreenV5 implementation of game simulation freezing during panorama image acquisition.

The immediate problem is that NPC followers continue moving during panorama acquisition despite the existing attempt to freeze the game.

This movement corrupts the resulting panorama because successive screenshots contain different character positions and potentially different background conditions.

We need to determine:

1. How the existing freezing mechanism operates.
2. Why it does not prevent follower movement.
3. Which Skyrim engine mechanisms are available to provide a more comprehensive simulation freeze.
4. How to maintain camera operation and rendering while the game world is stationary.
5. How to restore the original game state safely after acquisition.

Produce a technical assessment and recommended implementation strategy.

DO NOT modify the source code during this assignment.

---

# 2. STRICT PROJECT CONSTRAINTS

The following requirements are mandatory.

### Dependency control

- Preserve the existing CommonLibSSE-NG v6.4.0 dependency.
- Preserve the exact pinned Git commit.
- Do not update dependencies.
- Do not modify CMake configuration.
- Do not change the Skyrim runtime target.
- Do not introduce new third-party dependencies.

### Source protection

- Do not modify CPP, H, PSC, PPJ, CMake, INI or other project files.
- Do not install patches.
- Do not generate replacement source files.
- Do not compile or deploy experimental code.
- Do not modify the existing MO2 installation.

You may create your investigation report in a separate directory:

`C:\CodePackages\PrintscreenV5\research\simulation_freeze\M1\`

The report must not overwrite existing project documentation.

---

# 3. INVESTIGATION A — EXISTING IMPLEMENTATION

Examine the complete source code associated with:

- Panorama acquisition.
- Camera control.
- Screenshot capture.
- Game freezing.
- Game-time manipulation.
- Cancellation.
- Error handling.
- Restoration of game state.

Identify the exact source files and functions involved.

Determine whether the current implementation uses:

- PlayerCamera::ToggleFreeCameraMode()
- BSTimer::Pause()
- BSTimer::Unpause()
- BSTimer::SetGlobalTimeMultiplier()
- Any AI suspension functions.
- Any player input suspension.
- Any physics or animation controls.

Do not assume that a mechanism works merely because its function is called.

Trace the execution sequence and determine what each operation actually does.

### Required findings

Produce a table:

| Function/API | Source location | Called? | Purpose | Verified behavior |
|---|---|---|---|---|

Explain the actual sequence of operations when panorama acquisition begins and ends.

Identify any missing restoration paths.

---

# 4. INVESTIGATION B — SKYRIM ENGINE CAPABILITIES

Examine the pinned CommonLibSSE-NG headers and available implementation information.

Investigate the following areas.

### B1. Game-time control

Examine:

- BSTimer
- Global time multiplier
- Timer pause/unpause
- Game-time progression

Determine whether these mechanisms stop:

- NPC movement.
- AI processing.
- Character animation.
- Physics.
- Rendering.
- Camera updates.

Distinguish documented behavior from assumptions.

### B2. NPC AI suspension

Investigate available mechanisms for suspending NPC AI processing.

Consider:

- Actor AI processing.
- High-process and middle-process actors.
- AI packages.
- Movement and pathfinding.
- Combat behavior.
- Follower behavior.

Determine whether Skyrim provides a supported global mechanism or whether individual actor suspension would be necessary.

Identify the risks of suspending and subsequently resuming AI.

### B3. Player control

Investigate how to prevent unintended player movement while retaining camera control.

Determine whether player input suspension can be separated from camera input.

### B4. Physics and animation

Investigate whether physics simulation and character animation can be suspended independently.

Identify available CommonLib interfaces.

Do not recommend manipulating undocumented memory locations or arbitrary engine offsets without a demonstrated technical justification.

### B5. Rendering and camera independence

This is especially important.

Determine whether the following can continue while simulation is stopped:

- Free-camera rotation.
- Camera positioning.
- Scene rendering.
- DirectX rendering.
- Desktop Duplication capture.
- Screenshot acquisition.

Identify any mechanisms that could inadvertently stop the rendering pipeline.

---

# 5. INVESTIGATION C — FREEZE MECHANISM COMPARISON

Prepare a comparison of the following candidate mechanisms.

| Mechanism | Primary purpose | Expected effect | Risks |
|---|---|---|---|
| Free camera freezeTime | Camera-related time freezing | To be established | Incomplete simulation freeze |
| Global time multiplier = 0 | Stop game-time progression | To be established | AI may continue |
| AI suspension | Stop NPC decision processing | To be established | Actor state restoration |
| Timer pause | Suspend timer-driven processing | To be established | Rendering/camera interference |
| Combined approach | Comprehensive simulation freeze | To be established | Interaction between systems |

For every mechanism, identify:

1. Relevant CommonLib class.
2. Relevant function or property.
3. Header location.
4. Whether the API is documented.
5. Whether behavior is known or requires experimentation.
6. Whether it is suitable for PrintscreenV5.

Do not invent APIs.

If an API cannot be verified, explicitly mark it UNVERIFIED.

---

# 6. INVESTIGATION D — RESTORATION AND FAILURE SAFETY

Investigate how PrintscreenV5 can preserve and restore the original game state.

The proposed design must account for:

- Original time multiplier.
- Existing pause state.
- Existing AI processing state.
- Player input state.
- Camera mode and position.
- Any other modified engine state.

Consider:

- Successful completion.
- User cancellation.
- Capture failure.
- Camera failure.
- Plugin exceptions.
- Interrupted Papyrus execution.

Investigate whether timer pause operations are nested or reference-counted.

Do not assume that calling Unpause() is always safe.

Recommend a restoration mechanism that does not inadvertently change states established by other Skyrim systems or mods.

---

# 7. INVESTIGATION E — PROPOSED ARCHITECTURE

Evaluate the suitability of a separate component:

SimulationFreezeController

Proposed conceptual interface:

    SaveState()
    Freeze()
    VerifyFrozen()
    Restore()
    IsFrozen()

These are conceptual operations, not requirements to implement code.

Recommend:

- Internal state management.
- Freeze sequencing.
- Verification methods.
- Restoration sequencing.
- Error handling.
- Diagnostic logging.
- Interaction with PanoramaScanner.

Explain whether the controller should operate on the engine thread and identify any threading restrictions.

---

# 8. INVESTIGATION F — TESTING STRATEGY

Propose a repeatable test procedure.

The primary test environment should include:

- Player character.
- One active follower.
- Several nearby NPCs.
- An outdoor environment.

Propose tests for:

1. Existing freeze mechanism.
2. Free-camera freezeTime.
3. Global time multiplier set to zero.
4. AI suspension.
5. Timer pause.
6. Combined freezing mechanisms.

For each test, specify:

- What is changed.
- What remains operational.
- What is measured.
- How success is determined.
- How the original state is restored.

Recommend measuring actor world positions before, during and after each test.

A preliminary positional tolerance of one game unit is proposed.

Also investigate whether animation, physics and environmental effects require separate acceptance criteria.

---

# 9. REQUIRED DELIVERABLES

Produce the following files.

### 1. M1_Executive_Summary.md

A concise overview of:

- Current problem.
- Principal findings.
- Probable causes.
- Recommended approach.
- Major risks.

### 2. M1_Existing_Implementation_Analysis.md

Detailed source-code investigation.

Include file paths, function names and relevant code references.

### 3. M1_Engine_API_Investigation.md

Document relevant Skyrim and CommonLib APIs.

Distinguish verified capabilities from hypotheses.

### 4. M1_Freeze_Mechanism_Comparison.md

Comparison of candidate freezing mechanisms and their expected behavior.

### 5. M1_Proposed_Architecture.md

Recommended SimulationFreezeController architecture and integration strategy.

### 6. M1_Test_Plan.md

Detailed experimental test procedures and acceptance criteria.

### 7. M1_Open_Questions.md

List unresolved technical questions requiring runtime testing or additional investigation.

---

# 10. FINAL RECOMMENDATION

Conclude with a recommended implementation strategy.

The preferred objective is a layered freeze that:

- Prevents follower movement.
- Prevents NPC movement.
- Prevents player movement.
- Stops unwanted simulation updates.
- Maintains camera control.
- Maintains rendering.
- Allows reliable screenshot capture.
- Restores the original game state.

Do not assume that setting the global time multiplier to zero is sufficient.

Do not assume that pausing the global timer is safe.

The final recommendation must be supported by the investigation.

---

# 11. COMPLETION REPORT

When finished, report:

1. Investigation completed.
2. Files examined.
3. Existing freezing mechanism identified.
4. Probable cause of follower movement.
5. Candidate engine mechanisms.
6. Recommended combination.
7. Unresolved questions.
8. Recommended next development milestone.

Explicitly confirm:

**NO SOURCE FILES WERE MODIFIED.**

Do not proceed to M2 without authorization.