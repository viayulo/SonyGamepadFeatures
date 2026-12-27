#include "SonyPadMixerPreview.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "SonyPadHapticAssetIO.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadTimelineView.h"
#include "SonyPadWaveImport.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
// Keep only the active grip source. Never retain an unrelated speaker track or dormant WAV in a mix.
[[nodiscard]] bool BuildLayer(FPreviewLayer& Row, const FSonyPadHapticSettings& Settings)
{
	if (!Settings.IsGripValid()) { return false; }
	auto& Grip = Row.Grip;
	Grip.Source = Settings.Source;
	if (Grip.Source == ESonyPadHapticSource::Wave)
	{
		Grip.GripSamples = Settings.GripSamples;
		Grip.GripFileName = Settings.GripFileName;
		Grip.GripLoop = Settings.GripLoop;
	}
	else
	{
		if (Grip.Source == ESonyPadHapticSource::Pulse)
		{
			Grip.FrequencyHz = Settings.FrequencyHz;
			Grip.Duration = Settings.Duration;
			Grip.Decay = Settings.Decay;
		}
		else
		{
			Grip.Preset = Settings.Preset;
			Grip.Seed = Settings.Seed;
		}
		// Render once at unity and center so a silent or hard-panned layer stays editable.
		Grip.Strength = 1.f;
		if (Grip.Generate(Row.Generated) != ESonyPadResult::Success) { return false; }
	}
	Grip.Strength = Settings.Strength;
	Grip.Pan = Settings.Pan;
	return true;
}

// Rebuild only authored data. Live handles, selection and asset indices never transfer.
[[nodiscard]] bool RestoreLayer(FPreviewLayer& Row, const FSonyPadHapticMixLayer& Saved)
{
	if (!Saved.Timing.IsValid() || !BuildLayer(Row, Saved.Grip)) { return false; }
	Row.Name = Saved.Name;
	Row.LayerColor = Saved.LayerColor;
	Row.bLocked = Saved.bLocked;
	Row.Timing = Saved.Timing;
	Row.bLoop = Saved.bLoop;
	Row.Priority = Saved.Priority;
	Row.bMute = Saved.bMute;
	Row.bSolo = Saved.bSolo;
	return true;
}

[[nodiscard]] int32 StartFrame(const FSonyPadHapticMixLayer& Layer)
{
	return FMath::RoundToInt(Layer.Timing.StartDelaySeconds * Grips::SampleRate);
}
}

USonyPadHapticMix* FMixerPreview::GetAsset() const
{
	return IsValid(Selected.Get()) ? Selected.Get() : nullptr;
}

bool FMixerPreview::HasEdits() const
{
	// Source samples are immutable in the mixer. Avoid comparing megabytes of WAV data on each Slate tick.
	if (Layers.Num() != Original.Num() || bSpeakerSourceChanged || Speaker.Volume != OriginalSpeaker.Volume ||
		Speaker.Timing != OriginalSpeaker.Timing || Speaker.bMute != OriginalSpeaker.bMute ||
		Speaker.bLoop != OriginalSpeaker.bLoop || Speaker.WaveLoop != OriginalSpeaker.WaveLoop) { return true; }
	for (int32 Index = 0; Index < Layers.Num(); ++Index)
	{
		const auto& Row = *Layers[Index];
		const auto& Saved = Original[Index];
		if (Row.OriginalIndex != Index || !Row.Name.Equals(Saved.Name, ESearchCase::CaseSensitive) ||
			Row.LayerColor != Saved.LayerColor || Row.bLocked != Saved.bLocked || Row.Grip.Strength != Saved.Grip.Strength ||
			Row.Grip.Pan != Saved.Grip.Pan || Row.bMute != Saved.bMute || Row.bSolo != Saved.bSolo ||
			Row.bLoop != Saved.bLoop || Row.Priority != Saved.Priority || Row.Timing != Saved.Timing)
		{
			return true;
		}
	}
	return false;
}

bool FMixerPreview::HasConflict() const
{
	if (!GetAsset()) { return false; }
	if (Selected->Layers != Original || Selected->Speaker != OriginalSpeaker) { return true; }
	// FString's default equality ignores case, but a capitalization-only rename is an edit.
	for (int32 I = 0; I < Original.Num(); ++I)
	{
		if (!Selected->Layers[I].Name.Equals(Original[I].Name)) { return true; }
	}
	return false;
}

void FMixerPreview::Remember(USonyPadHapticMix* Asset)
{
	Selected.Reset(Asset);
	Original.Reset();
	if (Asset) { Original = Asset->Layers; }
	OriginalSpeaker = Speaker;
	bSpeakerSourceChanged = false;
	// A row removed before saving can still return through undo. Retire its previous saved identity.
	for (const auto& Weak : SavedRows)
	{
		if (const auto Row = Weak.Pin()) { Row->OriginalIndex = INDEX_NONE; }
	}
	SavedRows.Reset();
	for (int32 Index = 0; Index < Layers.Num(); ++Index)
	{
		Layers[Index]->OriginalIndex = Index;
		SavedRows.Add(Layers[Index]);
	}
}

bool FMixerPreview::Load(USonyPadHapticMix* Asset)
{
	// An empty asset from the Content Browser can be populated here. Invalid clips never replace the draft.
	TArray<TSharedRef<FPreviewLayer>> Next;
	if (Asset)
	{
		if (!IsValid(Asset) || Asset->Layers.Num() > FGripMixer::MaxLayers)
		{
			Message = LOCTEXT("ChooseAValidMixWithUp", "Choose a valid mix with up to eight layers.").ToString();
			return false;
		}
		if (!Asset->Speaker.IsValid())
		{
			Message = LOCTEXT("InvalidSpeakerTrackTheCurrentMix", "Invalid speaker track. The current mix was kept.").ToString();
			return false;
		}
		for (const auto& Saved : Asset->Layers)
		{
			const auto Row = MakeShared<FPreviewLayer>();
			if (!RestoreLayer(*Row, Saved))
			{
				Message = FText::Format(LOCTEXT("Layer0HasInvalidGripSettings", "Layer {0} has invalid grip settings or timing. The current mix was kept."),
					Next.Num() + 1).ToString();
				return false;
			}
			Next.Add(Row);
		}
	}
	ResetLayers();
	Layers = MoveTemp(Next);
	Speaker = Asset ? Asset->Speaker : FSonyPadMixSpeaker{};
	Remember(Asset);
	ResetHistory();
	return true;
}

bool FMixerPreview::ApplyChanges()
{
	auto* Target = GetAsset();
	if (!Target || HasConflict() || !Speaker.IsValid() || Layers.IsEmpty() || Layers.Num() > FGripMixer::MaxLayers ||
		Layers.ContainsByPredicate([](const auto& Row) { return !Row->IsValid(); }))
	{
		return false;
	}
	if (HasEdits())
	{
		const FScopedTransaction Transaction{NSLOCTEXT("SonyGamepad", "EditMix", "Edit Haptic Mix"),
			!Target->HasAnyFlags(RF_Transient)};
		Target->Modify();
		Target->PreEditChange(nullptr);
		Target->Layers.Reset(Layers.Num());
		for (const auto& Row : Layers) { Target->Layers.Add(*Row); }
		Target->Speaker = Speaker;
		Target->PostEditChange();
		Remember(Target);
	}
	return true;
}

void FMixerPreview::Save(bool bSaveAs)
{
	Stop();
	Message.Reset();
	if (!Speaker.IsValid())
	{
		Message = LOCTEXT("CheckSpeakerTimingLevelAndWAV", "Check speaker timing, level and WAV data before saving.").ToString();
		return;
	}
	if (Layers.IsEmpty() || Layers.Num() > FGripMixer::MaxLayers ||
		Layers.ContainsByPredicate([](const auto& Row) { return !Row->IsValid(); }))
	{
		Message = LOCTEXT("AddOneToEightValidGrip", "Add one to eight valid grip layers before saving.").ToString();
		return;
	}
	auto* Target = GetAsset();
	if (bSaveAs)
	{
		Target = Cast<USonyPadHapticMix>(HapticAssets::Create(USonyPadHapticMix::StaticClass(), Target,
			NSLOCTEXT("SonyGamepad", "SaveMixAs", "Save Haptic Mix As"), HapticAssets::DefaultHapticMixName, Message));
		if (!Target) { return; }
		Selected.Reset(Target);
		Original.Reset();
		OriginalSpeaker = {};
	}
	if (!ApplyChanges())
	{
		Message = LOCTEXT("MixChangedElsewhereReloadOrUse", "Mix changed elsewhere. Reload or use Save As to keep your edits.").ToString();
		return;
	}
	HapticAssets::Save(*Target, Message);
}

void FMixerPreview::ReplaceSpeaker(FSonyPadMixSpeaker&& Track)
{
	const FEdit Edit{*this, Track.Samples.IsEmpty() ? LOCTEXT("RemoveSpeaker", "Remove speaker").ToString() : LOCTEXT("SetSpeakerWAV", "Set speaker WAV").ToString()};
	StopSpeaker();
	if (Track.Samples != Speaker.Samples) { SpeakerPCM.Reset(); }
	Speaker = MoveTemp(Track);
	InvalidateSelection();
	bSpeakerSourceChanged = Speaker.FileName != OriginalSpeaker.FileName || Speaker.Samples != OriginalSpeaker.Samples;
	Message.Reset();
}

bool FMixerPreview::ImportPair(const FString& Path, WaveImport::FRange Range)
{
	if (Full())
	{
		Message = LOCTEXT("RemoveAGripLayerToMake", "Remove a grip layer to make room for the WAV pair.").ToString();
		return false;
	}
	FSonyPadHapticSettings Pair;
	if (!WaveImport::LoadPair(Path, Pair, Message, Range)) { return false; }
	// Both sides start at zero. Do not inherit the previous cue's mute, delay or loop.
	auto Layer = MakeShared<FPreviewLayer>();
	Layer->Name = FPaths::GetBaseFilename(Pair.GripFileName);
	Layer->Name.RemoveFromEnd(TEXT("_Vibration"));
	FSonyPadMixSpeaker Track;
	Track.Volume = Speaker.Volume;
	Track.Samples = MoveTemp(Pair.SpeakerSamples);
	Track.FileName = MoveTemp(Pair.SpeakerFileName);
	Track.WaveLoop = Pair.SpeakerLoop;
	Pair.SpeakerLoop = {};
	Layer->Grip = MoveTemp(Pair);
	FString Notes = MoveTemp(Message);
	const FEdit Edit{*this, LOCTEXT("ImportWAVPair", "Import WAV pair").ToString(), *Layer->Name};
	Stop();
	Layers.Add(Layer);
	ReplaceSpeaker(MoveTemp(Track));
	Message = MoveTemp(Notes);
	return true;
}

bool FMixerPreview::ImportSpeaker(TConstArrayView<uint8> File, const FString& Path, WaveImport::FRange Range)
{
	FSonyPadMixSpeaker Track;
	if (!WaveImport::Decode(File, EWaveTarget::Speaker, Track.Samples, Track.WaveLoop, Message, Range)) { return false; }
	FString Notes = MoveTemp(Message);
	Track.FileName = FPaths::GetCleanFilename(Path);
	Track.Volume = Speaker.Volume;
	Track.Timing = Speaker.Timing;
	Track.bLoop = Speaker.bLoop;
	Track.bMute = Speaker.bMute;
	ReplaceSpeaker(MoveTemp(Track));
	Message = MoveTemp(Notes);
	return true;
}

bool FMixerPreview::UseSpeaker(const FSonyPadHapticSettings& Draft)
{
	FSonyPadMixSpeaker Track;
	Track.Samples = Draft.SpeakerSamples;
	Track.FileName = FPaths::GetCleanFilename(Draft.SpeakerFileName);
	Track.WaveLoop = Draft.SpeakerLoop;
	Track.Volume = Draft.SpeakerVolume;
	Track.Timing = Speaker.Timing;
	if (Track.Samples.IsEmpty() || !Track.IsValid())
	{
		Message = LOCTEXT("ImportASpeakerWAVInGrip", "Import a speaker WAV in Grip Haptics first.").ToString();
		return false;
	}
	ReplaceSpeaker(MoveTemp(Track));
	return true;
}

void FMixerPreview::RemoveSpeaker()
{
	ReplaceSpeaker({});
}

void FMixerPreview::UpdateSpeaker()
{
	InvalidateSelection();
	Message.Reset();
	if (!Voice) { return; }
	Voice->UpdatePreview(Speaker.bLoop, Speaker.Timing);
	if (Paused())
	{
		if (!Voice->Playing()) { StopSpeaker(); return; }
		Voice->ReadPreview(Mono, SpeakerProgress, SpeakerPosition);
	}
	(void)Voice->SetScale(Speaker.bMute ? 0.f : Speaker.Volume, .025f);
}

bool FMixerPreview::Add(const FSonyPadHapticSettings& Settings, const FString& Name)
{
	if (Full()) { return false; }
	const auto Layer = MakeShared<FPreviewLayer>();
	if (!BuildLayer(*Layer, Settings)) { return false; }
	Layer->Name = Name;
	const FEdit Edit{*this, LOCTEXT("AddGrip", "Add grip").ToString(), *Layer->Name};
	Layers.Add(Layer);
	InvalidateSelection();
	Message.Reset();
	return true;
}

void FMixerPreview::Remove(TSharedRef<FPreviewLayer> Layer)
{
	if (Layer->bLocked) { return; }
	const FEdit Edit{*this, LOCTEXT("RemoveGrip", "Remove grip").ToString(), *Layer->Name};
	StopLayer(*Layer);
	if (SelectionAnchor.Pin() == Layer) { SelectionAnchor.Reset(); }
	Layers.RemoveSingle(Layer);
	Update(); // Removing the last solo restores the other layers.
	if (Layers.IsEmpty()) { Clear(); }
}

void FMixerPreview::Clear()
{
	if (HasLockedLayers()) { return; }
	const FEdit Edit{*this, LOCTEXT("ClearGripLayers", "Clear grip layers").ToString()};
	ResetLayers();
}

void FMixerPreview::ResetLayers()
{
	Stop();
	Layers.Reset();
	SelectionAnchor.Reset();
	SelectedFrame = 0;
	DragSpan = 0.f;
	ViewZoom = 1.f;
	ViewOffset = 0.f;
	Region = {};
	Message.Reset();
	Plot = {};
}

void FMixerPreview::SetHardware(bool bEnabled)
{
	if (bHardware != bEnabled)
	{
		Stop();
		bHardware = bEnabled;
	}
}

bool FMixerPreview::Muted(const FPreviewLayer& Layer) const
{
	return bSpeakerSolo || Layer.Muted(Layers.ContainsByPredicate([](const auto& Other) { return Other->bSolo; }));
}

int32 FMixerPreview::SpanFrames(const FPreviewLayer* Layer) const
{
	const auto& Timing = Layer ? Layer->Timing : Speaker.Timing;
	const int32 Frames = Layer ? Layer->Samples().Num() / 2 : Speaker.Samples.Num();
	const bool bLoop = Layer ? Layer->bLoop : Speaker.bLoop;
	FMixTimeline Track;
	Track.Configure(Timing);
	Track.WaveLoop = Layer ? Layer->Grip.ActiveGripLoop() : Speaker.WaveLoop;
	return Track.PreviewFrames(Frames, bLoop);
}

float FMixerPreview::TimelineSeconds() const
{
	if (DragSpan > 0.f) { return DragSpan; }
	const auto End = [this](const FPreviewLayer* Layer)
	{
		const auto& Timing = Layer ? Layer->Timing : Speaker.Timing;
		return Timing.StartDelaySeconds + static_cast<float>(SpanFrames(Layer)) / Grips::SampleRate;
	};
	float Longest = Speaker.Samples.IsEmpty() ? 0.f : End(nullptr);
	for (const auto& Row : Layers) { Longest = FMath::Max(Longest, End(&*Row)); }
	// Four readable ruler divisions with a little free space for short hits.
	const float Step = Longest <= 1.f ? .2f : Longest <= 5.f ? 1.f : Longest <= 20.f ? 2.f : 10.f;
	return Step * FMath::Max(1, FMath::CeilToInt(Longest / Step));
}

float FMixerPreview::MaxZoom() const
{
	return TimelineView::MaxZoom(TimelineSeconds());
}

void FMixerPreview::SetZoom(float Factor, float AnchorSeconds)
{
	if (!DragSpan) { TimelineView::ZoomAt(TimelineSeconds(), Factor, AnchorSeconds, ViewZoom, ViewOffset); }
}

void FMixerPreview::PanTo(float Seconds)
{
	if (!FMath::IsFinite(Seconds)) { return; }
	ViewOffset = FMath::Clamp(Seconds, 0.f, TimelineSeconds() - VisibleSeconds());
}

float FMixerPreview::Snap(float Seconds) const
{
	return TimelineView::Snap(Seconds, SnapMilliseconds);
}

void FMixerPreview::SetLoopRegion(float First, float End)
{
	const FEdit Edit{*this, First == End && !bGesture ? LOCTEXT("ClearLoopRegion", "Clear loop region").ToString() : LOCTEXT("SetLoopRegion", "Set loop region").ToString()};
	UpdateRegion(First, End);
}

void FMixerPreview::UpdateRegion(float First, float End)
{
	if (!FMath::IsFinite(First) || !FMath::IsFinite(End)) { return; }
	const auto Next = TimelineView::Region(First, End, TimelineSeconds());
	if (Region == Next) { return; }
	if (LoopingRegion()) { Stop(); }
	Region = Next;
}

int32 FMixerPreview::SelectionCount() const
{
	int32 Count = 0;
	for (const auto& Row : Layers) { Count += Row->bSelected ? 1 : 0; }
	return Count;
}

void FMixerPreview::SelectAll(bool bSelect)
{
	for (const auto& Row : Layers) { Row->bSelected = bSelect; }
	SelectionAnchor.Reset();
	if (bSelect && !Layers.IsEmpty()) { SelectionAnchor = Layers[0]; }
}

void FMixerPreview::SelectLayer(const TSharedRef<FPreviewLayer>& Row, bool bToggle, bool bRange)
{
	const int32 Index = Layers.IndexOfByKey(Row);
	if (Index == INDEX_NONE) { return; }
	if (bRange)
	{
		const auto Anchor = SelectionAnchor.Pin();
		const int32 From = Layers.IndexOfByPredicate([&](const auto& Entry) { return Entry == Anchor; });
		if (From != INDEX_NONE)
		{
			for (int32 I = 0; I < Layers.Num(); ++I)
			{
				Layers[I]->bSelected = (bToggle && Layers[I]->bSelected) ||
					(I >= FMath::Min(From, Index) && I <= FMath::Max(From, Index));
			}
			return;
		}
	}
	if (!bToggle) { SelectAll(false); }
	Row->bSelected = !bToggle || !Row->bSelected;
	SelectionAnchor = Row;
	if (!SelectionCount()) { SelectionAnchor.Reset(); }
}

void FMixerPreview::NudgeSelection(int32 Direction)
{
	if (HasLockedLayers(true)) { return; }
	for (const auto& Row : Layers)
	{
		if (Row->bSelected)
		{
			const float Step = FMath::Max(1, SnapMilliseconds) / 1000.f;
			SetStart(&*Row, Row->Timing.StartDelaySeconds + Direction * Step);
			return;
		}
	}
}

void FMixerPreview::SetTiming(FPreviewLayer* Layer, float FSonyPadMixTiming::* Field, float Value)
{
	if (Field == &FSonyPadMixTiming::StartDelaySeconds) { SetStart(Layer, Value); return; }
	if (!FMath::IsFinite(Value) || EditLocked(Layer)) { return; }
	const FString Label = Field == &FSonyPadMixTiming::DurationSeconds ? LOCTEXT("Length", "Length").ToString() :
		Field == &FSonyPadMixTiming::FadeInSeconds ? LOCTEXT("FadeIn", "Fade in").ToString() : LOCTEXT("FadeOut", "Fade out").ToString();
	const bool bGroup = Layer && Layer->bSelected && SelectionCount() > 1;
	const FEdit Edit{*this, Label, !Layer ? LOCTEXT("Speaker", "Speaker").ToString() : bGroup ? LOCTEXT("SelectedGrips", "Selected grips").ToString() : *Layer->Name};
	const float Limit = Field == &FSonyPadMixTiming::DurationSeconds ? 60.f : 5.f;
	Value = FMath::Clamp(Value, 0.f, Limit);
	EditedSeconds = Value;
	if (!Layer)
	{
		Speaker.Timing.*Field = Value;
		UpdateSpeaker();
		return;
	}
	for (const auto& Row : Layers)
	{
		if (Layer == &*Row || (Layer->bSelected && Row->bSelected)) { Row->Timing.*Field = Value; }
	}
	Update();
}

void FMixerPreview::SetSelectedFlag(bool FSonyPadHapticMixLayer::* Flag, bool bValue)
{
	if (HasLockedLayers(true)) { return; }
	const FEdit Edit{*this, Flag == &FSonyPadHapticMixLayer::bLoop ? LOCTEXT("LoopSelectedGrips", "Loop selected grips").ToString() :
		Flag == &FSonyPadHapticMixLayer::bMute ? LOCTEXT("MuteSelectedGrips", "Mute selected grips").ToString() : LOCTEXT("SoloSelectedGrips", "Solo selected grips").ToString(),
		bValue ? LOCTEXT("On", "On").ToString() : LOCTEXT("Off", "Off").ToString()};
	for (const auto& Row : Layers)
	{
		if (Row->bSelected) { (*Row).*Flag = bValue; }
	}
	Update();
}

void FMixerPreview::SetLoop(FPreviewLayer* Layer, bool bLoop)
{
	if (EditLocked(Layer)) { return; }
	const bool bGroup = Layer && Layer->bSelected && SelectionCount() > 1;
	const FEdit Edit{*this, bLoop ? LOCTEXT("EnableLoop", "Enable loop").ToString() : LOCTEXT("DisableLoop", "Disable loop").ToString(),
		!Layer ? LOCTEXT("Speaker", "Speaker").ToString() : bGroup ? LOCTEXT("SelectedGrips", "Selected grips").ToString() : *Layer->Name};
	if (!Layer) { Speaker.bLoop = bLoop; UpdateSpeaker(); }
	else if (Layer->bSelected) { SetSelectedFlag(&FSonyPadHapticMixLayer::bLoop, bLoop); }
	else { Layer->bLoop = bLoop; Update(); }
}

void FMixerPreview::RemoveSelected()
{
	if (!SelectionCount() || HasLockedLayers(true)) { return; }
	const FEdit Edit{*this, LOCTEXT("RemoveSelectedGrips", "Remove selected grips").ToString()};
	for (const auto& Row : Layers)
	{
		if (Row->bSelected) { StopLayer(*Row); }
	}
	Layers.RemoveAll([](const auto& Row) { return Row->bSelected; });
	SelectionAnchor.Reset();
	if (Layers.IsEmpty()) { Clear(); }
	else { Update(); }
}

bool FMixerPreview::CopySelection()
{
	if (!SelectionCount()) { return false; }
	// Snapshot the embedded WAV or synthesis settings, never a session or asset reference.
	Clipboard.Reset();
	for (const auto& Row : Layers)
	{
		if (Row->bSelected) { Clipboard.Add(*Row); }
	}
	Message.Reset();
	return true;
}

namespace
{
struct FInsertionPlan
{
	TArray<const FSonyPadHapticMixLayer*, TInlineAllocator<FGripMixer::MaxLayers>> Rows;
	int32 Shift = 0;
	int32 Target = 0;
	TOptional<FText> Error;
};

// Plan without touching PCM. Slate also uses this to explain unavailable actions.
[[nodiscard]] FInsertionPlan PlanInsertion(const FMixerPreview& Mix, TConstArrayView<FSonyPadHapticMixLayer> Clipboard,
	int32 Marker, bool bDuplicate)
{
	FInsertionPlan Plan;
	if (bDuplicate)
	{
		for (const auto& Row : Mix.Layers)
		{
			if (!Row->bSelected) { continue; }
			Plan.Rows.Add(&*Row);
			Plan.Target = FMath::Max(Plan.Target, StartFrame(*Row) + Mix.SpanFrames(&*Row));
		}
	}
	else
	{
		Plan.Target = Marker;
		for (const auto& Row : Clipboard) { Plan.Rows.Add(&Row); }
	}
	if (Plan.Rows.IsEmpty())
	{
		Plan.Error = bDuplicate ? LOCTEXT("SelectGripLayersToDuplicate", "Select grip layers to duplicate.") : LOCTEXT("CopyGripLayersInThisTester", "Copy grip layers in this tester first.");
	}
	else if (Mix.Layers.Num() + Plan.Rows.Num() > FGripMixer::MaxLayers)
	{
		Plan.Error = LOCTEXT("TheEntireGroupMustFitWithin", "The entire group must fit within eight grip layers.");
	}
	else
	{
		int32 First = MAX_int32, Last = 0;
		for (const auto* Row : Plan.Rows)
		{
			First = FMath::Min(First, StartFrame(*Row));
			Last = FMath::Max(Last, StartFrame(*Row));
		}
		Plan.Shift = Plan.Target - First;
		if (Last + Plan.Shift > 60 * Grips::SampleRate)
		{
			Plan.Error = LOCTEXT("ANewStartWouldExceed60", "A new start would exceed 60 seconds. Choose an earlier time.");
		}
	}
	return Plan;
}
}

TOptional<FText> FMixerPreview::PasteError(bool bDuplicate) const
{
	return PlanInsertion(*this, Clipboard, SelectedFrame, bDuplicate).Error;
}

bool FMixerPreview::PasteSelection(bool bDuplicate)
{
	const auto Plan = PlanInsertion(*this, Clipboard, SelectedFrame, bDuplicate);
	if (Plan.Error) { Message = Plan.Error->ToString(); return false; }
	TArray<TSharedRef<FPreviewLayer>> Copies;
	for (const auto* Source : Plan.Rows)
	{
		auto Row = MakeShared<FPreviewLayer>();
		if (!RestoreLayer(*Row, *Source))
		{
			Message = LOCTEXT("ACopiedSourceOrItsTiming", "A copied source or its timing is invalid. No layers were added.").ToString();
			return false;
		}
		Row->Timing.StartDelaySeconds = static_cast<float>(StartFrame(*Source) + Plan.Shift) / Grips::SampleRate;
		Row->bLocked = false;
		Row->bSelected = true;
		Copies.Add(Row);
	}
	const FEdit Edit{*this, bDuplicate ? LOCTEXT("DuplicateGrips", "Duplicate grips").ToString() : LOCTEXT("PasteGrips", "Paste grips").ToString()};
	SelectAll(false);
	SelectionAnchor = Copies[0];
	Layers.Append(MoveTemp(Copies));
	Update();
	const float At = static_cast<float>(Plan.Target) / Grips::SampleRate;
	if (At < ViewOffset || At >= ViewOffset + VisibleSeconds()) { PanTo(At - VisibleSeconds() * .1f); }
	return true;
}


bool FMixerPreview::Arrange(bool bSequence)
{
	// Arrange a selected group from its first start. Otherwise arrange all rows from zero.
	const bool bGroup = SelectionCount() > 1;
	if (HasLockedLayers(bGroup))
	{
		Message = LOCTEXT("UnlockTheAffectedGripsBeforeArranging", "Unlock the affected grips before arranging them.").ToString();
		return false;
	}
	int32 End = 0;
	if (bGroup)
	{
		End = MAX_int32;
		for (const auto& Row : Layers)
		{
			if (Row->bSelected) { End = FMath::Min(End, StartFrame(*Row)); }
		}
	}
	TArray<float, TInlineAllocator<FGripMixer::MaxLayers>> Starts;
	for (const auto& Row : Layers)
	{
		if (bGroup && !Row->bSelected) { Starts.Add(Row->Timing.StartDelaySeconds); continue; }
		if (End > 60 * Grips::SampleRate)
		{
			Message = LOCTEXT("CannotSequenceTheseLayersAStart", "Cannot sequence these layers. A start would exceed 60 seconds.").ToString();
			return false;
		}
		Starts.Add(static_cast<float>(End) / Grips::SampleRate);
		if (bSequence) { End += SpanFrames(&*Row); }
	}
	const FEdit Edit{*this, bSequence ? LOCTEXT("SequenceGrips", "Sequence grips").ToString() : LOCTEXT("AlignGrips", "Align grips").ToString()};
	Stop();
	for (int32 I = 0; I < Layers.Num(); ++I) { Layers[I]->Timing.StartDelaySeconds = Starts[I]; }
	InvalidateSelection();
	Message.Reset();
	return true;
}

void FMixerPreview::SetStart(FPreviewLayer* Layer, float Seconds)
{
	if (!FMath::IsFinite(Seconds) || EditLocked(Layer)) { return; }
	Seconds = FMath::Clamp(Seconds, 0.f, 60.f);
	const bool bGroup = Layer && Layer->bSelected && SelectionCount() > 1;
	const FEdit Edit{*this, bGroup ? LOCTEXT("MoveGroup", "Move group").ToString() : LOCTEXT("Move", "Move").ToString(), Layer ? *Layer->Name : LOCTEXT("Speaker", "Speaker").ToString()};
	if (!Layer)
	{
		Speaker.Timing.StartDelaySeconds = Seconds;
		EditedSeconds = Seconds;
		UpdateSpeaker();
		return;
	}
	if (!bGroup) { Layer->Timing.StartDelaySeconds = Seconds; }
	else
	{
		// Clamp one signed displacement so neither snapping nor bounds distort the group's spacing.
		int32 First = MAX_int32, Last = 0;
		for (const auto& Row : Layers)
		{
			if (!Row->bSelected) { continue; }
			First = FMath::Min(First, StartFrame(*Row));
			Last = FMath::Max(Last, StartFrame(*Row));
		}
		const int32 Delta = FMath::Clamp(FMath::RoundToInt(Seconds * Grips::SampleRate) - StartFrame(*Layer),
			-First, 60 * Grips::SampleRate - Last);
		if (!Delta) { return; }
		for (const auto& Row : Layers)
		{
			if (Row->bSelected) { Row->Timing.StartDelaySeconds = static_cast<float>(StartFrame(*Row) + Delta) / Grips::SampleRate; }
		}
	}
	EditedSeconds = Layer->Timing.StartDelaySeconds;
	Update();
}

FGripLayerParams FMixerPreview::Controls(const FPreviewLayer& Layer) const
{
	return {Muted(Layer) ? 0.f : Layer.Grip.Strength, Layer.Grip.Pan, 0.f, 0.f, Layer.Priority, Layer.bLoop,
		Layer.Timing, Layer.Grip.ActiveGripLoop()};
}

namespace
{
[[nodiscard]] bool ReachesFrame(const FSonyPadMixTiming& Timing, int32 Frames, bool bLoop, int32 Frame)
{
	if (!Timing.IsValid()) { return false; }
	FMixTimeline Head;
	Head.Configure(Timing);
	return Head.Seek(Frame, Frames, bLoop) != INDEX_NONE;
}

[[nodiscard]] bool InRegion(const FSonyPadMixTiming& Timing, int32 Frames, bool bLoop, FMixLoopRegion Region)
{
	if (!Timing.IsValid()) { return false; }
	FMixTimeline Head;
	Head.Configure(Timing);
	return Head.Intersects(Region, Frames, bLoop);
}

void SeekGrips(FGripMixer& Mixer, int32 Frame, TArray<float>& Scratch)
{
	// Warm the ducking (30 ms release) and limiter (50 ms) locally. Cost stays
	// bounded even when dragging directly to the end of a long sequence.
	const int32 Warmup = FMath::Min(Frame, Grips::SampleRate / 10);
	Mixer.SeekPreview(Frame - Warmup);
	if (Warmup)
	{
		Scratch.SetNumUninitialized(Warmup * 2, EAllowShrinking::No);
		(void)Mixer.Render(Scratch);
	}
}
}

float FMixerPreview::PositionSeconds() const
{
	if (!HasSession()) { return SelectedSeconds(); }
	int64 Frame = Voice ? SpeakerPosition.Frame : 0;
	for (const auto& Row : Layers)
	{
		if (Row->Playing()) { Frame = FMath::Max(Frame, Row->Live.Timeline.Frame); }
	}
	return static_cast<float>(Frame) / Grips::SampleRate;
}

bool FMixerPreview::SpeakerAtSelection() const
{
	return Speaker.Enabled() && ReachesFrame(Speaker.Timing, Speaker.Samples.Num(), Speaker.bLoop, SelectedFrame);
}

bool FMixerPreview::CanPlaySelection() const
{
	return !Layers.IsEmpty() && (SpeakerAtSelection() || Layers.ContainsByPredicate([this](const auto& Row)
	{
		return ReachesFrame(Row->Timing, Row->Samples().Num() / 2, Row->bLoop, SelectedFrame);
	}));
}

void FMixerPreview::EndScrub()
{
	ScrubGrips.Reset();
	ScrubSpeaker.Reset();
}

void FMixerPreview::InvalidateSelection()
{
	EndScrub();
	SelectedFrame = FMath::Min(SelectedFrame, FMath::RoundToInt(TimelineSeconds() * Grips::SampleRate));
	ViewZoom = FMath::Min(ViewZoom, MaxZoom());
	PanTo(ViewOffset);
	if (Region.IsSet()) { UpdateRegion(LoopStart(), LoopEnd()); }
	if (bShowingSelection)
	{
		Plot = {};
		bShowingSelection = false;
	}
}

void FMixerPreview::Scrub(float Seconds)
{
	if (Layers.IsEmpty() || !FMath::IsFinite(Seconds)) { return; }
	if (HasSession()) { Stop(); }
	const int32 Frame = FMath::RoundToInt(FMath::Clamp(Seconds, 0.f, TimelineSeconds()) * Grips::SampleRate);
	if (bShowingSelection && SelectedFrame == Frame) { return; }
	SelectedFrame = Frame;
	if (!DragSpan && (SelectedSeconds() < ViewOffset || SelectedSeconds() > ViewOffset + VisibleSeconds()))
	{
		PanTo(SelectedSeconds() - VisibleSeconds() * .5f);
	}
	if (!ScrubGrips)
	{
		ScrubGrips = MakeShared<FGripMixer>();
		if (Prepare(*ScrubGrips, ScrubSpeaker, true) != ESonyPadResult::Pending)
		{
			InvalidateSelection();
			Message = LOCTEXT("CheckTheMixSourcesAndTiming", "Check the mix sources and timing before scrubbing.").ToString();
			return;
		}
	}
	// Render only the next plot window. Reuse the prepared PCM during the gesture.
	SeekGrips(*ScrubGrips, Frame, Samples);
	Samples.SetNumUninitialized(Grips::SampleRate / 2, EAllowShrinking::No);
	(void)ScrubGrips->Render(Samples);
	Mono.Reset();
	if (ScrubSpeaker)
	{
		ScrubSpeaker->SeekPreview(Frame);
		Mono.SetNumUninitialized(Grips::SampleRate / 4);
		(void)ScrubSpeaker->Render(Mono);
	}
	Plot.Update(Samples, Mono);
	bShowingSelection = true;
}

ESonyPadResult FMixerPreview::Prepare(FGripMixer& Mixer, TSharedPtr<FMixSpeaker>& Cue, bool bForScrub)
{
	if (Speaker.Enabled())
	{
		Cue = FMixSpeaker::Create(Speaker.Samples, 1.f, Speaker.bLoop, Speaker.Volume, 0.f, Speaker.Timing, Speaker.WaveLoop);
		if (!Cue) { return ESonyPadResult::InvalidArgument; }
	}
	for (const auto& Row : Layers)
	{
		FSonyPadGripLayerHandle Handle;
		const auto Result = Mixer.Add(GetTransientPackage(), TArray<float>{Row->Samples()}, Controls(*Row), Handle);
		if (Result != ESonyPadResult::Pending) { return Result; }
		if (!bForScrub)
		{
			Row->Live.Handle = Handle;
			Row->bIndependent = false;
		}
	}
	return ESonyPadResult::Pending;
}

bool FMixerPreview::SpeakerInRegion() const
{
	return Speaker.Enabled() && InRegion(Speaker.Timing, Speaker.Samples.Num(), Speaker.bLoop, Region);
}

bool FMixerPreview::CanPlayLoop() const
{
	return Region.IsSet() && !Layers.IsEmpty() && (SpeakerInRegion() || Layers.ContainsByPredicate([this](const auto& Row)
	{
		return InRegion(Row->Timing, Row->Samples().Num() / 2, Row->bLoop, Region);
	}));
}

ESonyPadResult FMixerPreview::PlayLoop()
{
	if (!CanPlayLoop()) { return ESonyPadResult::InvalidArgument; }
	return Launch(nullptr, Region.First, Region);
}

ESonyPadResult FMixerPreview::PlayFromSelection()
{
	if (!CanPlaySelection()) { return ESonyPadResult::InvalidArgument; }
	return Launch(nullptr, SelectedFrame);
}

ESonyPadResult FMixerPreview::Play(FPreviewLayer* Only)
{
	return Launch(Only, 0);
}

ESonyPadResult FMixerPreview::StartRow(FPreviewLayer& Layer)
{
	Layer.bIndependent = true;
	Layer.Live = {};
	Layer.Live.Timeline.Configure(Layer.Timing);
	return Stream->Add(GetTransientPackage(), TArray<float>{Layer.Samples()}, Controls(Layer), Layer.Live.Handle);
}

ESonyPadResult FMixerPreview::Launch(FPreviewLayer* Only, int32 FromFrame, FMixLoopRegion Repeat)
{
	if (Only && (Paused() || LoopingRegion())) { return ESonyPadResult::Busy; }
	if (Layers.IsEmpty() || (Only && !Layers.ContainsByPredicate([Only](const auto& Row) { return &*Row == Only; })) ||
		(Only ? !Only->Timing.IsValid() : !Speaker.Timing.IsValid() ||
			Layers.ContainsByPredicate([](const auto& Row) { return !Row->Timing.IsValid(); })))
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (Only && Stream && (!bHardware || Diagnostics().View.MixerPreview == Stream))
	{
		// Retrigger just one voice. A fully drained stream needs a new transport submission.
		StopLayer(*Only);
		if (Stream)
		{
			const auto Result = StartRow(*Only);
			if (Result != ESonyPadResult::StaleHandle) { return Result; }
		}
	}

	// A row restart can need a fresh grip stream after the last row finished. Leave the cue alone.
	if (Only && Voice) { StopGrips(); }
	else { Stop(); }
	Stream = MakeShared<FGripMixer>();
	auto Result = Only ? StartRow(*Only) : Prepare(*Stream, Voice, false);
	if (Result == ESonyPadResult::Pending)
	{
		if (FromFrame)
		{
			SeekGrips(*Stream, FromFrame, Samples);
			if (Voice)
			{
				Voice->SeekPreview(FromFrame);
				if (!Voice->Playing()) { Voice.Reset(); }
			}
		}
		// Never send the local warmup to the controller or show it as live history.
		Stream->EnablePreview(Repeat);
		if (!Only && Voice)
		{
			Voice->EnablePreview(Repeat);
			if (!Voice->Playing()) { Voice.Reset(); }
		}
		ReadPosition(0);
		if (bHardware) { Result = Diagnostics().PreviewMix(Stream.ToSharedRef(), Only ? nullptr : Voice); }
		else if (Active.IsEmpty()) { StopGrips(); }
	}
	if (Result != ESonyPadResult::Pending)
	{
		if (Only) { StopGrips(); }
		else { Stop(); }
		return Result;
	}
	bRegionSession = Repeat.IsSet();
	Plot = {};
	return Result;
}

void FMixerPreview::Pause()
{
	if (!Running()) { return; }
	if (bHardware)
	{
		auto& Pad = Diagnostics();
		PausedDevice = Pad.View.Selected;
		if (Stream && Pad.View.MixerPreview == Stream)
		{
			Stream = Stream->DetachPreview();
			Pad.StopSlot(ESlot::Haptics);
		}
		else { StopGrips(); }
		if (Voice && Pad.View.MixerSpeaker == Voice) { Pad.StopSlot(ESlot::Speaker); }
		else { StopSpeaker(); }

		ReadPosition(0);
		if (Stream && Active.IsEmpty()) { StopGrips(); }
		// The two stop requests can straddle a device pull. Keep a paired cue
		// aligned with the captured grip frame, excluding independent row restarts.
		if (Voice)
		{
			for (const auto& Row : Layers)
			{
				if (!Row->Playing() || Row->bIndependent) { continue; }
				Voice->SeekPreview(Row->Live.Timeline.Frame);
				Voice->ReadPreview(Mono, SpeakerProgress, SpeakerPosition);
				break;
			}
			if (!Voice->Playing()) { StopSpeaker(); }
		}
		Plot.Update(Samples, Mono);
	}
	bPaused = HasSession();
}

ESonyPadResult FMixerPreview::Resume()
{
	if (!Paused()) { return ESonyPadResult::StaleHandle; }
	if (bHardware)
	{
		if (PausedDevice != Diagnostics().View.Selected)
		{
			Stop();
			return ESonyPadResult::Unpaired;
		}
		// A speaker can outlast all grip layers. Use the same synchronized route.
		const auto Grips = Stream ? Stream.ToSharedRef() : MakeShared<FGripMixer>();
		const auto Result = Diagnostics().PreviewMix(Grips, Voice);
		if (Result != ESonyPadResult::Pending) { return Result; }
		Stream = Grips;
	}
	bPaused = false;
	return ESonyPadResult::Pending;
}

void FMixerPreview::Update()
{
	InvalidateSelection();
	Message.Reset();
	if (!Stream) { return; }
	for (const auto& Row : Layers)
	{
		if (Row->Playing() && !Stream->UpdatePreview(GetTransientPackage(), Row->Live.Handle, Controls(*Row)))
		{
			Row->Live = {};
		}
	}
	if (Paused())
	{
		// No tick runs while paused. Apply edits to queued starts and retire trimmed clips now.
		ReadPosition(0);
		if (Active.IsEmpty()) { StopGrips(); }
	}
}

void FMixerPreview::StopLayer(FPreviewLayer& Layer)
{
	if (Stream && Layer.Playing())
	{
		(void)Stream->Stop(GetTransientPackage(), Layer.Live.Handle, 0.f);
		Layer.Live = {};
		if (!Stream->HasLayers()) { StopGrips(); }
	}
}

void FMixerPreview::StopGrips()
{
	if (!Stream) { return; }
	if (bHardware && Diagnostics().View.MixerPreview == Stream)
	{
		Diagnostics().StopSlot(ESlot::Haptics);
	}
	Stream.Reset();
	Active.Reset();
	for (const auto& Row : Layers) { Row->Live = {}; }
}

void FMixerPreview::StopSpeaker()
{
	if (Voice && bHardware && Diagnostics().View.MixerSpeaker == Voice)
	{
		Diagnostics().StopSlot(ESlot::Speaker);
	}
	Voice.Reset();
	SpeakerProgress = 0.f;
	SpeakerPosition = {};
	if (bSpeakerSolo)
	{
		bSpeakerSolo = false;
		Update();
	}
}

void FMixerPreview::Stop()
{
	EndScrub();
	if (bShowingSelection) { Plot = {}; }
	bShowingSelection = false;
	bPaused = false;
	bRegionSession = false;
	StopGrips();
	StopSpeaker();
	Samples.Reset();
	Mono.Reset();
	Fraction = 0.;
}

void FMixerPreview::Tick(double DeltaSeconds)
{
	if (!Running()) { return; }
	Fraction += FMath::Clamp(DeltaSeconds, 0., .25) * Grips::SampleRate;
	const int32 Frames = FMath::FloorToInt(Fraction);
	Fraction -= Frames;
	if (!bHardware)
	{
		// Visual mode advances both lanes together. Only the transport worker renders hardware streams.
		if (!Frames) { return; }
		if (Stream)
		{
			Samples.SetNumUninitialized(Frames * 2, EAllowShrinking::No);
			(void)Stream->Render(Samples);
		}
		if (Voice)
		{
			Mono.SetNumUninitialized(Frames, EAllowShrinking::No);
			(void)Voice->Render(Mono);
		}
	}

	ReadPosition(Frames);
	Plot.Update(Samples, Mono);
	if (Voice && (bHardware ? Diagnostics().View.MixerSpeaker != Voice : !Voice->Playing())) { StopSpeaker(); }
	if (Stream && (bHardware ? Diagnostics().View.MixerPreview != Stream : Active.IsEmpty())) { StopGrips(); }
}

void FMixerPreview::ReadPosition(int32 Frames)
{
	// Let a shorter track scroll off the 250 ms plot while the other continues.
	const auto ScrollSilence = [](TArray<float>& History, int32 Count)
	{
		Count = FMath::Min(History.Num(), Count);
		if (!Count) { return; }
		History.RemoveAt(0, Count, EAllowShrinking::No);
		History.AddZeroed(Count);
	};
	if (Stream) { Stream->ReadPreview(Samples, Active); }
	else { ScrollSilence(Samples, 2 * Frames); }
	if (Voice) { Voice->ReadPreview(Mono, SpeakerProgress, SpeakerPosition); }
	else { ScrollSilence(Mono, Frames); }
	for (const auto& Row : Layers)
	{
		const auto* State = Active.FindByPredicate([&](const auto& Entry) { return Entry.Handle == Row->Live.Handle; });
		Row->Live = State ? *State : FGripPreviewState{};
	}
}
}

#undef LOCTEXT_NAMESPACE
