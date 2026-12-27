#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadHapticDraft.h"

#include "Factories/DataAssetFactory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyPadHapticEffect.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHapticDraftTest, "SonyGamepadFeatures.Editor.HapticDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHapticDraftTest::RunTest(const FString&)
{
	auto* Factory = NewObject<UDataAssetFactory>();
	Factory->DataAssetClass = USonyPadHapticEffect::StaticClass();
	auto* Effect = Cast<USonyPadHapticEffect>(Factory->FactoryCreateNew(USonyPadHapticEffect::StaticClass(),
		GetTransientPackage(), NAME_None, RF_Transient, nullptr, nullptr));
	if (!TestNotNull(TEXT("Standard Data Asset factory creates a Sony Haptic Effect"), Effect))
	{
		return false;
	}
	Effect->Settings.Preset = ESonyPadGripPreset::MetalTap;
	FHapticDraft Draft;
	Draft.Load(Effect);
	TestTrue(TEXT("Loading is non-destructive"), Draft.GetAsset() == Effect && !Draft.HasEdits() &&
		!Draft.HasConflict() && Draft.Settings == Effect->Settings && Draft.Plot.DurationMs == 195.f);
	Draft.Settings.Source = ESonyPadHapticSource::Pulse;
	Draft.Settings.Duration = 5.f;
	Draft.Settings.Pan = 1.f;
	Draft.Settings.Decay = 0.f;
	Draft.Rebuild();
	TestTrue(TEXT("Offline edits affect only the working copy"), Draft.HasEdits() &&
		Effect->Settings.Source == ESonyPadHapticSource::Preset && Draft.Samples.Num() == 480000);
	TestTrue(TEXT("Bounded graph preserves the peak on the active grip"), Draft.Plot.DurationMs == 5000.f &&
		Draft.Plot.Trace[1].Num() <= 1024 && Draft.Plot.Peak[0] == 0.f &&
		FMath::IsNearlyEqual(Draft.Plot.Peak[1], Draft.Settings.Strength, .001f));
	TestTrue(TEXT("Explicitly apply working copy"), Draft.ApplyChanges() && !Draft.HasEdits() &&
		!Draft.HasConflict() && Effect->Settings == Draft.Settings);
	TArray<float> Actual;
	TestTrue(TEXT("Authored samples exactly match asset output"),
		Effect->GenerateGripEffect(Actual) == ESonyPadResult::Success && Actual == Draft.Samples);
	Effect->Settings.Pan = -1.f;
	Draft.Settings.FrequencyHz = 280.f;
	Draft.Rebuild();
	TestTrue(TEXT("A change from outside the tester blocks an overwrite"), Draft.HasConflict() &&
		!Draft.ApplyChanges() && Effect->Settings.Pan == -1.f && Draft.Settings.Pan == 1.f);
	Draft.Load(Effect);
	TestTrue(TEXT("Reload restores current asset"), !Draft.HasEdits() && !Draft.HasConflict() && Draft.Plot.Peak[1] == 0.f);
	Draft.Settings.Duration = -1.f;
	Draft.Rebuild();
	TestTrue(TEXT("Invalid edit clears stale audio and plot and prevents commit"), Draft.Samples.IsEmpty() &&
		Draft.Plot.Trace[0].IsEmpty() && !Draft.Message.IsEmpty() && !Draft.ApplyChanges());
	Draft.Load(nullptr);
	TestTrue(TEXT("Reset returns to an independent draft"), !Draft.GetAsset() && !Draft.HasEdits() &&
		!Draft.Samples.IsEmpty() && !Draft.ApplyChanges());
	return true;
}
}
#endif
