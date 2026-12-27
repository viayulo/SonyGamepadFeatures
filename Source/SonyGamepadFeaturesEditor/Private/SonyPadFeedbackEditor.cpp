#include "SonyGamepadTester.h"

#include "AssetRegistry/AssetData.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/MessageDialog.h"
#include "Misc/Optional.h"
#include "PropertyCustomizationHelpers.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "SonyPadTriggerEffect.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Types/SlateEnums.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
bool SSonyGamepadTester::CanDiscardFeedback() const
{
	return !Feedback.HasEdits() || FMessageDialog::Open(EAppMsgType::YesNo,
		LOCTEXT("DiscardUnsavedChangesToSonyFeedback", "Discard unsaved changes to Sony Feedback?")) == EAppReturnType::Yes;
}

bool SSonyGamepadTester::LoadFeedback(USonyPadFeedback* Asset)
{
	if (!CanDiscardFeedback()) { return false; }
	Diagnostics().StopFeedback();
	Error.Reset();
	Feedback.Load(Asset);
	SyncCueRows();
	return true;
}

void SSonyGamepadTester::ChangeFeedback(const FText& Label, bool bRender)
{
	Diagnostics().StopFeedback();
	Error.Reset();
	Feedback.Changed(Label.ToString());
	if (bRender && Feedback.HasSources()) { (void)Feedback.Render(); }
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackSources()
{
	const auto Picker = [this]<typename T>(const FText& Label, TObjectPtr<T>& Source)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(98)[SNew(STextBlock).Text(Label)]]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(T::StaticClass()).DisplayThumbnail(false).AllowClear(true).DisplayUseSelected(true).DisplayBrowse(true)
				.ObjectPath_Lambda([&Source]() { return IsValid(Source.Get()) ? Source->GetPathName() : FString{}; })
				.OnObjectChanged_Lambda([this, &Source, Label](const FAssetData& Data)
				{
					auto* Asset = Cast<T>(Data.GetAsset());
					if (Data.IsValid() && !Asset) { return; }
					Source = Asset;
					auto& Cue = Feedback.Settings();
					if (Asset && T::StaticClass() == USonyPadHapticEffect::StaticClass()) { Cue.HapticMix = nullptr; }
					if (Asset && T::StaticClass() == USonyPadHapticMix::StaticClass()) { Cue.HapticEffect = nullptr; }
					ChangeFeedback(Label, true);
				})
			];
	};

	auto& Cue = Feedback.Settings();
	return SNew(SVerticalBox).IsEnabled_Lambda([this]() { return !bPaused; })
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SObjectPropertyEntryBox)
			.AllowedClass(USonyPadFeedback::StaticClass()).DisplayThumbnail(false)
			.AllowClear(true).DisplayUseSelected(true).DisplayBrowse(true)
			.ObjectPath_Lambda([this]()
			{
				const auto* Asset = Feedback.GetAsset();
				return Asset ? Asset->GetPathName() : FString{};
			})
			.OnObjectChanged_Lambda([this](const FAssetData& Data)
			{
				auto* Asset = Cast<USonyPadFeedback>(Data.GetAsset());
				if (!Data.IsValid() || Asset) { LoadFeedback(Asset); }
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 3)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("SaveAsDialog", "Save As…")).ContentPadding(FMargin{10, 3})
				.IsEnabled_Lambda([this]() { return Feedback.HasSources() && Feedback.bTimelineValid; })
				.OnClicked_Lambda([this]() { StopFeedbackPreview(); Feedback.Save(true); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0)
			[
				SNew(SButton).Text(LOCTEXT("Save", "Save")).ContentPadding(FMargin{10, 3})
				.IsEnabled_Lambda([this]() { return Feedback.GetAsset() && Feedback.HasSources() && Feedback.bTimelineValid && !Feedback.HasConflict(); })
				.OnClicked_Lambda([this]() { StopFeedbackPreview(); Feedback.Save(false); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).ContentPadding(FMargin{10, 3})
				.Text_Lambda([this]() { return Feedback.GetAsset() ? LOCTEXT("Reload", "Reload") : LOCTEXT("Reset", "Reset"); })
				.OnClicked_Lambda([this]() { LoadFeedback(Feedback.GetAsset()); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)
		[
			SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity_Lambda([this]() { return Feedback.HasConflict() || Feedback.HasEdits()
				? FStyleColors::Warning : FStyleColors::Foreground; })
			.Text_Lambda([this]()
			{
				if (Feedback.HasConflict()) { return LOCTEXT("AssetChangedReloadOrSaveA", "Asset changed. Reload or save a separate copy."); }
				if (!Feedback.Message.IsEmpty()) { return FText::FromString(Feedback.Message); }
				if (Feedback.HasEdits()) { return LOCTEXT("UnsavedFeedbackChanges", "Unsaved feedback changes."); }
				return Feedback.GetAsset() ? LOCTEXT("SaveUpdatesThisFeedbackAssetOnly", "Save updates this feedback asset only.")
					: LOCTEXT("ChooseATriggerAndOneHaptic", "Choose a trigger and one haptic source below.");
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 3)[Picker(LOCTEXT("HapticEffect", "Haptic Effect"), Cue.HapticEffect)]
		+ SVerticalBox::Slot().AutoHeight()[Picker(LOCTEXT("HapticMix", "Haptic Mix"), Cue.HapticMix)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[
			SNew(SCheckBox)
			.IsEnabled_Lambda([this]() { return IsValid(Feedback.Settings().HapticEffect.Get()); })
			.IsChecked_Lambda([this]() { return Feedback.Settings().bLoopEffect && Feedback.Settings().HapticEffect
				? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
			{
				Feedback.Settings().bLoopEffect = State == ECheckBoxState::Checked;
				ChangeFeedback(Feedback.Settings().bLoopEffect ? LOCTEXT("LoopEffectAudio", "Loop effect audio") : LOCTEXT("DisableAudioLoop", "Disable audio loop"), true);
			})
			.ToolTipText(LOCTEXT("RepeatTheSingleEffectSAudio", "Repeat the single effect's audio. Mixes keep their own loops. Triggers run once."))
			[SNew(STextBlock).Text(LOCTEXT("LoopEffectAudio", "Loop effect audio"))]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[FloatControl(LOCTEXT("AudioStartS", "Audio start (s)"), LOCTEXT("MoveGripsAndSoundTogetherAlign", "Move grips and sound together. Align the first impact with visible contact and trim leading silence in the WAV."),
			Cue.AudioDelaySeconds, 0.f, 60.f, .001f, [this]() { ChangeFeedback(LOCTEXT("AudioStart", "Audio start"), false); }, EWorkspace::Feedback)];
}

TOptional<FText> SSonyGamepadTester::CueEditProblem(ETimelineEdit Action) const
{
	if (Action == ETimelineEdit::All) { return Feedback.Settings().TriggerEffect ? TOptional<FText>{} : LOCTEXT("ChooseATriggerEffectFirst", "Choose a Trigger Effect first."); }
	if (Action == ETimelineEdit::Paste)
	{
		return Feedback.ClipboardCount() ? TOptional<FText>{} : LOCTEXT("CopyTriggerCuesInThisTester", "Copy trigger cues in this tester first.");
	}
	if (!Feedback.SelectionCount()) { return LOCTEXT("SelectANumberedTriggerCueFirst", "Select a numbered trigger cue first."); }
	if (Action == ETimelineEdit::None) { return {}; }
	if (Action != ETimelineEdit::Copy && Action != ETimelineEdit::Duplicate && Feedback.HasLockedSelection())
	{
		return LOCTEXT("UnlockOrDeselectTheLockedCues", "Unlock or deselect the locked cues first.");
	}
	if (Action == ETimelineEdit::Remove)
	{
		return Feedback.IsSelected(0) ? LOCTEXT("Cue1IsRequiredCtrlClick", "Cue 1 is required. Ctrl-click it to deselect it before removing other cues.") : TOptional<FText>{};
	}
	return Feedback.bTimelineValid ? TOptional<FText>{} : LOCTEXT("ChooseValidEffectsAndResolveAny", "Choose valid effects and resolve any trigger overlaps first.");
}

FReply SSonyGamepadTester::EditCues(ETimelineEdit Action)
{
	Error.Reset();
	Notice.Reset();
	if (const auto Problem = CueEditProblem(Action))
	{
		if (Action != ETimelineEdit::None) { Error = Problem->ToString(); }
		return FReply::Handled();
	}

	bool bEdited = false;
	switch (Action)
	{
	case ETimelineEdit::All:
	case ETimelineEdit::None:
		Feedback.SelectAll(Action == ETimelineEdit::All);
		break;
	case ETimelineEdit::Earlier:
	case ETimelineEdit::Later:
		bEdited = Feedback.NudgeSelection(Action == ETimelineEdit::Earlier ? -1 : 1);
		if (!bEdited) { Error = LOCTEXT("MoveBlockedByATriggerOverlap", "Move blocked by a trigger overlap or the 0–60 s start range.").ToString(); }
		break;
	case ETimelineEdit::Copy:
		if (Feedback.CopySelection()) { Notice = LOCTEXT("CopiedTriggerCuesPlaceThePlayhead", "Copied trigger cues. Place the playhead, then paste here or in another Feedback asset.").ToString(); }
		break;
	case ETimelineEdit::Paste:
	case ETimelineEdit::Duplicate:
		bEdited = Feedback.PasteSelection(Action == ETimelineEdit::Duplicate);
		if (!bEdited) { Error = LOCTEXT("NoCuesAddedCheckForOverlaps", "No cues added. Check for overlaps, missing effects or starts beyond 60 s.").ToString(); }
		break;
	case ETimelineEdit::Remove:
		Feedback.RemoveCue();
		bEdited = true;
		break;
	}
	if (bEdited)
	{
		Diagnostics().StopFeedback();
		SyncCueRows();
	}
	return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::SetDirectly);
}

void SSonyGamepadTester::RevealActiveCue()
{
	if (!View.bFeedbackActive && !Feedback.bVisual)
	{
		Feedback.SetCursor(Feedback.TriggerStart());
		Feedback.RevealCursor();
	}
}

void SSonyGamepadTester::SyncCueRows()
{
	if (!CueList) { return; }
	// Rows bind to slots, so a reorder or a same-size reload only changes their attributes.
	if (CueRows.Num() != Feedback.CueCount())
	{
		CueList->ClearChildren();
		CueRows.Reset();
		LastVisibleCue = INDEX_NONE;
		for (int32 I = 0; I < Feedback.CueCount(); ++I)
		{
			const auto Row = SNew(SSonyPadLayerRow).Feedback(&Feedback).Number(I + 1)
				.FocusTarget(SharedThis(this)).ScrollBox(CueList)
				.OnActivated(this, &SSonyGamepadTester::RevealActiveCue)
				.OnReordered(this, &SSonyGamepadTester::SyncCueRows)
				[CueControls(I)];
			CueRows.Add(Row);
			CueList->AddSlot()[Row];
		}
	}
	if (LastVisibleCue != Feedback.SelectedCue && CueRows.IsValidIndex(Feedback.SelectedCue))
	{
		LastVisibleCue = Feedback.SelectedCue;
		CueList->ScrollDescendantIntoView(CueRows[LastVisibleCue].Pin(), false);
	}
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackCueHeader()
{
	const auto Arrow = [this](int32 Step)
	{
		return SNew(SButton).Text(FText::FromString(Step < 0 ? TEXT("‹") : TEXT("›"))).ContentPadding(FMargin{9, 1})
			.IsEnabled_Lambda([this, Step]()
			{
				const int32 Next = Feedback.SelectedCue + Step;
				return Feedback.IsCue(Next);
			})
			.OnClicked_Lambda([this, Step]()
			{
				Feedback.SelectCue(Feedback.SelectedCue + Step);
				RevealActiveCue();
				return FReply::Handled().SetUserFocus(SharedThis(this));
			});
	};
	return SNew(SHorizontalBox).IsEnabled_Lambda([this]() { return !bPaused; })
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
		[SNew(STextBlock).Text(LOCTEXT("TriggerCues", "Trigger cues")).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))]
		+ SHorizontalBox::Slot().AutoWidth()[Arrow(-1)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0).VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text_Lambda([this]()
			{
				return FText::FromString(FString::Printf(TEXT("%d / %d"), Feedback.SelectedCue + 1, Feedback.CueCount()));
			})
		]
		+ SHorizontalBox::Slot().AutoWidth()[Arrow(1)]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
		[
			SNew(SButton).Text(LOCTEXT("Cue", "+ Cue")).ContentPadding(FMargin{9, 1})
			.ToolTipText(LOCTEXT("AppendTheActiveResponseAfterThe", "Append the active response after the last cue. Duplicate repeats the entire selection."))
			.IsEnabled_Lambda([this]() { return Feedback.SelectionCount() && IsValid(Feedback.TriggerAsset().Get()); })
			.OnClicked_Lambda([this]()
			{
				Diagnostics().StopFeedback();
				Feedback.AddCue();
				SyncCueRows();
				Error.Reset();
				return FReply::Handled().SetUserFocus(SharedThis(this));
			})
		];
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackCues()
{
	const auto Field = [this](const FText& Name, const FText& Hint, float Max, EFeedbackField Kind)
	{
		const auto SetValue = [this, Kind](float Value)
		{
			const auto Current = Feedback.CueValue(Kind);
			if (!Feedback.SelectionCount() || (Current.IsSet() && *Current == Value)) { return; }
			if (Kind == EFeedbackField::Strength) { SetCueStrength(Feedback.SelectedCue, Value); return; }
			Error.Reset();
			if (Feedback.SetCueValue(Kind, Value)) { Diagnostics().StopFeedback(); }
			else { Error = LOCTEXT("ChangeBlockedCheckTheSelectedCues", "Change blocked. Check the selected cues for overlap or out-of-range values.").ToString(); }
		};
		return SNew(SVerticalBox)
			.IsEnabled_Lambda([this]() { return Feedback.SelectionCount() > 0 && !Feedback.HasLockedSelection(); })
			.ToolTipText(Hint)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
			[
				SNew(STextBlock).Text_Lambda([this, Kind, Name]()
				{
					return Kind == EFeedbackField::Start && Feedback.SelectionCount() > 1
						? FText::Format(LOCTEXT("Cue0StartS", "Cue {0} start (s)"), Feedback.SelectedCue + 1)
						: Name;
				})
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed"))).Padding(0)
				[
					SNew(SNumericEntryBox<float>).AllowSpin(true).MinValue(0.f).MaxValue(Max).Delta(.001f).MaxFractionalDigits(3)
					.UndeterminedString(LOCTEXT("Mixed", "Mixed"))
					.OnBeginSliderMovement_Lambda([this]() { Feedback.BeginGesture(); })
					.OnEndSliderMovement_Lambda([this](float) { Feedback.EndGesture(); })
					.Value_Lambda([this, Kind]() { return Feedback.CueValue(Kind); })
					.OnValueChanged_Lambda([this, SetValue, Kind](float Value)
					{
						// Mixed fields use a text editor. Wait for the complete number before replacing all values.
						if (Feedback.CueValue(Kind).IsSet()) { SetValue(Value); }
					})
					.OnValueCommitted_Lambda([SetValue](float Value, ETextCommit::Type) { SetValue(Value); })
				]
			];
	};

	const auto Rows = SAssignNew(CueList, SScrollBox);
	SyncCueRows();
	return SNew(SVerticalBox).IsEnabled_Lambda([this]() { return !bPaused; })
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight(96.f)[Rows]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 3)
		[
			SNew(SHorizontalBox)
			.ToolTipText(LOCTEXT("TheActiveCueSSourceSelect", "The active cue's source. Select just this cue to replace it."))
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(98.f)
				.Visibility_Lambda([this]() { return Feedback.SelectionCount() == 1 ? EVisibility::Visible : EVisibility::Collapsed; })
				[SNew(STextBlock).Text(LOCTEXT("TriggerEffectLabel", "Trigger Effect"))]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 5, 0)
			[
				SNew(SButton).ContentPadding(FMargin{7, 3})
				.Text_Lambda([this]() { return Feedback.SelectionCount() ? LOCTEXT("OnlyThisCue", "Only this cue") : LOCTEXT("Select", "Select"); })
				.Visibility_Lambda([this]() { return Feedback.SelectionCount() == 1 ? EVisibility::Collapsed : EVisibility::Visible; })
				.ToolTipText(LOCTEXT("SelectJustTheCueShownHere", "Select just the cue shown here to edit its Trigger Effect."))
				.OnClicked_Lambda([this]()
				{
					Feedback.SelectCue(Feedback.SelectedCue);
					return FReply::Handled().SetUserFocus(SharedThis(this));
				})
			]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SObjectPropertyEntryBox)
				.IsEnabled_Lambda([this]() { return Feedback.SelectionCount() == 1 && !Feedback.HasLockedSelection(); })
				.AllowedClass(USonyPadTriggerEffectAsset::StaticClass()).DisplayThumbnail(false)
				.AllowClear(true).DisplayUseSelected(true).DisplayBrowse(true)
				.ObjectPath_Lambda([this]()
				{
					const auto* Asset = Feedback.TriggerAsset().Get();
					return IsValid(Asset) ? Asset->GetPathName() : FString{};
				})
				.OnObjectChanged_Lambda([this](const FAssetData& Data)
				{
					auto* Asset = Cast<USonyPadTriggerEffectAsset>(Data.GetAsset());
					if (Data.IsValid() && !Asset) { return; }
					if (Feedback.SetTriggerAsset(Asset))
					{
						Diagnostics().StopFeedback();
						Error.Reset();
						if (Feedback.HasSources()) { (void)Feedback.Render(); }
					}
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[Field(LOCTEXT("StartS", "Start (s)"), LOCTEXT("SetTheActiveCueSStart", "Set the active cue's start and shift the selection by the same amount."), 60.f, EFeedbackField::Start)]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(6, 0)
			[Field(LOCTEXT("DurationS", "Duration (s)"), LOCTEXT("SetAllSelectedDurationsZeroUses", "Set all selected durations. Zero uses each source duration."), 60.f, EFeedbackField::Duration)]
			+ SHorizontalBox::Slot().FillWidth(1)
			[Field(LOCTEXT("Strength", "Strength"), LOCTEXT("AdjustTheSelectedCuesDuringPlayback", "Adjust the selected cues during playback. Zero silences them until you raise the strength."), 1.f, EFeedbackField::Strength)]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackLevels()
{
	auto& Cue = Feedback.Settings();
	const auto Level = [this](const FText& Name, const FText& Hint, float& Value, float Minimum = 0.f)
	{
		return FloatControl(Name, Hint, Value, Minimum, 1.f, .01f,
			[this, Name]() { ChangeFeedback(Name, false); }, EWorkspace::Feedback);
	};
	return SNew(SVerticalBox).IsEnabled_Lambda([this]() { return !bPaused; })
		+ SVerticalBox::Slot().AutoHeight()
		[
			FloatControl(LOCTEXT("Triggers", "Triggers"), LOCTEXT("AdjustAllTriggerResponsesDuringPlayback", "Adjust all trigger responses during playback."), Cue.TriggerScale,
				0.f, 1.f, .01f, {}, EWorkspace::Feedback, [this](float Value)
				{
					Error.Reset();
					Notice.Reset();
					if (!Feedback.SetTriggerScale(Value) && Error.IsEmpty() && Feedback.Settings().TriggerScale != Value)
					{
						Error = LOCTEXT("SeparateOverlappingTriggerCuesBeforeRaising", "Separate overlapping trigger cues before raising the trigger level.").ToString();
					}
				})
		]
		+ SVerticalBox::Slot().AutoHeight()
		[Level(LOCTEXT("Grips", "Grips"), LOCTEXT("ScaleAllEnabledGripLayersIf", "Scale all enabled grip layers. If a hit gets buried, lower the competing texture in Live Mixer first."), Cue.GripScale)]
		+ SVerticalBox::Slot().AutoHeight()
		[Level(LOCTEXT("Speaker", "Speaker"), LOCTEXT("CompareTheImpactWithAndWithout", "Compare the impact with and without sound. Zero skips the speaker so you can judge the grips alone."), Cue.SpeakerScale)]
		+ SVerticalBox::Slot().AutoHeight()
		[Level(LOCTEXT("PanOffset", "Pan offset"), LOCTEXT("OffsetTheAuthoredGripBalance", "Offset the authored grip balance."), Cue.PanOffset, -1.f)];
}

void SSonyGamepadTester::StopFeedbackPreview()
{
	const bool bSingle = Feedback.PreviewingCue();
	Diagnostics().StopFeedback();
	Feedback.StopVisual();
	if (bSingle) { return; }
	Feedback.SetCursor(0.f);
	Feedback.RevealCursor();
}

void SSonyGamepadTester::SetFeedbackLoop(float First, float End)
{
	Feedback.SetLoopRegion(First, End);
	if (View.FeedbackRegion.IsSet() && View.FeedbackRegion != Feedback.LoopRegion())
	{
		Diagnostics().StopFeedback();
	}
	Error.Reset();
}

FReply SSonyGamepadTester::PlayFeedbackPreview(bool bLoop)
{
	Error.Reset();
	const auto Region = bLoop ? Feedback.LoopRegion() : FMixLoopRegion{};
	if (!bFeedbackHardware)
	{
		if (!Feedback.PlayVisual(FPlatformTime::Seconds(), bLoop)) { Error = LOCTEXT("CheckTheSelectedRangeAndFeedback", "Check the selected range and feedback sources.").ToString(); }
		return FReply::Handled();
	}
	if (bLoop && !Feedback.Render(Region)) { return FReply::Handled(); }
	const auto Result = Diagnostics().PreviewFeedback(Feedback.Settings(), bLoop ? 0.f : Feedback.Cursor, Region);
	if (Result == ESonyPadResult::Busy || Result == ESonyPadResult::InvalidArgument)
	{
		Error = Result == ESonyPadResult::Busy ? LOCTEXT("StopTheConflictingPreviewBeforePlaying", "Stop the conflicting preview before playing feedback.").ToString()
			: LOCTEXT("CheckCueTimingAndSourceSettings", "Check cue timing and source settings.").ToString();
		return FReply::Handled();
	}
	if (View.bFeedbackActive)
	{
		Feedback.SetCursor(View.FeedbackSeconds);
		Feedback.RevealCursor();
	}
	return HandleResult(Result);
}

void SSonyGamepadTester::SeekFeedback(float Seconds)
{
	if (Feedback.PreviewingCue()) { StopFeedbackPreview(); }
	const auto Region = Feedback.bVisualLoop ? Feedback.LoopRegion() : View.FeedbackRegion;
	if (Region.IsSet())
	{
		Seconds = FMath::Clamp(Seconds, FFeedbackTimeline::Seconds(Region.First), FFeedbackTimeline::Seconds(Region.End - 1));
	}
	Feedback.SetCursor(Seconds);
	Feedback.RevealCursor();
	if (View.bFeedbackActive)
	{
		const auto Result = Diagnostics().ControlFeedback(EFeedbackControl::Seek, Feedback.Cursor);
		(void)HandleResult(Result);
		if (Result != ESonyPadResult::Success && Result != ESonyPadResult::Pending)
		{
			Feedback.SetCursor(View.FeedbackSeconds);
			return;
		}
	}
	if (Feedback.HasSources() && Feedback.bTimelineValid) { (void)Feedback.Render(Region); }
}

FText SSonyGamepadTester::FeedbackStatus() const
{
	if (Feedback.PreviewingCue())
	{
		return FText::Format(LOCTEXT("TriggerOnlyStatus", "{0}  ·  {1}  ·  {2} / {3} s  ·  {4}  ·  Triggers only"),
			Feedback.bVisualPaused || View.bFeedbackPaused ? LOCTEXT("Paused", "Paused") : LOCTEXT("CuePreview", "Cue preview"),
			FText::FromString(Feedback.CueName(Feedback.PreviewCue()).Left(36)),
			FText::FromString(FString::Printf(TEXT("%.3f"), Feedback.CueElapsed())),
			FText::FromString(FString::Printf(TEXT("%.3f"), Feedback.CueDuration())),
			Feedback.bVisual ? LOCTEXT("Visual", "Visual") : LOCTEXT("Controller", "Controller"));
	}
	if (!Feedback.HasSources()) { return LOCTEXT("ChooseATriggerEffectAndOne", "Choose a Trigger Effect and one haptic source."); }
	if (!Feedback.bTimelineValid) { return LOCTEXT("CheckTheTriggerCuesBeforePlayback", "Check the trigger cues before playback."); }
	if (View.FeedbackRegion.IsSet() || Feedback.bVisualLoop)
	{
		return FText::FromString(FString::Printf(TEXT("%s   %.3f – %.3f s   ·   %s"),
			View.bFeedbackPaused || Feedback.bVisualPaused ? *LOCTEXT("LoopPaused", "Loop paused").ToString() : *LOCTEXT("Looping", "Looping").ToString(),
			Feedback.LoopStart(), Feedback.LoopEnd(), Feedback.bVisualLoop ? *LOCTEXT("VisualOnly", "Visual only").ToString() : *LOCTEXT("Controller", "Controller").ToString()));
	}
	if (View.bFeedbackPaused || Feedback.bVisualPaused) { return LOCTEXT("PausedDragThePlayheadToChange", "Paused. Drag the playhead to change the resume position."); }
	if (View.bFeedbackActive) { return LOCTEXT("PlayingOnTheControllerAdjustStrength", "Playing on the controller. Adjust strength, mute or solo without interrupting playback."); }
	if (Feedback.bVisual) { return LOCTEXT("VisualPreviewOnlyAdjustStrengthMute", "Visual preview only. Adjust strength, mute or solo as the playhead moves."); }
	if (!Feedback.Timeline.End) { return LOCTEXT("NoActiveOutputsCheckMuteSolo", "No active outputs. Check mute, solo and levels, or preview a cue with Space."); }
	if (FFeedbackTimeline::Frames(Feedback.Cursor) >= Feedback.Timeline.End)
	{
		return LOCTEXT("OnlyMutedCuesRemainRewindTo", "Only muted cues remain. Rewind to play the sequence, or press Space to preview the active cue.");
	}
	if (Feedback.LoopRegion().IsSet() && !Feedback.CanPlayLoop())
	{
		return LOCTEXT("TheLoopContainsNoActiveCues", "The loop contains no active cues. Move its endpoints or clear the selection.");
	}
	if (!Notice.IsEmpty()) { return FText::FromString(Notice); }
	if (Feedback.HasLockedSelection()) { return LOCTEXT("SelectionIncludesLockedCuesUnlockThem", "Selection includes locked cues. Unlock them or select only unlocked cues to edit."); }
	if (!bFeedbackHardware) { return LOCTEXT("MMutesSSolosSpacePreviews", "M mutes. S solos. Space previews one cue. F2 renames. Ctrl+L toggles locks."); }
	if (!View.Selected) { return LOCTEXT("SelectADualSenseOrUseVisual", "Select a DualSense or use visual playback."); }
	const auto& T = Feedback.Timeline;
	const auto Frame = FFeedbackTimeline::Frames(Feedback.Cursor);
	if (FMath::Max(T.TriggerEnd(0), T.TriggerEnd(1)) > Frame && !View.Caps.bAdaptiveTriggers)
	{
		return LOCTEXT("AdaptiveTriggersAreUnavailable", "Adaptive triggers are unavailable.");
	}
	if (T.Speaker.End > Frame && !View.Caps.bSynchronizedAudio)
	{
		return LOCTEXT("CheckSonyPadEnableHapticsAndTheControllerAudio", "Check -SonyPadEnableHaptics and the controller audio route.");
	}
	if (T.GripEnd > Frame && !View.Caps.bWaveformHaptics) { return GripStatus(); }
	return LOCTEXT("PlaySendsTheRemainingCuesTo", "Play sends the remaining cues to the selected controller.");
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackTransport()
{
	const auto Active = [this]() { return Feedback.bVisual || View.bFeedbackActive; };
	const auto Paused = [this]() { return Feedback.bVisualPaused || View.bFeedbackPaused; };
	return SNew(SVerticalBox).IsEnabled_Lambda([this]() { return !bPaused; })
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SSonyPadFeedbackTimeline).Draft(&Feedback).FocusTarget(SharedThis(this))
			.ToolTipText(LOCTEXT("CtrlClickTogglesCuesShiftClick", "Ctrl-click toggles cues. Shift-click selects by time. Drag to move or trim the selection. Shift+drag selects a loop."))
			.OnSeek_Lambda([this]() { SeekFeedback(Feedback.Cursor); })
			.OnRegion_Lambda([this](float First, float End) { SetFeedbackLoop(First, End); })
			.OnCueChanged_Lambda([this]()
			{
				Diagnostics().StopFeedback();
				Error.Reset();
				if (Feedback.HasSources()) { (void)Feedback.Render(); }
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 7, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return bFeedbackHardware ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.IsEnabled_Lambda([Active]() { return !Active(); })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bFeedbackHardware = State == ECheckBoxState::Checked; Error.Reset(); })
				.ToolTipText(LOCTEXT("EnableControllerOutputLeaveUncheckedFor", "Enable controller output. Leave unchecked for visual playback."))
				[SNew(STextBlock).Text(LOCTEXT("Controller", "Controller"))]
			]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(8, 0, 0, 0)
			[
				SNew(SButton).ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton")))
				.Text_Lambda([this]() { return bFeedbackHardware ? LOCTEXT("PlayFeedback", "Play Feedback") : LOCTEXT("PlayVisual", "Play Visual"); })
				.ContentPadding(FMargin{4, 4}).HAlign(HAlign_Center)
				.IsEnabled_Lambda([this, Active]()
				{
					return !Active() && Feedback.HasSources() && Feedback.bTimelineValid &&
						FFeedbackTimeline::Frames(Feedback.Cursor) < Feedback.Timeline.End &&
						(!bFeedbackHardware || (bFocused && View.Selected));
				})
				.OnClicked_Lambda([this]() { return PlayFeedbackPreview(false); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0)
			[
				SNew(SButton).Text_Lambda([Paused]() { return Paused() ? LOCTEXT("Resume", "Resume") : LOCTEXT("Pause", "Pause"); })
				.ContentPadding(FMargin{7, 4}).IsEnabled_Lambda(Active)
				.OnClicked_Lambda([this]()
				{
					if (Feedback.bVisual)
					{
						Feedback.PauseVisual(FPlatformTime::Seconds());
						return FReply::Handled();
					}
					return HandleResult(Diagnostics().ControlFeedback(View.bFeedbackPaused ? EFeedbackControl::Resume : EFeedbackControl::Pause));
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("Stop", "Stop")).ContentPadding(FMargin{7, 4})
				.IsEnabled_Lambda(Active)
				.OnClicked_Lambda([this]() { StopFeedbackPreview(); Error.Reset(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0)
			[
				SNew(SButton).Text(FText::FromString(TEXT("|◀"))).ContentPadding(FMargin{7, 4})
				.ToolTipText(LOCTEXT("ReturnToTheBeginningWithoutChanging", "Return to the beginning without changing the playback state."))
				.OnClicked_Lambda([this]() { SeekFeedback(0.f); return FReply::Handled(); })
			]
		];
}
}

#undef LOCTEXT_NAMESPACE
