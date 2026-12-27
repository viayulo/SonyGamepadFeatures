#include "SonyPadFeedbackDraft.h"

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadPlots.h"
#include "SonyPadTriggerEffect.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
// Cue 1 is stored directly on the asset. Treat it like any other cue while planning edits.
void FFeedbackDraft::WriteCue(FSonyPadFeedbackSettings& Settings, int32 Index, const FSonyPadTriggerCue& Cue)
{
	if (Index)
	{
		Settings.TriggerCues[Index - 1] = Cue;
		return;
	}
	Settings.TriggerEffect = Cue.TriggerEffect;
	Settings.TriggerDelaySeconds = Cue.StartSeconds;
	Settings.TriggerDurationSeconds = Cue.DurationSeconds;
	Settings.FirstCueScale = Cue.StrengthScale;
	Settings.FirstCueMix = Cue.Mix;
	Settings.FirstCueStyle = Cue.Style;
}

namespace
{
[[nodiscard]] FFeedbackSpan CueSpan(const FSonyPadTriggerCue& Cue)
{
	const int64 Start = FFeedbackTimeline::Frames(Cue.StartSeconds);
	const float Duration = Cue.DurationSeconds > 0.f || !IsValid(Cue.TriggerEffect.Get())
		? Cue.DurationSeconds : Cue.TriggerEffect->Settings.Duration;
	return {Start, Start + FMath::Max<int64>(1, FFeedbackTimeline::Frames(Duration))};
}
}

FSonyPadTriggerCue FFeedbackDraft::ReadCue(const FSonyPadFeedbackSettings& Source, int32 Index)
{
	if (Index) { return Source.TriggerCues[Index - 1]; }
	FSonyPadTriggerCue Cue;
	Cue.TriggerEffect = Source.TriggerEffect;
	Cue.StartSeconds = Source.TriggerDelaySeconds;
	Cue.DurationSeconds = Source.TriggerDurationSeconds;
	Cue.StrengthScale = Source.FirstCueScale;
	Cue.Mix = Source.FirstCueMix;
	Cue.Style = Source.FirstCueStyle;
	return Cue;
}

void FFeedbackDraft::SelectAll(bool bAll)
{
	Selection.Reset();
	SelectionAnchor = bAll ? SelectedCue : INDEX_NONE;
	if (bAll)
	{
		for (int32 I = 0; I < CueCount(); ++I) { Selection.Add(I); }
	}
}

void FFeedbackDraft::SelectCue(int32 Index, bool bToggle, bool bRange, bool bRowOrder)
{
	if (Index < 0 || Index >= CueCount()) { return; }
	if (bRange && SelectionAnchor != INDEX_NONE)
	{
		// A list range follows its visible rows. A range on the ruler follows time across both lanes.
		const auto PositionOf = [this, bRowOrder](int32 I)
		{
			return bRowOrder ? int64{I} : FFeedbackTimeline::Frames(CueStart(I));
		};
		const int64 A = PositionOf(SelectionAnchor), B = PositionOf(Index);
		if (!bToggle) { Selection.Reset(); }
		for (int32 I = 0; I < CueCount(); ++I)
		{
			const int64 Frame = PositionOf(I);
			if (Frame >= FMath::Min(A, B) && Frame <= FMath::Max(A, B)) { Selection.Add(I); }
		}
		SelectedCue = Index;
		return;
	}

	if (!bToggle) { Selection.Reset(); }
	if (bToggle && Selection.Remove(Index))
	{
		if (Selection.IsEmpty()) { SelectionAnchor = INDEX_NONE; return; }
		if (SelectedCue == Index)
		{
			for (int32 I = 0; I < CueCount(); ++I)
			{
				if (IsSelected(I)) { SelectedCue = I; break; }
			}
		}
	}
	else
	{
		Selection.Add(Index);
		SelectedCue = Index;
	}
	SelectionAnchor = SelectedCue;
}

void FFeedbackDraft::RemoveCue()
{
	if (Selection.IsEmpty() || IsSelected(0) || HasLockedSelection()) { return; }
	const FEdit Step{*this, LOCTEXT("Remove", "Remove").ToString(), true};
	int32 First = SelectedCue;
	for (int32 I = CueCount() - 1; I > 0; --I)
	{
		if (!IsSelected(I)) { continue; }
		Settings().TriggerCues.RemoveAt(I - 1);
		First = I;
	}
	++Revision;
	SelectCue(First - 1);
	RebuildTimeline();
	SetCursor(TriggerStart());
	RevealCursor();
}

bool FFeedbackDraft::ApplyCues(FSonyPadFeedbackSettings&& Next, float Time)
{
	// Validate all sides together before stopping a preview or replacing any working data.
	FFeedbackTimeline Candidate;
	if (Next == Settings() || !Candidate.Build(Next)) { return false; }
	Settings() = MoveTemp(Next);
	Timeline = MoveTemp(Candidate);
	bTimelineValid = true;
	RefreshTimeline();
	SetCursor(Time);
	RevealCursor();
	return true;
}

// Keep authored order even when selection order and timeline order differ.
TArray<FSonyPadTriggerCue> FFeedbackDraft::GatherCues() const
{
	TArray<FSonyPadTriggerCue> Copies;
	if (!bTimelineValid) { return Copies; }
	Copies.Reserve(SelectionCount());
	for (int32 I = 0; I < CueCount(); ++I)
	{
		if (IsSelected(I)) { Copies.Add(ReadCue(I)); }
	}
	return Copies;
}

bool FFeedbackDraft::CopySelection()
{
	auto Copies = GatherCues();
	if (Copies.IsEmpty()) { return false; }
	Clipboard->Settings.TriggerCues = MoveTemp(Copies);
	return true;
}

bool FFeedbackDraft::PasteSelection(bool bDuplicate)
{
	auto Copies = bDuplicate ? GatherCues() : Clipboard->Settings.TriggerCues;
	if (Copies.IsEmpty()) { return false; }

	int64 First = MAX_int64, Last = 0;
	int32 Earliest = 0;
	for (int32 I = 0; I < Copies.Num(); ++I)
	{
		if (!IsValid(Copies[I].TriggerEffect.Get())) { return false; }
		const auto Span = CueSpan(Copies[I]);
		if (Span.Start < First) { First = Span.Start; Earliest = I; }
		Last = FMath::Max(Last, Span.End);
	}
	const int64 At = bDuplicate ? Last : FFeedbackTimeline::Frames(Cursor);
	if (At < 0 || At > Grips::MaxClipFrames) { return false; }
	const int32 Begin = !Settings().TriggerEffect && CueCount() == 1 ? 0 : CueCount();
	if (Begin == 0 && Style(0).bLocked) { return false; }
	auto Next = Settings();
	for (int32 I = 0; I < Copies.Num(); ++I)
	{
		auto& Cue = Copies[I];
		Cue.Style.bLocked = false;
		const int64 Frame = FFeedbackTimeline::Frames(Cue.StartSeconds) - First + At;
		if (Frame > Grips::MaxClipFrames) { return false; }
		Cue.StartSeconds = FFeedbackTimeline::Seconds(Frame);
		if (Begin + I == 0) { WriteCue(Next, 0, Cue); }
		else { Next.TriggerCues.Add(Cue); }
	}
	const FEdit Step{*this, bDuplicate ? LOCTEXT("Duplicate", "Duplicate").ToString() : LOCTEXT("PasteCues", "Paste cues").ToString(), bDuplicate};
	if (!ApplyCues(MoveTemp(Next), FFeedbackTimeline::Seconds(At))) { return false; }
	++Revision;
	SelectCue(Begin + Earliest);
	for (int32 I = Begin; I < CueCount(); ++I) { Selection.Add(I); }
	return true;
}

FSonyPadFeedbackSettings FFeedbackDraft::EditedCues(const FFeedbackCueEdit& Edit) const
{
	auto Next = Settings();
	for (const int32 Index : Selection)
	{
		auto Cue = ReadCue(Index);
		const auto Span = Edit.Transform(CueSpan(Cue));
		if (Edit.StartDelta) { Cue.StartSeconds = FFeedbackTimeline::Seconds(Span.Start); }
		// Moving keeps a zero override linked to the duration on its own source asset.
		if (Edit.StartDelta != Edit.EndDelta) { Cue.DurationSeconds = FFeedbackTimeline::Seconds(Span.End - Span.Start); }
		WriteCue(Next, Index, Cue);
	}
	return Next;
}

FFeedbackCueEdit FFeedbackDraft::ProposeCue(EFeedbackCueEdit Kind, float Seconds, bool bFree) const
{
	FFeedbackCueEdit Edit;
	if (!bTimelineValid || !IsSelected(SelectedCue) || !FMath::IsFinite(Seconds)) { return Edit; }
	Edit.Index = SelectedCue;
	// Distinguish a blocked drag from a click, which seeks and collapses a group selection.
	if (HasLockedSelection()) { return Edit; }
	const auto Active = CueSpan(ReadCue(SelectedCue));
	constexpr int64 Limit = Grips::MaxClipFrames;
	constexpr int64 Minimum = Grips::SampleRate / 1000;
	int64 Low = -Limit, High = Limit;
	for (const int32 Index : Selection)
	{
		const auto Span = CueSpan(ReadCue(Index));
		const int64 Length = Span.End - Span.Start;
		if (Kind != EFeedbackCueEdit::TrimEnd)
		{
			Low = FMath::Max(Low, -Span.Start);
			High = FMath::Min(High, Limit - Span.Start);
		}
		if (Kind == EFeedbackCueEdit::TrimStart)
		{
			Low = FMath::Max(Low, Length - Limit);
			High = FMath::Min(High, Length - Minimum);
		}
		else if (Kind == EFeedbackCueEdit::TrimEnd)
		{
			Low = FMath::Max(Low, Minimum - Length);
			High = FMath::Min(High, Limit - Length);
		}
	}
	if (Low > High) { return Edit; }
	const int64 At = FFeedbackTimeline::Frames(FMath::Clamp(bFree ? Seconds : Snap(Seconds), 0.f, 120.f));
	const int64 Origin = Kind == EFeedbackCueEdit::TrimEnd ? Active.End : Active.Start;
	const int64 Delta = FMath::Clamp(At - Origin, Low, High);
	if (Kind != EFeedbackCueEdit::TrimEnd) { Edit.StartDelta = Delta; }
	if (Kind != EFeedbackCueEdit::TrimStart) { Edit.EndDelta = Delta; }
	Edit.Span = Edit.Transform(Active);
	FFeedbackTimeline Preview;
	Edit.bAllowed = Preview.Build(EditedCues(Edit));
	return Edit;
}

bool FFeedbackDraft::CommitCue(const FFeedbackCueEdit& Edit)
{
	if (!Edit.bAllowed || Edit.Index != SelectedCue || !IsSelected(SelectedCue) || HasLockedSelection() || !bTimelineValid) { return false; }
	const FEdit Step{*this, Edit.StartDelta == Edit.EndDelta ? LOCTEXT("Move", "Move").ToString() :
		Edit.StartDelta ? LOCTEXT("TrimStart", "Trim start").ToString() : LOCTEXT("TrimEnd", "Trim end").ToString(), true};
	return ApplyCues(EditedCues(Edit), FFeedbackTimeline::Seconds(Edit.Span.Start));
}

bool FFeedbackDraft::NudgeSelection(int32 Direction)
{
	const FEdit Edit{*this, Direction < 0 ? LOCTEXT("NudgeEarlier", "Nudge earlier").ToString() : LOCTEXT("NudgeLater", "Nudge later").ToString(), true};
	const float Step = FMath::Max(1, SnapMilliseconds) * .001f;
	return CommitCue(ProposeCue(EFeedbackCueEdit::Move, TriggerStart() + Step * Direction, true));
}

TOptional<float> FFeedbackDraft::CueValue(EFeedbackField Field) const
{
	if (Selection.IsEmpty()) { return {}; }
	const auto Active = ReadCue(SelectedCue);
	if (Field == EFeedbackField::Start) { return Active.StartSeconds; }
	const auto Member = Field == EFeedbackField::Duration ? &FSonyPadTriggerCue::DurationSeconds : &FSonyPadTriggerCue::StrengthScale;
	for (const int32 Index : Selection)
	{
		if (ReadCue(Index).*Member != Active.*Member) { return {}; }
	}
	return Active.*Member;
}

bool FFeedbackDraft::SetCueValue(EFeedbackField Field, float Value)
{
	if (Selection.IsEmpty() || HasLockedSelection() || !FMath::IsFinite(Value) || Value < 0.f ||
		Value > (Field == EFeedbackField::Strength ? 1.f : 60.f)) { return false; }
	if (Field == EFeedbackField::Strength) { return SetCueStrength(SelectedCue, Value); }
	const FEdit Step{*this, Field == EFeedbackField::Start ? LOCTEXT("SetStart", "Set start").ToString() : LOCTEXT("SetDuration", "Set duration").ToString(), true};
	if (Selection.Num() > 1 && Field == EFeedbackField::Start)
	{
		return CommitCue(ProposeCue(EFeedbackCueEdit::Move, Value, true));
	}
	auto Next = Settings();
	for (const int32 Index : Selection)
	{
		auto Cue = ReadCue(Index);
		if (Field == EFeedbackField::Start) { Cue.StartSeconds = Value; }
		else { Cue.DurationSeconds = Value; }
		WriteCue(Next, Index, Cue);
	}
	if (Selection.Num() > 1) { return ApplyCues(MoveTemp(Next), TriggerStart()); }
	// Keep the existing single-cue editor usable for repairing incomplete or overlapping drafts.
	if (Next == Settings()) { return false; }
	Settings() = MoveTemp(Next);
	RebuildTimeline();
	if (bTimelineValid) { SetCursor(TriggerStart()); RevealCursor(); }
	return true;
}
}

#undef LOCTEXT_NAMESPACE
