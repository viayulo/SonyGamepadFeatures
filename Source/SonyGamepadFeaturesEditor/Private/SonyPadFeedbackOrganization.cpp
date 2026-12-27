#include "SonyPadFeedbackDraft.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTimelineView.h"
#include "SonyPadTriggerEffect.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
const FSonyPadCueStyle& FFeedbackDraft::Style(int32 Index) const
{
	static const FSonyPadCueStyle Empty{};
	if (!IsCue(Index)) { return Empty; }
	return Index ? Settings().TriggerCues[Index - 1].Style : Settings().FirstCueStyle;
}

FSonyPadCueStyle& FFeedbackDraft::MutableStyle(int32 Index)
{
	return Index ? Settings().TriggerCues[Index - 1].Style : Settings().FirstCueStyle;
}

FString FFeedbackDraft::CueName(int32 Index) const
{
	if (!IsCue(Index)) { return {}; }
	const auto& Name = Style(Index).Name;
	if (!Name.IsEmpty()) { return Name; }
	const auto* Effect = Index ? Settings().TriggerCues[Index - 1].TriggerEffect.Get() : Settings().TriggerEffect.Get();
	return IsValid(Effect) ? Effect->GetName() : FText::Format(LOCTEXT("Cue0", "Cue {0}"), Index + 1).ToString();
}

float FFeedbackDraft::CueStart(int32 Index) const
{
	if (!IsCue(Index)) { return 0.f; }
	return Index ? Settings().TriggerCues[Index - 1].StartSeconds : Settings().TriggerDelaySeconds;
}

const FSonyPadCueMix& FFeedbackDraft::CueMix(int32 Index) const
{
	static const FSonyPadCueMix Empty{};
	if (!IsCue(Index)) { return Empty; }
	return Index ? Settings().TriggerCues[Index - 1].Mix : Settings().FirstCueMix;
}

bool FFeedbackDraft::ToggleCueMix(int32 Index, bool FSonyPadCueMix::* Flag)
{
	if (InGesture() || EditLocked(Index) || !Flag) { return false; }
	const bool bGroup = IsSelected(Index);
	// Mixed values switch on together. Clicking outside the selection edits just that row.
	bool bOn = !(CueMix(Index).*Flag);
	if (bGroup)
	{
		for (const int32 I : Selection)
		{
			if (!(CueMix(I).*Flag)) { bOn = true; break; }
		}
	}
	auto Next = Settings();
	const auto Set = [&](int32 I)
	{
		auto& Mix = I ? Next.TriggerCues[I - 1].Mix : Next.FirstCueMix;
		Mix.*Flag = bOn;
	};
	if (bGroup) { for (const int32 I : Selection) { Set(I); } }
	else { Set(Index); }

	const FText Action = Flag == &FSonyPadCueMix::bMute ? (bOn ? LOCTEXT("Mute", "Mute") : LOCTEXT("Unmute", "Unmute")) :
		(bOn ? LOCTEXT("Solo", "Solo") : LOCTEXT("ClearSolo", "Clear solo"));
	const FString Label = bGroup && SelectionCount() > 1
		? FText::Format(LOCTEXT("CueGroupAction", "{0} · {1} cues"), Action, SelectionCount()).ToString()
		: FText::Format(LOCTEXT("CueAction", "{0} · Cue {1}"), Action, Index + 1).ToString();
	const FEdit Step{*this, Label};
	return ApplyTriggerMix(MoveTemp(Next));
}

float FFeedbackDraft::CueStrength(int32 Index) const
{
	if (!IsCue(Index)) { return 0.f; }
	return Index ? Settings().TriggerCues[Index - 1].StrengthScale : Settings().FirstCueScale;
}

bool FFeedbackDraft::SetCueStrength(int32 Index, float Value)
{
	if (EditLocked(Index) || !FMath::IsFinite(Value) || Value < 0.f || Value > 1.f) { return false; }
	auto Next = Settings();
	const auto Set = [&](int32 I)
	{
		(I ? Next.TriggerCues[I - 1].StrengthScale : Next.FirstCueScale) = Value;
	};
	if (IsSelected(Index)) { for (const int32 I : Selection) { Set(I); } }
	else { Set(Index); }
	if (Next == Settings()) { return false; }
	const FString Label = IsSelected(Index) ? LOCTEXT("SetStrength", "Set strength").ToString() :
		FText::Format(LOCTEXT("SetStrengthCue0", "Set strength · Cue {0}"), Index + 1).ToString();
	const FEdit Step{*this, Label, IsSelected(Index)};
	Pending->StrengthCue = Index;
	return ApplyTriggerMix(MoveTemp(Next));
}

bool FFeedbackDraft::SetTriggerScale(float Value)
{
	if (!FMath::IsFinite(Value) || Value < 0.f || Value > 1.f || Settings().TriggerScale == Value) { return false; }
	auto Next = Settings();
	Next.TriggerScale = Value;
	const FEdit Step{*this, LOCTEXT("Triggers", "Triggers").ToString()};
	return ApplyTriggerMix(MoveTemp(Next));
}

bool FFeedbackDraft::ApplyTriggerMix(FSonyPadFeedbackSettings&& Next)
{
	// Enabling a filtered or zero-strength cue can expose an overlap on either side.
	FFeedbackTimeline Candidate;
	const bool bValid = Candidate.Build(Next);
	if (bTimelineValid && !bValid) { return false; }

	// A single-cue audition still bypasses mute and solo, but follows both strength controls.
	FFeedbackTimeline Single;
	if (PreviewingCue() && !Single.BuildCuePreview(Next, Audition, true)) { return false; }
	if (!bVisual && OnUpdateTriggers && !OnUpdateTriggers(PreviewingCue() ? Single : Candidate)) { return false; }

	Settings() = MoveTemp(Next);
	Timeline = MoveTemp(Candidate);
	bTimelineValid = bValid;
	if (PreviewingCue()) { AuditionTimeline = MoveTemp(Single); }
	else if (!bValid) { RefreshTimeline(); }
	else if (bVisual) { VisualEnd = FMath::Max(VisualEnd, Timeline.End); }
	// The grip and speaker data, plot, playhead and selected region are unchanged.
	return true;
}

bool FFeedbackDraft::HasLockedSelection() const
{
	for (const int32 Index : Selection)
	{
		if (Style(Index).bLocked) { return true; }
	}
	return false;
}

bool FFeedbackDraft::EditLocked(int32 Index) const
{
	return !IsCue(Index) || Style(Index).bLocked || (IsSelected(Index) && HasLockedSelection());
}

bool FFeedbackDraft::RenameCue(int32 Index, const FString& Name)
{
	if (EditLocked(Index) || !TimelineView::ValidName(Name)) { return false; }
	const FString Trimmed = Name.TrimStartAndEnd();
	if (Style(Index).Name.Equals(Trimmed, ESearchCase::CaseSensitive)) { return false; }
	const FEdit Step{*this, *FText::Format(LOCTEXT("RenameCue01", "Rename cue {0} · {1}"), Index + 1,
		FText::FromString(Trimmed.Left(48))).ToString()};
	MutableStyle(Index).Name = Trimmed;
	return true;
}

void FFeedbackDraft::SetCueColor(int32 Index, ESonyPadLayerColor Color)
{
	if (EditLocked(Index) || Color > ESonyPadLayerColor::Gray) { return; }
	const FEdit Step{*this, LOCTEXT("CueColor", "Cue color").ToString(), IsSelected(Index)};
	if (!IsSelected(Index)) { MutableStyle(Index).Color = Color; return; }
	for (const int32 I : Selection) { MutableStyle(I).Color = Color; }
}

void FFeedbackDraft::SetCueLocked(int32 Index, bool bLock)
{
	if (!IsCue(Index) || Style(Index).bLocked == bLock) { return; }
	const FEdit Step{*this, *FText::Format(LOCTEXT("Value0Cue1", "{0} · Cue {1}"), bLock ? LOCTEXT("Lock", "Lock") : LOCTEXT("Unlock", "Unlock"),
		Index + 1).ToString()};
	MutableStyle(Index).bLocked = bLock;
}

void FFeedbackDraft::ToggleSelectionLock()
{
	if (Selection.IsEmpty()) { return; }
	bool bLock = false;
	for (const int32 I : Selection)
	{
		if (!Style(I).bLocked) { bLock = true; break; }
	}
	const FEdit Step{*this, bLock ? LOCTEXT("Lock", "Lock").ToString() : LOCTEXT("Unlock", "Unlock").ToString(), true};
	for (const int32 I : Selection) { MutableStyle(I).bLocked = bLock; }
}

// New slot -> old slot. Both the insertion indicator and the drop validate the whole permutation.
TArray<int32> FFeedbackDraft::PlanOrder(int32 Source, int32 Target, bool bAfter) const
{
	if (!IsCue(Target) || EditLocked(Source) || InGesture() || Source == Target) { return {}; }
	const bool bGroup = IsSelected(Source);
	if (bGroup && IsSelected(Target)) { return {}; }
	TArray<int32> Order, Moving;
	Order.Reserve(CueCount());
	int32 InsertAt = INDEX_NONE;
	for (int32 I = 0; I < CueCount(); ++I)
	{
		if (I == Source || (bGroup && IsSelected(I))) { Moving.Add(I); }
		else
		{
			if (I == Target) { InsertAt = Order.Num() + (bAfter ? 1 : 0); }
			Order.Add(I);
		}
	}
	if (InsertAt == INDEX_NONE) { return {}; }
	Order.Insert(Moving, InsertAt);
	bool bChanged = false;
	for (int32 I = 0; I < Order.Num(); ++I)
	{
		if (Order[I] == I) { continue; }
		if (Style(I).bLocked) { return {}; }
		bChanged = true;
	}
	if (!bChanged) { return {}; }
	return Order;
}

bool FFeedbackDraft::CanReorder(int32 Source, int32 Target, bool bAfter) const
{
	return !PlanOrder(Source, Target, bAfter).IsEmpty();
}

bool FFeedbackDraft::Reorder(int32 Source, int32 Target, bool bAfter)
{
	const auto Order = PlanOrder(Source, Target, bAfter);
	if (Order.IsEmpty()) { return false; }
	const FEdit Step{*this, LOCTEXT("Reorder", "Reorder").ToString(), IsSelected(Source)};
	auto Next = Settings();
	TArray<int32> NewIndex;
	NewIndex.SetNumUninitialized(Order.Num());
	for (int32 I = 0; I < Order.Num(); ++I)
	{
		WriteCue(Next, I, ReadCue(Order[I]));
		NewIndex[Order[I]] = I;
	}
	Settings() = MoveTemp(Next);
	TSet<int32> Remapped;
	for (const int32 I : Selection) { Remapped.Add(NewIndex[I]); }
	Selection = MoveTemp(Remapped);
	SelectedCue = NewIndex[SelectedCue];
	if (PreviewingCue()) { Audition = NewIndex[Audition]; }
	if (SelectionAnchor != INDEX_NONE) { SelectionAnchor = NewIndex[SelectionAnchor]; }
	++Revision;

	// The trigger lanes are already sorted by absolute time. Change only their display indices
	// so the playback clock, plot and both halves of a split cue stay together.
	if (!bTimelineValid) { RebuildTimeline(); }
	else
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (auto& Span : Timeline.Side[Side]) { Span.Cue = NewIndex[Span.Cue]; }
			for (auto& Span : Timeline.MutedSide[Side]) { Span.Cue = NewIndex[Span.Cue]; }
		}
	}
	return true;
}
}

#undef LOCTEXT_NAMESPACE
