#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadInput.h"

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/InputDeviceRegistry.h"
#include "InputAction.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyGamepadHaptics.h"
#include "SonyGamepadLocalPlayerSubsystem.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackPlayback.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

namespace SonyPad::Tests
{
constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMotionTest, "SonyGamepadFeatures.Motion.TimestampIntegration", Flags)
bool FMotionTest::RunTest(const FString&)
{
	FSample Reading;
	Reading.bGyro = Reading.bAccel = true;
	Reading.Rate = {-.5, -.5, 1};
	Reading.Acceleration = {0, 0, 9.80665};
	constexpr int32 Yaw = static_cast<int32>(EAxis::YawDelta);
	constexpr int32 Pitch = static_cast<int32>(EAxis::PitchDelta);
	constexpr int32 Roll = static_cast<int32>(EAxis::RollDelta);
	for (int32 Fps : {30, 60, 120})
	{
		FState State;
		double TotalYaw = 0;
		double TotalPitch = 0;
		double TotalRoll = 0;
		Reading.TimeUs = 1000000;
		State.Consume(Reading);
		for (int32 Frame = 0; Frame < Fps; ++Frame)
		{
			State.BeginFrame();
			for (int32 I = 1; I <= 240 / Fps; ++I)
			{
				Reading.TimeUs = 1000000 + (Frame * (240 / Fps) + I) * 1000000 / 240;
				State.Consume(Reading);
			}
			State.EndFrame(static_cast<double>(Frame) / Fps);
			TotalYaw += State.Values.Axes[Yaw];
			TotalPitch += State.Values.Axes[Pitch];
			TotalRoll += State.Values.Axes[Roll];
		}
		TestTrue(TEXT("One radian at every frame rate"), FMath::IsNearlyEqual(TotalYaw, 57.29578, .0001));
		TestTrue(TEXT("Pitch axis and sign"), FMath::IsNearlyEqual(TotalPitch, 28.64789, .0001));
		TestTrue(TEXT("Roll axis and sign"), FMath::IsNearlyEqual(TotalRoll, 28.64789, .0001));
		TestTrue(TEXT("Both motion streams ready"), State.bGyroReady && State.bAccelReady);
		State.BeginFrame();
		State.Consume(Reading);
		TestEqual(TEXT("Duplicate sample cannot move twice"), State.Values.Axes[Yaw], 0.f);
		Reading.TimeUs += 200000;
		State.Consume(Reading);
		TestEqual(TEXT("No integration over a gap"), State.Values.Axes[Yaw], 0.f);
		State.BeginFrame();
		State.EndFrame(2.);
		TestFalse(TEXT("No stale motion"), State.bGyroReady || State.bAccelReady);
	}
	// Verify pure-axis 3D orientation integration, ResetOrientation vs Recenter, deadband toggle, and gravity tilt correction.
	{
		FState Ori;
		FSample Pure;
		Pure.bGyro = Pure.bAccel = true;
		Pure.Acceleration = {0, 0, 9.80665};
		Pure.Rate = {0, -.5, 0};
		Pure.TimeUs = 100000;
		Ori.Consume(Pure);
		for (int32 I = 1; I <= 100; ++I)
		{
			Pure.TimeUs = 100000 + I * 10000;
			Ori.Consume(Pure);
		}
		TestTrue(TEXT("3D orientation integrates pitch up"), FMath::IsNearlyEqual(Ori.Orientation.Rotator().Pitch, 28.64789, .05));

		// Pure yaw right (+Z angular rate). Prime LastRate before ResetOrientation so trapezoidal integration starts steady.
		Pure.Rate = {0, 0, .5};
		Pure.TimeUs += 10000;
		Ori.Consume(Pure);
		Ori.ResetOrientation();
		TestTrue(TEXT("ResetOrientation returns to identity"), Ori.Orientation.IsIdentity(1.e-5));
		for (int32 I = 1; I <= 100; ++I)
		{
			Pure.TimeUs += 10000;
			Ori.Consume(Pure);
		}
		TestTrue(TEXT("3D orientation integrates yaw right"), FMath::IsNearlyEqual(Ori.Orientation.Rotator().Yaw, 28.64789, .05));

		// Pure roll right (clockwise looking forward = negative local X angular rate).
		Pure.Rate = {-.5, 0, 0};
		Pure.TimeUs += 10000;
		Ori.Consume(Pure);
		Ori.ResetOrientation();
		for (int32 I = 1; I <= 100; ++I)
		{
			Pure.TimeUs += 10000;
			Ori.Consume(Pure);
		}
		TestTrue(TEXT("3D orientation integrates roll clockwise"), FMath::IsNearlyEqual(Ori.Orientation.Rotator().Roll, 28.64789, .05));

		// Tilt correction converges rolled orientation back toward level without perturbing yaw,
		// while rejecting high-g linear shakes. Settle gyro rate to zero before snapshotting.
		Pure.Rate = FVector::ZeroVector;
		Pure.Acceleration = {20.0, 0.0, 0.0}; // >2g shake: must be ignored.
		Pure.TimeUs += 10000;
		Ori.Consume(Pure);
		Ori.SetMotionFilters(true, true);
		const FQuat BeforeShake = Ori.Orientation;
		for (int32 I = 0; I < 20; ++I)
		{
			Pure.TimeUs += 10000;
			Ori.Consume(Pure);
		}
		TestTrue(TEXT("Tilt correction ignores linear acceleration shocks"), Ori.Orientation.Equals(BeforeShake, 1.e-5));

		Pure.Acceleration = {0.0, 0.0, 9.80665}; // Controller held flat: tilt error should decay to ~0.
		for (int32 I = 0; I < 200; ++I)
		{
			Pure.TimeUs += 10000;
			Ori.Consume(Pure);
		}
		TestTrue(TEXT("Tilt correction levels roll toward gravity"), FMath::Abs(Ori.Orientation.Rotator().Roll) < 1.0);
		TestTrue(TEXT("Tilt correction adds no yaw drift"), FMath::Abs(Ori.Orientation.Rotator().Yaw) < 0.5);
	}
	FState Stationary;
	Reading.Rate = {0, 0, .01};
	for (int32 I = 0; I < 80; ++I)
	{
		Reading.TimeUs += 4000;
		Stationary.Consume(Reading);
	}
	TestEqual(TEXT("Stationary bias learned"), Stationary.Values.Axes[2], 0.f);
	// ResetOrientation must preserve learned gyro bias.
	Stationary.ResetOrientation();
	Reading.TimeUs += 4000;
	Stationary.Consume(Reading);
	TestEqual(TEXT("ResetOrientation preserves learned gyro bias"), Stationary.Values.Axes[2], 0.f);
	// Disabling deadband exposes sub-0.003 rad/s angular rates.
	Stationary.SetMotionFilters(false, false);
	Reading.Rate = {0, 0, .012}; // 0.002 above learned 0.01 bias.
	Reading.TimeUs += 4000;
	Stationary.Consume(Reading);
	TestTrue(TEXT("Disabling deadband passes small rates"), FMath::IsNearlyEqual(Stationary.Values.Axes[2], .002f, 1.e-4f));
	Stationary.SetMotionFilters(false, true);
	Reading.Rate = {0, 0, .01};
	Stationary.Recenter();
	Stationary.Consume(Reading);
	TestEqual(TEXT("Calibration restarted"), Stationary.Values.Axes[2], .01f);
	TestTrue(TEXT("Recenter resets orientation"), Stationary.Orientation.IsIdentity(1.e-5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSplitSensorsTest, "SonyGamepadFeatures.Motion.SplitSensors", Flags)
bool FSplitSensorsTest::RunTest(const FString&)
{
	FState Combined, Split;
	Combined.SetMotionFilters(true, true);
	Split.SetMotionFilters(true, true);
	Combined.Orientation = Split.Orientation = FQuat{FVector::ForwardVector, .5};

	FSample Gyro, Accel;
	Gyro.bGyro = Accel.bAccel = true;
	Accel.Acceleration = {0., 0., 9.80665};
	FSample Both = Accel;
	Both.bGyro = true;
	// GameInput and HID clocks have unrelated origins. Gyro updates twice as often here.
	Gyro.TimeUs = 9000000000ULL;
	for (int32 I = 0; I <= 200; ++I)
	{
		Gyro.TimeUs += 5000;
		Split.Consume(Gyro);
		Gyro.TimeUs += 5000;
		Split.Consume(Gyro);
		Accel.TimeUs += 10000;
		Split.Consume(Accel);
		Both.TimeUs = Accel.TimeUs;
		Combined.Consume(Both);
	}
	TestTrue(TEXT("Split sensors level the controller"), FMath::Abs(Split.Orientation.Rotator().Roll) < 1.);
	TestTrue(TEXT("Correction follows the accel clock"), Split.Orientation.Equals(Combined.Orientation, 1.e-6));

	Split.Orientation = FQuat{FVector::ForwardVector, .5};
	const FQuat Before = Split.Orientation;
	Split.Consume(Accel);
	Gyro.TimeUs += 5000;
	Split.Consume(Gyro);
	Accel.TimeUs += 200000;
	Split.Consume(Accel);
	TestTrue(TEXT("No correction from duplicate, missing or gapped acceleration"), Split.Orientation.Equals(Before, 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTouchTest, "SonyGamepadFeatures.Touch.ContactLifetime", Flags)
bool FTouchTest::RunTest(const FString&)
{
	FState State;
	FSample Touch;
	Touch.Type = ESample::Touch;
	Touch.TimeUs = 1000;
	Touch.Count = 2;
	Touch.Contacts[0] = {23, {.2, .5}};
	Touch.Contacts[1] = {11, {.9, .4}};
	State.Consume(Touch);
	Touch.TimeUs += 10000;
	Touch.Contacts[0] = {11, {.1, .4}};
	Touch.Contacts[1] = {23, {.8, .5}};
	State.Consume(Touch);
	TestEqual(TEXT("Finger zero follows ID"), State.Values.Axes[static_cast<int32>(EAxis::Touch0X)], .8f);
	TestEqual(TEXT("Finger one follows ID"), State.Values.Axes[static_cast<int32>(EAxis::Touch1X)], .1f);
	Touch.Contacts[1].Id = 11;
	State.Consume(Touch);
	TestTrue(TEXT("Invalid duplicate contact IDs ignored"), State.Values.Buttons[0]);
	Touch.Count = 1;
	State.Consume(Touch);
	TestTrue(TEXT("Partial lift keeps slot one"), !State.Values.Buttons[0] && State.Values.Buttons[1]);
	Touch.Count = 0;
	State.Consume(Touch);
	TestFalse(TEXT("Two fingers do not create a swipe"), State.Values.Buttons[static_cast<int32>(EButton::Left)]);
	Touch.Count = 1;
	State.Consume(Touch);
	Touch.Count = 0;
	Touch.TimeUs += 50000;
	State.Consume(Touch);
	TestTrue(TEXT("Tap detected"), State.Values.Buttons[static_cast<int32>(EButton::Tap)]);
	TestFalse(TEXT("Tap is independent of click"), State.Values.Buttons[static_cast<int32>(EButton::Click)]);
	State.BeginFrame();
	TestFalse(TEXT("Tap releases"), State.Values.Buttons[static_cast<int32>(EButton::Tap)]);
	Touch.Count = 1;
	State.Consume(Touch);
	Touch.Contacts[0].Position.X = .7;
	Touch.TimeUs += 90000;
	State.Consume(Touch);
	Touch.Count = 0;
	State.Consume(Touch);
	TestTrue(TEXT("Right swipe"), State.Values.Buttons[static_cast<int32>(EButton::Right)]);
	Touch.Count = 1;
	State.Consume(Touch);
	Touch.Type = ESample::Discontinuity;
	State.Consume(Touch);
	TestFalse(TEXT("Contact canceled without tap"), State.Values.Buttons[0] || State.Values.Buttons[static_cast<int32>(EButton::Tap)]);

	// Physical aspect-ratio normalization on DS4 1920x942 surface (~2.04:1 width:height).
	FState Wide;
	Wide.SetTouchResolution({1920, 942});
	FSample Aspect;
	Aspect.Type = ESample::Touch;
	Aspect.TimeUs = 1000;
	Aspect.Count = 1;
	Aspect.Contacts[0] = {1, {.5, .2}};
	Wide.Consume(Aspect);
	Aspect.Contacts[0].Position = {.5, .5}; // 0.30 normalized Y = ~0.147 width units (below 0.25 physical swipe).
	Aspect.TimeUs += 90000;
	Wide.Consume(Aspect);
	Aspect.Count = 0;
	Wide.Consume(Aspect);
	TestFalse(TEXT("Short physical vertical drag on wide pad does not false-swipe"), Wide.Values.Buttons[static_cast<int32>(EButton::Down)]);

	Wide.BeginFrame();
	Aspect.Count = 1;
	Aspect.Contacts[0] = {2, {.2, .2}};
	Aspect.TimeUs += 10000;
	Wide.Consume(Aspect);
	Aspect.Contacts[0].Position = {.46, .50}; // dX=0.26 vs physical dY=0.30*(942/1920)=0.147 -> horizontal wins.
	Aspect.TimeUs += 90000;
	Wide.Consume(Aspect);
	Aspect.Count = 0;
	Wide.Consume(Aspect);
	TestTrue(TEXT("Aspect-corrected diagonal swipe chooses physically dominant axis"), Wide.Values.Buttons[static_cast<int32>(EButton::Right)]);
	return true;
}

struct FTestPad final : IController
{
	bool bRejectAudio = false;
	TSharedPtr<FGripMixer> Stream;
	TSharedPtr<FMixSpeaker> Voice;
	[[nodiscard]] virtual bool SetSynchronizedMix(const TSharedRef<FMixSpeaker>& Speaker,
		const TSharedRef<FGripMixer>& Grips) override
	{
		++SynchronizedWrites;
		if (!bCanWrite || bRejectAudio) { return false; }
		Voice = Speaker;
		Stream = Grips;
		return true;
	}
	int32 SynchronizedWrites = 0;
	TArray<float> MonoSamples;
	virtual bool SetSynchronized(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) override
	{
		++SynchronizedWrites;
		MonoSamples = Mono;
		GripSamples = Stereo;
		return bCanWrite;
	}
	bool bGripsDone = false;
	[[nodiscard]] virtual bool HapticsFinished() const override { return bGripsDone; }
	int32 Writes = 0;
	int32 PairWrites = 0;
	int32 Stops = 0;
	ESlot LastSlot = ESlot::Count;
	int32 Flushes = 0;
	TArray<float> GripSamples;
	FSonyPadTriggerEffect Last;
	FSonyPadTriggerEffect LastLeft;
	FSonyPadTriggerEffect LastRight;
	bool bCanWrite = true;
	float Low = 0.f;
	float High = 0.f;
	[[nodiscard]] virtual bool SetHidRumble(float InLow, float InHigh) override
	{
		Low = InLow;
		High = InHigh;
		++Writes;
		return bCanWrite;
	}
	virtual void Read(TArray<FSample>&, bool, TArray<FStandardControls>*) override {}
	virtual void Flush() override { ++Flushes; }
	virtual bool Set(const FOutput& Output) override
	{
		++Writes;
		LastSlot = Output.Slot;
		Last = Output.Trigger;
		if (Output.Slot == ESlot::Haptics)
		{
			if (bRejectAudio) { return false; }
			if (bCanWrite) { Stream = Output.GripMix; }
			GripSamples = Output.Samples;
		}
		return bCanWrite;
	}
	virtual bool SetTriggers(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) override
	{
		++PairWrites;
		LastLeft = Left;
		LastRight = Right;
		return bCanWrite;
	}
	virtual void Stop(ESlot Slot) override { ++Stops; LastSlot = Slot; }
	virtual FString Describe() const override { return {}; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriggerRoutingTest, "SonyGamepadFeatures.Triggers.Routing", Flags)
bool FTriggerRoutingTest::RunTest(const FString&)
{
	using enum ESonyPadTriggerTarget;
	using enum ESonyPadResult;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	FTestPad Pad;
	FEffects Effects;
	FSonyPadTriggerSettings Settings;
	Settings.bSeparateRight = true;
	Settings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	FSonyPadTriggerEffect L, R;
	if (!TestTrue(TEXT("Resolve a split asset"), Settings.Resolve(L, R))) { return false; }
	const auto Play = [&](UObject* Owner, ESonyPadTriggerTarget Target, int32 Priority = 0, double Now = 1.)
	{
		return Effects.ApplyTriggers(Pad, L, R, Owner, 3.f, Priority, Now, Target);
	};
	TestTrue(TEXT("No trigger support"), Play(A, Both) == Unsupported && Effects.StopTriggers(Pad, A, Left) == Unsupported);
	Pad.Caps.bAdaptiveTriggers = Pad.Caps.bLightBar = true;
	TestTrue(TEXT("Independent L2 and R2 owners"),
		Play(A, Left) == Success && Pad.LastSlot == ESlot::Left && Pad.Last == L &&
		Play(B, Right) == Success && Pad.LastSlot == ESlot::Right && Pad.Last == R && Pad.Writes == 2);
	TestTrue(TEXT("One busy side prevents an entire pair"), Play(A, Both) == Busy && !Pad.PairWrites);
	TestTrue(TEXT("Stop both releases only the calling owner's slot"),
		Effects.StopTriggers(Pad, A, Both) == Success && Pad.Stops == 1 && Pad.LastSlot == ESlot::Left &&
		Effects.StopTriggers(Pad, A, Both) == Success && Pad.Stops == 1 && !Pad.PairWrites && Play(A, Right) == Busy);
	Pad.bCanWrite = false;
	TestTrue(TEXT("Device refusal leaves ownership intact"),
		Play(A, Both, 1) == DeviceError && Play(A, Right) == Busy && Pad.PairWrites == 1);
	Pad.bCanWrite = true;
	TestTrue(TEXT("Priority takeover, timer refresh and previous owner stop"),
		Play(A, Both, 1) == Success && Pad.LastLeft == L && Pad.LastRight == R && Pad.PairWrites == 2 &&
		Play(A, Both, 1, 3.) == Success && Effects.StopTriggers(Pad, B, Both) == Success && Pad.PairWrites == 2);
	Effects.Expire(Pad, 4.1);
	TestTrue(TEXT("Refresh kept both sides alive"), Play(B, Left, 1, 4.1) == Busy && Play(B, Right, 1, 4.1) == Busy);
	TestTrue(TEXT("Concurrent light"), Effects.Apply(Pad, {}, A, 10.f, 1, 4.1) == Success);
	Pad.bCanWrite = false;
	TestTrue(TEXT("Failed atomic stop retains both leases"), Effects.StopTriggers(Pad, A, Both) == DeviceError &&
		Play(B, Both, 1, 4.2) == Busy);
	Pad.bCanWrite = true;
	TestTrue(TEXT("Stop both atomically and preserve the light"), Effects.StopTriggers(Pad, A, Both) == Success &&
		Pad.PairWrites == 4 && Pad.LastLeft.Mode == ESonyPadTriggerMode::Off && Pad.LastRight.Mode == ESonyPadTriggerMode::Off &&
		Effects.Apply(Pad, {}, B, 1.f, 1, 4.3) == Busy && Pad.Stops == 1);
	TestTrue(TEXT("One side can expire after the other is stopped"), Play(B, Both, 0, 5.) == Success &&
		Effects.StopTriggers(Pad, B, Right) == Success && Pad.LastSlot == ESlot::Right);
	Effects.Expire(Pad, 8.);
	TestTrue(TEXT("Only L2 remained"), Pad.Stops == 3 && Pad.LastSlot == ESlot::Left);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackRoutingTest, "SonyGamepadFeatures.Feedback.Routing", Flags)
bool FFeedbackRoutingTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FTestPad Pad;
	FEffects Effects;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	auto& Trigger = Cue.TriggerEffect->Settings;
	Trigger.bSeparateRight = true;
	Trigger.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	Trigger.Duration = .4f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	auto& Audio = Cue.HapticEffect->Settings;
	Audio.Source = ESonyPadHapticSource::Wave;
	Audio.GripSamples = {1.f, -1.f, .5f, -.5f};
	Audio.SpeakerSamples = {1.f, .5f};
	Audio.Strength = Audio.SpeakerVolume = .5f;
	Cue.bLoopEffect = true;
	Cue.TriggerScale = Cue.GripScale = Cue.SpeakerScale = .5f;
	const auto Play = [&](UObject* Owner, FSonyPadFeedbackHandle& Out, int32 Priority = 0, double Now = 1.)
	{
		return Effects.PlayFeedback(Pad, Owner, FFeedbackRequest{Cue, .5f, .5f, .5f}, Out, Priority, Now);
	};
	FSonyPadFeedbackHandle First, Other;
	First.Id = FGuid::NewGuid();
	Pad.Caps.bAdaptiveTriggers = Pad.Caps.bWaveformHaptics = Pad.Caps.bSpeaker = true;
	TestTrue(TEXT("No separate audio fallback or partial trigger play"), Play(A, First) == Unsupported &&
		!First.Id.IsValid() && !Pad.PairWrites && !Pad.SynchronizedWrites);
	Pad.Caps.bSynchronizedAudio = true;
	Pad.Caps.bAdaptiveTriggers = false;
	TestTrue(TEXT("Missing adaptive triggers leaves both audio outputs untouched"), Play(A, First) == Unsupported &&
		!Pad.SynchronizedWrites && !Pad.Writes);
	Pad.Caps.bAdaptiveTriggers = true;
	TestTrue(TEXT("Preflight has no side effects"),
		Effects.CheckFeedback(Pad, A, FFeedbackRequest{Cue}, 0, 1.) == Success && !Pad.PairWrites && !Pad.SynchronizedWrites);
	Pad.bCanWrite = false;
	TestTrue(TEXT("Failed trigger report never queues audio"),
		Play(A, First) == DeviceError && !First.Id.IsValid() && !Pad.SynchronizedWrites);
	Pad.bCanWrite = true;
	if (!TestTrue(TEXT("One split report then a shared audio start"),
		Play(A, First) == Pending && First.Id.IsValid() && First.Audio.Layers.Num() == 1 &&
		Pad.Voice && Pad.Stream && Pad.PairWrites == 2 && Pad.SynchronizedWrites == 1 && !Pad.Writes &&
		Pad.LastLeft.Mode == ESonyPadTriggerMode::Feedback && Pad.LastLeft.Strength == 1 &&
		Pad.LastRight.Mode == ESonyPadTriggerMode::Weapon && Pad.LastRight.Strength == 2 &&
		Effects.IsFeedbackPlaying(A, First, 1.) && !Effects.IsFeedbackPlaying(B, First, 1.))) { return false; }
	float Mono[3]{}, Stereo[6]{};
	TestTrue(TEXT("Saved and live scales apply once with both voices starting at zero"),
		Pad.Voice->Render(Mono) == 3 && Pad.Stream->Render(Stereo) == 3 &&
		Mono[0] == .125f && Mono[1] == .0625f && Mono[2] == .125f &&
		Stereo[0] == .125f && Stereo[1] == -.125f && Stereo[4] == .125f);
	TestTrue(TEXT("Only the owner may stop. A busy trigger blocks the whole cue"),
		Effects.StopFeedback(Pad, B, First, 0.f) == StaleHandle && Play(B, Other) == Busy &&
		!Other.Id.IsValid() && Pad.PairWrites == 2 && Pad.SynchronizedWrites == 1 && !Pad.Stops);
	const auto OldSpeaker = Pad.Voice;
	const auto OldMixer = Pad.Stream;
	const auto OldLeft = Pad.LastLeft, OldRight = Pad.LastRight;
	Trigger.Effect.Preset = ESonyPadTriggerPreset::MachineGun;
	Trigger.RightEffect.Preset = ESonyPadTriggerPreset::Pulse;
	Pad.bRejectAudio = true;
	TestTrue(TEXT("Audio rejection restores both responses and all prior handles"),
		Play(B, Other, 1, 1.1) == DeviceError && !Other.Id.IsValid() && Other.Audio.Layers.IsEmpty() &&
		Pad.Voice == OldSpeaker && Pad.Stream == OldMixer && Pad.LastLeft == OldLeft && Pad.LastRight == OldRight &&
		Pad.PairWrites == 4 && Effects.IsFeedbackPlaying(A, First, 1.2));
	Pad.bRejectAudio = false;
	Effects.Expire(Pad, 1.5);
	TestTrue(TEXT("Restored trigger timer is preserved and the looping audio continues"),
		Pad.Stops == 2 && Effects.IsFeedbackPlaying(A, First, 1.5));
	TestTrue(TEXT("Audio conflict checked before either free trigger is written"),
		Play(B, Other, 0, 1.5) == Busy && Pad.PairWrites == 4 && Pad.SynchronizedWrites == 2);
	if (!TestTrue(TEXT("Same owner can replace its cue"), Play(A, Other, 0, 1.6) == Pending &&
		!Effects.IsFeedbackPlaying(A, First, 1.6) && Effects.StopFeedback(Pad, A, First, 0.f) == StaleHandle &&
		Effects.IsFeedbackPlaying(A, Other, 1.6))) { return false; }
	FSonyPadTriggerEffect Right{ESonyPadTriggerMode::Feedback, 1, 6, 7, 12};
	TestTrue(TEXT("Standalone R2 override survives a feedback stop, as does a later grip layer"),
		Effects.ApplyTriggers(Pad, {}, Right, A, 2.f, 0, 1.7, ESonyPadTriggerTarget::Right) == Success);
	FSonyPadGripLayerHandle Separate;
	TestTrue(TEXT("Additional layer shares the stream"),
		Effects.PlayLayer(Pad, A, {.1f, .1f}, {}, Separate, 1.7) == Pending);
	TestTrue(TEXT("Invalid fade cannot partially stop"),
		Effects.StopFeedback(Pad, A, Other, 6.f) == InvalidArgument && Pad.Stops == 2);
	TestTrue(TEXT("Release only this play's L2, grip and speaker"),
		Effects.StopFeedback(Pad, A, Other, 0.f) == Success && Pad.Stops == 4 && Pad.LastSlot == ESlot::Left &&
		!Effects.IsFeedbackPlaying(A, Other, 1.7) && Pad.Stream->IsPlaying(A, Separate) &&
		Effects.ApplyTriggers(Pad, {}, Right, B, 1.f, 0, 1.8, ESonyPadTriggerTarget::Right) == Busy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackMixTest, "SonyGamepadFeatures.Feedback.Mix", Flags)
bool FFeedbackMixTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FTestPad Pad;
	Pad.Caps.bWaveformHaptics = Pad.Caps.bAdaptiveTriggers = true;
	FEffects Effects;
	auto* Owner = NewObject<UInputAction>();
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Cue.HapticMix = NewObject<USonyPadHapticMix>();
	auto& Mix = *Cue.HapticMix;
	Mix.Layers.SetNum(2);
	auto& Row = Mix.Layers[1];
	Row.Grip.Source = ESonyPadHapticSource::Wave;
	Row.Grip.GripSamples = {.5f, .25f, .75f, .125f};
	Row.Grip.Strength = 1.f;
	Row.bSolo = Row.bLoop = true;
	Row.Timing.StartDelaySeconds = 2.f / 48000.f;
	Mix.Speaker.Samples = {.5f, .75f};
	Mix.Speaker.Volume = 1.f;
	Mix.Speaker.bLoop = true;
	Mix.Speaker.Timing = Row.Timing;
	FSonyPadFeedbackHandle Playback;
	const auto Start = [&]()
	{
		return Effects.PlayFeedback(Pad, Owner, FFeedbackRequest{Cue}, Playback, 1, 1.);
	};
	Pad.bRejectAudio = true;
	Mix.Speaker.bMute = true;
	TestTrue(TEXT("A refused grip start clears the newly written R2"),
		Start() == DeviceError && !Playback.Id.IsValid() && Pad.Stops == 1 && Pad.LastSlot == ESlot::Right);
	Pad.bRejectAudio = false;
	TestTrue(TEXT("Muted speaker needs only the grip route and a single trigger"),
		Start() == Pending && !Playback.Audio.SpeakerId.IsValid() && !Pad.PairWrites && !Pad.SynchronizedWrites &&
		Effects.StopFeedback(Pad, Owner, Playback, 0.f) == Success);
	Mix.Speaker.bMute = false;
	Pad.Caps.bSpeaker = Pad.Caps.bSynchronizedAudio = true;
	if (!TestTrue(TEXT("Preserve the mix's row indices and solo state"),
		Start() == Pending && Playback.Audio.SpeakerId.IsValid() && Playback.Audio.Layers.Num() == 2 &&
		!Playback.Audio.Layers[0].Id.IsValid() && Playback.Audio.Layers[1].Id.IsValid() && Pad.Stream && Pad.Voice))
	{
		return false;
	}
	float Mono[5]{}, Stereo[10]{};
	TestTrue(TEXT("Both lanes keep the same delay and repeat on the output clock"),
		Pad.Stream->Render(Stereo) == 5 && Pad.Voice->Render(Mono) == 5 &&
		Mono[0] == 0.f && Mono[1] == 0.f && Stereo[2] == 0.f &&
		Mono[2] == .5f && Stereo[4] == .5f && Mono[3] == .75f && Stereo[6] == .75f &&
		Mono[4] == .5f && Stereo[8] == .5f);
	TestTrue(TEXT("Trigger releases immediately during an audio fade"),
		Effects.StopFeedback(Pad, Owner, Playback, 2.f / 48000.f) == Success && Pad.LastSlot == ESlot::Right &&
		Effects.IsFeedbackPlaying(Owner, Playback, 1.1));
	(void)Pad.Stream->Render(Stereo);
	(void)Pad.Voice->Render(Mono);
	TestFalse(TEXT("The play is finished after the fade"), Effects.IsFeedbackPlaying(Owner, Playback, 1.2));
	Cue.GripScale = Cue.SpeakerScale = 0.f;
	TestTrue(TEXT("A trigger-only launch returns a stoppable success handle"),
		Start() == Success && Playback.Id.IsValid() && Effects.IsFeedbackPlaying(Owner, Playback, 1.) &&
		Playback.Audio.Layers.IsEmpty() && Effects.StopFeedback(Pad, Owner, Playback, 0.f) == Success);
	Cue.TriggerScale = 0.f;
	TestTrue(TEXT("All silent leaves no handle"), Start() == Success && !Playback.Id.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueRoutingTest, "SonyGamepadFeatures.Feedback.CueRouting", Flags)
bool FFeedbackCueRoutingTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	auto* Owner = NewObject<UInputAction>();
	FTestPad Pad;
	FEffects Effects;
	FSonyPadFeedbackSettings Cue;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.GripScale = 0.f;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Left;
	Cue.TriggerDurationSeconds = .5f;
	auto& Right = Cue.TriggerCues.AddDefaulted_GetRef();
	Right.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Right.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Right.DurationSeconds = .125f;
	Right.Mix.bSolo = true;
	FSonyPadFeedbackHandle Handle;
	const auto Play = [&]() { return Effects.PlayFeedback(Pad, Owner, FFeedbackRequest{Cue}, Handle, 1, 1.); };
	TestTrue(TEXT("A solo response still needs adaptive triggers"), !Cue.IsSilent() && Play() == Unsupported);
	Right.Mix.bMute = true;
	TestTrue(TEXT("Muted solo suppresses all trigger leases, even on a device with no trigger support"),
		Cue.IsSilent() && Play() == Success && !Handle.Id.IsValid() && !Pad.Writes && !Pad.PairWrites);
	Pad.Caps.bAdaptiveTriggers = true;
	Right.Mix.bMute = false;
	TestTrue(TEXT("Only the solo side is sent and the longer filtered cue cannot extend playback"),
		Play() == Success && Pad.Writes == 1 && Pad.LastSlot == ESlot::Right &&
		!Effects.TriggerLease(false).Active() && Effects.IsFeedbackPlaying(Owner, Handle, 1.1) &&
		!Effects.IsFeedbackPlaying(Owner, Handle, 1.2));
	Effects.Stop(Pad);
	Cue.FirstCueMix.bSolo = true;
	TestTrue(TEXT("Two solos start together"), Play() == Success && Pad.PairWrites == 1);
	Effects.Stop(Pad);
	Cue.FirstCueMix.bMute = true;
	Right.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Left;
	TestTrue(TEXT("A muted overlapping cue is skipped"), Cue.IsValid());
	Cue.FirstCueMix.bMute = false;
	TestTrue(TEXT("Two enabled cues on the same side still conflict"), !Cue.IsValid());
	Cue.FirstCueMix.bMute = Right.Mix.bMute = true;
	Cue.GripScale = 1.f;
	Cue.HapticEffect->Settings.SpeakerSamples = {.2f};
	const FFeedbackRequest Audio{Cue};
	TestTrue(TEXT("Grip and speaker tracks survive a silent trigger mix"),
		Audio.bValid && !Cue.IsSilent() && Audio.Timeline.GripEnd && Audio.Timeline.Speaker.End &&
		Audio.Timeline.Side[0].IsEmpty() && Audio.Timeline.Side[1].IsEmpty());
	Right.StrengthScale = -1.f;
	TestTrue(TEXT("Mute cannot hide an invalid strength"), !Cue.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackSequenceTest, "SonyGamepadFeatures.Feedback.Sequence", Flags)
bool FFeedbackSequenceTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	using enum ESonyPadTriggerTarget;
	auto* Owner = NewObject<UInputAction>();
	auto* Other = NewObject<UInputAction>();
	FTestPad Pad;
	Pad.Caps.bAdaptiveTriggers = true;
	FEffects Effects;
	FSonyPadFeedbackSettings Cue;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.GripScale = 0.f;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Target = Left;
	Cue.TriggerDelaySeconds = .1f;
	Cue.TriggerDurationSeconds = .1f;
	auto& Extra = Cue.TriggerCues.AddDefaulted_GetRef();
	Extra.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Extra.TriggerEffect->Settings.Target = Right;
	Extra.TriggerEffect->Settings.Effect.Preset = ESonyPadTriggerPreset::Rifle;
	Extra.StartSeconds = .15f;
	Extra.DurationSeconds = .1f;
	Extra.StrengthScale = .5f;
	auto& Last = Cue.TriggerCues.AddDefaulted_GetRef();
	Last.TriggerEffect = Cue.TriggerEffect;
	Last.StartSeconds = .4f;
	Last.DurationSeconds = .2f;
	FSonyPadFeedbackHandle Handle, Blocked;
	const auto Play = [&](double Now, float Start = 0.f)
	{
		return Effects.PlayFeedback(Pad, Owner, FFeedbackRequest{Cue, 1.f, 1.f, 1.f, Start}, Handle, 1, Now);
	};
	if (!TestTrue(TEXT("Gaps belong to the sequence without an early trigger report"),
		Play(1.) == Success && !Pad.Writes && !Pad.PairWrites && Effects.IsFeedbackPlaying(Owner, Handle, 1.05) &&
		Effects.PlayFeedback(Pad, Other, FFeedbackRequest{Cue}, Blocked, 1, 1.05) == Busy)) { return false; }
	Effects.Expire(Pad, 1.12);
	TestTrue(TEXT("L2 first"), Pad.Writes == 1 && Pad.LastSlot == ESlot::Left);
	Effects.Expire(Pad, 1.18);
	TestTrue(TEXT("R2 overlaps L2 and uses its own gain"), Pad.Writes == 2 && Pad.LastSlot == ESlot::Right &&
		Pad.Last.Mode == ESonyPadTriggerMode::Weapon && Pad.Last.Strength == 4);
	Effects.Expire(Pad, 1.22);
	TestTrue(TEXT("Left ends while right continues"), Pad.Stops == 1 && Pad.LastSlot == ESlot::Left);
	Effects.Expire(Pad, 1.3);
	TestTrue(TEXT("Silent interval still stoppable"), Pad.Stops == 2 && Effects.IsFeedbackPlaying(Owner, Handle, 1.32));
	const FSonyPadTriggerEffect Override{ESonyPadTriggerMode::Feedback, 1, 6, 7, 12};
	TestTrue(TEXT("Higher priority can replace a reserved lane"),
		Effects.ApplyTriggers(Pad, Override, {}, Other, 1.f, 2, 1.33, Left) == Success);
	Effects.Expire(Pad, 1.5);
	TestTrue(TEXT("The displaced cue cannot return or stop its replacement"),
		Pad.Writes == 3 && Pad.Last == Override && Effects.StopFeedback(Pad, Owner, Handle, 0.f) == StaleHandle);
	Effects.Stop(Pad);
	const int32 Before = Pad.Writes;
	TestTrue(TEXT("Start in the gap after R2"), Play(3., .3f) == Success && Pad.Writes == Before);
	Effects.Expire(Pad, 3.13);
	TestTrue(TEXT("Enter only the remaining L2"), Pad.Writes == Before + 1 && Pad.LastSlot == ESlot::Left);
	Effects.Expire(Pad, 3.32);
	TestFalse(TEXT("Time beyond the final cue"), Effects.IsFeedbackPlaying(Owner, Handle, 3.32));
	TestTrue(TEXT("A seek at the end is invalid"), Play(4., .6f) == InvalidArgument);
	TestTrue(TEXT("Launch between cues"), Play(5., .3f) == Success);
	Pad.bCanWrite = false;
	Effects.Expire(Pad, 5.15);
	TestFalse(TEXT("A delayed refusal drops the reservation"), Effects.IsFeedbackPlaying(Owner, Handle, 5.16));
	Pad.bCanWrite = true;
	TestTrue(TEXT("Start and immediately stop a pending play"), Play(6.) == Success &&
		Effects.StopFeedback(Pad, Owner, Handle, 0.f) == Success);
	TestEqual(TEXT("Canceling two silent reservations requires no device write"), Pad.PairWrites, 0);
	const auto Writes = Pad.Writes;
	Effects.Expire(Pad, 6.45);
	TestEqual(TEXT("No late cue after stop"), Pad.Writes, Writes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackTransportTest, "SonyGamepadFeatures.Feedback.Transport", Flags)
bool FFeedbackTransportTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	using enum EFeedbackControl;
	auto* Owner = NewObject<UInputAction>();
	auto* Other = NewObject<UInputAction>();
	FTestPad Pad;
	Pad.Caps.bAdaptiveTriggers = Pad.Caps.bWaveformHaptics = Pad.Caps.bSpeaker = Pad.Caps.bSynchronizedAudio = true;
	FEffects Effects;
	FSonyPadFeedbackSettings Cue;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerDelaySeconds = 3.f / 48000.f;
	Cue.TriggerDurationSeconds = .2f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.AudioDelaySeconds = 2.f / 48000.f;
	Cue.bLoopEffect = true;
	auto& Audio = Cue.HapticEffect->Settings;
	Audio.Source = ESonyPadHapticSource::Wave;
	Audio.Strength = Audio.SpeakerVolume = 1.f;
	Audio.GripSamples = {1.f, -1.f, .5f, -.5f, .25f, -.25f};
	Audio.SpeakerSamples = {1.f, .5f, .25f};
	Audio.GripLoop = Audio.SpeakerLoop = {1, 3};
	FSonyPadFeedbackHandle Handle;
	if (!TestTrue(TEXT("One scheduled play without a premature trigger write"),
		Effects.PlayFeedback(Pad, Owner, FFeedbackRequest{Cue}, Handle, 0, 1.) == Pending &&
		Pad.Voice && Pad.Stream && !Pad.PairWrites)) { return false; }
	const auto Original = Handle;
	float Mono[4]{}, Stereo[8]{};
	TestTrue(TEXT("Both devices see the exact same leading silence"), Pad.Voice->Render(Mono) == 4 &&
		Pad.Stream->Render(Stereo) == 4 && Mono[0] == 0.f && Stereo[2] == 0.f && Mono[2] == 1.f &&
		Stereo[4] == 1.f && Mono[3] == .5f && Stereo[6] == .5f);
	Effects.Expire(Pad, 1.01);
	TestEqual(TEXT("Both triggers are scheduled off the audio cursor"), Pad.PairWrites, 1);
	const auto Move = [&](EFeedbackControl Action, float Seconds = 0.f)
	{
		return Effects.ControlFeedback(Pad, Owner, Handle, Action, 1.02, Seconds);
	};
	float Position = -1.f;
	bool bPaused = false;
	TestTrue(TEXT("Pause releases hardware and freezes the shared position"),
		Effects.ControlFeedback(Pad, Other, Handle, Pause, 1.01) == StaleHandle &&
		Move(Pause) == Success && Pad.PairWrites == 2 && Pad.Stops == 2 &&
		!Effects.IsFeedbackPlaying(Owner, Handle, 1.1) &&
		Effects.FeedbackPosition(Owner, Handle, 10., Position, bPaused) == Success && bPaused &&
		FFeedbackTimeline::Frames(Position) == 4);
	TestTrue(TEXT("Seek while paused is silent and validates input"),
		Move(Seek, -1.f) == InvalidArgument && Move(Seek, std::numeric_limits<float>::quiet_NaN()) == InvalidArgument &&
		Move(Seek, 8.f / 48000.f) == Success && Pad.PairWrites == 2 && Pad.SynchronizedWrites == 1);
	const FSonyPadTriggerEffect Override{ESonyPadTriggerMode::Feedback, 1, 6, 7, 12};
	TestTrue(TEXT("Resume respects new owners and preserves the paused cursor"),
		Effects.ApplyTriggers(Pad, Override, {}, Other, 2.f, 1, 1.01, ESonyPadTriggerTarget::Left) == Success &&
		Move(Resume) == Busy && Effects.FeedbackPosition(Owner, Handle, 1.02, Position, bPaused) == Success &&
		bPaused && FFeedbackTimeline::Frames(Position) == 8);
	Effects.Stop(Pad, Other);
	Audio.GripSamples.Reset();
	Audio.SpeakerSamples.Reset();
	TestTrue(TEXT("Resume restores active triggers and the same embedded loop frames from the snapshot"),
		Move(Resume) == Pending && Pad.PairWrites == 3 && Pad.SynchronizedWrites == 2 &&
		Pad.Voice->Render(Mono) == 4 && Pad.Stream->Render(Stereo) == 4 && Mono[0] == .25f && Mono[1] == .5f &&
		Stereo[0] == .25f && Stereo[2] == .5f && Effects.GetMixSpeaker(Owner, Original.Audio.SpeakerId) &&
		Pad.Stream->AnyPlaying(Owner, Original.Audio.Layers));
	Pad.bRejectAudio = true;
	TestTrue(TEXT("Rejected live seek restores the active response"), Move(Seek) == DeviceError &&
		Pad.LastLeft.Mode == ESonyPadTriggerMode::Feedback && Effects.IsFeedbackPlaying(Owner, Original, 1.02));
	Pad.bRejectAudio = false;
	TestTrue(TEXT("Seek to zero restores silence on all tracks"), Move(Seek) == Pending &&
		Pad.LastLeft.Mode == ESonyPadTriggerMode::Off && Pad.Stream->Render(Stereo) == 4 &&
		Pad.Voice->Render(Mono) == 4 && Mono[0] == 0.f && Stereo[0] == 0.f && Mono[2] == 1.f);
	Effects.Expire(Pad, 1.03);
	Pad.bCanWrite = false;
	const auto Stops = Pad.Stops;
	TestTrue(TEXT("A refused paired pause leaves audio and trigger playback intact"),
		Move(Pause) == DeviceError && Pad.Stops == Stops && Pad.Voice->Playing() && Pad.Stream->AnyPlaying(Owner, Handle.Audio.Layers));
	Pad.bCanWrite = true;
	TestTrue(TEXT("Live grip gain, pan and speaker scale survive pause and resume"),
		Pad.Stream->UpdateLayers(Owner, Handle.Audio.Layers, .5f, .5f, 0.f) == Success &&
		Pad.Voice->SetScale(.5f, 0.f) && Move(Pause) == Success && Move(Resume) == Pending &&
		Pad.Stream->Render(Stereo) == 4 && Pad.Voice->Render(Mono) == 4 &&
		Stereo[0] == .0625f && Stereo[1] == -.125f && Mono[0] == .125f);
	TestTrue(TEXT("A paused stop retires the handle"), Move(Pause) == Success &&
		Effects.StopFeedback(Pad, Owner, Original, .1f) == Success && Move(Resume) == StaleHandle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripLayerRoutingTest, "SonyGamepadFeatures.Haptics.LayerRouting", Flags)
bool FGripLayerRoutingTest::RunTest(const FString&)
{
	FTestPad Pad;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	FEffects Effects;
	FSonyPadGripLayerHandle First, Second, Other;
	FGripLayerParams Params;
	Params.bLoop = true;
	const auto Start = [&](UObject* Owner, FSonyPadGripLayerHandle& Layer)
	{
		return Effects.PlayLayer(Pad, Owner, {.3f, .2f}, Params, Layer, 1.);
	};
	TestTrue(TEXT("Unsupported without grip route"), Start(A, First) == ESonyPadResult::Unsupported && !Pad.Writes);
	Pad.Caps.bSpeaker = Pad.Caps.bSynchronizedAudio = Pad.Caps.bWaveformHaptics = true;
	Pad.bCanWrite = false;
	TestTrue(TEXT("Backend rejection leaves no layer"), Start(A, First) == ESonyPadResult::DeviceError &&
		!First.Id.IsValid() && !Effects.GetGripMix());
	Pad.bCanWrite = true;
	if (!TestTrue(TEXT("Multiple calls use one transport stream"), Start(A, First) == ESonyPadResult::Pending &&
		Start(A, Second) == ESonyPadResult::Pending && Start(B, Other) == ESonyPadResult::Pending &&
		Pad.Writes == 2 && Pad.Stream && Pad.Stream.Get() == Effects.GetGripMix()))
	{
		return false;
	}
	Effects.Expire(Pad, 120.);
	TestTrue(TEXT("Loops outlive ordinary slot leases"), Pad.Stops == 0 && Pad.Stream->IsPlaying(A, First));
	const float Wave[]{.1f, .2f};
	TestTrue(TEXT("An exclusive call cannot displace another owner's equal priority layer"),
		Effects.PlayGrips(Pad, Wave, A, 0, 120.) == ESonyPadResult::Busy &&
		Effects.PlaySynchronized(Pad, Wave, Wave, B, 0, 120.) == ESonyPadResult::Busy && !Pad.SynchronizedWrites);
	TestTrue(TEXT("Single-layer stop leaves the other two alive"),
		Effects.StopLayer(Pad, A, First, 0.f) == ESonyPadResult::Success && !Pad.Stream->IsPlaying(A, First) &&
		Pad.Stream->IsPlaying(A, Second) && Pad.Stream->IsPlaying(B, Other) && !Pad.Stops);
	Effects.StopSlot(Pad, ESlot::Haptics, A);
	TestTrue(TEXT("Owner stop leaves the other owner playing"), !Pad.Stream->IsPlaying(A, Second) &&
		Pad.Stream->IsPlaying(B, Other) && !Pad.Stops);
	Effects.Stop(Pad, B);
	TestTrue(TEXT("Last owner releases transport"), Pad.Stops == 1 && !Effects.GetGripMix());
	TestTrue(TEXT("Exclusive priority protects existing clip"), Effects.PlayGrips(Pad, Wave, A, 1, 1.) ==
		ESonyPadResult::Pending && Start(B, Other) == ESonyPadResult::Busy);
	Params.Priority = 2;
	TestTrue(TEXT("Explicit higher priority takes the grip route"), Start(B, Other) == ESonyPadResult::Pending);
	Pad.bCanWrite = false;
	TestTrue(TEXT("Failed takeover leaves existing layer controllable"),
		Effects.PlaySynchronized(Pad, Wave, Wave, A, 3, 1.) == ESonyPadResult::DeviceError &&
		Effects.GetGripMix() && Pad.Stream->IsPlaying(B, Other));
	Pad.bCanWrite = true;
	TestTrue(TEXT("Successful takeover invalidates previous handle"),
		Effects.PlaySynchronized(Pad, Wave, Wave, A, 3, 1.) == ESonyPadResult::Pending &&
		Effects.StopLayer(Pad, B, Other, 0.f) == ESonyPadResult::StaleHandle);
	Effects.Stop(Pad);
	TestTrue(TEXT("Loop starts again"), Start(A, First) == ESonyPadResult::Pending);
	Pad.Caps.bWaveformHaptics = false;
	Effects.Expire(Pad, 2.);
	TestNull(TEXT("Route loss clears the mix"), Effects.GetGripMix());
	Pad.Caps.bWaveformHaptics = true;
	TestTrue(TEXT("Reconnect has a fresh layer"), Start(A, Second) == ESonyPadResult::Pending && Second != First);
	Pad.bGripsDone = true;
	Effects.Expire(Pad, 3.);
	TestNull(TEXT("Transport completion clears handles"), Effects.GetGripMix());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHapticMixRoutingTest, "SonyGamepadFeatures.Haptics.MixRouting", Flags)
bool FHapticMixRoutingTest::RunTest(const FString&)
{
	FTestPad Pad;
	FEffects Effects;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	auto* Asset = NewObject<USonyPadHapticMix>();
	Asset->Layers.SetNum(5);
	for (auto& Row : Asset->Layers)
	{
		Row.Grip.Source = ESonyPadHapticSource::Wave;
		Row.Grip.GripSamples = {1.f, 1.f};
		Row.Grip.Strength = .5f;
		Row.bSolo = true;
	}
	Asset->Layers[0].Grip.Pan = -1.f;
	Asset->Layers[0].bLoop = true;
	Asset->Layers[1].bMute = true;
	Asset->Layers[2].Grip.Pan = 1.f;
	Asset->Layers[2].Grip.Strength = .25f;
	Asset->Layers[3].bSolo = false;
	Asset->Layers[4].Grip.Strength = 0.f;
	FSonyPadHapticMixHandle First, Second;
	const auto Start = [&](FSonyPadHapticMixHandle& Out)
	{
		return Effects.PlayMix(Pad, A, *Asset, Out, .5f, 0.f, 0.f, 10.);
	};
	TestTrue(TEXT("No waveform route"), Start(First) == ESonyPadResult::Unsupported && Pad.Writes == 0);
	Pad.Caps.bWaveformHaptics = true;
	Pad.bCanWrite = false;
	TestTrue(TEXT("Transport failure publishes no handles"), Start(First) == ESonyPadResult::DeviceError &&
		First.Layers.IsEmpty() && !Effects.GetGripMix());
	Pad.bCanWrite = true;
	if (!TestTrue(TEXT("Two enabled voices in one submission, preserving asset order"), Start(First) == ESonyPadResult::Pending &&
		Pad.Stream && Pad.Writes == 2 && First.Layers.Num() == 5 && First.Layers[0].Id.IsValid() &&
		!First.Layers[1].Id.IsValid() && First.Layers[2].Id.IsValid() && !First.Layers[3].Id.IsValid() &&
		!First.Layers[4].Id.IsValid())) { return false; }
	float Block[4]{};
	TestTrue(TEXT("Both start at frame zero, only the loop remains on frame one"), Pad.Stream->Render(Block) == 2 &&
		Block[0] == .25f && Block[1] == .125f && Block[2] == .25f && Block[3] == 0.f &&
		!Pad.Stream->IsPlaying(A, First.Layers[2]) && Pad.Stream->AnyPlaying(A, First.Layers));
	TestTrue(TEXT("Foreign controls are stale"), !Pad.Stream->AnyPlaying(B, First.Layers) &&
		Pad.Stream->UpdateLayers(B, First.Layers, 1.f, 1.f, 0.f) == ESonyPadResult::StaleHandle &&
		Effects.StopLayers(Pad, B, First.Layers, 0.f) == ESonyPadResult::StaleHandle);
	TestTrue(TEXT("Update relative to the original mix, no replay of the impact"),
		Pad.Stream->UpdateLayers(A, First.Layers, 1.f, .5f, 0.f) == ESonyPadResult::Success &&
		Pad.Stream->Render(Block) == 2 && Block[0] == .5f && Block[1] == .25f && Block[3] == .25f);
	if (!TestTrue(TEXT("Playing twice yields independent handles on one device stream"),
		Start(Second) == ESonyPadResult::Pending && Pad.Writes == 2 && First != Second &&
		Pad.Stream->Render(Block) == 2 && Block[0] == .75f && Block[1] == .375f && Block[3] == .25f)) { return false; }
	TestTrue(TEXT("Fade only the first instance"), Effects.StopLayers(Pad, A, First.Layers, 2.f / 48000.f) ==
		ESonyPadResult::Success && Pad.Stream->AnyPlaying(A, First.Layers) && Pad.Stream->Render(Block) == 2 &&
		Block[0] == .5f && Block[2] == .25f && !Pad.Stream->AnyPlaying(A, First.Layers) &&
		Pad.Stream->AnyPlaying(A, Second.Layers) && !Pad.Stops);
	TestTrue(TEXT("Immediate final stop releases the device"), Effects.StopLayers(Pad, A, Second.Layers, 0.f) ==
		ESonyPadResult::Success && Pad.Stops == 1 && !Effects.GetGripMix());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixSequenceTest, "SonyGamepadFeatures.Haptics.MixSequence", Flags)
bool FMixSequenceTest::RunTest(const FString&)
{
	FTestPad Pad;
	Pad.Caps.bWaveformHaptics = true;
	FEffects Effects;
	auto* Owner = NewObject<UInputAction>();
	auto* Asset = NewObject<USonyPadHapticMix>();
	Asset->Layers.SetNum(2);
	constexpr float Frame = 1.f / 48000.f;
	for (auto& Row : Asset->Layers)
	{
		Row.Grip.Source = ESonyPadHapticSource::Wave;
		Row.Grip.GripSamples = {.5f, .5f};
		Row.Grip.Strength = 1.f;
		Row.bLoop = true;
		Row.Timing.DurationSeconds = 4 * Frame;
	}
	Asset->Layers[0].Grip.Pan = -1.f;
	Asset->Layers[0].Timing.FadeOutSeconds = 2 * Frame;
	Asset->Layers[1].Grip.Pan = 1.f;
	Asset->Layers[1].Timing.StartDelaySeconds = 4 * Frame;
	Asset->Layers[1].Timing.FadeInSeconds = 2 * Frame;
	FSonyPadHapticMixHandle First, Second;
	const auto Play = [&](FSonyPadHapticMixHandle& Out)
	{
		return Effects.PlayMix(Pad, Owner, *Asset, Out, 1.f, 0.f, 0.f, 10.);
	};
	float Out[8]{};
	if (!TestTrue(TEXT("Playback reserves both rows immediately"), Play(First) == ESonyPadResult::Pending &&
		First.Layers.Num() == 2 && Pad.Stream && Pad.Stream->IsPlaying(Owner, First.Layers[1]))) { return false; }
	TestTrue(TEXT("Only the left plays until the right is due"), Pad.Stream->Render(Out) == 4 &&
		Out[0] == .5f && Out[4] == .25f && !Out[6] && !Out[7] && !Pad.Stream->IsPlaying(Owner, First.Layers[0]) &&
		Pad.Stream->AnyPlaying(Owner, First.Layers));
	TestTrue(TEXT("Later plays use independent, relative starts without reopening the stream"),
		Play(Second) == ESonyPadResult::Pending && Pad.Writes == 1 && Pad.Stream->Render(Out) == 4 &&
		Out[0] == .5f && Out[1] == .25f && Out[4] == .25f && Out[5] == .5f &&
		!Pad.Stream->AnyPlaying(Owner, First.Layers) && Pad.Stream->AnyPlaying(Owner, Second.Layers));
	TestTrue(TEXT("Stop Mix cancels a scheduled row before it produces output"),
		Effects.StopMix(Pad, Owner, Second, .1f) == ESonyPadResult::Success &&
		!Pad.Stream->AnyPlaying(Owner, Second.Layers) && Pad.Stream->Render(Out) == 4 && !Out[1]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixSpeakerRoutingTest, "SonyGamepadFeatures.Haptics.MixSpeakerRouting", Flags)
bool FMixSpeakerRoutingTest::RunTest(const FString&)
{
	FTestPad Pad;
	FEffects Effects;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	auto* Asset = NewObject<USonyPadHapticMix>();
	auto& Row = Asset->Layers.AddDefaulted_GetRef();
	Row.Grip.Source = ESonyPadHapticSource::Wave;
	Row.Grip.GripSamples = {1.f, 0.f};
	Row.Grip.Strength = .5f;
	Row.bLoop = true;
	Asset->Speaker.Samples = {1.f, -.5f};
	const auto Play = [&](UObject* Owner, FSonyPadHapticMixHandle& Out, int32 Priority)
	{
		return Effects.PlayMix(Pad, Owner, *Asset, Out, .5f, 0.f, 0.f, 10.,
			FMixSpeaker::Create(Asset->Speaker.Samples, .5f, true, .5f), Priority);
	};
	FSonyPadHapticMixHandle First, Next;
	Pad.Caps.bWaveformHaptics = Pad.Caps.bSpeaker = true;
	TestTrue(TEXT("Require a common clock"), Play(A, First, 1) == ESonyPadResult::Unsupported && !Pad.SynchronizedWrites);
	Pad.Caps.bSynchronizedAudio = true;
	if (!TestTrue(TEXT("One submission publishes both handles"), Play(A, First, 1) == ESonyPadResult::Pending &&
		!Pad.Writes && Pad.SynchronizedWrites == 1 && Pad.Voice && Pad.Stream &&
		First.SpeakerId == Pad.Voice->GetId() && Pad.Stream->AnyPlaying(A, First.Layers))) { return false; }
	float Audio[3]{};
	float Grips[6]{};
	TestTrue(TEXT("Apply both authored levels once and loop across the pull"),
		Pad.Voice->Render(Audio) == 3 && Audio[0] == .25f && Audio[1] == -.125f && Audio[2] == .25f &&
		Pad.Stream->Render(Grips) == 3 && Grips[0] == .25f && Grips[4] == .25f);
	Effects.Expire(Pad, 120.);
	TestTrue(TEXT("Only the owner can control the pair"), !Effects.GetMixSpeaker(B, First.SpeakerId) &&
		Effects.StopMix(Pad, B, First, 0.f) == ESonyPadResult::StaleHandle &&
		Play(B, Next, 1) == ESonyPadResult::Busy && Pad.SynchronizedWrites == 1);
	Pad.bCanWrite = false;
	TestTrue(TEXT("Failed replacement leaves both lanes intact"), Play(B, Next, 2) == ESonyPadResult::DeviceError &&
		Next.Layers.IsEmpty() && !Next.SpeakerId.IsValid() && Pad.Stream->AnyPlaying(A, First.Layers) &&
		Effects.GetMixSpeaker(A, First.SpeakerId) == Pad.Voice.Get());
	Pad.bCanWrite = true;
	TestTrue(TEXT("Old handle cannot stop a newer mix by the same owner"), Play(A, Next, 1) == ESonyPadResult::Pending &&
		Effects.StopMix(Pad, A, First, 0.f) == ESonyPadResult::StaleHandle &&
		!Effects.GetMixSpeaker(A, First.SpeakerId) && Effects.GetMixSpeaker(A, Next.SpeakerId) == Pad.Voice.Get());
	TestTrue(TEXT("Muting keeps the cue in time and restores relative volume"), Pad.Voice->SetScale(0.f, 0.f) &&
		Pad.Voice->Render(Audio) == 3 && !Audio[0] && !Audio[2] && Pad.Voice->SetScale(.5f, 0.f) &&
		Pad.Voice->Render(Audio) == 3 && Audio[0] == -.125f);
	Pad.bGripsDone = true;
	Effects.Expire(Pad, 125.);
	TestTrue(TEXT("Speaker can fade after grip completion"), !Effects.GetGripMix() &&
		Effects.StopMix(Pad, A, Next, 2.f / 48000.f) == ESonyPadResult::Success &&
		!Pad.Voice->SetScale(.5f, 0.f) && Pad.Voice->Render(Audio) == 2 && Audio[0] == .125f &&
		!Audio[1] && !Audio[2] && !Pad.Voice->Playing());
	Pad.bGripsDone = false;
	TestTrue(TEXT("Restart together"), Play(A, Next, 1) == ESonyPadResult::Pending);
	Pad.Caps.bSpeaker = false;
	Effects.Expire(Pad, 130.);
	TestTrue(TEXT("Route loss releases only the speaker"), !Effects.GetMixSpeaker(A, Next.SpeakerId) &&
		Pad.Stream->AnyPlaying(A, Next.Layers) && Effects.StopMix(Pad, A, Next, 0.f) == ESonyPadResult::Success &&
		!Effects.GetGripMix());
	Pad.Caps.bSpeaker = true;
	FSonyPadHapticMixHandle Overlay;
	TestTrue(TEXT("Grip-only mix can join and survive a paired stop"), Play(A, Next, 1) == ESonyPadResult::Pending &&
		Effects.PlayMix(Pad, B, *Asset, Overlay, 1.f, 0.f, 0.f, 131.) == ESonyPadResult::Pending &&
		!Overlay.SpeakerId.IsValid() && Effects.StopMix(Pad, A, Next, 0.f) == ESonyPadResult::Success &&
		!Effects.GetMixSpeaker(A, Next.SpeakerId) && Pad.Stream->AnyPlaying(B, Overlay.Layers));
	Effects.Stop(Pad, B);
	Row.bMute = true;
	TestTrue(TEXT("A speaker can play over muted rows"), Play(A, Next, 1) == ESonyPadResult::Pending &&
		Next.SpeakerId.IsValid() && !Pad.Stream->HasLayers() && !Next.Layers[0].Id.IsValid());
	const int32 Before = Pad.Stops;
	A->MarkAsGarbage();
	Effects.Expire(Pad, 135.);
	TestTrue(TEXT("Owner destruction releases the remaining loop"), Pad.Stops == Before + 1 &&
		!Effects.GetMixSpeaker(nullptr, Next.SpeakerId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHapticMixCapacityTest, "SonyGamepadFeatures.Haptics.MixCapacity", Flags)
bool FHapticMixCapacityTest::RunTest(const FString&)
{
	FTestPad Pad;
	Pad.Caps.bWaveformHaptics = true;
	FEffects Effects;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	auto* Asset = NewObject<USonyPadHapticMix>();
	Asset->Layers.SetNum(2);
	Asset->Layers[0].Priority = 1;
	FSonyPadHapticMixHandle Playback;
	const auto Start = [&]() { return Effects.PlayMix(Pad, A, *Asset, Playback, 1.f, 0.f, 0.f, 1.); };
	const float Wave[]{.1f, .1f};
	TestTrue(TEXT("Every participating row must beat another owner's exclusive lease"),
		Effects.PlayGrips(Pad, Wave, B, 0, 1.) == ESonyPadResult::Pending && Start() == ESonyPadResult::Busy &&
		Playback.Layers.IsEmpty() && Pad.Writes == 1);
	FGripLayerParams Params;
	Params.bLoop = true;
	FSonyPadGripLayerHandle Original[FGripMixer::MaxLayers];
	for (auto& Voice : Original)
	{
		if (!TestTrue(TEXT("Fill the mixer"), Effects.PlayLayer(Pad, B, {.1f, .1f}, Params, Voice, 1.) ==
			ESonyPadResult::Pending)) { return false; }
	}
	TestTrue(TEXT("A single blocked row rejects the entire batch"), Start() == ESonyPadResult::Busy &&
		Playback.Layers.IsEmpty() && Pad.Writes == 2 && !Pad.Stops);
	for (const auto& Voice : Original) { TestTrue(TEXT("Existing layer kept"), Pad.Stream->IsPlaying(B, Voice)); }
	Asset->Layers[1].Priority = 2;
	TestTrue(TEXT("Two eligible voices replace the oldest two at once"), Start() == ESonyPadResult::Pending &&
		Playback.Layers.Num() == 2 && !Pad.Stream->IsPlaying(B, Original[0]) && !Pad.Stream->IsPlaying(B, Original[1]) &&
		Pad.Stream->IsPlaying(B, Original[2]) && Pad.Stream->IsPlaying(A, Playback.Layers[0]) &&
		Pad.Stream->IsPlaying(A, Playback.Layers[1]) && Pad.Writes == 2);
	Effects.Stop(Pad, A);
	TestTrue(TEXT("Owner cleanup leaves other voices running"), !Pad.Stream->AnyPlaying(A, Playback.Layers) &&
		Pad.Stream->IsPlaying(B, Original[2]) && !Pad.Stops);
	Effects.Stop(Pad);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSynchronizedRoutingTest, "SonyGamepadFeatures.Haptics.SynchronizedRouting", Flags)
bool FSynchronizedRoutingTest::RunTest(const FString&)
{
	FTestPad Pad;
	Pad.Caps.bSpeaker = Pad.Caps.bWaveformHaptics = true;
	FEffects Effects;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	const TArray<float> Mono{.25f, .1f, 0.f};
	const TArray<float> Stereo{.5f, -.25f};
	const auto Play = [&](UObject* Owner, int32 Priority)
	{
		return Effects.PlaySynchronized(Pad, Mono, Stereo, Owner, Priority, 1.);
	};
	TestTrue(TEXT("Two independent routes cannot guarantee sync"), Play(A, 0) == ESonyPadResult::Unsupported);
	Pad.Caps.bSynchronizedAudio = true;
	TestTrue(TEXT("Invalid pair never reaches transport"), Effects.PlaySynchronized(Pad, Mono, Mono, A, 0, 1.) ==
		ESonyPadResult::InvalidArgument && Play(nullptr, 1) == ESonyPadResult::InvalidArgument && !Pad.SynchronizedWrites);
	FOutput Speaker;
	Speaker.Slot = ESlot::Speaker;
	Speaker.Samples = Mono;
	TestTrue(TEXT("Reserve speaker only"), Effects.Apply(Pad, Speaker, A, 2.f, 5, 1.) == ESonyPadResult::Pending);
	TestTrue(TEXT("Busy speaker blocks both"), Play(B, 5) == ESonyPadResult::Busy && Pad.SynchronizedWrites == 0);
	TestTrue(TEXT("No leaked grip lease"), Effects.PlayGrips(Pad, Stereo, B, 0, 1.) == ESonyPadResult::Pending);
	TestTrue(TEXT("Busy grips block both"), Play(A, 0) == ESonyPadResult::Busy && !Pad.SynchronizedWrites);
	Pad.bCanWrite = false;
	TestTrue(TEXT("Failed submission preserves old owners"), Play(A, 6) == ESonyPadResult::DeviceError &&
		Play(A, 0) == ESonyPadResult::Busy && Play(B, 5) == ESonyPadResult::Busy);
	Pad.bCanWrite = true;
	TestTrue(TEXT("One backend call takes both slots with unequal lengths"), Play(A, 6) == ESonyPadResult::Pending &&
		Pad.SynchronizedWrites == 2 && Pad.Writes == 2 && Pad.MonoSamples == Mono && Pad.GripSamples == Stereo);
	Effects.Stop(Pad, B);
	TestTrue(TEXT("Other owner cannot cancel either track"), !Pad.Stops);
	Effects.StopSlot(Pad, ESlot::Haptics, A);
	TestTrue(TEXT("Grip stop leaves speaker alone"), Pad.Stops == 1 && Play(B, 6) == ESonyPadResult::Busy);
	Effects.Expire(Pad, 1.6);
	TestTrue(TEXT("Expiry releases remaining track"), Pad.Stops == 2 && Play(B, 0) == ESonyPadResult::Pending);
	Effects.Stop(Pad, B);
	TestEqual(TEXT("Owner cancellation stops both"), Pad.Stops, 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripRoutingTest, "SonyGamepadFeatures.Haptics.Routing", Flags)
bool FGripRoutingTest::RunTest(const FString&)
{
	auto Handler = MakeShared<FGenericApplicationMessageHandler>();
	FInput Device{Handler};
	const auto User = FPlatformUserId::CreateFromInternalId(3);
	const auto Other = FPlatformUserId::CreateFromInternalId(4);
	Device.Connections.SetNum(3);
	auto& Links = Device.Connections;
	for (int32 I = 0; I < Links.Num(); ++I)
	{
		Links[I].Pad = MakeShared<FTestPad>();
		Links[I].Bind(FInputDeviceId::CreateFromInternalId(I), I == 1 ? Other : User);
	}
	for (FConnection& Link : Links)
	{
		Link.UpdateSelection(Links, *Handler);
	}
	TestTrue(TEXT("No arbitrary choice for two pads"), Device.SelectedHandle(User).Generation == 0);
	TestTrue(TEXT("Other player's only pad"), Device.SelectedHandle(Other) == Links[1].Handle);
	Device.Select(Links[2]);
	TestTrue(TEXT("Explicit choice is local to user"), Device.SelectedHandle(User) == Links[2].Handle &&
		Device.SelectedHandle(Other) == Links[1].Handle);
	Links[2].Unpair(*Handler);
	TestTrue(TEXT("No stale selection after disconnect"), Device.SelectedHandle(User).Generation == 0);

	FTestPad Pad;
	FEffects Effects;
	auto* A = NewObject<UInputAction>();
	auto* B = NewObject<UInputAction>();
	TArray<float> Samples;
	if (!TestTrue(TEXT("Generate a 100 ms pulse"),
		USonyGamepadHaptics::GenerateGripPulse(Samples) == ESonyPadResult::Success))
	{
		return false;
	}
	const auto Play = [&](UObject* Owner, int32 Priority)
	{
		return Effects.PlayGrips(Pad, Samples, Owner, Priority, 1.);
	};
	TestTrue(TEXT("Unsupported pad receives nothing"), Play(A, 1) == ESonyPadResult::Unsupported && !Pad.Writes);
	Pad.Caps.bWaveformHaptics = Pad.Caps.bLightBar = true;
	TestTrue(TEXT("One stereo buffer per request"), Play(A, 1) == ESonyPadResult::Pending &&
		Pad.Writes == 1 && Pad.GripSamples == Samples);
	TestTrue(TEXT("Existing priority arbitration"), Play(B, 1) == ESonyPadResult::Busy &&
		Play(B, 2) == ESonyPadResult::Pending && Pad.Writes == 2);
	TestTrue(TEXT("Same owner also controls light"),
		Effects.Apply(Pad, {}, B, 2.f, 1, 1.) == ESonyPadResult::Success);
	Effects.StopSlot(Pad, ESlot::Haptics, A);
	TestTrue(TEXT("Previous owner cannot stop grips"), !Pad.Stops && Play(A, 1) == ESonyPadResult::Busy);
	Effects.StopSlot(Pad, ESlot::Haptics, B);
	TestTrue(TEXT("Grip stop preserves light"), Pad.Stops == 1 &&
		Effects.Apply(Pad, {}, A, 1.f, 1, 1.) == ESonyPadResult::Busy && Play(A, 1) == ESonyPadResult::Pending);
	Effects.Expire(Pad, 1.34);
	TestEqual(TEXT("100 ms clip plus 250 ms grace"), Pad.Stops, 1);
	Effects.Expire(Pad, 1.36);
	TestEqual(TEXT("Grip lease expires"), Pad.Stops, 2);
	Effects.Stop(Pad);
	Samples.SetNumZeroed(60 * 48000 * 2);
	TestTrue(TEXT("Full minute plus transport grace"), Play(A, 1) == ESonyPadResult::Pending);
	Effects.Expire(Pad, 61.1);
	TestTrue(TEXT("No early cutoff at 60 seconds"), Play(B, 1) == ESonyPadResult::Busy);
	Effects.Expire(Pad, 61.3);
	TestTrue(TEXT("Grace expires normally"), Play(B, 1) == ESonyPadResult::Pending);
	Effects.Stop(Pad);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidDeviceOwnershipTest, "SonyGamepadFeatures.Output.HidOwnership", Flags)
bool FHidDeviceOwnershipTest::RunTest(const FString&)
{
	auto Handler = MakeShared<FGenericApplicationMessageHandler>();
	FInput TestInput{Handler};
	auto Pad = MakeShared<FTestPad>();
	Pad->HardwareLabel = TEXT("TestSonyHID");
	Pad->bHidGamepad = Pad->bHidRumble = true;
	FConnection& Direct = TestInput.Connections.AddDefaulted_GetRef();
	Direct.Pad = Pad;
	Direct.BindHid();
	TestFalse(TEXT("Wait for a valid report"), Direct.Device.IsValid());
	Pad->bHidReady = true;
	Direct.BindHid();
	const auto Id = Direct.Device;
	const auto OldHandle = Direct.Handle;
	auto& Mapper = IPlatformInputDeviceMapper::Get();
	const auto Descriptor = FInputDeviceRegistry::FindDescriptor(Id);
	TestTrue(TEXT("HID owns a registered device"), TestInput.IsGamepadAttached() && Descriptor &&
		Descriptor->InputDeviceName == TEXT("SonyGamepadHID") && Mapper.GetUserForInputDevice(Id) == Mapper.GetPrimaryPlatformUser());
	Direct.BindHid();
	TestTrue(TEXT("Stable mapping while present"), Direct.Handle == OldHandle);
	int32 ControllerId = INDEX_NONE;
	if (!TestTrue(TEXT("Platform user has a feedback route"),
		Mapper.RemapUserAndDeviceToControllerId(Direct.User, ControllerId, Id)))
	{
		return false;
	}
	Direct.bSelected = true;
	TestFalse(TEXT("No inactive feedback"), TestInput.SupportsForceFeedback(ControllerId));
	Direct.bSending = true;
	TestTrue(TEXT("Focused pad receives feedback"), TestInput.SupportsForceFeedback(ControllerId));
	TestInput.SetChannelValue(ControllerId + 1, FForceFeedbackChannelType::LEFT_LARGE, 1.f);
	TestEqual(TEXT("Another user cannot drive these motors"), Pad->Writes, 0);
	TestInput.SetChannelValue(ControllerId, FForceFeedbackChannelType::LEFT_LARGE, .3f);
	TestInput.SetChannelValue(ControllerId, FForceFeedbackChannelType::RIGHT_LARGE, .6f);
	TestTrue(TEXT("Single channel writes preserve the other motor"), Pad->Low == .3f && Pad->High == .6f);
	FForceFeedbackValues Values;
	Values.LeftLarge = 2.f;
	Values.RightSmall = .25f;
	TestInput.SetChannelValues(ControllerId, Values);
	TestTrue(TEXT("Clamp and fold small channels"), Pad->Low == 1.f && Pad->High == .25f);
	Direct.ReleaseSelection(*Handler);
	TestTrue(TEXT("Losing the effects selection stops rumble without interrupting gameplay"),
		!Pad->Low && !Pad->High && Direct.bSending && !Pad->Flushes);
	TestInput.SetChannelValues(ControllerId, Values);
	Direct.Unpair(*Handler);
	TestTrue(TEXT("Native takeover releases motors and retires the HID descriptor"),
		!Pad->Low && !Pad->High && !TestInput.IsGamepadAttached() && !FInputDeviceRegistry::FindDescriptor(Id) &&
		Mapper.GetInputDeviceConnectionState(Id) == EInputDeviceConnectionState::Disconnected);
	Pad->bHidGamepad = false;
	Direct.BindHid();
	TestFalse(TEXT("Never register or rumble a native pad a second time"), Direct.Device.IsValid() ||
		TestInput.SupportsForceFeedback(ControllerId));
	Pad->bHidGamepad = true;
	Direct.BindHid();
	TestTrue(TEXT("Reconnect invalidates the previous handle"), Direct.Device.IsValid() && !(Direct.Handle == OldHandle));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEffectsTest, "SonyGamepadFeatures.Output.Ownership", Flags)
bool FEffectsTest::RunTest(const FString&)
{
	FTestPad Pad;
	FEffects Mixer;
	FOutput Output;
	UObject* A = NewObject<UInputAction>();
	UObject* B = NewObject<UInputAction>();
	auto Apply = [&](UObject* Owner, int32 Priority) { return Mixer.Apply(Pad, Output, Owner, .5f, Priority, 1); };
	TestTrue(TEXT("Unsupported light"), Apply(A, 1) == ESonyPadResult::Unsupported);
	Pad.Caps.bLightBar = true;
	TestTrue(TEXT("Output accepted"), Apply(A, 1) == ESonyPadResult::Success);
	TestTrue(TEXT("Refresh lease"), Apply(A, 1) == ESonyPadResult::Success);
	TestEqual(TEXT("Coalesced duplicate"), Pad.Writes, 1);
	TestTrue(TEXT("Equal priority cannot steal"), Apply(B, 1) == ESonyPadResult::Busy);
	Output.Color = FColor::Red;
	TestTrue(TEXT("Higher priority can preempt"), Apply(B, 2) == ESonyPadResult::Success);
	Mixer.Stop(Pad, A);
	TestEqual(TEXT("Old owner cannot stop effect"), Pad.Stops, 0);
	Mixer.Expire(Pad, 1.5);
	TestEqual(TEXT("Lease expired"), Pad.Stops, 1);
	Output.Slot = ESlot::Left;
	Pad.Caps.bAdaptiveTriggers = true;
	Output.Trigger.Mode = ESonyPadTriggerMode::Weapon;
	Output.Trigger.Position = 11;
	Output.Trigger.EndPosition = -1;
	Output.Trigger.Strength = 11;
	TestTrue(TEXT("Weapon accepted"), Apply(A, 1) == ESonyPadResult::Success);
	TestTrue(TEXT("Clamped zones and strength"), Pad.Last.Position == 7 && Pad.Last.EndPosition == 8 && Pad.Last.Strength == 8);
	Pad.bCanWrite = false;
	Output.Slot = ESlot::Right;
	TestTrue(TEXT("Hardware rejected write"), Apply(B, 2) == ESonyPadResult::DeviceError);
	A->MarkAsGarbage();
	Mixer.Expire(Pad, 1.1);
	Mixer.Stop(Pad);
	TestEqual(TEXT("Lost owner or shutdown resets only owned outputs"), Pad.Stops, 2);

	// Atomic dual-trigger arbitration.
	Pad.bCanWrite = true;
	UObject* C = NewObject<UInputAction>();
	FSonyPadTriggerEffect LeftFx;
	LeftFx.Mode = ESonyPadTriggerMode::Feedback;
	LeftFx.Position = 2;
	LeftFx.Strength = 5;
	FSonyPadTriggerEffect RightFx;
	RightFx.Mode = ESonyPadTriggerMode::Weapon;
	RightFx.Position = 3;
	RightFx.EndPosition = 7;
	RightFx.Strength = 6;
	TestTrue(TEXT("Atomic pair applied"), Mixer.ApplyTriggers(Pad, LeftFx, RightFx, B, 2.f, 2, 10.) == ESonyPadResult::Success);
	TestEqual(TEXT("Single hardware write for pair"), Pad.PairWrites, 1);
	TestTrue(TEXT("Both trigger payloads stored"), Pad.LastLeft == LeftFx && Pad.LastRight == RightFx);
	TestTrue(TEXT("Unchanged pair coalesced"), Mixer.ApplyTriggers(Pad, LeftFx, RightFx, B, 2.f, 2, 10.5) == ESonyPadResult::Success);
	TestEqual(TEXT("Coalesced pair sends no extra write"), Pad.PairWrites, 1);
	TestTrue(TEXT("Busy if either side owned at higher/equal priority"),
		Mixer.ApplyTriggers(Pad, RightFx, LeftFx, C, 2.f, 2, 10.6) == ESonyPadResult::Busy);
	TestEqual(TEXT("Rejected pair sends no write"), Pad.PairWrites, 1);
	TestTrue(TEXT("Atomic pair off clears both leases"),
		Mixer.ApplyTriggers(Pad, {}, {}, B, 2.f, 2, 10.7) == ESonyPadResult::Success);
	TestEqual(TEXT("Pair off sends single atomic reset"), Pad.PairWrites, 2);
	TestTrue(TEXT("Both cleared to Off"), Pad.LastLeft.Mode == ESonyPadTriggerMode::Off && Pad.LastRight.Mode == ESonyPadTriggerMode::Off);
	Output.Slot = ESlot::Speaker;
	const float Sound[]{0.f, .1f, 0.f};
	Output.Samples = Sound;
	TestTrue(TEXT("Speaker capability required"), Apply(B, 0) == ESonyPadResult::Unsupported);
	Pad.Caps.bSpeaker = true;
	TestTrue(TEXT("Speaker accepted"), Apply(B, 0) == ESonyPadResult::Pending);
	Output.Slot = ESlot::Haptics;
	const float Grips[]{.1f, -.1f};
	Output.Samples = Grips;
	TestTrue(TEXT("Haptics capability required"), Apply(C, 0) == ESonyPadResult::Unsupported);
	Pad.Caps.bWaveformHaptics = true;
	TestTrue(TEXT("Separate owner can play grips"), Apply(C, 0) == ESonyPadResult::Pending);
	TestTrue(TEXT("Cannot steal waveform"), Apply(B, 0) == ESonyPadResult::Busy);
	Pad.bGripsDone = true;
	Mixer.Expire(Pad, 1.1);
	Pad.bGripsDone = false;
	TestTrue(TEXT("Completed waveform releases lease early"), Apply(B, 0) == ESonyPadResult::Pending);
	Output.Slot = ESlot::Speaker;
	Output.Samples = Sound;
	TestTrue(TEXT("Other owner cannot steal speaker"), Apply(C, 0) == ESonyPadResult::Busy);
	Mixer.Stop(Pad, C);
	TestTrue(TEXT("Lease preserved"), Apply(C, 0) == ESonyPadResult::Busy);
	Mixer.Expire(Pad, 1.6);
	TestTrue(TEXT("Speaker lease released on expiry"), Apply(C, 0) == ESonyPadResult::Pending);
	Mixer.Stop(Pad);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpeakerArgumentTest, "SonyGamepadFeatures.Output.SpeakerArguments", Flags)
bool FSpeakerArgumentTest::RunTest(const FString&)
{
	// Invalid cues must be rejected before resolving a player, handle or hardware route.
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	TArray<float> Mono;
	const auto Rejected = [&]() { return Player->PlaySpeakerCue({}, Player, Mono) == ESonyPadResult::InvalidArgument; };
	TestTrue(TEXT("Empty"), Rejected());
	Mono.Add(std::numeric_limits<float>::quiet_NaN());
	TestTrue(TEXT("Non-finite"), Rejected());
	Mono[0] = std::numeric_limits<float>::infinity();
	TestTrue(TEXT("Infinity"), Rejected());
	Mono[0] = 0.f;
	Mono.AddZeroed(48000 * 60);
	TestTrue(TEXT("Over sixty seconds"), Rejected());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPairingTest, "SonyGamepadFeatures.Pairing.SequenceAndGeneration", Flags)
bool FPairingTest::RunTest(const FString&)
{
	FSequence Native, First, Second;
	for (int32 I = 0; I < 3; ++I)
	{
		Native.Press(I, I);
		First.Press(I, I + .04);
		Second.Press(I, I + .3);
	}
	TestTrue(TEXT("Native and Slate edges correlate"), Native.Matches(First));
	TestFalse(TEXT("Unrelated device rejected"), Native.Matches(Second));
	Second.Press(0, 3);
	Second.Press(1, 9);
	TestEqual(TEXT("Timeout resets partial sequence"), Second.Count, 0);
	FGenericApplicationMessageHandler Sink;
	FConnection Link;
	auto Pad = MakeShared<FTestPad>();
	Link.Pad = Pad;
	const auto Device = FInputDeviceId::CreateFromInternalId(12);
	Link.Bind(Device, FPlatformUserId::CreateFromInternalId(3));
	const auto Original = Link.Handle;
	Link.bSelected = Link.bSending = true;
	Link.Unpair(Sink);
	TestTrue(TEXT("Reassignment clears state"), !Link.bSelected && !Link.bSending && Pad->Flushes == 1);
	Link.Bind(Device, FPlatformUserId::CreateFromInternalId(1));
	TestTrue(TEXT("Reused device ID gets a fresh handle"), Link.Handle != Original);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFilterOwnershipTest, "SonyGamepadFeatures.Pairing.FilterOwnership", Flags)
bool FFilterOwnershipTest::RunTest(const FString&)
{
	FGenericApplicationMessageHandler Sink;
	FConnection Link;
	Link.Pad = MakeShared<FTestPad>();
	const auto Device = FInputDeviceId::CreateFromInternalId(12);
	Link.Bind(Device, FPlatformUserId::CreateFromInternalId(3));
	Link.bSelected = Link.bSending = true;
	Link.Input.SetMotionFilters(true, false);
	FSample Gap;
	Gap.Type = ESample::Discontinuity;
	Link.Input.Consume(Gap);
	TestTrue(TEXT("Sample gaps preserve the current user's filters"), Link.Input.bTiltCorrection && !Link.Input.bGyroDeadband);
	Link.Unpair(Sink);
	Link.Bind(Device, FPlatformUserId::CreateFromInternalId(1));
	TestTrue(TEXT("New user starts with default filters"), !Link.Input.bTiltCorrection && Link.Input.bGyroDeadband);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIsolationTest, "SonyGamepadFeatures.Pairing.Isolation", Flags)
bool FIsolationTest::RunTest(const FString&)
{
	FGenericApplicationMessageHandler Sink;
	TArray<FConnection> Links;
	Links.SetNum(2);
	const auto First = FInputDeviceId::CreateFromInternalId(1);
	const auto Second = FInputDeviceId::CreateFromInternalId(2);
	const auto User = FPlatformUserId::CreateFromInternalId(0);
	const FName Label{TEXT("Model1")};
	TMap<FInputDeviceId, FName> Registry;
	Registry.Add(First, Label);
	Links[0].Pad = MakeShared<FTestPad>();
	Links[1].Pad = MakeShared<FTestPad>();
	Links[0].Pad->HardwareLabel = Label;
	TestFalse(TEXT("Generic label is never proof"), Links[0].UniqueDevice(Registry, Links).IsValid());
	Links[0].Pad->bSpecificLabel = true;
	TestTrue(TEXT("Unique model match"), Links[0].UniqueDevice(Registry, Links) == First);
	Links[1].Pad->HardwareLabel = Label;
	TestFalse(TEXT("Ambiguous native identity"), Links[0].UniqueDevice(Registry, Links).IsValid());
	Links[1].Pad->HardwareLabel = TEXT("Model2");
	Registry.Add(Second, Label);
	TestFalse(TEXT("Ambiguous UE identity"), Links[0].UniqueDevice(Registry, Links).IsValid());
	Links[0].Bind(First, User);
	Links[0].UpdateSelection(Links, Sink);
	TestTrue(TEXT("Single source"), Links[0].bSelected);
	Links[1].Bind(Second, User);
	Links[0].UpdateSelection(Links, Sink);
	Links[1].UpdateSelection(Links, Sink);
	TestFalse(TEXT("Multiple sources need selection"), Links[0].bSelected || Links[1].bSelected);
	Links[1].Unpair(Sink);
	Links[1].Bind(Second, FPlatformUserId::CreateFromInternalId(1));
	Links[0].UpdateSelection(Links, Sink);
	Links[1].UpdateSelection(Links, Sink);
	TestTrue(TEXT("Different users have independent sources"), Links[0].bSelected && Links[1].bSelected);
	return true;
}
}
#endif
