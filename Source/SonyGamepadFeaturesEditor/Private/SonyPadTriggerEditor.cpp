#include "SonyGamepadTester.h"

#include "AssetRegistry/AssetData.h"
#include "Internationalization/Text.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "SonyPadQuickPreview.h"
#include "SonyPadTriggerDraft.h"
#include "SonyPadTriggerEffect.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/Class.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
[[nodiscard]] FText SideLabel(const TCHAR* Side, const FSonyPadTriggerProfile& Profile)
{
	const auto Name = Profile.bUsePreset
		? StaticEnum<ESonyPadTriggerPreset>()->GetDisplayNameTextByValue(static_cast<int64>(Profile.Preset))
		: LOCTEXT("Custom", "Custom");
	return FText::FromString(FString::Printf(TEXT("%s  ·  %s"), Side, *Name.ToString()));
}
}

#if WITH_DEV_AUTOMATION_TESTS
bool SSonyGamepadTester::SetTriggerCapture(bool bShow)
{
	if (!bShow) { return Trigger.Load(nullptr); }
	Trigger.SetLayout(FTriggerDraft::ELayout::Split);
	Trigger.SelectSide(true);
	Trigger.UsePreset(ESonyPadTriggerPreset::Rifle);
	SyncTriggerRanges();
	FSonyPadTriggerEffect Left, Right;
	return Trigger.Settings.Resolve(Left, Right) && Left.Mode == ESonyPadTriggerMode::Feedback &&
		Right.Mode == ESonyPadTriggerMode::Weapon && Right == Trigger.Controls;
}
#endif

bool SSonyGamepadTester::CanDiscardTriggerDraft() const
{
	return !Trigger.HasEdits() || FMessageDialog::Open(EAppMsgType::YesNo,
		LOCTEXT("DiscardUnsavedChangesToTheTrigger", "Discard unsaved changes to the trigger effect?")) == EAppReturnType::Yes;
}

bool SSonyGamepadTester::LoadTrigger(USonyPadTriggerEffectAsset* Asset)
{
	if (!CanDiscardTriggerDraft()) { return false; }
	if (!Trigger.Load(Asset)) { Error = Trigger.Message; return false; }
	Error.Reset();
	SyncTriggerRanges();
	return true;
}

TSharedRef<SWidget> SSonyGamepadTester::TriggerAssetBar()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(USonyPadTriggerEffectAsset::StaticClass())
				.DisplayThumbnail(false).AllowClear(true).DisplayUseSelected(true).DisplayBrowse(true)
				.ObjectPath_Lambda([this]()
				{
					const auto* Asset = Trigger.GetAsset();
					return Asset ? Asset->GetPathName() : FString{};
				})
				.OnObjectChanged_Lambda([this](const FAssetData& Data)
				{
					auto* Asset = Cast<USonyPadTriggerEffectAsset>(Data.GetAsset());
					if (!Data.IsValid() || Asset) { LoadTrigger(Asset); }
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0)
			[
				SNew(SButton).Text(LOCTEXT("SaveAsDialog", "Save As…"))
				.IsEnabled_Lambda([this]() { return !bPaused && Trigger.Settings.IsValid(); })
				.OnClicked_Lambda([this]() { Trigger.Save(true); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[
				SNew(SButton).Text(LOCTEXT("Save", "Save"))
				.IsEnabled_Lambda([this]()
				{
					return !bPaused && Trigger.GetAsset() && !Trigger.HasConflict() && Trigger.Settings.IsValid();
				})
				.OnClicked_Lambda([this]() { Trigger.Save(false); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[
				SNew(SButton).Text_Lambda([this]() { return Trigger.GetAsset() ? LOCTEXT("Reload", "Reload") : LOCTEXT("Reset", "Reset"); })
				.OnClicked_Lambda([this]() { LoadTrigger(Trigger.GetAsset()); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
		[
			SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity_Lambda([this]()
			{
				return FSlateColor{Trigger.HasEdits() || Trigger.HasConflict() ? FStyleColors::Warning : FStyleColors::Foreground};
			})
			.Text_Lambda([this]()
			{
				if (Trigger.HasConflict()) { return LOCTEXT("AssetChangedReloadItOrSave", "Asset changed. Reload it or save a separate copy."); }
				if (!Trigger.Message.IsEmpty()) { return FText::FromString(Trigger.Message); }
				if (Trigger.HasEdits()) { return LOCTEXT("UnsavedTriggerChangesSaveAsCreates", "Unsaved trigger changes. Save As creates a new effect."); }
				return Trigger.GetAsset() ? LOCTEXT("EditingACopySaveUpdatesThe", "Editing a copy. Save updates the selected effect.")
					: LOCTEXT("ChooseASonyTriggerEffectOr", "Choose a Sony Trigger Effect or save your own preset variations.");
			})
		];
}

TSharedRef<SWidget> SSonyGamepadTester::TriggerTargets()
{
	using ELayout = FTriggerDraft::ELayout;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(55)[SNew(STextBlock).Text(LOCTEXT("Target", "Target"))]]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SSegmentedControl<ELayout>)
				.Value_Lambda([this]() { return Trigger.Layout(); })
				.OnValueChanged_Lambda([this](ELayout Next) { Trigger.SetLayout(Next); SyncTriggerRanges(); })
				+ SSegmentedControl<ELayout>::Slot(ELayout::Left).Text(FText::FromString(TEXT("L2")))
				+ SSegmentedControl<ELayout>::Slot(ELayout::Right).Text(FText::FromString(TEXT("R2")))
				+ SSegmentedControl<ELayout>::Slot(ELayout::Both).Text(LOCTEXT("Both", "Both"))
					.ToolTip(LOCTEXT("ApplyTheSameResponseToBoth", "Apply the same response to both triggers."))
				+ SSegmentedControl<ELayout>::Slot(ELayout::Split).Text(LOCTEXT("Split", "Split"))
					.ToolTip(LOCTEXT("EditL2AndR2SeparatelyAnd", "Edit L2 and R2 separately and start both together."))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 5, 0)
			[SNew(STextBlock).Text(LOCTEXT("DurationS", "Duration (s)"))]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(61)
				[
					SNew(SSpinBox<float>).MinValue(.001f).MaxValue(60.f).Delta(.05f).MaxFractionalDigits(3)
					.ToolTipText(LOCTEXT("DurationInSecondsForPreviewAnd", "Duration in seconds for preview and gameplay. Up to 60 seconds."))
					.Value_Lambda([this]() { return Trigger.Settings.Duration; })
					.OnValueChanged_Lambda([this](float Next) { Trigger.Settings.Duration = Next; Trigger.Message.Reset(); })
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).Padding(FMargin{0, 5, 0, 0})
			.Visibility_Lambda([this]() { return Trigger.Settings.IsSplit() ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(SSegmentedControl<bool>)
				.Value_Lambda([this]() { return Trigger.bEditRight; })
				.OnValueChanged_Lambda([this](bool bRight) { Trigger.SelectSide(bRight); SyncTriggerRanges(); })
				+ SSegmentedControl<bool>::Slot(false).Text_Lambda([this]() { return SideLabel(TEXT("L2"), Trigger.Settings.Effect); })
				+ SSegmentedControl<bool>::Slot(true).Text_Lambda([this]() { return SideLabel(TEXT("R2"), Trigger.Settings.RightEffect); })
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::TriggerPresets()
{
	const auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin{2.f});
	const UEnum* Enum = StaticEnum<ESonyPadTriggerPreset>();
	for (int32 Index = 0; Index < Enum->GetMaxEnumValue(); ++Index)
	{
		const auto Preset = static_cast<ESonyPadTriggerPreset>(Index);
		Grid->AddSlot(Index % 4, Index / 4)
		[
			SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin{2, 3})
			.ToolTipText(PresetGuides(EQuickPage::Triggers)[Index].Tooltip())
			.ButtonColorAndOpacity_Lambda([this, Preset]()
			{
				const auto& Profile = Trigger.Profile();
				return Profile.bUsePreset && Profile.Preset == Preset
					? FSlateColor{FStyleColors::Primary} : FSlateColor{FLinearColor::White};
			})
			.OnClicked_Lambda([this, Preset]()
			{
				Trigger.UsePreset(Preset);
				SyncTriggerRanges();
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
				.Text(Enum->GetDisplayNameTextByValue(Index))
			]
		];
	}
	return Grid;
}
}

#undef LOCTEXT_NAMESPACE
