#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadFeedbackDraft.h"

#include "Containers/Set.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SlateLayoutTransform.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadPlots.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include <limits>

namespace SonyPad::Tests
{
namespace
{
// One second wide, a split cue at 0.10–0.30 s and a later right-only cue at 0.60–0.80 s.
struct FFeedbackFixture
{
	FFeedbackDraft Draft;
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2f{472.f, 113.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const FModifierKeysState Control{false, false, true, false, false, false, false, false, false};
	const FModifierKeysState Shift{true, false, false, false, false, false, false, false, false};
	const FModifierKeysState Alt{false, false, false, false, true, false, false, false, false};
	int32 Commits = 0;
	TSharedRef<SSonyPadFeedbackTimeline> Ruler = SNew(SSonyPadFeedbackTimeline).Draft(&Draft)
		.OnRegion_Lambda([this](float A, float B) { Draft.SetLoopRegion(A, B); })
		.OnCueChanged_Lambda([this]() { ++Commits; });

	FFeedbackFixture()
	{
		auto* Asset = NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient);
		auto& Settings = Asset->Settings;
		Settings.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
		Settings.TriggerEffect->Settings.Duration = .2f;
		Settings.TriggerEffect->Settings.bSeparateRight = true;
		Settings.TriggerEffect->Settings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
		Settings.TriggerDelaySeconds = .1f;
		auto& Extra = Settings.TriggerCues.AddDefaulted_GetRef();
		Extra.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
		Extra.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
		Extra.StartSeconds = .6f;
		Extra.DurationSeconds = .2f;
		Settings.HapticEffect = NewObject<USonyPadHapticEffect>();
		Settings.HapticEffect->Settings.Source = ESonyPadHapticSource::Pulse;
		Settings.HapticEffect->Settings.Duration = 1.f;
		Draft.Load(Asset);
	}

	[[nodiscard]] FPointerEvent Pointer(float Fraction, float Y, const FModifierKeysState& Keys = {}, float Wheel = 0.f) const
	{
		const FVector2f Point{62.f + Fraction * 400.f, Y};
		return FPointerEvent{0u, Point, Point, Buttons, Wheel ? EKeys::MouseWheelAxis : EKeys::LeftMouseButton, Wheel, Keys};
	}

	[[nodiscard]] bool Drag(float First, float Last, float Y, const FModifierKeysState& Keys = {})
	{
		return Ruler->OnMouseButtonDown(Geometry, Pointer(First, Y, Keys)).GetMouseCaptor() == Ruler &&
			Ruler->OnMouseMove(Geometry, Pointer(Last, Y, Keys)).IsEventHandled() &&
			Ruler->OnMouseButtonUp(Geometry, Pointer(Last, Y, Keys)).IsEventHandled();
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackViewTest, "SonyGamepadFeatures.Feedback.ZoomAndSnap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackViewTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	const auto Original = D.Settings();
	D.SetCursor(.42f);
	TestTrue(TEXT("Zoom anchors the time under the pointer"),
		F.Ruler->OnMouseWheel(F.Geometry, F.Pointer(.25f, 10.f, F.Control, 1.f)).IsEventHandled() &&
		D.Zoom() == 2.f && D.ViewStart() == .125f && D.VisibleSeconds() == .5f);
	TestTrue(TEXT("Pan without changing time"), F.Ruler->OnMouseWheel(F.Geometry, F.Pointer(.25f, 10.f, F.Shift, -1.f)).IsEventHandled() &&
		FMath::IsNearlyEqual(D.ViewStart(), .225f) && D.Cursor == .42f);
	D.SnapMilliseconds = 50;
	TestTrue(TEXT("Snap zoomed ruler to absolute times"), F.Drag(.19f, .23f, 10.f) && D.Cursor == .35f);
	TestTrue(TEXT("Alt bypasses snap"), F.Drag(.19f, .23f, 10.f, F.Alt) && FMath::IsNearlyEqual(D.Cursor, .34f));
	TestTrue(TEXT("Reverse Shift drag and move one boundary"), F.Drag(.85f, .15f, 10.f, F.Shift) &&
		D.LoopStart() == .3f && D.LoopEnd() == .65f && F.Drag(.15f, .36f, 10.f) && D.LoopStart() == .4f && D.LoopEnd() == .65f);
	D.SetLoopRegion(.341f, .537f);
	TestTrue(TEXT("Numeric endpoint edits ignore snap"), D.LoopStart() == .341f && D.LoopEnd() == .537f);
	D.SetZoom(999.f, D.Cursor);
	D.PanTo(1000.f);
	TestTrue(TEXT("Pan and zoom bounds"), D.MaxZoom() == D.Zoom() && D.VisibleSeconds() >= .02f &&
		D.ViewStart() + D.VisibleSeconds() == 1.f);
	D.SetZoom(1.f, D.Cursor);
	TestTrue(TEXT("Fit leaves the marker, range and asset alone"), D.ViewStart() == 0.f && D.VisibleSeconds() == 1.f &&
		FMath::IsNearlyEqual(D.Cursor, .34f) && D.LoopStart() == .341f && !D.HasEdits() && D.Settings() == Original);
	D.Load(D.GetAsset());
	TestTrue(TEXT("Reload clears the viewport and selection"), !D.LoopRegion().IsSet() && D.Zoom() == 1.f && D.Cursor == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackDragTest, "SonyGamepadFeatures.Feedback.CueDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackDragTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	const auto Original = D.Settings();
	D.SnapMilliseconds = 50;
	TestTrue(TEXT("Select the extra response by clicking the R2 block"),
		F.Drag(.68f, .68f, 55.f) && D.SelectedCue == 1 && !D.HasEdits());
	TestTrue(TEXT("No edit before drop"),
		F.Ruler->OnMouseButtonDown(F.Geometry, F.Pointer(.2f, 30.f)).IsEventHandled() &&
		F.Ruler->OnMouseMove(F.Geometry, F.Pointer(.46f, 30.f)).IsEventHandled() && D.InGesture() && !D.HasEdits());
	F.Ruler->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	TestTrue(TEXT("Lost capture cancels a drag without recording an edit"),
		!D.InGesture() && !D.HistorySize() && D.Settings() == Original && !D.HasEdits() && !D.bScrubbing && !F.Commits);
	if (!TestTrue(TEXT("Move both halves with grab offset and preserve inherited duration"),
		F.Drag(.2f, .46f, 30.f) && D.TriggerStart() == .35f && D.TriggerDuration() == 0.f &&
		D.Timeline.At(0, 16800) && D.Timeline.At(1, 16800) && F.Commits == 1)) { return false; }
	TestTrue(TEXT("Reject a drop overlapping only the opposite half"),
		F.Drag(.45f, .58f, 30.f) && D.TriggerStart() == .35f && F.Commits == 1 && D.bTimelineValid);
	TestTrue(TEXT("Trailing trim may reach the exact next cue boundary"),
		F.Drag(.54f, .588f, 30.f) && D.TriggerDuration() == .25f && F.Commits == 2);
	TestTrue(TEXT("Leading trim holds the opposite endpoint"),
		F.Drag(.36f, .41f, 55.f) && D.TriggerStart() == .4f && D.TriggerDuration() == .2f && F.Commits == 3);
	TestTrue(TEXT("Alt moves freely without changing snap"),
		F.Drag(.5f, .463f, 30.f, F.Alt) && FMath::IsNearlyEqual(D.TriggerStart(), .363f) &&
		D.SnapMilliseconds == 50 && F.Commits == 4);
	TestTrue(TEXT("Draft only until save, source effect unchanged"),
		D.GetAsset()->Settings == Original && D.ApplyChanges() && D.GetAsset()->Settings == D.Settings() &&
		D.TriggerAsset()->Settings.Duration == .2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackVisualLoopTest, "SonyGamepadFeatures.Feedback.VisualLoop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackVisualLoopTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.SetLoopRegion(.1f, .1005f);
	TestFalse(TEXT("Sub-millisecond regions clear"), D.CanPlayLoop());
	D.SetLoopRegion(.1f, .35f);
	D.SetLoopRegion(.2f, std::numeric_limits<float>::quiet_NaN());
	if (!TestTrue(TEXT("Loop preview plots one pass and starts on the selected frame"),
		D.PlayVisual(1., true) && D.bVisualLoop && D.Cursor == .1f && D.PlotStart == .1f && D.Plot.DurationMs == 250.f))
	{
		return false;
	}
	D.TickVisual(1.74);
	TestTrue(TEXT("Skip multiple wraps into the gap"), FMath::IsNearlyEqual(D.Cursor, .34f) &&
		D.Response(false).Mode == ESonyPadTriggerMode::Off);
	D.TickVisual(1.76);
	TestTrue(TEXT("Triggers return at the in point"), FMath::IsNearlyEqual(D.Cursor, .11f) &&
		D.Response(true).Mode == ESonyPadTriggerMode::Weapon);
	D.PauseVisual(1.76);
	D.TickVisual(9.);
	TestTrue(TEXT("Pause holds the loop"), D.bVisualPaused && D.bVisualLoop && FMath::IsNearlyEqual(D.Cursor, .11f));
	D.SetCursor(0.f);
	TestEqual(TEXT("Clamp at in"), D.Cursor, .1f);
	D.SetCursor(1.f);
	TestEqual(TEXT("Clamp before out"), FFeedbackTimeline::Frames(D.Cursor), int64{16799});
	D.PauseVisual(9.);
	D.TickVisual(9.05);
	TestTrue(TEXT("Resume from selection"), D.Cursor > .149f && D.Cursor < .151f);
	D.SetLoopRegion(0.f, 0.f);
	TestTrue(TEXT("Clearing the region ends preview without editing the asset"),
		!D.bVisual && !D.bVisualLoop && !D.LoopRegion().IsSet() && !D.HasEdits());
	D.SetLoopRegion(.1f, .35f);
	D.SetCursor(.4f);
	TestTrue(TEXT("Normal play outside a selected range remains a one-shot"), D.PlayVisual(10.) && !D.bVisualLoop && D.Cursor == .4f);
	D.TickVisual(11.);
	TestFalse(TEXT("Normal playback ends"), D.bVisual);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackSelectionTest, "SonyGamepadFeatures.Feedback.CueSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackSelectionTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	// Insert out of time order to distinguish chronological selection from asset order.
	auto Middle = D.Settings().TriggerCues[0];
	Middle.StartSeconds = .4f;
	Middle.DurationSeconds = .1f;
	D.Settings().TriggerCues.Add(Middle);
	D.Changed();
	D.SetCursor(.37f);
	D.SetLoopRegion(.1f, .5f);
	const auto Original = D.Settings();
	TestTrue(TEXT("Ctrl toggles a cue without seeking or changing the loop"),
		F.Drag(.68f, .68f, 55.f, F.Control) && D.SelectionCount() == 2 && D.IsSelected(0) && D.IsSelected(1) &&
		D.SelectedCue == 1 && D.Cursor == .37f && D.LoopEnd() == .5f);
	TestTrue(TEXT("Both halves toggle the same split response"),
		F.Drag(.18f, .18f, 55.f, F.Control) && D.SelectionCount() == 1 && !D.IsSelected(0) &&
		F.Drag(.18f, .18f, 30.f, F.Control) && D.SelectionCount() == 2 && D.IsSelected(0));
	TestTrue(TEXT("Shift-click includes intermediate starts across both lanes"),
		F.Drag(.68f, .68f, 55.f, F.Shift) && D.SelectionCount() == 3 && D.IsSelected(2) &&
		D.SelectedCue == 1 && D.LoopStart() == .1f && D.LoopEnd() == .5f);
	TestTrue(TEXT("Shift-drag from a cue still changes the loop"),
		F.Drag(.65f, .35f, 55.f, F.Shift) && D.LoopStart() == .35f && D.LoopEnd() == .65f && D.SelectionCount() == 3);
	TestTrue(TEXT("Plain click collapses the group to the clicked member"),
		F.Drag(.45f, .45f, 55.f) && D.SelectionCount() == 1 && D.IsSelected(2));
	const FModifierKeysState AddRange{true, false, true, false, false, false, false, false, false};
	TestTrue(TEXT("Ctrl+Shift adds a time range to a disjoint selection"),
		F.Drag(.68f, .68f, 55.f) && F.Drag(.18f, .18f, 30.f, F.Control) &&
		F.Drag(.45f, .45f, 55.f, AddRange) && D.SelectionCount() == 3);
	D.SelectAll(false);
	TestTrue(TEXT("No selection disables editing without changing the draft"),
		!D.SelectionCount() && !D.CopySelection() && !D.NudgeSelection(1) && !D.PasteSelection(true) &&
		!D.SetCueValue(EFeedbackField::Strength, .25f) && D.Settings() == Original && !F.Commits);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackGroupDragTest, "SonyGamepadFeatures.Feedback.GroupDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackGroupDragTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	auto Blocker = D.Settings().TriggerCues[0];
	Blocker.StartSeconds = .4f;
	Blocker.DurationSeconds = .1f;
	D.Settings().TriggerCues.Add(Blocker);
	D.Changed();
	D.SnapMilliseconds = 50;
	const auto Original = D.Settings();
	if (!TestTrue(TEXT("Group two nonadjacent cues"),
		F.Drag(.67f, .67f, 55.f, F.Control) && D.SelectionCount() == 2)) { return false; }
	TestTrue(TEXT("A collision on the ungrabbed split partner rejects the entire drag"),
		F.Drag(.67f, .805f, 55.f) && !F.Commits && D.Settings() == Original && D.SelectionCount() == 2);
	TestTrue(TEXT("Grab offset and snapping give every cue the same delta"),
		F.Drag(.67f, .78f, 55.f) && F.Commits == 1 && D.Settings().TriggerDelaySeconds == .2f &&
		D.Settings().TriggerDurationSeconds == 0.f && D.Settings().TriggerCues[0].StartSeconds == .7f);
	TestTrue(TEXT("Trailing trim applies to both cues"),
		F.Drag(.39f, .34f, 30.f) && F.Commits == 2 && D.Settings().TriggerDurationSeconds == .15f &&
		D.Settings().TriggerCues[0].DurationSeconds == .15f);
	TestTrue(TEXT("Leading trim holds each original end"),
		F.Drag(.71f, .76f, 55.f) && F.Commits == 3 && D.Settings().TriggerDelaySeconds == .25f &&
		D.Settings().TriggerCues[0].StartSeconds == .75f && D.CueValue(EFeedbackField::Duration).Get(-1.f) == .1f);
	TestTrue(TEXT("Earlier motion stops when the first start reaches zero"),
		F.Drag(.8f, .16f, 55.f) && F.Commits == 4 && D.Settings().TriggerDelaySeconds == 0.f &&
		D.Settings().TriggerCues[0].StartSeconds == .5f && D.Settings().TriggerCues[1] == Blocker &&
		D.SelectionCount() == 2 && D.GetAsset()->Settings.TriggerDelaySeconds == .1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueMixingTest, "SonyGamepadFeatures.Feedback.CueMixing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackCueMixingTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	constexpr auto Mute = &FSonyPadCueMix::bMute;
	constexpr auto Solo = &FSonyPadCueMix::bSolo;
	TestTrue(TEXT("Solo the delayed cue without changing levels or audio"),
		D.ToggleCueMix(1, Solo) && !D.Settings().FirstCueMix.bSolo && D.CueMix(1).bSolo &&
		D.Timeline.Side[0].IsEmpty() && D.Timeline.Side[1].Num() == 1 && D.Timeline.GripEnd == 48000 &&
		D.Timeline.MutedSide[0].Num() == 1 && D.Timeline.MutedSide[1].Num() == 1);
	D.SelectAll(true);
	TestTrue(TEXT("A mixed selection solos together, then mutes together as a separate command"),
		D.ToggleCueMix(0, Solo) && D.Settings().FirstCueMix.bSolo && D.Timeline.Side[1].Num() == 2 &&
		D.ToggleCueMix(1, Mute) && D.Timeline.Side[0].IsEmpty() && D.Timeline.Side[1].IsEmpty() &&
		D.HistorySize() == 3);
	TestTrue(TEXT("Undo and redo keep the group and both authored flags"),
		D.Undo() && D.SelectionCount() == 2 && !D.CueMix(0).bMute && D.CueMix(1).bSolo &&
		D.Redo() && D.CueMix(1).bMute && D.CueMix(0).bSolo);
	D.SetCueLocked(1, true);
	TestTrue(TEXT("Locks block the entire command"),
		!D.ToggleCueMix(0, Mute) && !D.ToggleCueMix(1, Solo) && D.CueMix(0).bMute && D.HistorySize() == 4);
	D.SetCueLocked(1, false);
	D.SelectCue(0);
	TestTrue(TEXT("Mix flags move between first and additional slots and preserve muted hit tests"),
		D.ToggleCueMix(0, Mute) && D.Reorder(0, 1, true) && D.CueMix(0).bMute && !D.CueMix(1).bMute &&
		D.Timeline.EditableAt(1, 32000) && D.Timeline.EditableAt(1, 32000)->Cue == 0 && !D.Timeline.At(1, 32000));
	if (!TestTrue(TEXT("Save cue mix"), D.ApplyChanges())) { return false; }
	const auto Expected = D.Settings();
	TArray<uint8> Bytes;
	FObjectWriter Writer{D.GetAsset(), Bytes};
	auto* Reloaded = NewObject<USonyPadFeedback>();
	FObjectReader Reader{Reloaded, Bytes};
	D.Load(Reloaded);
	TestTrue(TEXT("First and additional cue switches round trip and reload cleanly"),
		!Writer.IsError() && !Reader.IsError() && D.Settings() == Expected && !D.HasEdits() && D.CueMix(0).bMute);
	TestTrue(TEXT("Duplicate and cross-asset paste carry both switches and the original strength"),
		D.CopySelection() && D.PasteSelection(true) && D.CueMix(2) == Expected.FirstCueMix &&
		D.Settings().TriggerCues[1].StrengthScale == Expected.FirstCueScale);
	D.Load(nullptr);
	TestTrue(TEXT("Paste into first slot"), D.PasteSelection(false) && D.CueMix(0) == Expected.FirstCueMix);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackMutedEditingTest, "SonyGamepadFeatures.Feedback.MutedEditing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackMutedEditingTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	constexpr auto Mute = &FSonyPadCueMix::bMute;
	D.Settings().GripScale = 0.f;
	D.Changed();
	D.SetLoopRegion(.1f, .8f);
	const auto Range = D.LoopRegion();
	TestTrue(TEXT("Muting the last response keeps the editable extent and an explicit loop tail"),
		D.ToggleCueMix(1, Mute) && D.Timeline.End == 14400 && D.TimelineSeconds() == .8f &&
		D.CanPlayLoop() && D.LoopRegion() == Range && D.PlayVisual(1., true));
	D.TickVisual(1.5);
	TestTrue(TEXT("Preview continues across the silent tail"), D.bVisualLoop && FMath::IsNearlyEqual(D.Cursor, .6f));
	D.TickVisual(1.85);
	TestTrue(TEXT("Loop still wraps at the chosen end"), D.bVisualLoop && FMath::IsNearlyEqual(D.Cursor, .25f));
	D.StopVisual();
	D.SetLoopRegion(.5f, .8f);
	TestTrue(TEXT("A muted-only range has no output"), !D.CanPlayLoop() && !D.PlayVisual(2., true));
	D.SelectCue(1);
	D.AddCue();
	TestTrue(TEXT("Append follows the last authored cue even when muted"),
		D.TriggerStart() == .8f && D.CueMix(2).bMute && D.Undo());
	TestTrue(TEXT("A fully muted sequence stays selectable but cannot launch"),
		D.ToggleCueMix(0, Mute) && !D.Timeline.End && !D.PlayVisual(3.) &&
		F.Drag(.35f, .35f, 30.f) && D.SelectedCue == 0);
	D.SelectCue(1);
	TestTrue(TEXT("A muted cue can move under another cue and remain individually accessible"),
		D.SetCueValue(EFeedbackField::Start, .15f) && D.ToggleCueMix(0, Mute) && D.bTimelineValid);
	const auto Before = D.Settings();
	const int32 History = D.HistorySize();
	TestTrue(TEXT("An overlap on unmute is rejected without replacing the current sequence"),
		!D.ToggleCueMix(1, Mute) && D.Settings() == Before && D.HistorySize() == History &&
		D.Timeline.EditableAt(1, 10000) && D.Timeline.EditableAt(1, 10000)->Cue == 0);
	TestTrue(TEXT("Moving apart permits unmute"), D.SetCueValue(EFeedbackField::Start, .5f) && D.ToggleCueMix(1, Mute));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackSingleCuePreviewTest, "SonyGamepadFeatures.Feedback.SingleCuePreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackSingleCuePreviewTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.Settings().TriggerScale = .5f;
	D.Settings().FirstCueScale = .5f;
	D.Settings().FirstCueMix.bMute = true;
	D.Settings().TriggerCues[0].Mix.bSolo = true;
	D.Changed();
	D.SetCueLocked(0, true);
	D.SelectCue(1);
	D.SetLoopRegion(.35f, .9f);
	D.SetCursor(.67f);
	const auto Range = D.LoopRegion();
	const auto Before = D.Settings();
	const int32 History = D.HistoryIndex();
	TestTrue(TEXT("Audition a locked and muted split cue, bypassing solo but applying global and per-cue scale"),
		D.PlayCue(0, 1., false) && D.PreviewCue() == 0 && D.CueDuration() == .2f && D.bVisual && !D.bVisualLoop &&
		D.Response(true).Mode == ESonyPadTriggerMode::Weapon && D.Response(true).Strength == 2 &&
		D.Response(false).Mode == ESonyPadTriggerMode::Feedback && !D.PlayVisual(1.1) && !D.PlayCue(1, 1.1, false));
	D.TickVisual(1.08);
	D.PauseVisual(1.08);
	D.TickVisual(2.);
	TestTrue(TEXT("Paused audition freezes only its own clock"), D.bVisualPaused && FMath::IsNearlyEqual(D.CueElapsed(), .08f));
	D.PauseVisual(2.);
	D.TickVisual(2.13);
	TestTrue(TEXT("End restores the full response at the original cursor without touching history"),
		!D.PreviewingCue() && !D.bVisual && D.Settings() == Before && D.HistoryIndex() == History &&
		D.Cursor == .67f && D.LoopRegion() == Range && D.SelectedCue == 1 && D.Response(false).Mode == ESonyPadTriggerMode::Off);
	TestTrue(TEXT("The controller clock remains independent of timeline selection"),
		D.PlayCue(1, 3., true) && !D.bVisual && D.CueDuration() == .2f);
	D.SyncControllerCue(true, .05f);
	TestTrue(TEXT("Only the requested side is active"), D.CueElapsed() == .05f && D.Cursor == .67f &&
		D.Response(false).Mode == ESonyPadTriggerMode::Off && D.Response(true).Mode != ESonyPadTriggerMode::Off);
	D.SyncControllerCue(false, 0.f);
	TestTrue(TEXT("Hardware completion clears audition state"), !D.PreviewingCue() && D.Cursor == .67f);
	D.Settings().HapticEffect = nullptr;
	D.Settings().TriggerCues[0].TriggerEffect = nullptr;
	D.Changed();
	TestTrue(TEXT("Preview still works while authoring the other sources"),
		!D.HasSources() && !D.bTimelineValid && !D.PlayCue(1, 4., false) && D.PlayCue(0, 4., false));
	D.StopVisual();
	D.Settings().TriggerScale = 0.f;
	TestTrue(TEXT("Zero gain and out-of-range slots cause no preview"),
		!D.PlayCue(0, 5., false) && !D.PlayCue(2, 5., false) && !D.PreviewingCue());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLiveLevelsTest, "SonyGamepadFeatures.Feedback.LiveLevels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLiveLevelsTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.SetCursor(.12f);
	D.SelectAll(true);
	if (!TestTrue(TEXT("Start a visual pass inside the split cue"), D.PlayVisual(1.))) { return false; }
	D.TickVisual(1.03);
	const float Cursor = D.Cursor;
	const float PlotStart = D.PlotStart;
	D.BeginGesture();
	TestTrue(TEXT("Drag applies one absolute strength to the group while playback continues"),
		D.SetCueStrength(1, .3f) && D.SetCueValue(EFeedbackField::Strength, .5f) &&
		D.CueStrength(0) == .5f && D.CueStrength(1) == .5f && D.Response(true).Strength == 4 &&
		D.bVisual && !D.bPlotDirty && D.PlotStart == PlotStart && D.Cursor == Cursor && !D.HistorySize());
	D.EndGesture();
	TestEqual(TEXT("One history entry per drag"), D.HistorySize(), 1);
	D.SelectCue(1);
	D.BeginGesture();
	TestTrue(TEXT("An unselected row adjusts only its own cue, without changing the active selection"),
		D.SetCueStrength(0, .75f) && D.SetCueStrength(0, 1.f) && D.CueStrength(1) == .5f &&
		D.SelectedCue == 1 && D.Response(true).Strength == 7);
	D.EndGesture();
	TestTrue(TEXT("History shows the final strength for the edited row"),
		D.HistorySize() == 2 && D.HistoryLabel(2).Contains(FText::Format(NSLOCTEXT("SonyPadTester",
			"SetStrengthCue0", "Set strength · Cue {0}"), 1).ToString()) && D.HistoryLabel(2).Contains(TEXT("1.00")));
	TestTrue(TEXT("Solo a later cue, then add the current split cue back"),
		D.ToggleCueMix(1, &FSonyPadCueMix::bSolo) && D.Response(true).Mode == ESonyPadTriggerMode::Off &&
		D.ToggleCueMix(0, &FSonyPadCueMix::bSolo) && D.Response(true).Mode == ESonyPadTriggerMode::Weapon);
	D.PauseVisual(1.03);
	TestTrue(TEXT("Paused changes preserve the frozen position"),
		D.ToggleCueMix(0, &FSonyPadCueMix::bMute) && D.bVisualPaused && D.bVisual &&
		D.Response(false).Mode == ESonyPadTriggerMode::Off && D.SetTriggerScale(.5f) &&
		D.ToggleCueMix(0, &FSonyPadCueMix::bMute) && D.Response(true).Strength == 4 && D.Cursor == Cursor);
	D.TickVisual(2.);
	D.PauseVisual(2.);
	D.TickVisual(2.5);
	TestTrue(TEXT("Resume reaches the later cue at its original time"), D.bVisual && FMath::IsNearlyEqual(D.Cursor, .65f) &&
		D.Response(false).Mode == ESonyPadTriggerMode::Off && D.Response(true).Mode != ESonyPadTriggerMode::Off);
	const auto Before = D.Settings();
	TestTrue(TEXT("History retains the saved values and restores on demand"),
		D.ApplyChanges() && D.Undo() && !D.bVisual && D.HasEdits() && D.GetAsset()->Settings == Before &&
		D.Redo() && D.Settings() == Before && !D.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLiveSilenceTest, "SonyGamepadFeatures.Feedback.LiveSilence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLiveSilenceTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.Settings().GripScale = 0.f;
	D.Changed();
	D.SelectAll(true);
	D.SetCursor(.15f);
	TestTrue(TEXT("Mute all trigger-only output mid-pass"), D.PlayVisual(1.) && D.ToggleCueMix(0, &FSonyPadCueMix::bMute) &&
		!D.Timeline.End && D.bVisual);
	D.TickVisual(1.5);
	TestTrue(TEXT("Unmute at the elapsed time, including a cue that started while muted"),
		D.bVisual && FMath::IsNearlyEqual(D.Cursor, .65f) && D.ToggleCueMix(1, &FSonyPadCueMix::bMute) &&
		D.Response(true).Mode != ESonyPadTriggerMode::Off && D.SetTriggerScale(0.f) && D.bVisual);
	D.TickVisual(1.66);
	TestTrue(TEXT("The silent pass ends on time"), !D.bVisual && D.Cursor == 0.f && D.SetTriggerScale(1.f));
	D.SetLoopRegion(.12f, .26f);
	const auto Range = D.LoopRegion();
	TestTrue(TEXT("Zero strength keeps a split response visible in both lanes"), D.PlayVisual(2., true) &&
		D.SetCueStrength(0, 0.f) && D.bVisualLoop && !D.Timeline.End && D.Timeline.MutedSide[0].Num() == 1 &&
		D.Timeline.EditableAt(1, 7200) && !D.CanPlayLoop());
	TestTrue(TEXT("Plotting a silenced loop stays valid"), D.Render(Range) && !D.bPlotDirty && D.Message.IsEmpty());
	D.TickVisual(2.32);
	TestTrue(TEXT("Wrap through silence and restore resistance in place"), D.bVisualLoop && D.LoopRegion() == Range &&
		FMath::IsNearlyEqual(D.Cursor, .16f) && D.SetCueStrength(1, .75f) &&
		D.Response(true).Strength == 5 && D.CanPlayLoop());
	D.StopVisual();
	D.SelectCue(0);
	const float EditTime = D.Cursor;
	TestTrue(TEXT("Individual preview starts"), D.PlayCue(0, 3., false));
	D.TickVisual(3.05);
	TestTrue(TEXT("The audition still ignores mute but follows live gain through zero"),
		D.ToggleCueMix(0, &FSonyPadCueMix::bMute) && D.Response(true).Strength == 5 &&
		D.SetCueStrength(0, 0.f) && D.Response(true).Mode == ESonyPadTriggerMode::Off && D.PreviewCue() == 0 &&
		D.CueDuration() == .2f && D.SetCueStrength(0, .5f) && D.Response(true).Strength == 4 &&
		FMath::IsNearlyEqual(D.CueElapsed(), .05f));
	D.TickVisual(3.21);
	TestTrue(TEXT("One-shot ends at its original deadline"), !D.PreviewingCue() && D.Cursor == EditTime);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLiveRollbackTest, "SonyGamepadFeatures.Feedback.LiveRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLiveRollbackTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.SelectAll(true);
	const auto Original = D.Settings();
	int32 Requests = 0;
	D.OnUpdateTriggers = [&](const FFeedbackTimeline&) { ++Requests; return false; };
	TestTrue(TEXT("A refused live update leaves the draft, history and active lanes unchanged"),
		!D.ToggleCueMix(1, &FSonyPadCueMix::bMute) && !D.SetCueStrength(0, .5f) && !D.SetTriggerScale(.5f) &&
		Requests == 3 && D.Settings() == Original && !D.HistorySize() && D.Timeline.Side[1].Num() == 2);
	D.SetCueLocked(1, true);
	TestTrue(TEXT("A locked group never reaches the device"),
		!D.SetCueStrength(0, .4f) && !D.ToggleCueMix(1, &FSonyPadCueMix::bSolo) && Requests == 3);
	D.SetCueLocked(1, false);
	D.OnUpdateTriggers = {};
	D.SelectCue(1);
	TestTrue(TEXT("Prepare an overlapping alternative at zero strength"),
		D.SetCueStrength(1, 0.f) && D.SetCueValue(EFeedbackField::Start, .15f) && D.PlayVisual(1.));
	const int32 History = D.HistoryIndex();
	TestTrue(TEXT("Raising strength into a conflict leaves the original playback running"),
		!D.SetCueStrength(1, .5f) && D.CueStrength(1) == 0.f && D.HistoryIndex() == History &&
		D.bTimelineValid && D.bVisual && D.Response(true).Mode == ESonyPadTriggerMode::Weapon);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackLockedDragTest, "SonyGamepadFeatures.Feedback.LockedCueDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackLockedDragTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.SetCueLocked(0, true);
	D.SelectAll(true);
	D.SetCursor(.42f);
	const auto Before = D.Settings();
	TestTrue(TEXT("A locked member prevents moving or trimming either cue without seeking or losing the selection"),
		F.Drag(.68f, .76f, 55.f) && F.Drag(.11f, .16f, 30.f) && F.Drag(.29f, .36f, 55.f) &&
		D.Cursor == .42f && D.SelectionCount() == 2 && D.Settings() == Before && !F.Commits && D.HistorySize() == 1);
	TestTrue(TEXT("Clicking a locked block can still select and seek"),
		F.Drag(.2f, .2f, 55.f) && D.SelectionCount() == 1 && D.SelectedCue == 0 && FMath::IsNearlyEqual(D.Cursor, .2f));
	D.ToggleSelectionLock();
	TestTrue(TEXT("Unlock restores dragging on both halves of the split cue"),
		F.Drag(.2f, .28f, 55.f) && F.Commits == 1 && FMath::IsNearlyEqual(D.TriggerStart(), .18f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackHistoryDragTest, "SonyGamepadFeatures.Feedback.HistoryDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackHistoryDragTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	const auto Before = D.Settings();
	D.SnapMilliseconds = 50;
	D.SetCursor(.35f);
	if (!TestTrue(TEXT("Selecting and dragging a group records only the drop"),
		F.Drag(.68f, .68f, 55.f, F.Control) && !D.HistorySize() &&
		F.Drag(.68f, .78f, 55.f) && D.HistorySize() == 1 && D.TriggerStart() == .7f)) { return false; }
	const auto Moved = D.Settings();
	TestTrue(TEXT("Undo stays blocked while the edge is captured"),
		F.Ruler->OnMouseButtonDown(F.Geometry, F.Pointer(.39f, 30.f)).IsEventHandled() &&
		!D.CanUndo() && !D.Undo() && F.Ruler->OnMouseMove(F.Geometry, F.Pointer(.37f, 30.f)).IsEventHandled() &&
		F.Ruler->OnMouseButtonUp(F.Geometry, F.Pointer(.34f, 30.f)).IsEventHandled());
	TestTrue(TEXT("The trim is one state with both duration overrides"),
		D.HistoryIndex() == 2 && D.CueValue(EFeedbackField::Duration).Get(-1.f) == .15f && D.Undo() && D.Settings() == Moved &&
		D.SelectedCue == 1 && D.SelectionCount() == 2 && D.Cursor == .7f);
	TestTrue(TEXT("Undo move and redo both keep the original selection and zero duration link"),
		D.Undo() && D.Settings() == Before && D.SelectionCount() == 2 && D.Cursor == .35f &&
		D.Redo() && D.Settings() == Moved && D.Settings().TriggerDurationSeconds == 0.f);
	TestTrue(TEXT("A loop drag becomes one separate step and replaces the pending trim"),
		F.Drag(.25f, .65f, 10.f, F.Shift) && D.HistorySize() == 2 && !D.CanRedo() &&
		D.LoopRegion().IsSet() && D.Undo() && !D.LoopRegion().IsSet() && D.Settings() == Moved);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackGroupFieldsTest, "SonyGamepadFeatures.Feedback.GroupFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackGroupFieldsTest::RunTest(const FString&)
{
	using enum EFeedbackField;
	FFeedbackFixture F;
	auto& D = F.Draft;
	D.Settings().TriggerCues[0].StrengthScale = .4f;
	D.Changed();
	D.SelectAll(true);
	TestTrue(TEXT("Only differing properties are mixed"), !D.CueValue(Duration).IsSet() &&
		!D.CueValue(Strength).IsSet() && D.CueValue(Start).Get(-1.f) == .1f);
	D.SnapMilliseconds = 250;
	TestTrue(TEXT("Numeric start shifts the group without snapping"),
		D.SetCueValue(Start, .2f) && D.TriggerStart() == .2f && D.Settings().TriggerCues[0].StartSeconds == .7f);
	TestTrue(TEXT("A common strength can match the active cue's old value"),
		D.SetCueValue(Strength, 1.f) && D.CueValue(Strength).Get(-1.f) == 1.f);
	const auto Before = D.Settings();
	if (!TestTrue(TEXT("Preview the selection"), D.PlayVisual(1.))) { return false; }
	TestTrue(TEXT("An internal collision or bad value leaves the draft and playback alone"),
		!D.SetCueValue(Duration, .6f) && !D.SetCueValue(Strength, -1.f) &&
		!D.SetCueValue(Start, std::numeric_limits<float>::quiet_NaN()) && D.bVisual && D.Settings() == Before);
	TestTrue(TEXT("One valid edit stops the preview and applies to every selected cue"),
		D.SetCueValue(Duration, .3f) && !D.bVisual && D.CueValue(Duration).Get(-1.f) == .3f &&
		D.SetCueValue(Duration, 0.f) && D.CueValue(Duration).Get(-1.f) == 0.f);
	TestTrue(TEXT("Late boundary clamps the group without compressing it"),
		D.SetCueValue(Start, 60.f) && D.TriggerStart() == 59.5f && D.Settings().TriggerCues[0].StartSeconds == 60.f &&
		!D.NudgeSelection(1) && D.NudgeSelection(-1) && D.TriggerStart() == 59.25f);
	D.SnapMilliseconds = 0;
	TestTrue(TEXT("Default nudge is one millisecond"),
		D.NudgeSelection(-1) && D.TriggerStart() == 59.249f && D.Settings().TriggerCues[0].StartSeconds == 59.749f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackClipboardTest, "SonyGamepadFeatures.Feedback.CueClipboard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackClipboardTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	const auto Source = D.Settings();
	D.SelectAll(true);
	if (!TestTrue(TEXT("Copy snapshots two cue records, not three trigger blocks"),
		D.CopySelection() && D.ClipboardCount() == 2 && D.SetCueValue(EFeedbackField::Strength, .4f))) { return false; }
	D.SetCursor(.1f);
	const auto Before = D.Settings();
	TestTrue(TEXT("Paste refuses the entire group on overlap"),
		!D.PasteSelection(false) && D.Settings() == Before && D.SelectionCount() == 2 && D.Cursor == .1f);
	auto* Destination = NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient);
	Destination->Settings.HapticEffect = Source.HapticEffect;
	Destination->Settings.TriggerEffect = Source.TriggerCues[0].TriggerEffect;
	Destination->Settings.TriggerDurationSeconds = .15f;
	Destination->Settings.PanOffset = .25f;
	D.Load(Destination);
	D.SetCursor(.31f);
	D.SnapMilliseconds = 100;
	if (!TestTrue(TEXT("Paste at the exact marker in another asset"),
		D.PasteSelection(false) && D.SelectedCue == 1 && D.SelectionCount() == 2 && D.IsSelected(2) &&
		D.CueCount() == 3 && D.Cursor == .31f && Destination->Settings.TriggerCues.IsEmpty())) { return false; }
	const auto& Copies = D.Settings().TriggerCues;
	TestTrue(TEXT("Source references, offsets, overrides, gains and the destination mix survive"),
		Copies[0].StartSeconds == .31f && Copies[0].DurationSeconds == 0.f && Copies[0].StrengthScale == 1.f &&
		Copies[0].TriggerEffect == Source.TriggerEffect && Copies[1].StartSeconds == .81f &&
		Copies[1].DurationSeconds == .2f && Copies[1].TriggerEffect == Source.TriggerCues[0].TriggerEffect &&
		D.Settings().PanOffset == .25f && D.Settings().HapticEffect == Source.HapticEffect);
	D.RemoveCue();
	TestTrue(TEXT("Group removal returns to the untouched first cue"), D.CueCount() == 1 &&
		!D.HasEdits() && D.SelectedCue == 0 && D.SelectionCount() == 1 && D.ClipboardCount() == 2);
	D.Load(nullptr);
	TestTrue(TEXT("An empty draft adopts the first copied trigger"),
		D.PasteSelection(false) && D.CueCount() == 2 && D.TriggerAsset() == Source.TriggerEffect && D.TriggerStart() == 0.f &&
		D.Settings().TriggerCues[0].StartSeconds == .5f && !D.Settings().HapticEffect);
	if (D.CueCount() != 2) { return false; }
	D.Settings().TriggerDelaySeconds = .65f;
	D.Settings().TriggerCues[0].StartSeconds = .1f;
	D.Changed();
	TestTrue(TEXT("Out-of-order duplication preserves numbering and focuses the earliest copy"),
		D.PasteSelection(true) && D.CueCount() == 4 && D.Settings().TriggerCues[1].StartSeconds == 1.4f &&
		D.SelectedCue == 3 && D.TriggerStart() == .85f && D.Cursor == .85f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackDuplicateTest, "SonyGamepadFeatures.Feedback.CueDuplicate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackDuplicateTest::RunTest(const FString&)
{
	FFeedbackFixture F;
	auto& D = F.Draft;
	const auto Original = D.Settings();
	D.SelectCue(1);
	TestTrue(TEXT("Copy only the later pulse"), D.CopySelection());
	D.SelectAll(true);
	D.RemoveCue();
	TestTrue(TEXT("A selection containing cue 1 cannot be partially deleted"), D.Settings() == Original);
	if (!TestTrue(TEXT("Duplicate at the latest end without changing the clipboard"),
		D.PasteSelection(true) && D.CueCount() == 4 && D.SelectionCount() == 2 && D.IsSelected(2) && D.IsSelected(3) &&
		D.TriggerStart() == .8f && D.Settings().TriggerCues[2].StartSeconds == 1.3f && D.ClipboardCount() == 1))
	{
		return false;
	}
	TestTrue(TEXT("Implicit duration remains linked to the source"),
		D.TriggerDuration() == 0.f && D.Timeline.At(0, 38400) && D.Timeline.At(1, 38400) && D.ApplyChanges());
	D.Load(D.GetAsset());
	TestTrue(TEXT("Reload keeps the saved cues and resets the selection"),
		D.CueCount() == 4 && D.SelectionCount() == 1 && D.IsSelected(0) && D.ClipboardCount() == 1);
	D.SetCursor(.35f);
	TestTrue(TEXT("The earlier copy still pastes the right-only cue"),
		D.PasteSelection(false) && D.CueCount() == 5 && D.TriggerAsset() == Original.TriggerCues[0].TriggerEffect);
	D.SelectAll(true);
	TestTrue(TEXT("Copy the expanded sequence"), D.CopySelection());
	D.Settings().bLoopEffect = true;
	D.Changed();
	D.SetCursor(59.75f);
	const auto Before = D.Settings();
	TestTrue(TEXT("A late member beyond 60 s prevents all pasted starts"),
		!D.PasteSelection(false) && D.Settings() == Before && D.Cursor == 59.75f);
	D.SelectCue(1);
	TestTrue(TEXT("A duplicate may not start past 60 seconds"),
		D.SetCueValue(EFeedbackField::Start, 60.f) && !D.PasteSelection(true) && D.CueCount() == 5);
	return true;
}
}
#endif
