#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "SonyPadInspector.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

namespace SonyPad::Tests
{
namespace
{
struct FPreviewPad final : IController
{
	int32 AudioPairs = 0;
	virtual bool SetSynchronized(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) override
	{
		++AudioPairs;
		return !Mono.IsEmpty() && !Stereo.IsEmpty();
	}
	TArray<FSample> Readings;
	TArray<ESlot> Writes;
	TArray<ESlot> Stops;
	int32 PairWrites = 0;
	bool bRejectPair = false;
	bool bRejectSingle = false;
	FSonyPadTriggerEffect LastLeft, LastRight;
	FSonyPadDeviceStatus MockStatus;
	FIntPoint MockResolution = FIntPoint::ZeroValue;
	int32 WaveSamples = 0;
	TSharedPtr<FGripMixer> ReceivedMix;
	TSharedPtr<FMixSpeaker> ReceivedSpeaker;
	[[nodiscard]] virtual bool SetSynchronizedMix(const TSharedRef<FMixSpeaker>& Speaker,
		const TSharedRef<FGripMixer>& Grips) override
	{
		ReceivedMix = Grips;
		ReceivedSpeaker = Speaker;
		++AudioPairs;
		return true;
	}
	float PeakWave = 0.f;
	bool bLooped = false;
	bool bGripsDone = false;
	bool bGripFailure = false;
	[[nodiscard]] virtual bool HapticsFinished() const override { return bGripsDone; }
	[[nodiscard]] virtual bool HapticTestFailed() const override { return bGripFailure; }
	float LastRumbleLow = 0.f;
	float LastRumbleHigh = 0.f;
	virtual void Read(TArray<FSample>& Out, bool, TArray<FStandardControls>*) override
	{
		Caps.TouchPadResolution = MockResolution;
		Caps.bDeviceStatus = MockStatus.bValid;
		Out = MoveTemp(Readings);
	}
	virtual void Flush() override {}
	virtual bool Set(const FOutput& Output) override
	{
		Writes.Add(Output.Slot);
		if (Output.Slot == ESlot::Left || Output.Slot == ESlot::Right)
		{
			if (bRejectSingle) { return false; }
			(Output.Slot == ESlot::Left ? LastLeft : LastRight) = Output.Trigger;
		}
		if (Output.Slot == ESlot::Haptics) { ReceivedMix = Output.GripMix; }
		WaveSamples = Output.Samples.Num();
		if (Output.Slot == ESlot::Haptics || Output.Slot == ESlot::Speaker)
		{
			bLooped = Output.bLoopHaptics;
			PeakWave = 0.f;
			for (float Sample : Output.Samples)
			{
				PeakWave = FMath::Max(PeakWave, FMath::Abs(Sample));
			}
		}
		else if (Output.Slot == ESlot::TestRumble)
		{
			LastRumbleLow = Output.RumbleLow;
			LastRumbleHigh = Output.RumbleHigh;
		}
		return true;
	}
	virtual bool SetTriggers(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) override
	{
		++PairWrites;
		if (bRejectPair) { return false; }
		LastLeft = Left;
		LastRight = Right;
		return true;
	}
	virtual FSonyPadDeviceStatus DeviceStatus() const override
	{
		return Caps.bDeviceStatus ? MockStatus : FSonyPadDeviceStatus{};
	}
	virtual void Stop(ESlot Slot) override { Stops.Add(Slot); }
	virtual FString Describe() const override { return TEXT("Preview fixture"); }
	virtual FStandardControls PreviewControls() const override { return {true, {.1, .8}, {}, .6f, 0, 4}; }
};

struct FPreviewBackend final : IBackend
{
	virtual void Update() override {}
	virtual FName GetDeviceClass() const override { return NAME_None; }
	virtual FString Describe() const override { return TEXT("Preview fixture"); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFirstHidBatchTest, "SonyGamepadFeatures.Editor.FirstHidBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFirstHidBatchTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Preview;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->MockResolution = {1920, 942};
	Pad->MockStatus.bValid = true;
	Pad->MockStatus.BatteryPercent = 65;

	// Down, drag and lift all arrive in the batch that establishes the DS4 resolution.
	FSample Touch;
	Touch.Type = ESample::Touch;
	Touch.TimeUs = 1000;
	Touch.Count = 1;
	Touch.Contacts[0] = {1, {.5, .2}};
	Pad->Readings.Add(Touch);
	Touch.TimeUs += 18000;
	Touch.Contacts[0].Position.Y = .5;
	Pad->Readings.Add(Touch);
	Touch.TimeUs += 10000;
	Touch.Count = 0;
	Pad->Readings.Add(Touch);

	Preview.Refresh(Source, .5);
	TestTrue(TEXT("First batch exposes current status and resolution"), Preview.View.Status == Pad->MockStatus &&
		Preview.View.Caps.bDeviceStatus && Preview.View.Caps.TouchPadResolution == Pad->MockResolution);
	TestEqual(TEXT("A 0.30 vertical drag is too short for a DS4 swipe"), Preview.View.LastGesture, INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpeakerPreviewTest, "SonyGamepadFeatures.Editor.SpeakerPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpeakerPreviewTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Preview;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Preview.Refresh(Source, .5);
	FOutput Cue;
	Cue.Slot = ESlot::Speaker;
	TestTrue(TEXT("Unavailable route"), Preview.Apply(Source, Cue, 1.) == ESonyPadResult::Unsupported && Pad->Writes.IsEmpty());
	Pad->Caps.bSpeaker = true;
	TestTrue(TEXT("One-second mono sweep"), Preview.Apply(Source, Cue, 2.) == ESonyPadResult::Pending &&
		Pad->WaveSamples == 48000 && !Pad->bLooped && Pad->PeakWave > .14f && Pad->PeakWave <= .15f);
	TestTrue(TEXT("Replaying identical audio dispatches again"), Preview.Apply(Source, Cue, 2.1) == ESonyPadResult::Pending &&
		Pad->Writes.Num() == 2);
	Preview.StopSlot(ESlot::Speaker);
	TestTrue(TEXT("Manual stop releases speaker"), Pad->Stops.Num() == 1 && Pad->Stops[0] == ESlot::Speaker);
	TestTrue(TEXT("Restart after manual stop"), Preview.Apply(Source, Cue, 3.) == ESonyPadResult::Pending);
	Pad->Caps.bSpeaker = false;
	Preview.Refresh(Source, 3.1);
	TestTrue(TEXT("Route loss releases speaker"), Pad->Stops.Num() == 2 &&
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::Speaker)] == 0);
	Pad->Caps.bSpeaker = true;
	TestTrue(TEXT("Restart after route recovery"), Preview.Apply(Source, Cue, 4.) == ESonyPadResult::Pending);
	Preview.Suspend();
	TestTrue(TEXT("Suspend cancels cue"), Pad->Stops.Num() == 3 && !Preview.View.Selected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEffectPreviewTest, "SonyGamepadFeatures.Editor.GripEffectPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEffectPreviewTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Preview;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->bTestRumble = true;
	Pad->TransportName = TEXT("Bluetooth");
	Preview.Refresh(Source, .5);
	FOutput Clip;
	Clip.Slot = ESlot::Haptics;
	FSonyPadHapticSettings Settings;
	Settings.Source = ESonyPadHapticSource::Pulse;
	Settings.Duration = .1f;
	Settings.Decay = 0.f;
	TArray<float> Wave;
	if (!TestTrue(TEXT("Custom waveform"), Settings.Generate(Wave) == ESonyPadResult::Success))
	{
		return false;
	}
	Clip.Samples = Wave;
	TestTrue(TEXT("Unsupported route"), Preview.Apply(Source, Clip, 1.) == ESonyPadResult::Unsupported);
	Pad->Caps.bWaveformHaptics = true;
	const float Invalid[]{.2f, std::numeric_limits<float>::quiet_NaN()};
	Clip.Samples = Invalid;
	TestTrue(TEXT("Refuse malformed preview"), Preview.Apply(Source, Clip, 1.) == ESonyPadResult::InvalidArgument &&
		Pad->Writes.IsEmpty());
	Clip.Samples = Wave;
	constexpr int32 Grip = static_cast<int32>(ESlot::Haptics);
	TestTrue(TEXT("Exact finite clip reaches the controller"), Preview.Apply(Source, Clip, 1.) == ESonyPadResult::Pending &&
		Preview.View.bGripEffectActive && !Preview.View.bSlotContinuous[Grip] && !Pad->bLooped &&
		Pad->WaveSamples == Wave.Num() && FMath::IsNearlyEqual(Pad->PeakWave, Settings.Strength, .001f));
	FOutput Rumble;
	Rumble.Slot = ESlot::TestRumble;
	TestTrue(TEXT("A one-shot also excludes rumble"), Preview.Apply(Source, Rumble, 1.02) == ESonyPadResult::Busy);
	Pad->bGripsDone = true;
	Preview.Refresh(Source, 1.11);
	TestTrue(TEXT("Early Bluetooth completion is normal"), !Preview.View.bGripEffectActive &&
		!Preview.View.ActiveUntil[Grip] && Pad->Stops.Num() == 1 &&
		Preview.View.Result == NSLOCTEXT("SonyPadInspector", "GripPreviewFinished", "Grip preview finished.").ToString());
	Pad->bGripsDone = false;
	Pad->TransportName = TEXT("USB");
	TestTrue(TEXT("USB one-shot"), Preview.Apply(Source, Clip, 2.) == ESonyPadResult::Pending);
	Preview.Refresh(Source, 2.34);
	TestTrue(TEXT("USB completion grace"), Preview.View.bGripEffectActive && Pad->Stops.Num() == 1);
	Preview.Refresh(Source, 2.36);
	TestTrue(TEXT("Finite lease expires"), !Preview.View.bGripEffectActive && Pad->Stops.Num() == 2);
	Clip.bLoopHaptics = true;
	TestTrue(TEXT("Explicit loop"), Preview.Apply(Source, Clip, 3.) == ESonyPadResult::Pending && Pad->bLooped);
	Preview.Refresh(Source, 74.);
	TestTrue(TEXT("Loop kept alive by polling"), Preview.View.bSlotContinuous[Grip] && Preview.View.bGripEffectActive);
	Pad->bGripFailure = true;
	Preview.Refresh(Source, 75.);
	TestTrue(TEXT("Async failure releases loop and gives guidance"), !Preview.View.bGripEffectActive &&
		!Preview.View.bSlotContinuous[Grip] && Preview.View.Result.Contains(TEXT("USB")) && Pad->Stops.Num() == 3);
	Pad->bGripFailure = false;
	TestTrue(TEXT("Rumble resumes"), Preview.Apply(Source, Rumble, 76.) == ESonyPadResult::Success);
	TestTrue(TEXT("Rumble blocks effect preview"), Preview.Apply(Source, Clip, 76.1) == ESonyPadResult::Busy);
	Preview.StopSlot(ESlot::TestRumble);
	TestTrue(TEXT("Loop restarts"), Preview.Apply(Source, Clip, 77.) == ESonyPadResult::Pending);
	Preview.Suspend();
	TestTrue(TEXT("Play or focus loss cancels preview"), !Preview.View.bGripEffectActive &&
		!Preview.View.Selected && Pad->Stops.Last() == ESlot::Haptics);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixerDeviceTest, "SonyGamepadFeatures.Editor.MixerDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixerDeviceTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->bTestRumble = Pad->Caps.bSpeaker = Pad->Caps.bSynchronizedAudio = true;
	Inspector.Refresh(Source, .5);
	FOutput Output;
	Output.Slot = ESlot::Haptics;
	Output.GripMix = MakeShared<FGripMixer>();
	auto& Mix = *Output.GripMix;
	Mix.EnablePreview();
	TestTrue(TEXT("An empty mix never starts the diagnostic pulse"), Inspector.Apply(Source, Output, .6)
		== ESonyPadResult::InvalidArgument && Pad->Writes.IsEmpty());
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FSonyPadGripLayerHandle A, B;
	FGripLayerParams Params;
	Params.bLoop = true;
	TestTrue(TEXT("Prepare two simultaneous layers"), Mix.Add(Owner, {.25f, 0.f}, Params, A) == ESonyPadResult::Pending &&
		Mix.Add(Owner, {0.f, .5f}, Params, B) == ESonyPadResult::Pending);
	TestTrue(TEXT("Respect preview route flags"), Inspector.Apply(Source, Output, .7) == ESonyPadResult::Unsupported);
	Pad->Caps.bWaveformHaptics = true;
	FOutput Rumble;
	Rumble.Slot = ESlot::TestRumble;
	TestTrue(TEXT("Rumble excludes mix"), Inspector.Apply(Source, Rumble, .8) == ESonyPadResult::Success &&
		Inspector.Apply(Source, Output, .9) == ESonyPadResult::Busy);
	Inspector.StopSlot(ESlot::TestRumble);
	constexpr int32 Grip = static_cast<int32>(ESlot::Haptics);
	if (!TestTrue(TEXT("One shared live stream, no generated test waveform"),
		Inspector.Apply(Source, Output, 1.) == ESonyPadResult::Pending && Pad->ReceivedMix == Output.GripMix &&
		Pad->WaveSamples == 0 && !Pad->bLooped && Inspector.View.MixerPreview == Pad->ReceivedMix))
	{
		return false;
	}
	const int32 Started = Pad->Writes.Num();
	float Frame[2]{};
	TestTrue(TEXT("First frame contains both layers"), Pad->ReceivedMix->Render(Frame) == 1 && Frame[0] == .25f && Frame[1] == .5f);
	Params.bLoop = false;
	const float Audio[]{.1f, .1f};
	TestTrue(TEXT("Changes stay on the same stream and exclude conflicting outputs"),
		Mix.UpdatePreview(Owner, B, Params) && Inspector.Apply(Source, Rumble, 1.1) == ESonyPadResult::Busy &&
		Inspector.ApplyCue(Source, Audio, Audio, 1.1) == ESonyPadResult::Busy && !Pad->AudioPairs &&
		Pad->ReceivedMix->Render(Frame) == 1 && Pad->ReceivedMix->Render(Frame) == 1 && Frame[0] == .25f && Frame[1] == 0.f &&
		Pad->Writes.Num() == Started);
	Inspector.Refresh(Source, 70.);
	TestTrue(TEXT("Polling keeps long loops alive"), Inspector.View.bSlotContinuous[Grip] && Inspector.View.ActiveUntil[Grip] > 70.);
	TestTrue(TEXT("Final one-shot finishes naturally"), Mix.UpdatePreview(Owner, A, Params) && Mix.Render(Frame) == 1);
	Pad->bGripsDone = true;
	Inspector.Refresh(Source, 71.);
	TestTrue(TEXT("Natural drain clears mix without device error"), !Inspector.View.MixerPreview &&
		!Inspector.View.bSlotContinuous[Grip] && !Inspector.View.ActiveUntil[Grip] &&
		Inspector.View.Result == NSLOCTEXT("SonyPadInspector", "MixFinished", "Mix finished.").ToString());
	Pad->bGripsDone = false;
	Params.bLoop = true;
	Output.GripMix = MakeShared<FGripMixer>();
	TestTrue(TEXT("New live mix"), Output.GripMix->Add(Owner, {.1f, .2f}, Params, A) == ESonyPadResult::Pending &&
		Inspector.Apply(Source, Output, 72.) == ESonyPadResult::Pending);
	Pad->bGripFailure = true;
	Inspector.Refresh(Source, 73.);
	TestTrue(TEXT("Worker failure clears the live mix"), !Inspector.View.MixerPreview && !Inspector.View.ActiveUntil[Grip]);
	Pad->bGripFailure = false;
	TestTrue(TEXT("Restart after failure"), Inspector.Apply(Source, Output, 74.) == ESonyPadResult::Pending);
	Inspector.Stop();
	TestTrue(TEXT("Stop All clears the mix"), !Inspector.View.MixerPreview && !Inspector.View.ActiveUntil[Grip]);
	TestTrue(TEXT("Restart before suspension"), Inspector.Apply(Source, Output, 75.) == ESonyPadResult::Pending);
	Inspector.Suspend();
	TestTrue(TEXT("Focus loss clears and releases the pad"), !Inspector.View.Selected && !Inspector.View.MixerPreview &&
		!Pad->bInspecting && Pad->Stops.Last() == ESlot::Haptics);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackRegionTest, "SonyGamepadFeatures.Feedback.RegionPlayback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackRegionTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = Pad->Caps.bSynchronizedAudio = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerDelaySeconds = .001f;
	Cue.TriggerDurationSeconds = .001f;
	auto& Later = Cue.TriggerCues.AddDefaulted_GetRef();
	Later.TriggerEffect = Cue.TriggerEffect;
	Later.StartSeconds = .1f;
	Later.DurationSeconds = .1f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	auto& Audio = Cue.HapticEffect->Settings;
	Audio.Source = ESonyPadHapticSource::Wave;
	Audio.Strength = Audio.SpeakerVolume = 1.f;
	Audio.GripSamples = {1.f, -1.f, .5f, -.5f};
	Audio.SpeakerSamples = {.5f, .25f};
	Cue.AudioDelaySeconds = 50.f / 48000.f;
	const FMixLoopRegion Range{48, 144};
	TestTrue(TEXT("Reject a reversed, short, out-of-range or empty region before submission"),
		Inspector.ApplyFeedback(Source, Cue, 1., 0.f, {144, 48}) == InvalidArgument &&
		Inspector.ApplyFeedback(Source, Cue, 1., 0.f, {48, 95}) == InvalidArgument &&
		Inspector.ApplyFeedback(Source, Cue, 1., 0.f, {48, 9601}) == InvalidArgument &&
		Inspector.ApplyFeedback(Source, Cue, 1., 0.f, {96, 4800}) == InvalidArgument &&
		!Pad->AudioPairs && !Pad->PairWrites);
	if (!TestTrue(TEXT("Arm a partial sequence at the in point"), Inspector.ApplyFeedback(Source, Cue, 1., 0.f, Range) == Pending &&
		Pad->ReceivedMix && Pad->ReceivedSpeaker && Pad->AudioPairs == 1 && Pad->PairWrites == 1 &&
		Inspector.View.FeedbackRegion == Range && Inspector.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Feedback))
	{
		return false;
	}
	float Stereo[2 * 64]{}, Mono[64]{};
	TestTrue(TEXT("Speaker and grips respect the same offset and silent tail"),
		Pad->ReceivedMix->Render(Stereo) == 64 && Pad->ReceivedSpeaker->Render(Mono) == 64 &&
		Stereo[2] == 0.f && Mono[1] == 0.f && Stereo[4] == 1.f && Stereo[5] == -1.f && Mono[2] == .5f &&
		Stereo[6] == .5f && Mono[3] == .25f && Stereo[8] == 0.f && Mono[4] == 0.f);
	Inspector.Refresh(Source, 1.01);
	TestTrue(TEXT("Triggers release for the gap, retaining the reservation"),
		Inspector.View.bFeedbackActive && Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Off &&
		FFeedbackTimeline::Frames(Inspector.View.FeedbackSeconds) == 112);
	float Repeated[2 * 144]{}, Speaker[144]{};
	TestTrue(TEXT("Cross two boundaries inside one worker pull with no new transport starts"),
		Pad->ReceivedMix->Render(Repeated) == 144 && Pad->ReceivedSpeaker->Render(Speaker) == 144 &&
		Repeated[68] == 1.f && Repeated[260] == 1.f && Speaker[34] == .5f && Speaker[130] == .5f &&
		Speaker[129] == 0.f && Pad->AudioPairs == 1);
	Inspector.Refresh(Source, 1.1);
	TestTrue(TEXT("The pair follows the wrapped worker cursor"),
		Inspector.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Feedback && Pad->PairWrites == 3 &&
		FFeedbackTimeline::Frames(Inspector.View.FeedbackSeconds) == 64);
	TestTrue(TEXT("Paused seek into a gap retains the range and rejects its exclusive end"),
		Inspector.MoveFeedback(EFeedbackControl::Pause, 1.11) == Success &&
		Inspector.MoveFeedback(EFeedbackControl::Seek, 1.12, .003f) == InvalidArgument &&
		Inspector.MoveFeedback(EFeedbackControl::Seek, 1.12, 128.f / 48000.f) == Success &&
		Inspector.View.bFeedbackPaused && Inspector.View.FeedbackRegion == Range &&
		Inspector.MoveFeedback(EFeedbackControl::Resume, 1.13) == Pending &&
		Pad->ReceivedMix->Render(Stereo) == 64 && Pad->ReceivedSpeaker->Render(Mono) == 64 &&
		Stereo[36] == 1.f && Mono[18] == .5f && Pad->AudioPairs == 2);
	Pad->bGripFailure = true;
	Inspector.Refresh(Source, 1.2);
	TestTrue(TEXT("A failed route cancels all repeating output"), !Inspector.View.bFeedbackActive &&
		!Inspector.View.FeedbackRegion.IsSet() && Pad->Stops.Contains(ESlot::Speaker));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackRegionRoutesTest, "SonyGamepadFeatures.Feedback.RegionRoutes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackRegionRoutesTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Cue.TriggerDurationSeconds = .15f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.AudioDelaySeconds = .4f;
	Cue.HapticEffect->Settings.SpeakerSamples = {.25f};
	TestTrue(TEXT("A trigger-only selection ignores unavailable audio after the out point"),
		Inspector.ApplyFeedback(Source, Cue, 1., 0.f, {4800, 9600}) == Success && !Pad->AudioPairs &&
		Inspector.View.FeedbackSlots.Num() == 1 && Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Feedback);
	Inspector.Refresh(Source, 1.075);
	TestTrue(TEXT("A single cue at zero releases inside the loop"),
		Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Off && Inspector.View.bFeedbackActive);
	Inspector.Refresh(Source, 2.025);
	TestTrue(TEXT("Trigger-only playback wraps by elapsed time even after ten passes"),
		Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Feedback &&
		FMath::IsNearlyEqual(Inspector.View.FeedbackSeconds, .125f, .002f));
	Inspector.StopFeedback();
	Inspector.Refresh(Source, 2.125);
	TestTrue(TEXT("Stop cancels later repetitions"), !Inspector.View.bFeedbackActive && Pad->Writes.Num() == 2);
	Pad->Caps.bAdaptiveTriggers = false;
	Pad->Caps.bWaveformHaptics = true;
	// Exclude the one-frame speaker at the head of the audio and the earlier trigger.
	TestTrue(TEXT("Only the overlapping grip track needs a device route"),
		Inspector.ApplyFeedback(Source, Cue, 3., 0.f, {19201, 20000}) == Pending &&
		!Pad->AudioPairs && Pad->ReceivedMix && Inspector.View.FeedbackSlots.Num() == 1);
	Inspector.Suspend();
	TestTrue(TEXT("No region survives suspension"), !Inspector.View.bFeedbackActive && !Inspector.View.FeedbackRegion.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLiveAudioTest, "SonyGamepadFeatures.Feedback.LiveAudioClock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLiveAudioTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = Pad->Caps.bSynchronizedAudio = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.bSeparateRight = true;
	Cue.TriggerEffect->Settings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	Cue.TriggerDurationSeconds = .05f;
	auto& Later = Cue.TriggerCues.AddDefaulted_GetRef();
	Later.TriggerEffect = Cue.TriggerEffect;
	Later.StartSeconds = .1f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	auto& Audio = Cue.HapticEffect->Settings;
	Audio.Source = ESonyPadHapticSource::Wave;
	Audio.GripSamples = {1.f, -1.f, .5f, -.5f};
	Audio.SpeakerSamples = {.5f, .25f};
	Audio.Strength = Audio.SpeakerVolume = 1.f;
	Cue.bLoopEffect = true;
	const FMixLoopRegion Range{0, 192};
	if (!TestTrue(TEXT("Begin an audio-clocked loop"), Inspector.ApplyFeedback(Source, Cue, 1., 0.f, Range) == Pending &&
		Pad->ReceivedMix && Pad->ReceivedSpeaker && Pad->PairWrites == 1)) { return false; }
	const auto Mixer = Pad->ReceivedMix;
	const auto Speaker = Pad->ReceivedSpeaker;
	float Stereo[128]{}, Mono[64]{};
	TestTrue(TEXT("Advance both voices"), Mixer->Render(Stereo) == 64 && Speaker->Render(Mono) == 64);
	const auto Update = [&](double Now)
	{
		FFeedbackTimeline Next;
		return Next.Build(Cue) ? Inspector.ApplyFeedbackTriggers(Next, Now) : InvalidArgument;
	};
	Cue.FirstCueScale = .5f;
	TestTrue(TEXT("Change both sides immediately at the worker frame"),
		Update(1.1) == Success && Pad->PairWrites == 2 && Pad->LastLeft.Strength == 2 && Pad->LastRight.Strength == 4 &&
		Inspector.View.FeedbackRegion == Range && FFeedbackTimeline::Frames(Inspector.View.FeedbackSeconds) == 64);
	TestTrue(TEXT("Unchanged reports coalesce"), Update(1.2) == Success && Pad->PairWrites == 2);
	Pad->bRejectPair = true;
	Cue.FirstCueMix.bMute = true;
	TestTrue(TEXT("A rejected reset leaves both sides and the loop intact"), Update(1.3) == DeviceError &&
		Inspector.View.bFeedbackActive && Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Weapon);
	Pad->bRejectPair = false;
	TestTrue(TEXT("Mute releases both sides and excludes the later cue outside the loop"), Update(1.4) == Success &&
		Inspector.View.bFeedbackActive && Inspector.View.FeedbackSlots.Num() == 2 &&
		Pad->LastLeft.Mode == ESonyPadTriggerMode::Off && Pad->LastRight.Mode == ESonyPadTriggerMode::Off);
	TestTrue(TEXT("Worker continues without restarting"), Mixer->Render(Stereo) == 64 && Speaker->Render(Mono) == 64);
	Cue.FirstCueMix.bMute = false;
	Cue.FirstCueMix.bSolo = true;
	Cue.TriggerScale = .5f;
	TestTrue(TEXT("Return at the current position with both gains and the original audio handles"),
		Update(1.5) == Success && Pad->LastRight.Strength == 2 &&
		FFeedbackTimeline::Frames(Inspector.View.FeedbackSeconds) == 128 && Inspector.View.FeedbackRegion == Range &&
		Pad->AudioPairs == 1 && Mixer == Pad->ReceivedMix && Speaker == Pad->ReceivedSpeaker &&
		!Pad->Stops.Contains(ESlot::Haptics) && !Pad->Stops.Contains(ESlot::Speaker));
	Inspector.StopFeedback();

	// Keep the audio worker at frame zero while an independent one-shot expires.
	Cue.TriggerCues.Reset();
	TestTrue(TEXT("Start a short response over open-ended audio"), Inspector.ApplyFeedback(Source, Cue, 2.) == Pending);
	Inspector.Refresh(Source, 2.06);
	const int32 ExpiredWrites = Pad->PairWrites;
	Cue.FirstCueScale = 1.f;
	TestTrue(TEXT("A strength change cannot replay an expired pulse on a stalled audio clock"),
		Update(2.08) == Success && Inspector.View.bFeedbackActive && Pad->PairWrites == ExpiredWrites &&
		!Inspector.View.FeedbackSlots.Contains(ESlot::Left) && !Inspector.View.FeedbackSlots.Contains(ESlot::Right));
	Inspector.StopFeedback();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLiveControllerTest, "SonyGamepadFeatures.Feedback.LiveController",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLiveControllerTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	using enum ESonyPadTriggerMode;
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerDurationSeconds = .5f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.GripScale = 0.f;
	const auto Update = [&](double Now)
	{
		FFeedbackTimeline Next;
		return Next.Build(Cue) ? Inspector.ApplyFeedbackTriggers(Next, Now) : InvalidArgument;
	};
	if (!TestTrue(TEXT("Start trigger-only playback"), Inspector.ApplyFeedback(Source, Cue, 1.) == Success)) { return false; }
	Cue.FirstCueMix.bMute = true;
	TestTrue(TEXT("Release hardware without losing the play"), Update(1.05) == Success && Inspector.View.bFeedbackActive &&
		Inspector.View.FeedbackSlots.IsEmpty() && Inspector.MoveFeedback(EFeedbackControl::Pause, 1.1) == Success);
	const int32 PausedWrites = Pad->PairWrites;
	Cue.FirstCueMix.bMute = false;
	Cue.FirstCueScale = .5f;
	TestTrue(TEXT("Paused changes stay silent until resume"), Update(2.) == Success && Pad->PairWrites == PausedWrites &&
		Inspector.View.bFeedbackPaused && FMath::IsNearlyEqual(Inspector.View.FeedbackSeconds, .1f) &&
		Inspector.MoveFeedback(EFeedbackControl::Resume, 2.1) == Success && Pad->LastLeft.Strength == 2);
	Cue.FirstCueScale = 1.f;
	TestTrue(TEXT("A held response changes without restarting its timer"), Update(2.3) == Success && Pad->LastLeft.Strength == 3);
	Inspector.Refresh(Source, 2.51);
	TestTrue(TEXT("End at the original remaining duration"), !Inspector.View.bFeedbackActive && Update(2.52) == StaleHandle);

	const FMixLoopRegion Region{4800, 14400};
	TestTrue(TEXT("Start a trigger-only loop"), Inspector.ApplyFeedback(Source, Cue, 3., 0.f, Region) == Success);
	Cue.TriggerScale = 0.f;
	TestTrue(TEXT("Turn both sides off"), Update(3.02) == Success);
	Inspector.Refresh(Source, 3.45);
	TestTrue(TEXT("The clock wraps with no output reservations"), Inspector.View.FeedbackRegion == Region &&
		FMath::IsNearlyEqual(Inspector.View.FeedbackSeconds, .15f) && Inspector.View.FeedbackSlots.IsEmpty());
	const FSonyPadTriggerEffect Independent{Feedback, 2, 6, 5, 12};
	TestTrue(TEXT("Released side can be used independently"),
		Inspector.ApplyTriggers(Source, Independent, {}, 3.46, 1.f, ESonyPadTriggerTarget::Left) == Success);
	Cue.TriggerScale = 1.f;
	const int32 Attempts = Pad->PairWrites;
	TestTrue(TEXT("Never displace a newer trigger or partially arm the free side"),
		Update(3.47) == Busy && Pad->PairWrites == Attempts && Inspector.View.bFeedbackActive &&
		Inspector.View.ActiveTriggerMode[0] == Feedback && Inspector.View.ActiveTriggerMode[1] == Off);
	Inspector.StopSlot(ESlot::Left);
	TestTrue(TEXT("Recover both sides in place after the conflict ends"),
		Update(3.49) == Success && Inspector.View.FeedbackSlots.Num() == 2 && Inspector.View.FeedbackRegion == Region);
	Cue.FirstCueMix.bMute = true;
	TestTrue(TEXT("Return to silence"), Update(3.5) == Success);
	Inspector.StopFeedback();
	Inspector.Refresh(Source, 4.);
	TestTrue(TEXT("Stop cancels even a completely silent loop"), !Inspector.View.bFeedbackActive && Update(4.1) == StaleHandle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLiveDelayedTest, "SonyGamepadFeatures.Feedback.LiveDelayedCue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLiveDelayedTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	using enum ESonyPadTriggerMode;
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Left;
	Cue.TriggerDurationSeconds = .25f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.GripScale = 0.f;
	auto& Later = Cue.TriggerCues.AddDefaulted_GetRef();
	Later.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Later.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Later.TriggerEffect->Settings.Effect.Preset = ESonyPadTriggerPreset::Pulse;
	Later.StartSeconds = .4f;
	Later.DurationSeconds = .15f;
	Later.Mix.bMute = true;
	if (!TestTrue(TEXT("Only the short left response starts"), Inspector.ApplyFeedback(Source, Cue, 1.) == Success &&
		Pad->LastLeft.Mode == Feedback && Inspector.View.FeedbackSlots.Num() == 1)) { return false; }

	const auto Update = [&](double Now)
	{
		FFeedbackTimeline Next;
		return Next.Build(Cue) ? Inspector.ApplyFeedbackTriggers(Next, Now) : InvalidArgument;
	};
	Later.Mix.bMute = false;
	Later.Mix.bSolo = true;
	Pad->bRejectSingle = true;
	TestTrue(TEXT("A rejected single reset keeps L2 and does not reserve R2"),
		Update(1.05) == DeviceError && Inspector.View.FeedbackSlots.Num() == 1 &&
		Inspector.View.FeedbackSlots.Contains(ESlot::Left) && Pad->LastLeft.Mode == Feedback);
	Pad->bRejectSingle = false;
	TestTrue(TEXT("Solo the delayed cue without sending an early pulse"),
		Update(1.1) == Success && Pad->LastLeft.Mode == Off && Pad->LastRight.Mode == Off &&
		Inspector.View.FeedbackSlots.Num() == 1 && Inspector.View.FeedbackSlots.Contains(ESlot::Right));
	Inspector.Refresh(Source, 1.33);
	const int32 Writes = Pad->Writes.Num();
	Later.StrengthScale = .5f;
	TestTrue(TEXT("A future edit extends the pass and stays quiet in the gap"),
		Update(1.35) == Success && Pad->Writes.Num() == Writes && Inspector.View.bFeedbackActive);
	Inspector.Refresh(Source, 1.42);
	TestTrue(TEXT("Delayed R2 begins at its authored time with the new gain"),
		Pad->LastRight.Mode == Vibration && Pad->LastRight.Strength == 3 && Pad->LastLeft.Mode == Off);
	Later.Mix.bMute = true;
	TestTrue(TEXT("Mute a soloed cue"), Update(1.44) == Success && Pad->LastRight.Mode == Off);
	Later.Mix.bMute = Later.Mix.bSolo = false;
	TestTrue(TEXT("Clearing both switches restores only the part still playing"),
		Update(1.48) == Success && Pad->LastRight.Mode == Vibration && Pad->LastLeft.Mode == Off &&
		Inspector.View.FeedbackSlots.Num() == 1);
	Inspector.Refresh(Source, 1.56);
	TestTrue(TEXT("The new last cue ends on schedule"), !Inspector.View.bFeedbackActive && Pad->Stops.Contains(ESlot::Right));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueDeviceTest, "SonyGamepadFeatures.Feedback.CuePreviewDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackCueDeviceTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = Pad->Caps.bLightBar = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.bSeparateRight = true;
	Cue.TriggerEffect->Settings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	Cue.TriggerDelaySeconds = 12.f;
	Cue.TriggerDurationSeconds = .25f;
	Cue.FirstCueMix.bSolo = true;
	auto& Tail = Cue.TriggerCues.AddDefaulted_GetRef();
	Tail.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Tail.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Tail.TriggerEffect->Settings.Duration = .1f;
	Tail.Mix.bMute = true;
	Tail.StartSeconds = 37.f;
	TestTrue(TEXT("An incomplete asset can audition the delayed split response immediately"),
		!Cue.IsValid() && Inspector.ApplyFeedbackCue(Source, Cue, 0, 1.) == Success && Pad->PairWrites == 1 &&
		Inspector.View.FeedbackSlots.Num() == 2 && Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Weapon &&
		Inspector.View.TriggerDuration[0] == .25f && Inspector.ApplyFeedbackCue(Source, Cue, 1, 1.05) == Busy);
	Inspector.Refresh(Source, 1.3);
	TestTrue(TEXT("The authored duration override ends both sides"), !Inspector.View.bFeedbackActive &&
		Pad->Stops.Contains(ESlot::Left) && Pad->Stops.Contains(ESlot::Right));
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.HapticEffect->Settings.SpeakerSamples = {.4f};
	Cue.bLoopEffect = true;
	TestTrue(TEXT("Preview ignores mute, solo, delay and missing audio routes, and keeps a simultaneous light"),
		Inspector.Apply(Source, {}, 1.8) == Success && Inspector.ApplyFeedbackCue(Source, Cue, 1, 2.) == Success &&
		Inspector.View.FeedbackSlots.Num() == 1 && Inspector.View.FeedbackSlots.Contains(ESlot::Right) &&
		Inspector.View.TriggerDuration[1] == .1f && !Pad->AudioPairs && !Pad->ReceivedMix && !Pad->ReceivedSpeaker);
	TestTrue(TEXT("The isolated handle supports pause and resume"),
		Inspector.MoveFeedback(EFeedbackControl::Pause, 2.02) == Success && Inspector.View.bFeedbackPaused &&
		Inspector.MoveFeedback(EFeedbackControl::Resume, 2.5) == Success && !Inspector.View.bFeedbackPaused);
	Inspector.StopFeedback();
	TestTrue(TEXT("Stop releases only the preview"), !Inspector.View.bFeedbackActive && !Pad->Stops.Contains(ESlot::Light));
	Tail.StrengthScale = 0.f;
	TestTrue(TEXT("Invalid rows and silent cues produce no output"),
		Inspector.ApplyFeedbackCue(Source, Cue, 1, 3.) == InvalidArgument &&
		Inspector.ApplyFeedbackCue(Source, Cue, -1, 3.) == InvalidArgument && !Inspector.View.bFeedbackActive);
	TestTrue(TEXT("Suspending an individual preview releases its trigger leases"),
		Inspector.ApplyFeedbackCue(Source, Cue, 0, 3.1) == Success);
	Inspector.Suspend();
	TestTrue(TEXT("No cue remains active"), !Inspector.View.bFeedbackActive && Inspector.View.FeedbackSlots.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackDeviceTest, "SonyGamepadFeatures.Feedback.Preview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackDeviceTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bAdaptiveTriggers = Pad->Caps.bLightBar = Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = true;
	Inspector.Refresh(Source, .5);
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Duration = .25f;
	Cue.TriggerEffect->Settings.bSeparateRight = true;
	Cue.TriggerEffect->Settings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.HapticEffect->Settings.SpeakerSamples = {.2f, .3f};
	Cue.bLoopEffect = true;
	TestTrue(TEXT("No partial preview when audio is unavailable"),
		Inspector.ApplyFeedback(Source, Cue, .6) == ESonyPadResult::Unsupported && !Pad->PairWrites &&
		Inspector.View.FeedbackSlots.IsEmpty());
	Pad->Caps.bSynchronizedAudio = true;
	TestTrue(TEXT("Feedback and light can coexist"), Inspector.Apply(Source, {}, .8) == ESonyPadResult::Success &&
		Inspector.ApplyFeedback(Source, Cue, 1.) == ESonyPadResult::Pending &&
		Inspector.View.FeedbackSlots.Num() == 4 && Pad->AudioPairs == 1 && Pad->PairWrites == 1 &&
		Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Weapon &&
		Inspector.ApplyFeedback(Source, Cue, 1.1) == ESonyPadResult::Busy);
	Inspector.Refresh(Source, 1.4);
	TestTrue(TEXT("Only audio is still active for the feedback preview"),
		Inspector.View.FeedbackSlots.Num() == 2 && Inspector.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Off);
	Inspector.StopFeedback();
	TestTrue(TEXT("Only feedback slots were stopped"), Inspector.View.FeedbackSlots.IsEmpty() &&
		!Pad->Stops.Contains(ESlot::Light) && Pad->Stops.Contains(ESlot::Speaker) && Pad->Stops.Contains(ESlot::Haptics));
	Cue.TriggerDelaySeconds = .3f;
	Cue.AudioDelaySeconds = .1f;
	TestTrue(TEXT("Restart from a silent gap"), Inspector.ApplyFeedback(Source, Cue, 2., .2f) == ESonyPadResult::Pending &&
		Inspector.View.bFeedbackActive && Inspector.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Off);
	TestTrue(TEXT("The tester seeks while paused and resumes the split response"),
		Inspector.MoveFeedback(EFeedbackControl::Pause, 2.1) == ESonyPadResult::Success &&
		Inspector.View.bFeedbackPaused && Inspector.View.FeedbackSlots.IsEmpty() &&
		Inspector.MoveFeedback(EFeedbackControl::Seek, 2.2, .4f) == ESonyPadResult::Success &&
		Inspector.View.FeedbackSeconds == .4f && Inspector.MoveFeedback(EFeedbackControl::Resume, 2.3) == ESonyPadResult::Pending &&
		!Inspector.View.bFeedbackPaused && Inspector.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Weapon &&
		Inspector.View.FeedbackSlots.Num() == 4);
	TestTrue(TEXT("Pause before focus loss"), Inspector.MoveFeedback(EFeedbackControl::Pause, 2.4) == ESonyPadResult::Success);
	Inspector.Suspend();
	TestTrue(TEXT("Focus loss releases feedback and the selected device"),
		Inspector.View.FeedbackSlots.IsEmpty() && !Inspector.View.Selected && !Pad->bInspecting &&
		!Inspector.View.bFeedbackActive && Inspector.MoveFeedback(EFeedbackControl::Resume, 2.5) == ESonyPadResult::StaleHandle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairedMixerDeviceTest, "SonyGamepadFeatures.Editor.PairedMixerDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPairedMixerDeviceTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = true;
	Inspector.Refresh(Source, .5);
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FSonyPadGripLayerHandle Layer;
	FGripLayerParams Params;
	Params.bLoop = true;
	const auto Grips = MakeShared<FGripMixer>();
	const float Cue[]{.5f, 0.f};
	const auto Speaker = FMixSpeaker::Create(Cue, .5f, true);
	if (!TestTrue(TEXT("Prepare two loops"), Speaker &&
		Grips->Add(Owner, {.25f, 0.f}, Params, Layer) == ESonyPadResult::Pending)) { return false; }
	const auto Start = [&](double Now) { return Inspector.ApplyPairedMix(Source, Grips, Speaker.ToSharedRef(), Now); };
	TestTrue(TEXT("Unsupported route starts nothing"), Start(.6) == ESonyPadResult::Unsupported && !Pad->AudioPairs);
	Pad->Caps.bSynchronizedAudio = true;
	TestTrue(TEXT("An active speaker prevents a partial start"), Inspector.ApplyCue(Source, Cue, {}, .7) ==
		ESonyPadResult::Pending && Start(.7) == ESonyPadResult::Busy && !Pad->AudioPairs);
	Inspector.StopSlot(ESlot::Speaker);
	TestTrue(TEXT("Both preview streams reach the device together"), Start(1.) == ESonyPadResult::Pending &&
		Pad->AudioPairs == 1 && Pad->ReceivedMix == Grips && Pad->ReceivedSpeaker == Speaker &&
		Inspector.ApplyCue(Source, Cue, {}, 1.1) == ESonyPadResult::Busy);
	Inspector.Refresh(Source, 70.);
	TestTrue(TEXT("Long-running mix retains ownership"), Inspector.View.MixerPreview == Grips &&
		Inspector.View.MixerSpeaker == Speaker);
	Pad->Caps.bSpeaker = false;
	Inspector.Refresh(Source, 71.);
	TestTrue(TEXT("Loss of speaker leaves grips running"), !Inspector.View.MixerSpeaker &&
		Inspector.View.MixerPreview == Grips && Grips->IsPlaying(Owner, Layer));
	Inspector.StopSlot(ESlot::Haptics);
	Pad->Caps.bSpeaker = true;
	TestTrue(TEXT("Restart after route recovery"), Grips->Add(Owner, {.1f, .1f}, Params, Layer) ==
		ESonyPadResult::Pending && Start(72.) == ESonyPadResult::Pending);
	Inspector.StopSlot(ESlot::Haptics);
	TestTrue(TEXT("Stopping grips leaves the cue running"), !Inspector.View.MixerPreview &&
		Inspector.View.MixerSpeaker == Speaker);
	Inspector.Suspend();
	TestTrue(TEXT("Focus loss releases the cue"), !Inspector.View.MixerSpeaker && !Inspector.View.Selected &&
		!Pad->bInspecting && Pad->Stops.Last() == ESlot::Speaker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPausedMixerDeviceTest, "SonyGamepadFeatures.Editor.PausedMixerDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPausedMixerDeviceTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = Pad->Caps.bSynchronizedAudio = true;
	Inspector.Refresh(Source, .5);
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FSonyPadGripLayerHandle Handle;
	const auto Grips = MakeShared<FGripMixer>();
	const float Cue[]{.1f, .2f, .3f, .4f};
	const auto Speaker = FMixSpeaker::Create(Cue, 1.f, false);
	if (!TestTrue(TEXT("Prepare changing samples"), Speaker &&
		Grips->Add(Owner, {.1f, .1f, .2f, .2f, .3f, .3f}, {}, Handle) == ESonyPadResult::Pending)) { return false; }
	Grips->SeekPreview(1);
	Speaker->SeekPreview(1);
	Grips->EnablePreview();
	Speaker->EnablePreview();
	if (!TestTrue(TEXT("Launch offset streams"), Inspector.ApplyPairedMix(Source, Grips, Speaker.ToSharedRef(), 1.) ==
		ESonyPadResult::Pending)) { return false; }
	float Stereo[2]{}, Mono[1]{};
	TestTrue(TEXT("Both lanes start on the selected frame"), Pad->ReceivedMix->Render(Stereo) == 1 &&
		Pad->ReceivedSpeaker->Render(Mono) == 1 && Stereo[0] == .2f && Mono[0] == .2f);
	const auto Paused = Grips->DetachPreview();
	Inspector.StopSlot(ESlot::Haptics);
	Inspector.StopSlot(ESlot::Speaker);
	TestTrue(TEXT("Old device pulls cannot consume paused voices"), !Inspector.View.MixerPreview &&
		!Inspector.View.MixerSpeaker && Grips->Render(Stereo) == 0 && Paused->IsPlaying(Owner, Handle));
	TestTrue(TEXT("Resume submits both lanes and continues on the following sample"),
		Inspector.ApplyPairedMix(Source, Paused, Speaker.ToSharedRef(), 2.) == ESonyPadResult::Pending &&
		Pad->AudioPairs == 2 && Pad->ReceivedMix->Render(Stereo) == 1 && Pad->ReceivedSpeaker->Render(Mono) == 1 &&
		Stereo[1] == .3f && Mono[0] == .3f);
	Inspector.StopSlot(ESlot::Haptics);
	Inspector.StopSlot(ESlot::Speaker);
	TestTrue(TEXT("A speaker tail may resume after the last grip"),
		Inspector.ApplyPairedMix(Source, MakeShared<FGripMixer>(), Speaker.ToSharedRef(), 3.) == ESonyPadResult::Pending &&
		Pad->ReceivedSpeaker->Render(Mono) == 1 && Mono[0] == .4f);
	Inspector.Stop();
	TestTrue(TEXT("No remaining content cannot be submitted"),
		Inspector.ApplyPairedMix(Source, MakeShared<FGripMixer>(), Speaker.ToSharedRef(), 4.) == ESonyPadResult::InvalidArgument);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRegionMixerDeviceTest, "SonyGamepadFeatures.Editor.RegionMixerDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRegionMixerDeviceTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Inspector;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = Pad->Caps.bSynchronizedAudio = true;
	Inspector.Refresh(Source, .5);
	const auto Grips = MakeShared<FGripMixer>();
	FSonyPadGripLayerHandle Handle;
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FGripLayerParams Params;
	Params.Timing.StartDelaySeconds = 3.f / Grips::SampleRate;
	Params.Timing.FadeInSeconds = Params.Timing.FadeOutSeconds = 2.f / Grips::SampleRate;
	const float Cue[]{.25f, .5f, .75f, 1.f};
	const auto Speaker = FMixSpeaker::Create(Cue, 1.f, false, 1.f, 0.f, Params.Timing);
	if (!TestTrue(TEXT("Prepare a delayed one-shot in both lanes"), Speaker &&
		Grips->Add(Owner, {.25f, 0.f, .5f, 0.f, .75f, 0.f, 1.f, 0.f}, Params, Handle) == ESonyPadResult::Pending))
	{
		return false;
	}
	constexpr FMixLoopRegion Region{2, 50};
	Grips->EnablePreview(Region);
	Speaker->EnablePreview(Region);
	if (!TestTrue(TEXT("Submit once for all passes"), Inspector.ApplyPairedMix(Source, Grips, Speaker.ToSharedRef(), 1.) ==
		ESonyPadResult::Pending)) { return false; }
	float Stereo[226]{}, Mono[113]{};
	TestTrue(TEXT("Lanes reach a silent gap on different pulls"), Pad->ReceivedMix->Render({Stereo, 22}) == 11 &&
		Pad->ReceivedSpeaker->Render({Mono, 17}) == 17);
	Inspector.Refresh(Source, 70.);
	TestTrue(TEXT("Silence keeps the same voices and device slots"), Grips->IsPlaying(Owner, Handle) &&
		Speaker->Playing() && Inspector.View.MixerPreview == Grips && Inspector.View.MixerSpeaker == Speaker);
	TestTrue(TEXT("Cross two wraps without restarting hardware"), Grips->Render({Stereo + 22, 204}) == 102 &&
		Speaker->Render({Mono + 17, 96}) == 96 && Pad->AudioPairs == 1);
	constexpr float Expected[]{0.f, .125f, .5f, .375f, 0.f};
	for (int32 I = 0; I < 113; ++I)
	{
		const int32 Offset = I % (Region.End - Region.First);
		const float Sample = Offset < UE_ARRAY_COUNT(Expected) ? Expected[Offset] : 0.f;
		if (!TestTrue(TEXT("Identical delay, attack, release and silent gap on every pass"),
			Mono[I] == Sample && Stereo[2 * I] == Sample && Stereo[2 * I + 1] == 0.f)) { return false; }
	}
	TArray<float> History;
	TArray<FGripPreviewState> Active;
	Grips->ReadPreview(History, Active);
	TestTrue(TEXT("Countdown includes time to the next attack"), Active.Num() == 1 &&
		Active[0].Timeline.Frame == 19 && Active[0].Timeline.FramesUntilStart() == 32);
	const auto Held = Grips->DetachPreview();
	Inspector.StopSlot(ESlot::Haptics);
	Inspector.StopSlot(ESlot::Speaker);
	Speaker->SeekPreview(19);
	TestTrue(TEXT("Resume mid-gap retains the next hit"), Inspector.ApplyPairedMix(Source, Held, Speaker.ToSharedRef(), 71.) ==
		ESonyPadResult::Pending && Held->Render({Stereo, 66}) == 33 && Speaker->Render({Mono, 33}) == 33 &&
		Stereo[64] == .125f && Mono[32] == .125f);
	Inspector.Stop();
	TestTrue(TEXT("Stop releases both device slots"), !Inspector.View.MixerPreview && !Inspector.View.MixerSpeaker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSynchronizedPreviewTest, "SonyGamepadFeatures.Editor.SynchronizedPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSynchronizedPreviewTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Preview;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = Pad->Caps.bSynchronizedAudio = Pad->bTestRumble = true;
	Preview.Refresh(Source, 1.);
	const float Stereo[]{.1f, -.1f};
	const float Mono[]{.25f};
	FOutput Rumble;
	Rumble.Slot = ESlot::TestRumble;
	TestTrue(TEXT("Rumble excludes pairs"), Preview.Apply(Source, Rumble, 1.) == ESonyPadResult::Success &&
		Preview.ApplyCue(Source, Mono, Stereo, 1.) == ESonyPadResult::Busy && !Pad->AudioPairs);
	Preview.StopSlot(ESlot::TestRumble);
	TestTrue(TEXT("Speaker solo uses imported audio, no diagnostic sweep"), Preview.ApplyCue(Source, Mono, {}, 1.) ==
		ESonyPadResult::Pending && Pad->WaveSamples == 1 && Pad->PeakWave == .25f && Preview.View.bSpeakerEffectActive);
	TestTrue(TEXT("Both tracks start once"), Preview.ApplyCue(Source, Mono, Stereo, 1.) == ESonyPadResult::Pending &&
		Pad->AudioPairs == 1 && Preview.View.bGripEffectActive && Preview.View.bSpeakerEffectActive);
	Preview.StopSlot(ESlot::Speaker);
	TestTrue(TEXT("Independent stop"), Preview.View.bGripEffectActive && !Preview.View.bSpeakerEffectActive);
	Preview.Refresh(Source, 2.);
	TestFalse(TEXT("One-shot completes"), Preview.View.bGripEffectActive);
	TestTrue(TEXT("Restart synchronized preview"), Preview.ApplyCue(Source, Mono, Stereo, 2.) == ESonyPadResult::Pending);
	Preview.Stop();
	const float GripSource[]{.1f, -.1f, .2f, -.2f, .3f, -.3f};
	const float CueSource[]{.1f, .2f, .3f};
	FSonyPadWaveLoop GripLoop, CueLoop;
	GripLoop.StartFrame = 1;
	GripLoop.EndFrame = 3;
	CueLoop.EndFrame = 2;
	if (!TestTrue(TEXT("Draft loop starts both device voices"), Preview.ApplyLoop(Source, GripSource, GripLoop,
		CueSource, CueLoop, 3.) == ESonyPadResult::Pending && Pad->ReceivedMix && Pad->ReceivedSpeaker &&
		Preview.View.bGripEffectActive && Preview.View.bSpeakerEffectActive)) { return false; }
	float Audio[4]{}, Wave[8]{};
	TestTrue(TEXT("Speaker and grips respect independent markers at unity gain"),
		Pad->ReceivedMix->Render(Wave) == 4 && Pad->ReceivedSpeaker->Render(Audio) == 4 &&
		Wave[4] == .3f && Wave[6] == .2f && Wave[7] == -.2f && Audio[2] == .1f && Audio[3] == .2f);
	Preview.StopSlot(ESlot::Speaker);
	TestTrue(TEXT("Speaker stop leaves marked grips running"), Preview.View.bGripEffectActive &&
		!Preview.View.bSpeakerEffectActive && Pad->ReceivedMix->HasLayers());
	Preview.StopSlot(ESlot::Haptics);
	TestTrue(TEXT("Loop just the marked grips"), Preview.ApplyLoop(Source, GripSource, GripLoop, {}, {}, 4.) ==
		ESonyPadResult::Pending && Preview.View.bGripEffectActive && !Preview.View.bSpeakerEffectActive &&
		Pad->ReceivedMix && Pad->ReceivedMix->Render(Wave) == 4 && Wave[6] == .2f);
	Preview.Suspend();
	TestTrue(TEXT("Suspend stops both tracks"), !Preview.View.bSpeakerEffectActive && !Preview.View.bGripEffectActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombinedPreviewTest, "SonyGamepadFeatures.Editor.CombinedPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCombinedPreviewTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Preview;
	const auto Pad = MakeShared<FPreviewPad>();
	Source.Controllers = {Pad};
	Pad->TransportName = TEXT("Bluetooth");
	Pad->Caps.Model = ESonyPadModel::DualSenseEdge;
	Pad->Caps.bSpeaker = Pad->Caps.bWaveformHaptics = Pad->bTestRumble = true;
	Preview.Refresh(Source, 1.);
	FOutput Grips;
	Grips.Slot = ESlot::Haptics;
	FOutput Speaker;
	Speaker.Slot = ESlot::Speaker;
	FOutput Rumble;
	Rumble.Slot = ESlot::TestRumble;
	constexpr int32 GripIndex = static_cast<int32>(ESlot::Haptics);
	constexpr int32 SpeakerIndex = static_cast<int32>(ESlot::Speaker);
	TestTrue(TEXT("Start both"), Preview.Apply(Source, Grips, 1.) == ESonyPadResult::Pending &&
		Preview.Apply(Source, Speaker, 1.) == ESonyPadResult::Pending);
	TestTrue(TEXT("Rumble still excluded"), Preview.Apply(Source, Rumble, 1.1) == ESonyPadResult::Busy);
	Preview.Refresh(Source, 2.6);
	TestTrue(TEXT("Cue expiry leaves the grip loop running"), Preview.View.bSlotContinuous[GripIndex] &&
		!Preview.View.ActiveUntil[SpeakerIndex] && Pad->Stops.Num() == 1 && Pad->Stops.Last() == ESlot::Speaker);
	TestTrue(TEXT("Play a second cue"), Preview.Apply(Source, Speaker, 2.7) == ESonyPadResult::Pending);
	Pad->Caps.bWaveformHaptics = false;
	Preview.Refresh(Source, 2.8);
	TestTrue(TEXT("Haptic route loss leaves the speaker running"), !Preview.View.bSlotContinuous[GripIndex] &&
		!Preview.View.ActiveUntil[GripIndex] && Preview.View.ActiveUntil[SpeakerIndex] > 2.8 &&
		Pad->Stops.Num() == 2 && Pad->Stops.Last() == ESlot::Haptics);
	TestTrue(TEXT("Rumble available after grip loss"), Preview.Apply(Source, Rumble, 2.9) == ESonyPadResult::Success);
	Preview.Suspend();
	TestEqual(TEXT("All remaining outputs stopped"), Pad->Stops.Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInspectorTest, "SonyGamepadFeatures.Editor.DevicePreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FInspectorTest::RunTest(const FString&)
{
	FPreviewBackend Source;
	FInspector Preview;
	const auto A = MakeShared<FPreviewPad>();
	const auto B = MakeShared<FPreviewPad>();
	Source.Controllers = {A};
	Preview.Refresh(Source, .5);
	TestTrue(TEXT("Single automatic selection sends no output"), Preview.View.Selected && A->Writes.IsEmpty());
	Source.Controllers.Add(B);
	Preview.Refresh(Source, 1.);
	TestEqual(TEXT("Two pads require explicit selection"), Preview.View.Selected, 0);
	TestTrue(TEXT("Identical models have independent choices"), A->InspectorId != B->InspectorId);
	Preview.Select(A->InspectorId);
	A->Caps.bGyroscope = A->Caps.bAccelerometer = A->bPhysicalClick = true;
	A->Caps.TouchContacts = 2;
	A->MockStatus.bValid = true;
	A->MockStatus.BatteryState = ESonyPadBatteryState::Charging;
	A->MockStatus.BatteryPercent = 85;
	A->MockStatus.HeadsetState = ESonyPadHeadsetType::Headset;
	A->MockStatus.RightTriggerState = ESonyPadTriggerEffectState::WeaponPulling;
	FSample Sample;
	Sample.TimeUs = 100;
	Sample.bGyro = Sample.bAccel = true;
	Sample.Rate = {1., 0., 0.};
	Sample.Acceleration = {0., 0., 9.80665};
	A->Readings.Add(Sample);
	Sample.Type = ESample::Touch;
	Sample.Count = 1;
	A->Readings.Add(Sample);
	Sample.Count = 0;
	Sample.TimeUs += 1000;
	A->Readings.Add(Sample);
	Sample.Type = ESample::Click;
	Sample.Count = 1;
	A->Readings.Add(Sample);
	Sample.Count = 0;
	A->Readings.Add(Sample);
	Preview.Refresh(Source, 2.);
	TestTrue(TEXT("Preview reads ordinary controls"), Preview.View.Controls.Buttons == 4 && Preview.View.Controls.L2 == .6f);
	TestTrue(TEXT("Motion data is live"), Preview.View.bGyroLive && Preview.View.bAccelLive && Preview.View.Gyro.X == 1.);
	TestTrue(TEXT("Telemetry surfaced in view"), Preview.View.Status.bValid && Preview.View.Status.BatteryPercent == 85 &&
		Preview.View.Status.HeadsetState == ESonyPadHeadsetType::Headset &&
		Preview.View.Status.RightTriggerState == ESonyPadTriggerEffectState::WeaponPulling);
	Preview.SetMotionFilters(true, false);
	TestTrue(TEXT("Motion filters update view"), Preview.View.bTiltCorrection && !Preview.View.bGyroDeadband);
	Preview.ResetOrientation();
	TestTrue(TEXT("ResetOrientation leaves identity"), Preview.View.Orientation.IsIdentity(1.e-5));
	TestTrue(TEXT("Short contact and click are retained separately"), Preview.View.Gestures[0] == 1 && Preview.View.Clicks == 1 && !Preview.View.bClick);
	Preview.ClearHistory();
	TestTrue(TEXT("History clears"), !Preview.View.Gestures[0] && !Preview.View.Clicks);
	Preview.Recenter();
	Preview.Refresh(Source, 2.1);
	TestFalse(TEXT("Calibration clears readings"), Preview.View.bGyroLive);

	FOutput Output;
	TestTrue(TEXT("Disabled output"), Preview.Apply(Source, Output, 3) == ESonyPadResult::Unsupported && A->Writes.IsEmpty());
	A->Caps.bLightBar = A->Caps.bAdaptiveTriggers = A->Caps.bWaveformHaptics = A->bTestRumble = true;
	TestTrue(TEXT("Light test"), Preview.Apply(Source, Output, 4) == ESonyPadResult::Success);
	Output.Slot = ESlot::Left;
	Output.Trigger.Mode = ESonyPadTriggerMode::Feedback;
	TestTrue(TEXT("Left test"), Preview.Apply(Source, Output, 4) == ESonyPadResult::Success);
	Output.Slot = ESlot::Right;
	TestTrue(TEXT("Right test"), Preview.Apply(Source, Output, 4) == ESonyPadResult::Success);
	Preview.StopSlot(ESlot::Light);
	TestTrue(TEXT("Per-slot stop releases only Light"), A->Stops.Num() == 1 && A->Stops[0] == ESlot::Light &&
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::Light)] == 0. &&
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::Left)] > 4.);
	Preview.Refresh(Source, 7.1);
	TestEqual(TEXT("Remaining triggers expire"), A->Stops.Num(), 3);
	FSonyPadTriggerEffect DualFx;
	DualFx.Mode = ESonyPadTriggerMode::Weapon;
	DualFx.Position = 2;
	DualFx.EndPosition = 6;
	DualFx.Strength = 7;
	TestTrue(TEXT("Atomic pair preview test"), Preview.ApplyTriggers(Source, DualFx, DualFx, 7.2) == ESonyPadResult::Success &&
		A->PairWrites == 1 && Preview.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Weapon &&
		Preview.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Weapon);
	TestTrue(TEXT("Custom R2 preview leaves L2 and its timer intact"),
		Preview.ApplyTriggers(Source, {}, Output.Trigger, 7.25, .5f, ESonyPadTriggerTarget::Right) == ESonyPadResult::Success &&
		A->PairWrites == 1 && Preview.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Weapon &&
		Preview.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Feedback &&
		Preview.View.TriggerDuration[0] == 3.f && Preview.View.TriggerDuration[1] == .5f &&
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::Left)] == 10.2 &&
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::Right)] == 7.75);
	TestTrue(TEXT("Atomic pair reset"), Preview.ApplyTriggers(Source, {}, {}, 7.3) == ESonyPadResult::Success &&
		A->PairWrites == 2 && Preview.View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Off &&
		Preview.View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Off);
	Output.Slot = ESlot::Haptics;
	Output.HapticAmplitude = .5f;
	Output.HapticFrequencyHz = 160.f;
	TestTrue(TEXT("Continuous stereo waveform with slider amplitude"),
		Preview.Apply(Source, Output, 8) == ESonyPadResult::Pending && A->WaveSamples == 48000 &&
		A->PeakWave > .45f && A->bLooped && Preview.View.bSlotContinuous[static_cast<int32>(ESlot::Haptics)]);
	Preview.Refresh(Source, 80.);
	TestTrue(TEXT("Continuous waveform persists across polls until stopped"),
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::Haptics)] > 80. && A->Stops.Num() == 3);
	Output.Slot = ESlot::TestRumble;
	Output.RumbleLow = .75f;
	Output.RumbleHigh = .40f;
	TestTrue(TEXT("No rumble over waveform"), Preview.Apply(Source, Output, 80.1) == ESonyPadResult::Busy);
	Preview.StopSlot(ESlot::Haptics);
	TestTrue(TEXT("StopSlot ends continuous waveform"),
		!Preview.View.bSlotContinuous[static_cast<int32>(ESlot::Haptics)] && A->Stops.Num() == 4);
	TestTrue(TEXT("Continuous rumble with slider intensities"), Preview.Apply(Source, Output, 81.) == ESonyPadResult::Success &&
		FMath::IsNearlyEqual(A->LastRumbleLow, .75f) && FMath::IsNearlyEqual(A->LastRumbleHigh, .40f) &&
		Preview.View.bSlotContinuous[static_cast<int32>(ESlot::TestRumble)]);
	Preview.Refresh(Source, 160.);
	TestTrue(TEXT("Continuous rumble persists across polls until stopped"),
		Preview.View.ActiveUntil[static_cast<int32>(ESlot::TestRumble)] > 160. && A->Stops.Num() == 4);
	A->bTestRumble = false;
	Preview.Refresh(Source, 160.1);
	TestTrue(TEXT("Loss of the writable route stops the motors and clears the indicator"),
		!Preview.View.bSlotContinuous[static_cast<int32>(ESlot::TestRumble)] && A->Stops.Num() == 5);
	A->bTestRumble = true;
	Preview.Refresh(Source, 160.2);
	TestTrue(TEXT("Recovered output waits for a new test"), !Preview.View.ActiveUntil[static_cast<int32>(ESlot::TestRumble)] &&
		Preview.Apply(Source, Output, 160.3) == ESonyPadResult::Success);
	Preview.Select(B->InspectorId);
	TestTrue(TEXT("Switch stops previous pad"), A->Stops.Num() == 6 && !A->bInspecting && B->Writes.IsEmpty());
	B->bTestRumble = true;
	Preview.Refresh(Source, 161.);
	TestTrue(TEXT("Only selected pad runs"), Preview.Apply(Source, Output, 161.) == ESonyPadResult::Success);
	Source.Controllers.RemoveAt(1);
	TestTrue(TEXT("Stale request rejected"), Preview.Apply(Source, Output, 161.1) == ESonyPadResult::StaleHandle);
	Preview.Refresh(Source, 161.2);
	TestTrue(TEXT("Disconnect resets preview and never retargets"), !Preview.View.Selected && B->Stops.Num() == 1 && !A->bInspecting);
	return true;
}
}
#endif
