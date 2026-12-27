#include "SonyGamepadTester.h"

#include "AssetRegistry/AssetData.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Layout/Visibility.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "PropertyCustomizationHelpers.h"
#include "SonyGamepadTypes.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadPlots.h"
#include "SonyPadQuickPreview.h"
#include "SonyPadTriggerEffect.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"
#include "Types/SlateEnums.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
[[nodiscard]] TSharedRef<STextBlock> Heading(const FText& Name)
{
	return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 11)).Text(Name);
}

[[nodiscard]] TSharedRef<STextBlock> Note(const FText& Copy)
{
	return SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::Foreground)
		.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9)).Text(Copy);
}
}

TSharedRef<SWidget> SSonyGamepadTester::SimpleWorkspace()
{
	const auto Library = PresetList();
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(.4f).Padding(0, 4, 5, 0)
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(12)
			[
				Library
			]
		]
		+ SHorizontalBox::Slot().FillWidth(.6f).Padding(5, 4, 0, 0)
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(FMargin{18, 14})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot().Padding(0, 0, 5, 0)
					[
						SAssignNew(QuickDetails, SBox)[PresetDetails()]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[PresetTransport()]
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::PresetList()
{
	const auto List = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Heading(LOCTEXT("PresetBrowser", "Preset browser"))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this]()
				{
					if (Quick.Page == EQuickPage::Feedback) { return LOCTEXT("ProjectAsset", "Project asset"); }
					return FText::FromString(FString::Printf(TEXT("%d / %d"), Quick.MatchCount(), PresetGuides(Quick.Page).Num()));
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SSegmentedControl<EQuickPage>).Tag(TEXT("SonyPadPresetPage"))
			.Value_Lambda([this]() { return Quick.Page; })
			.OnValueChanged_Lambda([this](EQuickPage Page)
			{
				SelectPreset(Page, Page == EQuickPage::Grips ? Quick.GripIndex :
					Page == EQuickPage::Triggers ? Quick.TriggerIndex : INDEX_NONE);
			})
			+ SSegmentedControl<EQuickPage>::Slot(EQuickPage::Grips).Text(LOCTEXT("Grips", "Grips"))
				.ToolTip(LOCTEXT("UseVibrationInTheHandlesTo", "Use vibration in the handles to show contact, texture or direction."))
			+ SSegmentedControl<EQuickPage>::Slot(EQuickPage::Triggers).Text(LOCTEXT("Triggers", "Triggers"))
				.ToolTip(LOCTEXT("TryResistanceABreakPointOr", "Try resistance, a break point or pulses under your finger on L2 or R2."))
			+ SSegmentedControl<EQuickPage>::Slot(EQuickPage::Feedback).Text(LOCTEXT("Feedback", "Feedback"))
				.ToolTip(LOCTEXT("OpenASonyFeedbackAssetTo", "Open a Sony Feedback asset to balance trigger, grip and speaker levels together."))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 6)
		[
			SAssignNew(PresetSearch, SSearchBox).Tag(TEXT("SonyPadPresetSearch"))
			.Visibility_Lambda([this]() { return Quick.Page == EQuickPage::Feedback ? EVisibility::Collapsed : EVisibility::Visible; })
			.HintText(LOCTEXT("SearchByNameOrFeel", "Search by name or feel"))
			.ToolTipText(LOCTEXT("TryLandingOrRainInGrips", "Try landing or rain in Grips, or shutter or brake in Triggers."))
			.DelayChangeNotificationsWhileTyping(false)
			.OnTextChanged_Lambda([this](const FText& Value)
			{
				Quick.Filter = Value.ToString().TrimStartAndEnd();
				RefreshPresetList();
			})
		]
		+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(PresetRows, SScrollBox)];
	RefreshPresetList();
	return List;
}

void SSonyGamepadTester::RefreshPresetList()
{
	if (!PresetRows) { return; }
	PresetRows->ClearChildren();
	PresetRows->ScrollToStart();
	if (Quick.Page == EQuickPage::Feedback)
	{
		PresetRows->AddSlot()[QuickFeedbackSource()];
		return;
	}
	if (!Quick.MatchCount())
	{
		PresetRows->AddSlot().Padding(4, 12)[Note(LOCTEXT("NoMatchingPresetsClearTheSearch", "No matching presets. Clear the search or try another word."))];
		return;
	}
	const auto Page = Quick.Page;
	const auto Guides = PresetGuides(Page);
	for (int32 I = 0; I < Guides.Num(); ++I)
	{
		if (!Quick.Matches(I)) { continue; }
		const auto& Guide = Guides[I];
		const bool bGrip = Page == EQuickPage::Grips;
		const FText PlayHint = FText::Format(LOCTEXT("Play0OnTheSelectedController", "Play {0} on the selected controller."),
			Guide.Name);
		PresetRows->AddSlot().Padding(0, 2)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SButton).Tag(TEXT("SonyPadPresetRow")).IsFocusable(false).ContentPadding(FMargin{8, 7})
				.ButtonColorAndOpacity_Lambda([this, I]() -> FSlateColor
				{
					return Quick.Index() == I ? FStyleColors::SelectParent : FLinearColor::White;
				})
				.ToolTipText(Guide.Tooltip())
				.OnClicked_Lambda([this, Page, I]() { SelectPreset(Page, I); return FReply::Handled(); })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 9, 0)
					[
						SNew(SSonyPadPlot).Plot(EPlot::PresetShape)
						.Grips(bGrip ? &Quick.Grips[I].Plot : nullptr)
						.TriggerEffect_Lambda([this, bGrip, I]() { return bGrip ? FSonyPadTriggerEffect{} : Quick.Triggers[I].Controls; })
					]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
							.Text(Guide.Name)
							.ColorAndOpacity_Lambda([this, I]() { return Quick.Index() == I ? FStyleColors::AccentBlue : FStyleColors::ForegroundHeader; })
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
						[
							SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
							.ColorAndOpacity(FStyleColors::Foreground).Text(Guide.Feel)
						]
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(3, 0, 0, 0)
			[
				SNew(SBox).WidthOverride(33)
				.ToolTipText_Lambda([this, I, PlayHint]()
				{
					const auto Problem = Quick.Problem(View, Feedback, I, true, bFocused, bPaused);
					return Problem ? *Problem : PlayHint;
				})
				[
					SNew(SButton).Tag(TEXT("SonyPadRowPlay")).IsFocusable(false)
					.HAlign(HAlign_Center).VAlign(VAlign_Center).ContentPadding(2.f)
					.IsEnabled_Lambda([this, I]() { return !Quick.Problem(View, Feedback, I, true, bFocused, bPaused); })
					.OnClicked_Lambda([this, Page, I]() { SelectPreset(Page, I); return PlayPreset(true); })
					[
						SNew(SBox).WidthOverride(16).HeightOverride(16)
							[SNew(SImage).Image(FAppStyle::GetBrush(TEXT("Icons.Play"))).ColorAndOpacity(FStyleColors::AccentGreen)]
					]
				]
			]
		];
	}
}

TSharedRef<SWidget> SSonyGamepadTester::QuickFeedbackSource()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)[Heading(LOCTEXT("SonyFeedback", "Sony Feedback"))]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SObjectPropertyEntryBox).AllowedClass(USonyPadFeedback::StaticClass())
			.DisplayThumbnail(false).AllowClear(true).DisplayBrowse(true).DisplayUseSelected(true)
			.ObjectPath_Lambda([this]()
			{
				const auto* Asset = Feedback.GetAsset();
				return Asset ? Asset->GetPathName() : FString{};
			})
			.OnObjectChanged_Lambda([this](const FAssetData& Data)
			{
				auto* Asset = Cast<USonyPadFeedback>(Data.GetAsset());
				if (Data.IsValid() && !Asset) { return; }
				StopQuickPreview();
				LoadFeedback(Asset);
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)
		[Note(LOCTEXT("SimpleAndAdvancedShareThisFeedback", "Simple and Advanced share this Feedback draft. Use Edit in Advanced to add cues, change timing or combine effects."))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 6)[Heading(LOCTEXT("CompareTheLayers", "Compare the layers"))]
		+ SVerticalBox::Slot().AutoHeight()
		[Note(LOCTEXT("LowerTwoLevelsToZeroTo", "Lower two levels to zero to isolate the third. Bring the layers back one at a time and check that the main impact stays clear."))];
}

TSharedRef<SWidget> SSonyGamepadTester::QuickFeedbackControls()
{
	auto& Cue = Feedback.Settings();
	const auto Level = [this](const FText& Name, const FText& Tip, float& Value)
	{
		return FloatControl(Name, Tip, Value, 0.f, 1.f, .01f, [this, Name]()
		{
			StopQuickPreview();
			ChangeFeedback(Name, false);
		}, EWorkspace::Feedback);
	};
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 16))
			.Text_Lambda([this]()
			{
				const auto* Asset = Feedback.GetAsset();
				return FText::FromString(Asset ? Asset->GetName() : FString{LOCTEXT("FeedbackDraft", "Feedback draft").ToString()});
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 18)
		[
			SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
			{
				if (!Feedback.HasSources()) { return LOCTEXT("ChooseASavedEffectOnThe", "Choose a saved effect on the left, or open Advanced to create one."); }
				if (!Feedback.bTimelineValid) { return FText::FromString(Feedback.Message); }
				return FText::Format(LOCTEXT("FeedbackCueSummary", "Trigger cues: {0}   ·   {1}{2}"), Feedback.CueCount(),
					Feedback.Settings().HapticMix ? LOCTEXT("HapticMix", "Haptic Mix") : LOCTEXT("HapticEffect", "Haptic Effect"),
					Feedback.HasEdits() ? FText::Format(INVTEXT("   {0}"), LOCTEXT("UnsavedChanges", "·   Unsaved changes")) : FText::GetEmpty());
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return Feedback.HasSources() ? EVisibility::Visible : EVisibility::Collapsed; })
			.ToolTipText(LOCTEXT("FollowTheColoredBlocksToCompare", "Follow the colored blocks to compare the timing. Gray cues are silent. Edit timing and loops in Advanced."))
			[
				SNew(SSonyPadFeedbackTimeline).Draft(&Feedback).Visibility(EVisibility::HitTestInvisible)
				.PreviewSeconds_Lambda([this]() { return Quick.Cursor(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SVerticalBox).IsEnabled_Lambda([this]() { return Feedback.HasSources() && !bPaused; })
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[
				FloatControl(LOCTEXT("Triggers", "Triggers"), LOCTEXT("ScaleTheEffortUnderBothFingers", "Scale the effort under both fingers. Zero removes resistance and pulses."),
					Cue.TriggerScale, 0.f, 1.f, .01f, {}, EWorkspace::Feedback, [this](float Value)
					{
						StopQuickPreview();
						if (!Feedback.SetTriggerScale(Value) && Value != Feedback.Settings().TriggerScale)
						{
							Error = LOCTEXT("SeparateOverlappingCuesInAdvancedBefore", "Separate overlapping cues in Advanced before raising the trigger level.").ToString();
						}
					})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[Level(LOCTEXT("Grips", "Grips"), LOCTEXT("SetTheWeightOfContactIn", "Set the weight of contact in both hands. Keep the impact distinct from sustained vibration."), Cue.GripScale)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[Level(LOCTEXT("Speaker", "Speaker"), LOCTEXT("ScaleTheExistingSpeakerTrackAlign", "Scale the existing speaker track. Align its first sound with the impact in Advanced."), Cue.SpeakerScale)]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 0)
		[Note(LOCTEXT("PreviewStartsAtTheBeginningAnd", "Preview starts at the beginning and uses the asset’s own loops. A level change stops the preview. Play again to compare."))];
}

TSharedRef<SWidget> SSonyGamepadTester::PresetDetails()
{
	if (Quick.Page == EQuickPage::Feedback) { return QuickFeedbackControls(); }
	const auto& Guide = PresetGuides(Quick.Page)[Quick.Index()];
	const bool bGrip = Quick.Page == EQuickPage::Grips;
	const auto Controls = SNew(SVerticalBox).IsEnabled_Lambda([this]() { return !bPaused; });
	if (bGrip)
	{
		auto& Draft = Quick.Grips[Quick.GripIndex];
		const auto Rebuild = [this, &Draft]() { StopQuickPreview(); Draft.Rebuild(); };
		Controls->AddSlot().AutoHeight()
		[
			SNew(SBox).HeightOverride(154.f)
			.ToolTipText(LOCTEXT("ThePeaksShowWhenEachGrip", "The peaks show when each grip moves. Compare the timing here and judge the strength on the controller."))
			[SNew(SSonyPadPlot).Plot(EPlot::Grips).Grips(&Draft.Plot)]
		];
		Controls->AddSlot().AutoHeight().Padding(0, 14, 0, 5)
		[
			FloatControl(LOCTEXT("Strength", "Strength"), LOCTEXT("StartLightForFrequentActionsCompare", "Start light for frequent actions. Compare the same hit alone and over background vibration. Zero is silent."),
				Draft.Settings.Strength, 0.f, 1.f, .01f, Rebuild)
		];
		Controls->AddSlot().AutoHeight().Padding(0, 5)
		[
			FloatControl(LOCTEXT("Balance", "Balance"), LOCTEXT("Value0CentersALandingInBoth", "0 centers a landing in both hands. Use −1 for a left scrape or +1 for a right scrape."),
				Draft.Settings.Pan, -1.f, 1.f, .01f, Rebuild)
		];
		Controls->AddSlot().AutoHeight().Padding(0, 6)
		[
			SNew(SCheckBox).Tag(TEXT("SonyPadLoopGrips"))
			.IsChecked_Lambda([this]() { return Quick.bLoopGrips ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { StopQuickPreview(); Quick.bLoopGrips = State == ECheckBoxState::Checked; })
			.ToolTipText(LOCTEXT("RepeatThisGripPreviewUntilStopped", "Repeat this grip preview until stopped. Try short tests at low strength. This switch stays in the tester."))
			[SNew(STextBlock).Text(LOCTEXT("LoopPreview", "Loop preview"))]
		];
	}
	else
	{
		auto& Draft = Quick.Triggers[Quick.TriggerIndex];
		Controls->AddSlot().AutoHeight()
		[
			SNew(SBox).HeightOverride(154.f)
			.ToolTipText(LOCTEXT("ReadLeftToRightFromRest", "Read left to right from rest to full press. Trigger zones and gameplay input percentages use different scales."))
			[SNew(SSonyPadPlot).Plot(EPlot::TriggerCurve).TriggerEffect_Lambda([&Draft]() { return Draft.Controls; })]
		];
		Controls->AddSlot().AutoHeight().Padding(0, 14, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(98.f)[SNew(STextBlock).Text(LOCTEXT("Trigger", "Trigger"))]]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SSegmentedControl<ESonyPadTriggerTarget>)
				.Value_Lambda([&Draft]() { return Draft.Settings.Target; })
				.OnValueChanged_Lambda([this, &Draft](ESonyPadTriggerTarget Target) { StopQuickPreview(); Draft.Settings.Target = Target; })
				+ SSegmentedControl<ESonyPadTriggerTarget>::Slot(ESonyPadTriggerTarget::Left).Text(FText::FromString(TEXT("L2")))
					.ToolTip(LOCTEXT("ApplyOnlyToTheLeftTrigger", "Apply only to the left trigger. Try braking with L2."))
				+ SSegmentedControl<ESonyPadTriggerTarget>::Slot(ESonyPadTriggerTarget::Right).Text(FText::FromString(TEXT("R2")))
					.ToolTip(LOCTEXT("ApplyOnlyToTheRightTrigger", "Apply only to the right trigger. Try firing or accelerating with R2."))
				+ SSegmentedControl<ESonyPadTriggerTarget>::Slot(ESonyPadTriggerTarget::Both).Text(LOCTEXT("Both", "Both"))
					.ToolTip(LOCTEXT("MatchBothTriggersUseSplitIn", "Match both triggers. Use Split in Advanced for different responses."))
			]
		];
		Controls->AddSlot().AutoHeight().Padding(0, 4)
		[
			ParamRow(LOCTEXT("Strength", "Strength"), LOCTEXT("Value1IsTheLightestResponseAnd", "1 is the lightest response and 8 is the strongest. Check repeated pulls and long holds at a lower strength."),
				Draft.Controls.Strength, TOptional<int32>{1}, TOptional<int32>{8}, true, nullptr,
				[this, &Draft](int32 Value)
				{
					StopQuickPreview();
					Draft.Controls.Strength = FMath::Clamp(Value, 1, 8);
					Draft.Customize();
				})
		];
		Controls->AddSlot().AutoHeight().Padding(0, 4)
		[
			FloatControl(LOCTEXT("DurationS", "Duration (s)"), LOCTEXT("HowLongTheResponseStaysActive", "How long the response stays active. Leave time to press and release the trigger. Stop clears it immediately."),
				Draft.Settings.Duration, .1f, 5.f, .1f, [this]() { StopQuickPreview(); })
		];
	}
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 17))
				.Text(Guide.Name)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton).Text(LOCTEXT("Reset", "Reset")).ContentPadding(FMargin{10, 3})
				.ToolTipText(LOCTEXT("RestoreTheStartingValuesOfThis", "Restore the starting values of this preset. Saved assets stay unchanged."))
				.OnClicked_Lambda([this]()
				{
					StopQuickPreview();
					Quick.ResetPreset();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 14)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this, bGrip, Feel = Guide.Feel]()
			{
				const float Seconds = Quick.Seconds(Feedback);
				return FText::FromString(bGrip ? FString::Printf(TEXT("%s   ·   %.0f ms"), *Feel.ToString(), Seconds * 1000.f)
					: FString::Printf(TEXT("%s   ·   %.1f s"), *Feel.ToString(), Seconds));
			})
		]
		+ SVerticalBox::Slot().AutoHeight()[Controls]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed"))).Padding(FMargin{12, 9})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(LOCTEXT("DesignTip", "Design tip")).ColorAndOpacity(FStyleColors::AccentBlue)
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[Note(Guide.Tip)]
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::PresetTransport()
{
	const auto Ready = [this](bool bController)
	{
		return !Quick.Problem(View, Feedback, Quick.Index(), bController, bFocused, bPaused);
	};
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SBox).HeightOverride(4.f)
			[
				SNew(SProgressBar)
				.Percent_Lambda([this]() -> TOptional<float>
				{
					if (Quick.Playing() && Quick.Seconds(Feedback) < 0.f) { return {}; }
					return Quick.Progress();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.9f)
			[
				SNew(SBox)
				.ToolTipText_Lambda([this]()
				{
					const auto Problem = Quick.Problem(View, Feedback, Quick.Index(), true, bFocused, bPaused);
					return Problem ? *Problem : LOCTEXT("SendThisEffectToTheSelected", "Send this effect to the selected controller now. Press again to restart.");
				})
				[
					SNew(SButton).Tag(TEXT("SonyPadQuickPlay")).ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton")))
					.HAlign(HAlign_Center).VAlign(VAlign_Center).ContentPadding(FMargin{6, 9})
					.Text(LOCTEXT("PlayOnController", "Play on Controller"))
					.IsEnabled_Lambda([Ready]() { return Ready(true); })
					.OnClicked_Lambda([this]() { return PlayPreset(true); })
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.2f).Padding(6, 0)
			[
				SNew(SButton).Tag(TEXT("SonyPadQuickVisual")).HAlign(HAlign_Center).VAlign(VAlign_Center)
				.Text(LOCTEXT("PlayVisual", "Play Visual"))
				.ToolTipText(LOCTEXT("WatchTheTimingWithoutSendingAny", "Watch the timing without sending any controller output. Use the controller to judge strength."))
				.IsEnabled_Lambda([Ready]() { return Ready(false); })
				.OnClicked_Lambda([this]() { return PlayPreset(false); })
			]
			+ SHorizontalBox::Slot().FillWidth(.7f)
			[
				SNew(SButton).Tag(TEXT("SonyPadQuickStop")).HAlign(HAlign_Center).VAlign(VAlign_Center)
				.Text(LOCTEXT("Stop", "Stop"))
				.ToolTipText(LOCTEXT("EndThisPreviewAndReleaseIts", "End this preview and release its controller outputs."))
				.IsEnabled_Lambda([this]() { return Quick.Playing(); })
				.OnClicked_Lambda([this]() { StopQuickPreview(); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SHorizontalBox).IsEnabled_Lambda([this]() { return !bPaused; })
			+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 3, 0)
			[
				SNew(SButton).Tag(TEXT("SonyPadQuickEdit")).HAlign(HAlign_Center).ContentPadding(FMargin{6, 5})
				.Text(LOCTEXT("EditInAdvanced", "Edit in Advanced"))
				.ToolTipText(LOCTEXT("CopyTheseSettingsIntoANew", "Copy these settings into a new draft, or continue editing the same Feedback draft. You can return to Simple at any time."))
				.OnClicked(this, &SSonyGamepadTester::EditPreset)
			]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(3, 0, 0, 0)
			[
				SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin{6, 5})
				.Text(LOCTEXT("SaveAsDialog", "Save As…"))
				.ToolTipText_Lambda([this]()
				{
					return Quick.Page == EQuickPage::Grips ? LOCTEXT("CreateASonyHapticEffectWith", "Create a Sony Haptic Effect with this strength and balance.") :
						Quick.Page == EQuickPage::Triggers ? LOCTEXT("CreateASonyTriggerEffectWith", "Create a Sony Trigger Effect with this response, target and duration.") :
						LOCTEXT("SaveANewSonyFeedbackAsset", "Save a new Sony Feedback asset with the current mix and cues.");
				})
				.IsEnabled_Lambda([this]() { return Quick.Page != EQuickPage::Feedback || (Feedback.HasSources() && Feedback.bTimelineValid); })
				.OnClicked(this, &SSonyGamepadTester::SavePreset)
			]
		];
}
}

#undef LOCTEXT_NAMESPACE
