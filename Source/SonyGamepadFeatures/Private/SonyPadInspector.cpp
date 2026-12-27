#include "SonyPadInspector.h"

#if WITH_EDITOR
#include "Internationalization/Text.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackPlayback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadGripMixer.h"
#include "SonyPadGrips.h"
#include "SonyPadHapticMix.h"
#include "SonyPadInput.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadPreparedMix.h"
#include "SonyPadTriggerEffect.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadInspector"

namespace SonyPad
{
IDiagnostics& Diagnostics()
{
	static FInspector Inspector;
	return Inspector;
}

bool FInspector::CanInspect() const
{
	return Backend && Input.IsValid() && Players.IsEmpty() && FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().IsActive();
}

void FInspector::Poll()
{
	if (!CanInspect())
	{
		Suspend();
		View.Service = LOCTEXT("WaitingForTheActiveEditorAnd", "Waiting for the active editor and GameInput. Close play sessions and check the preferred input API.").ToString();
		return;
	}
	// The input device owns discovery. The editor only drains a selected pad while
	// there are no local players, so it never consumes a game's reading cursor.
	Backend->bInspecting = true;
	Refresh(*Backend, FPlatformTime::Seconds());
}

void FInspector::Suspend()
{
	if (Backend)
	{
		Backend->bInspecting = false;
	}
	Detach();
	View.Devices.Reset();
	View.Service.Reset();
}

void FInspector::Stop()
{
	if (Current)
	{
		Effects.Stop(*Current);
	}
	View.bGripEffectActive = false;
	Feedback = {};
	FeedbackTimeline = {};
	ClearFeedbackView();
	View.MixerPreview.Reset();
	View.MixerSpeaker.Reset();
	View.bSpeakerEffectActive = false;
	for (auto& Until : View.ActiveUntil)
	{
		Until = 0;
	}
	for (bool& bContinuous : View.bSlotContinuous)
	{
		bContinuous = false;
	}
	View.ActiveLightColor = FColor::Black;
	View.ActiveTriggerMode[0] = View.ActiveTriggerMode[1] = ESonyPadTriggerMode::Off;
	View.Result = LOCTEXT("TestEffectsStopped", "Test effects stopped.").ToString();
}

void FInspector::StopSlot(ESlot Slot)
{
	if (Slot >= ESlot::Count)
	{
		return;
	}
	if (Current)
	{
		Effects.StopSlot(*Current, Slot);
	}
	View.FeedbackSlots.Remove(Slot);
	const int32 Index = static_cast<int32>(Slot);
	View.ActiveUntil[Index] = 0;
	View.bSlotContinuous[Index] = false;
	if (Slot == ESlot::Light)
	{
		View.ActiveLightColor = FColor::Black;
		View.Result = LOCTEXT("LightBarReset", "Light bar reset.").ToString();
	}
	else if (Slot == ESlot::Left || Slot == ESlot::Right)
	{
		View.ActiveTriggerMode[Slot == ESlot::Right ? 1 : 0] = ESonyPadTriggerMode::Off;
		View.Result = LOCTEXT("TriggerReset", "Trigger reset.").ToString();
	}
	else if (Slot == ESlot::Haptics)
	{
		View.bGripEffectActive = false;
		View.MixerPreview.Reset();
		View.Result = LOCTEXT("GripHapticsStopped", "Grip haptics stopped.").ToString();
	}
	else if (Slot == ESlot::TestRumble)
	{
		View.Result = LOCTEXT("RumbleStopped", "Rumble stopped.").ToString();
	}
	else if (Slot == ESlot::Speaker)
	{
		View.MixerSpeaker.Reset();
		View.bSpeakerEffectActive = false;
		View.Result = LOCTEXT("SpeakerTestStopped", "Speaker test stopped.").ToString();
	}
}

void FInspector::Detach()
{
	if (Current)
	{
		Stop();
		Current->bInspecting = false;
		Current->Flush();
		Current.Reset();
		State.Reset();
		auto Devices = MoveTemp(View.Devices);
		FString Service = MoveTemp(View.Service);
		View = {};
		View.Devices = MoveTemp(Devices);
		View.Service = MoveTemp(Service);
		View.bTiltCorrection = State.bTiltCorrection;
		View.bGyroDeadband = State.bGyroDeadband;
	}
}

void FInspector::Select(int32 Id)
{
	bManual = true;
	if (Wanted != Id)
	{
		Detach();
		Wanted = Id;
		bAutoSelect = false;
	}
}

void FInspector::Refresh(IBackend& Source, double Now)
{
	static int32 NextId = 0;
	View.Devices.Reset();
	TSharedPtr<IController> Match;
	for (const auto& Pad : Source.Controllers)
	{
		if (!Pad->InspectorId)
		{
			Pad->InspectorId = ++NextId;
		}
		View.Devices.Add({Pad->InspectorId, Pad->Caps.Model, Pad->TransportName});
		if (bAutoSelect && Source.Controllers.Num() == 1)
		{
			Wanted = Pad->InspectorId;
			bAutoSelect = false;
		}
		if (Pad->InspectorId == Wanted)
		{
			Match = Pad;
		}
	}
	if (View.Devices.Num() > 1)
	{
		bAutoSelect = false;
		if (!bManual)
		{
			// Devices can arrive on different frames during asynchronous enumeration.
			Wanted = 0;
			Match.Reset();
		}
	}
	if (Current != Match)
	{
		Detach();
		Current = Match;
		if (Current)
		{
			Current->Flush();
			Current->bInspecting = true;
			View.Selected = Current->InspectorId;
		}
	}
	View.Service = Source.Describe();
	View.bGameplayEnabled = Source.bGameplayEnabled;
	if (!Current)
	{
		return;
	}

	for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(View.bSlotContinuous); ++Slot)
	{
		if (View.bSlotContinuous[Slot])
		{
			Effects.ExtendSlot(static_cast<ESlot>(Slot), Now, 60.f);
			View.ActiveUntil[Slot] = Now + 60.;
		}
	}
	Effects.Expire(*Current, Now);
	if (Feedback.Id.IsValid()) { UpdateFeedback(Now); }
	Samples.Reset();
	Current->Read(Samples, false);
	// The first HID batch can establish both the touch resolution and live status.
	View.Caps = Current->Caps;
	View.Status = Current->DeviceStatus();
	View.bPhysicalClick = Current->bPhysicalClick;
	View.bRumble = Current->bTestRumble;
	if (!View.bRumble && View.bSlotContinuous[static_cast<int32>(ESlot::TestRumble)])
	{
		StopSlot(ESlot::TestRumble);
		View.Result = LOCTEXT("RumbleStoppedBecauseTheControllerOutput", "Rumble stopped because the controller output is unavailable.").ToString();
	}
	View.Hardware = Current->Describe();
	View.Controls = Current->PreviewControls();
	State.SetTouchResolution(View.Caps.TouchPadResolution);
	State.BeginFrame();
	for (const auto& Sample : Samples)
	{
		if (Sample.Type == ESample::Click && Sample.Count && !State.Values.Buttons[static_cast<int32>(EButton::Click)])
		{
			++View.Clicks;
		}
		State.Consume(Sample);
		if (Sample.Type == ESample::Touch)
		{
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(View.Gestures); ++Index)
			{
				auto& Pulse = State.Values.Buttons[static_cast<int32>(EButton::Tap) + Index];
				if (Pulse)
				{
					++View.Gestures[Index];
					View.LastGesture = Index;
					View.GestureTime = Now;
					Pulse = false;
				}
			}
		}
	}
	State.EndFrame(Now);
	UpdateDisplay(Now);
}

void FInspector::UpdateDisplay(double Now)
{
	const float* Axes = State.Values.Axes;
	View.bGyroLive = State.bGyroReady;
	View.bAccelLive = State.bAccelReady;
	View.bTiltCorrection = State.bTiltCorrection;
	View.bGyroDeadband = State.bGyroDeadband;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		View.Gyro[Axis] = Axes[static_cast<int32>(EAxis::GyroX) + Axis];
		View.Accel[Axis] = Axes[static_cast<int32>(EAxis::AccelX) + Axis];
	}
	View.Degrees = {Axes[static_cast<int32>(EAxis::YawDelta)], Axes[static_cast<int32>(EAxis::PitchDelta)]};
	View.RollDegrees = Axes[static_cast<int32>(EAxis::RollDelta)];
	View.Orientation = State.Orientation;
	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		const int32 X = static_cast<int32>(EAxis::Touch0X) + Slot * 2;
		View.Position[Slot] = {Axes[X], Axes[X + 1]};
		View.bDown[Slot] = State.Values.Buttons[Slot];
	}
	View.bClick = State.Values.Buttons[static_cast<int32>(EButton::Click)];
	if (View.ActiveUntil[static_cast<int32>(ESlot::Light)] > 0 && Now >= View.ActiveUntil[static_cast<int32>(ESlot::Light)])
	{
		View.ActiveUntil[static_cast<int32>(ESlot::Light)] = 0;
		View.ActiveLightColor = FColor::Black;
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 SlotIndex = static_cast<int32>(Side == 0 ? ESlot::Left : ESlot::Right);
		if (View.ActiveUntil[SlotIndex] > 0 && Now >= View.ActiveUntil[SlotIndex])
		{
			View.FeedbackSlots.Remove(static_cast<ESlot>(SlotIndex));
			View.ActiveUntil[SlotIndex] = 0;
			View.ActiveTriggerMode[Side] = ESonyPadTriggerMode::Off;
		}
	}
	double& SpeakerUntil = View.ActiveUntil[static_cast<int32>(ESlot::Speaker)];
	if (SpeakerUntil > 0 && (Current->SpeakerFinished() || !View.Caps.bSpeaker || Now >= SpeakerUntil))
	{
		StopSlot(ESlot::Speaker);
		View.Result = Current->SpeakerTestFailed() ? LOCTEXT("SpeakerTestFailedCheckTheAudio", "Speaker test failed. Check the audio route and HID connection.").ToString() :
			!View.Caps.bSpeaker ? LOCTEXT("SpeakerRouteUnavailableTestStopped", "Speaker route unavailable. Test stopped.").ToString() : LOCTEXT("SpeakerTestFinished", "Speaker test finished.").ToString();
	}
	constexpr int32 Grip = static_cast<int32>(ESlot::Haptics);
	if (View.ActiveUntil[Grip] > 0)
	{
		// A mix holds the output until the transport drains. All its one-shots can finish normally.
		const bool bLoop = View.bSlotContinuous[Grip] && !View.FeedbackSlots.Contains(ESlot::Haptics) &&
			(!View.MixerPreview || View.MixerPreview->HasLayers());
		const bool bFinished = Current->HapticsFinished();
		if (Current->HapticTestFailed() || !View.Caps.bWaveformHaptics || (bLoop && bFinished))
		{
			StopSlot(ESlot::Haptics);
			View.Result = Current->TransportName == TEXT("Bluetooth")
				? LOCTEXT("GripsStoppedCheckTheBluetoothConnection", "Grips stopped. Check the Bluetooth connection and HID write access.").ToString()
				: LOCTEXT("GripsStoppedCheckTheUSBHaptic", "Grips stopped. Check the USB haptic endpoint and channel format.").ToString();
		}
		else if (!bLoop && (bFinished || Now >= View.ActiveUntil[Grip]))
		{
			const bool bMix = View.MixerPreview.IsValid();
			StopSlot(ESlot::Haptics);
			View.Result = bMix ? LOCTEXT("MixFinished", "Mix finished.").ToString() : LOCTEXT("GripPreviewFinished", "Grip preview finished.").ToString();
		}
	}
}

void FInspector::Recenter()
{
	if (Current && View.Caps.bGyroscope)
	{
		State.Recenter();
		View.Orientation = FQuat::Identity;
		View.Result = LOCTEXT("CalibrationAndOrientationResetHoldThe", "Calibration and orientation reset. Hold the controller still.").ToString();
	}
}

void FInspector::ResetOrientation()
{
	if (Current && View.Caps.bGyroscope)
	{
		State.ResetOrientation();
		View.Orientation = FQuat::Identity;
		View.Result = LOCTEXT("OrientationResetToIdentityGyroBias", "Orientation reset to identity (gyro bias preserved).").ToString();
	}
}

void FInspector::SetMotionFilters(bool bTiltCorrection, bool bGyroDeadband)
{
	State.SetMotionFilters(bTiltCorrection, bGyroDeadband);
	View.bTiltCorrection = bTiltCorrection;
	View.bGyroDeadband = bGyroDeadband;
}

void FInspector::ClearHistory()
{
	View.Clicks = 0;
	View.LastGesture = INDEX_NONE;
	for (auto& Count : View.Gestures)
	{
		Count = 0;
	}
}

ESonyPadResult FInspector::Test(ESlot Slot, FColor Color, FSonyPadTriggerEffect Trigger)
{
	if (!CanInspect() || !Backend->bInspecting)
	{
		return ESonyPadResult::Unpaired;
	}
	FOutput Output;
	Output.Slot = Slot;
	Output.Color = Color;
	Output.Trigger = Trigger;
	return Apply(*Backend, Output, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::TestTriggers(FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
	float Duration, ESonyPadTriggerTarget Target)
{
	if (!CanInspect() || !Backend->bInspecting)
	{
		return ESonyPadResult::Unpaired;
	}
	return ApplyTriggers(*Backend, Left, Right, FPlatformTime::Seconds(), Duration, Target);
}

ESonyPadResult FInspector::PreviewFeedback(const FSonyPadFeedbackSettings& Settings, float StartSeconds,
	FMixLoopRegion Region)
{
	if (!CanInspect() || !Backend->bInspecting) { return ESonyPadResult::Unpaired; }
	return ApplyFeedback(*Backend, Settings, FPlatformTime::Seconds(), StartSeconds, Region);
}

ESonyPadResult FInspector::PreviewFeedbackCue(const FSonyPadFeedbackSettings& Settings, int32 Index)
{
	if (!CanInspect() || !Backend->bInspecting) { return ESonyPadResult::Unpaired; }
	return ApplyFeedbackCue(*Backend, Settings, Index, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::ApplyFeedbackCue(IBackend& Source, const FSonyPadFeedbackSettings& Settings, int32 Index, double Now)
{
	FFeedbackRequest Request{Settings, FFeedbackRequest::FSingleCue{Index}};
	return StartFeedback(Source, Request, Now);
}

ESonyPadResult FInspector::ApplyFeedback(IBackend& Source, const FSonyPadFeedbackSettings& Settings, double Now,
	float StartSeconds, FMixLoopRegion Region)
{
	FFeedbackRequest Request{Settings, 1.f, 1.f, 1.f, StartSeconds};
	return StartFeedback(Source, Request, Now, Region);
}

ESonyPadResult FInspector::StartFeedback(IBackend& Source, FFeedbackRequest& Request, double Now, FMixLoopRegion Region)
{
	if (!Current || !Source.Controllers.Contains(Current) || !Current->bInspecting)
	{
		Detach();
		return ESonyPadResult::StaleHandle;
	}
	if (!Request.SetPreviewRegion(Region)) { return ESonyPadResult::InvalidArgument; }
	if (Request.Silent()) { return ESonyPadResult::Success; }
	const auto Active = [&](ESlot Slot) { return View.ActiveUntil[static_cast<int32>(Slot)] > Now; };
	if (Feedback.Id.IsValid() || (Request.Audio() && (Active(ESlot::Haptics) || Active(ESlot::TestRumble))) ||
		(Request.Timeline.Speaker.End > Request.Frame && Active(ESlot::Speaker)) ||
		(Request.Timeline.TriggerEnd(0) > Request.Frame && Active(ESlot::Left)) ||
		(Request.Timeline.TriggerEnd(1) > Request.Frame && Active(ESlot::Right))) { return ESonyPadResult::Busy; }

	const auto Result = Effects.PlayFeedback(*Current, GetTransientPackage(), Request, Feedback, 0, Now);
	if (!Feedback.Id.IsValid()) { return Result; }
	FeedbackTimeline = Request.Timeline;
	UpdateFeedback(Now);
	View.Result = LOCTEXT("FeedbackPreviewStarted", "Feedback preview started.").ToString();
	return Result;
}

ESonyPadResult FInspector::UpdateFeedbackTriggers(const FFeedbackTimeline& Timeline)
{
	if (!CanInspect() || !Backend->bInspecting) { return ESonyPadResult::Unpaired; }
	return ApplyFeedbackTriggers(Timeline, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::ApplyFeedbackTriggers(const FFeedbackTimeline& Timeline, double Now)
{
	if (!Current || !Current->bInspecting || !Feedback.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	if (Timeline.InvalidCue != INDEX_NONE) { return ESonyPadResult::InvalidArgument; }
	// Reuse the launched audio routes and loop bounds. All triggers may be silent while the clock runs.
	auto Next = FeedbackTimeline;
	for (int32 Lane = 0; Lane < 2; ++Lane)
	{
		auto& Spans = Next.Side[Lane];
		Spans = Timeline.Side[Lane];
		if (Next.Repeating())
		{
			Spans.RemoveAll([Range = Next.Region](const FTriggerSpan& Span) { return !Span.Intersects(Range); });
		}
		else { Next.End = FMath::Max(Next.End, Next.TriggerEnd(Lane)); }
	}
	const auto Result = Effects.UpdatePreviewTriggers(*Current, GetTransientPackage(), Feedback, Next, Now);
	if (Result == ESonyPadResult::Success) { FeedbackTimeline = MoveTemp(Next); }
	UpdateFeedback(Now);
	return Result;
}

ESonyPadResult FInspector::ControlFeedback(EFeedbackControl Control, float Seconds)
{
	if (!CanInspect() || !Backend->bInspecting) { return ESonyPadResult::Unpaired; }
	return MoveFeedback(Control, FPlatformTime::Seconds(), Seconds);
}

ESonyPadResult FInspector::MoveFeedback(EFeedbackControl Control, double Now, float Seconds)
{
	if (!Current || !Current->bInspecting || !Feedback.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	if (Control != EFeedbackControl::Pause && View.ActiveUntil[static_cast<int32>(ESlot::TestRumble)] > Now &&
		FeedbackTimeline.Audio(0)) { return ESonyPadResult::Busy; }
	const auto Result = Effects.ControlFeedback(*Current, GetTransientPackage(), Feedback, Control, Now, Seconds);
	UpdateFeedback(Now);
	return Result;
}

void FInspector::ClearFeedbackView()
{
	for (const auto Slot : View.FeedbackSlots)
	{
		View.ActiveUntil[static_cast<int32>(Slot)] = 0.;
		View.bSlotContinuous[static_cast<int32>(Slot)] = false;
		if (Slot == ESlot::Left || Slot == ESlot::Right)
		{
			View.ActiveTriggerMode[Slot == ESlot::Right] = ESonyPadTriggerMode::Off;
		}
	}
	View.FeedbackSlots.Reset();
	View.bFeedbackActive = View.bFeedbackPaused = false;
	View.FeedbackRegion = {};
	View.FeedbackSeconds = 0.f;
}

void FInspector::UpdateFeedback(double Now)
{
	ClearFeedbackView();
	auto* Owner = GetTransientPackage();
	if (Effects.FeedbackPosition(Owner, Feedback, Now, View.FeedbackSeconds, View.bFeedbackPaused) != ESonyPadResult::Success)
	{
		Feedback = {};
		FeedbackTimeline = {};
		View.Result = LOCTEXT("FeedbackPreviewFinished", "Feedback preview finished.").ToString();
		return;
	}
	View.bFeedbackActive = true;
	View.FeedbackRegion = FeedbackTimeline.Region;
	if (View.bFeedbackPaused) { return; }
	if (FeedbackTimeline.Repeating())
	{
		const bool bLostGrip = FeedbackTimeline.GripEnd && (!Effects.GetGripMix() ||
			!Effects.GetGripMix()->AnyPlaying(Owner, Feedback.Audio.Layers) || Current->HapticTestFailed());
		const bool bLostSpeaker = FeedbackTimeline.Speaker.End &&
			(!Effects.GetMixSpeaker(Owner, Feedback.Audio.SpeakerId) || Current->SpeakerTestFailed());
		const bool bLostTrigger = (FeedbackTimeline.TriggerEnd(0) && Effects.TriggerLease(false).FeedbackId != Feedback.Id) ||
			(FeedbackTimeline.TriggerEnd(1) && Effects.TriggerLease(true).FeedbackId != Feedback.Id);
		if (bLostGrip || bLostSpeaker || bLostTrigger)
		{
			StopFeedback();
			View.Result = LOCTEXT("FeedbackLoopStoppedBecauseARequired", "Feedback loop stopped because a required output became unavailable.").ToString();
			return;
		}
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const auto& Lease = Effects.TriggerLease(Side != 0);
		if (Lease.FeedbackId != Feedback.Id) { continue; }
		const auto Slot = Side ? ESlot::Right : ESlot::Left;
		View.FeedbackSlots.Add(Slot);
		View.ActiveUntil[static_cast<int32>(Slot)] = Lease.Expires;
		View.ActiveTriggerMode[Side] = Lease.Trigger.Mode;
		if (const auto* Span = FeedbackTimeline.At(Side, FFeedbackTimeline::Frames(View.FeedbackSeconds)))
		{
			View.TriggerDuration[Side] = FFeedbackTimeline::Seconds(Span->End - Span->Start);
			View.ActiveUntil[static_cast<int32>(Slot)] = Now + FFeedbackTimeline::Seconds(Span->End) - View.FeedbackSeconds;
		}
	}
	const auto RegisterAudio = [&](ESlot Slot)
	{
		View.FeedbackSlots.Add(Slot);
		View.bSlotContinuous[static_cast<int32>(Slot)] = true;
		View.ActiveUntil[static_cast<int32>(Slot)] = Now + 60.;
	};
	const bool bSpeaker = Effects.GetMixSpeaker(Owner, Feedback.Audio.SpeakerId) != nullptr;
	if (bSpeaker || (Effects.GetGripMix() && Effects.GetGripMix()->AnyPlaying(Owner, Feedback.Audio.Layers)))
	{
		RegisterAudio(ESlot::Haptics);
	}
	if (bSpeaker) { RegisterAudio(ESlot::Speaker); }
}

void FInspector::StopFeedback()
{
	if (Current && Feedback.Id.IsValid())
	{
		(void)Effects.StopFeedback(*Current, GetTransientPackage(), Feedback, 0.f);
	}
	Feedback = {};
	FeedbackTimeline = {};
	ClearFeedbackView();
}

ESonyPadResult FInspector::TestRumble(float Low, float High)
{
	if (!CanInspect() || !Backend->bInspecting)
	{
		return ESonyPadResult::Unpaired;
	}
	const float ClampedLow = FMath::Clamp(Low, 0.f, 1.f);
	const float ClampedHigh = FMath::Clamp(High, 0.f, 1.f);
	if (ClampedLow <= 0.f && ClampedHigh <= 0.f)
	{
		StopSlot(ESlot::TestRumble);
		return ESonyPadResult::Success;
	}
	FOutput Output;
	Output.Slot = ESlot::TestRumble;
	Output.RumbleLow = ClampedLow;
	Output.RumbleHigh = ClampedHigh;
	return Apply(*Backend, Output, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::TestHaptics(float Amplitude, float FrequencyHz)
{
	if (!CanInspect() || !Backend->bInspecting)
	{
		return ESonyPadResult::Unpaired;
	}
	FOutput Output;
	Output.Slot = ESlot::Haptics;
	Output.HapticAmplitude = FMath::Clamp(Amplitude, 0.01f, 1.f);
	Output.HapticFrequencyHz = FMath::Clamp(FrequencyHz, 40.f, 300.f);
	return Apply(*Backend, Output, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::PreviewGrips(TConstArrayView<float> Stereo, bool bLoop)
{
	if (!CanInspect() || !Backend->bInspecting)
	{
		return ESonyPadResult::Unpaired;
	}
	if (Stereo.IsEmpty())
	{
		return ESonyPadResult::InvalidArgument;
	}
	FOutput Output;
	Output.Slot = ESlot::Haptics;
	Output.Samples = Stereo;
	Output.bLoopHaptics = bLoop;
	return Apply(*Backend, Output, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::PreviewLoop(TConstArrayView<float> Stereo, FSonyPadWaveLoop GripLoop,
	TConstArrayView<float> Mono, FSonyPadWaveLoop SpeakerLoop)
{
	return CanInspect() && Backend->bInspecting
		? ApplyLoop(*Backend, Stereo, GripLoop, Mono, SpeakerLoop, FPlatformTime::Seconds()) : ESonyPadResult::Unpaired;
}

ESonyPadResult FInspector::ApplyLoop(IBackend& Source, TConstArrayView<float> Stereo, FSonyPadWaveLoop GripLoop,
	TConstArrayView<float> Mono, FSonyPadWaveLoop SpeakerLoop, double Now)
{
	// Use the same playback cursors as the Live Mixer. Draft samples already include authored gain and pan.
	auto Mixer = MakeShared<FGripMixer>();
	FGripLayerParams Params;
	Params.bLoop = true;
	Params.WaveLoop = GripLoop;
	FSonyPadGripLayerHandle Handle;
	const auto Added = Mixer->Add(GetTransientPackage(), TArray<float>{Stereo}, Params, Handle);
	if (Added != ESonyPadResult::Pending) { return Added; }
	ESonyPadResult Result;
	if (Mono.IsEmpty())
	{
		FOutput Output;
		Output.Slot = ESlot::Haptics;
		Output.GripMix = Mixer;
		Result = Apply(Source, Output, Now);
	}
	else
	{
		auto Speaker = FMixSpeaker::Create(Mono, 1.f, true, 1.f, 0.f, {}, SpeakerLoop);
		if (!Speaker) { return ESonyPadResult::InvalidArgument; }
		Result = ApplyPairedMix(Source, Mixer, Speaker.ToSharedRef(), Now);
		if (Result == ESonyPadResult::Pending) { View.bSpeakerEffectActive = true; }
	}
	if (Result == ESonyPadResult::Pending) { View.bGripEffectActive = true; }
	return Result;
}

ESonyPadResult FInspector::ApplyPairedMix(IBackend& Source, const TSharedRef<FGripMixer>& Mixer,
	const TSharedRef<FMixSpeaker>& Speaker, double Now)
{
	if (!Current || !Source.Controllers.Contains(Current) || !Current->bInspecting)
	{
		Detach();
		return ESonyPadResult::StaleHandle;
	}
	constexpr int32 HapticsSlot = static_cast<int32>(ESlot::Haptics);
	constexpr int32 SpeakerSlot = static_cast<int32>(ESlot::Speaker);
	// Seeking past the final grip can leave just the speaker on the paired route.
	// StartPairedMix still requires a live speaker and both device capabilities.
	if (View.ActiveUntil[static_cast<int32>(ESlot::TestRumble)] > Now ||
		View.ActiveUntil[HapticsSlot] > Now || View.ActiveUntil[SpeakerSlot] > Now) { return ESonyPadResult::Busy; }
	const auto Result = Effects.StartPairedMix(*Current, GetTransientPackage(), Mixer, Speaker, 0, Now);
	if (Result == ESonyPadResult::Pending)
	{
		View.MixerPreview = Mixer;
		View.MixerSpeaker = Speaker;
		View.bSlotContinuous[HapticsSlot] = View.bSlotContinuous[SpeakerSlot] = true;
		View.ActiveUntil[HapticsSlot] = View.ActiveUntil[SpeakerSlot] = Now + 60.;
		View.bGripEffectActive = View.bSpeakerEffectActive = false;
		View.Result = LOCTEXT("SynchronizedMixRunning", "Synchronized mix running.").ToString();
	}
	return Result;
}

ESonyPadResult IDiagnostics::PreviewSavedMix(const USonyPadHapticMix& Asset)
{
	if (!Asset.IsMixValid()) { return ESonyPadResult::InvalidArgument; }
	// Prepare only audible layers just as gameplay does. A muted infinite loop must not keep a preview alive.
	FPreparedMix Mix;
	const auto Result = Mix.AddRows(GetTransientPackage(), Asset, {});
	if (Result != ESonyPadResult::Success) { return Result; }
	TSharedPtr<FMixSpeaker> Voice;
	if (const auto& Cue = Asset.Speaker; Cue.Enabled())
	{
		Voice = FMixSpeaker::Create(Cue.Samples, Cue.Volume, Cue.bLoop, 1.f, 0.f, Cue.Timing, Cue.WaveLoop);
		if (!Voice) { return ESonyPadResult::InvalidArgument; }
	}
	if (!Voice && !Mix.Grips->HasLayers()) { return ESonyPadResult::InvalidArgument; }
	return PreviewMix(Mix.Grips, Voice);
}

ESonyPadResult FInspector::PreviewMix(const TSharedRef<FGripMixer>& Mixer, TSharedPtr<FMixSpeaker> Speaker)
{
	if (!CanInspect() || !Backend->bInspecting) { return ESonyPadResult::Unpaired; }
	if (Speaker) { return ApplyPairedMix(*Backend, Mixer, Speaker.ToSharedRef(), FPlatformTime::Seconds()); }
	FOutput Output;
	Output.Slot = ESlot::Haptics;
	Output.GripMix = Mixer;
	return Apply(*Backend, Output, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::PreviewCue(TConstArrayView<float> Mono, TConstArrayView<float> Stereo)
{
	return CanInspect() && Backend->bInspecting ? ApplyCue(*Backend, Mono, Stereo, FPlatformTime::Seconds())
		: ESonyPadResult::Unpaired;
}

ESonyPadResult FInspector::ApplyCue(IBackend& Source, TConstArrayView<float> Mono, TConstArrayView<float> Stereo, double Now)
{
	if (!Current || !Source.Controllers.Contains(Current) || !Current->bInspecting)
	{
		Detach();
		return ESonyPadResult::StaleHandle;
	}
	if (!Grips::ValidClip(Mono, 1))
	{
		return ESonyPadResult::InvalidArgument;
	}
	const bool bPair = !Stereo.IsEmpty();
	if (View.MixerSpeaker || (bPair && (View.MixerPreview || View.ActiveUntil[static_cast<int32>(ESlot::TestRumble)] > Now)))
	{
		return ESonyPadResult::Busy;
	}
	FOutput Cue;
	Cue.Slot = ESlot::Speaker;
	Cue.Samples = Mono;
	const double Duration = Grips::PairTimeout(Mono.Num(), Stereo.Num());
	const auto Result = bPair ? Effects.PlaySynchronized(*Current, Mono, Stereo, GetTransientPackage(), 0, Now)
		: Effects.Apply(*Current, Cue, GetTransientPackage(), static_cast<float>(Duration), 0, Now);
	if (Result == ESonyPadResult::Pending)
	{
		View.bSpeakerEffectActive = true;
		View.ActiveUntil[static_cast<int32>(ESlot::Speaker)] = Now + Duration;
		if (bPair)
		{
			View.bGripEffectActive = true;
			View.bSlotContinuous[static_cast<int32>(ESlot::Haptics)] = false;
			View.ActiveUntil[static_cast<int32>(ESlot::Haptics)] = Now + Duration;
		}
		View.Result = bPair ? LOCTEXT("SynchronizedSpeakerAndGripsQueued", "Synchronized speaker and grips queued.").ToString() : LOCTEXT("SpeakerTrackQueued", "Speaker track queued.").ToString();
	}
	return Result;
}

ESonyPadResult FInspector::TestSpeaker(float Amplitude)
{
	if (!CanInspect() || !Backend->bInspecting)
	{
		return ESonyPadResult::Unpaired;
	}
	FOutput Output;
	Output.Slot = ESlot::Speaker;
	Output.SpeakerAmplitude = Amplitude;
	return Apply(*Backend, Output, FPlatformTime::Seconds());
}

ESonyPadResult FInspector::Apply(IBackend& Source, FOutput Output, double Now)
{
	if (!Current || !Source.Controllers.Contains(Current) || !Current->bInspecting)
	{
		Detach();
		return ESonyPadResult::StaleHandle;
	}
	const bool bWave = Output.Slot == ESlot::Haptics;
	const bool bRumble = Output.Slot == ESlot::TestRumble;
	const bool bSpeaker = Output.Slot == ESlot::Speaker;
	const bool bMix = Output.GripMix.IsValid();
	if (bMix && (!bWave || !Output.Samples.IsEmpty() || !Output.GripMix->HasLayers()))
	{
		return ESonyPadResult::InvalidArgument;
	}
	if ((bRumble && !Current->bTestRumble) || Output.Slot >= ESlot::Count)
	{
		return ESonyPadResult::Unsupported;
	}
	if ((bSpeaker && View.MixerSpeaker) || (bWave && View.MixerPreview) ||
		(bMix && View.ActiveUntil[static_cast<int32>(ESlot::Haptics)] > Now) ||
		(bRumble && View.ActiveUntil[static_cast<int32>(ESlot::Haptics)] > Now) ||
		(bWave && View.ActiveUntil[static_cast<int32>(ESlot::TestRumble)] > Now))
	{
		return ESonyPadResult::Busy;
	}
	const bool bEffect = bWave && !Output.Samples.IsEmpty();
	if (bEffect && !Grips::ValidClip(Output.Samples, 2))
	{
		return ESonyPadResult::InvalidArgument;
	}
	TArray<float> Wave;
	if (bWave && !bEffect && !bMix && Current->Caps.bWaveformHaptics)
	{
		// Two smoothly gated grip pulses, left then right (0.25s each at 48 kHz), looped until stopped.
		constexpr int32 Frames = 12000;
		const float Amplitude = FMath::Clamp(Output.HapticAmplitude, 0.01f, 1.f);
		const float Cycles = FMath::Clamp(Output.HapticFrequencyHz, 40.f, 300.f) * (static_cast<float>(Frames) / 48000.f);
		Wave.SetNumZeroed(Frames * 4);
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			const float T = static_cast<float>(Frame) / Frames;
			const float Value = Amplitude * FMath::Square(FMath::Sin(UE_PI * T)) * FMath::Sin(UE_TWO_PI * Cycles * T);
			Wave[2 * Frame] = Value;
			Wave[2 * (Frames + Frame) + 1] = Value;
		}
		Output.Samples = Wave;
		Output.bLoopHaptics = true;
	}
	if (bSpeaker && Current->Caps.bSpeaker)
	{
		// A short windowed sweep makes clipping, dropouts and unintended routing easy to hear.
		const float Level = FMath::Clamp(Output.SpeakerAmplitude, .01f, .5f);
		Wave.SetNumUninitialized(48000);
		for (int32 Frame = 0; Frame < Wave.Num(); ++Frame)
		{
			const float T = static_cast<float>(Frame) / 48000.f;
			const float Fade = FMath::Min(1.f, FMath::Min(T, 1.f - T) * 25.f);
			Wave[Frame] = Level * Fade * FMath::Sin(UE_TWO_PI * (600.f + 450.f * T) * T);
		}
		Output.Samples = Wave;
	}
	const bool bContinuous = bMix || (bWave && Output.bLoopHaptics) || bRumble;
	const float Duration = bContinuous ? 60.f : bWave ?
		static_cast<float>(Output.Samples.Num()) / Grips::SamplesPerSecond + .25f : bSpeaker ? 1.5f : 3.f;
	// This mixer is scoped to the preview. No game UObject owns its effects.
	const auto Result = Effects.Apply(*Current, Output, GetTransientPackage(), Duration, 0, Now);
	if (Result == ESonyPadResult::Success || Result == ESonyPadResult::Pending)
	{
		const bool bTrigger = Output.Slot == ESlot::Left || Output.Slot == ESlot::Right;
		const bool bOff = bTrigger && (Output.Trigger.Mode == ESonyPadTriggerMode::Off ||
			Output.Trigger.Strength <= 0 ||
			(Output.Trigger.Mode == ESonyPadTriggerMode::Vibration && Output.Trigger.Frequency <= 0));
		const int32 SlotIndex = static_cast<int32>(Output.Slot);
		View.ActiveUntil[SlotIndex] = bOff ? 0. : Now + Duration;
		View.bSlotContinuous[SlotIndex] = !bOff && bContinuous;
		if (bSpeaker) { View.bSpeakerEffectActive = false; }
		if (Output.Slot == ESlot::Light)
		{
			View.ActiveLightColor = Output.Color;
		}
		else if (bTrigger)
		{
			View.TriggerDuration[Output.Slot == ESlot::Right ? 1 : 0] = Duration;
			View.ActiveTriggerMode[Output.Slot == ESlot::Right ? 1 : 0] = bOff ? ESonyPadTriggerMode::Off : Output.Trigger.Mode;
		}
		if (bWave)
		{
			View.bGripEffectActive = bEffect;
			View.MixerPreview = Output.GripMix;
			View.Result = bMix ? LOCTEXT("LiveMixRunning", "Live mix running.").ToString() :
				bContinuous ? LOCTEXT("GripHapticsLooping", "Grip haptics looping.").ToString() : LOCTEXT("GripPreviewQueued", "Grip preview queued.").ToString();
			return Result;
		}
		View.Result = bOff ? LOCTEXT("TriggerReset", "Trigger reset.").ToString() :
			bRumble ? LOCTEXT("RumbleRunningClickStopRumbleWhen", "Rumble running. Click Stop Rumble when done.").ToString() :
			bSpeaker ? LOCTEXT("SpeakerTestQueued", "Speaker test queued.").ToString() : LOCTEXT("TestFinishedOutputsReset", "Test finished. Outputs reset.").ToString();
	}
	return Result;
}

ESonyPadResult FInspector::ApplyTriggers(IBackend& Source, FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
	double Now, float Duration, ESonyPadTriggerTarget Target)
{
	if (!Current || !Source.Controllers.Contains(Current) || !Current->bInspecting)
	{
		Detach();
		return ESonyPadResult::StaleHandle;
	}
	const auto Result = Effects.ApplyTriggers(*Current, Left, Right, GetTransientPackage(), Duration, 0, Now, Target);
	if (Result == ESonyPadResult::Success)
	{
		bool bActive = false;
		const auto Update = [&](ESlot Slot, const FSonyPadTriggerEffect& E)
		{
			const bool bOff = E.Mode == ESonyPadTriggerMode::Off || E.Strength <= 0 ||
				(E.Mode == ESonyPadTriggerMode::Vibration && E.Frequency <= 0);
			View.ActiveUntil[static_cast<int32>(Slot)] = bOff ? 0. : Now + Duration;
			View.bSlotContinuous[static_cast<int32>(Slot)] = false;
			View.TriggerDuration[Slot == ESlot::Right ? 1 : 0] = Duration;
			View.ActiveTriggerMode[Slot == ESlot::Right ? 1 : 0] = bOff ? ESonyPadTriggerMode::Off : E.Mode;
			bActive |= !bOff;
		};
		if (Target != ESonyPadTriggerTarget::Right) { Update(ESlot::Left, Left); }
		if (Target != ESonyPadTriggerTarget::Left) { Update(ESlot::Right, Right); }
		View.Result = bActive ? LOCTEXT("TriggerTestApplied", "Trigger test applied.").ToString() : LOCTEXT("TriggersReset", "Triggers reset.").ToString();
	}
	return Result;
}
}
#endif

#undef LOCTEXT_NAMESPACE
