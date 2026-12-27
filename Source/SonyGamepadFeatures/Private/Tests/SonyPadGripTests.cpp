#if WITH_DEV_AUTOMATION_TESTS

#include "SonyGamepadHaptics.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyGamepadLocalPlayerSubsystem.h"
#include "SonyPadHapticEffect.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif
#include <limits>

namespace SonyPad::Tests
{
constexpr auto GripFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripAssetTest, "SonyGamepadFeatures.Haptics.EffectAsset", GripFlags)
bool FGripAssetTest::RunTest(const FString&)
{
	auto* Effect = NewObject<USonyPadHapticEffect>();
	auto& Settings = Effect->Settings;
	Settings.Preset = ESonyPadGripPreset::Rain;
	Settings.Seed = 337;
	Settings.Strength = .45f;
	Settings.Pan = -.3f;
	Settings.FrequencyHz = 75.f;
	Settings.Duration = .125f;
	Settings.Decay = .2f;
	TArray<float> Actual, Expected;
	TestTrue(TEXT("Seeded asset matches direct preset"), Settings.IsValid() &&
		Effect->GenerateGripEffect(Actual) == ESonyPadResult::Success &&
		USonyGamepadHaptics::GenerateGripPreset(ESonyPadGripPreset::Rain, Expected, .45f, -.3f, 337)
			== ESonyPadResult::Success && Actual == Expected);

	Settings.Source = ESonyPadHapticSource::Pulse;
	TArray<uint8> Bytes;
	FObjectWriter Writer{Effect, Bytes};
	auto* Restored = NewObject<USonyPadHapticEffect>();
	FObjectReader Reader{Restored, Bytes};
	TestTrue(TEXT("All parameters survive serialization without PCM"), !Writer.IsError() && !Reader.IsError() &&
		Restored->Settings == Settings && Bytes.Num() < 4800);
	TestTrue(TEXT("Restored pulse reuses the runtime generator"),
		Restored->GenerateGripEffect(Actual) == ESonyPadResult::Success &&
		USonyGamepadHaptics::GenerateGripPulse(Expected, 75.f, .125f, .45f, -.3f, .2f) == ESonyPadResult::Success &&
		Actual == Expected);
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	const auto Original = Settings;
	TestTrue(TEXT("Zero scale skips playback without mutating the asset"),
		Player->PlayGripEffect(Player, Effect, 0.f, 1.f) == ESonyPadResult::Success && Settings == Original);
	TestTrue(TEXT("Missing asset, invalid scale and invalid offset"),
		Player->PlayGripEffect(Player, nullptr) == ESonyPadResult::InvalidArgument &&
		Player->PlayGripEffect(Player, Effect, 1.01f) == ESonyPadResult::InvalidArgument &&
		Player->PlayGripEffect(Player, Effect, 1.f, -1.01f) == ESonyPadResult::InvalidArgument &&
		Player->PlayGripEffect(Player, Effect, std::numeric_limits<float>::quiet_NaN()) == ESonyPadResult::InvalidArgument &&
		Player->PlayGripEffect(Player, Effect, 0.f, std::numeric_limits<float>::infinity()) == ESonyPadResult::InvalidArgument);
#if WITH_EDITOR
	FDataValidationContext Validation;
	TestTrue(TEXT("Valid effect passes editor validation"), Effect->IsDataValid(Validation) == EDataValidationResult::Valid);
#endif
	Settings.Duration = 6.f;
	TestTrue(TEXT("Invalid pulse cannot be rendered or submitted"), !Settings.IsValid() &&
		Effect->GenerateGripEffect(Actual) == ESonyPadResult::InvalidArgument && Actual.IsEmpty() &&
		Player->PlayGripEffect(Player, Effect) == ESonyPadResult::InvalidArgument);
#if WITH_EDITOR
	TestTrue(TEXT("Invalid pulse reports a validation error"),
		Effect->IsDataValid(Validation) == EDataValidationResult::Invalid && Validation.GetNumErrors() == 1);
#endif
	Settings.Source = ESonyPadHapticSource::Preset;
	TestTrue(TEXT("Hidden pulse fields do not invalidate a preset"), Settings.IsValid());
	Settings.Source = static_cast<ESonyPadHapticSource>(255);
	TestTrue(TEXT("Unknown source is rejected"), !Settings.IsValid() &&
		Effect->GenerateGripEffect(Actual) == ESonyPadResult::InvalidArgument);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaveAssetTest, "SonyGamepadFeatures.Haptics.WaveAsset", GripFlags)
bool FWaveAssetTest::RunTest(const FString&)
{
	auto* Asset = NewObject<USonyPadHapticEffect>();
	auto& Settings = Asset->Settings;
	Settings.Source = ESonyPadHapticSource::Wave;
	TArray<float> Samples{1.f};
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	TestTrue(TEXT("Empty WAV is invalid"), !Settings.IsValid() &&
		Asset->GenerateGripEffect(Samples) == ESonyPadResult::InvalidArgument && Samples.IsEmpty());
	Settings.GripSamples = {1.f, -.5f, .5f, 0.f};
	Settings.GripFileName = TEXT("Kick.wav");
	Settings.Strength = .5f;
	Settings.Pan = .25f;
	TestTrue(TEXT("Speaker optional for grip-only assets"), Settings.IsValid() &&
		Player->PlayGripEffect(Player, Asset, 0.f) == ESonyPadResult::Success &&
		Player->PlaySynchronizedEffect(Player, Asset, 0.f, 0.f) == ESonyPadResult::InvalidArgument);
	Settings.SpeakerFileName = TEXT("Impact.wav");
	Settings.SpeakerSamples = {0.f, .5f, -1.f};
	Settings.GripLoop.StartFrame = 1;
	Settings.GripLoop.EndFrame = 2;
	Settings.SpeakerLoop.EndFrame = 2;
	Settings.SpeakerVolume = .25f;
	const auto Original = Settings;
	TArray<uint8> Bytes;
	FObjectWriter Writer{Asset, Bytes};
	auto* Restored = NewObject<USonyPadHapticEffect>();
	FObjectReader Reader{Restored, Bytes};
	TestTrue(TEXT("Both embedded tracks survive asset serialization"), !Writer.IsError() && !Reader.IsError() &&
		Restored->Settings == Original && Restored->Settings.IsValid());
	TestTrue(TEXT("Imported stereo preserves signed balance"), Restored->GenerateGripEffect(Samples) ==
		ESonyPadResult::Success && Samples == TArray<float>{.375f, -.25f, .1875f, 0.f});
	TestTrue(TEXT("Playback scales and clamps additive pan"), Restored->Settings.Generate(Samples, .5f, 1.f) ==
		ESonyPadResult::Success && Samples == TArray<float>{0.f, -.125f, 0.f, 0.f});
	TestTrue(TEXT("Speaker applies volume once"), Restored->GenerateSpeakerCue(Samples) == ESonyPadResult::Success &&
		Samples == TArray<float>{0.f, .125f, -.25f} && Restored->Settings.GenerateSpeaker(Samples, .5f) ==
		ESonyPadResult::Success && Samples == TArray<float>{0.f, .0625f, -.125f} && Restored->Settings == Original);
	TestTrue(TEXT("Muted pair is a no-op and bad overrides fail early"),
		Player->PlaySynchronizedEffect(Player, Asset, 0.f, 0.f) == ESonyPadResult::Success &&
		Player->PlaySynchronizedEffect(Player, Asset, 0.f, 1.2f) == ESonyPadResult::InvalidArgument &&
		Player->StopSynchronizedEffect(nullptr) == ESonyPadResult::InvalidArgument);
	Settings.SpeakerSamples[0] = std::numeric_limits<float>::infinity();
	TestTrue(TEXT("Malformed audio fails closed while grips stay usable"), !Settings.IsValid() &&
		Asset->GenerateSpeakerCue(Samples) == ESonyPadResult::InvalidArgument && Samples.IsEmpty() &&
		Player->PlayGripEffect(Player, Asset, 0.f) == ESonyPadResult::Success);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripPresetTest, "SonyGamepadFeatures.Haptics.Presets", GripFlags)
bool FGripPresetTest::RunTest(const FString&)
{
	using EPreset = ESonyPadGripPreset;
	struct FCase
	{
		EPreset Preset;
		int32 Frames;
		bool bSeeded;
	};
	constexpr FCase Cases[]{
		{EPreset::LightHit, 720, false},
		{EPreset::HeavyHit, 8720, false},
		{EPreset::Explosion, 21600, true},
		{EPreset::MetalTap, 9360, false},
		{EPreset::Footstep, 4800, false},
		{EPreset::Rain, 38400, true},
		{EPreset::Wind, 48000, true},
		{EPreset::SurfaceFriction, 24000, true}
	};
	TArray<float> Samples, Other, Hit;
	for (const FCase& Test : Cases)
	{
		const auto Generate = [&](TArray<float>& Out, float Strength, float Pan, int32 Seed)
		{
			return USonyGamepadHaptics::GenerateGripPreset(Test.Preset, Out, Strength, Pan, Seed) == ESonyPadResult::Success
				&& Out.Num() == 2 * Test.Frames;
		};
		if (!TestTrue(TEXT("Expected 48 kHz stereo length"), Generate(Samples, 1.f, 0.f, 17)))
		{
			return false;
		}
		TestTrue(TEXT("Zero at both boundaries"), Samples[0] == 0 && Samples[1] == 0 &&
			Samples.Last(1) == 0 && Samples.Last() == 0);
		TestFalse(TEXT("No clipping or non-finite output"), Samples.ContainsByPredicate(
			[](float V) { return !FMath::IsFinite(V) || FMath::Abs(V) > 1.f; }));
		TestTrue(TEXT("Same seed is repeatable"), Generate(Other, 1.f, 0.f, 17) && Other == Samples);
		TestTrue(TEXT("Only randomized presets use Seed"), Generate(Other, 1.f, 0.f, 18) &&
			(Other != Samples) == Test.bSeeded);
		if (!TestTrue(TEXT("Panned preset"), Generate(Other, .5f, -1.f, 17)))
		{
			return false;
		}
		bool bLeft = false, bRight = false, bStereo = false, bPanned = true;
		for (int32 I = 0; I < Samples.Num(); I += 2)
		{
			bLeft |= FMath::Abs(Samples[I]) > .05f;
			bRight |= FMath::Abs(Samples[I + 1]) > .05f;
			bStereo |= Samples[I] != Samples[I + 1];
			bPanned &= Other[I] == .5f * Samples[I] && Other[I + 1] == 0.f;
		}
		TestTrue(TEXT("Both grips active, only rain scatters between them"), bLeft && bRight &&
			bStereo == (Test.Preset == EPreset::Rain));
		TestTrue(TEXT("Half strength on left, silent right"), bPanned);
		if (Test.Preset == EPreset::LightHit)
		{
			Hit = Samples;
		}
		if (Test.Preset == EPreset::HeavyHit || Test.Preset == EPreset::MetalTap)
		{
			bool bSameHit = true;
			for (int32 I = 0; I < Hit.Num(); ++I)
			{
				bSameHit &= Hit[I] == Samples[I];
			}
			TestTrue(TEXT("The initial tap is unchanged"), bSameHit);
			const int32 QuarterCycle = Test.Preset == EPreset::HeavyHit ? 400 : 43;
			TestTrue(TEXT("Distinct, decaying tail after the tap"), Samples[Hit.Num() + 2 * QuarterCycle] > .2f &&
				Samples[Hit.Num() + 6 * QuarterCycle] < -.2f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripPulseTest, "SonyGamepadFeatures.Haptics.Pulse", GripFlags)
bool FGripPulseTest::RunTest(const FString&)
{
	TArray<float> Samples;
	const auto Generate = [&](float Hz, float Duration, float Pan, float Decay)
	{
		return USonyGamepadHaptics::GenerateGripPulse(Samples, Hz, Duration, .8f, Pan, Decay) == ESonyPadResult::Success;
	};
	if (!TestTrue(TEXT("100 ms pulse"), Generate(100.f, .1f, .25f, 0.f) && Samples.Num() == 9600))
	{
		return false;
	}
	// At 100 Hz the first positive peak is 120 frames (2.5 ms) in.
	TestEqual(TEXT("Linear left balance"), Samples[240], .6f);
	TestEqual(TEXT("Right at full strength"), Samples[241], .8f);
	TestEqual(TEXT("Half a cycle later"), Samples[721], -.8f);
	TestEqual(TEXT("Zero decay sustains the tone"), Samples[8881], .8f);
	if (!TestTrue(TEXT("Fast decay"), Generate(100.f, .1f, 1.f, 1.f) && Samples.Num() == 9600))
	{
		return false;
	}
	TestTrue(TEXT("Hard right, fading"), Samples[240] == 0.f && Samples[241] > .5f &&
		FMath::Abs(Samples[8881]) < .01f);
	TestTrue(TEXT("Minimum pulse"), Generate(10.f, .005f, 0.f, 0.f) && Samples.Num() == 480);
	TestTrue(TEXT("Maximum pulse"), Generate(400.f, 5.f, 0.f, 0.f) && Samples.Num() == 480000);
	TestTrue(TEXT("Fractional cycles end cleanly"), Generate(117.f, .013f, 0.f, 0.f) && Samples.Num() == 1248 &&
		Samples[0] == 0.f && Samples[1] == 0.f && Samples.Last() == 0.f && Samples.Last(1) == 0.f);
	TestTrue(TEXT("Invalid calls discard previous samples"), !Generate(0.f, .1f, 0.f, 0.f) && Samples.IsEmpty());
	TestFalse(TEXT("Frequency above band"), Generate(401.f, .1f, 0.f, 0.f));
	TestFalse(TEXT("Too short"), Generate(100.f, .004f, 0.f, 0.f));
	TestFalse(TEXT("Too long"), Generate(100.f, 5.01f, 0.f, 0.f));
	TestFalse(TEXT("Invalid pan"), Generate(100.f, .1f, -1.1f, 0.f));
	TestFalse(TEXT("Invalid decay"), Generate(100.f, .1f, 0.f, 1.1f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripNodeTest, "SonyGamepadFeatures.Haptics.Blueprint", GripFlags)
bool FGripNodeTest::RunTest(const FString&)
{
	using EPreset = ESonyPadGripPreset;
	constexpr auto Invalid = ESonyPadResult::InvalidArgument;
	constexpr auto BadPreset = static_cast<EPreset>(255);
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	constexpr float Infinity = std::numeric_limits<float>::infinity();
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	TArray<float> Samples{1.f, 1.f};
	TestTrue(TEXT("Invalid preset clears output"),
		USonyGamepadHaptics::GenerateGripPreset(BadPreset, Samples) == Invalid && Samples.IsEmpty());
	TestTrue(TEXT("Non-finite arguments rejected before device lookup"),
		Player->PlayGripPreset(Player, EPreset::Rain, NaN) == Invalid &&
		Player->PlayGripPreset(Player, EPreset::Rain, 1.f, Infinity) == Invalid &&
		Player->PlayGripPulse(Player, NaN) == Invalid && Player->PlayGripPulse(Player, 60.f, Infinity) == Invalid &&
		Player->PlayGripPulse(Player, 60.f, .1f, .5f, 0.f, NaN) == Invalid);
	TestTrue(TEXT("Unknown preset and out-of-range strength"),
		Player->PlayGripPreset(Player, BadPreset) == Invalid && Player->PlayGripPreset(Player, EPreset::Wind, -.1f) == Invalid &&
		Player->PlayGripPulse(Player, 60.f, .1f, 1.1f) == Invalid);
	TestTrue(TEXT("Playback and stop require an owner"), Player->PlayGripPreset(nullptr, EPreset::LightHit) == Invalid &&
		Player->PlayGripPulse(nullptr) == Invalid && Player->StopGripHaptics(nullptr) == Invalid);
	TestTrue(TEXT("Zero strength is a no-op"), Player->PlayGripPreset(Player, EPreset::HeavyHit, 0.f) ==
		ESonyPadResult::Success && Player->PlayGripPulse(Player, 60.f, .1f, 0.f) == ESonyPadResult::Success);
	TestTrue(TEXT("Raw node still rejects malformed sample pairs"), Player->PlayHapticWaveform({}, Player, {1.f}) ==
		Invalid && Player->PlayHapticWaveform({}, Player, {0.f, NaN}) == Invalid);
	for (const TCHAR* Name : {TEXT("PlayGripPreset"), TEXT("PlayGripPulse"), TEXT("PlayGripEffect"), TEXT("StopGripHaptics"),
		TEXT("PlaySynchronizedEffect"), TEXT("StopSynchronizedEffect")})
	{
		const UFunction* Function = Player->GetClass()->FindFunctionByName(Name);
		TestTrue(Name, Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
#if WITH_METADATA
		TestTrue(TEXT("Owner defaults to Self"), Function && Function->GetMetaData(TEXT("DefaultToSelf")) == TEXT("Owner"));
#endif
	}
	const auto TestGenerator = [this](const UClass* Target, const TCHAR* Name)
	{
		const UFunction* Function = Target->FindFunctionByName(Name);
		TestTrue(Name, Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) &&
			!Function->HasAnyFunctionFlags(FUNC_BlueprintPure) && Function->FindPropertyByName(TEXT("Samples")));
	};
	TestGenerator(USonyGamepadHaptics::StaticClass(), TEXT("GenerateGripPreset"));
	TestGenerator(USonyGamepadHaptics::StaticClass(), TEXT("GenerateGripPulse"));
	TestGenerator(USonyPadHapticEffect::StaticClass(), TEXT("GenerateGripEffect"));
	const UFunction* Cue = USonyPadHapticEffect::StaticClass()->FindFunctionByName(TEXT("GenerateSpeakerCue"));
	TestTrue(TEXT("Generate Speaker Cue exposes mono output"), Cue && Cue->HasAnyFunctionFlags(FUNC_BlueprintCallable) &&
		!Cue->HasAnyFunctionFlags(FUNC_BlueprintPure) && Cue->FindPropertyByName(TEXT("MonoSamples")));
	return true;
}
}
#endif
