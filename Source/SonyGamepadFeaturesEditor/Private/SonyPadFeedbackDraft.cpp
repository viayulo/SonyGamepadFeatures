#include "SonyPadFeedbackDraft.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "ScopedTransaction.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadHapticAssetIO.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTimelineView.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
FFeedbackDraft::FFeedbackDraft()
	: Working{NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient)},
	  Original{NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient)},
	  Clipboard{NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient)}
{
	ResetHistory();
}

USonyPadFeedback* FFeedbackDraft::GetAsset() const
{
	return IsValid(Selected.Get()) ? Selected.Get() : nullptr;
}

bool FFeedbackDraft::HasConflict() const
{
	return GetAsset() && Selected->Settings != Original->Settings;
}

bool FFeedbackDraft::HasSources() const
{
	const auto& Cue = Settings();
	return IsValid(Cue.TriggerEffect.Get()) &&
		((IsValid(Cue.HapticEffect.Get()) && !Cue.HapticMix) || (IsValid(Cue.HapticMix.Get()) && !Cue.HapticEffect));
}

FSonyPadTriggerCue* FFeedbackDraft::Extra()
{
	auto& Cues = Settings().TriggerCues;
	return Cues.IsValidIndex(SelectedCue - 1) ? &Cues[SelectedCue - 1] : nullptr;
}

const TObjectPtr<USonyPadTriggerEffectAsset>& FFeedbackDraft::TriggerAsset()
{
	return Extra() ? Extra()->TriggerEffect : Settings().TriggerEffect;
}

bool FFeedbackDraft::SetTriggerAsset(USonyPadTriggerEffectAsset* Asset)
{
	if (SelectionCount() != 1 || EditLocked(SelectedCue) || TriggerAsset() == Asset) { return false; }
	const FEdit Step{*this, LOCTEXT("TriggerEffect", "Trigger effect").ToString(), true};
	if (auto* Cue = Extra()) { Cue->TriggerEffect = Asset; }
	else { Settings().TriggerEffect = Asset; }
	RebuildTimeline();
	return true;
}

float& FFeedbackDraft::TriggerStart()
{
	return Extra() ? Extra()->StartSeconds : Settings().TriggerDelaySeconds;
}

float& FFeedbackDraft::TriggerDuration()
{
	return Extra() ? Extra()->DurationSeconds : Settings().TriggerDurationSeconds;
}

void FFeedbackDraft::AddCue()
{
	const FEdit Step{*this, LOCTEXT("AddCue", "Add cue").ToString()};
	auto Cue = ReadCue(SelectedCue);
	Cue.Style.bLocked = false;
	const auto Last = FMath::Max3(Timeline.TriggerEnd(0), Timeline.TriggerEnd(1), Timeline.MutedEnd);
	Cue.StartSeconds = FMath::Min(60.f, FMath::Max(Cursor, FFeedbackTimeline::Seconds(Last)));
	++Revision;
	SelectCue(Settings().TriggerCues.Add(Cue) + 1);
	RebuildTimeline();
	SetCursor(Cue.StartSeconds);
	RevealCursor();
}

FSonyPadTriggerEffect FFeedbackDraft::Response(bool bRight) const
{
	if (PreviewingCue())
	{
		const auto* Preview = AuditionTimeline.At(bRight ? 1 : 0, 0);
		return Preview ? Preview->Effect : FSonyPadTriggerEffect{};
	}
	const auto* Span = Timeline.At(bRight ? 1 : 0, FFeedbackTimeline::Frames(Cursor));
	return bTimelineValid && Span ? Span->Effect : FSonyPadTriggerEffect{};
}

float FFeedbackDraft::TimelineSeconds() const
{
	const float Length = FFeedbackTimeline::Seconds(FMath::Max(Timeline.PreviewEnd, Timeline.MutedEnd));
	// Preserve the selected time range when rewinding an open-ended source.
	return FMath::Max(.001f, Timeline.End == MAX_int64 ?
		FMath::Max(FMath::Max3(2.f, Length, FMath::CeilToFloat(Cursor)), LoopEnd()) : Length);
}

float FFeedbackDraft::MaxZoom() const
{
	return TimelineView::MaxZoom(TimelineSeconds());
}

void FFeedbackDraft::SetZoom(float Factor, float Anchor)
{
	TimelineView::ZoomAt(TimelineSeconds(), Factor, Anchor, ViewZoom, ViewOffset);
}

void FFeedbackDraft::PanTo(float Seconds)
{
	if (FMath::IsFinite(Seconds)) { ViewOffset = FMath::Clamp(Seconds, 0.f, TimelineSeconds() - VisibleSeconds()); }
}

void FFeedbackDraft::RevealCursor()
{
	if (Cursor < ViewOffset || Cursor >= ViewOffset + VisibleSeconds()) { PanTo(Cursor - VisibleSeconds() * .25f); }
}

float FFeedbackDraft::Snap(float Seconds) const
{
	return TimelineView::Snap(Seconds, SnapMilliseconds);
}

void FFeedbackDraft::SetLoopRegion(float First, float End)
{
	if (!FMath::IsFinite(First) || !FMath::IsFinite(End)) { return; }
	const auto Next = TimelineView::Region(First, End, TimelineSeconds());
	if (Next == Region) { return; }
	const FEdit Step{*this, Next.IsSet() ? LOCTEXT("SetLoop", "Set loop").ToString() : LOCTEXT("ClearLoop", "Clear loop").ToString()};
	if (bVisualLoop) { StopVisual(); }
	Region = Next;
	PanTo(ViewOffset);
}

void FFeedbackDraft::SetCursor(float Seconds)
{
	if (!FMath::IsFinite(Seconds)) { return; }
	const int64 Last = bVisualLoop ? Region.End : FMath::Max(Timeline.End, Timeline.MutedEnd);
	Cursor = FMath::Clamp(Seconds, bVisualLoop ? LoopStart() : 0.f,
		FFeedbackTimeline::Seconds(FMath::Max<int64>(0, Last - 1)));
	VisualTime = Cursor;
}

bool FFeedbackDraft::PlayVisual(double Now, bool bLoop)
{
	if (PreviewingCue() || !bTimelineValid || !Timeline.End || (bLoop ? !CanPlayLoop() : FFeedbackTimeline::Frames(Cursor) >= Timeline.End) ||
		!Render(bLoop ? Region : FMixLoopRegion{})) { return false; }
	VisualEnd = Timeline.End;
	bVisualLoop = bLoop;
	if (bLoop) { SetCursor(LoopStart()); }
	RevealCursor();
	LastTick = Now;
	VisualTime = Cursor;
	bVisual = true;
	bVisualPaused = false;
	return true;
}

bool FFeedbackDraft::PlayCue(int32 Index, double Now, bool bController)
{
	if (InGesture() || bVisual || PreviewingCue() || !AuditionTimeline.BuildCuePreview(Settings(), Index)) { return false; }
	Audition = Index;
	AuditionSeconds = 0.f;
	bVisual = !bController;
	LastTick = Now;
	return true;
}

void FFeedbackDraft::SyncControllerCue(bool bActive, float Seconds)
{
	if (!PreviewingCue() || bVisual) { return; }
	if (!bActive) { StopVisual(); }
	else { AuditionSeconds = Seconds; }
}

void FFeedbackDraft::TickVisual(double Now)
{
	if (!bVisual || bVisualPaused) { return; }
	if (PreviewingCue())
	{
		AuditionSeconds += static_cast<float>(FMath::Max(0., Now - LastTick));
		LastTick = Now;
		if (FFeedbackTimeline::Frames(AuditionSeconds) >= AuditionTimeline.End) { StopVisual(); }
		return;
	}
	if (!bScrubbing) { VisualTime += FMath::Max(0., Now - LastTick); }
	LastTick = Now;
	if (bVisualLoop)
	{
		const double Frame = VisualTime * Grips::SampleRate;
		const double Length = Region.End - Region.First;
		if (Frame >= Region.End)
		{
			VisualTime = (Region.First + FMath::Fmod(Frame - Region.First, Length)) / Grips::SampleRate;
		}
	}
	Cursor = static_cast<float>(VisualTime);
	if (bVisualLoop && FFeedbackTimeline::Frames(Cursor) >= Region.End) { Cursor = LoopStart(); }
	else if (!bVisualLoop && FFeedbackTimeline::Frames(Cursor) >= VisualEnd)
	{
		StopVisual();
		SetCursor(0.f);
	}
}

void FFeedbackDraft::PauseVisual(double Now)
{
	if (!bVisual) { return; }
	bVisualPaused = !bVisualPaused;
	LastTick = Now;
}

void FFeedbackDraft::StopVisual()
{
	bVisual = bVisualPaused = bVisualLoop = bScrubbing = false;
	VisualEnd = 0;
	Audition = INDEX_NONE;
	AuditionSeconds = 0.f;
	AuditionTimeline = {};
}

void FFeedbackDraft::Load(USonyPadFeedback* Asset)
{
	++Revision;
	Selected.Reset(Asset);
	Region = {};
	ViewZoom = 1.f;
	ViewOffset = Cursor = 0.f;
	Settings() = Original->Settings = Asset ? Asset->Settings : FSonyPadFeedbackSettings{};
	SelectCue(0);
	RebuildTimeline();
	ResetHistory();
	if (HasSources()) { (void)Render(); }
}

void FFeedbackDraft::Changed(const FString& Label)
{
	const FEdit Step{*this, Label};
	RebuildTimeline();
}

void FFeedbackDraft::RebuildTimeline()
{
	bTimelineValid = Timeline.Build(Settings());
	RefreshTimeline();
}

void FFeedbackDraft::RefreshTimeline()
{
	StopVisual();
	Plot = {};
	bPlotDirty = true;
	Message.Reset();
	if (bTimelineValid)
	{
		SetCursor(Cursor);
		if (Region.IsSet()) { Region = TimelineView::Region(LoopStart(), LoopEnd(), TimelineSeconds()); }
		ViewZoom = FMath::Min(ViewZoom, MaxZoom());
		PanTo(ViewOffset);
	}
	else if (Settings().TriggerEffect)
	{
		Message = Timeline.InvalidCue == INDEX_NONE ? LOCTEXT("CheckTheAudioDelay", "Check the audio delay.").ToString() : FText::Format(LOCTEXT("CheckCue0ChooseAnEffect", "Check cue {0}. Choose an effect and avoid overlapping the same trigger."),
			Timeline.InvalidCue + 1).ToString();
	}
}

bool FFeedbackDraft::Render(FMixLoopRegion Preview)
{
	TArray<float> Stereo, Mono;
	if (!bTimelineValid) { return false; }
	Plot = {};
	bPlotDirty = true;
	// A running trigger-only loop can go silent. Scrubbing it still has a valid, empty audio plot.
	const bool bSilentLoop = Preview.IsSet() && Preview == Region && !Timeline.CanRepeat(Preview);
	if (bSilentLoop || (!Preview.IsSet() && Timeline.MutedEnd > Timeline.End && FFeedbackTimeline::Frames(Cursor) >= Timeline.End))
	{
		PlotStart = bSilentLoop ? LoopStart() : Cursor;
		Message.Reset();
		bPlotDirty = false;
		return true;
	}
	if (RenderFeedbackPreview(Settings(), Stereo, Mono, Preview.IsSet() ? 0.f : Cursor, Preview) != ESonyPadResult::Success)
	{
		Message = LOCTEXT("CheckBothSourceAssetsScalesAnd", "Check both source assets, scales and pan.").ToString();
		return false;
	}
	Message.Reset();
	PlotStart = Preview.IsSet() ? FFeedbackTimeline::Seconds(Preview.First) : Cursor;
	Plot.Update(Stereo, Mono);
	bPlotDirty = false;
	return true;
}

bool FFeedbackDraft::ApplyChanges()
{
	auto* Asset = GetAsset();
	if (!Asset || HasConflict() || !Settings().IsValid()) { return false; }
	if (HasEdits())
	{
		const FScopedTransaction Transaction{NSLOCTEXT("SonyGamepad", "EditFeedback", "Edit Sony Feedback"),
			!Asset->HasAnyFlags(RF_Transient)};
		Asset->Modify();
		Asset->PreEditChange(nullptr);
		Asset->Settings = Settings();
		Asset->PostEditChange();
		Original->Settings = Settings();
	}
	return true;
}

void FFeedbackDraft::Save(bool bSaveAs)
{
	if (!Settings().IsValid())
	{
		Message = LOCTEXT("ChooseValidTriggerAndHapticSources", "Choose valid trigger and haptic sources before saving.").ToString();
		return;
	}
	auto* Asset = GetAsset();
	if (bSaveAs)
	{
		Asset = Cast<USonyPadFeedback>(HapticAssets::Create(USonyPadFeedback::StaticClass(), Asset,
			NSLOCTEXT("SonyGamepad", "SaveFeedbackAs", "Save Sony Feedback As"), HapticAssets::DefaultFeedbackName, Message));
		if (!Asset) { return; }
		Selected.Reset(Asset);
		Original->Settings = Asset->Settings;
	}
	if (!ApplyChanges())
	{
		Message = LOCTEXT("AssetChangedReloadOrSaveA", "Asset changed. Reload or save a separate copy.").ToString();
		return;
	}
	HapticAssets::Save(*Asset, Message);
}
}

#undef LOCTEXT_NAMESPACE
