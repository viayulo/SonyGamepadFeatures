#include "SonyGamepadTester.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "Input/PopupMethodReply.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Misc/Optional.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include <type_traits>

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
bool SSonyGamepadTester::SupportsKeyboardFocus() const
{
	return !bBrowserPreview && (Workspace == EWorkspace::Feedback || (Workspace == EWorkspace::Mixer && bTimeline));
}

FReply SSonyGamepadTester::OnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	// Clear the previous command status before the clicked control handles this event.
	if ((Workspace == EWorkspace::Mixer || Workspace == EWorkspace::Feedback) && Event.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Error.Reset();
		Notice.Reset();
	}
	return SCompoundWidget::OnPreviewMouseButtonDown(Geometry, Event);
}

FReply SSonyGamepadTester::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	// Text and numeric editors own their own clipboard and undo stack.
	if (!SupportsKeyboardFocus() || !HasKeyboardFocus() || Event.IsAltDown())
	{
		return SCompoundWidget::OnKeyDown(Geometry, Event);
	}
	const FKey Key = Event.GetKey();
	if (FSlateApplication::Get().IsDragDropping())
	{
		// Leave Escape to Slate for cancelling the drag. Keep edit shortcuts out of the level editor.
		return Key == EKeys::Escape ? FReply::Unhandled() : FReply::Handled();
	}
	const bool bFeedback = Workspace == EWorkspace::Feedback;
	const bool bBusy = bFeedback ? bPaused || Feedback.InGesture() : Mix.DragSpan || Mix.InGesture();
	const int32 SelectionCount = bFeedback ? Feedback.SelectionCount() : Mix.SelectionCount();
	if (bFeedback && !Event.IsShiftDown() && !Event.IsControlDown() &&
		(Key == EKeys::M || Key == EKeys::S || Key == EKeys::SpaceBar))
	{
		if (Event.IsRepeat() || bBusy) { return FReply::Handled(); }
		if (Key == EKeys::SpaceBar && Feedback.PreviewingCue()) { return PreviewTriggerCue(Feedback.PreviewCue()); }
		if (!SelectionCount) { return FReply::Handled(); }
		if (Key == EKeys::SpaceBar) { return PreviewTriggerCue(Feedback.SelectedCue); }
		return ToggleCueMix(Feedback.SelectedCue, Key == EKeys::M ? &FSonyPadCueMix::bMute : &FSonyPadCueMix::bSolo);
	}
	if (!Event.IsShiftDown() && !Event.IsControlDown() && Key == EKeys::F2)
	{
		if (!Event.IsRepeat() && !bBusy && SelectionCount == 1)
		{
			if (bFeedback) { SyncCueRows(); }
			const auto& Rows = bFeedback ? CueRows : TimelineRows;
			const int32 I = bFeedback ? Feedback.SelectedCue :
				Mix.Layers.IndexOfByPredicate([](const auto& Row) { return Row->bSelected; });
			if (Rows.IsValidIndex(I))
			{
				if (const auto Row = Rows[I].Pin()) { Row->BeginRename(); }
			}
		}
		return FReply::Handled();
	}
	if (Event.IsControlDown() && !Event.IsShiftDown() && Key == EKeys::L)
	{
		if (!Event.IsRepeat() && !bBusy && SelectionCount)
		{
			Error.Reset();
			Notice.Reset();
			if (bFeedback) { Feedback.ToggleSelectionLock(); }
			else { Mix.ToggleSelectionLock(); }
		}
		return FReply::Handled();
	}
	if (Event.IsControlDown() && !Event.IsShiftDown() && Key == EKeys::H)
	{
		const auto& Button = bFeedback ? FeedbackHistoryButton : MixHistoryButton;
		if (!Event.IsRepeat() && !bBusy && Button->IsEnabled()) { Button->SetIsOpen(true); }
		return FReply::Handled();
	}
	if (Event.IsControlDown() && (Key == EKeys::Z || (Key == EKeys::Y && !Event.IsShiftDown())))
	{
		// Consume even at the ends of history so this never falls through to a level transaction.
		if (bBusy || Event.IsRepeat()) { return FReply::Handled(); }
		const bool bRedo = Key == EKeys::Y || Event.IsShiftDown();
		const int32 Index = bFeedback ? Feedback.HistoryIndex() : Mix.HistoryIndex();
		return RestoreTimelineEdit(Index + (bRedo ? 1 : -1));
	}
	if (Event.IsShiftDown()) { return SCompoundWidget::OnKeyDown(Geometry, Event); }
	TOptional<ETimelineEdit> Action;
	if (Event.IsControlDown())
	{
		if (Key == EKeys::A) { Action = ETimelineEdit::All; }
		else if (Key == EKeys::C) { Action = ETimelineEdit::Copy; }
		else if (Key == EKeys::V) { Action = ETimelineEdit::Paste; }
		else if (Key == EKeys::D) { Action = ETimelineEdit::Duplicate; }
	}
	else if (Key == EKeys::Escape) { Action = ETimelineEdit::None; }
	else if (Key == EKeys::Delete) { Action = ETimelineEdit::Remove; }
	else if (Key == EKeys::Left) { Action = ETimelineEdit::Earlier; }
	else if (Key == EKeys::Right) { Action = ETimelineEdit::Later; }
	if (!Action.IsSet()) { return SCompoundWidget::OnKeyDown(Geometry, Event); }
	if (bBusy || (Event.IsRepeat() && *Action != ETimelineEdit::Earlier && *Action != ETimelineEdit::Later))
	{
		return FReply::Handled();
	}
	return bFeedback ? EditCues(*Action) : EditLayers(*Action);
}

FReply SSonyGamepadTester::RestoreTimelineEdit(int32 Index)
{
	if (Workspace == EWorkspace::Feedback)
	{
		if (bPaused || !Feedback.GoToEdit(Index)) { return FReply::Handled(); }
		Diagnostics().StopFeedback();
		SyncCueRows();
		if (Feedback.bTimelineValid && Feedback.HasSources() && Feedback.Timeline.End) { (void)Feedback.Render(); }
	}
	else
	{
		if (Workspace != EWorkspace::Mixer || !Mix.GoToEdit(Index)) { return FReply::Handled(); }
		RebuildMixerRows();
	}
	Error.Reset();
	Notice.Reset();
	FReply Reply = FReply::Handled();
	if (SupportsKeyboardFocus()) { Reply.SetUserFocus(SharedThis(this), EFocusCause::SetDirectly); }
	return Reply;
}

template <typename TimelineType>
TSharedRef<SWidget> SSonyGamepadTester::HistoryMenu(TimelineType& Track)
{
	FMenuBuilder Menu{true, nullptr};
	Menu.BeginSection(NAME_None, LOCTEXT("EditHistory", "Edit history"));
	for (int32 I = Track.HistorySize(); I >= 0; --I)
	{
		const bool bCurrent = I == Track.HistoryIndex();
		const auto Label = FString::Printf(TEXT("%02d    %s"), I, *Track.HistoryLabel(I));
		Menu.AddMenuEntry(FText::FromString(Label),
			bCurrent ? LOCTEXT("CurrentState", "Current state") : LOCTEXT("StopPreviewAndReturnToThis", "Stop preview and return to this state."),
			FSlateIcon{}, FUIAction{
				FExecuteAction::CreateSPLambda(SharedThis(this), [this, I, Target = Workspace]()
				{
					if (Workspace != Target) { return; }
					(void)RestoreTimelineEdit(I);
					if (SupportsKeyboardFocus()) { (void)FSlateApplication::Get().SetKeyboardFocus(SharedThis(this)); }
				}),
				FCanExecuteAction{}, FIsActionChecked::CreateLambda([bCurrent]() { return bCurrent; })},
			NAME_None, EUserInterfaceActionType::RadioButton);
	}
	Menu.EndSection();
	return Menu.MakeWidget();
}

template <typename TimelineType>
TSharedRef<SWidget> SSonyGamepadTester::HistoryTools(TimelineType& Track, TSharedPtr<SComboButton>& Button)
{
	const auto Step = [this, &Track](bool bRedo)
	{
		return SNew(SButton).ContentPadding(FMargin{8, 4})
			.NormalPaddingOverride(FMargin{1}).PressedPaddingOverride(FMargin{1, 2, 1, 0})
			.Text(bRedo ? LOCTEXT("Redo", "Redo") : LOCTEXT("Undo", "Undo"))
			.IsEnabled_Lambda([&Track, bRedo]() { return bRedo ? Track.CanRedo() : Track.CanUndo(); })
			.ToolTipText_Lambda([&Track, bRedo]()
			{
				const int32 I = Track.HistoryIndex() + (bRedo ? 1 : 0);
				if (I == 0 || I > Track.HistorySize())
				{
					return bRedo ? LOCTEXT("NothingToRedo", "Nothing to redo.") : LOCTEXT("NothingToUndo", "Nothing to undo.");
				}
				return FText::FromString(bRedo
					? FText::Format(LOCTEXT("Redo0CtrlYOrCtrl", "Redo {0} (Ctrl+Y or Ctrl+Shift+Z)"),
						FText::FromString(Track.HistoryLabel(I))).ToString()
					: FText::Format(LOCTEXT("Undo0CtrlZ", "Undo {0} (Ctrl+Z)"), FText::FromString(Track.HistoryLabel(I))).ToString());
			})
			.OnClicked_Lambda([this, &Track, bRedo]() { return RestoreTimelineEdit(Track.HistoryIndex() + (bRedo ? 1 : -1)); });
	};
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()[Step(false)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)[Step(true)]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SAssignNew(Button, SComboButton).Method(EPopupMethod::UseCurrentWindow)
			.IsEnabled_Lambda([&Track]() { return Track.HistorySize() && !Track.InGesture(); })
			.ToolTipText(LOCTEXT("ShowEditHistoryCtrlHRestoring", "Show edit history (Ctrl+H). Restoring an edit stops preview."))
			.OnGetMenuContent_Lambda([this, &Track]() { return HistoryMenu(Track); })
			.ButtonContent()
			[
				SNew(STextBlock).Text_Lambda([&Track]()
				{
					return FText::Format(LOCTEXT("History01", "History  {0}/{1}"), Track.HistoryIndex(), Track.HistorySize());
				})
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::MixerHistoryTools()
{
	return HistoryTools(Mix, MixHistoryButton);
}

#if WITH_DEV_AUTOMATION_TESTS
bool SSonyGamepadTester::ToggleHistoryForCapture(bool bOpen)
{
	const auto& Button = Workspace == EWorkspace::Feedback ? FeedbackHistoryButton : MixHistoryButton;
	if (Button->IsOpen() == bOpen) { return false; }
	Button->SetIsOpen(bOpen, false);
	return Button->IsOpen() == bOpen;
}
#endif

TOptional<FText> SSonyGamepadTester::LayerEditProblem(ETimelineEdit Action) const
{
	if (Action == ETimelineEdit::Paste || Action == ETimelineEdit::Duplicate)
	{
		return Mix.PasteError(Action == ETimelineEdit::Duplicate);
	}
	if (Action == ETimelineEdit::All) { return Mix.Layers.IsEmpty() ? LOCTEXT("AddAGripFirst", "Add a grip first.") : TOptional<FText>{}; }
	if (Action != ETimelineEdit::None && Action != ETimelineEdit::Copy && Mix.HasLockedLayers(true))
	{
		return LOCTEXT("UnlockOrDeselectTheLockedGrips", "Unlock or deselect the locked grips first.");
	}
	return Mix.SelectionCount() ? TOptional<FText>{} : LOCTEXT("SelectAGripLayerCtrlClick", "Select a grip layer. Ctrl-click toggles a layer. Shift-click selects a range.");
}

FReply SSonyGamepadTester::EditLayers(ETimelineEdit Action)
{
	Error.Reset();
	Notice.Reset();
	if (const auto Problem = LayerEditProblem(Action))
	{
		if (Action != ETimelineEdit::None) { Error = Problem->ToString(); }
		return FReply::Handled();
	}
	switch (Action)
	{
	case ETimelineEdit::All:
	case ETimelineEdit::None:
		Mix.SelectAll(Action == ETimelineEdit::All);
		break;
	case ETimelineEdit::Earlier:
	case ETimelineEdit::Later:
		Mix.NudgeSelection(Action == ETimelineEdit::Earlier ? -1 : 1);
		break;
	case ETimelineEdit::Copy:
		if (Mix.CopySelection()) { Notice = LOCTEXT("CopiedGripLayersMoveTheOrange", "Copied grip layers. Move the orange marker, then paste here or in another mix.").ToString(); }
		break;
	case ETimelineEdit::Paste:
	case ETimelineEdit::Duplicate:
		if (Mix.PasteSelection(Action == ETimelineEdit::Duplicate)) { RebuildMixerRows(true); }
		else { Error = Mix.Message; }
		break;
	case ETimelineEdit::Remove:
		Mix.RemoveSelected();
		RebuildMixerRows();
		break;
	}
	return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::SetDirectly);
}

TSharedRef<SWidget> SSonyGamepadTester::TimelineSelectionTools(EWorkspace Target)
{
	const bool bCues = Target == EWorkspace::Feedback;
	const auto Count = [this, bCues]() { return bCues ? Feedback.SelectionCount() : Mix.SelectionCount(); };
	const auto Problem = [this, bCues](ETimelineEdit Action) { return bCues ? CueEditProblem(Action) : LayerEditProblem(Action); };
	const auto Button = [this, bCues, Problem](ETimelineEdit Action, const FText& Label, const FText& HintText)
	{
		return SNew(SButton).ContentPadding(FMargin{8, 3}).HAlign(HAlign_Center)
			.NormalPaddingOverride(FMargin{1}).PressedPaddingOverride(FMargin{1, 2, 1, 0})
			.Text_Lambda([this, Action, Label, bCues]()
			{
				const int32 Copies = bCues ? Feedback.ClipboardCount() : Mix.ClipboardCount();
				if (Action == ETimelineEdit::Paste && Copies)
				{
					return FText::Format(LOCTEXT("Paste0", "Paste ({0})"), Copies);
				}
				return Label;
			})
			.IsEnabled_Lambda([Problem, Action]() { return !Problem(Action); })
			.ToolTipText_Lambda([Problem, Action, HintText]()
			{
				const auto Reason = Problem(Action);
				return Reason ? *Reason : HintText;
			})
			.OnClicked_Lambda([this, Action, bCues]() { return bCues ? EditCues(Action) : EditLayers(Action); });
	};
	const auto Toggle = [this](const FText& Label, bool FSonyPadHapticMixLayer::* Flag)
	{
		return SNew(SCheckBox).IsFocusable(false)
			.IsEnabled_Lambda([this]() { return Mix.SelectionCount() > 0 && !Mix.HasLockedLayers(true); })
			.ToolTipText(LOCTEXT("ApplyToSelectedGripLayersA", "Apply to selected grip layers. A dash means their settings differ."))
			.IsChecked_Lambda([this, Flag]()
			{
				int32 Enabled = 0;
				for (const auto& Row : Mix.Layers)
				{
					if (Row->bSelected && (*Row).*Flag) { ++Enabled; }
				}
				if (!Enabled) { return ECheckBoxState::Unchecked; }
				return Enabled == Mix.SelectionCount() ? ECheckBoxState::Checked : ECheckBoxState::Undetermined;
			})
			.OnCheckStateChanged_Lambda([this, Flag](ECheckBoxState State)
			{
				Error.Reset();
				Notice.Reset();
				Mix.SetSelectedFlag(Flag, State == ECheckBoxState::Checked);
			})
			[SNew(STextBlock).Text(Label)];
	};

	const auto Center = [this, bCues, Toggle]() -> TSharedRef<SWidget>
	{
		if (bCues) { return HistoryTools(Feedback, FeedbackHistoryButton); }
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[Toggle(LOCTEXT("Mute", "Mute"), &FSonyPadHapticMixLayer::bMute)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(10, 0)[Toggle(LOCTEXT("Solo", "Solo"), &FSonyPadHapticMixLayer::bSolo)]
			+ SHorizontalBox::Slot().AutoWidth()[Toggle(LOCTEXT("Loop", "Loop"), &FSonyPadHapticMixLayer::bLoop)];
	};

	return SNew(SBorder).Padding(FMargin{10, 3}).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel")))
		.IsEnabled_Lambda([this, bCues]() { return !bCues || (!bPaused && !Feedback.InGesture()); })
		.Visibility_Lambda([this, bCues]()
		{
			return bCues || (bTimeline && (!Mix.Layers.IsEmpty() || Mix.ClipboardCount())) ? EVisibility::Visible : EVisibility::Collapsed;
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
				.ColorAndOpacity_Lambda([Count]() { return Count() ? FStyleColors::AccentBlue : FStyleColors::Foreground; })
				.Text_Lambda([Count]() { return FText::Format(LOCTEXT("Value0Selected", "{0} selected"), Count()); })
				.ToolTipText(bCues ? LOCTEXT("CtrlClickTogglesACueShift", "Ctrl-click toggles a cue. Shift-click selects a range. A split cue counts once.")
					: LOCTEXT("SelectGripNamesOrClipsCtrl", "Select grip names or clips. Ctrl toggles a layer and Shift selects a range."))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[Button(ETimelineEdit::All, LOCTEXT("All", "All"), bCues ? LOCTEXT("SelectAllTriggerCuesCtrlA", "Select all trigger cues (Ctrl+A).") : LOCTEXT("SelectEveryGripLayerCtrlA", "Select every grip layer (Ctrl+A)."))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 14, 0)
			[Button(ETimelineEdit::None, LOCTEXT("None", "None"), LOCTEXT("ClearTheSelectionEsc", "Clear the selection (Esc)."))]
			+ SHorizontalBox::Slot().AutoWidth()
			[Button(ETimelineEdit::Earlier, LOCTEXT("Earlier", "Earlier"), LOCTEXT("MoveOneGridStepEarlierOr", "Move one grid step earlier, or 1 ms with snap off (Left)."))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[Button(ETimelineEdit::Later, LOCTEXT("Later", "Later"), LOCTEXT("MoveOneGridStepLaterOr", "Move one grid step later, or 1 ms with snap off (Right)."))]
			+ SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				Center()
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[Button(ETimelineEdit::Copy, LOCTEXT("Copy", "Copy"), LOCTEXT("CopyTheSelectionToTheTester", "Copy the selection to the tester clipboard (Ctrl+C)."))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
			[Button(ETimelineEdit::Paste, LOCTEXT("Paste", "Paste"), LOCTEXT("PasteAtThePlayheadAndPreserve", "Paste at the playhead and preserve relative timing (Ctrl+V)."))]
			+ SHorizontalBox::Slot().AutoWidth()
			[Button(ETimelineEdit::Duplicate, LOCTEXT("Duplicate", "Duplicate"), bCues ? LOCTEXT("RepeatAfterTheLatestSelectedEnd", "Repeat after the latest selected end (Ctrl+D).")
				: LOCTEXT("RepeatTheSelectionAfterItsLast", "Repeat the selection after its last clip. Open loops count once (Ctrl+D)."))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)
			[Button(ETimelineEdit::Remove, LOCTEXT("Remove", "Remove"), LOCTEXT("RemoveSelectedItemsFromTheWorking", "Remove selected items from the working copy (Delete)."))]
		];
}

template <typename TimelineType>
TSharedRef<SWidget> SSonyGamepadTester::BuildTimelineTools(TimelineType& Track)
{
	const auto SelectRegion = [this](float First, float End)
	{
		if constexpr (std::is_same_v<TimelineType, FFeedbackDraft>) { SetFeedbackLoop(First, End); }
		else { Mix.SetLoopRegion(First, End); }
	};
	const auto ZoomButton = [&Track](bool bIn)
	{
		return SNew(SBox).WidthOverride(27.f)
		[
			SNew(SButton).ContentPadding(FMargin{0.f}).HAlign(HAlign_Center).VAlign(VAlign_Center)
			.NormalPaddingOverride(FMargin{2.f}).PressedPaddingOverride(FMargin{2.f, 3.f, 2.f, 1.f})
			.ToolTipText(LOCTEXT("ZoomAroundTheMarkerOrView", "Zoom around the marker or view center. Ctrl+wheel zooms at the pointer."))
			.IsEnabled_Lambda([&Track, bIn]() { return bIn ? Track.Zoom() < Track.MaxZoom() : Track.Zoom() > 1.f; })
			.OnClicked_Lambda([&Track, bIn]()
			{
				const float Left = Track.ViewStart(), Width = Track.VisibleSeconds();
				const float Anchor = Track.SelectedSeconds();
				Track.SetZoom(Track.Zoom() * (bIn ? 2.f : .5f),
					Anchor >= Left && Anchor <= Left + Width ? Anchor : Left + Width * .5f);
				return FReply::Handled();
			})
			[
				SNew(SImage).Image(FAppStyle::GetBrush(bIn ? TEXT("Icons.Plus") : TEXT("Icons.Minus")))
			]
		];
	};
	const auto Endpoint = [&Track, SelectRegion](bool bStart)
	{
		return SNew(SBox).WidthOverride(77.f)
		[
			SNew(SSpinBox<float>).Delta(.001f).MinFractionalDigits(3).MaxFractionalDigits(3)
			.MinValue_Lambda([&Track, bStart]()
			{
				return TOptional<float>{bStart || !Track.LoopRegion().IsSet() ? 0.f : Track.LoopStart() + .001f};
			})
			.MaxValue_Lambda([&Track, bStart]()
			{
				const float End = Track.LoopRegion().IsSet() ? Track.LoopEnd() : Track.TimelineSeconds();
				return TOptional<float>{bStart ? End - .001f : Track.TimelineSeconds()};
			})
			.Value_Lambda([&Track, bStart]() { return bStart ? Track.LoopStart() : Track.LoopEnd(); })
			.OnBeginSliderMovement_Lambda([&Track]() { Track.BeginGesture(); })
			.OnEndSliderMovement_Lambda([&Track](float) { Track.EndGesture(); })
			.ToolTipText(bStart
				? LOCTEXT("LoopStartInSecondsShiftDrag", "Loop start in seconds. Shift+drag on the ruler to select a range.")
				: LOCTEXT("LoopEndInSecondsExclusiveDrag", "Loop end in seconds, exclusive. Drag either blue boundary on the ruler to adjust."))
			.OnValueChanged_Lambda([&Track, bStart, SelectRegion](float Time)
			{
				const float End = Track.LoopRegion().IsSet() ? Track.LoopEnd() : Track.TimelineSeconds();
				SelectRegion(bStart ? Time : Track.LoopStart(), bStart ? End : Time);
			})
		];
	};
	return SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(FMargin{10, 3})
		.IsEnabled_Lambda([this]() { return !std::is_same_v<TimelineType, FFeedbackDraft> || !bPaused; })
		.Visibility_Lambda([this]()
		{
			if constexpr (std::is_same_v<TimelineType, FFeedbackDraft>) { return EVisibility::Visible; }
			else { return bTimeline && !Mix.Layers.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; }
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[ZoomButton(false)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(48.f)
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9)).Justification(ETextJustify::Center)
					.Text_Lambda([&Track]() { return FText::FromString(FString::Printf(TEXT("%.0f×"), Track.Zoom())); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()[ZoomButton(true)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0)
			[
				SNew(SButton).Text(LOCTEXT("Fit", "Fit")).ContentPadding(FMargin{10, 2})
				.ToolTipText(LOCTEXT("ShowTheFullTimeline", "Show the full timeline."))
				.IsEnabled_Lambda([&Track]() { return Track.Zoom() > 1.f; })
				.OnClicked_Lambda([&Track]() { Track.SetZoom(1.f, 0.f); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(12, 0)
			[
				SNew(SSlider).StepSize(.01f)
				.ToolTipText(LOCTEXT("PanTheZoomedTimelineShiftWheel", "Pan the zoomed timeline. Shift+wheel also pans without moving the marker."))
				.IsEnabled_Lambda([&Track]() { return Track.Zoom() > 1.f; })
				.Value_Lambda([&Track]()
				{
					const float Range = Track.TimelineSeconds() - Track.VisibleSeconds();
					return Range > 0.f ? Track.ViewStart() / Range : 0.f;
				})
				.OnValueChanged_Lambda([&Track](float Value) { Track.PanTo(Value * (Track.TimelineSeconds() - Track.VisibleSeconds())); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 16, 0)
			[
				SNew(SBox).WidthOverride(128.f)
				[
					SNew(SComboButton)
					.ToolTipText(LOCTEXT("SnapMarkerClipAndRegionDrags", "Snap marker, clip and region drags to the grid. Hold Alt for a free drag. Numeric fields stay exact."))
					.OnGetMenuContent_Lambda([this, &Track]()
					{
						FMenuBuilder Menu{true, nullptr};
						for (const int32 Step : {0, 1, 5, 10, 25, 50, 100, 250, 500, 1000})
						{
							const auto Label = Step ? FString::Printf(TEXT("%d ms"), Step) : FString{LOCTEXT("Off", "Off").ToString()};
							Menu.AddMenuEntry(FText::FromString(Label), FText::GetEmpty(), FSlateIcon{},
								FUIAction{FExecuteAction::CreateSPLambda(SharedThis(this), [&Track, Step]() { Track.SnapMilliseconds = Step; })});
						}
						return Menu.MakeWidget();
					})
					.ButtonContent()
					[
						SNew(STextBlock).Text_Lambda([&Track]()
						{
							return FText::FromString(Track.SnapMilliseconds
								? FText::Format(LOCTEXT("Snap0Ms", "Snap   {0} ms"), Track.SnapMilliseconds).ToString() : FString{LOCTEXT("SnapOff", "Snap   Off").ToString()});
						})
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
			[
				SNew(STextBlock).Text(LOCTEXT("LoopInS", "Loop in (s)")).ColorAndOpacity(FStyleColors::AccentBlue)
			]
			+ SHorizontalBox::Slot().AutoWidth()[Endpoint(true)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 6, 0)
			[
				SNew(STextBlock).Text(LOCTEXT("OutS", "Out (s)")).ColorAndOpacity(FStyleColors::AccentBlue)
			]
			+ SHorizontalBox::Slot().AutoWidth()[Endpoint(false)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(9, 0, 5, 0)
			[
				SNew(SButton).ContentPadding(FMargin{10, 2}).Text(LOCTEXT("PlayLoop", "Play Loop"))
				.ToolTipText(LOCTEXT("RepeatTheBlueRegionUntilStopped", "Repeat the blue region until stopped. Shift+drag the ruler to select a region."))
				.IsEnabled_Lambda([this]()
				{
					if constexpr (std::is_same_v<TimelineType, FFeedbackDraft>)
					{
						return Feedback.HasSources() && Feedback.CanPlayLoop() && !Feedback.bVisual && !View.bFeedbackActive &&
							(!bFeedbackHardware || (bFocused && View.Selected));
					}
					else { return Mix.CanPlayLoop() && CanPlayMix(Mix.SpeakerInRegion()); }
				})
				.OnClicked_Lambda([this]()
				{
					if constexpr (std::is_same_v<TimelineType, FFeedbackDraft>) { return PlayFeedbackPreview(true); }
					else
					{
						Notice.Reset();
						LastMixTime = FPlatformTime::Seconds();
						return HandleResult(Mix.PlayLoop());
					}
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).ContentPadding(FMargin{7, 2}).Text(LOCTEXT("Clear", "Clear"))
				.ToolTipText(LOCTEXT("ClearTheLoopRegionAndStop", "Clear the loop region and stop repeating it."))
				.IsEnabled_Lambda([&Track]() { return Track.LoopRegion().IsSet(); })
				.OnClicked_Lambda([SelectRegion]() { SelectRegion(0.f, 0.f); return FReply::Handled(); })
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::MixerTimelineTools()
{
	return BuildTimelineTools(Mix);
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackTimelineTools()
{
	return BuildTimelineTools(Feedback);
}
}

#undef LOCTEXT_NAMESPACE
