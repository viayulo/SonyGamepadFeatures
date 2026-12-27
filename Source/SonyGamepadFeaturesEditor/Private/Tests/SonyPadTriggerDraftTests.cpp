#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadTriggerDraft.h"

#include "Factories/DataAssetFactory.h"
#include "Misc/AutomationTest.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriggerDraftTest, "SonyGamepadFeatures.Editor.TriggerDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTriggerDraftTest::RunTest(const FString&)
{
	auto* Factory = NewObject<UDataAssetFactory>();
	Factory->DataAssetClass = USonyPadTriggerEffectAsset::StaticClass();
	auto* Asset = Cast<USonyPadTriggerEffectAsset>(Factory->FactoryCreateNew(USonyPadTriggerEffectAsset::StaticClass(),
		GetTransientPackage(), NAME_None, RF_Transient, nullptr, nullptr));
	if (!TestNotNull(TEXT("Standard Data Asset factory creates a Sony Trigger Effect"), Asset)) { return false; }
	FTriggerDraft Draft;
	using ELayout = FTriggerDraft::ELayout;
	TestTrue(TEXT("New draft is clean and usable offline"),
		Draft.Layout() == ELayout::Both && !Draft.HasEdits() && Draft.Controls.Strength == 3 && !Draft.ApplyChanges());
	Asset->Settings.Effect.Preset = ESonyPadTriggerPreset::BowDraw;
	TestTrue(TEXT("Load into a working copy"), Draft.Load(Asset) && Draft.GetAsset() == Asset &&
		!Draft.HasEdits() && !Draft.HasConflict() && Draft.Controls.Position == 1);
	Draft.SetLayout(ELayout::Split);
	Draft.Settings.Duration = .375f;
	Draft.SelectSide(true);
	Draft.UsePreset(ESonyPadTriggerPreset::Rifle);
	Draft.Controls.Strength = 4;
	Draft.Customize();
	const auto Right = Draft.Controls;
	Draft.SelectSide(false);
	TestTrue(TEXT("Only the edited side becomes custom"),
		Draft.Layout() == ELayout::Split && Draft.HasEdits() && !Asset->Settings.IsSplit() &&
		Draft.Profile().bUsePreset && Draft.Profile().Preset == ESonyPadTriggerPreset::BowDraw &&
		!Draft.Settings.RightEffect.bUsePreset && Draft.Settings.RightEffect.Custom == Right);
	Draft.UsePreset(ESonyPadTriggerPreset::Pulse);
	TestTrue(TEXT("Explicit apply saves both profiles and duration together"), Draft.ApplyChanges() &&
		!Draft.HasEdits() && !Draft.HasConflict() && Asset->Settings == Draft.Settings && Asset->Settings.Duration == .375f);
	FSonyPadTriggerEffect L, R;
	TestTrue(TEXT("Gameplay matches both preview controls"), Asset->ResolveTriggerEffect(L, R) == ESonyPadResult::Success &&
		L == Draft.Controls && R == Right);
	Draft.SetLayout(ELayout::Right);
	TestTrue(TEXT("Single-side playback uses the primary profile"), Draft.Settings.Resolve(L, R) &&
		L.Mode == ESonyPadTriggerMode::Off && R.Mode == ESonyPadTriggerMode::Vibration);
	Draft.SetLayout(ELayout::Split);
	Draft.SelectSide(true);
	TestTrue(TEXT("Returning to split recalls R2 without changing the asset"), Draft.Controls == Right && !Draft.HasEdits());
	Asset->Settings.Duration = 4.f;
	Draft.UsePreset(ESonyPadTriggerPreset::Shotgun);
	TestTrue(TEXT("An external edit blocks overwrite until reload"),
		Draft.HasConflict() && !Draft.ApplyChanges() && Asset->Settings.Duration == 4.f && Draft.Load(Asset) &&
		!Draft.HasConflict() && !Draft.HasEdits() && Draft.Settings.Duration == 4.f);
	auto* Bad = NewObject<USonyPadTriggerEffectAsset>();
	Bad->Settings.Duration = 0.f;
	TestTrue(TEXT("Invalid load leaves the working asset intact"),
		!Draft.Load(Bad) && Draft.GetAsset() == Asset && Draft.Settings == Asset->Settings);
	Draft.Settings.Duration = 61.f;
	TestTrue(TEXT("Invalid edits cannot be applied"), !Draft.ApplyChanges() && Asset->Settings.Duration == 4.f);
	TestTrue(TEXT("Reset clears selection and edits"), Draft.Load(nullptr) && !Draft.HasEdits() && !Draft.GetAsset() &&
		!Draft.bEditRight && Draft.Layout() == ELayout::Both);
	return true;
}
}
#endif
