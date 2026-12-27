#pragma once

#include "SonyPadBackend.h"
#include "Math/IntPoint.h"
#include "Math/Quat.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FGenericApplicationMessageHandler;
class UEnhancedPlayerInput;
class USonyPadHapticMix;

namespace SonyPad
{
enum class EAxis : uint8
{
	GyroX, GyroY, GyroZ, AccelX, AccelY, AccelZ, YawDelta, PitchDelta, RollDelta, Touch0X, Touch0Y, Touch1X, Touch1Y, Count
};

enum class EButton : uint8 { Contact0, Contact1, Click, Tap, Left, Right, Up, Down, Count };

void RegisterKeys();

struct FValues
{
	float Axes[static_cast<int32>(EAxis::Count)]{};
	bool Buttons[static_cast<int32>(EButton::Count)]{};

	[[nodiscard]] FValues MappedTo(const UEnhancedPlayerInput& Player) const;
	void SendButtons(FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device,
		const FValues& Previous) const;
	void Send(FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device,
		const FValues& Previous) const;
};

class FState
{
public:
	void BeginFrame();
	void Consume(const FSample& Sample);
	void EndFrame(double Now);
	void Dispatch(TConstArrayView<FSample> Samples, double Now, const UEnhancedPlayerInput& Player,
		FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device, FValues& Sent);
	void Recenter();
	void ResetOrientation();
	void SetMotionFilters(bool bInTiltCorrection, bool bInGyroDeadband);
	void SetTouchResolution(FIntPoint Resolution);
	void Reset();

	FValues Values;
	FQuat Orientation = FQuat::Identity;
	bool bGyroReady = false;
	bool bAccelReady = false;
	bool bTiltCorrection = false;
	bool bGyroDeadband = true;

private:
	struct FTrack
	{
		bool bDown = false;
		bool bSingle = false;
		uint64 Id = 0;
		uint64 Start = 0;
		FVector2D Origin{};
		FVector2D Last{};
		double Travel = 0;
	};

	void Motion(const FSample& Sample);
	void Gyro(const FSample& Sample);
	void Accel(const FSample& Sample);
	void Touch(const FSample& Sample);
	void Lift(int32 Index, uint64 TimeUs);
	void ClearMotion();

	FTrack Tracks[2]{};
	FVector Bias{};
	FVector StillSum{};
	FVector LastRate{};
	double TouchAspectY = 1.0;
	uint64 PreviousGyroUs = 0;
	uint64 PreviousAccelUs = 0;
	double LastMotionSeconds = 0;
	int32 StillCount = 0;
	bool bReceivedMotion = false;
};

struct FLease
{
	TWeakObjectPtr<UObject> Owner;
	double Expires = 0;
	int32 Priority = 0;
	FColor Color = FColor::Black;
	FSonyPadTriggerEffect Trigger;
	// A fresh ID even if a matching trigger refresh coalesced the physical write.
	FGuid FeedbackId;

	[[nodiscard]] bool Active() const { return Expires > 0; }
	[[nodiscard]] bool Expired(double Now) const { return Active() && (!Owner.IsValid() || Now >= Expires); }
};

struct FGripLayerParams;
struct FFeedbackRequest;
struct FFeedbackSession;
struct FFeedbackTimeline;
enum class EFeedbackControl : uint8;

class FEffects
{
public:
	[[nodiscard]] ESonyPadResult Apply(IController& Pad, FOutput Output, UObject* Owner, float Seconds, int32 Priority, double Now);
	[[nodiscard]] ESonyPadResult PlayGrips(IController& Pad, TConstArrayView<float> Samples,
		UObject* Owner, int32 Priority, double Now);
	[[nodiscard]] ESonyPadResult PlayLayer(IController& Pad, UObject* Owner, TArray<float>&& Stereo,
		const FGripLayerParams& Params, FSonyPadGripLayerHandle& Layer, double Now);
	[[nodiscard]] ESonyPadResult StopLayer(IController& Pad, UObject* Owner, FSonyPadGripLayerHandle Layer, float FadeSeconds);
	[[nodiscard]] ESonyPadResult PlayMix(IController& Pad, UObject* Owner, const USonyPadHapticMix& Mix,
		FSonyPadHapticMixHandle& Playback, float StrengthScale, float PanOffset, float FadeInSeconds, double Now,
		TSharedPtr<FMixSpeaker> Speaker = {}, int32 Priority = 0);
	[[nodiscard]] ESonyPadResult StartPairedMix(IController& Pad, UObject* Owner, const TSharedRef<FGripMixer>& Grips,
		const TSharedRef<FMixSpeaker>& Speaker, int32 Priority, double Now);
	[[nodiscard]] FMixSpeaker* GetMixSpeaker(UObject* Owner, FGuid Id) const;
	[[nodiscard]] ESonyPadResult StopMix(IController& Pad, UObject* Owner, const FSonyPadHapticMixHandle& Playback, float FadeSeconds);
	[[nodiscard]] ESonyPadResult StopLayers(IController& Pad, UObject* Owner,
		TConstArrayView<FSonyPadGripLayerHandle> Layers, float FadeSeconds);
	[[nodiscard]] FGripMixer* GetGripMix() const { return GripMix.Get(); }
	[[nodiscard]] ESonyPadResult PlaySynchronized(IController& Pad, TConstArrayView<float> Mono,
		TConstArrayView<float> Stereo, UObject* Owner, int32 Priority, double Now);
	[[nodiscard]] ESonyPadResult ApplyTriggers(IController& Pad, FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
		UObject* Owner, float Seconds, int32 Priority, double Now, ESonyPadTriggerTarget Target = ESonyPadTriggerTarget::Both);
	[[nodiscard]] ESonyPadResult StopTriggers(IController& Pad, UObject* Owner, ESonyPadTriggerTarget Target);
	[[nodiscard]] ESonyPadResult CheckFeedback(const IController& Pad, UObject* Owner, const FFeedbackRequest& Request,
		int32 Priority, double Now) const;
	[[nodiscard]] ESonyPadResult PlayFeedback(IController& Pad, UObject* Owner, const FFeedbackRequest& Request,
		FSonyPadFeedbackHandle& Playback, int32 Priority, double Now);
	[[nodiscard]] ESonyPadResult StopFeedback(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
		float FadeSeconds);
	[[nodiscard]] bool IsFeedbackPlaying(UObject* Owner, const FSonyPadFeedbackHandle& Playback, double Now) const;
	[[nodiscard]] ESonyPadResult ControlFeedback(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
		EFeedbackControl Control, double Now, float PositionSeconds = 0.f);
	[[nodiscard]] ESonyPadResult FeedbackPosition(UObject* Owner, const FSonyPadFeedbackHandle& Playback, double Now,
		float& PositionSeconds, bool& bPaused) const;
#if WITH_EDITOR
	[[nodiscard]] ESonyPadResult UpdatePreviewTriggers(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
		const FFeedbackTimeline& Next, double Now);
	[[nodiscard]] const FLease& TriggerLease(bool bRight) const
	{
		return Leases[static_cast<int32>(bRight ? ESlot::Right : ESlot::Left)];
	}
#endif
	void Expire(IController& Pad, double Now);
	void Stop(IController& Pad, UObject* Owner = nullptr);
	void StopSlot(IController& Pad, ESlot Slot, UObject* Owner = nullptr);
	void ExtendSlot(ESlot Slot, double Now, float Seconds);
private:
	[[nodiscard]] ESonyPadResult CanPair(const IController& Pad, UObject* Owner, int32 Priority, double Now) const;
	[[nodiscard]] ESonyPadResult CheckTimeline(const IController& Pad, UObject* Owner, const FFeedbackTimeline& Timeline,
		int64 Frame, int32 Priority, double Now) const;
	[[nodiscard]] ESonyPadResult StartFeedback(IController& Pad, FFeedbackSession& Session, int64 Frame, double Now);
	[[nodiscard]] ESonyPadResult ReleaseFeedback(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
		float FadeSeconds, bool bSilentTail);
	[[nodiscard]] bool SessionActive(const FFeedbackSession& Session, double Now) const;
	[[nodiscard]] FFeedbackSession* FindFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback, double Now) const;
	[[nodiscard]] int64 FeedbackFrame(const FFeedbackSession& Session, double Now, bool* bOnAudioClock = nullptr) const;
	void TickFeedback(IController& Pad, double Now);
	void ForgetFeedback(UObject* Owner);
	TArray<TSharedPtr<FFeedbackSession>> Sessions;
	FLease Leases[static_cast<int32>(ESlot::Count)]{};
	TSharedPtr<FGripMixer> GripMix;
	TSharedPtr<FMixSpeaker> MixSpeaker;
};
}
