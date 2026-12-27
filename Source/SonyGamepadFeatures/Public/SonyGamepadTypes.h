#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Misc/Guid.h"
#include "UObject/ObjectMacros.h"

#include "SonyGamepadTypes.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

UENUM(BlueprintType)
enum class ESonyPadResult : uint8
{
	Success,
	Pending,
	Unsupported,
	Unpaired,
	StaleHandle,
	Busy,
	InvalidArgument,
	DeviceError
};

UENUM(BlueprintType)
enum class ESonyPadModel : uint8
{
	DualShock4 UMETA(DisplayName="DUALSHOCK®4 wireless controller"),
	DualSense UMETA(DisplayName="DualSense™ wireless controller"),
	DualSenseEdge UMETA(DisplayName="DualSense Edge® wireless controller")
};

/** One-shot grip effects. Use Pan to place a hit or footstep on either side. */
UENUM(BlueprintType)
enum class ESonyPadGripPreset : uint8
{
	/** Short, light 200 Hz tap. */
	LightHit,
	/** The same tap with a low 30 Hz tail. */
	HeavyHit,
	/** A 60 Hz impact with a noisy, fading rumble. */
	Explosion,
	/** A sharp tap with a higher ringing tail. */
	MetalTap,
	/** One footfall. Alternate negative and positive Pan at the foot contacts. */
	Footstep,
	/** Scattered droplets with varying pitch, level, timing and position. */
	Rain,
	/** A soft swell of low-frequency noise. */
	Wind,
	/** A short, rougher burst of filtered noise. */
	SurfaceFriction
};

UENUM(BlueprintType)
enum class ESonyPadTrigger : uint8
{
	Left,
	Right
};

/** Target for selected-controller trigger playback. Both uses one paired submission. */
UENUM(BlueprintType)
enum class ESonyPadTriggerTarget : uint8
{
	Left UMETA(DisplayName="L2"),
	Right UMETA(DisplayName="R2"),
	Both
};

/** Static trigger responses. Change presets on gameplay events to move between stages. */
UENUM(BlueprintType)
enum class ESonyPadTriggerPreset : uint8
{
	/** Gentle resistance from zone 2. */
	Soft,
	/** Firm break between zones 2 and 6. */
	Rifle,
	/** Fast vibration partway into the pull. */
	Pulse,
	/** Strong resistance late in the pull. */
	Bow,
	/** Moderate break at zone 5. */
	Handgun,
	/** Heavy break at zone 5. */
	Shotgun,
	/** Repeated recoil while held. */
	MachineGun,
	/** Resistance near the start of the draw. */
	BowDraw,
	/** A fine tremor at full draw. */
	BowTension,
	/** A sustained buzz for a powered tool. */
	Chainsaw,
	/** Light resistance throughout the travel. */
	Accelerator,
	/** A firm pedal starting near the top. */
	Brake
};

UENUM(BlueprintType)
enum class ESonyPadTriggerMode : uint8
{
	Off,
	Feedback,
	Weapon,
	Vibration
};

UENUM(BlueprintType)
enum class ESonyPadTriggerEffectState : uint8
{
	Unknown,
	Off,
	FeedbackStandby,
	FeedbackActive,
	WeaponStandby,
	WeaponPulling,
	WeaponFired,
	VibrationStandby,
	VibrationActive
};

UENUM(BlueprintType)
enum class ESonyPadHeadsetType : uint8
{
	Unknown,
	None,
	Headphone,
	Headset
};

UENUM(BlueprintType)
enum class ESonyPadBatteryState : uint8
{
	Unknown,
	Discharging,
	Charging,
	Full,
	Error
};

/** Valid only for the current device connection and user assignment. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadHandle
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	int32 DeviceId = -1;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	int64 Generation = 0;

	[[nodiscard]] bool operator==(const FSonyPadHandle&) const = default;
};

/** Identifies one mixed grip effect. A stopped or stolen layer cannot control its replacement. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadGripLayerHandle
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid Id;

	[[nodiscard]] bool operator==(const FSonyPadGripLayerHandle&) const = default;
};

/** Optional forward WAV loop in the converted 48 kHz clip. Both fields are zero when absent. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadWaveLoop
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="WAV")
	int32 StartFrame = 0;

	/** First frame outside the loop. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="WAV")
	int32 EndFrame = 0;

	[[nodiscard]] bool operator==(const FSonyPadWaveLoop&) const = default;
	[[nodiscard]] bool IsSet() const { return StartFrame >= 0 && StartFrame < EndFrame; }
	[[nodiscard]] bool IsValidFor(int32 Frames) const
	{
		return (!StartFrame && !EndFrame) || (IsSet() && EndFrame <= Frames);
	}
};

/** Timing of one grip layer or the shared speaker cue, relative to this mix's start. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadMixTiming
{
	GENERATED_BODY()

	/** Silence before the first sample. Applied once, even for loops. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Timing", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float StartDelaySeconds = 0.f;

	/** Maximum playing time after the delay. Zero plays the whole clip or loops until stopped. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Timing", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float DurationSeconds = 0.f;

	/** Fade from silence at the start of playback, once per launch. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Timing", meta=(ClampMin="0", ClampMax="5", Units="s"))
	float FadeInSeconds = 0.f;

	/** Fade to silence at the end of the clip or timed loop. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Timing", meta=(ClampMin="0", ClampMax="5", Units="s"))
	float FadeOutSeconds = 0.f;

	[[nodiscard]] bool operator==(const FSonyPadMixTiming&) const = default;
	[[nodiscard]] bool IsValid() const;
};

/** One play of a Sony Haptic Mix. Layer indices match the asset, including inactive rows. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadHapticMixHandle
{
	GENERATED_BODY()

	/** Use with individual grip layer nodes. Muted, solo-excluded or zero-strength rows have empty handles. */
	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	TArray<FSonyPadGripLayerHandle> Layers;

	// Only the matching playback may stop or change the current speaker voice.
	UPROPERTY()
	FGuid SpeakerId;

	[[nodiscard]] bool operator==(const FSonyPadHapticMixHandle&) const = default;
};

/** One coordinated feedback launch. Keep the whole handle to stop the trigger and audio together. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadFeedbackHandle
{
	GENERATED_BODY()

	/** Use with the existing haptic mix controls to adjust just the audio. */
	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	FSonyPadHapticMixHandle Audio;

	UPROPERTY()
	FGuid Id;

	[[nodiscard]] bool operator==(const FSonyPadFeedbackHandle&) const = default;
};

USTRUCT(BlueprintType)
struct UE_API FSonyPadCapabilities
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	FSonyPadHandle Handle;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	ESonyPadModel Model = ESonyPadModel::DualShock4;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	int32 GameInputVersion = 0;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bSelected = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bGyroscope = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bAccelerometer = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	int32 TouchContacts = 0;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	FIntPoint TouchPadResolution = FIntPoint::ZeroValue;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad", meta=(DisplayName="Touch pad button"))
	bool bTouchClick = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bLightBar = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bAdaptiveTriggers = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bTriggerState = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bDeviceStatus = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bWaveformHaptics = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bSpeaker = false;

	/** Both tracks can share a single controller playback clock. */
	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bSynchronizedAudio = false;
};

USTRUCT(BlueprintType)
struct UE_API FSonyPadDeviceStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	ESonyPadTriggerEffectState LeftTriggerState = ESonyPadTriggerEffectState::Unknown;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	ESonyPadTriggerEffectState RightTriggerState = ESonyPadTriggerEffectState::Unknown;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	ESonyPadHeadsetType HeadsetState = ESonyPadHeadsetType::Unknown;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	ESonyPadBatteryState BatteryState = ESonyPadBatteryState::Unknown;

	/** Approximate battery charge percentage (0-100), or -1 when unavailable. */
	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	int32 BatteryPercent = -1;

	UPROPERTY(BlueprintReadOnly, Category="Sony Gamepad")
	bool bMicMuted = false;

	[[nodiscard]] bool operator==(const FSonyPadDeviceStatus&) const = default;
};

USTRUCT(BlueprintType)
struct UE_API FSonyPadTriggerEffect
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Sony Gamepad")
	ESonyPadTriggerMode Mode = ESonyPadTriggerMode::Off;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Sony Gamepad", meta=(ClampMin=0, ClampMax=9))
	int32 Position = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Sony Gamepad", meta=(ClampMin=3, ClampMax=8))
	int32 EndPosition = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Sony Gamepad", meta=(ClampMin=0, ClampMax=8))
	int32 Strength = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Sony Gamepad", meta=(ClampMin=0, ClampMax=255))
	int32 Frequency = 8;

	[[nodiscard]] bool operator==(const FSonyPadTriggerEffect&) const = default;
};

#undef UE_API
