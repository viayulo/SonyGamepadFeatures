# Windows Backend, HID, Controller Speaker & Haptics

Platform-layer reference for `SonyGamepadWindowsV4` and `SonyGamepadWindows` (Win64).

## Supported Hardware Identifiers

Filtered in `FEndpoint::Inspect()` (`SonyNativeInput.inl`): requires `GameInputFamilyHid`, non-zero `DeviceId`, Sony VID `0x054C`, and one of:

| PID | `ESonyPadModel` | Notes |
| --- | --- | --- |
| `0x05C4` | `DualShock4` | Rev 1, Bluetooth speaker only |
| `0x09CC` | `DualShock4` | Rev 2, USB and Bluetooth speaker |
| `0x0CE6` | `DualSense` | Adaptive triggers and optional USB/Bluetooth grip haptics |
| `0x0DF2` | `DualSenseEdge` | Adaptive triggers and optional USB/Bluetooth grip haptics |

The DS4 USB wireless adapter (`0x0BA0`) and virtual/software devices are intentionally excluded.

`FindHidDevices` enumerates present Sony gamepad interfaces for gameplay and the active tester. Discovery runs on a worker once per second after a 350 ms startup delay. The backend keeps existing routes if Windows cannot complete an enumeration.

GameInput gets first claim on standard controls. A gamepad endpoint or a configured UE generic controller or raw input processor suppresses the direct route for the same product and interface path or device container. If neither native identifier is available, the backend skips direct pads of that model to avoid doubling input. A late native claim retires the matching HID device. Separate physical pads remain independent. A remapper exposing a separate virtual Xbox controller can have an unrelated identity, so avoid routing that virtual copy alongside the visible physical pad.

## GameInput v3 / v4 Bridge

1. `FWindowsBackend::TryStart()` fetches UE's shared `IGameInput*` asynchronously on the thread pool (`FGameInputBaseModule::GetGameInput()`), retrying every `0.25 s` up to `40` times (~10 s).
2. `TryGameInputV4()` (`SonyGamepadWindowsV4.cpp`) calls `QueryInterface` for `GameInput::v4::IGameInput`:
   - `Ready` selects `V4::FNativeInput`. It subscribes to `Gamepad | Controller | RawDeviceReport | Sensors | Touch | Lighting` and device and haptic events.
   - `NotBuilt`, `OlderRuntime` (`E_NOINTERFACE`) or `Error` falls back to `V3::FNativeInput` with `Gamepad | Controller | RawDeviceReport | Sensors` and connected and haptic-ready status bits.
3. Device callback notices queue under a critical section up to `256` entries; overflow triggers full unregister and rescan on the game thread (`PollChanges()`).
4. `FEndpoint::Read()` consumes sequential readings via `GetNextReading()` up to `256` iterations per frame. On failure or cap hit, it increments `Discontinuities`, drops the partial batch, emits `ESample::Discontinuity`, and flushes `Cursor`.
5. `FEndpoint::Inspect()` reads v4 device getters (or v3 `GameInputDeviceInfo`), caps report/button arrays at `64`, PnP path buffer at `2048` bytes, and matches the touch pad click via `GetExtraButtonIndexes` + `GameInputLabelTouchpadButton`.

## Grouping & Transport Classification

- **Collection grouping (`SameHardware` in `SonyGamepadWindows.cpp`)**: Each gamepad endpoint (`bGamepad`) anchors a `FWindowsPad`. Non-gamepad sibling collections match only when `Product` matches, non-empty `Container` values do not conflict, either `Root` or `Container` matches (non-empty), and no other gamepad anchor claims that sibling. Per-capability selection (`Motion`, `Touch`, `Light`) prefers the anchor and rejects ambiguous multi-sibling matches.
- **Transport detection (`IdentifyTransport` in `SonyPadWindowsIO.cpp`)**: Resolves the interface path via `CM_Get_Device_Interface_PropertyW(DEVPKEY_Device_InstanceId)` (falling back to treating `Path` as an instance ID), locates the devnode, records `ControllerContainer`, and walks up to `12` ancestors via `CM_Get_Parent`:
  1. **Virtual** (rejected in `Refresh()`): `GUID_BUS_TYPE_SW_DEVICE` or enumerator `ROOT` / `SWD`.
  2. **Bluetooth** (checked before USB so a USB Bluetooth radio does not misclassify as wired USB): `GUID_DEVCLASS_BLUETOOTH` or exact enumerator `BTH`, `BTHENUM`, `BTHLE`, `BTHLEDEVICE`, `BTHLEENUM`.
  3. **USB**: `GUID_BUS_TYPE_USB`, a present `GUID_DEVINTERFACE_USB_DEVICE` interface on that node, and `Info.Container == ControllerContainer` (both non-zero).
  4. **Unknown** disables native trigger effects and grip haptics.

## Capability Precedence & Click Ownership

`FWindowsPad::Configure()` / `UpdateCapabilities()` merge GameInput and HID per feature:

| Feature | Primary Path | Fallback Path |
| --- | --- | --- |
| Standard controls | UE GameInput gamepad | Direct HID for unclaimed pads. The tester can also display the HID snapshot if the native reading is unavailable. |
| Two-motor rumble | UE GameInput gamepad | Selected, writable direct HID gamepad in play. The tester prefers native rumble and can use writable HID when native motors are unavailable. |
| Gyroscope & Accelerometer | GameInput `Motion` endpoint (`bGyro`, `bAccel`) | Live full HID report, with factory calibration when available |
| Touch surface (2 contacts) | GameInput v4 `Touch` endpoint | Live full HID report |
| Touch pad click | GameInput v4 `ClickIndex` (`GameInputLabelTouchpadButton`) | Live full HID report |
| Light bar | GameInput v4 `CenterLight` (restores system default on stop) | `FHidSnapshot::bWritable`, resets to black on stop |
| Adaptive triggers (DualSense / Edge) | v4 `DualSenseHelper` (`Trigger` / atomic `TriggerPair`) when `Transport == Usb` and output report `0x02` (63 B) exists | `FHidSnapshot::bWritable`, single or atomic dual-trigger `EncodeTriggers` over USB or Bluetooth |
| Live hardware telemetry (battery, 3.5 mm jack, mic mute, DualSense trigger firmware state) | `FHidSnapshot::Status` | None (`bValid = false` / `Unsupported`) |
| Grip waveform haptics | Experimental USB WASAPI or Bluetooth HID on DualSense and Edge | None |
| Built-in speaker | USB WASAPI or Bluetooth HID audio, with writable HID and live jack status | None |

**Gameplay click suppression (`bAllowClick` in `FWindowsPad::Initialize`)**: Disabled if `UGameInputPlatformSettings::bProcessRawInput` is true, if `bProcessController && bProcessControllerButtons` maps `1u << ClickIndex`, or (when `ClickIndex < 0`) if `ControllerButtonMappingData` is non-empty. Editor preview still reads the physical click (`bPhysicalClick`).

## Windows HID Fallback & Telemetry (`SonyPadHid.cpp`, `SonyPadHidReports.cpp`)

Opened in shared mode whenever `Transport` is `Usb` or `Bluetooth` to fill missing GameInput capabilities and decode read-only device status (battery, 3.5 mm headset jack, DualSense mic mute and trigger firmware state) without duplicating GameInput motion, touch, or click streams:

- **Handle validation** in `FHidPad::Open` requires a shared overlapped handle, matching Sony VID/PID, gamepad usage `1/5` and a supported input size. Output needs write access and a supported output size. Read-only handles still provide telemetry.
- **Report sizing** follows the Windows [HID collection maxima](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/hidpi/ns-hidpi-_hidp_caps). Bluetooth input and output each accept 78 through 526 bytes in 64-byte steps, or 547 bytes. Reads and writes use the respective collection size. The report ID determines the payload and CRC boundary. Writes zero any trailing padding. Audio-only packets never update input state.
- **Reader worker (`Pump`)**:
  - Fetches calibration feature reports when `FeatureReportByteLength` is in `[35, 4096]`: DS4 USB uses `0x02`; DS4 Bluetooth requests `0x02` then `0x05`; DualSense USB/BT uses `0x05`.
  - Bluetooth basic reports (`0x01`) carry ten bytes of standard controls, sometimes padded by Windows. Both families use the DS4 control layout here. The worker requests full mode once if writable. Basic frames cannot generate motion or touch samples or supersede an established CRC-checked stream. See the [SDL DualSense report definitions](https://github.com/libsdl-org/SDL/blob/main/src/joystick/hidapi/SDL_hidapi_ps5.c).
  - Buffers at most `128` frames or `100 ms` of backlog. When a gap, overflow or `150 ms` timeout breaks a delivered stream, the reader emits a discontinuity and one neutral gamepad state before accepting new controls.
  - `FHidReportBuffer::Push` publishes each decoded status and arrival time together under the queue lock. `Snapshot()` returns empty status and withdraws HID capabilities after 150 ms without a valid frame. Status and capability queries work on unselected pads without draining input. Flushing the input queue preserves fresh telemetry.
- **Writer** uses `WriteLock` to serialize sequence allocation and submission of HID effects, audio and mode requests. Overlapped `WriteFile` uses a 30 ms timeout, `CancelIoEx` and a completion wait before freeing `OVERLAPPED`. The first DualSense light write ends the startup animation. Resets remain available after input goes stale.

### Wire Format Summary (`SonyPadHidReports.cpp`)

Byte offsets below are zero-based in the **USB layout (including report ID)**. Bluetooth input offsets shift by `+2` (DS4) or `+1` (DualSense); Bluetooth output payloads start at byte `3` (vs byte `1` on USB).

| Field | DUALSHOCK 4 (`05C4`, `09CC`) | DualSense / Edge (`0CE6`, `0DF2`) |
| --- | --- | --- |
| USB input | 64 B, ID `0x01` | 64 B, ID `0x01` |
| Stick X/Y | Left `1–2`, right `3–4` | Left `1–2`, right `3–4` |
| Buttons and hat | `5–7` | `8–10` |
| Analog L2/R2 | `8–9` | `5–6` |
| Rumble high / low | Payload `3–4`, mask `0x01` | Payload `2–3`, mask `0x03` |
| USB output | 32 B, ID `0x05` | 48 or 63 B, ID `0x02` |
| Bluetooth input | 78 B, ID `0x11`, or state-bearing `0x12–0x19` up to 547 B, shift `+2`, CRC-32 prefix `0xA1` | 78 B, ID `0x31`, shift `+1`, CRC-32 prefix `0xA1` |
| Bluetooth effects | 78 B, ID `0x11`, header `0xC0 0x00` or `0xC0 0xA0` during speaker playback | 78 B, ID `0x31`, header `(seq<<4) 0x10` |
| Bluetooth speaker | 462 B, ID `0x17`, four SBC frames | 334 B, ID `0x35`, one Opus frame |
| Bluetooth grip waveforms | Unsupported | 142 B, ID `0x32` for grips alone or 334 B, ID `0x35` with speaker |
| Clock | Offset `10`, `uint16`, `16/3 µs`/tick | Offset `28`, `uint32`, `1/3 µs`/tick |
| Gyro / Accel (int16 × 3) | Offset `13` / `19` | Offset `16` / `22` |
| Touch pad click | Offset `7`, mask `0x02` | Offset `10`, mask `0x02` |
| Touch contacts | Packet count at `33` (`<=3` USB / `<=4` BT), first contact at `35` (current record only), `1920 × 942` | First contact at `33`, `1920 × 1080` |
| Status & trigger telemetry | Offset `30` (`status[0]`: battery `0..3`, cable bit `4`, headphone bit `5`, mic bit `6`) | Offsets `42`/`43` upper nibbles (R2/L2 trigger status), `48` nibbles (R2/L2 active effect), `53` (`status[0]` battery/charging), `54` (`status[1]` HP bit `0`, mic bit `1`, mic mute bit `2`) |
| Calibration feature | USB `0x02` (37 B, alternating `±`); BT `0x05` (41 B, grouped `+`/`-`, CRC prefix `0xA3`) | `0x05` (41 B, alternating `±`; CRC prefix `0xA3` on BT) |
| Light output payload | `Payload[0] = 0x02`, RGB at `Payload[5..7]` | `Payload[1] = 0x04`, RGB at `Payload[44..46]` |
| Trigger output payload | Unsupported | `Payload[0] = 0x04` (R2 at `Payload+10`), `0x08` (L2 at `Payload+21`), or `0x0C` (atomic L2 + R2) |

- **Calibration bounds**: Rejects calibration if `Span <= 0`, `Range <= 0`, `Abs(bias) > 1024`, `Abs(center) > 1024`, `Abs(16 * degPerUnit - 1) > 0.5`, or `Abs(8192 * gPerUnit - 1) > 0.5`, falling back to nominal scales (`1/16 deg/s`, `1/8192 g`).
- **Clock wrap**: Accumulates modular deltas in `ThirdsUs` (`uint64`) so sub-microsecond thirds do not drift across 16-bit or 32-bit wraps.
- **Trigger block opcodes**: `0x05` (Off), `0x21` (Feedback: 10-zone mask + 3-bit `strength - 1` per zone), `0x25` (Weapon: `(1<<from)|(1<<to)` + `strength - 1`), `0x26` (Vibration: 10-zone mask + 3-bit `amplitude - 1`, `Block[9] = frequency`).

## Controller speaker (`SonyPadBluetoothAudio.cpp`, `SonyPadSpeaker.cpp`, `SonyPadWindowsIO.cpp`)

`bSpeaker` requires live telemetry, an empty jack and writable HID. The worker checks the route during playback and releases it on completion, cancellation or error. The plugin never uses the system default endpoint. No Sony SDK or haptics switch is required.

| Transport | Routing and encoding |
| --- | --- |
| USB | Find a single active render endpoint with the controller's container GUID and recheck it on open. Use 32-bit float WASAPI shared mode at 32, 44.1 or 48 kHz. Duplicate mono on front L/R and silence other channels. DS4 rev 2 requires stereo and feature report `0xE0` to select route 3 and restore route 0. DualSense and Edge accept stereo or four channels. |
| Bluetooth DS4 | Verify output `0x17` in the descriptor. Resample to 32 kHz and send four 109-byte SBC frames every 16 ms. The encoder uses joint stereo, 8 subbands, 16 blocks, SNR allocation and bitpool 48 per [A2DP Appendix B](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/a2dp_v1-4-1_1752513648/A2DP_v1.4.1/out/en/index-en.html). |
| Bluetooth DualSense and Edge | Verify output `0x35` in the descriptor. Convert each 512 input samples to 480 for a 48 kHz stereo Opus frame. Send one 200-byte frame at 160 kbps on speaker lane `0x93` every 10.67 ms. |

Bluetooth output uses CRC-32 prefix `0xA2` at the report's logical boundary. The [controller audio protocol reference](https://padforge.org/docs/reference/controller-audio-internals/) describes the route commands and packet cadence. UE supplies libOpus and the Speex resampler.

## Synchronized playback

`bSynchronizedAudio` requires both live routes on a DualSense or DualSense Edge, including `-SonyPadEnableHaptics` and an empty jack. Use **Play Synchronized Effect** or [Play Synchronized Mix](Architecture.md#playing-a-synchronized-haptic-mix) for a shared start. Independently submitted speaker and grip requests can overlap but have independent start times.

- **USB** uses a single WASAPI client. The speaker probe must find the same container and endpoint as the mapped grip route, with a four-channel 48 kHz float mix and distinct grip indices outside front L/R. `FUsbPairPlayer` rechecks the format on open and writes front mono and mapped stereo grips from one frame index. The shorter track is padded with silence. Stopping a lane mutes it in new buffers. Speaker routing is released before another speaker worker takes over.
- **Bluetooth** publishes both tracks under one lock. The worker starts both encoders on the same tick. The grip encoder inserts silence for the speaker's two priming packets plus the Opus lookahead reported by the encoder, rounded to a 3 kHz grip frame. Each report carries 480 decoded speaker frames per 32 stereo grip frames. Independent requests retain their existing timing.

For live mixes the worker pulls 48 kHz stereo from `FGripMixer` and mono from `FMixSpeaker`. The [mix timeline](Architecture.md#mix-timing-at-runtime) supplies silence during each delay and applies the authored fades before transport conversion. Codec priming leaves the relative offsets intact. The speaker can loop independently of the grips. The tester uses these same mixers for **Loop Both** and marked grip loops. They wrap at the embedded WAV frame boundaries before transport conversion. The worker never reads the Data Asset.

- USB pulls both streams in blocks of up to 512 frames. It compares each track's end frame against frames submitted minus WASAPI padding. This lets a short cue drain and release speaker routing while grip layers continue.
- Bluetooth keeps a separate streaming resampler for each track. After filter priming, 512 input frames produce 480 speaker frames at 45 kHz and 32 grip frames at 3 kHz per report. The grip filter receives the startup silence before consuming live samples. Subsequent loops preserve both filters and the report counter. A headset inserted during playback releases the speaker while grips continue.

These guarantees concern the submitted samples. Firmware, the speaker and the actuators can add different physical delays. Check perceived alignment on both transports.

## Experimental grip waveform haptics

Both transports require `-SonyPadEnableHaptics` and a DualSense or DualSense Edge. Pass up to 60 seconds of 48 kHz stereo floats to `PlayHapticWaveform` on either transport.

### Runtime grip layers

One `FGripMixer` serves all [layers](Architecture.md#looping-and-mixing-grip-layers) on a selected controller. The game thread generates or copies each clip once, holds weak owner references and submits the stream on the first layer. Adding, updating and removing layers on an active stream leaves its device and playheads running. The worker pulls interleaved float samples under a short lock. It never accesses game objects. The last completed layer leaves a 50 ms silent tail for filter drainage and nearby requests. Explicit group stops, focus loss and route changes can stop the stream immediately.

- USB pulls up to 512 new stereo frames at a time as WASAPI space becomes available. Grip-only playback silences all other channels. After the last pull the client drains queued frames before closing.
- Bluetooth primes one continuous Speex resampler and consumes 512 input frames per subsequent 32-frame grip packet. The same filter history spans loop boundaries, layer changes and concurrent speaker playback. Queuing a layer does not restart a speaker cue.

### Bluetooth (`SonyPadBluetoothAudio.cpp`)

`FWindowsPad::UpdateCapabilities` checks for fresh full reports, writable HID and a 142-byte output report `0x32`. Direct HID and GameInput controllers use the same path. Grips work independently of the speaker report, headphone jack and Windows audio endpoints.

Each tick takes 512 input frames. The Speex filter converts the two channels to 32 stereo frames at 3 kHz. The encoder clamps and quantizes to signed 8-bit PCM, pads the final block with zeroes and sends a silent block on release. The tester caches one converted loop and wraps at its exact sample boundary.

The worker clears compatible vibration with a neutral `0x31` report before streaming. It uses the HID connection's shared output sequence and advances the audio counter once every 10.67 ms. After the `0x91` session header, the actuator packet starts at byte 11 with `0x92` and a 64-byte payload length. When a speaker cue overlaps, a single `0x35` report carries both the actuator packet and a `0x93` speaker packet at byte 77. Speaker-only packets keep `0x93` at byte 11. Inserting a headset releases the speaker while grips continue.

Protocol references include [SAxense's original Bluetooth haptics research](https://github.com/egormanga/SAxense), [the single-block wire format](https://github.com/Lelisvaldo/godot-dualsense-native/blob/main/docs/PROTOCOL.md) and [PadForge's combined reports](https://padforge.org/docs/reference/controller-audio-internals/).

### USB (`SonyPadWindowsIO.cpp`)

`FWindowsPad::Configure` also requires a non-empty `Container` GUID and valid `FHapticRoute` with an endpoint, 2–8 channels and distinct left and right grip indices matched to `GAMEINPUT_HAPTIC_LOCATION_GRIP_LEFT` and `_RIGHT`. When `UE_GAME_INPUT_SUPPORTS_HAPTICS` is defined, `UE::GameInput::GetHapticEndpointFactory()` must return `nullptr` to avoid competing with stock UE GameInput audio.

`FHapticPlayer` runs on a dedicated worker thread (`COINIT_MULTITHREADED`) with atomic cancellation (`Stop()` blocks until the worker exits):
- Opens the exact MMDevice by `Route.Endpoint` and verifies `PKEY_Device_ContainerId == Container` (never falls back to system default audio).
- Requires a WASAPI shared-mode mix format of 32-bit IEEE float (plain or `WAVE_FORMAT_EXTENSIBLE`), `48000 Hz`, `nChannels == Route.Channels`, and `nBlockAlign == Route.Channels * 4`.
- Requests a `40 ms` buffer (`400000` 100 ns units), polls every `2 ms`, zeroes every non-grip channel, clamps left/right samples to `[-1, 1]`, and optionally loops (`bLoop`, used by the Editor Tester).
