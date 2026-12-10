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
