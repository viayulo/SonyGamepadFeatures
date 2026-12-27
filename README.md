# Sony Gamepad Features

**English** · [日本語](Docs/l11n/README.ja.md) · [한국어](Docs/l11n/README.ko.md) · [简体中文](Docs/l11n/README.zh-Hans.md) · [繁體中文](Docs/l11n/README.zh-Hant.md)

A project-agnostic **Unreal Engine 5** source plugin for **Windows x64** adding Enhanced Input keys and per-player device controls for the **DUALSHOCK®4** (rev 1 & rev 2), **DualSense™**, and **DualSense Edge®** wireless controllers.

UE's `GameInputWindows` handles ordinary controls and gameplay rumble when it recognizes the controller. For an unclaimed supported USB or Bluetooth gamepad, the plugin automatically reads Windows HID and drives the same Unreal gamepad keys and force feedback. It also provides motion, touch, gestures, light bar control, adaptive triggers, speaker cues and experimental USB and Bluetooth grip haptics. The plugin ships without gameplay assets, default mappings, game-module dependencies or a PlayStation SDK dependency.

[![Sony Gamepad Tester in Simple mode with the Heavy Hit preset and its left and right grip waveforms](Docs/Screenshots/sony-gamepad-tester-presets.webp)](Docs/Screenshots/sony-gamepad-tester-presets.webp)

*In [Sony Gamepad Tester](#editor-hardware-tester), choose **Play Visual** to preview a preset without a controller.*

## Host Setup

1. Install the `SonyGamepadFeatures` folder in the host's `Plugins` directory and build the Win64 Editor target. The descriptor enables `EnhancedInput`, `GameInput`, and `GameInputWindows` on Win64.
2. In **Project Settings → Engine → Input → Default Classes**, use **Enhanced Player Input** and **Enhanced Input Component** (or subclasses).
3. In **Project Settings → Game Input Plugin Settings → Platform Specific Settings → Windows**, enable **Process Gamepad** (`bProcessGamepad=True` under `[GameInputPlatformSettings_Windows GameInputPlatformSettings]`).
4. For C++ API calls, add `"SonyGamepadFeatures"` to your module dependencies and include `SonyGamepadLocalPlayerSubsystem.h`.
5. Run PIE or a standalone client with viewport focus, and run `SonyPad.Devices` in the console to verify detected pads, transport, capabilities, and pairing state.

## Localization

The tester, asset menus, input key labels, Blueprint display names and tooltips support Japanese (`ja`), Korean (`ko`), Simplified Chinese (`zh-Hans`) and Traditional Chinese (`zh-Hant`). English is the fallback. Choose **Edit → Editor Preferences → General → Region & Language → Editor Language**. The preset browser searches both the active translation and the English name, description and tips.

Keep the PO catalogs, compiled resources and target metadata together in [Content/Localization/SonyGamepadFeatures](Content/Localization/SonyGamepadFeatures/). For packaged builds, expand the advanced options under **Project Settings → Project → Packaging → Packaging**. Select **Languages to Package** and an **Internationalization Support** preset that covers them. See [verification and rebuilding](Docs/Verification.md#running-tests) for translation changes.

## Enhanced Input Keys

Keep your existing `Gamepad_*` bindings for the sticks, triggers, D-pad and buttons. Create host-owned Input Actions for the additional Sony keys below. For vector actions, set **Accumulation Behavior** to **Cumulative** and swizzle Y with `YXZ` and Z with `ZYX`. Only Sony-specific keys in the focused player's active mapping contexts emit Sony events.

| Keys | Action Value Type | Interpretation |
| --- | --- | --- |
| `SonyPad_GyroX`, `SonyPad_GyroY`, `SonyPad_GyroZ` | Axis3D | Bias-corrected angular velocity (rad/s) |
| `SonyPad_AccelX`, `SonyPad_AccelY`, `SonyPad_AccelZ` | Axis3D | Acceleration including gravity (m/s²) |
| `SonyPad_YawDelta`, `SonyPad_PitchDelta`, `SonyPad_RollDelta` | Axis2D / Axis3D | Integrated degrees this update (yaw, pitch, roll in UE pad signs) |
| `SonyPad_Touch0Down`, `SonyPad_Touch1Down` | Digital | Held for contact lifetime (handles `(0, 0)` cleanly) |
| `SonyPad_Touch0X`, `SonyPad_Touch0Y`, `SonyPad_Touch1X`, `SonyPad_Touch1Y` | Axis2D per contact | Normalized `[0, 1]` from upper left, slot-stable by contact ID |
| `SonyPad_Tap`, `SonyPad_SwipeLeft`, `SonyPad_SwipeRight`, `SonyPad_SwipeUp`, `SonyPad_SwipeDown` | Digital | Single-finger gesture pulse on lift |
| `SonyPad_TouchClick` | Digital | Physical touch pad button when not reserved by stock UE mappings |

Pad-local axes are **+X forward, +Y right, +Z up** (positive pitch raises the front; positive roll banks clockwise looking forward). Hold still for automatic stationary gyro bias calibration, call `Recenter` to restart calibration and orientation, or call `ResetOrientation` to zero orientation while preserving learned gyro bias. Single-finger tap and swipe thresholds scale by the touchpad's physical aspect ratio (`TouchPadResolution`).

## Local Player Subsystem API

Access via `USonyGamepadLocalPlayerSubsystem` on the target `ULocalPlayer`:

- **Discovery and pairing** — `GetDevices()` returns current handles. Direct HID pads bind to the primary platform user and follow subsequent Unreal device remapping. GameInput pads with unique UE hardware labels pair automatically. For ambiguous assignments call `BeginPairing()` and press **Square → Triangle → Circle** within 10 seconds, with less than 3 seconds between presses. `CancelPairing()` aborts the challenge. Use `SelectDevice()` to choose which of a player's pads receives Sony effects and HID force feedback. Refresh handles after disconnects, user changes or GameInput takeover.
- **Motion & Status**:
  - `Recenter(Handle)` clears learned gyro bias and resets accumulated orientation.
  - `GetOrientation(Handle, Orientation)` returns the fused 3D pad-space `FQuat`; `ResetOrientation(Handle)` resets orientation to identity without clearing learned gyro bias.
  - `SetMotionFilters(Handle, bEnableTiltCorrection, bEnableGyroDeadband)` toggles gravity-assisted pitch/roll tilt correction (default off) and angular-velocity deadband (default on). Settings survive input gaps and reset for each new handle.
  - `GetDeviceStatus(Handle, Status)` returns live HID telemetry for paired controllers, including unselected pads. It reports DualSense L2/R2 trigger firmware state, 3.5 mm headset jack state, mic mute, and battery state and percentage. After 150 ms without a valid report it returns `Unsupported` and clears the status.
- **Effects** (owner-scoped with priority preemption and `(0, 60]` s leases; stopped via `StopEffects()`, timeout, owner GC, focus loss, deselection, or disconnect):
  - `SetLightBar(Handle, Owner, Color, Duration, Priority)` — prefers GameInput (restores system default on release); HID fallback resets to black.
  - `SetTriggerEffect(Handle, Owner, Trigger, Effect, Duration, Priority)` and `SetTriggerEffects(Handle, Owner, LeftEffect, RightEffect, Duration, Priority)` — `Off`, `Feedback`, `Weapon`, and `Vibration` per trigger or atomically in a single report on DualSense / DualSense Edge over USB or Bluetooth.
  - `PlayHapticWaveform(Handle, Owner, Samples, Priority)` accepts up to 5 s of interleaved 48 kHz left/right float samples. Launch with `-SonyPadEnableHaptics` and check `bWaveformHaptics` on the selected DualSense or DualSense Edge. Playback is experimental and returns `Pending` when queued.
  - `PlaySpeakerCue(Handle, Owner, MonoSamples)` accepts up to 5 s of finite mono float PCM at 48 kHz. Check `bSpeaker` first. A `Pending` result means the worker accepted the cue. Use `StopEffects(Handle, Owner)` to cancel that owner's effects.

Bluetooth grip playback needs live, writable HID with output report `0x32`. The plugin converts the samples to signed 8-bit stereo PCM at 3 kHz. USB grips use a mapped 48 kHz endpoint and require UE's stock GameInput haptic endpoint to be disabled. Avoid sending stock GameInput rumble during waveforms because the two modes share the actuators.

Speaker playback supports Bluetooth on all four models and USB on DS4 rev 2, DualSense and Edge. It requires writable HID, fresh controller status and an empty headphone jack. USB also requires a matching active Windows audio endpoint. The speaker works independently of `-SonyPadEnableHaptics`. For simultaneous playback, submit both calls on the same handle. Use different owners to cancel them separately.

## Editor Hardware Tester

Open **Tools → Sony Gamepad Tester** under **Input Devices** while Play and Simulate are stopped. The tester reads controllers directly without host mappings or `bProcessGamepad`.

Start in **Simple** to try a preset. Switch to **Advanced** to inspect inputs, edit trigger resistance, layer grip effects in [Live Mixer](Docs/Verification.md#live-mixer) or synchronize triggers and audio in [Feedback](Docs/Verification.md#feedback). Select a screenshot to open it at full size.

| Inputs & Sensors | Triggers & Effects |
| :---: | :---: |
| [![Controller schematic, motion sensors and touch pad](Docs/Screenshots/sony-gamepad-tester-inputs.webp)](Docs/Screenshots/sony-gamepad-tester-inputs.webp) | [![Separate L2 and R2 presets with the Rifle resistance curve](Docs/Screenshots/sony-gamepad-tester-triggers.webp)](Docs/Screenshots/sony-gamepad-tester-triggers.webp) |
| **Live Mixer** | **Feedback** |
| [![Speaker track above Wind bed, Rain on glass and Door impact layers](Docs/Screenshots/sony-gamepad-tester-mixer.webp)](Docs/Screenshots/sony-gamepad-tester-mixer.webp) | [![Impact and Pulse trigger cues aligned with the grip and speaker tracks](Docs/Screenshots/sony-gamepad-tester-feedback.webp)](Docs/Screenshots/sony-gamepad-tester-feedback.webp) |

- **Inputs & Sensors**: Live controller schematic, rolling 3-axis gyroscope curve + acceleration bars, fused 3D orientation readout (`Reset Ori`, `Recenter`, `Tilt Correction`, `Gyro Deadband`), and touch surface with trails and gesture/click counters.
- **Triggers & Effects** includes adaptive trigger presets and feedback, RGB light bar controls, rumble and optional grip pulses. Under **Controller Speaker**, click **Speaker + Grips** to play a one-second sweep alongside looping left/right pulses. **Stop Speaker** and **Stop Grips** work independently. **Test Speaker** plays only the sweep.
- **Hardware Info**: Transport, GameInput/HID capability summary, touchpad resolution, battery, 3.5 mm audio jack/mic mute, trigger firmware state, raw report diagnostics, and **Copy Diagnostics**.

The **Direct HID** label means the tester reads controls from the physical gamepad. The same route supports gameplay and, with write access, both rumble motors. The tester never registers an extra gameplay device. Effects stop on pad switch, focus loss, tab close or hide, disconnect and Play start. The editor module is excluded from packaged games.

## Documentation

- [Docs/Architecture.md](Docs/Architecture.md) — module boundaries, runtime flow, input/effect invariants, and UE upgrade watchpoints.
- [Docs/WindowsBackend.md](Docs/WindowsBackend.md) — GameInput v3/v4 bridge, PnP transport detection, HID wire formats, USB and Bluetooth speaker and grip playback.
- [Docs/Verification.md](Docs/Verification.md) — `SonyPad.Devices` diagnostics, Editor Tester internals, automation test suite, v3-only builds, and hardware/packaging checklists.

## Licensing & Notices

- Plugin source is licensed under [LICENSE](LICENSE) (MIT).
- Bundled MIT Microsoft headers (`Microsoft.GameInput 4.1.327` `GameInput.h` and `DualSenseHelper.h`) and trademark notices are documented in [ThirdPartyLicenses.txt](ThirdPartyLicenses.txt). Both files are included by [Config/FilterPlugin.ini](Config/FilterPlugin.ini) when packaging with `BuildPlugin`.
- No GameInput DLL/LIB or Sony SDK is bundled; target Windows machines require a compatible Microsoft GameInput redistributable. This independent plugin is unaffiliated with Sony Interactive Entertainment.
