#include "SonyPadFeedbackDraft.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "SonyPadFeedback.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
// The reflected settings retain their source references through GC. No WAV data or playback
// handles are copied, and the writable draft and saved baseline remain independent.
[[nodiscard]] TStrongObjectPtr<USonyPadFeedback> Snapshot(const FSonyPadFeedbackSettings& Settings)
{
	TStrongObjectPtr<USonyPadFeedback> Data{NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient)};
	Data->Settings = Settings;
	return Data;
}
}

FFeedbackDraft::FPosition FFeedbackDraft::Position() const
{
	return {Selection, SelectedCue, SelectionAnchor, Cursor};
}

FFeedbackDraft::FEdit::FEdit(FFeedbackDraft& InDraft, const FString& Label, bool bDescribeCues)
	: Draft{InDraft}, bOwner{!Draft.Pending}
{
	if (bOwner) { Draft.Pending.Emplace().Before = Draft.Position(); }
	auto& Step = *Draft.Pending;
	if (!Step.Label.IsEmpty()) { return; }
	if (!bDescribeCues)
	{
		Step.Label = Label;
		return;
	}
	const FText Action = FText::FromString(Label);
	Step.Label = Draft.SelectionCount() > 1
		? FText::Format(LOCTEXT("CueGroupAction", "{0} · {1} cues"), Action, Draft.SelectionCount()).ToString()
		: FText::Format(LOCTEXT("CueAction", "{0} · Cue {1}"), Action, Draft.SelectedCue + 1).ToString();
}

FFeedbackDraft::FEdit::~FEdit()
{
	if (bOwner) { Draft.CommitEdit(); }
}

void FFeedbackDraft::BeginGesture()
{
	if (Pending) { return; }
	bGesture = true;
	Pending.Emplace().Before = Position();
}

void FFeedbackDraft::EndGesture()
{
	if (!bGesture) { return; }
	bGesture = false;
	CommitEdit();
}

// Read the final value once at release, including clamping and snapping.
FString FFeedbackDraft::HistoryDetail(const FSonyPadFeedbackSettings& Before) const
{
	const auto Time = [](float Seconds) { return FString::Printf(TEXT("    %.3f s"), Seconds); };
	const auto Level = [](float Value) { return FString::Printf(TEXT("    %.2f"), Value); };
	const auto& After = Settings();
	// An inline strength drag may edit a row outside the current selection.
	if (Pending->StrengthCue != INDEX_NONE) { return Level(CueStrength(Pending->StrengthCue)); }
	if (Before.AudioDelaySeconds != After.AudioDelaySeconds) { return Time(After.AudioDelaySeconds); }
	for (const auto Field : {&FSonyPadFeedbackSettings::TriggerScale, &FSonyPadFeedbackSettings::GripScale,
		&FSonyPadFeedbackSettings::SpeakerScale, &FSonyPadFeedbackSettings::PanOffset})
	{
		if (Before.*Field != After.*Field) { return Level(After.*Field); }
	}
	if (After.TriggerCues.Num() < Before.TriggerCues.Num()) { return {}; }
	const auto Cue = ReadCue(SelectedCue);
	if (After.TriggerCues.Num() > Before.TriggerCues.Num()) { return Time(Cue.StartSeconds); }
	// A reorder can move the active cue to a different slot without changing its settings.
	// A horizontal drag can instead activate a different cue before it changes that slot.
	if (Pending->Before.Active != SelectedCue && ReadCue(Before, Pending->Before.Active) == Cue) { return {}; }
	const auto Old = ReadCue(Before, SelectedCue);
	if (Old.StartSeconds != Cue.StartSeconds) { return Time(Cue.StartSeconds); }
	if (Old.DurationSeconds != Cue.DurationSeconds)
	{
		return Cue.DurationSeconds == 0.f ? TEXT("    ") + LOCTEXT("SourceDuration", "Source duration").ToString() : Time(Cue.DurationSeconds);
	}
	if (Old.StrengthScale != Cue.StrengthScale) { return Level(Cue.StrengthScale); }
	return {};
}

void FFeedbackDraft::CommitEdit()
{
	const auto& Current = States[EditIndex];
	const bool bChanged = Current.Data->Settings != Settings();
	if (!Pending->Label.IsEmpty() && (bChanged || Current.Region != Region))
	{
		Pending->Data = bChanged ? Snapshot(Settings()) : Current.Data;
		Pending->After = Position();
		Pending->Region = Region;
		if (bChanged)
		{
			if (bTimelineValid) { Message.Reset(); }
			Pending->Label += HistoryDetail(Current.Data->Settings);
		}
		else if (Region.IsSet())
		{
			Pending->Label += FString::Printf(TEXT("    %.3f – %.3f s"), LoopStart(), LoopEnd());
		}
		// Drop the redo branch only once an edit has actually changed the working state.
		States.SetNum(EditIndex + 1, EAllowShrinking::No);
		States.Add(MoveTemp(*Pending));
		if (HistorySize() > MaxEdits)
		{
			States.RemoveAt(0, 1, EAllowShrinking::No);
			States[0].Label = LOCTEXT("OldestRetainedState", "Oldest retained state").ToString();
		}
		EditIndex = HistorySize();
	}
	Pending.Reset();
}

void FFeedbackDraft::ResetHistory()
{
	Pending.Reset();
	bGesture = false;
	States.Reset();
	EditIndex = 0;
	auto& Base = States.AddDefaulted_GetRef();
	Base.Data = Snapshot(Settings());
	Base.Region = Region;
	Base.Label = GetAsset() ? LOCTEXT("LoadedFeedback", "Loaded feedback").ToString() : LOCTEXT("NewFeedback", "New feedback").ToString();
}

const FString& FFeedbackDraft::HistoryLabel(int32 Index) const
{
	return States[States.IsValidIndex(Index) ? Index : 0].Label;
}

bool FFeedbackDraft::GoToEdit(int32 Index)
{
	if (Pending || InGesture() || !States.IsValidIndex(Index) || Index == EditIndex) { return false; }
	const auto& Target = States[Index];
	const auto& Where = Index < EditIndex ? States[Index + 1].Before : Target.After;
	++Revision;
	Settings() = Target.Data->Settings;
	Region = Target.Region;
	Selection = Where.Selected;
	SelectedCue = Where.Active;
	SelectionAnchor = Where.Anchor;
	Cursor = Where.Seconds;
	EditIndex = Index;
	RebuildTimeline();
	if (bTimelineValid) { RevealCursor(); }
	return true;
}
}

#undef LOCTEXT_NAMESPACE
