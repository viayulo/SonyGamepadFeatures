#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadPlots.h"
#include "SonyPadWaveImport.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

namespace SonyPad
{
class FMixSpeaker;

struct FPreviewLayer : FSonyPadHapticMixLayer
{
	// A WAV already contains the centered source. Only synthesized clips need a separate preview cache.
	TArray<float> Generated;
	FGripPreviewState Live;
	bool bIndependent = false;
	bool bSelected = false;
	int32 OriginalIndex = INDEX_NONE;

	[[nodiscard]] TConstArrayView<float> Samples() const
	{
		return Grip.Source == ESonyPadHapticSource::Wave ? Grip.GripSamples : Generated;
	}
	[[nodiscard]] bool Playing() const { return Live.Handle.Id.IsValid(); }
};

// A session owns immutable, centered grip clips. No live link to assets, drafts or gameplay objects.
class FMixerPreview
{
public:
	TArray<TSharedRef<FPreviewLayer>> Layers;
	FSonyPadMixSpeaker Speaker;
	FMixTimeline SpeakerPosition;
	float SpeakerProgress = 0.f;
	bool bSpeakerSolo = false;
	FGripPlot Plot;
	FString Message;

	[[nodiscard]] USonyPadHapticMix* GetAsset() const;
	[[nodiscard]] bool HasEdits() const;
	[[nodiscard]] bool HasConflict() const;
	[[nodiscard]] bool Load(USonyPadHapticMix* Asset);
	[[nodiscard]] bool ApplyChanges();
	void Save(bool bSaveAs);

	// One local edit can span multiple setters or one continuous Slate gesture.
	class [[nodiscard]] FEdit
	{
	public:
		FEdit(FMixerPreview& InMix, const FString& Label, const FString& Subject = {});
		~FEdit();
		FEdit(const FEdit&) = delete;
		FEdit& operator=(const FEdit&) = delete;
	private:
		FMixerPreview& Mix;
		bool bOwner;
	};
	static constexpr int32 MaxEdits = 32;
	void BeginGesture();
	void EndGesture();
	[[nodiscard]] bool InGesture() const { return bGesture; }
	[[nodiscard]] int32 HistoryIndex() const { return Cursor; }
	[[nodiscard]] int32 HistorySize() const { return Edits.Num(); }
	[[nodiscard]] const FString& HistoryLabel(int32 Index) const;
	[[nodiscard]] bool CanUndo() const { return !bGesture && !Pending && Cursor > 0; }
	[[nodiscard]] bool CanRedo() const { return !bGesture && !Pending && Cursor < Edits.Num(); }
	[[nodiscard]] bool Undo() { return GoToEdit(Cursor - 1); }
	[[nodiscard]] bool Redo() { return GoToEdit(Cursor + 1); }
	[[nodiscard]] bool GoToEdit(int32 Index);

	[[nodiscard]] bool Full() const { return Layers.Num() >= FGripMixer::MaxLayers; }
	[[nodiscard]] bool HasSession() const { return Stream || Voice; }
	[[nodiscard]] bool Running() const { return !bPaused && HasSession(); }
	[[nodiscard]] bool Paused() const { return bPaused && HasSession(); }
	[[nodiscard]] bool SpeakerPlaying() const { return Voice.IsValid(); }
	[[nodiscard]] bool ImportSpeaker(TConstArrayView<uint8> File, const FString& Path, WaveImport::FRange Range = {});
	[[nodiscard]] bool ImportPair(const FString& Path, WaveImport::FRange Range = {});
	[[nodiscard]] bool UseSpeaker(const FSonyPadHapticSettings& Draft);
	void UpdateSpeaker();
	void RemoveSpeaker();
	void StopSpeaker();
	[[nodiscard]] bool Hardware() const { return bHardware; }
	[[nodiscard]] bool Muted(const FPreviewLayer& Layer) const;
	// An unbounded loop contributes one pass when sizing or arranging the timeline.
	[[nodiscard]] int32 SpanFrames(const FPreviewLayer* Layer) const;
	[[nodiscard]] float TimelineSeconds() const;
	// View coordinates are independent of the full mix duration and the transport.
	[[nodiscard]] float Zoom() const { return ViewZoom; }
	[[nodiscard]] float MaxZoom() const;
	[[nodiscard]] float VisibleSeconds() const { return TimelineSeconds() / ViewZoom; }
	[[nodiscard]] float ViewStart() const { return ViewOffset; }
	void SetZoom(float Factor, float AnchorSeconds);
	void PanTo(float Seconds);
	int32 SnapMilliseconds = 0;
	[[nodiscard]] float Snap(float Seconds) const;
	void SetLoopRegion(float First, float End);
	[[nodiscard]] FMixLoopRegion LoopRegion() const { return Region; }
	[[nodiscard]] float LoopStart() const { return static_cast<float>(Region.First) / Grips::SampleRate; }
	[[nodiscard]] float LoopEnd() const { return static_cast<float>(Region.End) / Grips::SampleRate; }
	[[nodiscard]] bool SpeakerInRegion() const;
	[[nodiscard]] bool CanPlayLoop() const;
	[[nodiscard]] bool LoopingRegion() const { return bRegionSession && HasSession(); }
	[[nodiscard]] ESonyPadResult PlayLoop();
	// Grip selection and copied settings belong to this tester session.
	[[nodiscard]] int32 SelectionCount() const;
	void SelectLayer(const TSharedRef<FPreviewLayer>& Row, bool bToggle, bool bRange);
	void SelectAll(bool bSelect);
	[[nodiscard]] bool HasLockedLayers(bool bSelectedOnly = false) const;
	[[nodiscard]] bool EditLocked(const FPreviewLayer* Row) const;
	[[nodiscard]] static bool ValidName(const FString& Name);
	[[nodiscard]] bool Rename(FPreviewLayer& Row, const FString& Name);
	void SetLayerColor(FPreviewLayer& Row, ESonyPadLayerColor Color);
	void SetLocked(FPreviewLayer& Row, bool bLocked);
	void ToggleSelectionLock();
	[[nodiscard]] bool CanReorder(const FPreviewLayer& Source, const FPreviewLayer& Target, bool bAfter) const;
	[[nodiscard]] bool Reorder(const FPreviewLayer& Source, const FPreviewLayer& Target, bool bAfter);
	void NudgeSelection(int32 Direction);
	void SetTiming(FPreviewLayer* Layer, float FSonyPadMixTiming::* Field, float Value);
	void SetLoop(FPreviewLayer* Layer, bool bLoop);
	void SetSelectedFlag(bool FSonyPadHapticMixLayer::* Flag, bool bValue);
	void RemoveSelected();
	[[nodiscard]] int32 ClipboardCount() const { return Clipboard.Num(); }
	[[nodiscard]] bool CopySelection();
	[[nodiscard]] TOptional<FText> PasteError(bool bDuplicate) const;
	[[nodiscard]] bool PasteSelection(bool bDuplicate);
	[[nodiscard]] bool Arrange(bool bSequence);
	void SetStart(FPreviewLayer* Layer, float Seconds);
	float DragSpan = 0.f;
	[[nodiscard]] bool Add(const FSonyPadHapticSettings& Settings, const FString& Name);
	void Remove(TSharedRef<FPreviewLayer> Layer);
	void Clear();
	void SetHardware(bool bEnabled);
	// Transient transport state. Scrubbing never submits a stream to a device.
	void Scrub(float Seconds);
	void EndScrub();
	void EndClipDrag() { InvalidateSelection(); }
	[[nodiscard]] bool ShowingSelection() const { return bShowingSelection; }
	[[nodiscard]] float SelectedSeconds() const { return static_cast<float>(SelectedFrame) / Grips::SampleRate; }
	[[nodiscard]] float PositionSeconds() const;
	[[nodiscard]] bool SpeakerAtSelection() const;
	[[nodiscard]] bool CanPlaySelection() const;
	[[nodiscard]] ESonyPadResult PlayFromSelection();
	void Pause();
	[[nodiscard]] ESonyPadResult Resume();
	[[nodiscard]] ESonyPadResult Play(FPreviewLayer* Only = nullptr);
	void Update();
	void StopLayer(FPreviewLayer& Layer);
	void Stop();
	void Tick(double DeltaSeconds);

private:
	// Rows own immutable sources and synthesis caches. Store only their editable controls by value.
	struct FGripState
	{
		TSharedRef<FPreviewLayer> Row;
		FString Name;
		ESonyPadLayerColor Color;
		bool bLocked;
		FSonyPadMixTiming Timing;
		float Strength;
		float Pan;
		int32 Priority;
		bool bLoop;
		bool bMute;
		bool bSolo;
		[[nodiscard]] bool operator==(const FGripState& Other) const
		{
			return Row == Other.Row && Name.Equals(Other.Name) && Color == Other.Color && bLocked == Other.bLocked &&
				Timing == Other.Timing && Strength == Other.Strength && Pan == Other.Pan && Priority == Other.Priority &&
				bLoop == Other.bLoop && bMute == Other.bMute && bSolo == Other.bSolo;
		}
	};
	struct FEditState
	{
		TArray<FGripState> Grips;
		TSharedPtr<const TArray<float>> SpeakerPCM;
		FString FileName;
		FSonyPadWaveLoop WaveLoop;
		FSonyPadMixTiming Timing;
		float Volume = 0.f;
		bool bLoop = false;
		bool bMute = false;
		FMixLoopRegion Region;
		[[nodiscard]] bool operator==(const FEditState&) const = default;
	};
	struct FSnapshot
	{
		FEditState State;
		int32 Selection = 0;
		int32 Anchor = INDEX_NONE;
	};
	struct FStep
	{
		FString Label;
		FSnapshot Before;
		FSnapshot After;
	};
	[[nodiscard]] FSnapshot Capture();
	void CommitEdit();
	void ResetHistory();
	TArray<FStep> Edits;
	TOptional<FStep> Pending;
	TOptional<float> EditedSeconds;
	TSharedPtr<const TArray<float>> SpeakerPCM;
	TArray<TWeakPtr<FPreviewLayer>> SavedRows;
	FString BaseLabel{NSLOCTEXT("SonyPadTester", "NewMix", "New mix").ToString()};
	int32 Cursor = 0;
	bool bGesture = false;

	void Remember(USonyPadHapticMix* Asset);
	void ResetLayers();
	void UpdateRegion(float First, float End);
	void ReplaceSpeaker(FSonyPadMixSpeaker&& Track);
	void StopGrips();
	TWeakPtr<FPreviewLayer> SelectionAnchor;
	TArray<FSonyPadHapticMixLayer> Clipboard;
	TStrongObjectPtr<USonyPadHapticMix> Selected;
	TArray<FSonyPadHapticMixLayer> Original;
	FSonyPadMixSpeaker OriginalSpeaker;
	bool bSpeakerSourceChanged = false;

	[[nodiscard]] FGripLayerParams Controls(const FPreviewLayer& Layer) const;
	[[nodiscard]] ESonyPadResult Prepare(FGripMixer& Mixer, TSharedPtr<FMixSpeaker>& Cue, bool bForScrub);
	[[nodiscard]] ESonyPadResult Launch(FPreviewLayer* Only, int32 FromFrame, FMixLoopRegion Repeat = {});
	[[nodiscard]] ESonyPadResult StartRow(FPreviewLayer& Layer);
	void InvalidateSelection();
	void ReadPosition(int32 Frames);
	float ViewZoom = 1.f;
	float ViewOffset = 0.f;
	FMixLoopRegion Region;
	bool bRegionSession = false;
	int32 SelectedFrame = 0;
	int32 PausedDevice = 0;
	bool bPaused = false;
	bool bShowingSelection = false;
	TSharedPtr<FGripMixer> ScrubGrips;
	TSharedPtr<FMixSpeaker> ScrubSpeaker;
	TSharedPtr<FGripMixer> Stream;
	TSharedPtr<FMixSpeaker> Voice;
	TArray<FGripPreviewState> Active;
	TArray<float> Samples;
	TArray<float> Mono;
	double Fraction = 0.;
	bool bHardware = false;
};
}
