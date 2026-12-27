#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadPlots.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

namespace SonyPad
{
enum class EFeedbackField : uint8 { Start, Duration, Strength };

struct FFeedbackDraft
{
	FFeedbackDraft();
	FGripPlot Plot;
	FString Message;
	bool bPlotDirty = true;
	FFeedbackTimeline Timeline;
	int32 SelectedCue = 0;
	float Cursor = 0.f;
	float PlotStart = 0.f;
	bool bTimelineValid = false;
	bool bVisual = false;
	bool bVisualPaused = false;
	bool bScrubbing = false;
	bool bVisualLoop = false;
	int32 SnapMilliseconds = 0;

	static constexpr int32 MaxEdits = 32;
	void BeginGesture();
	void EndGesture();
	[[nodiscard]] bool InGesture() const { return bGesture || bScrubbing; }
	[[nodiscard]] int32 HistoryIndex() const { return EditIndex; }
	[[nodiscard]] int32 HistorySize() const { return States.Num() - 1; }
	[[nodiscard]] const FString& HistoryLabel(int32 Index) const;
	[[nodiscard]] bool CanUndo() const { return !InGesture() && !Pending && EditIndex > 0; }
	[[nodiscard]] bool CanRedo() const { return !InGesture() && !Pending && EditIndex < HistorySize(); }
	[[nodiscard]] bool Undo() { return GoToEdit(EditIndex - 1); }
	[[nodiscard]] bool Redo() { return GoToEdit(EditIndex + 1); }
	[[nodiscard]] bool GoToEdit(int32 Index);

	[[nodiscard]] float TimelineSeconds() const;
	[[nodiscard]] float SelectedSeconds() const { return Cursor; }
	[[nodiscard]] float Zoom() const { return ViewZoom; }
	[[nodiscard]] float MaxZoom() const;
	[[nodiscard]] float ViewStart() const { return ViewOffset; }
	[[nodiscard]] float VisibleSeconds() const { return TimelineSeconds() / ViewZoom; }
	void SetZoom(float Factor, float Anchor);
	void PanTo(float Seconds);
	void RevealCursor();
	[[nodiscard]] float Snap(float Seconds) const;
	[[nodiscard]] FMixLoopRegion LoopRegion() const { return Region; }
	[[nodiscard]] float LoopStart() const { return FFeedbackTimeline::Seconds(Region.First); }
	[[nodiscard]] float LoopEnd() const { return FFeedbackTimeline::Seconds(Region.End); }
	[[nodiscard]] bool CanPlayLoop() const { return bTimelineValid && Timeline.CanRepeat(Region); }
	void SetLoopRegion(float First, float End);
	[[nodiscard]] FFeedbackCueEdit ProposeCue(EFeedbackCueEdit Kind, float Seconds, bool bFree) const;
	[[nodiscard]] bool CommitCue(const FFeedbackCueEdit& Edit);

	// Index zero is the required first cue. The inspector retains a valid index with an empty selection.
	[[nodiscard]] int32 CueCount() const { return 1 + Settings().TriggerCues.Num(); }
	[[nodiscard]] bool IsSelected(int32 Index) const { return Selection.Contains(Index); }
	[[nodiscard]] int32 SelectionCount() const { return Selection.Num(); }
	[[nodiscard]] int32 ClipboardCount() const { return Clipboard->Settings.TriggerCues.Num(); }
	void SelectCue(int32 Index, bool bToggle = false, bool bRange = false, bool bRowOrder = false);
	[[nodiscard]] bool IsCue(int32 Index) const { return Index >= 0 && Index < CueCount(); }
	[[nodiscard]] const FSonyPadCueStyle& Style(int32 Index) const;
	[[nodiscard]] FString CueName(int32 Index) const;
	[[nodiscard]] float CueStart(int32 Index) const;
	[[nodiscard]] const FSonyPadCueMix& CueMix(int32 Index) const;
	[[nodiscard]] bool ToggleCueMix(int32 Index, bool FSonyPadCueMix::* Flag);
	[[nodiscard]] float CueStrength(int32 Index) const;
	[[nodiscard]] bool SetCueStrength(int32 Index, float Value);
	[[nodiscard]] bool SetTriggerScale(float Value);
	// The tester checks a running controller preview before committing the new draft or history.
	TFunction<bool(const FFeedbackTimeline&)> OnUpdateTriggers;
	[[nodiscard]] bool PlayCue(int32 Index, double Now, bool bController);
	[[nodiscard]] int32 PreviewCue() const { return Audition; }
	[[nodiscard]] bool PreviewingCue() const { return Audition != INDEX_NONE; }
	[[nodiscard]] float CueElapsed() const { return AuditionSeconds; }
	[[nodiscard]] float CueDuration() const { return FFeedbackTimeline::Seconds(AuditionTimeline.End); }
	void SyncControllerCue(bool bActive, float Seconds);
	[[nodiscard]] bool HasLockedSelection() const;
	[[nodiscard]] bool EditLocked(int32 Index) const;
	[[nodiscard]] bool RenameCue(int32 Index, const FString& Name);
	void SetCueColor(int32 Index, ESonyPadLayerColor Color);
	void SetCueLocked(int32 Index, bool bLock);
	void ToggleSelectionLock();
	[[nodiscard]] bool CanReorder(int32 Source, int32 Target, bool bAfter) const;
	[[nodiscard]] bool Reorder(int32 Source, int32 Target, bool bAfter);
	[[nodiscard]] uint64 CueRevision() const { return Revision; }
	void SelectAll(bool bAll);
	[[nodiscard]] bool CopySelection();
	[[nodiscard]] bool PasteSelection(bool bDuplicate);
	[[nodiscard]] bool NudgeSelection(int32 Direction);
	[[nodiscard]] TOptional<float> CueValue(EFeedbackField Field) const;
	[[nodiscard]] bool SetCueValue(EFeedbackField Field, float Value);
	[[nodiscard]] FSonyPadTriggerCue* Extra();
	[[nodiscard]] const TObjectPtr<USonyPadTriggerEffectAsset>& TriggerAsset();
	[[nodiscard]] bool SetTriggerAsset(USonyPadTriggerEffectAsset* Asset);
	[[nodiscard]] float& TriggerStart();
	[[nodiscard]] float& TriggerDuration();
	void AddCue();
	void RemoveCue();
	void SetCursor(float Seconds);
	[[nodiscard]] bool PlayVisual(double Now, bool bLoop = false);
	void TickVisual(double Now);
	void PauseVisual(double Now);
	void StopVisual();

	[[nodiscard]] USonyPadFeedback* GetAsset() const;
	[[nodiscard]] FSonyPadFeedbackSettings& Settings() { return Working->Settings; }
	[[nodiscard]] const FSonyPadFeedbackSettings& Settings() const { return Working->Settings; }
	[[nodiscard]] bool HasEdits() const { return Settings() != Original->Settings; }
	[[nodiscard]] bool HasConflict() const;
	[[nodiscard]] bool HasSources() const;
	[[nodiscard]] FSonyPadTriggerEffect Response(bool bRight) const;
	void Load(USonyPadFeedback* Asset);
	void Changed(const FString& Label = NSLOCTEXT("SonyPadTester", "EditFeedback", "Edit feedback").ToString());
	[[nodiscard]] bool Render(FMixLoopRegion Preview = {});
	[[nodiscard]] bool ApplyChanges();
	void Save(bool bSaveAs);

private:
	// A state can be reached from either direction. Selection and scrubbing between commands
	// affect the next undo, without changing the earlier command's redo position.
	struct FPosition
	{
		TSet<int32> Selected;
		int32 Active = 0;
		int32 Anchor = 0;
		float Seconds = 0.f;
	};
	struct FState
	{
		TStrongObjectPtr<USonyPadFeedback> Data;
		FMixLoopRegion Region;
		FPosition Before, After;
		FString Label;
		int32 StrengthCue = INDEX_NONE;
	};
	class [[nodiscard]] FEdit
	{
	public:
		FEdit(FFeedbackDraft& InDraft, const FString& Label, bool bDescribeCues = false);
		~FEdit();
		FEdit(const FEdit&) = delete;
		FEdit& operator=(const FEdit&) = delete;
	private:
		FFeedbackDraft& Draft;
		bool bOwner;
	};
	[[nodiscard]] FPosition Position() const;
	void CommitEdit();
	void ResetHistory();
	TArray<FState> States;
	TOptional<FState> Pending;
	int32 EditIndex = 0;
	bool bGesture = false;

	[[nodiscard]] FSonyPadCueStyle& MutableStyle(int32 Index);
	[[nodiscard]] TArray<int32> PlanOrder(int32 Source, int32 Target, bool bAfter) const;
	uint64 Revision = 0;
	static void WriteCue(FSonyPadFeedbackSettings& Settings, int32 Index, const FSonyPadTriggerCue& Cue);
	[[nodiscard]] static FSonyPadTriggerCue ReadCue(const FSonyPadFeedbackSettings& Source, int32 Index);
	[[nodiscard]] FSonyPadTriggerCue ReadCue(int32 Index) const { return ReadCue(Settings(), Index); }
	[[nodiscard]] FString HistoryDetail(const FSonyPadFeedbackSettings& Before) const;
	[[nodiscard]] TArray<FSonyPadTriggerCue> GatherCues() const;
	[[nodiscard]] FSonyPadFeedbackSettings EditedCues(const FFeedbackCueEdit& Edit) const;
	[[nodiscard]] bool ApplyCues(FSonyPadFeedbackSettings&& Next, float Time);
	[[nodiscard]] bool ApplyTriggerMix(FSonyPadFeedbackSettings&& Next);
	void RebuildTimeline();
	void RefreshTimeline();
	TSet<int32> Selection{0};
	int32 SelectionAnchor = 0;
	FMixLoopRegion Region;
	float ViewZoom = 1.f;
	float ViewOffset = 0.f;
	// A one-shot trigger audition has its own clock. It cannot move the edit cursor or consume the loop.
	FFeedbackTimeline AuditionTimeline;
	int32 Audition = INDEX_NONE;
	float AuditionSeconds = 0.f;
	double LastTick = 0.;
	double VisualTime = 0.;
	int64 VisualEnd = 0;
	// Transient UObjects keep all referenced assets visible to GC during offline editing and reload.
	TStrongObjectPtr<USonyPadFeedback> Working;
	TStrongObjectPtr<USonyPadFeedback> Original;
	TStrongObjectPtr<USonyPadFeedback> Clipboard;
	TStrongObjectPtr<USonyPadFeedback> Selected;
};
}
