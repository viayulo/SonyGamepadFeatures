#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadMixerPreview.h"

#include "Factories/DataAssetFactory.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyPadHapticMix.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixTimelineTest, "SonyGamepadFeatures.Editor.MixTimeline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixTimelineTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FSonyPadHapticSettings Draft;
	Draft.Source = ESonyPadHapticSource::Wave;
	Draft.Strength = 1.f;
	Draft.GripSamples.Init(.5f, 12000);
	Draft.SpeakerSamples.Init(.25f, 6000);
	if (!TestTrue(TEXT("Three grip layers and an independent speaker track"), Mix.Load(Asset) &&
		Mix.Add(Draft, TEXT("Hit")) && Mix.Add(Draft, TEXT("Bed")) && Mix.Add(Draft, TEXT("Echo")) &&
		Mix.UseSpeaker(Draft))) { return false; }
	Mix.Layers[0]->Timing.DurationSeconds = .0625f;
	Mix.Layers[1]->bLoop = true;
	Mix.Layers[1]->Timing.DurationSeconds = .375f;
	Mix.Layers[1]->Timing.FadeInSeconds = .125f;
	Mix.Layers[1]->Timing.FadeOutSeconds = .25f;
	Mix.Speaker.bLoop = true;
	Mix.Speaker.Timing.StartDelaySeconds = .25f;
	Mix.Speaker.Timing.DurationSeconds = .5f;
	Mix.Speaker.Timing.FadeInSeconds = .0625f;
	Mix.Speaker.Timing.FadeOutSeconds = .125f;
	TestTrue(TEXT("Sequence uses the trimmed hit and three loop passes, preserving the cue"),
		Mix.Arrange(true) && Mix.Layers[1]->Timing.StartDelaySeconds == .0625f &&
		Mix.Layers[2]->Timing.StartDelaySeconds == .4375f && Mix.Speaker.Timing.StartDelaySeconds == .25f &&
		Mix.TimelineSeconds() >= .75f && Mix.HasEdits() && Mix.ApplyChanges() && !Mix.HasEdits());
	TArray<uint8> Bytes;
	FObjectWriter Writer{Asset, Bytes};
	auto* Copy = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FObjectReader Reader{Copy, Bytes};
	if (!TestTrue(TEXT("Saved timing round trip"), !Writer.IsError() && !Reader.IsError() &&
		Asset->Layers == Copy->Layers && Asset->Speaker == Copy->Speaker && Mix.Load(Copy) &&
		Mix.Layers[1]->Timing == Asset->Layers[1].Timing && Mix.Speaker.Timing == Asset->Speaker.Timing &&
		!Mix.HasEdits() && Mix.Play() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.125);
	const auto Bed = Mix.Layers[1];
	const auto Echo = Mix.Layers[2];
	const auto Id = Bed->Live.Handle;
	TestTrue(TEXT("A finished hit, active loop and two pending tracks"), !Mix.Layers[0]->Playing() &&
		Bed->Live.Progress == .5f && Echo->Live.Timeline.Waiting() && Mix.SpeakerPosition.Waiting() && !Mix.Plot.Peak[2]);
	Mix.SetStart(&*Echo, .1875f);
	Mix.SetStart(&*Bed, .75f);
	Mix.Tick(.125);
	TestTrue(TEXT("Move a queued row while the playing row keeps its existing start"),
		Echo->Live.Progress == .5f && Bed->Live.Handle == Id && Bed->Live.Progress == .5f &&
		Bed->Live.Timeline.Start == 3000 && !Mix.SpeakerProgress && Mix.HasEdits());
	Mix.Tick(.125);
	TestTrue(TEXT("Speaker begins at the authored frame"), Mix.Plot.Peak[2] > 0.f &&
		Mix.SpeakerPosition.Frame == 18000 && !Echo->Playing());
	Mix.Tick(.25);
	TestTrue(TEXT("Timed loops finish independently"), Mix.SpeakerPlaying() && !Bed->Playing());
	Mix.Tick(.125);
	TestFalse(TEXT("The sequence ends after the last timed loop"), Mix.Running());
	TestTrue(TEXT("Restart adopts the new delay"), Mix.Play() == ESonyPadResult::Pending && Bed->Live.Timeline.Waiting());
	TestTrue(TEXT("Align stops and resets grip starts only"), Mix.Arrange(false) && !Mix.Running() &&
		!Bed->Timing.StartDelaySeconds && !Echo->Timing.StartDelaySeconds && Mix.Speaker.Timing.StartDelaySeconds == .25f);
	Bed->Timing.DurationSeconds = 0.f;
	TestTrue(TEXT("An unbounded loop occupies one pass when sequencing"),
		Mix.Arrange(true) && Echo->Timing.StartDelaySeconds == .1875f);
	Bed->Timing.DurationSeconds = 60.f;
	TestTrue(TEXT("An overlong sequence never partially changes starts"),
		!Mix.Arrange(true) && Echo->Timing.StartDelaySeconds == .1875f);
	Copy->Speaker.Timing.FadeInSeconds = .5f;
	TestTrue(TEXT("External timing changes are protected"), Mix.HasConflict() && !Mix.ApplyChanges());
	TestTrue(TEXT("Reload clean, then change only speaker timing"), Mix.Load(Copy) && !Mix.HasEdits());
	Mix.SetStart(nullptr, .125f);
	TestTrue(TEXT("Timing alone marks the draft dirty"), Mix.HasEdits() && Mix.ApplyChanges() &&
		Copy->Speaker.Timing.StartDelaySeconds == .125f && !Mix.HasEdits());
	Asset->Layers[1].Timing.StartDelaySeconds = 61.f;
	FDataValidationContext Context;
	TestTrue(TEXT("Reject malformed asset without replacing the working mix"),
		Asset->IsDataValid(Context) == EDataValidationResult::Invalid && !Mix.Load(Asset) && Mix.GetAsset() == Copy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixSpeakerAssetTest, "SonyGamepadFeatures.Editor.MixSpeaker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixSpeakerAssetTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FSonyPadHapticSettings Draft;
	Draft.Source = ESonyPadHapticSource::Wave;
	Draft.GripSamples = {.5f, -.25f};
	Draft.Strength = 1.f;
	Draft.SpeakerSamples.Init(.5f, 4800);
	Draft.SpeakerFileName = TEXT("Click.wav");
	Draft.GripLoop.EndFrame = 1;
	Draft.SpeakerLoop.EndFrame = 4800;
	Draft.SpeakerVolume = .25f;
	if (!TestTrue(TEXT("Only explicit draft copy adds a speaker cue"),
		Mix.Load(Asset) && Mix.Add(Draft, TEXT("Loop")) && Mix.Speaker.Samples.IsEmpty() &&
		Mix.UseSpeaker(Draft))) { return false; }
	Mix.Layers[0]->bLoop = true;
	Mix.Speaker.bLoop = true;
	Draft.SpeakerSamples.Reset();
	TestTrue(TEXT("Independent source and controls"), Mix.HasEdits() && Asset->Speaker.Samples.IsEmpty() &&
		!Mix.UseSpeaker(Draft) && Mix.Speaker.Samples.Num() == 4800 && Mix.ApplyChanges() && !Mix.HasEdits() &&
		Asset->Speaker.Volume == .25f && Asset->Speaker.bLoop && Asset->Layers[0].Grip.SpeakerSamples.IsEmpty() &&
		Asset->Speaker.WaveLoop == Draft.SpeakerLoop && Asset->Layers[0].Grip.GripLoop == Draft.GripLoop);
	TArray<uint8> Data;
	FObjectWriter Writer{Asset, Data};
	auto* Copy = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FObjectReader Reader{Copy, Data};
	if (!TestTrue(TEXT("Reload embedded mono without the WAV or source asset"),
		!Reader.IsError() && !Writer.IsError() && Asset->Speaker == Copy->Speaker && Copy->IsMixValid() &&
		Copy->Layers[0].Grip.GripLoop == Draft.GripLoop &&
		Mix.Load(Copy) && !Mix.Running() && !Mix.HasEdits() && Mix.Play() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.05);
	TestTrue(TEXT("Preview all three lanes and apply volume exactly once"), Mix.Plot.Peak[0] == .5f &&
		Mix.Plot.Peak[1] == .25f && Mix.Plot.Peak[2] == .125f && Mix.SpeakerProgress == .5f);
	Mix.Speaker.Volume = .5f;
	Mix.UpdateSpeaker();
	Mix.Tick(.025);
	TestTrue(TEXT("Live volume ramp without restart"), Mix.HasEdits() && Mix.Plot.Peak[2] == .25f &&
		Mix.SpeakerProgress == .75f && Copy->Speaker.Volume == .25f);
	Mix.Speaker.bMute = true;
	Mix.UpdateSpeaker();
	Mix.Tick(.05);
	Mix.Tick(.25);
	TestTrue(TEXT("Live mute keeps time and grips running"), Mix.SpeakerPlaying() && !Mix.Plot.Peak[2] &&
		Mix.SpeakerProgress == .75f && Mix.Plot.Peak[0] == .5f);
	Mix.Speaker.bMute = false;
	Mix.UpdateSpeaker();
	Mix.bSpeakerSolo = true;
	Mix.Update();
	Mix.Tick(.05);
	Mix.Tick(.25);
	TestTrue(TEXT("Speaker solo silences only the preview grips"), !Mix.Plot.Peak[0] && Mix.Plot.Peak[2] == .25f &&
		!Mix.Layers[0]->bMute && !Mix.Layers[0]->bSolo);
	Mix.Speaker.bLoop = false;
	Mix.UpdateSpeaker();
	Mix.Tick(.05);
	TestTrue(TEXT("Finish the current pass and release solo"), !Mix.SpeakerPlaying() && !Mix.bSpeakerSolo && Mix.Running());
	Mix.Tick(.05);
	TestTrue(TEXT("Grips continue and the short cue stays visible"), Mix.Plot.Peak[0] == .5f && Mix.Plot.Peak[2] == .25f);
	Mix.Tick(.25);
	TestTrue(TEXT("The cue scrolls out of the history"), Mix.Plot.Peak[0] == .5f && !Mix.Plot.Peak[2]);
	Mix.Layers[0]->bLoop = false;
	Mix.Speaker.bLoop = true;
	TestTrue(TEXT("Restart together"), Mix.Play() == ESonyPadResult::Pending);
	Mix.Tick(.025);
	TestTrue(TEXT("A longer speaker outlives the grip hit"), Mix.SpeakerPlaying() && !Mix.Layers[0]->Playing() &&
		Mix.Play(&*Mix.Layers[0]) == ESonyPadResult::Pending);
	Mix.Tick(.025);
	TestTrue(TEXT("Restarting a row leaves the cue in time"), Mix.SpeakerProgress == .5f);
	Mix.StopSpeaker();
	TestTrue(TEXT("Last voice stopped"), !Mix.Running());
	TestTrue(TEXT("Playing a single row never starts the cue"), Mix.Play(&*Mix.Layers[0]) == ESonyPadResult::Pending &&
		!Mix.SpeakerPlaying());
	Mix.Tick(.025);
	TestTrue(TEXT("A fresh grip-only preview has no stale speaker history"), Mix.Plot.Trace[2].IsEmpty());
	Mix.Speaker.bMute = true;
	TestTrue(TEXT("Mute is saved and skips the cue on start"), Mix.ApplyChanges() && Copy->Speaker.bMute &&
		Mix.Play() == ESonyPadResult::Pending && !Mix.SpeakerPlaying());
	Mix.RemoveSpeaker();
	Copy->Speaker.Volume = .7f;
	TestTrue(TEXT("External speaker edits prevent an overwrite"), Mix.HasEdits() && Mix.HasConflict() &&
		!Mix.ApplyChanges() && Mix.Load(Copy) && !Mix.HasEdits());
	Asset->Speaker.Samples[0] = 2.f;
	FDataValidationContext Context;
	TestTrue(TEXT("Invalid speaker data leaves the draft intact"), !Asset->IsMixValid() &&
		Asset->IsDataValid(Context) == EDataValidationResult::Invalid && Context.GetNumErrors() == 1 &&
		!Mix.Load(Asset) && Mix.GetAsset() == Copy && Mix.Speaker == Copy->Speaker);
	Mix.Clear();
	TestTrue(TEXT("Clear Layers preserves the cue, New clears it"), Mix.Speaker == Copy->Speaker &&
		Mix.Load(nullptr) && Mix.Speaker.Samples.IsEmpty() && !Mix.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHapticMixAssetTest, "SonyGamepadFeatures.Editor.MixAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHapticMixAssetTest::RunTest(const FString&)
{
	auto* Factory = NewObject<UDataAssetFactory>();
	Factory->DataAssetClass = USonyPadHapticMix::StaticClass();
	auto* Asset = Cast<USonyPadHapticMix>(Factory->FactoryCreateNew(USonyPadHapticMix::StaticClass(),
		GetTransientPackage(), NAME_None, RF_Transient, nullptr, nullptr));
	if (!TestNotNull(TEXT("Create with the standard Data Asset factory"), Asset)) { return false; }

	FMixerPreview Mix;
	TestTrue(TEXT("An empty asset is editable but cannot be saved or played"), Mix.Load(Asset) &&
		!Mix.HasEdits() && !Mix.ApplyChanges() && !Asset->IsMixValid());
	FSonyPadHapticSettings Input;
	Input.Preset = ESonyPadGripPreset::Wind;
	Input.Seed = 492;
	Input.Strength = .2f;
	Input.Pan = -.6f;
	Input.GripSamples = {.7f, -.8f, .3f, .1f};
	Input.GripFileName = TEXT("Impact.wav");
	Input.SpeakerSamples = {.4f};
	Input.SpeakerFileName = TEXT("Speaker.wav");
	if (!TestTrue(TEXT("Preset snapshot"), Mix.Add(Input, TEXT("Gust")))) { return false; }
	Input.Source = ESonyPadHapticSource::Pulse;
	Input.FrequencyHz = 85.f;
	Input.Duration = .13f;
	Input.Decay = .44f;
	if (!TestTrue(TEXT("Pulse snapshot"), Mix.Add(Input, TEXT("Pulse")))) { return false; }
	Input.Source = ESonyPadHapticSource::Wave;
	if (!TestTrue(TEXT("WAV snapshot"), Mix.Add(Input, TEXT("Impact")))) { return false; }
	Mix.Layers[0]->bLoop = Mix.Layers[0]->bSolo = true;
	Mix.Layers[1]->bMute = true;
	Mix.Layers[2]->bSolo = true;
	Mix.Layers[2]->Priority = 5;
	Mix.Layers[2]->Grip.Pan = .75f;
	Mix.Layers[2]->Grip.Strength = .61f;
	TestTrue(TEXT("Changes are isolated until explicit apply"), Mix.HasEdits() && Asset->Layers.IsEmpty());
	if (!TestTrue(TEXT("Apply the working copy"), Mix.ApplyChanges() && !Mix.HasEdits() && !Mix.HasConflict() &&
		Asset->Layers.Num() == 3 && Asset->IsMixValid())) { return false; }
	const auto& Wind = Asset->Layers[0];
	const auto& Pulse = Asset->Layers[1];
	const auto& Impact = Asset->Layers[2];
	TestTrue(TEXT("Retain generation parameters without unused audio"), Wind.Grip.Seed == 492 &&
		Wind.Grip.Preset == ESonyPadGripPreset::Wind && Wind.Grip.GripSamples.IsEmpty() && Wind.bSolo && Wind.bLoop &&
		Pulse.Grip.Source == ESonyPadHapticSource::Pulse && Pulse.Grip.FrequencyHz == 85.f && Pulse.Grip.Decay == .44f &&
		Pulse.Grip.Duration == .13f && Pulse.bMute && Pulse.Grip.GripSamples.IsEmpty());
	TestTrue(TEXT("Save the unscaled WAV once, with independent mix controls and no speaker"), Impact.Name == TEXT("Impact") &&
		Impact.Grip.GripSamples == Input.GripSamples && Impact.Grip.GripFileName == Input.GripFileName &&
		Impact.Grip.Strength == .61f && Impact.Grip.Pan == .75f && Impact.Priority == 5 && Impact.bSolo &&
		!Asset->Layers.ContainsByPredicate([](const auto& Row)
		{
			return !Row.Grip.SpeakerFileName.IsEmpty() || !Row.Grip.SpeakerSamples.IsEmpty();
		}));

	TArray<uint8> Data;
	FObjectWriter Writer{Asset, Data};
	auto* Copy = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FObjectReader Reader{Copy, Data};
	if (!TestTrue(TEXT("Reflected serialization retains every row"), !Writer.IsError() && !Reader.IsError() &&
		Copy->Layers == Asset->Layers)) { return false; }
	TestTrue(TEXT("Visual preview before reload"), Mix.Play() == ESonyPadResult::Pending);
	Mix.Tick(.125);
	const FGripPlot Before = Mix.Plot;
	TestTrue(TEXT("Loading stops old playback and starts nothing"), Mix.Load(Copy) && Mix.GetAsset() == Copy &&
		!Mix.Running() && !Mix.HasEdits() && Mix.Plot.DurationMs == 0.f && Mix.Play() == ESonyPadResult::Pending);
	Mix.Tick(.125);
	TestTrue(TEXT("Same stereo output after reload"), Before.Peak[0] > 0.f &&
		Mix.Plot.Trace[0] == Before.Trace[0] && Mix.Plot.Trace[1] == Before.Trace[1]);

	Mix.Layers[0]->Grip.Strength = .4f;
	Copy->Layers[0].Grip.Strength = .7f;
	TestTrue(TEXT("External changes block overwrite"), Mix.HasEdits() && Mix.HasConflict() &&
		!Mix.ApplyChanges() && Copy->Layers[0].Grip.Strength == .7f);
	Asset->Layers[2].Grip.GripSamples.Pop();
	FDataValidationContext Context;
	TestTrue(TEXT("Invalid WAV is reported and a failed load preserves the draft"),
		Asset->IsDataValid(Context) == EDataValidationResult::Invalid && Context.GetNumErrors() == 1 &&
		!Mix.Load(Asset) && Mix.GetAsset() == Copy && Mix.Layers.Num() == 3 && Mix.Layers[0]->Grip.Strength == .4f);
	TestTrue(TEXT("Reload adopts external edits"), Mix.Load(Copy) && !Mix.HasEdits() && !Mix.HasConflict() &&
		Mix.Layers[0]->Grip.Strength == .7f);
	TestTrue(TEXT("New detaches and resets the mixer"), Mix.Load(nullptr) && !Mix.GetAsset() && Mix.Layers.IsEmpty() &&
		!Mix.HasEdits() && Copy->Layers.Num() == 3);
	return true;
}
}
#endif
