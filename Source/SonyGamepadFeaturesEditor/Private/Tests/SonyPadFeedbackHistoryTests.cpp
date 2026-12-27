#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadFeedbackDraft.h"

#include "CoreGlobals.h"
#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace SonyPad::Tests
{
namespace
{
void LoadHistoryExample(FFeedbackDraft& Draft)
{
	auto* Asset = NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient);
	auto& Cue = Asset->Settings;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Duration = .2f;
	Cue.TriggerDelaySeconds = .1f;
	auto& Tail = Cue.TriggerCues.AddDefaulted_GetRef();
	Tail.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Tail.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Tail.StartSeconds = .4f;
	Tail.DurationSeconds = .1f;
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.HapticEffect->Settings.Source = ESonyPadHapticSource::Pulse;
	Cue.HapticEffect->Settings.Duration = 1.f;
	Draft.Load(Asset);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackHistoryCuesTest, "SonyGamepadFeatures.Feedback.HistoryCues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackHistoryCuesTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadHistoryExample(D);
	const auto Original = D.Settings();
	D.SelectCue(1, true);
	D.SetCursor(.37f);
	TestTrue(TEXT("Selection, cursor and clipboard have no standalone history"),
		D.CopySelection() && D.HistorySize() == 0 && !D.CanUndo() && !D.CanRedo());
	if (!TestTrue(TEXT("One step duplicates a group"), D.PasteSelection(true) &&
		D.HistoryIndex() == 1 && D.CueCount() == 4)) { return false; }
	const auto Copies = D.Settings();
	D.SelectCue(3);
	D.SetCursor(.95f);
	D.RemoveCue();
	TestTrue(TEXT("Undo removal restores the selection at removal time"),
		D.HistoryIndex() == 2 && D.CueCount() == 3 && D.Undo() && D.Settings() == Copies &&
		D.SelectedCue == 3 && D.SelectionCount() == 1 && D.Cursor == .95f);
	TestTrue(TEXT("Undo duplicate restores both originals and the inspector"),
		D.Undo() && D.Settings() == Original && D.SelectedCue == 1 && D.SelectionCount() == 2 &&
		D.IsSelected(0) && D.Cursor == .37f && !D.HasEdits() && D.ClipboardCount() == 2);
	TestTrue(TEXT("Redo uses the selection immediately after duplication"),
		D.Redo() && D.SelectionCount() == 2 && D.IsSelected(2) && D.IsSelected(3) &&
		D.SelectedCue == 2 && D.Cursor == .5f && D.Settings() == Copies);
	D.SelectCue(1, false, true);
	TestTrue(TEXT("Range anchor restored with the selection"),
		D.SelectionCount() == 2 && D.IsSelected(1) && D.IsSelected(2));
	TestTrue(TEXT("Jumping back and forward matches individual steps"),
		D.GoToEdit(0) && D.GoToEdit(2) && D.CueCount() == 3 && D.SelectedCue == 2 &&
		!D.GoToEdit(2) && !D.GoToEdit(-1) && !D.GoToEdit(3) && !D.CanRedo());
	D.AddCue();
	TestTrue(TEXT("Add selects and restores the new cue"),
		D.HistorySize() == 3 && D.CueCount() == 4 && D.Undo() && D.SelectedCue == 2 && D.Redo() && D.SelectedCue == 3);
	D.Load(nullptr);
	TestTrue(TEXT("Paste into an empty draft is reversible and leaves the clipboard alone"),
		D.HistorySize() == 0 && D.PasteSelection(false) && D.Undo() && !D.TriggerAsset() &&
		D.ClipboardCount() == 2 && !D.HasEdits() && D.Redo() && D.CueCount() == 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackHistoryGestureTest, "SonyGamepadFeatures.Feedback.HistoryGestures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackHistoryGestureTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadHistoryExample(D);
	D.SelectAll(true);
	D.BeginGesture();
	TestTrue(TEXT("A group spin updates the draft but blocks history during capture"),
		D.SetCueValue(EFeedbackField::Strength, .4f) && D.SetCueValue(EFeedbackField::Strength, .5f) &&
		!D.CanUndo() && !D.CanRedo() && !D.GoToEdit(0) && !D.HistorySize());
	D.EndGesture();
	TestTrue(TEXT("The entire spin is one command for both cues"), D.HistorySize() == 1 &&
		D.HistoryLabel(1).Contains(FText::Format(NSLOCTEXT("SonyPadTester", "CueGroupAction", "{0} · {1} cues"),
			NSLOCTEXT("SonyPadTester", "SetStrength", "Set strength"), 2).ToString()) &&
		D.Undo() && D.Settings().FirstCueScale == 1.f && D.Settings().TriggerCues[0].StrengthScale == 1.f);
	D.BeginGesture();
	D.Settings().PanOffset = .5f;
	D.Changed(TEXT("Pan offset"));
	D.Settings().PanOffset = 0.f;
	D.Changed(TEXT("Pan offset"));
	D.EndGesture();
	D.SetZoom(2.f, .2f);
	D.SnapMilliseconds = 25;
	D.SetCursor(.1f);
	TestTrue(TEXT("No-op gestures, rejected overlaps and view changes preserve redo"),
		!D.SetCueValue(EFeedbackField::Duration, .5f) && D.CopySelection() && !D.PasteSelection(false) &&
		D.CanRedo() && D.Redo() && D.Settings().FirstCueScale == .5f && D.Zoom() == 2.f && D.SnapMilliseconds == 25);
	TestTrue(TEXT("Undo before branching"), D.Undo());
	D.BeginGesture();
	D.Settings().AudioDelaySeconds = .05f;
	D.Changed(TEXT("Audio start"));
	D.Settings().AudioDelaySeconds = .25f;
	D.Changed(TEXT("Audio start"));
	D.EndGesture();
	TestTrue(TEXT("A new slider change replaces redo once and rebuilds timing"),
		D.HistorySize() == 1 && !D.CanRedo() && D.HistoryLabel(1).Contains(TEXT("0.250 s")) &&
		D.Timeline.AudioDelay == 12000 && D.Undo() && D.Timeline.AudioDelay == 0 && D.Redo() && D.Timeline.AudioDelay == 12000);
	D.SelectCue(1);
	TestTrue(TEXT("An invalid intermediate value can be repaired with undo"),
		D.SetCueValue(EFeedbackField::Start, .15f) && !D.bTimelineValid && D.Undo() && D.bTimelineValid &&
		D.TriggerStart() == .4f && D.Redo() && !D.bTimelineValid && !D.ApplyChanges());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackHistoryLoopTest, "SonyGamepadFeatures.Feedback.HistoryLoop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackHistoryLoopTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadHistoryExample(D);
	D.SetCursor(.35f);
	D.BeginGesture();
	D.SetLoopRegion(.1f, .55f);
	D.SetLoopRegion(.1f, .95f);
	D.EndGesture();
	TestTrue(TEXT("Only the final endpoints are recorded and they leave the asset clean"),
		!D.HasEdits() && D.HistorySize() == 1 && D.HistoryLabel(1).Contains(TEXT("0.950")));
	D.SetLoopRegion(0.f, 0.f);
	if (!TestTrue(TEXT("Undo clear and play the restored region"), D.Undo() && D.LoopStart() == .1f &&
		D.LoopEnd() == .95f && D.PlayVisual(1., true))) { return false; }
	D.PauseVisual(1.25);
	TestTrue(TEXT("No-op jump keeps playback paused"), !D.GoToEdit(1) && D.bVisualPaused);
	TestTrue(TEXT("Jump stops a paused loop, invalidates samples and restores the marker"),
		D.GoToEdit(0) && !D.bVisual && !D.bVisualLoop && !D.bVisualPaused && !D.LoopRegion().IsSet() &&
		D.Cursor == .35f && D.bPlotDirty && D.Plot.Trace[0].IsEmpty() && !D.HasEdits());
	TestTrue(TEXT("Redo restores the region without playing"), D.Redo() && !D.bVisual && D.CanPlayLoop());
	D.Settings().GripScale = 0.f;
	D.Changed(TEXT("Grips"));
	TestTrue(TEXT("Automatic endpoint clamp is part of the level change"),
		D.HistorySize() == 2 && D.LoopEnd() == .5f && D.Undo() && D.LoopEnd() == .95f &&
		D.Settings().GripScale == 1.f && !D.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackHistorySourceTest, "SonyGamepadFeatures.Feedback.HistorySources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackHistorySourceTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadHistoryExample(D);
	const auto Original = D.Settings();
	auto& Cue = D.Settings();
	Cue.HapticEffect = nullptr;
	Cue.HapticMix = NewObject<USonyPadHapticMix>();
	auto& Row = Cue.HapticMix->Layers.AddDefaulted_GetRef();
	Row.Grip.Source = ESonyPadHapticSource::Wave;
	Row.Grip.GripSamples = {1.f, -.5f};
	Row.Grip.Strength = 1.f;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Duration = .15f;
	const TWeakObjectPtr<USonyPadTriggerEffectAsset> Trigger{Cue.TriggerEffect.Get()};
	const TWeakObjectPtr<USonyPadHapticMix> Mix{Cue.HapticMix.Get()};
	D.Changed(TEXT("Replace sources"));
	if (!TestTrue(TEXT("Undo the source switch"), D.Undo() && D.Settings() == Original)) { return false; }
	// Only the retained redo state now owns the new sources.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	if (!TestTrue(TEXT("History retains the source objects and restores their references"),
		Trigger.IsValid() && Mix.IsValid() && D.Redo() && D.Settings().TriggerEffect.Get() == Trigger.Get() &&
		D.Settings().HapticMix.Get() == Mix.Get() && !D.Settings().HapticEffect && D.Render() && D.Plot.Peak[0] == 1.f))
	{
		return false;
	}
	TestTrue(TEXT("Save keeps history and updates the saved baseline"), D.ApplyChanges() && !D.HasEdits() &&
		D.Undo() && D.HasEdits() && D.GetAsset()->Settings.HapticMix.Get() == Mix.Get() &&
		D.Redo() && !D.HasEdits() && !D.HasConflict());
	D.GetAsset()->Settings.PanOffset = -.5f;
	TestTrue(TEXT("Undo cannot erase an external edit or bypass the save guard"),
		D.Undo() && D.HasConflict() && !D.ApplyChanges() && D.GetAsset()->Settings.PanOffset == -.5f);
	D.Load(D.GetAsset());
	TestTrue(TEXT("Reload adopts the external version and clears both directions"),
		!D.CanUndo() && !D.CanRedo() && D.HistorySize() == 0 && !D.HasConflict() &&
		D.Settings().PanOffset == -.5f && D.HistoryLabel(0) == NSLOCTEXT("SonyPadTester", "LoadedFeedback", "Loaded feedback").ToString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackHistoryLimitTest, "SonyGamepadFeatures.Feedback.HistoryLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackHistoryLimitTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadHistoryExample(D);
	constexpr int32 Total = FFeedbackDraft::MaxEdits + 3;
	for (int32 I = 1; I <= Total; ++I)
	{
		D.Settings().SpeakerScale = I / 100.f;
		D.Changed(TEXT("Speaker"));
	}
	TestTrue(TEXT("Limit counts edits in addition to the oldest retained state"),
		D.HistorySize() == FFeedbackDraft::MaxEdits && D.HistoryIndex() == D.HistorySize() &&
		D.HistoryLabel(0) == NSLOCTEXT("SonyPadTester", "OldestRetainedState", "Oldest retained state").ToString() &&
		D.GoToEdit(0) && D.Settings().SpeakerScale == .03f && !D.Undo() && D.CanRedo());
	TestTrue(TEXT("Return to the newest state after eviction"),
		D.GoToEdit(D.HistorySize()) && !D.Redo() && D.Settings().SpeakerScale == Total / 100.f);
	D.Load(nullptr);
	TestTrue(TEXT("Reset starts a fresh draft"), D.HistorySize() == 0 && D.HistoryIndex() == 0 &&
		!D.CanUndo() && !D.CanRedo() && D.HistoryLabel(0) == NSLOCTEXT("SonyPadTester", "NewFeedback", "New feedback").ToString());
	return true;
}
}
#endif
