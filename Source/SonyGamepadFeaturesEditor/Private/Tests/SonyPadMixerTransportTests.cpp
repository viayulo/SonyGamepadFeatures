#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadMixerPreview.h"

#include "Containers/Set.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SlateLayoutTransform.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadPlots.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

namespace SonyPad::Tests
{
namespace
{
[[nodiscard]] bool PrepareTransport(FMixerPreview& Mix)
{
	auto* Asset = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FSonyPadHapticSettings Draft;
	Draft.Source = ESonyPadHapticSource::Wave;
	Draft.Strength = 1.f;
	Draft.GripSamples.Init(.5f, 12000);
	Draft.SpeakerSamples.Init(.25f, 6000);
	Draft.SpeakerVolume = 1.f;
	if (!Mix.Load(Asset) || !Mix.Add(Draft, TEXT("Hit")) || !Mix.Add(Draft, TEXT("Loop")) ||
		!Mix.Add(Draft, TEXT("Late")) || !Mix.UseSpeaker(Draft)) { return false; }
	auto& Loop = *Mix.Layers[1];
	Loop.bLoop = true;
	Loop.Timing.StartDelaySeconds = .125f;
	Loop.Timing.DurationSeconds = .5f;
	Loop.Timing.FadeInSeconds = .25f;
	Loop.Timing.FadeOutSeconds = .25f;
	Mix.Layers[2]->Timing.StartDelaySeconds = .5f;
	Mix.Speaker.bLoop = true;
	Mix.Speaker.Timing.StartDelaySeconds = .25f;
	Mix.Speaker.Timing.DurationSeconds = .5f;
	Mix.Speaker.Timing.FadeInSeconds = .125f;
	Mix.Speaker.Timing.FadeOutSeconds = .125f;
	return Mix.ApplyChanges();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixRulerTest, "SonyGamepadFeatures.Editor.MixRuler",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixRulerTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Start the mix"), PrepareTransport(Mix) && Mix.Play() == ESonyPadResult::Pending)) { return false; }
	const auto Ruler = SNew(SSonyPadTimeline).Mixer(&Mix).Ruler(true);
	const auto Lane = SNew(SSonyPadTimeline).Mixer(&Mix).Row(Mix.Layers[0]).Number(1).Ruler(false);
	const auto Geometry = FGeometry::MakeRoot(FVector2f{200.f, 30.f}, FSlateLayoutTransform{});
	const FVector2f Point{50.f, 15.f};
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const FPointerEvent Click{0u, Point, Point, Buttons, EKeys::LeftMouseButton, 0.f, FModifierKeysState{}};
	const float At = Mix.TimelineSeconds() / 4.f;
	TestTrue(TEXT("A ruler click captures the pointer and scrubs without editing the mix"),
		Ruler->OnMouseButtonDown(Geometry, Click).GetMouseCaptor() == Ruler &&
		!Mix.HasSession() && Mix.SelectedSeconds() == At && !Mix.HasEdits());
	Ruler->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	TestTrue(TEXT("The same click in a lane still moves the clip"),
		Lane->OnMouseButtonDown(Geometry, Click).GetMouseCaptor() == Lane &&
		Mix.Layers[0]->Timing.StartDelaySeconds == At && Mix.HasEdits());
	Lane->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	TestTrue(TEXT("Releasing the lane unlocks the ruler span"), Mix.DragSpan == 0.f && Mix.SelectedSeconds() == At);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixZoomSnapTest, "SonyGamepadFeatures.Editor.MixZoomSnap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixZoomSnapTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), PrepareTransport(Mix))) { return false; }
	const auto Ruler = SNew(SSonyPadTimeline).Mixer(&Mix).Ruler(true);
	const auto Lane = SNew(SSonyPadTimeline).Mixer(&Mix).Row(Mix.Layers[0]).Number(1).Ruler(false);
	const auto Geometry = FGeometry::MakeRoot(FVector2f{200.f, 30.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const FVector2f Anchor{50.f, 15.f};
	const FModifierKeysState Control{false, false, true, false, false, false, false, false, false};
	const FPointerEvent Zoom{0u, Anchor, Anchor, Buttons, EKeys::MouseWheelAxis, 1.f, Control};
	TestTrue(TEXT("Ctrl+wheel keeps the time under the cursor fixed"), Ruler->OnMouseWheel(Geometry, Zoom).IsEventHandled() &&
		Mix.Zoom() == 2.f && FMath::IsNearlyEqual(Mix.ViewStart(), .1f) && FMath::IsNearlyEqual(Mix.VisibleSeconds(), .4f));
	Mix.PanTo(.2f);
	Mix.SnapMilliseconds = 50;
	const FVector2f Point{68.f, 15.f};
	const FPointerEvent Click{0u, Point, Point, Buttons, EKeys::LeftMouseButton, 0.f, FModifierKeysState{}};
	TestTrue(TEXT("Zoomed ruler snaps to absolute time"), Ruler->OnMouseButtonDown(Geometry, Click).IsEventHandled() &&
		Mix.SelectedSeconds() == .35f && !Mix.HasEdits());
	Ruler->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	const FModifierKeysState Alt{false, false, false, false, true, false, false, false, false};
	const FPointerEvent Free{0u, Point, Point, Buttons, EKeys::LeftMouseButton, 0.f, Alt};
	TestTrue(TEXT("Alt bypasses the grid without changing the setting"), Ruler->OnMouseButtonDown(Geometry, Free).IsEventHandled() &&
		Mix.SelectedSeconds() == .336f && Mix.SnapMilliseconds == 50);
	Ruler->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	TestTrue(TEXT("The lane uses the same origin and grid"), Lane->OnMouseButtonDown(Geometry, Click).IsEventHandled() &&
		Mix.Layers[0]->Timing.StartDelaySeconds == .35f && Mix.HasEdits());
	Lane->OnMouseCaptureLost(FCaptureLostEvent{0, 0});
	Mix.SetZoom(10000.f, .3f);
	Mix.PanTo(1000.f);
	TestTrue(TEXT("Bounds prevent an empty view"), Mix.Zoom() == Mix.MaxZoom() && Mix.VisibleSeconds() >= .01999f &&
		FMath::IsNearlyEqual(Mix.ViewStart() + Mix.VisibleSeconds(), Mix.TimelineSeconds()));
	Mix.SetZoom(1.f, 0.f);
	TestTrue(TEXT("Fit restores the full span and keeps the marker"), Mix.ViewStart() == 0.f &&
		Mix.VisibleSeconds() == Mix.TimelineSeconds() && Mix.SelectedSeconds() == .336f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixRegionTest, "SonyGamepadFeatures.Editor.MixRegion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixRegionTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), PrepareTransport(Mix))) { return false; }
	const auto Loop = Mix.Layers[1];
	Mix.Scrub(.3125f);
	Mix.EndScrub();
	Mix.SetLoopRegion(.1875f, .375f);
	const auto Region = Mix.LoopRegion();
	if (!TestTrue(TEXT("Start at the in point without moving the marker"), Region.First == 9000 && Region.End == 18000 &&
		Mix.CanPlayLoop() && Mix.PlayLoop() == ESonyPadResult::Pending && Mix.LoopingRegion() &&
		Mix.PositionSeconds() == .1875f && Mix.SelectedSeconds() == .3125f && !Mix.HasEdits())) { return false; }
	TestTrue(TEXT("Exclude outside hits and preserve the loop phase and pending cue"),
		!Mix.Layers[0]->Playing() && !Mix.Layers[2]->Playing() && Loop->Live.Progress == .5f &&
		Mix.SpeakerPosition.Waiting() && Mix.SpeakerPosition.FramesUntilStart() == 3000);
	const auto Handle = Loop->Live.Handle;
	Mix.Tick(.25);
	TestTrue(TEXT("Consume the remainder of a pull after wrapping both lanes"),
		Mix.PositionSeconds() == .25f && Loop->Live.Timeline.Frame == 12000 &&
		Mix.SpeakerPosition.Frame == 12000 && !Mix.SpeakerPosition.Waiting() && Loop->Live.Handle == Handle);
	Mix.Pause();
	Mix.Tick(.2);
	TestTrue(TEXT("The paused loop keeps its offset"), Mix.LoopingRegion() && Mix.PositionSeconds() == .25f &&
		Mix.Resume() == ESonyPadResult::Pending);
	Mix.Tick(.125);
	TestTrue(TEXT("An exact out point returns to the in point"), Mix.PositionSeconds() == .1875f &&
		Mix.SpeakerPosition.Waiting() && Mix.SpeakerPosition.Frame == 9000 && Loop->Live.Progress == .5f);
	Mix.Tick(1. / Grips::SampleRate);
	TestTrue(TEXT("No frame is lost at the wrap"), Loop->Live.Timeline.Frame == 9001 && Mix.SpeakerPosition.Frame == 9001);
	Mix.Stop();
	TestTrue(TEXT("Stop keeps the range. Play From Here starts an ordinary session"), !Mix.LoopingRegion() &&
		Mix.LoopRegion() == Region && Mix.PlayFromSelection() == ESonyPadResult::Pending &&
		!Mix.LoopingRegion() && Mix.PositionSeconds() == .3125f);
	Mix.Tick(.125);
	TestTrue(TEXT("Normal playback crosses the region end"), Mix.PositionSeconds() == .4375f);
	Mix.Stop();
	Mix.SetLoopRegion(.75f, .8f);
	TestTrue(TEXT("An empty range cannot start an endless silent stream"), !Mix.CanPlayLoop() &&
		Mix.PlayLoop() == ESonyPadResult::InvalidArgument && !Mix.HasSession());
	Mix.SetLoopRegion(.6875f, .75f);
	TestTrue(TEXT("Loop the remaining speaker by itself"), Mix.PlayLoop() == ESonyPadResult::Pending &&
		Mix.SpeakerPlaying() && !Loop->Playing() && !Mix.Layers[2]->Playing());
	Mix.Tick(.25);
	TestTrue(TEXT("Four wraps keep speaker phase and fade"), Mix.SpeakerPosition.Frame == 33000 &&
		Mix.SpeakerProgress == .5f && FMath::IsNearlyEqual(Mix.Plot.Peak[2], .125f, .0001f));
	Mix.SetLoopRegion(0.f, .125f);
	TestTrue(TEXT("Adjusting the range stops the old loop and omits the later speaker"),
		!Mix.HasSession() && !Mix.SpeakerInRegion() && Mix.PlayLoop() == ESonyPadResult::Pending &&
		Mix.Layers[0]->Playing() && !Loop->Playing() && !Mix.SpeakerPlaying());
	Mix.Pause();
	Mix.SetLoopRegion(0.f, 0.f);
	TestTrue(TEXT("Clear cancels a paused loop and leaves asset timing intact"), !Mix.HasSession() &&
		!Mix.LoopRegion().IsSet() && !Mix.HasEdits() && !Mix.HasConflict());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixRegionBoundsTest, "SonyGamepadFeatures.Editor.MixRegionBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixRegionBoundsTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), PrepareTransport(Mix))) { return false; }
	Mix.SetLoopRegion(-10.f, 200.f);
	TestTrue(TEXT("Constrain the range to the entire mix"), Mix.LoopStart() == 0.f && Mix.LoopEnd() == Mix.TimelineSeconds());
	Mix.SetLoopRegion(.3f, .3005f);
	TestFalse(TEXT("Reject ranges below one millisecond"), Mix.LoopRegion().IsSet());
	Mix.SetLoopRegion(.2f, .1f);
	TestFalse(TEXT("Reject reversed numeric bounds"), Mix.LoopRegion().IsSet());
	Mix.SetStart(&*Mix.Layers[2], 10.f);
	Mix.SetZoom(8.f, 9.f);
	Mix.PanTo(10.f);
	Mix.SetLoopRegion(.5f, 10.125f);
	TestTrue(TEXT("Long region plays"), Mix.PlayLoop() == ESonyPadResult::Pending);
	Mix.SetStart(&*Mix.Layers[2], .5f);
	TestTrue(TEXT("A shortened mix bounds the view and region, retiring the old stream"),
		!Mix.HasSession() && Mix.LoopStart() == .5f && Mix.LoopEnd() == Mix.TimelineSeconds() &&
		Mix.ViewStart() + Mix.VisibleSeconds() <= Mix.TimelineSeconds() + .00001f);
	TestTrue(TEXT("Reload resets the view and range"), Mix.Load(Mix.GetAsset()) && !Mix.LoopRegion().IsSet() &&
		Mix.Zoom() == 1.f && Mix.ViewStart() == 0.f && !Mix.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixScrubTest, "SonyGamepadFeatures.Editor.MixScrub",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixScrubTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), PrepareTransport(Mix))) { return false; }
	const auto Hit = Mix.Layers[0], Loop = Mix.Layers[1], Late = Mix.Layers[2];
	Mix.SetHardware(true);
	Mix.Scrub(1000.f);
	TestTrue(TEXT("Silent controller scrub clamps to the end and submits nothing"), !Mix.HasSession() &&
		Mix.ShowingSelection() && Mix.SelectedSeconds() == Mix.TimelineSeconds() && !Mix.CanPlaySelection() &&
		Mix.PlayFromSelection() == ESonyPadResult::InvalidArgument && !Mix.Plot.Peak[0] && !Mix.Plot.Peak[2]);
	Mix.Scrub(-10.f);
	TestTrue(TEXT("Dragging back revives finished sources in the local graph"), Mix.SelectedSeconds() == 0.f &&
		Mix.Plot.DurationMs == 250.f && Mix.Plot.Peak[0] == .5f && !Mix.Plot.Peak[2] && !Hit->Playing());
	Mix.Scrub(.6875f);
	TestTrue(TEXT("Only a fading speaker remains"), Mix.CanPlaySelection() && Mix.SpeakerAtSelection() &&
		!Mix.Plot.Peak[0] && FMath::IsNearlyEqual(Mix.Plot.Peak[2], .125f, .0001f));
	Mix.EndScrub();
	Mix.SetHardware(false);
	if (!TestTrue(TEXT("Start within the speaker tail"), Mix.PlayFromSelection() == ESonyPadResult::Pending &&
		Mix.SpeakerPlaying() && Mix.SpeakerProgress == .5f && !Hit->Playing() && !Loop->Playing() && !Late->Playing()))
	{
		return false;
	}
	Mix.Tick(.0625);
	TestFalse(TEXT("The original end is preserved"), Mix.HasSession());
	Mix.Scrub(.3125f);
	Mix.EndScrub();
	if (!TestTrue(TEXT("Start in the second pass"), Mix.PlayFromSelection() == ESonyPadResult::Pending)) { return false; }
	TestTrue(TEXT("No replay of expired hits, no early starts, sample-accurate cursors on both tracks"),
		!Hit->Playing() && Loop->Live.Progress == .5f && Mix.SpeakerProgress == .5f &&
		Loop->Live.Timeline.Frame == 15000 && Mix.SpeakerPosition.Frame == 15000 &&
		Late->Live.Timeline.Waiting() && Late->Live.Timeline.Start - Late->Live.Timeline.Frame == 9000);
	Mix.Tick(1. / Grips::SampleRate);
	TestTrue(TEXT("First output samples continue the authored ramps"), FMath::IsNearlyEqual(Mix.Plot.Peak[0], .375f, .0001f) &&
		FMath::IsNearlyEqual(Mix.Plot.Peak[2], .125f, .0001f) && Mix.SpeakerPosition.Frame == 15001);
	Mix.Scrub(.125f);
	TestTrue(TEXT("Scrubbing during play stops all output and does not edit the asset"), !Mix.HasSession() &&
		!Mix.HasEdits() && !Mix.HasConflict() && Mix.PositionSeconds() == .125f && Mix.ShowingSelection());
	TestTrue(TEXT("At the exact boundary the next clip starts and the cue is still waiting"),
		Mix.PlayFromSelection() == ESonyPadResult::Pending && !Hit->Playing() && Loop->Playing() &&
		!Loop->Live.Timeline.Waiting() && Loop->Live.Progress == 0.f && Mix.SpeakerPosition.Waiting());
	TestTrue(TEXT("Play All still starts at zero without losing the marker"), Mix.Play() == ESonyPadResult::Pending &&
		Hit->Playing() && Mix.PositionSeconds() == 0.f && Mix.SelectedSeconds() == .125f);
	TestTrue(TEXT("Reload clears the marker"), Mix.Load(Mix.GetAsset()) && !Mix.HasSession() &&
		Mix.SelectedSeconds() == 0.f && !Mix.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixPauseTest, "SonyGamepadFeatures.Editor.MixPause",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixPauseTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), PrepareTransport(Mix))) { return false; }
	const auto Loop = Mix.Layers[1], Late = Mix.Layers[2];
	Mix.Scrub(.25f);
	if (!TestTrue(TEXT("Paired playback"), Mix.PlayFromSelection() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.0625);
	const auto Id = Loop->Live.Handle;
	const auto Peak = Mix.Plot.Peak[0];
	Mix.Pause();
	Mix.Tick(10.);
	TestTrue(TEXT("Pause freezes the active loop, pending row, cue, clock and plot"),
		!Mix.Running() && Mix.Paused() && Mix.PositionSeconds() == .3125f && Loop->Live.Timeline.Frame == 15000 &&
		Late->Live.Timeline.Frame == 15000 && Mix.SpeakerPosition.Frame == 15000 && Mix.Plot.Peak[0] == Peak &&
		!Mix.HasEdits() && Mix.Play(&*Loop) == ESonyPadResult::Busy);
	Mix.StopLayer(*Late);
	TestTrue(TEXT("Resume keeps the same voices"), Mix.Resume() == ESonyPadResult::Pending && Mix.Running() &&
		!Mix.Paused() && Loop->Live.Handle == Id && !Late->Playing() && Mix.SelectedSeconds() == .25f);
	Mix.Tick(.0625);
	TestTrue(TEXT("No time spent paused was consumed"), Loop->Live.Timeline.Frame == 18000 &&
		Mix.SpeakerPosition.Frame == 18000 && !Late->Playing() && Mix.PositionSeconds() == .375f);
	TestTrue(TEXT("Independent row restart"), Mix.Play(&*Late) == ESonyPadResult::Pending);
	Mix.Tick(.0625);
	Mix.Pause();
	Mix.Tick(.25);
	TestTrue(TEXT("Independent clocks stay independent"), Mix.Resume() == ESonyPadResult::Pending &&
		Loop->Live.Timeline.Frame == 21000 && Late->Live.Timeline.Frame == 3000 && Mix.SpeakerPosition.Frame == 21000);
	Mix.Pause();
	Mix.Scrub(.125f);
	TestTrue(TEXT("Scrubbing cancels the frozen session and requires explicit playback"), !Mix.HasSession() &&
		!Mix.Paused() && Mix.Resume() == ESonyPadResult::StaleHandle && Mix.PositionSeconds() == .125f);
	TestTrue(TEXT("Start one grip"), Mix.Play(&*Loop) == ESonyPadResult::Pending && !Mix.SpeakerPlaying());
	Mix.Pause();
	Mix.Stop();
	TestTrue(TEXT("Stop cancels resume and retains the start marker"), !Mix.Paused() && !Mix.HasSession() &&
		Mix.SelectedSeconds() == .125f && Mix.Resume() == ESonyPadResult::StaleHandle);
	Mix.Scrub(.375f);
	TestTrue(TEXT("Start before changing paused timing"), Mix.PlayFromSelection() == ESonyPadResult::Pending);
	Mix.Pause();
	Mix.SetStart(&*Late, .625f);
	Loop->Timing.DurationSeconds = .125f;
	Mix.Update();
	Mix.Speaker.Timing.DurationSeconds = .0625f;
	Mix.UpdateSpeaker();
	TestTrue(TEXT("Paused edits move queued clips and expire trimmed tracks before resuming"),
		Mix.Paused() && !Loop->Playing() && !Mix.SpeakerPlaying() && Late->Live.Timeline.Start == 30000 &&
		Late->Live.Timeline.Frame == 18000 && Mix.Resume() == ESonyPadResult::Pending);
	TestTrue(TEXT("Play after stop"), Mix.Play() == ESonyPadResult::Pending);
	Mix.Pause();
	Mix.SetHardware(true);
	TestTrue(TEXT("Changing output cannot resume an old session"), !Mix.HasSession() && !Mix.Paused() &&
		Mix.Resume() == ESonyPadResult::StaleHandle);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixLongSeekTest, "SonyGamepadFeatures.Editor.MixLongSeek",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixLongSeekTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Transport fixture"), PrepareTransport(Mix))) { return false; }
	const auto Loop = Mix.Layers[1];
	Loop->Timing.DurationSeconds = 0.f;
	Mix.SetStart(&*Mix.Layers[2], 60.f);
	Mix.Scrub(59.9375f);
	TestTrue(TEXT("Skip the expired speaker and wrap the continuous grip hundreds of times"),
		!Mix.SpeakerAtSelection() && Mix.PlayFromSelection() == ESonyPadResult::Pending && !Mix.SpeakerPlaying() &&
		Loop->Live.Progress == .5f && Mix.Layers[2]->Live.Timeline.Waiting() && Mix.PositionSeconds() == 59.9375f);
	Mix.Tick(.0625);
	TestTrue(TEXT("The late row starts at the original deadline"), !Mix.Layers[2]->Live.Timeline.Waiting() &&
		Mix.Layers[2]->Live.Progress == 0.f && Mix.PositionSeconds() == 60.f);
	Mix.Stop();
	Mix.SetStart(&*Mix.Layers[2], .5f);
	TestTrue(TEXT("Shortening the timeline bounds the marker"), Mix.SelectedSeconds() == Mix.TimelineSeconds());
	Mix.Clear();
	TestTrue(TEXT("Clearing layers clears the marker"), Mix.SelectedSeconds() == 0.f && !Mix.CanPlaySelection());
	return true;
}
}
#endif
