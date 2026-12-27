#pragma once

#if WITH_EDITOR
#include "Math/Quat.h"
#include "SonyPadBackend.h"
#include "SonyPadFeedbackTimeline.h"
#include "Templates/SharedPointer.h"

class USonyPadHapticMix;
struct FSonyPadFeedbackSettings;

namespace SonyPad
{
// Plugin-internal editor data. No gameplay polling surface or platform handles.
struct FDebugDevice
{
	int32 Id = 0;
	ESonyPadModel Model{};
	FString Transport;
};

struct FDebugView
{
	TArray<FDebugDevice> Devices;
	int32 Selected = 0;
	FString Service;
	FString Hardware;
	FString Result;
	bool bGameplayEnabled = false;
	FSonyPadCapabilities Caps;
	FSonyPadDeviceStatus Status;
	FStandardControls Controls;
	bool bPhysicalClick = false;
	bool bRumble = false;
	bool bGripEffectActive = false;
	TSharedPtr<FGripMixer> MixerPreview;
	TSharedPtr<FMixSpeaker> MixerSpeaker;
	bool bSpeakerEffectActive = false;
	TArray<ESlot> FeedbackSlots;
	bool bFeedbackActive = false;
	bool bFeedbackPaused = false;
	FMixLoopRegion FeedbackRegion;
	float FeedbackSeconds = 0.f;
	bool bGyroLive = false;
	bool bAccelLive = false;
	bool bTiltCorrection = false;
	bool bGyroDeadband = true;
	FVector Gyro{};
	FVector Accel{};
	FVector2D Degrees{};
	float RollDegrees = 0.f;
	FQuat Orientation = FQuat::Identity;
	FVector2D Position[2]{};
	bool bDown[2]{};
	bool bClick = false;
	int32 Clicks = 0;
	int32 Gestures[5]{}; // Tap, left, right, up, down.
	int32 LastGesture = INDEX_NONE;
	double GestureTime = 0;
	double ActiveUntil[static_cast<int32>(ESlot::Count)]{};
	bool bSlotContinuous[static_cast<int32>(ESlot::Count)]{};
	FColor ActiveLightColor = FColor::Black;
	float TriggerDuration[2]{3.f, 3.f};
	ESonyPadTriggerMode ActiveTriggerMode[2]{ESonyPadTriggerMode::Off, ESonyPadTriggerMode::Off};
};

struct IDiagnostics
{
	FDebugView View;
	virtual ~IDiagnostics() = default;
	virtual void Poll() = 0;
	virtual void Suspend() = 0;
	virtual void Select(int32 Id) = 0;
	virtual void Recenter() = 0;
	virtual void ResetOrientation() = 0;
	virtual void SetMotionFilters(bool bTiltCorrection, bool bGyroDeadband) = 0;
	virtual void ClearHistory() = 0;
	virtual void Stop() = 0;
	virtual void StopSlot(ESlot Slot) = 0;
	[[nodiscard]] virtual ESonyPadResult Test(ESlot Slot, FColor Color, FSonyPadTriggerEffect Trigger) = 0;
	[[nodiscard]] virtual ESonyPadResult TestTriggers(FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
		float Duration = 3.f, ESonyPadTriggerTarget Target = ESonyPadTriggerTarget::Both) = 0;
	[[nodiscard]] virtual ESonyPadResult PreviewFeedback(const FSonyPadFeedbackSettings& Settings,
		float StartSeconds = 0.f, FMixLoopRegion Region = {}) = 0;
	[[nodiscard]] virtual ESonyPadResult PreviewFeedbackCue(const FSonyPadFeedbackSettings& Settings, int32 Index) = 0;
	[[nodiscard]] virtual ESonyPadResult UpdateFeedbackTriggers(const FFeedbackTimeline& Timeline) = 0;
	[[nodiscard]] virtual ESonyPadResult ControlFeedback(EFeedbackControl Control, float Seconds = 0.f) = 0;
	virtual void StopFeedback() = 0;
	[[nodiscard]] virtual ESonyPadResult TestRumble(float Low, float High) = 0;
	[[nodiscard]] virtual ESonyPadResult TestHaptics(float Amplitude, float FrequencyHz) = 0;
	[[nodiscard]] virtual ESonyPadResult PreviewGrips(TConstArrayView<float> Samples, bool bLoop) = 0;
	[[nodiscard]] virtual ESonyPadResult PreviewLoop(TConstArrayView<float> Stereo, FSonyPadWaveLoop GripLoop,
		TConstArrayView<float> Mono = {}, FSonyPadWaveLoop SpeakerLoop = {}) = 0;
	[[nodiscard]] virtual ESonyPadResult PreviewMix(const TSharedRef<FGripMixer>& Mixer,
		TSharedPtr<FMixSpeaker> Speaker = {}) = 0;
	[[nodiscard]] SONYGAMEPADFEATURES_API ESonyPadResult PreviewSavedMix(const USonyPadHapticMix& Asset);
	[[nodiscard]] virtual ESonyPadResult PreviewCue(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) = 0;
	[[nodiscard]] virtual ESonyPadResult TestSpeaker(float Amplitude) = 0;
};

[[nodiscard]] SONYGAMEPADFEATURES_API IDiagnostics& Diagnostics();
/** Render up to two seconds from the chosen position through private mixers, without sending any device output. */
[[nodiscard]] SONYGAMEPADFEATURES_API ESonyPadResult RenderFeedbackPreview(const FSonyPadFeedbackSettings& Settings,
	TArray<float>& Stereo, TArray<float>& Mono, float StartSeconds = 0.f, FMixLoopRegion Region = {});
}
#endif
