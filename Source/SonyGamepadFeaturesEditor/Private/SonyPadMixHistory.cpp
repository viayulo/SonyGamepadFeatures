#include "SonyPadMixerPreview.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
FMixerPreview::FEdit::FEdit(FMixerPreview& InMix, const FString& Label, const FString& Subject)
	: Mix{InMix}, bOwner{!Mix.Pending}
{
	if (!bOwner) { return; }
	auto& Step = Mix.Pending.Emplace();
	Step.Label = Label;
	if (!Subject.IsEmpty()) { Step.Label += TEXT(" · "); Step.Label += Subject; }
	Mix.EditedSeconds.Reset();
	Step.Before = Mix.Capture();
}

FMixerPreview::FEdit::~FEdit()
{
	if (bOwner && !Mix.bGesture) { Mix.CommitEdit(); }
}

void FMixerPreview::BeginGesture()
{
	bGesture = true;
}

void FMixerPreview::EndGesture()
{
	if (!bGesture) { return; }
	bGesture = false;
	CommitEdit();
}

FMixerPreview::FSnapshot FMixerPreview::Capture()
{
	FSnapshot Result;
	auto& State = Result.State;
	State.Grips.Reserve(Layers.Num());
	const auto Anchor = SelectionAnchor.Pin();
	for (int32 Index = 0; Index < Layers.Num(); ++Index)
	{
		const auto& Row = Layers[Index];
		State.Grips.Add(FGripState{Row, Row->Name, Row->LayerColor, Row->bLocked, Row->Timing,
			Row->Grip.Strength, Row->Grip.Pan, Row->Priority, Row->bLoop, Row->bMute, Row->bSolo});
		if (Row->bSelected) { Result.Selection |= 1 << Index; }
		if (Row == Anchor) { Result.Anchor = Index; }
	}
	// Only a new speaker import needs another PCM buffer. Reuse it for all subsequent edits.
	if (!SpeakerPCM && !Speaker.Samples.IsEmpty()) { SpeakerPCM = MakeShared<TArray<float>>(Speaker.Samples); }
	State.SpeakerPCM = SpeakerPCM;
	State.FileName = Speaker.FileName;
	State.WaveLoop = Speaker.WaveLoop;
	State.Timing = Speaker.Timing;
	State.Volume = Speaker.Volume;
	State.bLoop = Speaker.bLoop;
	State.bMute = Speaker.bMute;
	State.Region = Region;
	return Result;
}

void FMixerPreview::CommitEdit()
{
	if (!Pending) { return; }
	Pending->After = Capture();
	// Selection is restored with an edit, but selecting or dragging back to the origin preserves redo.
	if (Pending->Before.State != Pending->After.State)
	{
		if (EditedSeconds)
		{
			Pending->Label += FString::Printf(TEXT("    %.3f s"), *EditedSeconds);
		}
		else if (Region.IsSet() && Region != Pending->Before.State.Region)
		{
			Pending->Label += FString::Printf(TEXT("    %.3f – %.3f s"), LoopStart(), LoopEnd());
		}
		Edits.SetNum(Cursor, EAllowShrinking::No);
		Edits.Add(MoveTemp(*Pending));
		if (Edits.Num() > MaxEdits)
		{
			BaseLabel = LOCTEXT("OldestRetainedState", "Oldest retained state").ToString();
			Edits.RemoveAt(0, 1, EAllowShrinking::No);
		}
		Cursor = Edits.Num();
	}
	Pending.Reset();
}

void FMixerPreview::ResetHistory()
{
	Pending.Reset();
	bGesture = false;
	Edits.Reset();
	Cursor = 0;
	BaseLabel = GetAsset() ? LOCTEXT("LoadedMix", "Loaded mix").ToString() : NSLOCTEXT("SonyPadTester", "NewMix", "New mix").ToString();
	SpeakerPCM.Reset();
}

const FString& FMixerPreview::HistoryLabel(int32 Index) const
{
	return Index > 0 && Index <= Edits.Num() ? Edits[Index - 1].Label : BaseLabel;
}

bool FMixerPreview::GoToEdit(int32 Index)
{
	if (bGesture || Pending || DragSpan || Index < 0 || Index > Edits.Num() || Index == Cursor) { return false; }
	// Jump once, using the selection from the same side as a sequence of individual undos or redos.
	const auto& Snapshot = Index < Cursor ? Edits[Index].Before : Edits[Index - 1].After;
	const auto& State = Snapshot.State;
	Stop();
	Plot = {};
	Layers.Reset(State.Grips.Num());
	SelectionAnchor.Reset();
	for (const auto& Grip : State.Grips)
	{
		const int32 I = Layers.Add(Grip.Row);
		auto& Row = *Grip.Row;
		Row.Live = {};
		Row.bIndependent = false;
		Row.Name = Grip.Name;
		Row.LayerColor = Grip.Color;
		Row.bLocked = Grip.bLocked;
		Row.Timing = Grip.Timing;
		Row.Grip.Strength = Grip.Strength;
		Row.Grip.Pan = Grip.Pan;
		Row.Priority = Grip.Priority;
		Row.bLoop = Grip.bLoop;
		Row.bMute = Grip.bMute;
		Row.bSolo = Grip.bSolo;
		Row.bSelected = (Snapshot.Selection & (1 << I)) != 0;
		if (I == Snapshot.Anchor) { SelectionAnchor = Grip.Row; }
	}
	if (SpeakerPCM != State.SpeakerPCM || Speaker.FileName != State.FileName)
	{
		SpeakerPCM = State.SpeakerPCM;
		if (SpeakerPCM) { Speaker.Samples = *SpeakerPCM; }
		else { Speaker.Samples.Empty(); }
		Speaker.FileName = State.FileName;
		bSpeakerSourceChanged = Speaker.FileName != OriginalSpeaker.FileName || Speaker.Samples != OriginalSpeaker.Samples;
	}
	Speaker.Timing = State.Timing;
	Speaker.WaveLoop = State.WaveLoop;
	Speaker.Volume = State.Volume;
	Speaker.bLoop = State.bLoop;
	Speaker.bMute = State.bMute;
	Region = State.Region;
	InvalidateSelection();
	Message.Reset();
	Cursor = Index;
	return true;
}
}

#undef LOCTEXT_NAMESPACE
