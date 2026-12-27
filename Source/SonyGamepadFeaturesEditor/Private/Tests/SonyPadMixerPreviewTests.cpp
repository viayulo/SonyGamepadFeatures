#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadMixerPreview.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyPadHapticEffect.h"

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixerVisualTest, "SonyGamepadFeatures.Editor.MixerVisual",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixerVisualTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	FSonyPadHapticSettings Source;
	Source.Source = ESonyPadHapticSource::Wave;
	Source.SpeakerSamples = {1.f};
	TestTrue(TEXT("Empty mix and missing wave are rejected"), Mix.Play() == ESonyPadResult::InvalidArgument &&
		!Mix.Add(Source, TEXT("Missing")) && !Mix.Running());
	Source.GripSamples.Init(1.f, 96000);
	Source.Pan = -1.f;
	Source.Strength = .25f;
	if (!TestTrue(TEXT("Add left"), Mix.Add(Source, TEXT("Left")))) { return false; }
	Source.Pan = 1.f;
	Source.Strength = .5f;
	if (!TestTrue(TEXT("Add right"), Mix.Add(Source, TEXT("Right")))) { return false; }
	const auto Left = Mix.Layers[0];
	const auto Right = Mix.Layers[1];
	Source.GripSamples.Reset();
	Left->bLoop = Right->bLoop = true;
	TestTrue(TEXT("Ready to edit without an active output"), !Mix.Running() && !Mix.Hardware() &&
		Left->Samples()[1] == 1.f && Right->Samples()[0] == 1.f);
	if (!TestTrue(TEXT("Play both"), Mix.Play() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.125);
	const auto LeftId = Left->Live.Handle;
	const auto RightId = Right->Live.Handle;
	TestTrue(TEXT("Independent source snapshots start in sync with authored strength and pan, no speaker"),
		Left->Playing() && Right->Playing() && LeftId != RightId && Left->Live.Progress == .125f &&
		Right->Live.Progress == .125f && Mix.Plot.DurationMs == 250.f && Mix.Plot.Trace[2].IsEmpty() &&
		Mix.Plot.Peak[0] == .25f && Mix.Plot.Peak[1] == .5f);
	Right->bSolo = true;
	Mix.Update();
	Mix.Tick(.05);
	Mix.Tick(.25);
	TestTrue(TEXT("Solo fades other layers without losing position"), Mix.Plot.Peak[0] == 0.f &&
		Mix.Plot.Peak[1] == .5f && Left->Live.Progress == Right->Live.Progress && Left->Live.Handle == LeftId);
	Right->bMute = true;
	Mix.Update();
	Mix.Tick(.05);
	Mix.Tick(.25);
	TestTrue(TEXT("Mute wins over solo, both playheads continue"), Mix.Plot.Peak[0] == 0.f && Mix.Plot.Peak[1] == 0.f &&
		Left->Playing() && Right->Playing());
	Mix.Remove(Right);
	Left->Grip.Pan = 1.f;
	Left->Grip.Strength = .75f;
	Mix.Update();
	Mix.Tick(.05);
	Mix.Tick(.25);
	TestTrue(TEXT("Removing a solo restores the other voice and pan can cross center"), !Right->Playing() &&
		Mix.Layers.Num() == 1 && Left->Live.Handle == LeftId && Mix.Plot.Peak[0] == 0.f && Mix.Plot.Peak[1] == .75f);
	Left->bLoop = false;
	Mix.Update();
	for (int32 Pass = 0; Pass < 4; ++Pass) { Mix.Tick(.25); }
	TestTrue(TEXT("Loop off finishes this pass and retains the final graph"), !Mix.Running() &&
		!Left->Playing() && Mix.Plot.Peak[1] == .75f);
	Mix.Clear();
	TestTrue(TEXT("Clear discards all rows and the graph"), Mix.Layers.IsEmpty() && Mix.Plot.DurationMs == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixerLayerTest, "SonyGamepadFeatures.Editor.MixerLayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixerLayerTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	FSonyPadHapticSettings Source;
	Source.Source = ESonyPadHapticSource::Pulse;
	Source.Duration = .2f;
	Source.Decay = 0.f;
	for (int32 Index = 0; Index < FGripMixer::MaxLayers; ++Index)
	{
		if (!TestTrue(TEXT("Add pulse"), Mix.Add(Source, TEXT("Pulse")))) { return false; }
		Mix.Layers.Last()->bLoop = true;
	}
	const auto A = Mix.Layers[0];
	const auto B = Mix.Layers[1];
	TestTrue(TEXT("Eight layers with no silent eviction"), Mix.Full() && !Mix.Add(Source, TEXT("Overflow")) &&
		Mix.Play(&*A) == ESonyPadResult::Pending && A->Playing() && !B->Playing());
	const auto Id = A->Live.Handle;
	Mix.Tick(.05);
	TestTrue(TEXT("Add live voice"), Mix.Play(&*B) == ESonyPadResult::Pending);
	Mix.Tick(.025);
	TestTrue(TEXT("Independent cursor and equal priorities"), A->Live.Progress == .375f && B->Live.Progress == .125f &&
		A->Live.Duck == 1.f && B->Live.Duck == 1.f);
	B->Priority = 1;
	Mix.Update();
	Mix.Tick(.025);
	TestTrue(TEXT("Live priority ducks without restarting"), A->Live.Duck < .4f && B->Live.Duck == 1.f &&
		A->Live.Progress == .5f && A->Live.Handle == Id);
	const auto OldB = B->Live.Handle;
	TestTrue(TEXT("Retrigger a single layer"), Mix.Play(&*B) == ESonyPadResult::Pending &&
		B->Live.Handle != OldB && B->Live.Progress == 0.f && A->Live.Handle == Id);
	Mix.StopLayer(*B);
	Mix.Tick(.05);
	TestTrue(TEXT("Stop a layer independently"), !B->Playing() && A->Live.Progress == .75f && A->Live.Duck == 1.f);
	TestTrue(TEXT("Restart all"), Mix.Play() == ESonyPadResult::Pending);
	Mix.Tick(.025);
	TestTrue(TEXT("All eight aligned with peak limiting"), A->Live.Handle != Id &&
		!Mix.Layers.ContainsByPredicate([](const auto& Row) { return !Row->Playing() || Row->Live.Progress != .125f; }) &&
		Mix.Plot.Peak[0] <= 1.f && Mix.Plot.Peak[1] <= 1.f);
	Mix.SetHardware(true);
	TestTrue(TEXT("Changing output stops instead of transferring any layer"), Mix.Hardware() && !Mix.Running() &&
		!Mix.Layers.ContainsByPredicate([](const auto& Row) { return Row->Playing(); }));
	Mix.SetHardware(false);
	TestTrue(TEXT("Return to visual mode waits for Play"), !Mix.Running() && Mix.Full());
	return true;
}
}
#endif
