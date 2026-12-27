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
constexpr auto LayerEditFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

[[nodiscard]] bool MakeLayerDraft(FMixerPreview& Mix)
{
	auto* Asset = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FSonyPadHapticSettings Draft;
	Draft.Source = ESonyPadHapticSource::Wave;
	Draft.GripSamples.Init(.25f, 12000);
	Draft.SpeakerSamples.Init(.125f, 24000);
	Draft.SpeakerVolume = .5f;
	if (!Mix.Load(Asset) || !Mix.Add(Draft, TEXT("One")) || !Mix.Add(Draft, TEXT("Two")) ||
		!Mix.Add(Draft, TEXT("Three")) || !Mix.UseSpeaker(Draft)) { return false; }
	Mix.Layers[0]->Timing.StartDelaySeconds = .25f;
	Mix.Layers[1]->Timing.StartDelaySeconds = .125f;
	Mix.Layers[2]->Timing.StartDelaySeconds = .625f;
	Mix.Speaker.Timing.StartDelaySeconds = .375f;
	return Mix.ApplyChanges();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixSelectionTest, "SonyGamepadFeatures.Editor.MixSelection", LayerEditFlags)
bool FMixSelectionTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Saved three layers and a speaker"), MakeLayerDraft(Mix))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2];
	const auto Geometry = FGeometry::MakeRoot(FVector2f{200.f, 30.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const auto Click = [&](int32 Index, float X, bool bCtrl, bool bShift)
	{
		const auto Lane = SNew(SSonyPadTimeline).Mixer(&Mix).Row(Mix.Layers[Index]).Number(Index + 1).Ruler(false);
		const FModifierKeysState Mods{bShift, false, bCtrl, false, false, false, false, false, false};
		const FVector2f At{X, 15.f};
		const FPointerEvent Event{0u, At, At, Buttons, EKeys::LeftMouseButton, 0.f, Mods};
		const auto Reply = Lane->OnMouseButtonDown(Geometry, Event);
		if (Reply.GetMouseCaptor()) { Lane->OnMouseCaptureLost(FCaptureLostEvent{0, 0}); }
		return Reply.IsEventHandled();
	};
	Mix.SnapMilliseconds = 100;
	TestTrue(TEXT("Click exactly at the unsnapped clip start only selects it"), Click(0, 50.f, false, false) &&
		A->bSelected && Mix.SelectionCount() == 1 && !Mix.HasEdits());
	TestTrue(TEXT("Ctrl toggles a non-adjacent grip without moving it"), Click(2, 0.f, true, false) &&
		A->bSelected && C->bSelected && !B->bSelected && !Mix.HasEdits() && !Mix.DragSpan);
	TestTrue(TEXT("Shift extends from the last anchor in either direction"), Click(0, 0.f, false, true) &&
		Mix.SelectionCount() == 3 && Click(1, 0.f, false, true) && !A->bSelected && B->bSelected && C->bSelected);
	TestTrue(TEXT("Ctrl+Shift adds a range. Ctrl toggles the middle row off"), Click(0, 0.f, true, true) &&
		Click(1, 0.f, true, false) && A->bSelected && C->bSelected && !B->bSelected && !Mix.HasEdits());
	TestTrue(TEXT("One snapped displacement preserves unsnapped spacing"), Click(0, 96.f, false, false) &&
		Mix.SelectionCount() == 2 && A->Timing.StartDelaySeconds == .5f && C->Timing.StartDelaySeconds == .875f &&
		B->Timing.StartDelaySeconds == .125f && Mix.Speaker == Mix.GetAsset()->Speaker);
	Mix.SelectAll(false);
	Mix.SelectLayer(B, false, false);
	Mix.Remove(B);
	Mix.SelectLayer(C, false, true);
	TestTrue(TEXT("A removed anchor cannot select a different row"), Mix.SelectionCount() == 1 && C->bSelected);
	TestTrue(TEXT("Reload clears the selection"), Mix.Load(Mix.GetAsset()) && Mix.SelectionCount() == 0 && !Mix.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixGroupEditTest, "SonyGamepadFeatures.Editor.MixGroupEdit", LayerEditFlags)
bool FMixGroupEditTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), MakeLayerDraft(Mix))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2];
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(C, true, false);
	Mix.SetTiming(&*C, &FSonyPadMixTiming::StartDelaySeconds, 0.f);
	TestTrue(TEXT("The earliest start bounds moves to the left"), A->Timing.StartDelaySeconds == 0.f &&
		C->Timing.StartDelaySeconds == .375f);
	Mix.SetStart(&*A, 60.f);
	TestTrue(TEXT("The latest start bounds moves to the right"), A->Timing.StartDelaySeconds == 59.625f &&
		C->Timing.StartDelaySeconds == 60.f);
	Mix.SetStart(&*A, .25f);
	Mix.SnapMilliseconds = 125;
	Mix.NudgeSelection(-1);
	TestTrue(TEXT("A nudge is one grid interval"), A->Timing.StartDelaySeconds == .125f && C->Timing.StartDelaySeconds == .5f);
	Mix.SetTiming(&*A, &FSonyPadMixTiming::DurationSeconds, .25f);
	Mix.SetTiming(&*C, &FSonyPadMixTiming::FadeInSeconds, .0625f);
	Mix.SetTiming(&*C, &FSonyPadMixTiming::FadeOutSeconds, .125f);
	Mix.SetLoop(&*A, true);
	Mix.SetSelectedFlag(&FSonyPadHapticMixLayer::bSolo, true);
	Mix.SetSelectedFlag(&FSonyPadHapticMixLayer::bMute, true);
	TestTrue(TEXT("Timing and flags apply to selected grips alone"), C->Timing.DurationSeconds == .25f &&
		A->Timing.FadeInSeconds == .0625f && A->Timing.FadeOutSeconds == .125f && A->bLoop && C->bLoop &&
		A->bSolo && C->bSolo && A->bMute && C->bMute && Mix.Muted(*B) && *B == Mix.GetAsset()->Layers[1] &&
		Mix.Speaker == Mix.GetAsset()->Speaker);
	TestTrue(TEXT("Sequence selected clips from their earliest start"), Mix.Arrange(true) &&
		A->Timing.StartDelaySeconds == .125f && C->Timing.StartDelaySeconds == .375f);
	TestTrue(TEXT("Align uses the first selected time"), Mix.Arrange(false) && A->Timing == C->Timing &&
		*B == Mix.GetAsset()->Layers[1] && Mix.Speaker == Mix.GetAsset()->Speaker);
	Mix.SetTiming(&*B, &FSonyPadMixTiming::FadeOutSeconds, .03125f);
	Mix.SetStart(nullptr, .25f);
	TestTrue(TEXT("Unselected and speaker edits stay independent"), B->Timing.FadeOutSeconds == .03125f &&
		A->Timing.FadeOutSeconds == .125f && Mix.Speaker.Timing.StartDelaySeconds == .25f && C->Timing.StartDelaySeconds == .125f);
	if (!TestTrue(TEXT("Play edited mix"), Mix.Play() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.0625);
	Mix.Pause();
	const auto UnselectedHandle = B->Live.Handle;
	Mix.NudgeSelection(1);
	TestTrue(TEXT("Paused queued tracks move together"), A->Live.Timeline.Start == 12000 && C->Live.Timeline.Start == 12000 &&
		B->Live.Timeline.Start == 6000 && Mix.SpeakerPosition.Frame == 3000);
	Mix.RemoveSelected();
	TestTrue(TEXT("Batch removal retains other voices and restores soloed-out grips"), Mix.Layers.Num() == 1 &&
		Mix.Layers[0] == B && Mix.Paused() && Mix.SpeakerPlaying() && !A->Playing() && !C->Playing() &&
		B->Live.Handle == UnselectedHandle && !Mix.Muted(*B) && !Mix.SelectionCount() && Mix.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixClipboardTest, "SonyGamepadFeatures.Editor.MixClipboard", LayerEditFlags)
bool FMixClipboardTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	FSonyPadHapticSettings Draft;
	Draft.Preset = ESonyPadGripPreset::Wind;
	Draft.Seed = 937;
	Draft.Strength = .4f;
	Draft.Pan = -.25f;
	if (!TestTrue(TEXT("Add a seeded preset"), Mix.Add(Draft, TEXT("Gust")))) { return false; }
	Draft.Source = ESonyPadHapticSource::Pulse;
	Draft.FrequencyHz = 130.f;
	Draft.Duration = .125f;
	if (!TestTrue(TEXT("Add a pulse"), Mix.Add(Draft, TEXT("Pulse")))) { return false; }
	Draft.Source = ESonyPadHapticSource::Wave;
	Draft.GripSamples = {.5f, -.25f, .125f, -.0625f};
	Draft.GripFileName = TEXT("Burst.wav");
	Draft.SpeakerSamples = {.25f, .125f};
	if (!TestTrue(TEXT("Add a WAV and a speaker"), Mix.Add(Draft, TEXT("Burst")) && Mix.UseSpeaker(Draft))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2];
	A->bLoop = true;
	A->Timing.StartDelaySeconds = .5f;
	A->Timing.FadeInSeconds = .25f;
	B->bMute = true;
	B->Timing.StartDelaySeconds = .125f;
	C->bSolo = true;
	C->Priority = 7;
	C->Timing.StartDelaySeconds = .25f;
	const FSonyPadHapticMixLayer SavedA = *A, SavedB = *B, SavedC = *C;
	const auto Speaker = Mix.Speaker;
	Mix.Scrub(.375f);
	Mix.SelectAll(true);
	if (!TestTrue(TEXT("Copy a playing mix"), Mix.Play() == ESonyPadResult::Pending && Mix.CopySelection() &&
		Mix.ClipboardCount() == 3)) { return false; }
	const auto Id = A->Live.Handle;
	A->Grip.Strength = .9f;
	B->bMute = false;
	C->Priority = 99;
	if (!TestTrue(TEXT("Paste three independent rows without interrupting the live voices"),
		Mix.PasteSelection(false) && Mix.Layers.Num() == 6 && Mix.SelectionCount() == 3 &&
		!A->bSelected && A->Live.Handle == Id && Mix.SpeakerPlaying() && Mix.Speaker == Speaker)) { return false; }
	const auto X = Mix.Layers[3], Y = Mix.Layers[4], Z = Mix.Layers[5];
	TestTrue(TEXT("Map the earliest start to the marker while preserving source row order"),
		X->Timing.StartDelaySeconds == .75f && Y->Timing.StartDelaySeconds == .375f && Z->Timing.StartDelaySeconds == .5f);
	TestTrue(TEXT("A paste owns the copied PCM and regenerates the original synthesis"),
		X->Grip == SavedA.Grip && X->Generated == A->Generated && X->Generated.GetData() != A->Generated.GetData() &&
		X->Timing.FadeInSeconds == .25f && X->bLoop && Y->bMute && Y->Grip == SavedB.Grip && Y->Generated == B->Generated &&
		Z->bSolo && Z->Priority == 7 && Z->Grip == SavedC.Grip && Z->Grip.GripSamples.GetData() != C->Grip.GripSamples.GetData());
	TestTrue(TEXT("New rows have no playback or saved identities"), !X->Playing() && !Y->Playing() && !Z->Playing() &&
		X->OriginalIndex == INDEX_NONE && Y->OriginalIndex == INDEX_NONE && Z->OriginalIndex == INDEX_NONE);
	auto* Target = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestTrue(TEXT("The tester clipboard survives loading an empty mix"),
		Mix.Load(Target) && !Mix.HasEdits() && Mix.ClipboardCount() == 3 && !Mix.CopySelection() &&
		Mix.PasteSelection(false) && Mix.HasEdits() && Mix.Layers.Num() == 3)) { return false; }
	TestTrue(TEXT("No speaker is carried across and the target is unchanged until apply"),
		Mix.Speaker.Samples.IsEmpty() && Target->Layers.IsEmpty() && Mix.Layers[1]->Timing.StartDelaySeconds == 0.f);
	TestTrue(TEXT("The new mix can be saved and reloaded without session data"), Mix.ApplyChanges() && Mix.Load(Target) &&
		!Mix.HasEdits() && !Mix.SelectionCount() && Mix.Layers.Num() == 3 && Mix.Layers[0]->Name == SavedA.Name &&
		Mix.Layers[1]->bMute && Mix.Layers[2]->Grip == SavedC.Grip && Mix.Layers[2]->Priority == 7);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixDuplicateTest, "SonyGamepadFeatures.Editor.MixDuplicate", LayerEditFlags)
bool FMixDuplicateTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), MakeLayerDraft(Mix))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2];
	Mix.SelectLayer(B, false, false);
	TestTrue(TEXT("Copy one grip"), Mix.CopySelection());
	Mix.SelectLayer(C, false, false);
	Mix.SelectLayer(A, true, false);
	C->bLoop = true;
	Mix.Scrub(.5f);
	Mix.EndScrub();
	if (!TestTrue(TEXT("Duplicate a non-contiguous group"), Mix.PasteSelection(true) && Mix.Layers.Num() == 5))
	{
		return false;
	}
	TestTrue(TEXT("Duplicate after the final pass, preserving offsets, marker and clipboard"),
		Mix.Layers[3]->Timing.StartDelaySeconds == .75f && Mix.Layers[4]->Timing.StartDelaySeconds == 1.125f &&
		Mix.Layers[3]->bSelected && Mix.Layers[4]->bSelected && Mix.ClipboardCount() == 1 && Mix.SelectedSeconds() == .5f);
	TestTrue(TEXT("Pasting still uses the original clipboard"), Mix.PasteSelection(false) && Mix.Layers.Num() == 6 &&
		Mix.Layers[5]->Name == B->Name && Mix.Layers[5]->Timing.StartDelaySeconds == .5f);
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(C, true, false);
	TestTrue(TEXT("Fill the final two slots"), Mix.PasteSelection(true) && Mix.Full());
	TestTrue(TEXT("No partial insertion on capacity failure"), !Mix.PasteSelection(true) && !Mix.PasteSelection(false) &&
		Mix.Layers.Num() == 8 && Mix.SelectionCount() == 2 && Mix.ClipboardCount() == 1);
	Mix.RemoveSelected();
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(C, true, false);
	Mix.SetStart(&*C, 60.f);
	TestTrue(TEXT("Copy a group near the time limit"), Mix.CopySelection());
	Mix.Scrub(60.f);
	Mix.EndScrub();
	const auto Before = Mix.Layers;
	TestTrue(TEXT("Both operations reject starts beyond 60 seconds without clamping or partial writes"),
		Mix.PasteError(true) && !Mix.PasteSelection(true) && Mix.PasteError(false) && !Mix.PasteSelection(false) &&
		Mix.Layers == Before && A->bSelected && C->bSelected && Mix.ClipboardCount() == 2);
	Mix.Clear();
	TestTrue(TEXT("Clearing all rows preserves the clipboard and cue"), Mix.PasteSelection(false) &&
		Mix.Layers.Num() == 2 && Mix.Layers[0]->Timing.StartDelaySeconds == 0.f &&
		Mix.Layers[1]->Timing.StartDelaySeconds == .375f && !Mix.Speaker.Samples.IsEmpty());
	return true;
}
}
#endif
