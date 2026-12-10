# Shot-and-Miss SFX Implementation Plan

**Status:** Research and implementation plan only. No gameplay hooks or sound-trigger logic have been changed by this document.

**Baseline:** v95.3 working build, source commit `8708de91d919e70cd67f823d0138f038faf2644c`.
**Preserved source branch:** `backup/v95.3-working-2026-12-10`.
**Runtime architecture constraint:** Keep exactly the existing two native libraries. Do not create a third library.

## 1. User-requested behavior

The feature is limited to missed jumpshots by the user-controlled shooter:

| Confirmed result | Sound asset name | Required trigger |
|---|---|---|
| Airball | `fahh.mp3` | A confirmed missed jumpshot with reliable airball evidence |
| Rim/backboard miss | `brick.mp3` | A confirmed missed jumpshot with rim or backboard contact |
| Made basket | None | Never play a miss sound |

Do not play either sound for layups, dunks, floaters, post shots, or shots by non-user-controlled players. Running floaters need explicit classification validation; do not assume the generic layup flag alone excludes every floater.

## 2. Existing assets and requested rename

The project notes identify two user-provided source assets in the repository's `Open src/` folder:

- Current name: `fahh-pump.mp3`; intended role: airball; requested new name: `fahh.mp3`.
- Current name: `brick-on-metal-sound-effect12.mp3`; intended role: rim/backboard-contact miss; requested new name: `brick.mp3`.

The names above define the intended rename. The binary asset files themselves have not yet been renamed in this planning-only update; confirm their exact repository paths and move them without transcoding or modifying their bytes before the next native build.

## 3. Research map supplied for the original game ELF

The following addresses and interpretations were supplied by the user from their reverse-engineering analysis. They are leads, not yet independently revalidated against the exact clean original ELF/build ID in this update. Recheck each function signature, instruction boundary, call site, and global offset against the preserved target binary before adding hooks.

### Shot chance and launch outcome

- `HUR_CalculateShotChance`: `0x120c478`
- `PHY_LaunchShot`: `0x1354d30`
- `Phy_DetermineShotSimulationOutcome`: `0x135b550`
- `HUR_CalculateShotRoll`: `0x120920c`
- Launch-time outcome storage: base + `0x3814f58` (described as `0x3814bb0 + 0x3a8`), 1 = make, 0 = miss.
- The supplied analysis describes the launch outcome as a comparison of roll against chance, with possible forced-outcome flags `0x20` / `0x40`. Do not alter the chance, roll, forced flags, or outcome.

### Predicted and live ball state

- `PHY_GetPredictedShotMade`: `0x135f1dc`
- Predicted outcome storage: base + `0x3815354` (described as `0x3815060 + 0x2f4`).
- `PHY_IsShotGoingIn`: `0x1356bf4`
- AI ball pointer global: `0x25eddf0`
- The supplied analysis describes live ball state fields at offsets `0x1f4`, `0x1e4`, and `0x1ec`. `PHY_IsShotGoingIn` is not by itself a terminal miss signal; do not use a transient in-flight value as the final SFX decision.

### Collision, deflection, and physics outcome

- `PHY_DeflectShot`: `0x1360a24`
- `EVT_BallDeflectedOffPlayer`: `0x11e9e04`
- `REF_HandleBallDeflection`: `0x13a1334`
- `HistoryShotOutcome_GetBitfield`: `0x14b5fcc`
- History bitfield global: base + `0x389d888`
- `Phy_CalculateShotOffsetType`: `0x135f3f0`
- `Phy_UpdateShotSimulation`: `0x135b6a4`
- `ShotOutcomePhysics_GetShotPhysics`: `0x14ead98`
- Supplied shot-physics structure: base + `0x28f0164`; AirBall flag at +`0x14`, Swish at +`0x18`, RightThrough at +`0x1c`.

Deflections must not be misclassified as ordinary rim/backboard misses. Confirm which collision/physics fields represent actual rim or backboard contact and which indicate block/deflection before wiring sound playback.

### Shooter and shot-type filtering

- `Profile_IsUserProfileControlled(AI_PLAYER*)`: `0x138b658`
- `Hur_IsShotAJumpshot(const AI_PLAYER*)`: `0x120917c`
- `MVS_GetScoringAnimType(actor)`: `0x1319674`
- `MVS_GetShotType(actor)`: `0x131ba48`
- `MVS_IsDunkAnimType(type)`: `0x1429af0`
- `MVS_IsLayupAnimType(type)`: `0x1429b14`
- `MVS_IsShotAnimType(type)`: `0x1429b38`
- `MVS_IsPostShotAnimType(type)`: `0x1429b60`
- Supplied animation type reads: actor + `0x30`, then offsets `0x470` (scoring animation type) and `0x478` (shot type).
- Running floater may use layup-related bits 6..13, 36, or 38; log and identify its exact animation classification before relying on these helpers.

## 4. Difficulty compatibility

The user supplied analysis that all five difficulties—Rookie, Pro, All-Star, Superstar, and Hall of Fame—share the same launch, outcome, physics, and animation-type functions and offsets:

- `GlobalData_GetDifficulty`: `0xde82a8`
- `AI_GetDifficultyGradient`: `0x1129b08`
- Difficulty changes earlier shot-chance/tuning inputs in `HUR_CalculateShotChance`; it does not select a separate post-launch outcome path.

This is useful as a hypothesis for shared hook coverage, but validate the common call paths against the exact target ELF. Do not change difficulty or shot probability. Hall of Fame is the user's current play difficulty; implementation should remain difficulty-independent.

## 5. Planned per-shot state machine

1. **Begin shot:** identify a new launch and allocate/reset one compact per-shot context.
2. **Validate shooter:** require user-controlled shooter.
3. **Validate shot type:** require confirmed jumpshot; explicitly reject layup, dunk, floater, post shot, and other excluded types.
4. **Capture launch outcome:** record the game's existing make/miss decision without modifying it.
5. **Track flight:** collect airball, rim/backboard-contact, and deflection evidence for that same shot.
6. **Wait for terminal result:** do not decide from transient `PHY_IsShotGoingIn` state alone.
7. **Classify once:** made = silent; confirmed miss + airball = `fahh.mp3`; confirmed miss + rim/backboard contact = `brick.mp3`; ambiguous/blocked/deflected/unknown = silent.
8. **Emit once:** mark the shot context as consumed before queueing audio so duplicate callbacks cannot retrigger.
9. **Reset safely:** new shot, possession/game reset, teardown, or stale-context timeout clears the prior context.

## 6. Audio implementation constraints

- Reuse the existing audio subsystem and worker; no new runtime library.
- Preload or reuse audio resources; avoid per-frame/per-shot allocations.
- Do not call OpenSL/audio APIs from game hooks, input callbacks, or render callbacks. Queue a request to the existing audio worker.
- At most one miss sound per shot. Avoid overlapping, duplicate, delayed stale, or prior-shot playback.
- Respect audio preview and gameplay sound selection settings; define the interaction explicitly before coding.
- Keep the two sound assets unchanged except for filename/path rename.

## 7. Validation gates before implementation/build

- Verify original clean ELF hash, build ID, architecture, SONAME, and exact target version.
- Revalidate every address, function prototype, register argument, global offset, and structure field.
- Confirm jumpshot/layup/dunk/floater/post-shot classification with controlled logs, including running floaters.
- Confirm terminal make/miss signal and distinguish rim/backboard contact, airball, block, and deflection.
- Add a test matrix for all five difficulties and each result class.
- Check one-shot/one-sound behavior, no stale callbacks, no overlapping sounds, and no SFX on makes or excluded shot types.
- Build and statically inspect only the existing two ARM64 libraries. Actual gameplay validation remains separate and must be reported honestly.

## 8. Scope explicitly excluded

- No change to shot chance, shot roll, make/miss probability, difficulty, forced-outcome flags, or physics.
- No shotmeter added to layups or floaters.
- No third custom library, injector APK, or additional runtime component.
- No gameplay SFX implementation in this documentation-only step.


## 9. Shot-quality probability and native RNG decision

The user approved the following target probability model for the shot-and-miss design:

| Release grade | Intended make probability |
|---|---:|
| Excellent / Perfect | 100% |
| Slightly Early A+ | 67% |
| Slightly Early A | 51% |
| Slightly Early A− | 35% |
| Slightly Early B | 17.5% |
| Slightly Early C+ | 5% |
| Slightly Late | Same grade-based values as the corresponding Slightly Early grade |
| Very Early | 0% |
| Very Late | 0% |

The user explicitly requires Excellent to remain 100%, and Very Early / Very Late to remain 0%. Do not rebalance these values without asking.

### Use the game's existing RNG — do not add a second roll
The roulette analogy explains the probability split: for a 67% A+ shot, conceptually 67 of 100 outcomes are makes and 33 are misses. A 0–99 integer example (0–66 make, 67–99 miss) is illustrative only. **Do not implement a new random-number generator or roll a second time.** Read/observe the game's existing chance, roll, and authoritative make/miss result. Never reroll, force, or override the result.

### Verify what Shot Quality means
These percentages are the user-approved target model from the Shot Quality grades discussed. It remains unverified whether the displayed Shot Quality percentage is the exact internal make probability used by `HUR_CalculateShotChance`. Verify the relationship against the exact target ELF and runtime data before treating the displayed number as the game's actual probability. A displayed quality rating must not be assumed to be a true probability without evidence.

### Timing eligibility and SFX rules
- Only Slightly Early and Slightly Late user-controlled jumpshots are eligible for miss SFX.
- Excellent / Perfect (100% intended make) is silent.
- Very Early / Very Late (0% intended make) are not SFX-eligible; no `brick.mp3` or `fahh.mp3` for those grades.
- For eligible Slightly Early/Late shots, native make = silent.
- Native miss + confirmed airball = `fahh.mp3`.
- Native miss + confirmed rim/backboard contact = `brick.mp3`.
- Ambiguous, blocked, deflected, or unconfirmed outcome = silent.
- At most one sound per shot. Preserve the game's original probability, RNG, forced-outcome flags, difficulty, and physics.

This is a documentation update only. Do not implement hooks or change either library until separately requested and the verification gates in this plan are satisfied.


## 10. Hook-engine and two-library architecture (verified against current source wiring)

The user's question was whether Dobby belongs in both delivered libraries. The current build wiring clarifies the answer:

- The selectable plugin source `src/shotmeter_dobby_v91_selectable.cpp` contains the Dobby hook installation code (including calls to `DobbyHook`).
- The selectable-agent CMake targets link the pinned `dobby_static` target. Dobby is therefore statically embedded in the resulting `libshotmeter.so`; it is not deployed as a separate `libdobby.so`.
- The injected main-host source includes `src/pot_mod_shotmeter_loader.cpp`, `src/pot_mod_native_menu_host.cpp`, and `src/pot_mod_init_array_thunk.S`. The main-host injector adds these objects into a new loadable segment of the original main game ELF.
- The loader calls `dlopen("libshotmeter.so", ...)` and resolves `Shotmeter_GetApi`. The plugin then performs its hook initialization in the game process.
- Thus, Dobby is embedded in the plugin, not independently duplicated in both libraries. The patched `libnba2k20_clean_opt.so` carries the host/bootstrap/menu integration; Dobby code in `libshotmeter.so` installs runtime hooks against selected functions in the loaded game module and relevant graphics/input modules.
- CMake retains older ShadowHook/probe build targets for historical experiments. Those are separate legacy targets; do not confuse them with the Dobby-linked selectable plugin.

**Architecture rule:** Keep exactly the same two delivered libraries. Reuse the existing Dobby engine and hook initialization. Do not add a third Dobby/ShadowHook shared library and do not install duplicate hooks for targets already covered by the plugin.

## 11. New feature: early prediction plus final outcome feedback

The proposed next development scope is a combined feature:

1. **Early prediction:** show a provisional make/miss status as soon as the game's own predicted outcome has been confirmed valid for the active shot.
2. **Final feedback:** show MADE or MISSED only after the authoritative terminal outcome is known.
3. **Miss SFX:** for eligible user-controlled jumpshots, play one classified miss sound only after a confirmed final miss.

Suggested UI states:

- At shot release: `SHOT RELEASED` or neutral `WAITING`.
- When prediction becomes valid: `LIKELY MAKE` or `LIKELY MISS`.
- When terminal result is authoritative: `MADE` or `MISSED`.

A delayed prediction remains `WAITING`; do not predict from a fixed timer. A predicted miss can still become a made basket after rim/backboard contact, so no final-miss feedback or sound may occur from prediction alone. Final outcome supersedes provisional feedback. The feedback is scoped to the user-controlled jumpshot path unless the user separately expands scope.

### Delayed miss SFX behavior

- Rim/backboard contact alone never triggers sound.
- If the ball contacts the rim and eventually goes in, final result is MADE and silent.
- If the ball banks off the backboard and goes in, final result is MADE and silent.
- A confirmed eligible rim/backboard miss queues `brick.mp3`.
- A confirmed eligible airball queues `fahh.mp3`.
- Use event-driven terminal confirmation, not an arbitrary fixed delay.
- Queue audio only after final classification and through the existing worker. Consume the shot's sound flag before queueing to prevent duplicate callbacks from replaying it.

## 12. Candidate prediction and final-outcome research targets

The following addresses are user-supplied research leads, not verified hook points in this documentation update:

- `Phy_DetermineShotSimulationOutcome` at `0x135b550`: investigate when the original launch-time make/miss decision is made.
- `PHY_GetPredictedShotMade` at `0x135f1dc`: investigate when the predicted result is initialized and safe to read.
- `HUR_CalculateShotChance` at `0x120c478` and `HUR_CalculateShotRoll` at `0x120920c`: understand the native calculation/roll for read-only validation; never replace or reroll them.
- `PHY_IsShotGoingIn` at `0x1356bf4`: transient in-flight clue only, not a terminal result by itself.
- `ShotOutcomePhysics_GetShotPhysics` at `0x14ead98`: validate AirBall and related terminal flags and when they become populated.
- Existing release/timing hooks in `src/shotmeter_dobby_v91_selectable.cpp`: use the existing release context path where possible; revalidate exact runtime targets in the current binary.
- Rim/backboard collision and terminal make/miss signals: identify and validate; do not assume a rim bounce counter or absence of rim contact alone proves the classification.

Before hook changes, verify the exact target ELF hash and Build ID, function signatures, instruction boundaries, calling conventions, argument registers, module base, global offsets, structure layouts, and event lifecycle. Preserve original function behavior by forwarding exactly once where a proxy is needed.

## 13. Updated implementation sequence for the prediction/SFX upgrade

1. Audit the known-good v95.3 baseline and separate v95.4 candidate; verify the actual build source and current target wiring.
2. Validate target ELF identity and candidate hook locations.
3. Add read-only telemetry first. Record release timing, shot type, predicted outcome readiness, terminal outcome, rim/backboard evidence, airball evidence, and deflection/block state with a per-shot identifier.
4. Confirm whether the predicted result is available shortly after release and whether it can change. Measure latency; do not assume launch-time prediction is immediately readable.
5. Prototype the provisional feedback UI with a safe WAITING state and stale-context protection.
6. Validate authoritative final make/miss and physical miss class independently from the prediction.
7. Integrate SFX using the existing worker; only eligible Slightly Early/Late user-controlled jumpshots can play a sound.
8. Build and statically inspect the matched two-library ARM64 pair; then perform on-device gameplay testing. Keep CI checks and user gameplay confirmation clearly separate.

**Implementation remains pending.** This document update does not alter source code, hooks, audio assets, or either native library.


## 14. Phase 1 source audit findings (2026-12-10)

**Audit status:** Source inspection complete; read-only. No implementation changes were made.

### Revisions reviewed

- v95.3 source baseline: \`8708de91d919e70cd67f823d0138f038faf2644c\`.
- v95.4 candidate: \`a2018fb511d9c30100c2518a6dd21ce5467a184c\`; its only changed file is \`src/SHOTMETER_GUI.cpp\`, so the Dobby hook and chance-mapping code is unchanged from v95.3.

### Confirmed existing hook architecture

- The selectable plugin CMake target links \`dobby_static\`; Dobby is statically embedded in \`libshotmeter.so\`.
- The patched main game ELF includes injected host/bootstrap/menu objects. The host loader \`dlopen\`s \`libshotmeter.so\` and resolves \`Shotmeter_GetApi\`.
- Main ELF = host/bootstrap/menu integration. Plugin = Dobby hook engine, hook callbacks, shotmeter GUI/rendering, and audio worker. Do not ship a separate Dobby library or create a third custom library.
- Existing Dobby hooks include \`ShotIndicatorComponent::DoDraw\`, \`eglSwapBuffers\`, \`VCTOUCH_DEVICE::PushEvent\`, \`EVT_UserShotReleased\`, \`PHY_LaunchShotBalancedDiceRoll\`, selected menu input handlers, and the optional target framerate getter.

### Probability hook finding — must resolve before v96 changes

The current \`balanced_dice_proxy\` does more than observe the shot calculation. When the plugin is enabled and the hook is active, it changes the chance argument passed to the original game function:

- Excellent currently maps to 97% (\`0.970f\`), not the newly requested 100%.
- Very Early and Very Late map to 0%.
- Slightly Early/Late map through the grade table, including 17.5%, 35%, 51%, and 67%.
- The original game function is still called and performs its own processing, so this is not a second RNG roll. But the chance supplied to that original function is changed.

This conflicts with a strict pass-through interpretation of “preserve the game's original chance.” Before any v96 edit, choose whether the approved percentages are intended to be deliberately supplied to the native RNG (with Excellent updated to 100%), or are informational/display-only while the original chance remains unchanged. Do not change v95.3 or v95.4.

The inspected proxy receives a \`shot_type\` parameter but does not visibly filter it, and it does not explicitly check user-controlled shooter status. Runtime validation must confirm the function's actual call scope before this hook is reused for shot-specific feedback.

### Existing feedback/audio limitations

- The release-event hook filters to the tracked actor and expected live meter state, then creates timing feedback. It does not read final made/missed outcome.
- The current code does not hook the predicted-make query, terminal outcome, rim/backboard contact, or AirBall flag.
- The existing OpenSL worker plays an embedded Green Giant IMA-decoded mono PCM sound and a preview. It is not yet a general MP3 miss-sound player. Adding MP3 assets requires preparing PCM assets and extending the worker with typed, per-shot requests while retaining the no-game-audio-calls-from-hooks rule.

### Phase 1 exit status

Source architecture and existing hooks have been mapped. Phase 2 binary validation remains pending the exact clean target ELF. Required checks: file hash and Build ID, symbol and instruction validation, calling convention/prototype confirmation, global/structure offset verification, predicted-outcome initialization timing, final-result lifecycle, and collision/airball classification. User-supplied offsets remain leads until those checks are complete.

No source, assets, hooks, native libraries, or APKs were changed in this audit.


## 15. Phase 2 clean-ELF static verification results (2026-12-10)

The clean main ELF from the user's Library was materialized to a working copy and inspected read-only:

- Size: 46,350,512 bytes
- SHA-256: \`f0b31d2050700e3d49ba53b0c6a1ce4896137e07e77b7aeed2066ebbf1de4d09\`
- ELF64 AArch64, SONAME \`libnba_clean_opt.so\`
- Build ID: \`e8317c4f978861414000a5851641ad5543f7fc6b\`

The hash matches the original clean-library reference. No Library or repository source file was altered.

### Confirmed native RNG decision

Static symbol/disassembly checks confirm:

- \`Phy_DetermineShotSimulationOutcome\` is at \`0x135b550\`.
- It handles forced-make bit 5 and forced-miss bit 6.
- It uses \`HUR_CalculateShotRoll\` when bit 3 is set, otherwise the native random generator path.
- It compares native random value against the supplied chance and stores the launch-time make/miss result at base + \`0x3814f58\`.
- \`PHY_LaunchShotBalancedDiceRoll\` at \`0x1354ec0\` is a 16-byte wrapper that sets bit 3; \`PHY_LaunchShotForceBalancedDiceRoll\` is at \`0x1354ed0\`.
- This proves the game performs its own random draw. It does not mean the chance input is unchanged: the current v95.3/v95.4 source probability proxy remaps that input before forwarding.

### Confirmed early-prediction candidate

\`PHY_GetPredictedShotMade\` at \`0x135f1dc\` reads base + \`0x3815354\`. Static disassembly shows that this field is updated by \`Phy_UpdateBallPrediction\` at \`0x1354034\`, which is called from the game's physics update path \`Phy_UpdateBallPhysics\` at \`0x13533fc\`.

The predictor advances a simulated future ball trajectory and updates the predicted result based on its future ball-state samples. This is a strong early-feedback candidate and is distinct from the launch-time RNG result. However, the exact first-valid frame, false/true semantics throughout all shot states, per-shot reset behavior, and revision behavior still require runtime telemetry. Do not show a result merely because the getter returns 0 or 1; establish active prediction and current-ball identity first. \`PHY_IsBallPrediction\` at \`0x135441c\` is a relevant validity/identity helper.

Other relevant functions:
- \`Phy_InitBallPrediction\`: \`0x1354438\`
- \`Phy_ValidateBallPrediction\`: \`0x13542bc\`
- \`PHY_GetTotalPredictedRimBounces\`: \`0x135f1a8\`
- \`PHY_IsShotGoingIn\`: \`0x1356bf4\` (transient state only; not terminal result)

### Final outcome and collision event candidates

Confirmed exported target symbols:

- \`EVT_ShotMade\`: \`0x11e8034\`
- \`EVT_ShotMissed\`: \`0x1124294\`
- \`EVT_BallStruckRim\`: \`0x11e5010\`
- \`EVT_BallHitBackboard\`: \`0x11e4cd4\`
- \`History_HandleBallHitRimEvent\`: \`0x14b24a4\`
- \`History_HandleBallHitBackboardEvent\`: \`0x14b2568\`

These are strong hook candidates, but their callback ordering and exact terminal semantics are not yet runtime-proven. Collision events must only record evidence. They must never play the miss sound before the final missed-shot event.

Current bounce counts:
- Backboard: \`AI_BALL + 0x1b0\`
- Rim: \`AI_BALL + 0x1c8\`

### ShotOutcomePhysics field-access correction

\`ShotOutcomePhysics_GetShotPhysics\` is at \`0x14ead98\`. It returns a pointer with a +4-byte adjustment from its backing data area. The exported Director condition accessors read fields relative to the returned pointer:

| Accessor | Returned-pointer offset |
|---|---:|
| RimWasHit | \`+0x04\` |
| BigBounce | \`+0x10\` |
| AirBall | \`+0x14\` |
| Swish | \`+0x18\` |
| RightThrough | \`+0x1c\` |
| HitBackboardFirst | \`+0x20\` |
| HitBackboard | \`+0x24\` |

This corrects the earlier assumption that the offsets could be treated as direct offsets from the backing global address. Prefer the named accessors or pointer-relative offsets. Do not use the previous raw absolute addresses without accounting for the returned-pointer adjustment.

The physics accessor builds its data from shot history, so runtime telemetry must establish when the classification is populated relative to \`EVT_ShotMade\` / \`EVT_ShotMissed\`.

### Phase 2 result

The clean binary and key static symbols are verified. The next step is **read-only per-shot runtime telemetry** to establish prediction timing and event order. Do not implement the feedback UI or SFX triggers until those timings are understood. Keep v95.3 and v95.4 untouched.


## 16. v96 read-only telemetry candidate — build and device-test handoff

### Branch and build

- Isolated branch: \`diag/v96-shot-prediction-telemetry\`.
- Base: tested v95.3 source commit \`8708de91d919e70cd67f823d0138f038faf2644c\`.
- Head/build commit: \`50820747860889d7189ea2ad6e29d33bec4584b1\`.
- CI run: \`48442742961\`, completed successfully.
- No edits were made to the v95.3 backup branch or v95.4 candidate.

### Read-only hooks

The diagnostic plugin adds Dobby probes for:

- \`Phy_UpdateBallPrediction(AI_BALL*, float)\`: call original first, then test \`PHY_IsBallPrediction(ball)\` and sample \`PHY_GetPredictedShotMade()\` only for the currently tracked launch ball.
- \`EVT_ShotMade(AI_BALL*, int)\` and \`EVT_ShotMissed(AI_BALL*, int)\`: record terminal event candidates and ball bounce counts.
- \`EVT_BallStruckRim(AI_BALL*, float, float4*)\` and \`EVT_BallHitBackboard(AI_BALL*, float, float4*)\`: record contact evidence only; these hooks do not trigger any sound.
- \`ShotOutcomePhysics_GetShotPhysics(HISTORY_EVENT const*)\`: record the named physics flags relative to the returned pointer when the accessor is called.
- Existing balanced-dice and release proxies record launch/release context, including actor/ball addresses, shot type/timing, and original/applied chance.

Each newly hooked target uses an exact four-instruction fingerprint from the verified clean library. The two prediction getter helper functions are fingerprint checked before use. A mismatch skips that hook.

### Output file

The diagnostic worker writes:

\`/storage/emulated/0/Android/data/com.t2ksports.nba2k20and/files/POT_MOD_SHOT_DIAG.csv\`

CSV event codes:

1. Launch
2. User shot release
3. Prediction sample / transition
4. Shot made
5. Shot missed
6. Rim contact
7. Backboard contact
8. ShotOutcomePhysics sample

Rows include a per-launch diagnostic ID and actor/ball pointers. The writer uses a bounded ring and a background worker so disk writes are not performed from game hooks. File creation/access on the actual Android 15 phone still needs confirmation.

### Verified artifact

- GitHub artifact ID: \`16353060725\`
- Artifact name: \`pot-mod-v96-shot-prediction-read-only-diagnostic-arm64\`
- Plugin file size: 1,446,264 bytes.
- Plugin SHA-256: \`32137420c97af5098d9a9e7797b8bdabbc2e4fb31e229a19353e790c9e1ade5a\`
- ELF64 AArch64; SONAME \`libshotmeter.so\`.
- Exports: \`Shotmeter_GetApi\`, \`Agent_OnAttach\`, \`Agent_OnUnload\`, \`JNI_OnLoad\`, and \`shotmeter_plugin_set_selection\`.
- Dobby is statically embedded; no \`libdobby.so\` dependency.
- Convenience ZIP contains only \`lib/arm64-v8a/libshotmeter.so\`.
- ZIP SHA-256: \`da0e1806b36333e215ae5136c23154b093983fecb3595f68526e5f5837ee17d3\`.

### Install/test safety

- Treat this as a temporary plugin-only replacement in a copy of the working v95.3 APK.
- Leave the existing patched \`libnba2k20_clean_opt.so\` unchanged.
- Keep a backup of the current \`libshotmeter.so\`.
- This is a diagnostic build, not a production SFX or prediction UI build.
- Current v95.3 probability mapping is preserved as-is (including 97% Excellent); the diagnostic does not implement the requested 100% Excellent target and does not alter the chance mapping.
- Do not use CI success as evidence that runtime hooks or CSV logging work; confirm on the device first.
