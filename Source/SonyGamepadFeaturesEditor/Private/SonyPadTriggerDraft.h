#pragma once

#include "Containers/UnrealString.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/StrongObjectPtr.h"

namespace SonyPad
{
// The same control storage backs the sliders while switching between profiles.
struct FTriggerDraft
{
	enum class ELayout : uint8 { Left, Right, Both, Split };
	FTriggerDraft() { SelectSide(false); }

	FSonyPadTriggerSettings Settings;
	FSonyPadTriggerEffect Controls;
	FString Message;
	bool bEditRight = false;

	[[nodiscard]] USonyPadTriggerEffectAsset* GetAsset() const;
	[[nodiscard]] bool HasEdits() const { return Settings != Original; }
	[[nodiscard]] bool HasConflict() const;
	[[nodiscard]] FSonyPadTriggerProfile& Profile() { return bEditRight ? Settings.RightEffect : Settings.Effect; }
	[[nodiscard]] ELayout Layout() const;
	void SetLayout(ELayout Next);
	void SelectSide(bool bRight);
	void UsePreset(ESonyPadTriggerPreset Preset);
	void Customize();
	[[nodiscard]] bool Load(USonyPadTriggerEffectAsset* Asset);
	[[nodiscard]] bool ApplyChanges();
	void Save(bool bSaveAs);

private:
	TStrongObjectPtr<USonyPadTriggerEffectAsset> Selected;
	FSonyPadTriggerSettings Original;
};
}
