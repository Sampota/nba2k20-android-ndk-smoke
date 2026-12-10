# NBA 2K20 Mobile POT MOD — Master Project Documentation

**Document status:** Living project handoff  
**Last updated:** 2026-12-09  
**Repository:** `Sampota/nba2k20-android-ndk-smoke`  
**Target package:** `com.t2ksports.nba2k20and` (user-reported game build 98.0.2)  
**Target ABI:** `arm64-v8a`

> This master file consolidates the available project history and current decisions. It does not replace the dated research handoffs, source files, CI logs, or device test evidence. Where a detail is based on user-reported gameplay rather than independently reproduced evidence, it is labelled as such.

## 1. Project goal

Build a native NBA 2K20 Mobile shotmeter modification with a selectable meter/effect GUI, timing feedback, optional FPS selection, and carefully controlled visual/audio effects.

The user's delivery constraints:
- Android phone only; MT Manager is used to replace native libraries and rebuild/sign the APK.
- No desktop workflow, no second phone, and no injector-based installation workflow.
- Preferred final APK modification is replacement of exactly two ARM64 libraries in `lib/arm64-v8a/`:
  1. `libnba2k20_clean_opt.so`
  2. `libshotmeter.so`
- Do not deliver extra injector libraries, scripts, object files, or Termux steps as a substitute for the requested ready-to-replace pair.
- Never describe a pair as ready unless both exact files exist, are verified, and match the stated build.

## 2. Repository and historical engineering baseline

Repository: https://github.com/Sampota/nba2k20-android-ndk-smoke

The repository README documents an earlier engineering baseline: Android NDK 30.0.16248370, ABI arm64-v8a, Android API floor 21, CMake 4.0.2, and ShadowHook v2.0.1 for earlier probe work. The README explicitly warns that isolated smoke-test builds do not prove compatibility with the game.

The research directory contains dated handoffs, including:
- `research/NBA2K20_MOBILE_SHOTMETER_UPDATED_2026-11-20_v26.md`
- successive dated v27–v40 handoffs (and potentially later files)
- the README points to the v39 handoff as an engineering checkpoint.

The original investigation included:
- APK and manifest/native-library inspection.
- ARM64 ELF metadata, SONAME, Build ID, exports, dependencies, and NativeActivity/JNI entry-point analysis.
- Read-only shotmeter telemetry hooks, followed by Dobby-based runtime hook experiments.
- Android 15 / API 35 and non-rooted-device constraints.
- The need to preserve the original game library rather than overwrite it in place.

**Important repository status distinction:** the current default-branch README is an earlier engineering description and is not a complete description of all later user-reported POT MOD builds. This master file records the later project handoff, but does not imply every later build/source change is already present on the default branch.

## 3. Target game and native library facts

User-reported target:
- Package: `com.t2ksports.nba2k20and`
- Game/APK version label: `98.0.2`
- Main original ARM64 library observed in prior investigation: `libnba2k20_clean_opt.so`
- Original main-library SHA-256 recorded during investigation:
  `f0b31d2050700e3d49ba53b0c6a1ce4896137e07e77b7aeed2066ebbf1de4d09`

The original-library hash is a preservation reference, not a claim that every later package contains that exact file. Verify hashes from the actual candidate files before packaging.

Previously observed installed ARM64 libraries included:
- `libclonehook.so`
- `libfmod.so`
- `libclonehook64.so`
- `libnba2k20_clean_opt.so`
- `libshaderhook.so`

The user does not want an OBB-path modification project.

## 4. Intended two-library architecture

The intended delivery architecture is a matched pair, with distinct responsibilities:

- **`libnba2k20_clean_opt.so`** — the original game ELF with the POT MOD host/bootstrap objects injected in-place. The injected host side provides the native menu integration and loads the plugin by calling `dlopen("libshotmeter.so", ...)` and resolving `Shotmeter_GetApi`. This is not a separately compiled proxy/wrapper ELF.
- **`libshotmeter.so`** — the mod plugin containing the shotmeter GUI, meter/effect rendering, audio worker, and runtime hook callbacks. The current selectable-agent build statically links the Dobby engine into this plugin. Dobby hooks are installed by plugin code against selected functions in the already-loaded game module and relevant graphics/input functions.

**Dobby is not a separate third library and is not independently duplicated into both delivered libraries.** In the current selectable-agent wiring, Dobby is statically linked into the plugin; the main ELF carries the injected host/loader integration that brings the plugin into the game process. The Dobby engine code executes from the plugin and patches selected target functions at runtime.

The repository CMake file also retains historical ShadowHook/probe targets. Those are separate legacy/diagnostic build targets and must not be confused with the Dobby-based selectable plugin target used by the later v91–v95 line.

No third custom runtime library is desired.

A candidate pair must be validated as a matched pair. The plugin alone is not sufficient if the main-library integration/loader side is absent. Do not pass an injection-input archive or plugin-only artifact off as the ready-to-replace pair.

## 5. Shotmeter features and interaction decisions

### Meter and effect choices
The project has discussed:
- Horn meter
- Sword meter
- Green Flame effect
- Crown effect

The GUI is intended to let the user select meter and green-effect styles. The user's visual requirement is to use the actual design/artwork and rendering logic already present in the C++ source (`.cpp`), not newly invented decorative icons.

### GUI behavior
The intended interaction includes:
- A `SHOTMETER` row with OFF/ON arrows.
- Tapping the middle ON/OFF value opens customization.
- Arrow taps continue to toggle ON/OFF.
- A labelled CLOSE control closes the GUI.
- The working GUI-opening/input fix must be preserved while changing presentation.

### Timing and feedback
Prior engineering notes and user tests refer to timing categories such as Excellent, Slightly Late, Very Late, and Slightly Early. Historical hook telemetry included shot-release callbacks, timing enum observations, threshold/timing-bound callbacks, and drawing callbacks. Those observations do not by themselves prove the existence of an accurate make/miss prediction or a shot-quality probability field.

## 6. Historical build and test notes

The project has gone through many iterations. The following is a condensed handoff from prior project notes and user reports, not a complete commit-by-commit changelog.

### Earlier hook and meter work
- Earlier ShadowHook initialization encountered error 12 / linker-mod initialization failure on the Android 15 target.
- Dobby was adopted for later single-plugin diagnostic experiments.
- v39-era notes recorded read-only callback observations and timing classifications.
- v40-era notes recorded shot-release, classifier, threshold, and timing-bound callback activity.
- Later iterations progressed through meter rendering, player/head projection, self-tests, and GUI work.

### v93 rollback reference
Previously recorded rollback reference:
- Commit: `eab403c5b4ab2e7fbae113c096d0107dab700f5f`
- GitHub Actions run: `47855081183`
- v93 plugin SHA-256:
  `49341de3b8f08a5d8ef94d5ce8ef430951836f3a9ac8ff111a42b4883bafa569`
- The v93 main library was reported byte-identical to v92 main library.
- v93 was reported to fix double-Back crash, touch passthrough, and Back navigation.

### v94-era user testing
User-reported observations across v94.1–v94.5 included:
- Gameplay Horn, Fire, and audio functioning in one test while GUI was absent.
- Diagnostic panel iterations used to track GUI frames, touch hits, tap callbacks, renderer callbacks, and initialization status.
- A row-primary input approach was developed to make the SHOTMETER row open the customization UI when the middle value is tapped while preserving arrow behavior.
- v94.5 package in Library was described as plugin plus injection inputs, not a verified ready-to-replace pair. Do not confuse that archive with a finished two-library deliverable.

### v95-era user-reported state
The user later reported that the GUI was working and asked for visual redesign and animation fixes. Subsequent assistant claims of v95/v95.1 build completion were not independently verified in the current handoff. Treat the current working build/version and exact file hashes as **unverified until checked against the actual artifacts and device**.

User's current reported state: GUI opens/works, but GUI text labels remain missing and visual corrections remain outstanding.

## 7. Prepared next-upgrade checklist — preserve all items

Do not silently drop or replace these requirements.

### GUI text and layout
- [ ] Restore all GUI text labels; they must visibly render.
- [ ] Use the same font/text-rendering implementation already defined in the GUI `.cpp`.
- [ ] Keep the existing selection boxes.
- [ ] Remove the newly invented icons.
- [ ] Remove the extra inner boxes added around those icons.
- [ ] Render the actual meter/effect C++ designs as the visual previews inside the existing selection boxes.
- [ ] Animate the previews using the same animation-rendering approach as the Green Flame GUI preview the user liked.
- [ ] Show preview artwork without requiring an extra tap to make the icon appear.

### Meter sizing and design
- [ ] Use the original Horn and Sword artwork from the `.cpp`.
- [ ] Make Sword's displayed gameplay size match Horn's overall displayed size without distorting the source artwork/proportions.
- [ ] Keep the original Green Flame design/animation from the source.

### Crown visual and animation
- [ ] Remove the two horizontal green lines visible during the Crown animation.
- [ ] Remove the visible square/rectangular edge around the Crown; retain clean transparent edges and correct blending.
- [ ] Make Crown the same displayed size as Green Flame in gameplay and the GUI preview; match the visible scale without stretching or distorting the Crown artwork.
- [ ] Make Crown preview size match Green Flame preview size.
- [ ] Ensure Crown is anchored above the player's head.
- [ ] Only trigger Crown for the correct selected effect and valid activation condition.
- [ ] Shorten/appropriately bound the Crown animation lifetime.
- [ ] Reset/cancel the previous Crown animation when a new shot begins, so a previous green-shot animation does not remain visible during a later shot.
- [ ] Avoid stale or duplicated effect events.

### Rendering and performance
- [ ] When the GUI closes, stop GUI preview animation updates/rendering immediately.
- [ ] Do not keep preview animation frames running in the background while the GUI is closed.
- [ ] Resume preview rendering only when the GUI opens.
- [ ] Avoid per-frame/per-shot allocations where possible.
- [ ] Prevent duplicate animation instances, stale callbacks, and accumulating textures/resources.
- [ ] Verify repeated-shot behavior, including a 100-shot stress test.
- [ ] Compare gameplay FPS with GUI open and closed.
- [ ] Keep the temporary top-left diagnostic panel only for validation; remove it after the GUI and effects are confirmed.

## 8. Proposed feature: jumpshot-only miss SFX

The user has uploaded two sound files to the repository's `Open src/` folder:
- `fahh-pump.mp3` — intended for an airball.
- `brick-on-metal-sound-effect12.mp3` — intended for a missed shot that contacts the rim or backboard.

Required behavior:
- Airball on a confirmed missed **jumpshot**: play the FAHH sound.
- Rim/backboard contact followed by a confirmed missed **jumpshot**: play the BRICK sound.
- Made basket: no miss sound.
- Layups: no miss SFX.
- Dunks: no miss SFX.
- Floater/other non-jumpshot attempts: do not add shotmeter or these miss SFX unless separately requested.
- Play at most one sound per shot attempt.
- Wait for enough outcome information to distinguish an airball from a later rim/backboard contact.
- Preload/reuse audio resources; do not load files or allocate audio objects on every frame.
- Avoid overlapping/stale sounds across rapid consecutive attempts.

Implementation is **not yet confirmed**. First identify reliable game signals for shot type, rim/backboard collision, and final basket/miss result. A release event alone cannot classify an airball or brick. Prefer the game's existing audio path if suitable. Do not claim accurate classification until validated in gameplay.

## 9. Proposed feature: shot-success probability / calculator

The user wants to explore whether the mod can estimate whether a jumpshot will go in, without making Excellent timing overpowered.

Potential inputs to investigate:
- Release timing quality.
- Defender distance / coverage / contest level.
- Shooter attributes.
- Shot distance and location.
- Stamina/adrenaline or other relevant game state, if actually exposed.
- Shot type, while keeping the shotmeter feature scoped to jumpshots.

Important distinction:
- Timing quality is not the same as make probability.
- Predicted make probability is not the actual result.
- A high-probability shot can still miss due to the game's outcome resolution, rim interaction, or other factors.
- Do not treat Excellent timing as a guaranteed make unless the target game's actual mechanics prove that behavior.

**Initial scope decision:** prediction-only, not altering the game's shooting probability or forcing makes/misses. Calibrate against real gameplay data before displaying numerical percentages.

### NBA 2K27 search result supplied by the user
The user supplied a Google summary describing NBA 2K27's green-window and contest behavior: pure-green timing, patch changes, contest shrinking/altering the window, and layup/floater green-or-miss behavior.

This is **NBA 2K27 information**, not verified NBA 2K20 Mobile documentation. It is a research lead only. Do not assume those mechanics or patch behaviors apply to this NBA 2K20 Mobile target. The user explicitly does **not** want the shotmeter extended to layups or floaters; keep the meter feature jumpshot-focused.

### Unknowns to resolve before implementation
- Whether the NBA 2K20 Mobile main library exposes defender distance or contest percentage.
- Whether it exposes a make-probability/shot-quality calculation.
- Whether an Excellent release is guaranteed to score, or only affects a probability/window.
- Whether the actual result is decided at release or later in the ball/hoop simulation.
- Whether useful game signals can be observed without modifying core game mechanics.

No investigation was requested at the time this feature was proposed. Do not imply these symbols or values have already been found.

## 10. FPS selector

A separate FPS menu was planned:
- `FPS UNLOCK` selector options: Default / 60 / 90.
- User's device was reported to support 60/90 Hz.
- A temporary FPS counter was used for diagnostics and should be removed after validation.

Do not claim that selecting a cap guarantees the game will sustain that FPS; validate actual device/game behavior.

## 11. Validation and release checklist

Before calling a build ready:
- [ ] Confirm exact source commit and build workflow/run.
- [ ] Confirm both output files exist and are ARM64 ELF shared libraries.
- [ ] Verify SONAME, dependencies, required exports, and loader integration.
- [ ] Verify the main library and plugin are a matched pair.
- [ ] Record SHA-256 for both exact output files.
- [ ] Confirm original clean game-library preservation requirement is respected.
- [ ] Confirm APK packaging instructions require only the two intended replacements.
- [ ] Test startup and gameplay on the user's actual target device.
- [ ] Test GUI open, text, selections, close, and reopening.
- [ ] Test all meter/effect combinations.
- [ ] Test ordinary, Excellent, non-green, and consecutive shots.
- [ ] Test layups and dunks to ensure jumpshot-only SFX do not trigger.
- [ ] Test 100 repeated shots and inspect for duplicated effects/audio or performance degradation.
- [ ] Remove diagnostics only after successful validation.
- [ ] Label untested items as untested; never infer device validation from CI success.

## 12. User workflow and communication requirements

- User is working from an Android phone and uses MT Manager for APK library replacement/rebuild/signing.
- Provide concise, direct instructions; avoid repeating steps or asking for screenshots unnecessarily.
- Do not ask the user to use a desktop, second phone, injector, or Termux workflow as the default solution.
- User wants only the two ready-to-replace `.so` files when requesting a build.
- Never fabricate a file, sandbox link, build hash, CI result, or gameplay test.
- Clearly distinguish: source change, CI build, artifact verification, APK installation, and actual gameplay validation.
- Keep the prepared next-upgrade checklist intact between handoffs.

## 13. Immediate project state / next handoff

As of this document:
- The project has a long history of native-library investigation and shotmeter development documented in dated research handoffs.
- The user reports that the GUI opens, but its text labels are still missing.
- The GUI/Crown/preview/performance checklist in Section 7 is the next visual upgrade scope.
- Jumpshot-only airball/brick SFX and prediction-only shot-success estimation are proposed features, not implemented/verified features.
- Defender coverage, collision signals, final shot outcome signals, and probability calculations remain unconfirmed.
- The NBA 2K27 green-window description supplied by the user must not be treated as proof of NBA 2K20 Mobile behavior.

**Continue by reading this master document together with the latest dated research handoff and checking the actual current source/artifacts before changing code.**


## 14. 2026-12-09 Crown cleanup / GUI text compatibility build

A new ARM64 source build was created from branch `pot-mod-v94-5-row-primary-fix` at commit `2272d2b2b3541226df001d914dd327ac7c723f63`.

### Source changes in this build
- Crown visible width is matched to the Flame's 0.12 screen-height footprint in gameplay and GUI preview, using the Crown's 190-design-unit visible silhouette width.
- Removed the two front-band horizontal bead trims.
- Removed the Crown shader's hard inner-rectangle cutoff; the existing alpha mask now supplies the soft viewport fade.
- Crown preview uses the same bounded appearance/hold/shrink animation and runs only when the GUI invokes the preview draw call.
- Crown preview now restores the GL program, viewport, blend parameters, and blend/depth/scissor/cull/stencil enable states it changes.
- Crown animation lifetime was shortened from 2.20 seconds to 1.70 seconds (0.25 appear + 1.10 hold + 0.35 shrink).
- Preserved selected-effect gating, Excellent-only activation, player-head anchoring, duplicate release filtering, and the new-shot Crown reset already present in the branch.
- Added a GLSL ES 1.00 retry path for the existing 5x7 bitmap-font text renderer when the generated GLES 3 text shader fails to compile/link.

### Build and static validation
- GitHub Actions workflow: `POT MOD in-place main ELF injection objects`
- Workflow run: `48309587021` — completed successfully.
- Source commit: `2272d2b2b3541226df001d914dd327ac7c723f63`
- Build artifact: `pot-mod-v95.1-source-renderer-previews-single-shot-reset-arm64`
- Artifact digest: `sha256:f273b0f415efa75f541c54e9c66601066049007e8850e67dd88897385082ae2e`
- The plugin `libshotmeter-v94.so` was built for ARM64 and packaged as `libshotmeter.so`.
- The main game ELF was generated by in-place injection of the matching host object files into the preserved clean original; it is not a wrapper/proxy ELF.

### Final two-library pair
- `libnba2k20_clean_opt.so`: 46,411,360 bytes; SHA-256 `07559b810c1206aaeaa246ae9dbd80aa0df0ae2f8ef2bf5c33faaa809fff0906`; SONAME `libnba_clean_opt.so`.
- `libshotmeter.so`: 1,348,384 bytes; SHA-256 `42f7656a8a38d79b52705816d83456ce7f60c1244e5359dbcaad1d520dcd8c48`; SONAME `libshotmeter.so`.
- Both files verified as ELF64 AArch64 shared libraries.
- The patched main ELF's `DT_NEEDED` list is identical to the clean original.
- The clean original game library remains unchanged at SHA-256 `f0b31d2050700e3d49ba53b0c6a1ce4896137e07e77b7aeed2066ebbf1de4d09`.
- The delivery archive contains exactly two files under `lib/arm64-v8a/`: `libnba2k20_clean_opt.so` and `libshotmeter.so`.

**Validation boundary:** this records CI compilation, in-place main-ELF injection, and static ELF inspection only. The new pair has not yet been installed or tested in gameplay on the user's phone. The 100-shot stress test, GUI text visibility, visual edge cleanup, gameplay Crown size/position, GUI-close FPS comparison, and final diagnostic-panel removal remain to be confirmed on-device.


## 15. Make/miss research and five-difficulty compatibility (2026-12-09)

The user supplied a reverse-engineering summary describing the game's make/miss decision and reported that Rookie, Pro, All-Star, Superstar, and Hall of Fame share the same shot-launch, outcome, physics, and animation-type code paths and memory offsets. Difficulty is reported to affect the shot-chance inputs/tuning earlier in the calculation, not the downstream shot-outcome interfaces.

### Reported common functions and addresses
- `GlobalData_GetDifficulty`: `0x00DE82A8`
- `AI_GetDifficultyGradient`: `0x01129B08`
- `HUR_CalculateShotChance`: `0x0120C478`
- `Hur_IsShotAJumpshot`: `0x0120917C`
- `PHY_LaunchShot`: `0x01354D30`
- `Phy_DetermineShotSimulationOutcome`: `0x0135B550`
- `PHY_GetPredictedShotMade`: `0x0135F1DC`
- `PHY_IsShotGoingIn`: `0x01356BF4`
- `PHY_DeflectShot`: `0x01360A24`
- `Phy_CalculateShotOffsetType`: `0x0135F3F0`
- `ShotOutcomePhysics_GetShotPhysics`: `0x014EAD98`
- `MVS_GetScoringAnimType`: `0x01319674`
- `MVS_GetShotType`: `0x0131BA48`
- `MVS_IsDunkAnimType`: `0x01429AF0`
- `MVS_IsLayupAnimType`: `0x01429B14`
- `MVS_IsShotAnimType`: `0x01429B38`
- `MVS_IsPostShotAnimType`: `0x01429B60`

### Reported outcome/state locations
- Launch-time decided outcome: base + `0x03814F58`; reported 1 = make, 0 = miss.
- In-flight predicted outcome: base + `0x03815354`, exposed by `PHY_GetPredictedShotMade()`; reported 0 = miss.
- Live ball state: global `AI_BALL*` at `0x025EDDF0`; `PHY_IsShotGoingIn(AI_BALL*)` is a live trajectory/state check and may change during flight, so it must not alone trigger the final miss sound.
- Shot offset type: base + `0x03814F50`.
- Shot physics result structure: base + `0x028F0164`; reported AirBall flag at structure + `0x14` (base + `0x028F0178`).
- Deflection history/event references: `EVT_BallDeflectedOffPlayer` at `0x011E9E04`, `REF_HandleBallDeflection` at `0x013A1334`, and `HistoryShotOutcome_GetBitfield()` at `0x014B5FCC` (reported base + `0x0389D888`).

### Implementation implications
- Keep make/miss probability and the game's difficulty tuning unchanged; this research is for observation/classification and SFX timing, not forcing makes or misses.
- Reuse the same verified hooks across all five difficulties; do not build separate per-difficulty implementations unless on-device evidence shows a real divergence.
- Confirm every listed address, function signature, structure offset, and flag against the exact clean ARM64 game ELF before using it. The user-supplied addresses are research leads, not yet independently validated facts.
- Identify the controlled shooter at shot launch (reported `x0` shooter argument) and verify user control using `Profile_IsUserProfileControlled(AI_PLAYER*)` at `0x0138B658`.
- Classify jumpshots using `Hur_IsShotAJumpshot`; exclude layups, dunks, and floaters. Verify running-floater animation tags before relying solely on `MVS_IsLayupAnimType`.
- Wait for confirmed shot outcome and collision/airball information before playing one miss sound. Airball uses `fahh-pump.mp3`; rim/backboard-contact miss uses `brick-on-metal-sound-effect12.mp3`; made shots produce no miss SFX.
- Preserve one sound per shot, prevent stale/duplicate events and overlapping playback, and preload/reuse audio resources.

### Validation status
The five-difficulty shared-path claim and all addresses/offsets above are user-provided research and have not yet been independently checked against the exact clean ELF or tested in-game on each difficulty. Validate the common call paths and compare difficulty-dependent inputs with controlled tests on Rookie, Pro, All-Star, Superstar, and Hall of Fame before marking compatibility complete. No make/miss probability modification is authorized by this note.


## 16. Next planned update — jumpshot make/miss SFX (2026-12-09)

### Current release test gate
The user will first test the latest v95.1 two-library pair (Crown cleanup + GUI text fallback) on their phone. Do not treat that release as gameplay-validated until the user reports the results. Keep the next feature work separate from the v95.1 test.

### Architecture — exactly two libraries
- Implement custom shot/miss detection, classification, event handling, and sound playback in `libshotmeter.so`.
- Keep `libnba2k20_clean_opt.so` as the game library providing the original shot logic and observed state. Do not add new gameplay behavior or alter its make/miss probability.
- No third custom runtime library.
- Hook/read the main game library only through verified interfaces from `libshotmeter.so`; validate addresses, signatures, calling conventions, and offsets against the exact target ELF before use.

### Feature checklist
1. Detect shot launch and identify the user-controlled shooter.
2. Restrict the feature to jumpshots; explicitly exclude layups, dunks, and floaters (including verifying running-floater animation classification).
3. Observe the game's existing make/miss decision and wait for a reliable terminal outcome.
4. Classify confirmed missed jumpshots:
   - Airball → play `fahh-pump.mp3`.
   - Rim/backboard-contact miss → play `brick-on-metal-sound-effect12.mp3`.
   - Block/deflection or ambiguous outcome → do not guess; only play a sound if a reliable classification is established.
5. Made shots produce no miss SFX.
6. Enforce at most one sound per shot; prevent duplicate, stale, delayed, or overlapping playback.
7. Preload/reuse audio resources and avoid per-frame/per-shot allocations.
8. Preserve existing shotmeter behavior, make/miss probability, difficulty tuning, and game physics.
9. Primary gameplay validation difficulty: Hall of Fame. Shared code paths across other difficulties remain a compatibility goal, not a requirement for separate builds or separate implementations.

### Validation before delivery
- Verify all hook addresses, signatures, offsets, and outcome/collision signals against the exact clean ARM64 ELF and its build identity.
- Add diagnostics/tests for shot lifecycle, shot-type filtering, final outcome, collision classification, and one-shot-only playback.
- Build and statically inspect the same two-library package; verify ELF64 AArch64, SONAMEs, dependencies, and that the clean original game ELF hash is preserved.
- Clearly distinguish compilation/static checks from actual on-device gameplay tests. Do not claim Hall of Fame gameplay validation until the user tests and reports it.


## 17. v95.1 on-device Crown test feedback (2026-12-09)

The user supplied an in-game screenshot from testing the v95.1 pair. The Crown is visible above the player during an Excellent result, but the user reports three remaining visual defects:
1. Crown is still too large compared with the Green Flame; the previous size adjustment did not achieve the requested visual match.
2. One horizontal line remains visible through/near the Crown (the user notes that only one line remains).
3. A rectangular box/boundary around the animation is visible; the effect should blend transparently into the game scene.

### Required next Crown cleanup
- Measure/compare the actual rendered Crown silhouette against the Green Flame in the same gameplay frame and reduce the Crown's visible footprint to match; do not rely only on design-space width or GUI preview sizing.
- Trace the remaining horizontal line to its shader geometry/overlay draw path and remove the unwanted line without deleting intended Crown details.
- Trace the rectangular boundary to the fragment shader's alpha/output and viewport/quad composition. Ensure pixels outside the Crown/glow have zero alpha and correct premultiplied-alpha blending; remove any hard rectangular contribution while retaining the soft glow.
- Recheck GL state restoration and ensure the fix does not affect other overlays or gameplay rendering.

### Validation status
These are user-confirmed on-device visual defects. No fix has yet been implemented or built for them. The screenshot confirms the Crown renders in gameplay; it does not establish that the miss-SFX feature has been implemented or tested.


## 18. v95.1 on-device GUI text test feedback (2026-12-09)

The user reports that GUI text is still not visible in the v95.1 on-device test, despite the source-level GLSL ES 1.00 fallback added in commit `2272d2b3541226df001d914dd327ac7c723f63`. The fallback therefore did not resolve the observed runtime issue.

### Required next GUI text investigation
- Trace the complete GUI text path: font atlas/bitmap data availability, text vertex generation, buffer upload, shader compile and link status, attribute/uniform locations, draw call execution, and final blend/scissor/viewport state.
- Capture and expose meaningful shader compile/link logs and GL error/status diagnostics rather than silently falling back.
- Confirm whether the GUI text draw call is reached and whether it emits visible fragments; distinguish missing draw calls, invalid shader/program state, bad geometry/UVs, texture binding/sampler issues, and alpha/blend/color issues.
- Verify the correct GLES version/context is active and that the selected shader source matches that context.
- Fix the root cause while preserving existing GUI layout, labels, and controls. Do not replace text with invented icons or remove labels as a workaround.
- Test GUI text visibility on-device after rebuilding; compilation or static shader inspection alone is not sufficient.

### Next-update acceptance criteria
The next build must address all four reported v95.1 issues:
1. Crown visible size matches Green Flame in gameplay.
2. Remaining single horizontal line is removed.
3. Rectangular box around Crown animation is eliminated.
4. GUI labels/text render visibly.

No fix is implemented or built by this documentation entry. Keep these visual fixes as the next update's acceptance criteria, ahead of the planned jumpshot miss-SFX feature. Continue using exactly two libraries; the GUI renderer and Crown work remain in the existing project libraries, and miss-SFX behavior is planned for `libshotmeter.so`.


## 19. v95.2 Crown + GUI text fix build (2026-12-09)

### Source commits on `pot-mod-v94-5-row-primary-fix`
- Crown source: `dee6784b6581ed17ddf706f55985eafad6f48e1d4`
- GUI text source: `57e68a4d068b23f6ddf706f55962698718010597`
- Workflow artifact label: `af02ee5efbc2b39acaafea307291b9bccd692a1e`

### Crown source changes — `src/crown_animation.cpp`
- Reduced gameplay `kCrownWidthFrac` from 0.12 to 0.048 screen-height fraction. The Green Flame renderer uses a 0.12 square viewport, while the visible bright flame body is about 40% of that box; Crown now targets that visible footprint rather than the full transparent square.
- Reduced the Crown GUI preview target by the same 0.40 visible-body ratio.
- Removed the rear-rim bead row (40 beads), identified as the remaining candidate for the unwanted horizontal line.
- Removed the rectangular viewport-based glow fade and final alpha mask. The halo now fades according to distance from the Crown silhouette; output alpha is no longer multiplied by a rectangular viewport mask.

### GUI text source changes — `src/SHOTMETER_GUI.cpp`
- Confirmed source-level coordinate mismatch: `addText()` emits surface-pixel coordinates, but the previous `VS_TEXT` wrote those pixel coordinates directly into `gl_Position`, which expects normalized clip coordinates.
- Added `uScreenSize` and pixel-to-clip conversion in `VS_TEXT`.
- Validate `uFont` and `uScreenSize` uniform locations before accepting the text program; flush now checks the dimensions and locations.
- Added a one-time log for the first submitted text batch.

### CI and artifact
- GitHub Actions run: `48331426270`
- Workflow: POT MOD in-place main ELF injection objects
- Result: success, including ARM64 configure/build, main-host object checks, plugin ABI inspection, and artifact upload.
- Artifact: `pot-mod-v95.2-crown-gui-text-fixes-arm64`
- Artifact SHA-256: `8a7419c7dbb40219848144ec19396283be59a0f8e3e1608ab32b6824d9a3a376`
- Artifact contained three main-host injection objects, the v91-v94 plugin variants, and the in-place injection script. It was not, by itself, the final two-library package.

### Final two-library replacement pair assembled and statically checked
The exact original clean main ELF was materialized from the user's Library and verified before injection:
- Clean input size: 46,350,512 bytes
- Clean input SHA-256: `f0b31d2050700e3d49ba53b0c6a1ce4896137e07e77b7aeed2066ebbf1de4d09`

The in-place injection script was executed with the CI-built host objects and AArch64 linker; it emitted:
- `libnba2k20_clean_opt.so`: 46,411,360 bytes; SHA-256 `07559b810c1206aaeaa246ae9dbd80aa0df0ae2f8ef2bf5c33faaa809fff0906`
- `libshotmeter.so` (built plugin variant `libshotmeter-v94.so`): 1,349,968 bytes; SHA-256 `b337d0488ef474e6b3acba774cc9c679145804bb2133bff526467289a1fa1762`

Static checks:
- Both files are ELF64 AArch64 shared objects.
- Main SONAME remains `libnba_clean_opt.so`; the main `DT_NEEDED` list was checked against the clean input and is unchanged.
- Plugin SONAME is `libshotmeter.so`; required plugin exports were present.
- Pair ZIP contains exactly the two ARM64 libraries in `lib/arm64-v8a/` plus a build report; ZIP CRC check passed.
- Pair ZIP SHA-256: `d507d9a751e37e661584ac6554e57ec4dcaa6a3bffca6b5e2873dc50e1e872c4`

### Validation boundary
The source fixes, ARM64 build, in-place main ELF injection, ELF/SONAME/dependency checks, and ZIP integrity check are complete. The user has not yet installed/tested this v95.2 pair. Crown size, remaining line, rectangular boundary, and GUI text visibility are therefore **not yet confirmed fixed in gameplay/menu**. No new third library was created. Miss SFX remains a separate later feature and has not been added to this pair.

### Deliverables
- Pair archive: `POT_MOD_v95.2_CROWN_GUI_TEXT_FIXES_ARM64_PAIR.zip`
- Individual replacement files: `libnba2k20_clean_opt_v95.2.so` and `libshotmeter_v95.2.so`


## 20. v95.3 Crown glow, GUI font, SFX preview, and release HUD cleanup (2026-12-10)

### User-reported v95.2 observations
The user tested v95.2 and supplied a gameplay screenshot plus a short screen recording. Text labels were now visible, but the Crown still displayed a square/tinted region, a diagonal streak crossed the animation, and the user disliked the GUI's 5x7 bitmap appearance. The user also requested audio preview when selecting a Green SFX option. The gameplay screenshot additionally showed the release path's v94 diagnostic HUD in the top-left corner.

### Source changes
- `src/crown_animation.cpp`:
  - Root cause of the square/tint: front-wall stud and medallion detail layers used `mix(1.0, detailDistance, inWall)`. At gameplay scale the shader antialias width is several design units, so the small positive sentinel still produced nonzero coverage outside the wall mask across the Crown quad.
  - Added `layerMasked`, which multiplies detail edge and fill coverage by the parent wall coverage; removed all sentinel-distance masks.
  - Removed the diagonal sweeping `uShine` band and its timing/uniforms.
  - Added a silhouette-distance-based pulsing green halo and a wider initial flash halo to better match the Green Flame's bright bloom.
  - Expanded the gameplay viewport to x=-175..175 and y=-160..160 so the halo fade reaches zero before the quad boundary.
- `src/SHOTMETER_GUI.cpp`:
  - Replaced the old 5x7 bitmap font with a proportional, antialiased Arimo Bold atlas. Arimo has Arial-compatible metrics, but it is not the proprietary Microsoft Arial font.
  - The atlas is generated during CI and embedded in the existing plugin. The generator is `tools/generate_arimo_font_atlas.py`; the font is not shipped as a separate runtime dependency.
  - Retained the pixel-to-clip conversion and linear atlas sampling from the prior text fix.
  - Added a tap callback for the implemented Green Giant row to request an audio preview.
- `src/shotmeter_dobby_v91_selectable.cpp`:
  - Added an asynchronous audio-preview request queue consumed by the existing OpenSL worker. The touch callback enqueues only; OpenSL playback remains on the audio worker, not on the game input or rendering callback.
  - Preview is available only for audio selection 0 (Green Giant), because the other two GUI rows remain placeholders and no audio assets are implemented for them.
  - Disabled the v94 on-screen diagnostic HUD and its release-path activation; runtime logs remain available.
- No third custom runtime library was added; all changes remain in the existing two-library design.

### Source commits
- Crown mask, shine removal, and radial flash/glow: `12e641d9adb77fb34b30e2e9dd74d705e009dba2`
- Arimo Bold atlas generator: `0b4c9023bece8e2fac9e1d279cf9517a23827142`
- GUI Arimo Bold rendering: `a801c4a9e71d912c59ed141c3c6542c2d24c3113`
- Remove obsolete bitmap font table: `e1a32a5c6abc7c18019317e0bcb0d7bc375df676`
- Arimo generation step and OFL license: `aebe5ce29a14fd76e1fca39ea87833df1e139b40`
- Asynchronous SFX preview worker: `79addb62a3acb8f6566e33fb9fde4ecd172dccf5`
- Green Giant row invokes preview: `934469b85100342ae623e2739a0f3d1af6aa6edf`
- Disable release diagnostic HUD: `106a4e944f1211aa65e0ce873e6b2ebadca466c3`, `48c6a6fd6ee37a101c37ccf532bda22bd5e0586b`
- v95.3 artifact workflow/license packaging: `91a64cc7b064978b2110c5cec9c84a43ba668325`
- Final Crown glow viewport expansion: `8708de91d919e70cd67f823d0138f038faf2644c`

### CI build and artifact
- Workflow: POT MOD in-place main ELF injection objects
- Run: `48431279355` — completed successfully, including generated font atlas, ARM64 configuration, native build, host-object checks, plugin ABI inspection, and artifact upload.
- Build source commit: `8708de91d919e70cd67f823d0138f038faf2644c`
- Artifact: `pot-mod-v95.3-crown-font-audio-preview-arm64`
- Artifact SHA-256: `1c3ca1fc515528c2636cf216b60bee1f1d6c66789aeb75f3fa641e209d6165b8`

### Final two-library pair and static validation
The in-place injector was run against the full-size `libnba_orig.so` from the v73 APK with the clean original `libnba2k20_clean_opt.so` supplied as the identity/dependency reference. The clean reference file itself was not modified.

- `libnba2k20_clean_opt.so`: 46,411,360 bytes; SHA-256 `0cf106abdad5d55c842ab04e84e22bb60044788f1e99f0cfb2ac88ba5b3299de`
- `libshotmeter.so`: 1,390,584 bytes; SHA-256 `3849c5da1ab66105fc4e34bc64c800605b932de8d6c738fea769122ffedb912d`

Checks:
- Both files are ELF64 AArch64 shared libraries.
- Main SONAME is `libnba_clean_opt.so`; its `DT_NEEDED` list exactly matches the clean reference.
- Plugin SONAME is `libshotmeter.so`; required exports include `Shotmeter_GetApi`, `Agent_OnAttach`, `Agent_OnUnload`, `JNI_OnLoad`, and `shotmeter_plugin_set_selection`.
- ZIP integrity passed.
- The package contains exactly two `.so` files under `lib/arm64-v8a/`, with a build report and the Arimo OFL 1.1 license alongside them.
- Pair ZIP: `POT_MOD_v95.3_CROWN_FONT_AUDIO_PREVIEW_ARM64_PAIR.zip`
- Pair ZIP SHA-256: `7636ab1456e57aa6ee64f63469235b3784d5536d8bd20e5003e55bcf1d719d00`

### Validation boundary
The source changes, font generation, CI ARM64 build, in-place injection, ELF/SONAME/dependency/export checks, and ZIP integrity check are complete. The user has not yet installed/tested this v95.3 pair. Crown transparency/glow, diagonal-streak removal, new font appearance, SFX preview playback, and diagnostic-HUD removal still require on-device confirmation.


## 21. v95.3 working baseline preserved + shot/miss SFX plan (2026-12-10)

### Stable backup
- Created source backup branch: `backup/v95.3-working-2026-12-10`
- Branch points directly to tested v95.3 source commit: `8708de91d919e70cd67f823d0138f038faf2644c`
- This is a source-history backup. The known-good v95.3 two-library ZIP remains the corresponding binary backup; do not overwrite it with future builds.
- The user's latest on-device report: v95.3 is working well; only requested future UI change is to slightly reduce GUI text-label size. Do not change that until the user asks.

### Shot-and-miss SFX documentation
- Added `research/SHOT_AND_MISS_SFX_IMPLEMENTATION_PLAN.md`.
- It records the user-supplied reverse-engineering addresses, the proposed user-controlled-jumpshot-only filter, difficulty-independent hook hypothesis across Rookie/Pro/All-Star/Superstar/Hall of Fame, airball/rim-contact classification, one-sound-per-shot state machine, and validation gates.
- The plan explicitly forbids changes to shot chance, roll, make/miss probability, difficulty, forced-outcome flags, and physics.
- It also preserves the two-library architecture; no third runtime library.
- No shot/miss gameplay hooks or sound triggers have been implemented in this documentation update.

### Requested MP3 filenames
The repository files were located and read as base64 without altering their content:
- `Open src/fahh-pump.mp3` (blob `770aa10866b1eae2f53cf443c1f62dc5faf0cb52`) is the airball sound; requested filename is `Open src/fahh.mp3`.
- `Open src/brick-on-metal-sound-effect12.mp3` (blob `962e180506ddc116b317d64fd1422e3b88f4c24b`) is the rim/backboard miss sound; requested filename is `Open src/brick.mp3`.

The filenames have not yet been moved/renamed in the repository. The binary data is unchanged; the rename is pending a repository-tree move operation. No audio transcoding or asset-content edit is intended.


## 22. v95.4 GUI text-size adjustment (2026-12-10)

### Scope
- Reduced all Shotmeter GUI text to 90% of the v95.3 rendered size using one shared `GUI_TEXT_SCALE` factor.
- Applied the factor consistently to glyph rendering, measured text widths, centered vertical placement, centered XY placement, and the SFX option row's manual vertical offset.
- Panel size, tabs/cards, hitboxes/touch targets, gameplay hooks, RNG, physics, and audio behavior were not changed.
- v95.3 remains the known-good device-tested baseline; v95.4 is a build candidate pending the user's on-device check.

### Source and build
- Source commit: `a2018fb511d9c30100c2518a6dd21ce5467a184c`
- Changed source file: `src/SHOTMETER_GUI.cpp` only.
- CI workflow run: `48436136386` — completed successfully.
- ARM64 native build, generated font atlas, host-object checks, and plugin ABI inspection passed.
- Build artifact: `pot-mod-v95.3-crown-font-audio-preview-arm64` (workflow artifact name retained from the existing workflow configuration; this run contains the v95.4 source commit).

### Plugin-only package
- `libshotmeter.so`: 1,390,776 bytes; SHA-256 `9814a36492f886091efac73a2d9503a0ef3b22997ba39dacfe4d0e9a4bd01724`.
- ELF64 AArch64; SONAME `libshotmeter.so`.
- Verified exports: `Shotmeter_GetApi`, `Agent_OnAttach`, `Agent_OnUnload`, `JNI_OnLoad`, and `shotmeter_plugin_set_selection`.
- Plugin-only ZIP: `POT_MOD_v95.4_GUI_TEXT_FIX_PLUGIN_ONLY.zip`; ZIP SHA-256 `28c3764e2c70a89b5857d3dbfd545e5b44ee33ce03b3157fe3ff7ba7627f1d24`.
- Intended use: replace only `lib/arm64-v8a/libshotmeter.so` in the user's already-working v95.3 APK. Keep `libnba2k20_clean_opt.so` unchanged; do not add a third library.

### Validation boundary
- CI build and static ELF/ABI checks passed.
- The v95.4 plugin has not yet been installed or tested in gameplay. Do not mark it device-validated until the user confirms the GUI appearance and functionality.


## 23. Shot-quality probability and native RNG decision (2026-12-10)

### User-approved probability model
The user wants the existing grade-based Shot Quality model to be treated as a make-probability model for the shot-and-miss design, subject to verification against the actual game's chance calculation:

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

The user explicitly requires Excellent to remain 100% and Very Early / Very Late to remain 0%. Do not rebalance or alter these target values without asking.

### Native RNG behavior — roulette analogy
The user's preferred mental model is a roulette-style probability roll. For example, a 67% A+ shot can be pictured as 67 outcomes out of 100 producing a make and 33 producing a miss. A conceptual integer roll from 0–99 illustrates the split (0–66 make; 67–99 miss), but this is only an explanation—not a request to add a new RNG implementation.

**Implementation decision:** observe and record the game's own chance/roll and final make/miss decision. Do not generate a second random number, reroll the shot, override the result, or modify the game's chance, roll, forced-outcome flags, difficulty, or physics. The game's existing decision is authoritative.

### Important verification boundary
The percentages above are the user's approved target model based on the Shot Quality grades discussed in the project. It is **not yet proven** that the displayed Shot Quality percentage is identical to the internal value passed to `HUR_CalculateShotChance`, or that the grade labels map one-to-one to the actual make probability. Verify the relationship against the exact target ELF and runtime telemetry before claiming that a displayed 67% guarantees a 67% game make chance. Do not silently substitute a separate probability roll if the displayed value is only a quality rating.

### Sound eligibility and classification
- Only Slightly Early and Slightly Late jumpshots are eligible for the miss-SFX feature.
- Excellent / Perfect is intended to be 100% make and must remain silent.
- Very Early / Very Late are intended to be 0% make but remain outside the miss-SFX timing eligibility rule; do not play either miss sound for those timing grades.
- For an eligible Slightly Early/Late shot, a native make result is always silent.
- For an eligible native miss, wait for confirmed physical classification: airball = `fahh.mp3`; rim/backboard-contact miss = `brick.mp3`; ambiguous/unknown/blocked/deflected outcomes = silent.
- No extra RNG, no probability modification, and at most one sound for a shot.

These rules refine the earlier shot/miss plan; they do not authorize implementation yet. The existing v95.3 working baseline and v95.4 GUI-only candidate remain untouched.


## 24. v96.0 shot prediction, final outcome feedback, and miss-SFX plan (2026-12-10)

**Status:** Documentation and research plan only. No v96.0 source implementation, native hook changes, sound-trigger changes, or APK build has been made by this update. “v96.0” is a proposed development label, not an existing build.

### Architecture and hook placement — clarified against current source

The current build wiring confirms the following division of responsibility:

- `src/shotmeter_dobby_v91_selectable.cpp` contains the selectable plugin's Dobby hook installation and callback code.
- The selectable-agent CMake target links `dobby_static`, so Dobby is statically embedded in the resulting `libshotmeter.so`. There is no separate `libdobby.so` delivery.
- `src/pot_mod_shotmeter_loader.cpp` loads `libshotmeter.so` using `dlopen` and resolves `Shotmeter_GetApi`.
- `src/pot_mod_native_menu_host.cpp` and `src/pot_mod_init_array_thunk.S` are part of the main-host injection set. The injector adds these host objects into the main game ELF as a new loadable segment; the output remains the main game ELF, not a proxy/wrapper library.
- Therefore, **Dobby is embedded in the plugin, not separately in both delivered libraries**. The patched main ELF provides the bootstrap/menu host integration; plugin-side Dobby code installs runtime hooks at selected target functions in the loaded game module and other relevant modules.
- Existing plugin-side hook coverage includes rendering/draw, shot-release/timing, probability-related, framerate, menu/input, and graphics-swap paths. Reuse the existing initialization and hook management. Do not install duplicate hooks for the same target or introduce another hook engine without a demonstrated requirement.
- Historical ShadowHook/probe targets remain in CMake for earlier experiments. They are not the Dobby engine embedded in the current selectable plugin target.

This clarification supersedes any diagram or wording that could be read as saying Dobby itself must be embedded twice. It does not change the two-library delivery requirement.

### New feature scope

The proposed v96.0 feature combines three distinct stages:

1. **Early prediction feedback:** display the game's own predicted make/miss information as soon as the value is valid and available.
2. **Final outcome feedback:** wait for an authoritative final make/miss result after the ball simulation resolves.
3. **Miss SFX:** for eligible user-controlled jumpshots only, classify a confirmed miss as an airball or a rim/backboard-contact miss and play one corresponding sound.

Prediction and final outcome must never be conflated. A prediction is provisional; a final result is authoritative.

### Target probability and timing rules

The user's approved target model remains:

| Release grade | Target make probability |
|---|---:|
| Excellent / Perfect | 100% |
| Slightly Early A+ | 67% |
| Slightly Early A | 51% |
| Slightly Early A− | 35% |
| Slightly Early B | 17.5% |
| Slightly Early C+ | 5% |
| Slightly Late | Corresponding grade-based value |
| Very Early | 0% |
| Very Late | 0% |

These values are requirements to preserve/verify, not authority to inject a new random roll. Determine whether the displayed Shot Quality value is actually the same probability consumed by the game's make/miss calculation. Observe the native chance, native roll, and native result; never reroll, force, or modify them.

Miss SFX eligibility is restricted to Slightly Early and Slightly Late user-controlled jumpshots. Excellent/Perfect is silent; Very Early/Very Late remain excluded from miss SFX. Other shot types and other players remain excluded unless separately approved.

### Early prediction feedback behavior

- On release, create/reset a per-shot context and show a neutral `SHOT RELEASED` / `WAITING` state.
- Capture the native predicted result only after its storage is known to be initialized for that specific shot.
- Display `LIKELY MAKE` or `LIKELY MISS` when a validated prediction becomes available.
- If the prediction is late, unavailable, or invalid, keep `WAITING`; never guess from a timeout or collision alone.
- A predicted miss may still become a made basket after rim/backboard interaction. Do not play miss SFX or show final `MISSED` from prediction data alone.
- Once the authoritative final result is available, replace provisional feedback with `MADE` or `MISSED`.
- Avoid stale prediction carry-over between shots, duplicate events, and UI updates for another player's attempt.

### Final result and delayed SFX rules

- Rim contact is not a miss. A rim bounce that eventually goes in is a made basket and stays silent.
- Backboard contact is not a miss. A bank shot that eventually goes in is a made basket and stays silent.
- A confirmed miss with rim or backboard contact maps to `brick.mp3`.
- A confirmed airball maps to `fahh.mp3`.
- A blocked, deflected, ambiguous, unconfirmed, or unclassified result stays silent unless a later validated classifier can distinguish it safely.
- No arbitrary fixed playback delay. Wait for an event-driven authoritative final miss/classification signal, then enqueue the sound immediately through the existing audio worker.
- Mark the shot's sound state consumed before queueing, so repeated callbacks cannot play the same sound twice. Cancel stale queued audio when its shot context is no longer current.

### Candidate functions and data — not yet approved hook points

The following user-supplied leads are candidates for static/runtime validation against the exact target ELF and Build ID:

| Candidate | Address | Intended investigation |
|---|---:|---|
| `Phy_DetermineShotSimulationOutcome` | `0x135b550` | Observe when launch-time make/miss is determined |
| `PHY_GetPredictedShotMade` | `0x135f1dc` | Identify when the predicted result becomes valid |
| `HUR_CalculateShotChance` | `0x120c478` | Understand native chance input; observation only |
| `HUR_CalculateShotRoll` | `0x120920c` | Understand native roll/result; observation only |
| `PHY_IsShotGoingIn` | `0x1356bf4` | Flight-state clue only; not terminal result by itself |
| `ShotOutcomePhysics_GetShotPhysics` | `0x14ead98` | Validate AirBall and other terminal physics flags |
| `EVT_UserShotReleased` / existing timing hooks | Existing source hook path; exact runtime address to revalidate | Start per-shot context and capture release grade |
| Rim/backboard and terminal-outcome signals | Addresses/fields still to be confirmed | Distinguish contact type from final make/miss |

All addresses and structure offsets remain research leads, not independently verified facts in this documentation change. Revalidate the exact library hash/build ID, function signatures, instruction boundaries, calling conventions/register arguments, global bases, structure fields, initialization timing, and lifecycle before installing any new hook. In particular, do not use `PHY_IsShotGoingIn`, predicted rim bounces, or a collision callback as a standalone final-miss signal.

### Per-shot state machine

1. Start/reset context at the user's jumpshot release.
2. Verify user-controlled shooter and approved jumpshot classification.
3. Capture release grade and mark SFX eligibility (Slightly Early/Late only).
4. Observe the game's existing launch decision/prediction; do not alter chance, roll, flags, or result.
5. Show prediction only when valid; otherwise remain in `WAITING`.
6. Track ball-flight and collision/deflection evidence for that same shot.
7. Wait for an authoritative terminal result.
8. Made = final `MADE`, no SFX.
9. Eligible confirmed miss + airball = final `MISSED`, queue `fahh.mp3`.
10. Eligible confirmed miss + rim/backboard contact = final `MISSED`, queue `brick.mp3`.
11. Ambiguous/blocked/deflected/unknown = final state may show `MISSED` only if the miss itself is authoritative; no SFX without a reliable physical classification.
12. Consume at most one sound event; reset context on new shot, game/possession reset, teardown, and safely bounded stale-context cleanup.

### Implementation phases and gates

1. **Baseline/source audit:** verify known-good v95.3 source/artifact, inspect current v95.4 candidate separately, confirm current production target wiring, and preserve all known-good backups.
2. **Binary validation:** verify exact clean target main ELF hash, Build ID, ABI, target module mapping, all candidate offsets/signatures, and loader/plugin integration.
3. **Read-only instrumentation:** add no gameplay changes; log prediction availability, outcome transitions, timing grade, shot-type classification, collision and deflection events. Validate event order and per-shot identity.
4. **Prediction UI prototype:** display neutral waiting state and provisional make/miss only when valid. Measure release-to-display latency and stale/incorrect prediction rate.
5. **Terminal classifier:** establish made vs missed and airball vs rim/backboard miss from authoritative state; keep uncertain cases silent.
6. **Audio integration:** reuse the current audio worker and asset selection path; preload assets, queue after terminal confirmation, and enforce one-shot/one-sound semantics.
7. **Build/device QA:** build ARM64, inspect ELF and matched pair, install with the user's MT Manager workflow, and test controlled gameplay scenarios. CI success is not gameplay validation.

### Required test cases

- Excellent/Perfect, Slightly Early/Late grades, Very Early and Very Late.
- Prediction available immediately, delayed, missing, or stale.
- Predicted miss followed by a rim bounce and made basket: no miss SFX.
- Predicted miss followed by a backboard bank and made basket: no miss SFX.
- Confirmed rim miss: brick only.
- Confirmed backboard miss: brick only.
- Confirmed airball: fahh only.
- Block, deflection, uncertain contact, or unknown final classification: no miss SFX.
- Rapid consecutive shots, repeated callbacks, possession changes, and app teardown.
- Non-user-controlled players, layups, dunks, floaters, and post shots: excluded.
- Verify gameplay FPS, audio latency, no duplicate/stale playback, and no change to shot results.

### Protected baseline and implementation boundaries

- v95.3 remains the user-tested known-good fallback and must not be overwritten.
- v95.4 remains a separate GUI-text-size candidate pending user validation.
- Keep exactly two delivered native libraries: patched `libnba2k20_clean_opt.so` and `libshotmeter.so`.
- No third Dobby/ShadowHook/runtime library.
- Dobby remains statically embedded in `libshotmeter.so`; do not add a separate Dobby shared object.
- Do not modify shot probability, RNG, forced-outcome flags, difficulty, or physics.
- No implementation or build is authorized by this planning/documentation entry alone; proceed only through the validation phases and keep the known-good baseline intact.


## 25. Phase 1 source audit — existing Dobby hooks and feature gaps (2026-12-10)

**Status:** Phase 1 source inspection is complete. This was a read-only audit. No source files, hook code, audio assets, libraries, APKs, or known-good backups were modified.

### Audited source revisions

- Protected v95.3 source baseline: \`8708de91d919e70cd67f823d0138f038faf2644c\`.
- v95.4 candidate source: \`a2018fb511d9c30100c2518a6dd21ce5467a184c\`.
- The v95.4 commit changes only \`src/SHOTMETER_GUI.cpp\` (the GUI text-size scale). It does not change \`src/shotmeter_dobby_v91_selectable.cpp\`, its hook installation, or the probability proxy. Therefore the findings below apply to both source revisions.
- Main files inspected: \`src/shotmeter_dobby_v91_selectable.cpp\`, \`src/pot_mod_shotmeter_loader.cpp\`, \`src/pot_mod_native_menu_host.cpp\`, \`src/pot_mod_init_array_thunk.S\`, \`CMakeLists.txt\`, and \`tools/inject_pot_mod_into_main_elf.py\`.

### Confirmed current Dobby wiring

- The selectable plugin source includes \`dobby.h\` and calls \`DobbyHook\` to install callbacks.
- The selectable plugin CMake target links the pinned \`dobby_static\` target. The Dobby engine is statically embedded in \`libshotmeter.so\`; no standalone \`libdobby.so\` is required.
- The main ELF host source \`src/pot_mod_shotmeter_loader.cpp\` calls \`dlopen("libshotmeter.so", RTLD_NOW | RTLD_LOCAL)\`, resolves \`Shotmeter_GetApi\`, and initializes the plugin API.
- \`src/pot_mod_native_menu_host.cpp\` implements the main-library POT MOD menu host. \`src/pot_mod_init_array_thunk.S\` calls the original final initializer and then \`PotMod_MainLibraryStartup\`.
- \`tools/inject_pot_mod_into_main_elf.py\` links the host objects and injects a new RX load segment into the full-size main game ELF. The resulting main library is an in-place patched game ELF, not a separately compiled proxy/wrapper.
- Architecture conclusion: the main library supplies host/bootstrap/menu integration; Dobby's runtime hook engine resides in the plugin. Exactly two delivered native libraries remain the target.

### Existing game/runtime hook inventory

The current selectable plugin source resolves and hooks these principal paths:

| Hook target | Existing purpose |
|---|---|
| \`ShotIndicatorComponent::DoDraw\` | Read the tracked shotmeter component and render/anchor the meter |
| \`eglSwapBuffers\` | Render the overlay/GUI in the existing graphics path |
| \`VCTOUCH_DEVICE::PushEvent\` | Observe/route touch input for the GUI |
| \`EVT_UserShotReleased\` | Capture local release timing and show the existing timing feedback |
| \`PHY_LaunchShotBalancedDiceRoll\` | Intercept the chance argument passed to the game's balanced-dice shot calculation |
| Target framerate getter at main base + \`0x01510A74\` | Optional 60/90 FPS selection; guarded by a three-instruction fingerprint |
| Options row/cell input methods | Open and operate the embedded customization GUI; each selected method checks a prologue fingerprint before hooking |

The source first opens the already-loaded \`libnba_clean_opt.so\` with \`RTLD_NOLOAD\`, resolves symbols, and then installs Dobby hooks. A local Dobby self-test also verifies an original-function trampoline before game hooks are registered.

### Important discovery: the inherited probability hook changes the chance input

The current v95.3 source is **not purely observational** with respect to shooting probability:

- \`balanced_dice_proxy\` receives the game's \`original_chance\`, computes an \`applied_chance\`, and forwards the original function with \`applied_chance\`.
- The chance remapping path is active when the plugin is enabled and the Dobby probability hook has initialized successfully.
- The source currently maps Excellent to \`0.970f\` (97%), Very Early and Very Late to 0%, and Slightly Early/Late to the grade table. The table includes the discussed 17.5%, 35%, 51%, and 67% values.
- This does **not** create a second RNG roll: the original game function still receives and executes the call. However, the chance argument supplied to that original calculation is changed by the mod. In other words, it retains the game's roll mechanism but does not preserve the game's original chance input.
- The proxy receives a \`shot_type\` argument but the inspected callback does not visibly filter on that argument or explicitly check user-controlled shooter status. The release-event proxy separately filters to the currently tracked actor and a live meter state. Whether the balanced-dice target itself is reached only for the intended local jumpshots must be verified in runtime testing; do not assume it.

**Design conflict to resolve before any v96 probability-path edit:** the new project discussion says to use the game's original RNG without a second roll, and earlier planning language also says not to alter shot probability. The inherited source already alters the chance passed to that RNG. The user-approved target table also specifies Excellent = 100%, while the current source is 97%.

The next implementation must explicitly choose between:
1. **Native-chance pass-through:** forward \`original_chance\` unchanged and treat Shot Quality percentages as display/analysis data unless the original game itself produces those probabilities; or
2. **Intentional grade-based chance mapping:** retain the existing native RNG roll but deliberately supply the approved grade-based chance values (including Excellent = 100%) to it.

Do not silently choose either interpretation or change the protected v95.3/v95.4 builds. This is a required product decision before altering the probability proxy.

### Existing release feedback and audio path

- \`release_event_proxy\` forwards the original release event, then verifies that the actor matches the tracked shotmeter actor, the meter component was in the expected live state, and the timing enum is valid. It creates the existing timing-result banner; it does not read the final made/missed basket outcome.
- Excellent release currently requests the existing Green Giant/perfect sound. This is separate from the proposed miss SFX.
- The existing audio system uses OpenSL ES, an embedded Green Giant IMA asset decoded to an in-memory mono 16-bit PCM buffer, and a worker thread that polls queued request counters at roughly 10 ms intervals.
- The current worker only schedules that existing Green Giant buffer and its preview path. The two requested MP3 miss assets are not yet wired into it. Reusing the worker means adding distinct sound identities/buffers and a safe request queue, plus preparing/decoding the assets to a supported PCM representation. Do not assume the current worker can play arbitrary MP3 files directly.
- The current source does not contain hooks for \`PHY_GetPredictedShotMade\`, \`Phy_DetermineShotSimulationOutcome\`, terminal shot-made/missed status, rim/backboard collision classification, or the \`ShotOutcomePhysics\` AirBall flag. Those remain research candidates, not existing capabilities.

### Phase 1 conclusion and Phase 2 prerequisites

**Source-level items confirmed:** two-library loader structure, Dobby embedded in the plugin, existing release/timing hook, existing chance-remapping hook, existing worker/audio format, and missing prediction/final-outcome hooks.

**Not yet verified:** target ELF identity/Build ID against the actual installed clean library, candidate address signatures and calling conventions, when predicted-outcome storage becomes valid, final terminal-result timing, reliability of rim/backboard/airball flags, and whether the balanced-dice function is exclusive to the user's jumpshots.

Phase 2 must use the exact clean target ELF (expected reference hash recorded in Section 3) and validate all candidate symbols, function prototypes, instruction boundaries, global offsets, structure fields, and event ordering. If the exact binary is not available, report the binary-validation step as blocked rather than treating user-supplied offsets as confirmed.

### Protected state

- v95.3 source backup and known-good pair remain untouched.
- v95.4 remains a separate GUI-text candidate; its only source change is the GUI text-size adjustment and it remains pending the user's device validation.
- No new v96.0 source change or build was created by this audit.


## 26. Phase 2 clean-ELF verification — prediction, RNG, and outcome symbols (2026-12-10)

**Status:** Static ELF identity, exported-symbol, and disassembly checks completed against the clean main-library file found in the user's Library. No original file was changed.

### Exact clean ELF identity

- File: Library item \`/libnba2k20_clean_opt.so\`
- Size: 46,350,512 bytes
- SHA-256: \`f0b31d2050700e3d49ba53b0c6a1ce4896137e07e77b7aeed2066ebbf1de4d09\`
- ELF: ELF64, little-endian, AArch64 shared object
- Build ID: \`e8317c4f978861414000a5851641ad5543f7fc6b\`
- SONAME: \`libnba_clean_opt.so\`

The SHA-256 matches the clean-library preservation reference in Section 3. The inspection was performed against a materialized working copy, not by altering the Library item.

### Confirmed shot RNG and launch-time outcome path

The following exported functions and addresses match the exact ELF:

| Symbol | Address | Static finding |
|---|---:|---|
| \`HUR_CalculateShotChance\` | \`0x120c478\` | Shot-chance calculation entry |
| \`HUR_CalculateShotRoll\` | \`0x120920c\` | Native shot-roll helper |
| \`PHY_LaunchShot\` | \`0x1354d30\` | Common launch body |
| \`PHY_LaunchShotBalancedDiceRoll\` | \`0x1354ec0\` | 16-byte wrapper; sets flag bit 3 and branches into common launch body |
| \`PHY_LaunchShotForceBalancedDiceRoll\` | \`0x1354ed0\` | Wrapper that sets forced make/miss flag bits before entering common launch body |
| \`Phy_DetermineShotSimulationOutcome\` | \`0x135b550\` | Native chance-vs-roll decision and launch-outcome store |

Disassembly of \`Phy_DetermineShotSimulationOutcome(float, AI_NBA_ACTOR*, unsigned int)\` confirms:

- Flag bit 5 forces a make; flag bit 6 forces a miss.
- If flag bit 3 is set, it calls \`HUR_CalculateShotRoll\`; otherwise it obtains a value through the game's \`VCRANDOM_GENERATOR\` and \`ComputeUniformDeviate\`.
- The native function compares its random value with the incoming chance (\`random < chance\` is the make path).
- It stores the resulting launch-time make/miss value at main-module base + \`0x3814f58\` (the previously identified \`0x3814bb0 + 0x3a8\` location).

This confirms that the original game performs the random draw and decision. It also confirms why the existing plugin's probability hook matters: the current \`balanced_dice_proxy\` changes the chance argument before forwarding the call. It does not generate a second roll, but it does change the chance used by the native roll.

### Confirmed predicted-ball simulation path

The following symbols and addresses match the exact ELF:

| Symbol | Address | Static finding |
|---|---:|---|
| \`Phy_UpdateBallPhysics\` | \`0x13533fc\` | Physics update path |
| \`Phy_UpdateBallPrediction\` | \`0x1354034\` | Advances a simulated future-ball trajectory |
| \`Phy_ValidateBallPrediction\` | \`0x13542bc\` | Validates predicted trajectory against live ball position |
| \`Phy_InitBallPrediction\` | \`0x1354438\` | Initializes prediction context for a ball |
| \`PHY_IsBallPrediction\` | \`0x135441c\` | Checks active prediction context for the ball |
| \`PHY_GetPredictedShotMade\` | \`0x135f1dc\` | Reads predicted-shot result field |
| \`PHY_GetTotalPredictedRimBounces\` | \`0x135f1a8\` | Reads two predicted rim-bounce counters |
| \`PHY_IsShotGoingIn\` | \`0x1356bf4\` | Transient live-ball helper; not terminal outcome |

Disassembly shows \`Phy_UpdateBallPhysics\` calls \`Phy_UpdateBallPrediction\` during physics updates. The prediction routine advances a cloned/simulated ball state, tracks future samples, and updates the predicted-shot-made field at base + \`0x3815354\` (prediction context base + \`0x2f4\`). The getter simply returns this field.

**Interpretation:** \`PHY_GetPredictedShotMade\` is a candidate for the proposed early \`LIKELY MAKE / LIKELY MISS\` indicator because it reflects a ball-trajectory prediction, not the launch-time RNG value itself. Static analysis does not yet prove the precise first-valid time, reset semantics for every new shot, whether the result can be revised, or how long a prior value might remain visible. Runtime per-shot telemetry must establish those conditions before the UI treats 0 or 1 as a valid prediction. Use \`PHY_IsBallPrediction(ball)\` and the matching active ball identity as part of the validation, and preserve a neutral WAITING state when validity cannot be established.

Predicted rim-bounce counters are available at base + \`0x3815348\` and +\`0x381534c\`. They can be supporting evidence only; they do not independently prove a final rim-contact miss.

### Confirmed shot event and physical-contact candidates

These exported event functions exist in the target ELF:

| Symbol | Address | Intended role to validate |
|---|---:|---|
| \`EVT_ShotMade\` | \`0x11e8034\` | Candidate authoritative made-shot event |
| \`EVT_ShotMissed\` | \`0x1124294\` | Candidate authoritative missed-shot event |
| \`EVT_BallStruckRim\` | \`0x11e5010\` | Rim-contact event |
| \`EVT_BallHitBackboard\` | \`0x11e4cd4\` | Backboard-contact event |
| \`History_HandleBallHitRimEvent\` | \`0x14b24a4\` | Records rim contact in history |
| \`History_HandleBallHitBackboardEvent\` | \`0x14b2568\` | Records backboard contact in history |

Additional ball counters verified from disassembly:

- Current backboard bounce count reads from \`AI_BALL + 0x1b0\` via the ball-pointer global at main-module base + \`0x25eddf0\`.
- Current rim bounce count is read from \`AI_BALL + 0x1c8\` by the ShotOutcomeType condition helper.
- \`PHY_IsShotGoingIn\` and \`DirectorCondition_ShotOutcomeType_WillMakeBasket\` depend on live-ball state and must not be used alone as the terminal result.

The shot-made/missed and collision event addresses are **candidate hooks**, not yet proven to fire in the exact desired order for every jumpshot. Runtime logging must verify one per-shot association and ensure that a collision does not trigger SFX before the terminal event.

### ShotOutcomePhysics accessors — corrected pointer-relative interpretation

The target contains:

- \`ShotOutcomePhysics_GetShotPhysics(HISTORY_EVENT const*)\` at \`0x14ead98\`.
- The function returns an address based on the physics-outcome data area at \`0x28f0164\`, with a +4-byte adjustment in the returned pointer.
- Named Director condition accessors read fields relative to the pointer returned by this function. Confirmed accessor field offsets are:

| Accessor | Returned-structure offset |
|---|---:|
| \`DirectorCondition_ShotPhysicsType_RimWasHit\` | \`+0x04\` |
| \`DirectorCondition_ShotPhysicsType_BigBounce\` | \`+0x10\` |
| \`DirectorCondition_ShotPhysicsType_AirBall\` | \`+0x14\` |
| \`DirectorCondition_ShotPhysicsType_Swish\` | \`+0x18\` |
| \`DirectorCondition_ShotPhysicsType_RightThrough\` | \`+0x1c\` |
| \`DirectorCondition_ShotPhysicsType_HitBackboardFirst\` | \`+0x20\` |
| \`DirectorCondition_ShotPhysicsType_HitBackboard\` | \`+0x24\` |

The accessor symbols themselves are confirmed at \`0x1c62b00\`, \`0x1c62b24\`, \`0x1c62b40\`, \`0x1c62b5c\`, \`0x1c62b78\`, \`0x1c62bb0\`, and \`0x1c62b94\`, respectively.

**Correction to the earlier raw-global-offset notes:** do not interpret the original absolute addresses \`0x28f0178\`–\`0x28f0188\` as the respective AirBall/Swish/RightThrough/HitBackboard fields without accounting for the returned-pointer +4 adjustment. Use the named accessors or offsets relative to the returned structure pointer; do not hard-code the earlier raw absolute field addresses.

The function constructs its data by traversing history events. This supports using the physics record after the relevant shot-history events are populated, but does not establish when those fields are ready during live play. Confirm availability at the made/missed event before using them for sound classification.

### Phase 2 exit status

**Confirmed by static ELF inspection:** exact clean-library hash/Build ID, key symbol addresses/signatures, launch-time RNG flow, the prediction simulation/getter path, made/missed and rim/backboard event candidates, ball bounce counters, and pointer-relative ShotOutcomePhysics accessors.

**Still requires runtime validation:** prediction readiness/latency/reset behavior on each shot; event ordering and one-shot correlation; whether the made/missed events represent the final scoring outcome in all cases; ShotOutcomePhysics flag availability after those events; and shot-type/user-controlled actor scope.

Next phase should be read-only runtime telemetry using a separate diagnostic candidate, not a gameplay-feature patch. Keep v95.3 and v95.4 untouched.


## 27. v96 read-only runtime telemetry candidate — ARM64 build verified (2026-12-10)

**Status:** Diagnostic plugin compiled and passed static artifact checks. It has **not** yet been installed or gameplay-tested on the user's phone. The next validation step requires the user to run controlled shots with this temporary plugin and retrieve its CSV file.

### Isolated branch and protected baseline

- Diagnostic branch: \`diag/v96-shot-prediction-telemetry\`
- Branch head / build source commit: \`50820747860889d7189ea2ad6e29d33bec4584b1\`
- Branch was created from the v95.3 working source commit \`8708de91d919e70cd67f823d0138f038faf2644c\`.
- Source files changed on the diagnostic branch: \`src/shotmeter_dobby_v91_selectable.cpp\`, \`CMakeLists.txt\`, and the branch's \`.github/workflows/pot-mod-main-elf-injection.yml\`.
- The v95.3 working branch/backup was not changed. v95.4 was not changed.
- No new shot/miss SFX playback, prediction UI, or terminal feedback was implemented in this candidate. It records evidence only.

### Diagnostic instrumentation added

All diagnostic hooks are Dobby hooks installed by the existing plugin. The original functions are forwarded exactly once; the diagnostic code does not change the game result.

| Event code in CSV | Probe | What it records |
|---:|---|---|
| 1 | Existing \`PHY_LaunchShotBalancedDiceRoll\` proxy | Actor/ball pointers, shot type, timing, bank-shot flag, incoming chance and chance passed to the original function |
| 2 | Existing \`EVT_UserShotReleased\` proxy | Release actor, timing, and event floats |
| 3 | \`Phy_UpdateBallPrediction\` | After the original prediction update, whether the current ball is an active prediction and the value returned by \`PHY_GetPredictedShotMade\`; first/change samples and periodic samples |
| 4 | \`EVT_ShotMade\` | Candidate final made event and current ball bounce counts |
| 5 | \`EVT_ShotMissed\` | Candidate final missed event and current ball bounce counts |
| 6 | \`EVT_BallStruckRim\` | Rim-contact event and ball pointer/count snapshot |
| 7 | \`EVT_BallHitBackboard\` | Backboard-contact event and ball pointer/count snapshot |
| 8 | \`ShotOutcomePhysics_GetShotPhysics\` | Pointer-relative RimWasHit, BigBounce, AirBall, Swish, RightThrough, HitBackboardFirst, and HitBackboard values when this accessor is called |

The new hook candidates are guarded by four-instruction fingerprints derived from the verified clean ELF. The prediction getter helpers are fingerprint-checked before being called. If a target fingerprint does not match, that hook is skipped rather than patched.

### CSV output

- Output path: \`/storage/emulated/0/Android/data/com.t2ksports.nba2k20and/files/POT_MOD_SHOT_DIAG.csv\`
- The callbacks publish fixed-size records to a bounded 512-record ring; a separate worker writes the CSV outside the game callbacks.
- Rows include a diagnostic shot ID and actor/ball pointer values to help associate launch, prediction, contact, and terminal events.
- The event-code mapping is shown in the table above.
- The CSV is intended to be retrieved with MT Manager from the app's \`Android/data/com.t2ksports.nba2k20and/files/\` folder after gameplay.
- If the app-specific external folder cannot be opened by the process, the writer logs an open failure to Android logcat; file output still needs on-device confirmation.

### Build and artifact verification

- GitHub Actions run: \`48442742961\` — **completed successfully**.
- Run URL: https://github.com/Sampota/nba2k20-android-ndk-smoke/actions/runs/48442742961
- Diagnostic artifact ID: \`16353060725\`
- Artifact: \`pot-mod-v96-shot-prediction-read-only-diagnostic-arm64\`
- GitHub artifact ZIP size: 437,035 bytes; SHA-256: \`af2b44f7f3f64aebb21649c1e9ad3caf766df853cf7ffd2c4cb68ca0d59c5f38\`
- Extracted plugin: \`libshotmeter-v95-diag.so\`; 1,446,264 bytes.
- Plugin SHA-256: \`32137420c97af5098d9a9e7797b8bdabbc2e4fb31e229a19353e790c9e1ade5a\`.
- ELF: 64-bit little-endian AArch64 shared object; Android API floor 21; NDK 30.0.16248370.
- SONAME: \`libshotmeter.so\`.
- Required exports verified: \`Shotmeter_GetApi\`, \`Agent_OnAttach\`, \`Agent_OnUnload\`, \`JNI_OnLoad\`, \`shotmeter_plugin_set_selection\`.
- \`DobbyHook\` is a local symbol in the plugin. Dynamic dependencies contain Android system libraries and \`libc++_shared.so\`, but no separate Dobby shared library.
- Static checks and ZIP integrity passed.

### MT Manager plugin-only replacement package

A convenience ZIP was created with exactly one file at the normal APK path:

- Package: \`POT_MOD_v96_READ_ONLY_SHOT_DIAGNOSTIC_PLUGIN_ONLY.zip\`
- Internal path: \`lib/arm64-v8a/libshotmeter.so\`
- ZIP size: 437,035 bytes.
- ZIP SHA-256: \`da0e1806b36333e215ae5136c23154b093983fecb3595f68526e5f5837ee17d3\`.
- The packaged \`libshotmeter.so\` is byte-identical to the CI plugin output.

Use only as a temporary replacement of \`lib/arm64-v8a/libshotmeter.so\` in a **copy** of the user's already-working v95.3 APK. Keep the v95.3 patched \`libnba2k20_clean_opt.so\` unchanged. Do not add a third library and do not install this diagnostic plugin as a permanent production build.

### Probability behavior carried forward without alteration

This diagnostic candidate intentionally retains the v95.3 source's existing \`balanced_dice_proxy\` and probability mapping unchanged. Therefore:
- It does not generate a second RNG roll.
- It logs original and applied chance values for analysis.
- It retains the inherited mapping, including Excellent = 97% in the current source; it does **not** implement the newer 100% Excellent target.
- It does not change the existing grade table, forced-outcome flags, game difficulty, physics, or SFX behavior.

The distinction between retaining the grade table as an intentional chance input and passing through the game's untouched chance remains a separate product decision before any production probability edit.

### Validation boundary and next step

**Verified:** source branch isolation, successful ARM64 CI build, plugin architecture/SONAME/dependencies/exports, embedded Dobby symbol, artifact hashes, and ZIP contents.

**Not verified yet:** startup on the user's game, whether all Dobby hooks register on-device, whether the prediction CSV opens successfully, actual event ordering and shot-ID correlation, prediction delay/reset behavior, and final collision/physics flags during gameplay.

Next action is a controlled on-device diagnostic run. Do not interpret a successful CI build as proof of runtime hook success or accurate final outcome classification.
