#include "SonyPadTriggerDraft.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "ScopedTransaction.h"
#include "SonyPadHapticAssetIO.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
USonyPadTriggerEffectAsset* FTriggerDraft::GetAsset() const
{
	return IsValid(Selected.Get()) ? Selected.Get() : nullptr;
}

bool FTriggerDraft::HasConflict() const
{
	return GetAsset() && Selected->Settings != Original;
}

FTriggerDraft::ELayout FTriggerDraft::Layout() const
{
	if (Settings.Target == ESonyPadTriggerTarget::Left) { return ELayout::Left; }
	if (Settings.Target == ESonyPadTriggerTarget::Right) { return ELayout::Right; }
	return Settings.IsSplit() ? ELayout::Split : ELayout::Both;
}

void FTriggerDraft::SetLayout(ELayout Next)
{
	Settings.Target = Next == ELayout::Left ? ESonyPadTriggerTarget::Left :
		Next == ELayout::Right ? ESonyPadTriggerTarget::Right : ESonyPadTriggerTarget::Both;
	Settings.bSeparateRight = Next == ELayout::Split;
	SelectSide(false);
}

void FTriggerDraft::SelectSide(bool bRight)
{
	bEditRight = Settings.IsSplit() && bRight;
	Message.Reset();
	if (!Profile().Resolve(Controls))
	{
		Message = LOCTEXT("ChooseAValidPresetForThis", "Choose a valid preset for this trigger.").ToString();
		return;
	}
	// Inactive fields can come from a hand-edited asset. Keep the sliders ready for a mode change.
	Controls.Frequency = FMath::Clamp(Controls.Frequency, 1, 255);
	Controls.EndPosition = FMath::Clamp(Controls.EndPosition, 3, 8);
}

void FTriggerDraft::UsePreset(ESonyPadTriggerPreset Preset)
{
	Profile().bUsePreset = true;
	Profile().Preset = Preset;
	SelectSide(bEditRight);
}

void FTriggerDraft::Customize()
{
	Profile().bUsePreset = false;
	Profile().Custom = Controls;
	Message.Reset();
}

bool FTriggerDraft::Load(USonyPadTriggerEffectAsset* Asset)
{
	if (Asset && (!IsValid(Asset) || !Asset->Settings.IsValid()))
	{
		Message = LOCTEXT("InvalidTriggerSettingsCheckTheAsset", "Invalid trigger settings. Check the asset in Details.").ToString();
		return false;
	}
	Selected.Reset(Asset);
	Settings = Original = Asset ? Asset->Settings : FSonyPadTriggerSettings{};
	SelectSide(false);
	return true;
}

bool FTriggerDraft::ApplyChanges()
{
	auto* Asset = GetAsset();
	if (!Asset || HasConflict() || !Settings.IsValid()) { return false; }
	if (HasEdits())
	{
		const FScopedTransaction Transaction{NSLOCTEXT("SonyGamepad", "EditTrigger", "Edit Trigger Effect"),
			!Asset->HasAnyFlags(RF_Transient)};
		Asset->Modify();
		Asset->PreEditChange(nullptr);
		Asset->Settings = Settings;
		Asset->PostEditChange();
		Original = Settings;
	}
	return true;
}

void FTriggerDraft::Save(bool bSaveAs)
{
	if (!Settings.IsValid())
	{
		Message = LOCTEXT("CheckTheDurationAndTriggerSettings", "Check the duration and trigger settings before saving.").ToString();
		return;
	}
	auto* Asset = GetAsset();
	if (bSaveAs)
	{
		Asset = Cast<USonyPadTriggerEffectAsset>(HapticAssets::Create(USonyPadTriggerEffectAsset::StaticClass(), Asset,
			NSLOCTEXT("SonyGamepad", "SaveTriggerAs", "Save Trigger Effect As"), HapticAssets::DefaultTriggerEffectName, Message));
		if (!Asset) { return; }
		Selected.Reset(Asset);
		Original = Asset->Settings;
	}
	if (!ApplyChanges())
	{
		Message = LOCTEXT("AssetChangedReloadOrUseSave", "Asset changed. Reload or use Save As to keep this version.").ToString();
		return;
	}
	HapticAssets::Save(*Asset, Message);
}
}

#undef LOCTEXT_NAMESPACE
