#include "SonyGamepadTester.h"

#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Math/Color.h"
#include "SonyGamepadTypes.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadFeedbackTimeline.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/StyleColors.h"
#include "Types/SlateEnums.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
bool SSonyGamepadTester::UpdatePreviewTriggers(const FFeedbackTimeline& Timeline)
{
	if (!View.bFeedbackActive) { return true; }
	const auto Result = Diagnostics().UpdateFeedbackTriggers(Timeline);
	if (Result == ESonyPadResult::Success) { return true; }
	if (Result == ESonyPadResult::Busy) { Error = LOCTEXT("AnotherTestOwnsARequiredTrigger", "Another test owns a required trigger. The mix is unchanged.").ToString(); }
	else { (void)HandleResult(Result); }
	return false;
}

void SSonyGamepadTester::SetCueStrength(int32 Index, float Value)
{
	Error.Reset();
	Notice.Reset();
	if (!Feedback.SetCueStrength(Index, Value) && Error.IsEmpty() && Feedback.CueStrength(Index) != Value)
	{
		Error = Feedback.EditLocked(Index) ? LOCTEXT("UnlockOrDeselectTheLockedCues", "Unlock or deselect the locked cues first.").ToString() :
			LOCTEXT("CheckTheStrengthAndSeparateOverlapping", "Check the strength and separate overlapping trigger cues.").ToString();
	}
}

FReply SSonyGamepadTester::ToggleCueMix(int32 Index, bool FSonyPadCueMix::* Flag)
{
	Error.Reset();
	Notice.Reset();
	if (Feedback.EditLocked(Index)) { Error = LOCTEXT("UnlockOrDeselectTheLockedCues", "Unlock or deselect the locked cues first.").ToString(); }
	else if (!Feedback.ToggleCueMix(Index, Flag) && Error.IsEmpty())
	{
		Error = LOCTEXT("ThatChangeWouldActivateOverlappingCues", "That change would activate overlapping cues. Separate the trigger blocks first.").ToString();
	}
	return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::SetDirectly);
}

FReply SSonyGamepadTester::PreviewTriggerCue(int32 Index)
{
	Error.Reset();
	Notice.Reset();
	FReply Reply = FReply::Handled();
	Reply.SetUserFocus(SharedThis(this), EFocusCause::SetDirectly);
	if (Feedback.PreviewingCue())
	{
		const bool bStop = Index == Feedback.PreviewCue();
		StopFeedbackPreview();
		if (bStop) { return Reply; }
	}
	if (Feedback.bVisual || View.bFeedbackActive)
	{
		Error = LOCTEXT("StopTheSequenceBeforePreviewingA", "Stop the sequence before previewing a single cue.").ToString();
		return Reply;
	}
	if (bFeedbackHardware && (!bFocused || !View.Selected || !View.Caps.bAdaptiveTriggers))
	{
		Error = LOCTEXT("SelectAControllerWithAdaptiveTriggers", "Select a controller with adaptive triggers or uncheck Controller to preview visually.").ToString();
		return Reply;
	}
	if (!Feedback.PlayCue(Index, FPlatformTime::Seconds(), bFeedbackHardware))
	{
		Error = LOCTEXT("CheckTheCueSTriggerEffect", "Check the cue's Trigger Effect, duration and strength, and raise the Triggers level above zero.").ToString();
		return Reply;
	}
	if (bFeedbackHardware)
	{
		const auto Result = Diagnostics().PreviewFeedbackCue(Feedback.Settings(), Index);
		if (Result != ESonyPadResult::Success)
		{
			Feedback.StopVisual();
			if (Result == ESonyPadResult::Busy) { Error = LOCTEXT("StopTheConflictingTriggerTestFirst", "Stop the conflicting trigger test first.").ToString(); }
			else { (void)HandleResult(Result); }
		}
	}
	return Reply;
}

TSharedRef<SWidget> SSonyGamepadTester::CueControls(int32 Index)
{
	const auto Switch = [this, Index](bool FSonyPadCueMix::* Flag, const TCHAR* Label, const FText& Hint)
	{
		return SNew(SBox).WidthOverride(22.f).HeightOverride(20.f)
		[
			SNew(SButton).IsFocusable(false).HAlign(HAlign_Center).VAlign(VAlign_Center).ContentPadding(0.f)
			.NormalPaddingOverride(FMargin{0}).PressedPaddingOverride(FMargin{0, 1, 0, 0})
			.ToolTipText(Hint)
			.IsEnabled_Lambda([this, Index]() { return !Feedback.EditLocked(Index) && !Feedback.InGesture(); })
			.ButtonColorAndOpacity_Lambda([this, Index, Flag]() -> FSlateColor
			{
				if (!(Feedback.CueMix(Index).*Flag)) { return FLinearColor::White; }
				return Flag == &FSonyPadCueMix::bMute ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
			})
			.OnClicked_Lambda([this, Index, Flag]() { return ToggleCueMix(Index, Flag); })
			[
				SNew(STextBlock).Text(FText::FromString(Label)).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
				.ColorAndOpacity_Lambda([this, Index, Flag]()
				{
					if (!(Feedback.CueMix(Index).*Flag)) { return FStyleColors::Foreground; }
					return Flag == &FSonyPadCueMix::bMute ? FStyleColors::AccentOrange : FStyleColors::AccentBlue;
				})
			]
		];
	};
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
		[
			SNew(SBox).WidthOverride(53.f).HeightOverride(20.f)
			[
				SNew(SSpinBox<float>).Tag(TEXT("SonyPadCueStrength"))
				.MinValue(0.f).MaxValue(1.f).Delta(.001f).MaxFractionalDigits(3)
				.ToolTipText(LOCTEXT("LiveStrength01DragOr", "Live strength (0–1). Drag or type a value. A selected row adjusts the group."))
				.IsEnabled_Lambda([this, Index]() { return !Feedback.EditLocked(Index); })
				.Value_Lambda([this, Index]() { return Feedback.CueStrength(Index); })
				.OnBeginSliderMovement_Lambda([this]() { Feedback.BeginGesture(); })
				.OnEndSliderMovement_Lambda([this](float) { Feedback.EndGesture(); })
				.OnValueChanged_Lambda([this, Index](float Value) { SetCueStrength(Index, Value); })
			]
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[Switch(&FSonyPadCueMix::bMute, TEXT("M"), LOCTEXT("MuteThisCueOrTheSelected", "Mute this cue or the selected group (M). Mute wins over solo. Saved with Feedback."))]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2, 0)
		[Switch(&FSonyPadCueMix::bSolo, TEXT("S"), LOCTEXT("SoloThisCueOrTheSelected", "Solo this cue or the selected group (S). Only soloed triggers play. Grip and speaker settings stay unchanged."))]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBox).WidthOverride(22.f).HeightOverride(20.f)
			[
				SNew(SButton).ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton")).IsFocusable(false)
				.ContentPadding(2.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
				.IsEnabled_Lambda([this]()
				{
					return !Feedback.InGesture() && (Feedback.PreviewingCue() || (!Feedback.bVisual && !View.bFeedbackActive));
				})
				.ToolTipText_Lambda([this, Index]()
				{
					return Feedback.PreviewCue() == Index ? LOCTEXT("StopCuePreviewSpace", "Stop cue preview (Space).") :
						LOCTEXT("PreviewOnlyThisCueNowSpace", "Preview only this cue now (Space). Ignores mute, solo, delay and loop. Uses the Controller switch.");
				})
				.OnClicked_Lambda([this, Index]() { return PreviewTriggerCue(Index); })
				[
					SNew(SImage).Image_Lambda([this, Index]()
					{
						return FAppStyle::GetBrush(Feedback.PreviewCue() == Index ? TEXT("Icons.Toolbar.Stop") : TEXT("Icons.Play"));
					})
					.ColorAndOpacity_Lambda([this, Index]()
					{
						return Feedback.PreviewCue() == Index ? FStyleColors::AccentRed : FStyleColors::AccentGreen;
					})
				]
			]
		];
}
}

#undef LOCTEXT_NAMESPACE
