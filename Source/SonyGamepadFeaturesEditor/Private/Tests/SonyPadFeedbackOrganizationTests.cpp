#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadFeedbackDraft.h"

#include "Containers/Set.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/DragAndDrop.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Math/Vector2D.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rendering/SlateLayoutTransform.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "SonyPadPlots.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

namespace SonyPad::Tests
{
namespace
{
constexpr auto CueOrganizationFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

// A split trigger at zero and three separate responses at 200, 400 and 600 ms.
void LoadCueRows(FFeedbackDraft& Draft)
{
	auto* Asset = NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient);
	auto& Settings = Asset->Settings;
	Settings.HapticEffect = NewObject<USonyPadHapticEffect>();
	Settings.HapticEffect->Settings.Source = ESonyPadHapticSource::Pulse;
	Settings.HapticEffect->Settings.Duration = 1.f;
	Settings.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Settings.TriggerEffect->Settings.bSeparateRight = true;
	Settings.TriggerEffect->Settings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	Settings.TriggerEffect->Settings.Duration = .1f;
	Settings.FirstCueScale = .8f;
	for (int32 I = 1; I <= 3; ++I)
	{
		auto& Cue = Settings.TriggerCues.AddDefaulted_GetRef();
		Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
		Cue.TriggerEffect->Settings.Target = I % 2 ? ESonyPadTriggerTarget::Right : ESonyPadTriggerTarget::Left;
		Cue.StartSeconds = .2f * I;
		Cue.DurationSeconds = .1f;
		Cue.StrengthScale = .5f;
	}
	Draft.Load(Asset);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueStyleTest, "SonyGamepadFeatures.Feedback.CueStyle", CueOrganizationFlags)
bool FFeedbackCueStyleTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	TestTrue(TEXT("An unassigned first slot still has a label"), D.CueName(0).Contains(TEXT("1")));
	LoadCueRows(D);
	auto* Asset = D.GetAsset();
	TestTrue(TEXT("Existing assets use trigger names and lane colors and start unlocked"),
		D.CueName(0) == D.TriggerAsset()->GetName() && D.Style(1).Color == ESonyPadLayerColor::Automatic &&
		!D.Style(0).bLocked && !D.HasEdits());
	TestTrue(TEXT("Reject invalid names and trim surrounding spaces"),
		!D.RenameCue(-1, TEXT("Missing")) && !D.RenameCue(1, TEXT("   ")) && !D.RenameCue(0, TEXT("A\nB")) &&
		D.RenameCue(0, TEXT("  Impact  ")) && !D.RenameCue(0, TEXT("Impact")) && D.HistorySize() == 1);
	TestTrue(TEXT("Case-only rename is undoable"),
		D.RenameCue(0, TEXT("impact")) && D.Undo() && D.CueName(0).Equals(TEXT("Impact"), ESearchCase::CaseSensitive) &&
		D.Redo() && D.CueName(0).Equals(TEXT("impact"), ESearchCase::CaseSensitive));
	D.SelectCue(2, true);
	D.SetCueColor(0, ESonyPadLayerColor::Purple);
	D.SetCueColor(2, ESonyPadLayerColor::Purple);
	TestTrue(TEXT("Swatch edits the selected set once, leaving other rows automatic"),
		D.Style(0).Color == ESonyPadLayerColor::Purple && D.Style(2).Color == D.Style(0).Color &&
		D.Style(1).Color == ESonyPadLayerColor::Automatic && D.HistorySize() == 3 && D.Undo() &&
		D.Style(0).Color == ESonyPadLayerColor::Automatic && D.Redo());
	D.SetCueColor(1, ESonyPadLayerColor::Green);
	D.SetCueLocked(1, true);
	D.SetCueLocked(0, true);
	TestTrue(TEXT("Styles stay local until saved"), D.Style(1).Color == ESonyPadLayerColor::Green &&
		!Asset->Settings.FirstCueStyle.bLocked && D.HasEdits() && D.ApplyChanges() && !D.HasEdits());
	TArray<uint8> Bytes;
	FObjectWriter Writer{Asset, Bytes};
	auto* Copy = NewObject<USonyPadFeedback>();
	FObjectReader Reader{Copy, Bytes};
	TestTrue(TEXT("The saved first slot and additional rows round trip with source references"),
		!Writer.IsError() && !Reader.IsError() && Copy->Settings == D.Settings() && Copy->IsFeedbackValid());
	D.Load(Copy);
	TestTrue(TEXT("Reload retains locks and colors"), !D.HasEdits() && D.Style(0).bLocked && D.Style(1).bLocked &&
		D.Style(2).Color == ESonyPadLayerColor::Purple && D.CueName(0).Equals(TEXT("impact"), ESearchCase::CaseSensitive));
	Copy->Settings.FirstCueStyle.Name = TEXT("IMPACT");
	TestTrue(TEXT("A concurrent rename is protected"), D.HasConflict() && !D.ApplyChanges());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueLockTest, "SonyGamepadFeatures.Feedback.CueLocks", CueOrganizationFlags)
bool FFeedbackCueLockTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadCueRows(D);
	D.SelectCue(2);
	TestTrue(TEXT("Name before locking"), D.RenameCue(2, TEXT("Recoil")));
	D.SetCueColor(2, ESonyPadLayerColor::Orange);
	const auto Drag = D.ProposeCue(EFeedbackCueEdit::Move, .42f, true);
	D.SetCueLocked(2, true);
	const auto Locked = D.Settings();
	const int32 Index = D.HistoryIndex();
	TestTrue(TEXT("A lock blocks source replacement, rename and even a previously valid proposal"),
		Drag.bAllowed && !D.CommitCue(Drag) && !D.SetTriggerAsset(nullptr) && !D.RenameCue(2, TEXT("Modified")));
	D.SelectCue(1, true);
	D.RemoveCue();
	D.SetCueColor(1, ESonyPadLayerColor::Red);
	TestTrue(TEXT("Mixed edits are atomic and cannot displace the locked slot"),
		D.EditLocked(1) && !D.SetCueValue(EFeedbackField::Start, .25f) && !D.SetCueValue(EFeedbackField::Duration, .05f) &&
		!D.SetCueValue(EFeedbackField::Strength, .3f) && !D.NudgeSelection(1) && !D.Reorder(1, 0, false) &&
		!D.Reorder(3, 0, false) && D.Settings() == Locked && D.HistoryIndex() == Index);
	D.ToggleSelectionLock();
	TestTrue(TEXT("Mixed selection locks first, in one step"), D.Style(1).bLocked && D.Style(2).bLocked &&
		D.HistoryIndex() == Index + 1 && D.Undo() && D.Settings() == Locked && D.Redo());
	D.ToggleSelectionLock();
	TestTrue(TEXT("Fully locked selection unlocks together"), !D.HasLockedSelection() && D.Undo());
	D.SelectCue(2);
	TestTrue(TEXT("Copy and duplicate preserve name and color but leave the new row editable"),
		D.CopySelection() && D.PasteSelection(true) && D.Style(2).bLocked && !D.Style(4).bLocked &&
		D.CueName(4) == TEXT("Recoil") && D.Style(4).Color == ESonyPadLayerColor::Orange);
	D.SelectCue(2);
	D.AddCue();
	TestTrue(TEXT("Append also creates an editable copy"), D.Style(2).bLocked && !D.Style(5).bLocked && D.CueName(5) == TEXT("Recoil"));
	D.Load(nullptr);
	D.SetCueLocked(0, true);
	TestTrue(TEXT("Paste cannot replace a locked empty first slot"), !D.PasteSelection(false) && !D.TriggerAsset());
	D.SetCueLocked(0, false);
	TestTrue(TEXT("Paste into another draft can populate the first slot"), D.PasteSelection(false) &&
		D.CueName(0) == TEXT("Recoil") && !D.Style(0).bLocked && D.Style(0).Color == ESonyPadLayerColor::Orange);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueReorderTest, "SonyGamepadFeatures.Feedback.CueReorder", CueOrganizationFlags)
bool FFeedbackCueReorderTest::RunTest(const FString&)
{
	FFeedbackDraft D;
	LoadCueRows(D);
	TestTrue(TEXT("Name the split response"), D.RenameCue(0, TEXT("Impact")));
	D.SetCueColor(0, ESonyPadLayerColor::Blue);
	D.SelectCue(2, true);
	D.SetLoopRegion(.02f, .9f);
	if (!TestTrue(TEXT("Begin loop preview"), D.PlayVisual(0., true))) { return false; }
	const auto Original = D.Settings();
	const auto Loop = D.LoopRegion();
	const auto Cursor = D.Cursor;
	const int32 Index = D.HistoryIndex();
	TestTrue(TEXT("Reject invalid, same-row and self-group targets"), !D.Reorder(-1, 0, true) &&
		!D.Reorder(0, 0, false) && !D.CanReorder(0, 2, true) && !D.CanReorder(0, 4, true));
	if (!TestTrue(TEXT("Move two disjoint cues to the end in asset order"),
		D.CanReorder(0, 3, true) && D.Reorder(0, 3, true) && D.HistoryIndex() == Index + 1 &&
		D.SelectedCue == 3 && D.IsSelected(2) && D.IsSelected(3) && D.SelectionCount() == 2)) { return false; }
	const auto After = D.Settings();
	const auto& Split = After.TriggerCues[1];
	const auto& First = Original.TriggerCues[0];
	TestTrue(TEXT("Every first-slot value follows its cue both ways"),
		After.TriggerEffect == First.TriggerEffect && After.TriggerDelaySeconds == First.StartSeconds &&
		After.TriggerDurationSeconds == First.DurationSeconds && After.FirstCueScale == First.StrengthScale &&
		After.FirstCueStyle == First.Style && Split.TriggerEffect == Original.TriggerEffect && Split.Style == Original.FirstCueStyle &&
		Split.DurationSeconds == 0.f && Split.StartSeconds == 0.f && Split.StrengthScale == .8f &&
		After.TriggerCues[0] == Original.TriggerCues[2] && After.TriggerCues[2] == Original.TriggerCues[1]);
	const auto* Left = D.Timeline.At(0, 2400);
	const auto* Right = D.Timeline.At(1, 2400);
	TestTrue(TEXT("Both split lanes still play at the original times without interrupting preview"),
		Left && Right && Left->Cue == 2 && Right->Cue == 2 && D.bVisualLoop && D.bVisual && !D.bPlotDirty &&
		D.LoopRegion() == Loop && D.Cursor == Cursor && D.Response(true).Mode == ESonyPadTriggerMode::Weapon);
	TestTrue(TEXT("Restore both directions including active row and selection"),
		D.Undo() && D.Settings() == Original && D.SelectedCue == 2 && D.IsSelected(0) && !D.bVisual &&
		D.Redo() && D.Settings() == After && D.SelectedCue == 3 && D.IsSelected(2));
	D.SelectCue(1, false, true, true);
	TestTrue(TEXT("List Shift range follows reordered slots from the restored anchor"),
		D.SelectionCount() == 3 && !D.IsSelected(0) && D.IsSelected(2));
	D.SelectCue(0, false, true);
	TestTrue(TEXT("Timeline Shift range still follows time"), D.SelectionCount() == 2 && D.IsSelected(0) && D.IsSelected(3));
	TestTrue(TEXT("Save and reload preserve order"), D.ApplyChanges() && D.GetAsset()->Settings == After);
	D.Load(D.GetAsset());
	TestTrue(TEXT("Rebuilt split lanes use the new row numbers"), D.CueName(2) == TEXT("Impact") &&
		D.Timeline.At(1, 2400) && D.Timeline.At(1, 2400)->Cue == 2 && D.Timeline.At(1, 11000) && D.Timeline.At(1, 11000)->Cue == 0);
	D.RemoveCue();
	TestTrue(TEXT("The new first slot is required and adjacent no-op drops leave no history"),
		D.CueCount() == 4 && !D.Reorder(0, 1, false) && !D.HistorySize());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackCueDropTest, "SonyGamepadFeatures.Feedback.CueDrop", CueOrganizationFlags)
bool FFeedbackCueDropTest::RunTest(const FString&)
{
	if (FApp::CanEverRender() && !(FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))))
	{
		AddInfo(TEXT("Use NullRHI or unattended offscreen rendering for the Slate drag test."));
		return true;
	}
	FFeedbackDraft D;
	LoadCueRows(D);
	const auto Geometry = FGeometry::MakeRoot(FVector2f{350.f, 24.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const auto Mouse = [&](float Y)
	{
		const FVector2f At{10.f, Y};
		return FPointerEvent{0u, At, At, Buttons, EKeys::LeftMouseButton, 0.f, FModifierKeysState{}};
	};
	int32 Drops = 0;
	const auto First = SNew(SSonyPadLayerRow).Feedback(&D).Number(1);
	const auto Third = SNew(SSonyPadLayerRow).Feedback(&D).Number(3).OnReordered_Lambda([&Drops]() { ++Drops; });
	const auto Drop = [&](float Y, bool bReload = false)
	{
		const auto Drag = First->OnDragDetected(Geometry, Mouse(12.f));
		const auto Op = Drag.GetDragDropContent();
		if (!Op) { return false; }
		const FDragDropEvent Event{Mouse(Y), Op};
		const bool bOver = Third->OnDragOver(Geometry, Event).IsEventHandled();
		if (bReload) { D.Load(D.GetAsset()); }
		const bool bHandled = Third->OnDrop(Geometry, Event).IsEventHandled();
		Op->OnDrop(bHandled, Event);
		return bOver && bHandled;
	};
	TestTrue(TEXT("Drop below then above a row"), Drop(20.f) && Drops == 1 && D.CueStart(2) == 0.f &&
		D.Undo() && Drop(3.f) && Drops == 2 && D.CueStart(1) == 0.f);
	TestTrue(TEXT("Reload invalidates even an already accepted hover"),
		D.Undo() && Drop(20.f, true) && Drops == 2 && D.CueStart(0) == 0.f && !D.HasEdits());
	D.SetCueLocked(1, true);
	TestTrue(TEXT("Cannot displace a locked row"), Drop(20.f) && Drops == 2 && D.CueStart(0) == 0.f);
	D.SetCueLocked(0, true);
	TestTrue(TEXT("A locked row starts no drag"), !Drop(20.f));
	return true;
}
}
#endif
