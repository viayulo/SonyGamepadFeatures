# Architecture & Maintenance Reference

Internal design, runtime invariants, and upgrade boundaries for `SonyGamepadFeatures` (UE 5.8, Win64 x64, C++20).

## Module Layout

| Module | Type | Loading Phase | Platform / Target | Responsibility |
| --- | --- | --- | --- | --- |
| `SonyGamepadFeatures` | `Runtime` | `PreDefault` | All | Public types, `USonyGamepadLocalPlayerSubsystem`, procedural grip generation (`USonyGamepadHaptics`), trigger presets (`USonyGamepadTriggers`), reusable effects and mixes (`USonyPadTriggerEffectAsset`, `USonyPadHapticEffect`, `USonyPadHapticMix`, `USonyPadFeedback`), `SonyPad_*` `EKeys`, `IInputDevice` (`FInput`), state/gesture/effect processing (`FState`, `FEffects`), editor diagnostics bridge (`FInspector`). |
| `SonyGamepadWindowsV4` | `RuntimeNoCommandlet` | `Default` | `Win64`, deny `Server` | Isolated GameInput v4 provider compiled against pinned MIT headers (`GameInput.h`, `DualSenseHelper.h`). Exports only `TryGameInputV4` using opaque `IUnknown*`. |
| `SonyGamepadWindows` | `RuntimeNoCommandlet` | `Default` | `Win64`, deny `Server` | `FWindowsBackend` / `FWindowsPad`, GameInput v3 fallback, PnP transport classification, shared Windows HID, USB and Bluetooth grip and speaker playback. |
| `SonyGamepadFeaturesEditor` | `EditorNoCommandlet` | `PostEngineInit` | `Win64` | Content Browser [Input assets](#creating-assets-from-the-input-menu), Level Editor `Tools` menu registration, `SonyGamepadFeatures.Tester` Nomad tab, Slate UI (`SSonyGamepadTester`, `SSonyPadPlot`), trigger, haptic and feedback asset editing (`FTriggerDraft`, `FHapticDraft`, `FFeedbackDraft`) and live grip and speaker previews (`FMixerPreview`). |

```mermaid
flowchart LR
    subgraph Engine["Unreal Engine 5.8"]
        EI["EnhancedInput"]
        GI["GameInputBase / GameInputWindows (v3)"]
        SL["Slate / ToolMenus"]
    end

    subgraph Plugin["SonyGamepadFeatures"]
        CORE["SonyGamepadFeatures (FInput, FState, FEffects, Subsystem, FInspector)"]
        WIN["SonyGamepadWindows (FWindowsBackend, FHidPad, FHapticPlayer, FUsbSpeakerPlayer, FBluetoothAudio)"]
        V4["SonyGamepadWindowsV4 (TryGameInputV4, DualSenseHelper)"]
        ED["SonyGamepadFeaturesEditor (SSonyGamepadTester, SSonyPadPlot)"]
    end

    WIN -->|"SetBackend(IBackend*)"| CORE
    WIN -->|"TryGameInputV4(IUnknown*)"| V4
    WIN --> GI
    CORE --> EI
    ED -->|"Diagnostics()"| CORE
    ED --> SL
```

### Module & Boundary Rules

- **No GameInput types cross module boundaries**: `SonyGamepadWindowsV4` keeps its private include path (`ThirdParty/Microsoft.GameInput/4.1.327`) strictly private so `DualSenseHelper.h` never resolves `<GameInput.h>` to UE's v3 header. `SonyNativeInput.inl` is compiled separately in both `SonyGamepadWindows` (`GAMEINPUT_API_VERSION == 3`) and `SonyGamepadWindowsV4` (`== 4`).
- **Standard input ownership** — `GameInputWindows` handles native gamepads. Only unclaimed physical gamepads receive an Unreal device registered by `FConnection::BindHid`. `FGamepadState` sends standard UE keys for those devices. `SupportsForceFeedback` and `SetChannelValue*` target the focused user's selected writable HID pad.
- **Startup gating**: `SonyPad::RegisterKeys()` always runs in `StartupModule()`. Both `FSonyGamepadFeaturesModule` (`IInputDeviceModule`, preferred API `"GameInput"`) and `FSonyGamepadWindowsModule` activate only on `Win64` non-server builds when `!IsRunningCommandlet() && FApp::CanEverRender() && (!FApp::IsUnattended() || FApp::AllowUnattendedInput())`.
- **Internal headers** include `SonyPadBackend.h`, `SonyPadDiagnostics.h`, `SonyPadGripMixer.h`, `SonyPadMixSpeaker.h` and `SonyPadMixTimeline.h` under `Source/SonyGamepadFeatures/Internal/`. They are plugin-private interfaces shared via `PrivateIncludePaths` only.

## Runtime Data Flow

1. `FInput::SendControllerEvents()` ticks on the game thread (`SonyPadInput.cpp`).
2. If editor preview is active while any `USonyGamepadLocalPlayerSubsystem` exists (`!Players.IsEmpty()`), `Diagnostics().Suspend()` runs first so preview never steals a gameplay reading cursor.
3. `Backend->Update()` processes GameInput notifications before reconciling the results of asynchronous HID discovery. A native claim displaces the matching direct route before dispatch.
4. `FInput::Reconcile()` synchronizes `FConnection` entries against `Backend->Controllers` and `IPlatformInputDeviceMapper` / `FInputDeviceRegistry`.
5. Each `FConnection` expires effects, finds its focused Enhanced Input player and reads normalized samples. `FGamepadState::Dispatch` preserves digital edges in report order, generates repeats and sends the latest analog values once per tick. Changes pass through to the game's own axis modifiers. Held axes above UE's GameInput thresholds are refreshed between reports. `FState::Dispatch` emits Sony-specific events for the selected pad.

## Public API & Input Contracts

### Enhanced Input Keys (`SonyPadState.cpp`)

All 21 keys are registered under category `SonyGamepad`. `FValues::MappedTo` checks `UEnhancedPlayerInput::GetEnhancedActionMappingsView()` before forwarding events—unmapped keys emit nothing, preventing resting gravity on `AccelZ` from switching the host's active input device.

- **Axis1D (`GamepadKey | Axis1D`)**: `SonyPad_GyroX/Y/Z` (rad/s, bias-corrected), `SonyPad_AccelX/Y/Z` (m/s² including gravity), `SonyPad_YawDelta`, `SonyPad_PitchDelta`, `SonyPad_RollDelta` (degrees per input update), `SonyPad_Touch0X/Y`, `SonyPad_Touch1X/Y` (`[0, 1]` from upper left).
- **Digital (`GamepadKey`)**: `SonyPad_Touch0Down`, `SonyPad_Touch1Down`, `SonyPad_TouchClick`, `SonyPad_Tap`, `SonyPad_SwipeLeft/Right/Up/Down`.
- **Within-frame edges**: `FState::Dispatch` flushes button transitions immediately per non-motion sample so brief press/release pairs within one frame are not collapsed; analog axes are sent once at end of frame (and return to `0` once when going idle).

### Coordinate Frame & Motion Invariants (`SonyPadState.cpp`)

All providers publish samples in **UE pad-local space**: `+X` forward, `+Y` right, `+Z` up.

| Rule | Implementation (`FState::Motion`) |
| --- | --- |
| Basis transform | Polar acceleration: `(-z, x, y) * 9.80665`. Axial angular velocity (`det = -1`): `(z, -x, -y)`. |
| Continuity & staleness | Gyro and accelerometer timestamps are tracked independently because GameInput and HID may use different clocks. Each stream ignores non-increasing timestamps and breaks integration on gaps over 100 ms. After 0.1 s without motion, `ClearMotion()` clears both timestamps and readiness flags. |
| Stationary bias | `BiasWindow = 64` consecutive continuous samples with `Rate.Size() < 0.02 rad/s` and (if accel present) `Abs(Accel.Size() - 9.80665) < 0.25 m/s²`. `Recenter()` clears bias and resets `Orientation`; `ResetOrientation()` zeroes `Orientation` while preserving learned bias. |
| Deadband | When `bGyroDeadband` is enabled (default `true`, configurable via `SetMotionFilters`), `(Rate - Bias).Size() < 0.003 rad/s` is zeroed. |
| Angle & 3D orientation integration | Trapezoidal: `DeltaRad = 0.5 * (Rate + LastRate) * dt`. `YawDelta += deg(Z)`, `PitchDelta -= deg(Y)`, `RollDelta -= deg(X)` (matching UE `TRotator` signs). Body-to-world `Orientation` integrates `Orientation * FQuat(axis, angle)`. |
| Gravity tilt correction | Optional (`bTiltCorrection`, default `false` via `SetMotionFilters`). Once the gyro is ready, each continuous accelerometer reading within 2.0 m/s² of gravity corrects world-up toward `+Z` using `1 - exp(-dt / 0.35)` and the accelerometer's own interval. Combined reports integrate gyro rotation first. |

### Touch Tracking & Gestures (`SonyPadState.cpp`)

- Two slots (`FTrack[2]`) match incoming contacts by `Id`, preserving slot indices across finger crossings and partial lifts. Duplicate IDs or `NaN` positions are ignored.
- `ESample::Discontinuity` resets `FState`, clearing active contacts without firing a tap or swipe.
- Single-finger gestures trigger as one-frame pulses on lift only if `Count == 1` held for the entire contact lifetime (`bSingle`). Y displacements are scaled by `TouchAspectY = Height / Width` from `TouchPadResolution` (defaulting to `1.0` when unset) so thresholds and dominant-axis comparisons reflect physical pad proportions:
  - **Tap**: elapsed `<= 250 ms` and max aspect-scaled travel `< 0.04` width-normalized units.
  - **Swipe**: elapsed `<= 650 ms` and aspect-scaled net displacement `>= 0.25` width-normalized units; horizontal wins only when `|dx| > |dy * TouchAspectY|` (vertical wins ties).

### Pairing, Selection & Focus (`SonyPadInput.cpp`)

- **Direct HID** — `BindHid` waits for a live report and an existing local player. It allocates a distinct `FInputDeviceId` for the primary platform user, registers a `SonyGamepadHID` descriptor and follows platform user remapping. Removing the pad retires only the descriptor and mapping owned by the plugin. The tester never allocates these IDs.
- **GameInput auto-pairing** — `FConnection::UniqueDevice` requires an explicitly configured hardware label other than `Hid` and a one-to-one match between native pads and GameInput devices.
- **Manual challenge (`BeginPairing`)**: installs `FPairObserver` (`IInputProcessor`, returns `false` so gameplay still sees buttons) and correlates `Gamepad_FaceButton_Left / Top / Right` against native `GameInputGamepadX / Y / B`:
  - Total timeout `10 s`, max inter-press gap `3.0 s`, per-press match tolerance `±0.15 s`, post-completion settling window `0.2 s`.
  - Exactly one match must pass the class, label, user and binding checks. A direct HID pad already owns its device ID, so the observer can identify it directly.
- **Handles**: `FSonyPadHandle{DeviceId, Generation}` increments a monotonic `Generation` on every `Bind()`. Disconnection or user change invalidates old handles (`StaleHandle` / `Unpaired`).
- Motion filters survive sample discontinuities and temporary focus loss. Each new handle starts with tilt correction off and gyro deadband on.
- **Selection**: A user's sole paired pad auto-selects. Adding a second pad for the same user drops implicit selection until `SelectDevice()` or a pairing challenge sets `bExplicitSelection`.
- **Focus & eligibility (`FindPlayer`)**: Requires an active Slate app, exactly one matching `ULocalPlayer` for that `FPlatformUserId`, a focused or mouse-captured game viewport, `UEnhancedPlayerInput`, and an `UEnhancedInputComponent`.
- **Selection and teardown** — `ReleaseSelection()` stops effects and rumble and releases Sony keys while keeping ordinary controls active. `Release()` also neutralizes held controls and flushes the input queue on focus loss, handler or player changes, disconnect, native takeover and shutdown.

### Gameplay force feedback

`SetChannelValues` maps UE's left and right large channels to the low- and high-frequency motors. Each side also accepts its small channel, using the larger of the two values. `SetChannelValue` preserves the other channels. The Windows backend clamps to byte intensities and coalesces unchanged values. Losing a writable stream stops the motors. Tester rumble uses its own effect slot while gameplay is suspended.

### Creating assets from the Input menu

In the Content Browser, right-click an empty area of the destination folder and open **Input**, or choose **Add → Input**. Choose an asset type from the **Sony Gamepad** section. Name the asset, then double-click it to open the corresponding Advanced workspace in Sony Gamepad Tester. Right-click the asset and choose **Open in Details** to use Unreal’s property editor.

| Asset | Thumbnail | Default name | Tester workspace | First edit in Details |
| --- | --- | --- | --- | --- |
| **Sony Haptic Effect** | Left and right grip waveforms, plus optional speaker | `SHE_New` | **Grip Haptics** | Choose a preset and adjust **Details → Haptics → Strength**. |
| **Sony Haptic Mix** | Layer and speaker clips with delays and fades | `SHM_New` | **Live Mixer** | Add grip layers under **Details → Haptics → Layers** or use Live Mixer. |
| **Sony Trigger Effect** | L2 and R2 response curves across trigger travel | `STE_New` | **Triggers & Effects** | Set **Details → Triggers → Target** and choose a response. |
| **Sony Feedback** | L2, R2, grips and speaker on one timeline | `SF_New` | **Feedback** | Under **Details → Feedback**, assign a trigger effect and either a haptic effect or a mix. |

In Sony Gamepad Tester, **Save As…** suggests the same names for new drafts. When you copy an existing asset, it appends `_Copy` to the asset’s name.

Hover a tile and click **Play** for a [controller preview](Verification.md#content-browser-preview). The playing asset shows **Stop**. Opening an asset is silent. Reopening an asset preserves its working copy, including unsaved edits. If the copy is clean, reopening also picks up changes from Details. When switching to a different asset in the same workspace, the tester asks before replacing unsaved changes. Bulk opens use the standard editor.

`SonyPadAssetDefinitions` uses `UAssetDefinition_DataAsset` for editor diff and merge support. Each factory creates its own class without a class picker. The tester’s **Save As…** and the Input menu create the same runtime asset types.

The editor module registers `USonyPadThumbnailRenderer` for all four classes and uses the SVG icons and fallback illustrations in `Resources/Icons`. On module unload it removes the icon style and unregisters the renderers while the UObject system is active. During editor exit, UE 5.8 destroys the thumbnail manager before unloading the module. Once the exit purge starts, the module skips renderer removal because `UThumbnailManager::TryGet()` can still return the destroyed manager’s address.

The renderer shares the tester’s peak bins, trigger profiles and mix timing, and reads the same Feedback spans as playback. The Asset Definition supplies the native Play/Stop overlay. Hovering checks the active asset path without loading the package or starting a controller session.

### Refreshing thumbnails

Committing a Haptic Effect, Haptic Mix or Trigger Effect edit refreshes the Sony Feedback thumbnails that use it, including additional trigger cues. Edits in the tester take effect when applied to a Data Asset. Automatic refresh changes the preview in memory and leaves the Feedback package’s existing save state alone. To persist refreshed images or update older assets, [regenerate the selected thumbnails and save](Verification.md#regenerating-thumbnails).

`SonyPadThumbnailRefresh` groups committed edits by tick. It checks live references first, queries the Asset Registry for hard package references, then loads matching unopened Feedback assets asynchronously one at a time. It checks the current links again before refreshing each tile. Stale tiles can redraw at every displayed size while Unreal still has an older image on disk. The renderer reuses the prepared waveform peaks and timeline until another edit, a successful save, garbage collection of the asset or module shutdown.

### Adaptive trigger presets and Data Assets

Use **Get Sony Gamepad Local Player Subsystem** from the local Player Controller. Connect its return value to **Target** on a **Sony Gamepad → Triggers** node. **Owner** is an Object Reference that defaults to the calling Blueprint. Pass the same owner when refreshing or stopping an effect. These nodes use the player's selected controller and its **Adaptive Triggers** capability. Trigger playback works without the waveform haptics launch flag.

For example, on an input action's **Started**, call **Play Trigger Preset Pair** with **Left Preset** set to **Soft**, **Right Preset** set to **Rifle** and **Duration** set to `3.0`. On **Completed** and **Canceled**, call **Stop Trigger Effect** with **Triggers** set to **Both**. To reuse that combination, [save a split effect in the tester](Verification.md#adaptive-triggers) and replace the start call with **Play Trigger Effect**.

| Blueprint node | Pins and behavior |
| --- | --- |
| **Play Trigger Preset** | **Preset** (`ESonyPadTriggerPreset`), **Triggers** (`ESonyPadTriggerTarget`, L2, R2 or Both, default R2), **Duration** (float seconds, default 1). Both mirrors the preset in one submission. |
| **Play Trigger Preset Pair** | **Left Preset** and **Right Preset** (`ESonyPadTriggerPreset`), **Duration** (float seconds, default 1). Both sides must be available. |
| **Play Trigger Effect** | **Effect** (Sony Trigger Effect Object Reference) supplies the target, profiles and duration. Expand **Duration Override** (float seconds, default 0) to replace the duration for this play only. |
| **Stop Trigger Effect** | **Triggers** (`ESonyPadTriggerTarget`, default Both) releases the chosen sides held by **Owner**. Repeating the call is safe. Another owner's trigger, the light bar, grip haptics and speaker stay active. |
| **Make Trigger Preset** | Pure function. **Preset** and **Strength Scale** produce **Effect** (`FSonyPadTriggerEffect`) for the handle-based **Set Trigger Effect** and **Set Trigger Effects** nodes. |
| **Resolve Trigger Effect** | Pure function on the asset. **Strength Scale** produces **Left** and **Right** (`FSonyPadTriggerEffect`). Untargeted sides resolve to Off. Use the single-side setter when the other side should stay untouched. |

The three play nodes accept **Strength Scale** (float 0–1, default 1) and **Priority** (int32, default 0). Expand advanced pins for priority and preset scaling. Positive scales round to the nearest hardware level with a minimum of 1. Zero skips playback and leaves existing effects alone. The two pure functions return Off at zero scale. Durations must be finite, positive and at most 60 seconds. Replaying an unchanged effect refreshes its timer without sending duplicate reports. Scaling and duration overrides leave the asset unchanged.

Use **Switch on ESonyPadResult** on **Return Value**. Trigger calls complete synchronously. A successful request returns `Success`. A higher priority can replace a different owner's lease. An equal or lower priority returns `Busy`. On a paired request, a conflict or failed submission preserves both existing leases. Check for `Unsupported`, `Unpaired`, `StaleHandle`, `InvalidArgument` and `DeviceError` as appropriate.

`USonyPadTriggerEffectAsset` stores `FSonyPadTriggerSettings`. In **Details → Triggers**, set **Target** and **Duration**. **Effect** drives the selected side or both. For independent profiles, select **Both**, enable **Separate Right** and configure **Right Effect** for R2. In each profile choose **Use Preset → Preset** or turn off **Use Preset** and edit **Custom**. The tester and runtime resolve the same profiles. Only active profiles are validated. Custom effects require **Strength** 1–8 and **Position** 0–9. Weapon requires 2 ≤ **Position** < **End Position** ≤ 8. Vibration requires **Frequency** 1–255. Off is reserved for stopping through the low-level API.

These presets are individual responses. For a staged bow, play **Bow Draw** at the start, switch to **Bow Tension** at full draw, then stop on release. Gameplay decides when to change stages.

### Synchronized Sony Feedback

A **Sony Feedback** Data Asset combines a sequence of adaptive trigger responses with a Haptic Effect or Haptic Mix. Both audio sources can include the controller speaker. Create the asset in the [tester](Verification.md#feedback) or open **Content Browser → Add → Input** and choose **Sony Feedback** in the **Sony Gamepad** section.

**Details → Feedback**

- Assign **Trigger Effect** (Sony Trigger Effect Object Reference) and exactly one of **Haptic Effect** (Sony Haptic Effect Object Reference) or **Haptic Mix** (Sony Haptic Mix Object Reference). The asset stores references, so WAVs are stored once. Changes to a referenced source apply on the next launch.
- Cue 1 uses **Trigger Delay Seconds**, **Trigger Duration Seconds** and **First Cue Scale**. Defaults preserve the original behavior of one response at time zero using the source duration and full strength.
- Add entries under **Trigger Cues**. Each `FSonyPadTriggerCue` has its own **Trigger Effect**, **Start Seconds**, **Duration Seconds** and **Strength Scale**. Times are absolute from the start of Feedback. Delays and durations accept 0–60 seconds. Duration 0 uses the referenced effect's duration. Each strength (0–1) multiplies **Trigger Scale**. Zero mutes the cue.
- Cues can appear in any array order. L2 and R2 may overlap each other. Two active responses on the same side may touch at a boundary, but an overlap fails validation. A split response occupies both sides.
- **First Cue Mix** and **Trigger Cues → element → Mix** expose the saved **Mute** and **Solo** booleans. Both default to off. If any cue is soloed, only soloed cues can drive L2 or R2. Mute always wins, including on a soloed cue. The switches leave grip and speaker routing independent. **Check Feedback** and **Play Feedback** use the same filtered timeline.
- **First Cue Style** and **Trigger Cues → element → Style** store a **Name**, **Color** and **Locked** flag for the [Feedback tester](Verification.md#organizing-trigger-cues). These fields are editor-only. Existing cues default to the Trigger Effect name, automatic lane colors and an unlocked state.
- **Audio Delay Seconds** shifts all grips and the speaker together by 0–60 seconds. A mix retains its track delays, fades, durations, mute, solo and loop settings. **Loop Effect** repeats a single effect's audio with its embedded loop markers where available. Trigger cues run once per pass through their interval.

For example, put a split response at 0 s for 0.24 s, delay the audio by 0.06 s, and add an R2 pulse at 0.30 s for 0.10 s. Starting at 0.25 s skips cue 1, seeks the audio to 0.19 s and leaves 0.05 s before the pulse.

**Blueprint example**

1. In the local Player Controller, connect **Self** to **Player Controller** on **Get Sony Gamepad Local Player Subsystem**. Connect its return value to **Target** on **Sony Gamepad → Feedback → Play Feedback**. Assign the saved asset on **Feedback**.
2. Connect the input action's **Started** execution pin to **Play Feedback**. Set the advanced **Start Seconds** pin (float, default 0) to the desired position. Use **Switch on ESonyPadResult** on **Return Value**. Store **Playback** (`FSonyPadFeedbackHandle`) on `Pending` for queued audio or `Success` for trigger-only playback. A silent request at zero returns `Success` with an empty handle.
3. Pass the same **Owner** (Object Reference, defaults to Self) and **Playback** to the transport nodes below. For a silent scrub, call **Pause Feedback**, **Seek Feedback** with **Position Seconds**, then **Resume Feedback** when ready.
4. Connect the action's **Completed** and **Canceled** events to **Stop Feedback**. Set **Fade Out Seconds** to `0.025` for a short audio release. The matching triggers release immediately and future cues are canceled.

| Node | Inputs and behavior |
| --- | --- |
| **Check Feedback** | Same sources, start time, overrides and priority as **Play Feedback**. Returns `Success` when the remaining routes are available. Sends no output and reserves no slots. |
| **Play Feedback** | Starts at the chosen frame. Applies only the remaining part of an active trigger and skips finished cues. Each launch with active outputs returns a new handle. |
| **Pause Feedback** | Releases the matching outputs and freezes the playhead. The play retains its prepared sample data until resumed, stopped or cleaned up. |
| **Seek Feedback** | **Position Seconds** (float) moves triggers, grips and speaker together. A running play restarts at that frame. A paused play stays silent. Positions must be finite, nonnegative and before the end. |
| **Resume Feedback** | Rechecks the remaining routes. A conflict returns `Busy` and leaves playback paused. Resume and seek keep the handle and live audio level targets. |
| **Get Feedback Position** | Pure query returning `ESonyPadResult`, **Position Seconds** (float) and **Paused** (bool). A finished, stopped or foreign play returns `StaleHandle`. |
| **Is Feedback Playing** | True while a matching trigger, pending cue, grip or speaker is active, including silent gaps. False while paused. |
| **Stop Feedback** | Releases the remaining outputs and discards a paused play. **Fade Out Seconds** (float 0–5, default 0) applies only to active audio. |
| **Is Feedback Valid** | Pure check on the asset. Validates references, intervals, settings and samples offline. |
| **Get Feedback Duration** | Pure query on the asset. Returns the final enabled output’s end time in seconds, −1 for an unbounded loop, or 0 for an invalid or silent asset. |

The advanced **Trigger Scale**, **Grip Scale** and **Speaker Scale** pins are floats from 0 to 1, default 1. Each multiplies its saved scale. **Pan Offset** adds −1 to +1 to each authored grip pan. **Priority** (int32, default 0) controls takeover at launch. Mix tracks retain their own priorities. Split the **Playback** struct pin and use **Audio** (`FSonyPadHapticMixHandle`) with **Update Haptic Mix** or **Set Haptic Mix Speaker Scale** to adjust running audio. Keep the full handle for the transport nodes.

**Timing and ownership**

- Enable `-SonyPadEnableHaptics` for waveform playback. An audible speaker needs **Synchronized Audio** and the paired speaker and grip routes, even if grip gain is zero. A muted or finished speaker uses the grip route alone. Muted triggers leave both sides untouched.
- `FEffects` checks capabilities and priority before submitting output. Each requested side is reserved through its final cue, including gaps. Another owner needs a higher priority to take it over. A replacement cancels later writes on the displaced side. Pausing releases reservations. Seek and resume never replace unrelated active layers or newer trigger leases.
- The audio worker consumes speaker and grip samples on one 48 kHz clock. Delayed trigger changes follow the rendered position on the next game-thread update. Without audio, elapsed time drives the sequence. A single trigger at launch keeps its independent real-time expiry. Trigger reports have separate device latency. A hitch can skip an entire short cue. `Pending` confirms queue acceptance.
- A rejected initial trigger report prevents audio submission. Immediate audio rejection attempts to restore the previous trigger responses, deadlines and owners. Failed restoration resets the affected side. Later outputs can finish independently. Owner loss, focus loss and disconnect clear active and paused plays.

**Feedback tester editing and loops**

The [Feedback timeline](Verification.md#editing-the-feedback-timeline) shares zoom, snap, range and selection controls with Live Mixer. The two workspaces keep independent views, selections and clipboards. The preview range stays in the tester and is independent of source audio loops and Blueprint playback.

- `FFeedbackDraft` addresses each [selected cue](Verification.md#editing-multiple-trigger-cues) once by its asset index, even when it drives both L2 and R2. Group drags apply a common offset in 48 kHz frames. The draft validates both sides of the proposed sequence before committing the group.
- Reordering moves whole cues between the first slot and the additional array. The draft remaps the selection, range anchor and both trigger lanes to the new indices. Absolute starts and the preview clock stay fixed. A drop that would move a locked cue or use a row from a replaced draft is rejected.
- The cue clipboard uses a transient `USonyPadFeedback` to keep Trigger Effect references alive across draft changes. It carries timing, strength, name, color, mute and solo into editable copies. Paste aligns the earliest start to the playhead. Duplicate uses the latest selected end and leaves the clipboard intact. Both preserve asset order and keep the destination audio settings.
- The editor draws muted, excluded and zero-strength cues in gray and keeps them available for selection. Gameplay omits them from overlap checks, trigger reservations and duration. Every source, time and scale must still be valid.
- [Single-cue preview](Verification.md#mixing-and-previewing-trigger-cues) uses a separate trigger-only timeline starting at zero. It resolves the cue with its saved duration override and levels while bypassing mute, solo and the preview loop. The inspector owns a normal Feedback handle for controller playback. This preview works before a haptic source is assigned. A saved Feedback asset still requires one audio source.
- [Live trigger adjustments](Verification.md#live-trigger-adjustments) use `FFeedbackDraft::ApplyTriggerMix` to validate both trigger lanes together. For a running controller preview, the inspector keeps the original audio routes and loop range. `FEffects::UpdatePreviewTriggers` checks both sides at the current frame and sends only changed responses before committing the schedule. A busy trigger or failed write leaves the draft and history unchanged.
- The same preview handle, audio streams and playback clock continue through mute, solo and strength edits. Silencing the last trigger releases its reservation. A silent preview can still wrap or reach its original end. A paused edit updates the schedule for resume. **Save** and **Save As…** carry the new levels and switches into future calls to **Play Feedback**.
- [Feedback history](Verification.md#undo-and-redo-in-feedback) retains up to 32 draft edits plus a starting state. Each state stores the loop range and holds a transient Feedback object for the settings. Loop-only edits share the previous settings. Referenced assets stay alive through garbage collection without duplicating their waveform data.
- Each command remembers the cue selection, range anchor and playhead before and after the edit. A continuous gesture commits once on release. Restoring a state stops playback and rebuilds the timeline without writing an asset or changing the saved baseline. Only saving uses the existing asset transaction.

- `FFeedbackTimeline::SelectRegion` keeps only tracks intersecting the selected interval. A repeating preview reserves the required trigger sides through silent gaps. Pause releases the routes and resume rechecks them.
- `FMixStart` carries the start frame, audio delay and editor preview range into the grip and speaker mixers. Both wrap at the exclusive out frame on the 48 kHz clock, including when a single render buffer spans multiple passes. The game thread evaluates trigger cues at the wrapped position. Trigger-only previews use elapsed time modulo the range length. A cue shorter than the update interval can be missed.

### Procedural grip haptics

For a first impact in Blueprint, launch with `-SonyPadEnableHaptics` and use a DualSense or DualSense Edge with a working waveform route. In the local Player Controller graph, connect **Self** to **Player Controller** on **Get Sony Gamepad Local Player Subsystem**. Drag its return value to **Sony Gamepad → Haptics → Play Grip Preset** as **Target**. Connect the impact event to the execution input. Choose **Heavy Hit**, set **Strength** to `0.35`, and leave **Pan** at `0`. Inspect **Return Value** with **Switch on ESonyPadResult**.

| Node | Inputs and behavior |
| --- | --- |
| **Play Grip Preset** | **Preset** (`ESonyPadGripPreset`), **Strength** and **Pan** (float). Expand for **Priority** and **Seed** (int32, default 0). |
| **Play Grip Pulse** | **Frequency Hz** (float, 10–400, default 120), **Duration** (float, 0.005–5 seconds, default 0.1), **Strength** and **Pan**. Expand for **Decay** (float, 0–1, default 0.35) and **Priority** (int32, default 0). Zero decay sustains the sine tone. Both ends always fade to zero. |
| **Stop Grip Haptics** | Cancels the current owner's grip waveform or all their mixed layers. Safe to repeat. Other owners, speaker, triggers and light are unaffected. |
| **Generate Grip Preset** / **Generate Grip Pulse** | Standalone functions in `SonyGamepadHaptics.h`. Use the same synthesis controls without a player, owner, priority or hardware. **Samples** is a float array in interleaved 48 kHz L/R order. On `Success`, pass it to **Play Haptic Waveform** with a current device handle. Cache the array for repeated use. Invalid inputs clear it. |

**Owner** (Object reference) defaults to **Self** on play and stop. Use the same owner to cancel an effect from another graph. **Strength** ranges from 0 to 1 (default 0.65). Zero strength skips playback with `Success` and leaves any current effect running. Generation at zero strength returns a silent buffer. **Pan** ranges from −1 (left only) through 0 (both grips) to +1 (right only). Out-of-range or non-finite values return `InvalidArgument`.

| Preset | Duration | Pattern |
| --- | ---: | --- |
| Light Hit | 15 ms | Three cycles at 200 Hz |
| Heavy Hit | 182 ms approx. | Light Hit followed by five fading cycles at 30 Hz |
| Metal Tap | 195 ms | Light Hit followed by a 280 Hz ring |
| Explosion | 450 ms | A 60 Hz impact over fading filtered noise |
| Footstep | 100 ms | An 80 Hz contact and a smaller 140 Hz tap. Fire once at each foot contact and alternate Pan, e.g. −0.6 and +0.6. |
| Rain | 800 ms | Drops vary in spacing, level, frequency and position |
| Wind | 1 s | Low-frequency noise with a gradual swell |
| Surface Friction | 500 ms | A rougher burst of filtered noise |

**Play Grip Preset** plays once and replaces the same owner's previous waveform. Change **Seed** for a different repeatable variation of Explosion, Rain, Wind or Surface Friction. For looping or overlapping presets, use [Play Grip Preset Layer](#looping-and-mixing-grip-layers).

The subsystem resolves the current player's selected handle on each call and checks assignment and viewport focus. For positive strength, `Pending` means the worker accepted the clip. `Unpaired` indicates missing selection or an inactive player. Use **Get Devices** and **Select Device** when multiple pads belong to the same player. `Unsupported` indicates unavailable input or waveform support. Check `SonyPad.Devices` for `selected=1`, `active=1` and `hapticsEnabled=1`. No fallback rumble is generated.

### Reusable Sony Haptic Effects

1. Open **Tools → Sony Gamepad Tester → Advanced → Grip Haptics**. Choose a preset, **Custom Pulse** or **WAV** and adjust **Strength** and **Pan**. Both channels update without a controller. Click **Save As…** and select a project Content folder. See the [tester workflow](Verification.md#grip-haptics) for import, preview and reload controls.
2. In a local Player Controller Blueprint, connect **Self** to **Player Controller** on **Get Sony Gamepad Local Player Subsystem**. Connect its output to **Target** on **Play Grip Effect**, wire the event to the execution input and select the saved asset on **Effect** (Sony Haptic Effect Object Reference).
3. Leave **Owner** (Object reference) at **Self**. **Strength Scale** (float, 0–1, default 1) multiplies the saved strength. **Pan Offset** (float, −1 to +1, default 0) adds to the saved pan and clamps the sum to the grip range. Expand the node for **Priority** (int32, default 0). Overrides apply to this play only.
4. Branch on **Return Value** (`ESonyPadResult`). `Pending` means the one-shot effect was queued. An effective strength of zero returns `Success` without sending a clip. A missing asset or invalid settings return `InvalidArgument`. **Stop Grip Haptics** with the same owner cancels playback. Gameplay uses the same selection, focus and waveform route checks as **Play Grip Preset**.

You can also open **Content Browser → Add → Input** and choose **Sony Haptic Effect** in the **Sony Gamepad** section. Under **Details → Haptics**, set **Source** to **Preset** for **Preset** and **Seed**, **Pulse** for **Frequency (Hz)**, **Duration (s)** and **Decay**, or **WAV** to use a previously imported grip track. Import and replace files in the tester. All three sources use **Strength** and **Pan**. New effects start at Heavy Hit, strength `0.35`, pan `0`.

`USonyPadHapticEffect` stores the synthesis parameters, converted WAV tracks and base filenames in `FSonyPadHapticSettings`. Imported samples and their optional `FSonyPadWaveLoop` markers travel with the asset when cooked. Each marker uses an inclusive `StartFrame` and exclusive `EndFrame` at 48 kHz. Two zeroes mean no marker. Only the WAV source uses `GripLoop`. Playback needs no source files, disk access or editor modules. Procedural sources render on demand. Switching sources retains any imported grip track until you use **Remove** in the WAV panel.

### Synchronized speaker and grip playback

1. In the [tester](Verification.md#grip-haptics), use [**Import Pair…**](Verification.md#wav-import) for matching WAVs or choose a grip source and click **Import Speaker WAV…**. Set **Volume** and save. For example, pair **Heavy Hit** with a short impact sound. Both tracks start at time zero, including any leading silence. Either can be longer.
2. Drag from **Get Sony Gamepad Local Player Subsystem** to **Play Synchronized Effect**. Connect the event to **Exec**, select the saved **Effect** (Sony Haptic Effect Object Reference) and leave **Owner** (Object reference) at **Self**. **Strength Scale** and **Speaker Scale** (floats, 0–1, default 1) multiply the two authored levels independently. Advanced pins **Pan Offset** (float, −1 to +1, default 0) and **Priority** (int32, default 0) work as on **Play Grip Effect**.
3. Check **Return Value** (`ESonyPadResult`). `Pending` means both tracks were queued. `Unsupported` means the selected controller lacks a [shared route](WindowsBackend.md#synchronized-playback). Check **Synchronized Audio** (bool) on **Get Capabilities**. A missing speaker track, invalid clip or invalid scale returns `InvalidArgument`. Two zero levels return `Success` without taking either slot.
4. **Stop Synchronized Effect** on the same subsystem releases the current speaker and grip slots held by **Owner** and leaves lights and triggers alone. **Stop Grip Haptics** still cancels only the grips. **Play Grip Effect** plays only the grips even when a speaker track is present.

To render offline, drag from an effect reference to **Generate Grip Effect** or **Generate Speaker Cue**. On `Success`, **Samples** is an interleaved stereo float array and **Mono Samples** is a mono float array. Both use 48 kHz and the authored levels. The speaker volume defaults to `0.15`.

### Looping and mixing grip layers

Use **Sony Gamepad → Haptics** on **Get Sony Gamepad Local Player Subsystem**. All layer nodes target the selected controller. **Owner** (Object reference) defaults to **Self**. A successful start returns `Pending` and a new **Layer** (`FSonyPadGripLayerHandle` struct). Keep this handle to adjust or stop just that instance.

**Example — wind with impacts**

To try this mix before wiring the Blueprint, open [Live Mixer](Verification.md#live-mixer), choose **Load Wind + Heavy Hit** and click **Play All**. Use **Play** on Heavy Hit to repeat the impact while Wind continues.

The [Live Mixer transport](Verification.md#scrubbing-and-resuming-a-mix) keeps its marker and paused session in the editor. Seeking converts the marker to a 48 kHz frame, positions each source and warms grip ducking and limiting with up to 100 ms of local audio. Scrubbing renders the next 250 ms locally. **Play From Here** submits the remaining tracks. **Pause** retains the voice cursors and releases the tester’s device slots. **Resume** checks the selected controller and output routes again. Saved mixes and Blueprint playback always start at frame zero.

For [Play Loop](Verification.md#zoom-snapping-and-loop-regions), the tester converts the selection to an inclusive start and exclusive end in `FMixLoopRegion`. Only overlapping tracks participate. `FMixTimeline` wraps the grip and speaker cursors on the 48 kHz source clock inside each worker pull. A completed one-shot waits silently for its next pass, keeping its slot and handle. Looping needs no per-pass device submission or editor timer. The zoomed view and snap grid affect editing only.

[Group editing](Verification.md#editing-multiple-grip-layers) keeps selection on each `FPreviewLayer`. `FMixerPreview` tracks a weak range anchor and a tester-local clipboard of `FSonyPadHapticMixLayer` snapshots. Group moves apply one bounded shift at 48 kHz to preserve relative start times. Paste and Duplicate validate all starts and available layer slots, then rebuild every grip before appending the group. New rows start idle with fresh playback state. Grip copies exclude the shared speaker. Saving a mix keeps its authored layers and speaker settings. Selection and clipboard state stay in the tester.

[Layer organization](Verification.md#organizing-grip-layers) uses the saved grip name and array order. `LayerColor` and `bLocked` live under `WITH_EDITORONLY_DATA` on `FSonyPadHapticMixLayer`. Automatic colors follow row position. Explicit colors and locks follow the row through saves, reloads and history. `SSonyPadLayerRow` uses the same order calculation for drop feedback and commit. Reordering moves references to the existing preview rows so their audio buffers, start times, playback handles and selection stay intact. The mixer rejects a batch edit if it would modify a locked grip. New copies start unlocked.

[Undo, redo and edit history](Verification.md#undo-redo-and-edit-history) belong to the Live Mixer working copy. `FMixerPreview::FEdit` records the controls, row order, selection and loop region before and after each change. Nested edits and continuous drags share a single step. The last 32 steps retain references to the original grip rows and share unchanged speaker PCM. Restoring a step stops the tester’s preview, clears live handles and meters, and restores the recorded controls. Saved row identities follow the latest successful apply, even when undo restores a removed row. Only applying the working copy to a persistent asset creates an Unreal Editor transaction. A successful load, reload or new mix resets local history.

1. When entering a windy area, call **Play Grip Preset Layer** once. Choose **Wind**, enable **Loop**, set **Strength** to `0.25` and **Fade In Seconds** to `0.2`. On `Pending`, promote **Layer** to a variable named `WindLayer`.
2. When the wind speed changes, call **Update Grip Layer** with `WindLayer`, **Strength Scale** `0.4`, **Pan Offset** `−0.3` and **Fade Seconds** `0.15`. The loop keeps its playback position. Avoid starting another loop on Tick.
3. On impact, call **Play Grip Preset Layer** again. Choose **Heavy Hit**, leave **Loop** off, set **Strength** to `0.5`, then expand the node and set **Priority** to `1`. Wind softens during the impact and recovers automatically.
4. When leaving the area, call **Stop Grip Layer** with `WindLayer` and **Fade Out Seconds** `0.2`. Use **Stop Grip Haptics** for an immediate stop of all this owner's grip effects.

| Node | Source and controls |
| --- | --- |
| **Play Grip Layer** | **Effect** (Sony Haptic Effect Object Reference) supplies a preset, custom pulse or imported WAV. **Strength Scale** multiplies the authored strength. **Pan Offset** adds to the authored pan. The speaker track stays silent. |
| **Play Grip Preset Layer** | **Preset** (`ESonyPadGripPreset`), **Strength** (default `0.65`), **Pan**, and advanced **Seed** (int32, default `0`). Each loop repeats the same generated clip. |
| **Play Grip Waveform Layer** | **Samples** (float array) accepts 48 kHz stereo L/R pairs in −1 to +1, up to 60 seconds. Connect **Samples** from **Generate Grip Pulse** on `Success`. **Strength Scale** and **Pan** apply to the supplied samples. |
| **Update Grip Layer** | Set **Strength Scale** and **Pan Offset** for that handle. A preset layer's new level and pan replace its starting values. **Fade Seconds** defaults to `0.025`. |
| **Stop Grip Layer** | **Fade Out Seconds** defaults to `0.025`. Zero stops immediately. Updates cannot revive a releasing layer. |
| **Is Grip Layer Playing** | Returns a bool for the given **Owner** and **Layer**, including muted layers and those fading out. |

All start nodes expose **Loop** (bool, default false), **Fade In Seconds** (float, default 0) and **Priority** (int32, default 0). Levels are floats from 0 to 1. Scales default to 1. Pan and offsets range from −1 to +1 and default to 0. Fade times range from 0 to 5 seconds. Zero strength keeps the cursor moving silently. With **Loop** on, **Play Grip Layer** plays the intro of a marked WAV once and repeats the embedded range. Unmarked clips and raw sample arrays repeat in full. One-shots include the tail after the loop.

Each controller supports eight simultaneous layers across all owners. At capacity a strictly higher priority replaces the oldest layer at the lowest priority. Otherwise the request returns `Busy`. An ended, stolen, foreign or unknown handle returns `StaleHandle` on update or stop. Owner destruction, loss of player focus, selection changes, route loss and disconnect release affected layers. Start a new layer after reselecting a pad.

### Playing a saved Haptic Mix in Blueprint

1. In **Tools → Sony Gamepad Tester → Advanced → Live Mixer**, choose **Load Wind + Heavy Hit**, then [save the mix](Verification.md#saving-and-loading-mixes) as `DA_WindImpact`. For hardware playback, launch with `-SonyPadEnableHaptics` and select a DualSense or DualSense Edge with a working grip route.
2. In a local Player Controller Blueprint, connect **Self** to **Player Controller** on **Get Sony Gamepad Local Player Subsystem**. Drag its return value to **Target** on **Sony Gamepad → Haptics → Play Haptic Mix**. Connect your zone-entry event to the execution input, set **Mix** (Sony Haptic Mix Object Reference) to `DA_WindImpact` and leave **Owner** (Object reference) at **Self**.
3. Connect **Return Value** to **Switch on ESonyPadResult**. On `Pending`, store **Playback** (`FSonyPadHapticMixHandle` struct) in a variable. The impact plays once while Wind continues looping. Each play returns its own handle. Keep separate variables for overlapping plays.
4. When the wind changes, call **Update Haptic Mix** with that **Playback**, **Strength Scale** `0.5`, **Pan Offset** `−0.25` and **Fade Seconds** `0.15`. On exit, pass the same **Playback** and **Owner** to **Stop Haptic Mix** with **Fade Out Seconds** `0.2`. **Is Haptic Mix Playing** returns true while any row is playing or fading out.

**Strength Scale** (float, 0–1, default 1) and **Pan Offset** (float, −1 to +1, default 0) apply relative to each saved row on play and update. Updates replace the previous overrides and leave completed one-shots alone. All fade pins are floats in seconds from 0 to 5. Expand **Play Haptic Mix** for **Fade In Seconds** (default 0). Update and stop default to 0.025 seconds.

**Play Haptic Mix** plays only the grips, even when the asset contains a speaker cue. It skips rows with **Mute**, zero authored strength or exclusion by **Solo**. Mute wins over solo. These rows keep their positions as empty entries in **Playback → Layers** (array of `FSonyPadGripLayerHandle`). Split the **Playback** struct pin and use **Get (a copy)** with a zero-based row index to control a single layer with the [grip layer nodes](#looping-and-mixing-grip-layers). A fully silent mix or zero starting scale returns `Success` with no handle. Updating an existing playback to zero keeps its playheads advancing.

The mixer prepares all participating rows before the first device pull. A running stream accepts the group between two pulls. If there are too few free slots, each required replacement must beat a distinct lower-priority voice. Ties among existing voices favor removing the oldest. Every participating row must outrank another owner's exclusive grip lease. A priority conflict returns `Busy` without a partial start. Invalid settings or more than eight rows return `InvalidArgument`. A handle with no surviving controllable rows returns `StaleHandle` on update or stop.

### Playing a synchronized Haptic Mix

1. In [Live Mixer](Verification.md#live-mixer), choose **Import Pair…** or add a grip layer and use **Controller Speaker → Import WAV → Speaker…** for a separate cue. Save the mix. For controller playback use `-SonyPadEnableHaptics` and check **Get Capabilities → Synchronized Audio** (bool) on the selected DualSense or DualSense Edge.
2. In the local Player Controller Blueprint, use **Get Sony Gamepad Local Player Subsystem** as **Target** for **Sony Gamepad → Haptics → Play Synchronized Mix**. Connect the event to **Exec**, select the **Mix** (Sony Haptic Mix Object Reference) and leave **Owner** (Object reference) at **Self**. **Strength Scale** and **Speaker Scale** (float, 0–1, default 1) multiply the saved levels separately. Advanced pins are **Pan Offset** (float, −1 to +1, default 0), **Fade In Seconds** (float, 0–5, default 0) and **Priority** (int32, default 0).
3. Connect **Return Value** to **Switch on ESonyPadResult**. On `Pending`, store the entire **Playback** (`FSonyPadHapticMixHandle` struct). Keep this value for all group calls, even if you also read **Layers** for individual grip controls. The speaker repeats according to its own **Loop** setting. Either track can finish first.
4. Call **Set Haptic Mix Speaker Scale** with the same **Owner** and **Playback**, **Speaker Scale** (float, 0–1, default 1) and **Fade Seconds** (float, 0–5, default 0.025). Zero silences a running speaker while its playhead advances. One restores the saved volume. **Update Haptic Mix** changes the grips independently. A finished or replaced track returns `StaleHandle` when adjusted.
5. **Is Haptic Mix Playing** (bool) includes the speaker. **Stop Haptic Mix** fades the surviving voices of that playback together. It leaves unrelated grip layers and any replacement speaker cue alone.

An enabled cue starts a fresh pair on a [shared device clock](WindowsBackend.md#synchronized-playback). **Priority** must beat other owners' active speaker and grip priorities or the call returns `Busy` without starting either track. A successful start replaces the previous streams. Grip rows keep their own priorities for subsequent mixing. Use **Play Haptic Mix** to add grips to an existing mix without replacing the speaker.

A missing or invalid speaker clip returns `InvalidArgument`. A muted cue, zero saved volume or zero initial **Speaker Scale** uses grip-only playback. An enabled cue can play over silent grips. If the synchronized route is unavailable, the node returns `Unsupported`. Use **Play Haptic Mix** for an explicit grip-only fallback.

### Mix timing at runtime

**Play Haptic Mix** and **Play Synchronized Mix** read [the saved timeline](Verification.md#sequencing-a-mix) from **Mix** (Sony Haptic Mix Object Reference). Existing graphs and assets with zero timing values retain simultaneous starts. Each play has its own frame zero, including a group added to a running stream. Use the same **Playback** handle for the entire sequence.

- Each scheduled row reserves a voice immediately. **Is Haptic Mix Playing** and **Is Grip Layer Playing** include queued voices. They advance on the 48 kHz output clock and cannot duck other voices during the delay. **Stop Haptic Mix** and **Stop Grip Layer** cancel waiting voices immediately even when the stop has a nonzero fade.
- `FSonyPadMixTiming` stores four floats in seconds. Start delay and duration accept 0–60. Fade-in and fade-out accept 0–5. Non-finite or out-of-range settings return `InvalidArgument` before playback. One-shots end at the earlier of the clip end or the duration limit. Loops repeat until their limit or an explicit stop. A duration of zero disables the limit.
- `FMixTimeline` converts times to sample frames. The source cursor wraps independently, so neither the delay nor the attack repeats. Linear fades use the lower of the two gains where they overlap. The **Fade In Seconds** pin multiplies the authored envelope with an additional level ramp from each track's first sample. Live scale and pan updates leave the envelope intact. The **Fade Out Seconds** pin on **Stop Haptic Mix** controls early release.
- Leading silence in a WAV follows the authored delay. Speaker and grip tracks can have different delays, lengths and fades while sharing one launch. For a synchronized impact, use the same start on the speaker cue and the grip layer and align the attacks in the source files.
- Each row and the shared speaker have independent WAV markers and **Loop** switches. `FMixTimeline` uses the same marker boundaries for playback, seeking and timeline region repeats. Match both the intro duration and loop period to keep repeated events aligned. Turning **Loop** off lets the current pass run through the tail unless a duration limit ends it first.

### Effect Arbitration (`FEffects` in `SonyPadState.cpp`)

`FEffects::PlaySynchronized` checks validity, capabilities and priority on both slots before calling `IController::SetSynchronized` once. A conflict on either returns `Busy`. A failed submission retains both prior leases. Accepted tracks share a timeout of the longer duration plus 0.5 s and can subsequently finish, stop or be replaced independently.

- Each output has its own slot. The slots are `Light`, `Left`, `Right`, `Haptics`, `Speaker` and, in editor builds, `TestRumble`. Timed leases require a valid owner and a positive duration. The limit is 60 seconds for controls and 60.5 seconds for audio to allow for transport completion.
- `FEffects::StartPairedMix` checks both slots before submitting `FGripMixer` and `FMixSpeaker` in one `SetSynchronizedMix` call. The speaker lease follows the device clock through loops and release. Owner loss, route loss, device completion or explicit stop releases it. The playback handle identifies the speaker instance separately from the grip layers.
- The grip slot can carry either a live `FGripMixer` or an exclusive lease. Individual layers and saved mixes can overlap within it. Ordinary grip and synchronized calls replace the mix if every active layer belongs to the caller or has lower priority. The first layer can replace an exclusive grip lease under the same rule. A rejected handoff leaves the previous playback in place.
- Layer duration follows the output sample clock. Loops continue until a scheduled cutoff, stop or release. The mixer sums signed stereo contributions, reduces lower-priority layers to 35% over 2 ms during higher-priority activity and restores them over 30 ms. A linked limiter reduces both channels together when either exceeds full scale and recovers over 50 ms.
- Live leases owned by another `UObject` reject `Priority <= Lease.Priority` with `ESonyPadResult::Busy`; strictly higher priority preempts.
- The handle-based **Set Trigger Effect** and **Set Trigger Effects** nodes retain their low-level behavior. `SanitizeTrigger` clamps strength to 0–8, position to 0–9 and frequency to 0–255. Weapon clamps position to 2–7 and the end to position + 1 through 8. Off, zero strength or zero vibration frequency releases the targeted lease. `FEffects::ApplyTriggers` routes a single side through `Apply` and checks both leases before a paired `IController::SetTriggers` write. `StopTriggers` uses one paired reset if the caller owns both targeted sides and releases only the caller’s side when ownership differs.
- Duplicate unchanged `Color` / `Trigger` requests refresh lease expiry without resending hardware packets. `Haptics`, `Speaker` and `TestRumble` always dispatch (`bRepeatable`).
- `PlayHapticWaveform` accepts up to 60 s of finite interleaved stereo floats at 48 kHz. Raw and procedural playback share `FEffects::PlayGrips`, which returns `Pending` on acceptance and leases the single grip slot for `duration + 0.25 s`. Bluetooth completion or loss of the waveform route releases the lease early.
- `PlaySpeakerCue` accepts 1–2,880,000 finite mono floats at 48 kHz. It uses priority 0 and returns `Pending` when the worker accepts the cue. A new cue from the same owner replaces the previous one. Playback completion, route loss or a timeout at `duration + 0.5 s` releases the lease.
- Each `FWindowsPad` owns one `FBluetoothAudio` session. The game thread replaces the pending clip for each slot under a lock. The worker owns both playheads, filters, codecs and one audio counter. It takes queued samples under the lock, then prepares and writes a single report per tick outside the lock. A stop waits for the affected output to release. The last stop joins the worker before the HID handle closes.
- Bluetooth waveforms stop any direct HID rumble and suppress further motor writes until the grips finish. Fresh rumble requests can then drive the motors again. Native GameInput rumble is controlled separately by UE and can switch the actuators out of waveform mode.

## Engine Coupling & Upgrade Watchpoints

When upgrading Unreal Engine beyond 5.8, re-verify these host-engine touchpoints:

| Dependency | File | What to Re-verify |
| --- | --- | --- |
| `GAMEINPUT_API_VERSION == 3` | `SonyGamepadWindows.cpp` | Compile-time `static_assert`. If UE upgrades to GameInput v4 natively, `SonyGamepadWindowsV4` isolation can be retired or updated. |
| `libOpus` | `SonyPadBluetoothAudio.cpp`, `SonyPadSpeaker.cpp`, `SonyGamepadWindows.Build.cs` | Verify Win64 Opus encoder support and the engine's standalone Speex interleaved float resampler symbol prefix. |
| `FGameInputBaseModule::GetGameInput()` | `SonyGamepadWindows.cpp` | Queried asynchronously on the thread pool (250 ms × 40 retries) because late subscribers can miss UE's startup delegate and direct calls may block. |
| `UE::GameInput::GetHardwareDeviceIdentifierName`, `GetDeviceScopeClassName`, `GetInstalledGameInputVersionInfoString`, `GetHapticEndpointFactory` (`UE_GAME_INPUT_SUPPORTS_HAPTICS`) | `SonyGamepadWindows.cpp` | Non-reflected `GameInputBase` helper declarations; check header signatures after engine upgrades. |
| `UGameInputDeveloperSettings` / `UGameInputPlatformSettings` | `SonyGamepadWindows.cpp` | `FindDeviceConfiguration`, `bProcessGamepad`, `bProcessController`, `bProcessControllerButtons`, `ControllerButtonMappingData`, `bProcessRawInput`. |
| `UEnhancedPlayerInput::GetEnhancedActionMappingsView()` | `SonyPadState.cpp` | Used every dispatch tick to filter mapped keys without allocating. |
| `FInputDeviceRegistry::FindDescriptor()` | `SonyPadInput.cpp` | Used during `Reconcile()` and `UpdatePairing()` to match `InputDeviceName` and `HardwareDeviceIdentifier`. |
| `SONY_GAMEPAD_V3_ONLY=1` | `SonyGamepadWindowsV4.Build.cs` | Disables v4 headers (also disabled automatically on `Arm64` or if either pinned header is absent). Re-generate / rebuild when toggling. |
