#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadMixerPreview.h"

#include "Containers/Set.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SlateLayoutTransform.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadPlots.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

namespace SonyPad::Tests
{
namespace
{
constexpr auto HistoryFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

[[nodiscard]] USonyPadHapticMix* MakeHistoryMix()
{
	auto* Asset = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	auto& Hit = Asset->Layers.AddDefaulted_GetRef();
	Hit.Name = TEXT("Hit");
	Hit.Grip.Source = ESonyPadHapticSource::Wave;
	Hit.Grip.GripSamples.Init(.25f, 12000);
	Hit.Timing.StartDelaySeconds = .125f;
	auto& Wind = Asset->Layers.AddDefaulted_GetRef();
	Wind.Name = TEXT("Wind");
	Wind.Grip.Preset = ESonyPadGripPreset::Wind;
	Wind.Timing.StartDelaySeconds = .375f;
	Wind.Timing.DurationSeconds = .75f;
	Wind.bLoop = true;
	Asset->Speaker.Samples.Init(.125f, 24000);
	Asset->Speaker.FileName = TEXT("First.wav");
	return Asset;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixGestureHistoryTest, "SonyGamepadFeatures.Editor.MixGestureHistory", HistoryFlags)
bool FMixGestureHistoryTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Initial mix"), Mix.Load(MakeHistoryMix()))) { return false; }
	const auto Hit = Mix.Layers[0], Wind = Mix.Layers[1];
	const auto* PCM = Hit->Samples().GetData();
	const auto* Generated = Wind->Samples().GetData();
	Mix.SelectAll(true);
	Mix.SnapMilliseconds = 50;
	Mix.SetZoom(2.f, .25f);
	Mix.PanTo(0.f);
	Mix.Scrub(.125f);
	Mix.EndScrub();
	TestTrue(TEXT("View, marker, selection and copy leave no edits"), Mix.CopySelection() && !Mix.CanUndo() &&
		!Mix.CanRedo() && !Mix.Undo() && !Mix.Redo() && !Mix.HasEdits());

	const auto Lane = SNew(SSonyPadTimeline).Mixer(&Mix).Row(Hit).Number(1).Ruler(false);
	const auto Geometry = FGeometry::MakeRoot(FVector2f{200.f, 30.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const FVector2f At{30.f, 15.f};
	const FPointerEvent Event{0u, At, At, Buttons, EKeys::LeftMouseButton, 0.f, FModifierKeysState{}};
	TestTrue(TEXT("Lane capture begins a gesture"), Lane->OnMouseButtonDown(Geometry, Event).IsEventHandled() && Mix.InGesture());
	Mix.SetStart(&*Hit, .2f);
	Mix.SetStart(&*Hit, .25f);
	TestTrue(TEXT("No intermediate undo"), !Mix.HistorySize() && !Mix.Undo());
	Lane->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	TestTrue(TEXT("One step on release"), Mix.HistorySize() == 1 && Mix.CanUndo() && !Mix.CanRedo() &&
		Hit->Timing.StartDelaySeconds == .25f && Wind->Timing.StartDelaySeconds == .5f);
	Mix.SelectAll(false);
	TestTrue(TEXT("Undo restores the selected group and clean draft"), Mix.Undo() && !Mix.HasEdits() &&
		Mix.SelectionCount() == 2 && Mix.SelectedSeconds() == .125f && Mix.Zoom() == 2.f && Mix.SnapMilliseconds == 50);
	Mix.BeginGesture();
	Mix.SetStart(&*Hit, .25f);
	Mix.SetStart(&*Hit, .125f);
	Mix.EndGesture();
	Mix.SetLoop(&*Wind, true);
	TestTrue(TEXT("Applying a group flag really changes Hit and forks the history"), !Mix.CanRedo() &&
		Mix.HistorySize() == 1 && Hit->bLoop && Mix.Undo() && !Hit->bLoop && Wind->bLoop);
	Mix.BeginGesture();
	Mix.SetTiming(&*Hit, &FSonyPadMixTiming::FadeInSeconds, .125f);
	Mix.SetTiming(&*Hit, &FSonyPadMixTiming::FadeInSeconds, 0.f);
	Mix.EndGesture();
	Mix.SetStart(&*Hit, .125f);
	TestTrue(TEXT("No-op gesture and setter preserve redo and share audio"), Mix.CanRedo() && Mix.Redo() &&
		Hit->bLoop && Hit->Samples().GetData() == PCM && Wind->Samples().GetData() == Generated);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixLayerHistoryTest, "SonyGamepadFeatures.Editor.MixLayerHistory", HistoryFlags)
bool FMixLayerHistoryTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Initial mix"), Mix.Load(MakeHistoryMix()))) { return false; }
	Mix.SelectAll(true);
	if (!TestTrue(TEXT("Copy and duplicate"), Mix.CopySelection() && Mix.PasteSelection(true))) { return false; }
	const auto Copy = Mix.Layers[2];
	const auto CopyStart = Copy->Timing.StartDelaySeconds;
	Mix.SetTiming(&*Copy, &FSonyPadMixTiming::FadeOutSeconds, .0625f);
	Mix.SetSelectedFlag(&FSonyPadHapticMixLayer::bSolo, true);
	if (!TestTrue(TEXT("Sequence copies"), Mix.Arrange(true) && Mix.HistoryIndex() == 4)) { return false; }
	Mix.RemoveSelected();
	TestTrue(TEXT("Undo batch removal restores row identity, timing and flags"), Mix.Layers.Num() == 2 && Mix.Undo() &&
		Mix.Layers.Num() == 4 && Mix.Layers[2] == Copy && Mix.SelectionCount() == 2 && Copy->bSelected &&
		Copy->Timing.StartDelaySeconds == CopyStart && Copy->Timing.FadeOutSeconds == .0625f && Copy->bSolo);
	TestTrue(TEXT("Jump back before duplication"), Mix.GoToEdit(0) && Mix.Layers.Num() == 2 && !Mix.HasEdits() &&
		Mix.SelectionCount() == 2 && Mix.ClipboardCount() == 2 && !Mix.GoToEdit(-1));
	TestTrue(TEXT("Jump forwards across multiple edits"), Mix.GoToEdit(5) && Mix.Layers.Num() == 2 &&
		!Mix.SelectionCount() && !Mix.GoToEdit(6) && !Mix.CanRedo());
	Mix.Clear();
	TestTrue(TEXT("Undo clear and paste from the retained clipboard"), Mix.Layers.IsEmpty() && Mix.Undo() &&
		Mix.PasteSelection(false) && Mix.Layers.Num() == 4 && !Mix.CanRedo() && Mix.SelectionCount() == 2);
	TestTrue(TEXT("Undo paste returns to original rows"), Mix.Undo() && Mix.Layers.Num() == 2 &&
		!Mix.HasEdits() && Mix.Redo() && Mix.Layers[2]->Timing.StartDelaySeconds == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixSpeakerHistoryTest, "SonyGamepadFeatures.Editor.MixSpeakerHistory", HistoryFlags)
bool FMixSpeakerHistoryTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = MakeHistoryMix();
	if (!TestTrue(TEXT("Initial mix"), Mix.Load(Asset))) { return false; }
	Mix.BeginGesture();
	Mix.SetLoopRegion(.125f, .25f);
	Mix.SetLoopRegion(.125f, .5f);
	Mix.EndGesture();
	TestTrue(TEXT("Loop bounds are one local step"), !Mix.HasEdits() && Mix.HistorySize() == 1 && Mix.Undo() &&
		!Mix.LoopRegion().IsSet() && Mix.Redo() && Mix.LoopEnd() == .5f && !Mix.HasEdits());
	FSonyPadHapticSettings Draft;
	Draft.SpeakerSamples.Init(.5f, 48000);
	Draft.SpeakerFileName = TEXT("Second.wav");
	Draft.SpeakerVolume = .5f;
	if (!TestTrue(TEXT("Replace cue"), Mix.UseSpeaker(Draft))) { return false; }
	Draft.SpeakerSamples.Reset();
	Mix.SetStart(nullptr, .125f);
	Mix.SetLoop(nullptr, true);
	Mix.SetTiming(nullptr, &FSonyPadMixTiming::FadeInSeconds, .0625f);
	if (!TestTrue(TEXT("Start a synchronized loop"), Mix.PlayLoop() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.1);
	Mix.Pause();
	Mix.bSpeakerSolo = true;
	Mix.Update();
	TestTrue(TEXT("Undo stops paused grips and speaker with no stale voice, solo or meter"),
		Mix.Paused() && Mix.SpeakerPlaying() && Mix.Undo() && !Mix.HasSession() && !Mix.Paused() &&
		!Mix.bSpeakerSolo && !Mix.Layers[0]->Playing() && !Mix.SpeakerPlaying() && Mix.Plot.Peak[2] == 0.f &&
		Mix.Speaker.Timing.FadeInSeconds == 0.f && Mix.Speaker.bLoop && Mix.LoopEnd() == .5f);
	TestTrue(TEXT("Undo to original cue, redo embedded samples after draft changed"),
		Mix.GoToEdit(1) && Mix.Speaker == Asset->Speaker && !Mix.HasEdits() && Mix.GoToEdit(5) &&
		Mix.Speaker.Samples.Num() == 48000 && Mix.Speaker.Samples[0] == .5f && Mix.Speaker.Volume == .5f &&
		Mix.Speaker.FileName == TEXT("Second.wav") && Mix.Speaker.Timing.StartDelaySeconds == .125f);
	Mix.RemoveSpeaker();
	TestTrue(TEXT("Undo and redo speaker removal"), Mix.Speaker.Samples.IsEmpty() && Mix.Undo() &&
		!Mix.Speaker.Samples.IsEmpty() && !Mix.UseSpeaker(Draft) && Mix.CanRedo() && Mix.Redo() && Mix.Speaker.Samples.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixAssetHistoryTest, "SonyGamepadFeatures.Editor.MixAssetHistory", HistoryFlags)
bool FMixAssetHistoryTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = MakeHistoryMix();
	Asset->Layers.SetNum(1);
	if (!TestTrue(TEXT("Load saved WAV"), Mix.Load(Asset))) { return false; }
	auto Replacement = Mix.Layers[0]->Grip;
	Replacement.GripSamples[0] = -.75f;
	Mix.Remove(Mix.Layers[0]);
	if (!TestTrue(TEXT("Replace WAV under the same name"), Mix.Add(Replacement, TEXT("Hit")))) { return false; }
	Mix.SetStart(&*Mix.Layers[0], .125f);
	if (!TestTrue(TEXT("Save replacement"), Mix.ApplyChanges() && !Mix.HasEdits() && Mix.HistorySize() == 3)) { return false; }
	TestTrue(TEXT("Old row cannot inherit replacement's saved identity"), Mix.GoToEdit(0) && Mix.HasEdits() &&
		Mix.Layers[0]->Grip.GripSamples[0] == .25f && Asset->Layers[0].Grip.GripSamples[0] == -.75f &&
		Mix.GoToEdit(3) && !Mix.HasEdits());
	{
		const FMixerPreview::FEdit Edit{Mix, TEXT("Change levels")};
		Mix.Layers[0]->Grip.Strength = .625f;
		Mix.Layers[0]->Grip.Pan = -.75f;
		Mix.Layers[0]->Priority = 12;
		Mix.Speaker.Volume = .875f;
		Mix.Update();
		Mix.UpdateSpeaker();
	}
	TestTrue(TEXT("Apply a grouped level edit"), Mix.ApplyChanges() && !Mix.HasEdits() && Mix.Undo() &&
		Mix.HasEdits() && Mix.Layers[0]->Priority == 0 && Mix.Speaker.Volume != .875f &&
		Mix.Redo() && Mix.Layers[0]->Grip.Pan == -.75f && !Mix.HasEdits());
	Asset->Layers[0].Priority = 7;
	auto* Broken = MakeHistoryMix();
	Broken->Speaker.Samples[0] = 2.f;
	TestTrue(TEXT("Failed load preserves edits and asset conflict protection"), !Mix.Load(Broken) &&
		Mix.Undo() && Mix.HasConflict() && !Mix.ApplyChanges() && Mix.CanRedo() && Mix.GetAsset() == Asset);
	TestTrue(TEXT("Reload adopts the asset and starts fresh"), Mix.Load(Asset) && !Mix.CanUndo() &&
		!Mix.CanRedo() && Mix.Layers[0]->Priority == 7 && !Mix.HasConflict());
	Mix.Clear();
	TestTrue(TEXT("New discards the old history"), Mix.CanUndo() && Mix.Load(nullptr) && Mix.HistorySize() == 0 &&
		!Mix.Undo() && !Mix.Redo() && !Mix.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixHistoryLimitTest, "SonyGamepadFeatures.Editor.MixHistoryLimit", HistoryFlags)
bool FMixHistoryLimitTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Initial mix"), Mix.Load(MakeHistoryMix()))) { return false; }
	for (int32 I = 1; I <= FMixerPreview::MaxEdits + 5; ++I)
	{
		Mix.SetStart(nullptr, I / 16.f);
	}
	TestTrue(TEXT("Bounded history drops only the oldest steps"), Mix.HistoryIndex() == FMixerPreview::MaxEdits &&
		Mix.HistorySize() == FMixerPreview::MaxEdits && Mix.GoToEdit(0) && !Mix.CanUndo() && Mix.CanRedo() &&
		Mix.Speaker.Timing.StartDelaySeconds == 5.f / 16.f && Mix.Redo() && Mix.Speaker.Timing.StartDelaySeconds == 6.f / 16.f);
	Mix.SetStart(nullptr, 0.f);
	TestTrue(TEXT("Branch truncates future steps"), !Mix.CanRedo() && Mix.HistorySize() == 2 && Mix.Undo() &&
		Mix.Speaker.Timing.StartDelaySeconds == 6.f / 16.f && Mix.Redo() && Mix.Speaker.Timing.StartDelaySeconds == 0.f);
	return true;
}
}
#endif
