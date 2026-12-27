#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "SonyGamepadTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace SonyPad
{
class FGripMixer;
class FMixSpeaker;

struct FContact
{
	uint64 Id = 0;
	FVector2D Position{};
};

enum class ESample : uint8 { Motion, Touch, Click, PairingPress, Discontinuity };

// All providers publish samples in pad space (+X forward, +Y right, +Z up).
struct FSample
{
	uint64 TimeUs = 0;
	ESample Type = ESample::Motion;
	bool bGyro = false;
	bool bAccel = false;
	FVector Rate{};
	FVector Acceleration{};
	FContact Contacts[2]{};
	int32 Count = 0; // Touch count, click state or pairing button.
};

enum class ESlot : uint8
{
	Light, Left, Right, Haptics, Speaker,
#if WITH_EDITOR
	TestRumble,
#endif
	Count
};

// Bits 0..13 use the GameInput gamepad layout shared by the tester and HID reader.
struct FStandardControls
{
	bool bReady = false;
	FVector2D LeftStick{};
	FVector2D RightStick{};
	float L2 = 0;
	float R2 = 0;
	uint32 Buttons = 0;
};

struct FOutput
{
	ESlot Slot = ESlot::Light;
	FColor Color = FColor::Black;
	FSonyPadTriggerEffect Trigger;
	TConstArrayView<float> Samples;
	// For a live grip mix the worker pulls stereo frames instead of copying a finite clip.
	TSharedPtr<FGripMixer> GripMix;
#if WITH_EDITOR
	float RumbleLow = .28f;
	float RumbleHigh = .20f;
	float HapticAmplitude = .18f;
	float HapticFrequencyHz = 120.f;
	float SpeakerAmplitude = .15f;
	bool bLoopHaptics = false;
#endif
};

struct IController
{
	virtual ~IController() = default;

	FName HardwareLabel;
	bool bSpecificLabel = false;
	// Only unclaimed physical HID gamepads own an Unreal device and ordinary events.
	bool bHidGamepad = false;
	bool bHidReady = false;
	bool bHidRumble = false;
	FSonyPadCapabilities Caps;
#if WITH_EDITOR
	int32 InspectorId = 0;
	FString TransportName;
	bool bTestRumble = false;
	bool bPhysicalClick = false;
	bool bInspecting = false;
	[[nodiscard]] virtual FStandardControls PreviewControls() const { return {}; }
	[[nodiscard]] virtual bool HapticTestFailed() const { return false; }
	[[nodiscard]] virtual bool SpeakerTestFailed() const { return false; }
#endif
	// Refresh live capabilities without draining input on unselected controllers.
	virtual void UpdateCapabilities() {}
	virtual void Read(TArray<FSample>& Samples, bool bPairing, TArray<FStandardControls>* Controls = nullptr) = 0;
	[[nodiscard]] virtual bool SetHidRumble(float Low, float High) { return false; }
	virtual void Flush() = 0;
	[[nodiscard]] virtual bool Set(const FOutput& Output) = 0;
	// Submit both tracks together or reject them. Two independent Set calls cannot guarantee a shared start.
	[[nodiscard]] virtual bool SetSynchronized(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) { return false; }
	[[nodiscard]] virtual bool SetSynchronizedMix(const TSharedRef<FMixSpeaker>& Speaker,
		const TSharedRef<FGripMixer>& Grips) { return false; }
	[[nodiscard]] virtual bool SetTriggers(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right)
	{
		FOutput LeftOut;
		LeftOut.Slot = ESlot::Left;
		LeftOut.Trigger = Left;
		FOutput RightOut;
		RightOut.Slot = ESlot::Right;
		RightOut.Trigger = Right;
		return Set(LeftOut) && Set(RightOut);
	}
	virtual void Stop(ESlot Slot) = 0;
	[[nodiscard]] virtual bool SpeakerFinished() const { return false; }
	[[nodiscard]] virtual bool HapticsFinished() const { return false; }
	[[nodiscard]] virtual FSonyPadDeviceStatus DeviceStatus() const { return {}; }
	[[nodiscard]] virtual FString Describe() const = 0;
};

struct IBackend
{
	virtual ~IBackend() = default;
	virtual void Update() = 0;
	[[nodiscard]] virtual FName GetDeviceClass() const = 0;
	[[nodiscard]] virtual FString Describe() const = 0;
	TArray<TSharedPtr<IController>> Controllers;
	bool bGameplayEnabled = true;
#if WITH_EDITOR
	bool bInspecting = false;
	bool bHasPlayers = false;
#endif
};

// The backend is owned by the platform module and detached before it unloads.
SONYGAMEPADFEATURES_API void SetBackend(IBackend* Backend);
}
