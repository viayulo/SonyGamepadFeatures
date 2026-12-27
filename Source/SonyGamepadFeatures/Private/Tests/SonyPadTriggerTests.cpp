#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadTriggerEffect.h"

#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyGamepadLocalPlayerSubsystem.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "UObject/UnrealType.h"
#endif
#include <limits>

namespace SonyPad::Tests
{
constexpr auto TriggerFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriggerPresetsTest, "SonyGamepadFeatures.Triggers.Presets", TriggerFlags)
bool FTriggerPresetsTest::RunTest(const FString&)
{
	using enum ESonyPadTriggerPreset;
	using enum ESonyPadTriggerMode;
	const auto Make = &USonyGamepadTriggers::MakeTriggerPreset;
	FSonyPadTriggerEffect Raw, Reduced;
	const auto Count = StaticEnum<ESonyPadTriggerPreset>()->GetMaxEnumValue();
	TestTrue(TEXT("All twelve presets are exposed"), Count == 12);
	for (int32 I = 0; I < Count; ++I)
	{
		const auto Preset = static_cast<ESonyPadTriggerPreset>(I);
		TestTrue(TEXT("Every preset yields an active response and scales only its strength"),
			Make(Preset, Raw, 1.f) == ESonyPadResult::Success && Raw.Mode != Off &&
			Make(Preset, Reduced, .001f) == ESonyPadResult::Success && Reduced.Strength == 1);
		Reduced.Strength = Raw.Strength;
		TestTrue(TEXT("Preserve the start, break point and frequency"), Raw == Reduced);
	}
	TestTrue(TEXT("Original Soft, Rifle, Pulse and Bow settings remain available"),
		Make(Soft, Raw, 1.f) == ESonyPadResult::Success && Raw == FSonyPadTriggerEffect{Feedback, 2, 6, 3, 12} &&
		Make(Rifle, Raw, 1.f) == ESonyPadResult::Success && Raw == FSonyPadTriggerEffect{Weapon, 2, 6, 7, 12} &&
		Make(Pulse, Raw, 1.f) == ESonyPadResult::Success && Raw == FSonyPadTriggerEffect{Vibration, 3, 6, 6, 24} &&
		Make(Bow, Raw, 1.f) == ESonyPadResult::Success && Raw == FSonyPadTriggerEffect{Feedback, 4, 7, 8, 12});
	TestTrue(TEXT("Different breaks and the staged bow responses"),
		Make(Handgun, Raw, 1.f) == ESonyPadResult::Success && Raw.Strength == 5 && Raw.EndPosition == 5 &&
		Make(Shotgun, Raw, 1.f) == ESonyPadResult::Success && Raw.Strength == 8 && Raw.EndPosition == 5 &&
		Make(MachineGun, Raw, 1.f) == ESonyPadResult::Success && Raw.Mode == Vibration && Raw.Frequency == 10 &&
		Make(BowDraw, Raw, 1.f) == ESonyPadResult::Success && Raw.Mode == Feedback &&
		Make(BowTension, Raw, 1.f) == ESonyPadResult::Success && Raw.Mode == Vibration && Raw.Frequency == 12);
	TestTrue(TEXT("Invalid preset and invalid scales clear the output"),
		Make(static_cast<ESonyPadTriggerPreset>(255), Raw, 1.f) == ESonyPadResult::InvalidArgument && Raw.Mode == Off &&
		Make(Rifle, Raw, -.01f) == ESonyPadResult::InvalidArgument &&
		Make(Rifle, Raw, 1.1f) == ESonyPadResult::InvalidArgument &&
		Make(Rifle, Raw, std::numeric_limits<float>::quiet_NaN()) == ESonyPadResult::InvalidArgument &&
		Make(Rifle, Raw, 0.f) == ESonyPadResult::Success && Raw.Mode == Off);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriggerAssetTest, "SonyGamepadFeatures.Triggers.EffectAsset", TriggerFlags)
bool FTriggerAssetTest::RunTest(const FString&)
{
	using enum ESonyPadTriggerMode;
	auto* Asset = NewObject<USonyPadTriggerEffectAsset>();
	auto& Settings = Asset->Settings;
	FSonyPadTriggerEffect Left, Right;
	TestTrue(TEXT("Default effect mirrors both sides"),
		Asset->ResolveTriggerEffect(Left, Right) == ESonyPadResult::Success && Left == Right && Left.Mode == Feedback);
	Settings.Duration = 60.f;
	Settings.bSeparateRight = true;
	Settings.Effect.Preset = ESonyPadTriggerPreset::Brake;
	Settings.RightEffect.bUsePreset = false;
	Settings.RightEffect.Custom = {Weapon, 4, 8, 5, 20};
	TArray<uint8> Bytes;
	FObjectWriter Writer{Asset, Bytes};
	auto* Copy = NewObject<USonyPadTriggerEffectAsset>();
	FObjectReader Reader{Copy, Bytes};
	TestTrue(TEXT("Independent preset and custom responses round-trip and scale without edits"),
		!Writer.IsError() && !Reader.IsError() && Copy->ResolveTriggerEffect(Left, Right, .5f) == ESonyPadResult::Success &&
		Left.Mode == Feedback && Left.Strength == 4 && Right.Mode == Weapon && Right.Position == 4 &&
		Right.EndPosition == 8 && Right.Strength == 3 && Settings == Copy->Settings);
#if WITH_EDITOR
	FDataValidationContext Validation;
	TestTrue(TEXT("Valid trigger asset"), Asset->IsDataValid(Validation) == EDataValidationResult::Valid);
#endif
	Settings.RightEffect.Custom.EndPosition = 4;
	TestTrue(TEXT("A bad second profile fails the complete pair"),
		Asset->ResolveTriggerEffect(Left, Right) == ESonyPadResult::InvalidArgument && Left.Mode == Off && Right.Mode == Off);
#if WITH_EDITOR
	TestTrue(TEXT("Invalid weapon ordering reports a data validation error"),
		Asset->IsDataValid(Validation) == EDataValidationResult::Invalid && Validation.GetNumErrors() == 1);
#endif
	Settings.Target = ESonyPadTriggerTarget::Right;
	TestTrue(TEXT("R2 alone uses the main profile and ignores the dormant invalid profile"),
		Settings.Resolve(Left, Right) && Left.Mode == Off && Right.Mode == Feedback);
	Settings.Target = ESonyPadTriggerTarget::Left;
	TestTrue(TEXT("L2 alone"), Settings.Resolve(Left, Right) && Left.Mode == Feedback && Right.Mode == Off);
	Settings.Effect.bUsePreset = false;
	for (const FSonyPadTriggerEffect Bad : {FSonyPadTriggerEffect{}, FSonyPadTriggerEffect{Weapon, 1, 3, 1, 0},
		FSonyPadTriggerEffect{Weapon, 2, 9, 1, 12}, FSonyPadTriggerEffect{Feedback, 10, 5, 1, 8},
		FSonyPadTriggerEffect{Vibration, 1, 5, 1, 0}, FSonyPadTriggerEffect{Vibration, 0, 6, 5, 256},
		FSonyPadTriggerEffect{Feedback, 0, 6, 0, 12}, FSonyPadTriggerEffect{Vibration, 3, 7, 9, 12}})
	{
		Settings.Effect.Custom = Bad;
		TestFalse(TEXT("Reject inactive or malformed custom responses before submission"), Settings.IsValid());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriggerBlueprintTest, "SonyGamepadFeatures.Triggers.Blueprint", TriggerFlags)
bool FTriggerBlueprintTest::RunTest(const FString&)
{
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	const auto* Make = USonyGamepadTriggers::StaticClass()->FindFunctionByName(TEXT("MakeTriggerPreset"));
	const auto* Resolve = USonyPadTriggerEffectAsset::StaticClass()->FindFunctionByName(TEXT("ResolveTriggerEffect"));
	TestTrue(TEXT("Both offline builders are Blueprint pure"), Make && Resolve &&
		Make->HasAllFunctionFlags(FUNC_BlueprintPure) && Make->HasAllFunctionFlags(FUNC_Static) &&
		Resolve->HasAllFunctionFlags(FUNC_BlueprintPure));
	for (const TCHAR* Name : {TEXT("PlayTriggerPreset"), TEXT("PlayTriggerPresetPair"),
		TEXT("PlayTriggerEffect"), TEXT("StopTriggerEffect")})
	{
		const auto* Node = Player->GetClass()->FindFunctionByName(FName{Name});
		TestTrue(Name, Node && Node->HasAllFunctionFlags(FUNC_BlueprintCallable));
#if WITH_EDITOR
		TestTrue(TEXT("Defaults to the calling Blueprint"), Node && Node->GetMetaData(TEXT("DefaultToSelf")) == TEXT("Owner"));
		if (Node && (Node->GetFName() == TEXT("PlayTriggerPreset") || Node->GetFName() == TEXT("StopTriggerEffect")))
		{
			const auto* Side = Node->FindPropertyByName(TEXT("Target"));
			TestTrue(TEXT("Side selector is distinct from the subsystem Target"),
				Side && Side->GetMetaData(TEXT("DisplayName")) == TEXT("Triggers"));
		}
#endif
	}
	auto* Asset = NewObject<USonyPadTriggerEffectAsset>();
	const auto Original = Asset->Settings;
	const auto BadTarget = static_cast<ESonyPadTriggerTarget>(255);
	using enum ESonyPadResult;
	using enum ESonyPadTriggerPreset;
	TestTrue(TEXT("Zero scale skips all routes without hardware and preserves the asset"),
		Player->PlayTriggerPreset(Player, Handgun, ESonyPadTriggerTarget::Left, .2f, 0.f) == Success &&
		Player->PlayTriggerPresetPair(Player, Brake, Accelerator, 60.f, 0.f) == Success &&
		Player->PlayTriggerEffect(Player, Asset, 0.f, 2.f) == Success && Original == Asset->Settings);
	TestTrue(TEXT("Invalid arguments fail before device lookup"),
		Player->PlayTriggerPreset(nullptr, Rifle) == InvalidArgument &&
		Player->PlayTriggerPreset(Player, Soft, BadTarget) == InvalidArgument &&
		Player->PlayTriggerPresetPair(Player, Brake, Accelerator, 0.f) == InvalidArgument &&
		Player->PlayTriggerPresetPair(Player, Brake, static_cast<ESonyPadTriggerPreset>(255)) == InvalidArgument &&
		Player->PlayTriggerEffect(Player, nullptr) == InvalidArgument &&
		Player->PlayTriggerEffect(Player, Asset, 1.f, -1.f) == InvalidArgument &&
		Player->PlayTriggerEffect(Player, Asset, 0.f, std::numeric_limits<float>::infinity()) == InvalidArgument &&
		Player->StopTriggerEffect(nullptr) == InvalidArgument && Player->StopTriggerEffect(Player, BadTarget) == InvalidArgument);
	for (const float Bad : {0.f, -1.f, 60.01f, std::numeric_limits<float>::quiet_NaN()})
	{
		Asset->Settings.Duration = Bad;
		TestTrue(TEXT("A duration override cannot bypass invalid authored settings"),
			Player->PlayTriggerEffect(Player, Asset, 0.f, 1.f) == InvalidArgument);
	}
	return true;
}
}
#endif
