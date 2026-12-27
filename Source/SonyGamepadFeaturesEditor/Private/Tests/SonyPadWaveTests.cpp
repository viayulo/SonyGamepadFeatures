#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadWaveImport.h"

#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SonyPadHapticDraft.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixerPreview.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

namespace SonyPad::Tests
{
namespace
{
template <typename T>
void Put(TArray<uint8>& Bytes, int32 Offset, T Value)
{
	FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(T));
}

[[nodiscard]] TArray<uint8> Wave(int32 Rate, int32 Channels, int32 Bits, int32 Frames, bool bFloat = false)
{
	const int32 Align = Channels * Bits / 8;
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(44 + Frames * Align);
	FMemory::Memcpy(Bytes.GetData(), "RIFF", 4);
	Put(Bytes, 4, Bytes.Num() - 8);
	FMemory::Memcpy(Bytes.GetData() + 8, "WAVEfmt ", 8);
	Put(Bytes, 16, 16);
	Put<uint16>(Bytes, 20, bFloat ? 3 : 1);
	Put<uint16>(Bytes, 22, static_cast<uint16>(Channels));
	Put(Bytes, 24, Rate);
	Put(Bytes, 28, Rate * Align);
	Put<uint16>(Bytes, 32, static_cast<uint16>(Align));
	Put<uint16>(Bytes, 34, static_cast<uint16>(Bits));
	FMemory::Memcpy(Bytes.GetData() + 36, "data", 4);
	Put(Bytes, 40, Frames * Align);
	return Bytes;
}

void AddLoop(TArray<uint8>& File, uint32 First, uint32 Last, uint32 Type = 0)
{
	const int32 Pos = File.AddZeroed(68);
	FMemory::Memcpy(File.GetData() + Pos, "smpl", 4);
	Put(File, Pos + 4, 60);
	Put(File, Pos + 36, 1);
	Put(File, Pos + 48, Type);
	Put(File, Pos + 52, First);
	Put(File, Pos + 56, Last);
	Put(File, 4, File.Num() - 8);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaveRangeTest, "SonyGamepadFeatures.Editor.WaveRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWaveRangeTest::RunTest(const FString&)
{
	FHapticDraft Draft;
	auto File = Wave(48000, 2, 16, 240);
	Put(File, 4, File.Num() - 4);
	const auto Import = [&]() { return Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Pad.wav")); };
	TestTrue(TEXT("Known four-byte RIFF discrepancy recovers with a warning"),
		Import() && Draft.Message.Contains(TEXT("RIFF")) && Draft.Samples.Num() == 480);
	Put(File, 4, File.Num() - 6);
	TestFalse(TEXT("Other RIFF mismatches are invalid"), Import());
	Put(File, 4, File.Num() - 4);
	Put(File, 40, 964);
	TestFalse(TEXT("The PCM itself cannot be four bytes short"), Import());
	File = Wave(48000, 1, 16, 240);
	Put(File, 4, File.Num() - 4);
	TestFalse(TEXT("No general override for malformed mono WAVs"), Import());
	File = Wave(24000, 1, 16, 2400);
	AddLoop(File, 480, 1439);
	TestTrue(TEXT("Inclusive smpl bounds converted to exclusive 48 kHz frames"),
		Import() && Draft.Settings.GripLoop.StartFrame == 960 && Draft.Settings.GripLoop.EndFrame == 2880);
	TestTrue(TEXT("Trim before conversion rebases markers"),
		Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Pad.wav"), {.01f, .06f}) &&
		Draft.Settings.GripLoop.StartFrame == 480 && Draft.Settings.GripLoop.EndFrame == 2400 &&
		FMath::Abs(Draft.Samples.Num() / 2 - 2880) <= 1);
	const auto Saved = Draft.Settings;
	TestTrue(TEXT("Empty range preserves audio and markers"),
		!Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Pad.wav"), {.2f, 0.f}) && Saved == Draft.Settings);
	const auto MissingLoop = NSLOCTEXT("SonyPadTester", "MissingForwardLoop", "No complete forward loop in the imported range.");
	const auto DiscardedLoop = [&]() { return !Draft.Settings.GripLoop.IsSet() && Draft.Message.Contains(MissingLoop.ToString()); };
	TestTrue(TEXT("Partial markers discarded with a warning"),
		Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Pad.wav"), {.04f, 0.f}) && DiscardedLoop());
	for (const uint32 Type : {0u, 1u, 2u})
	{
		File = Wave(48000, 2, 16, 240);
		AddLoop(File, 12, Type == 0 ? MAX_uint32 : 140, Type);
		TestTrue(TEXT("Out-of-bounds or unsupported loop cannot escape the clip"),
			Import() && DiscardedLoop());
	}
	Put<uint32>(File, File.Num() - 32, MAX_uint32);
	TestTrue(TEXT("Untrusted smpl count bounded by chunk size"), Import() &&
		!Draft.Settings.GripLoop.IsSet() && Draft.Message.Contains(TEXT("smpl")));
	File = Wave(48000, 2, 16, 60 * 48000 + 1);
	TestFalse(TEXT("Explicit trim required above sixty seconds"), Import());
	Put<int16>(File, 48, 16384);
	TestTrue(TEXT("Trim a complete minute and preserve the chosen first frame"),
		Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Long.wav"), {1.f / 48000, 60.f}) &&
		Draft.Samples.Num() == 60 * 96000 && Draft.Settings.GripSamples[0] == .5f &&
		Draft.Plot.DurationMs == 60000.f && Draft.Settings.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWavePairTest, "SonyGamepadFeatures.Editor.WavePair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWavePairTest::RunTest(const FString&)
{
	const FString Stem = FPaths::CreateTempFilename(*FPaths::AutomationTransientDir(), TEXT("Pad."), TEXT(""));
	const FString Speaker = Stem + TEXT("_SE.wav");
	const FString Grip = Stem + TEXT("_Vibration.wav");
	ON_SCOPE_EXIT
	{
		(void)IFileManager::Get().Delete(*Speaker);
		(void)IFileManager::Get().Delete(*Grip);
	};
	auto Mono = Wave(48000, 1, 16, 4800);
	auto Stereo = Wave(48000, 2, 16, 7200);
	AddLoop(Mono, 0, 4799);
	AddLoop(Stereo, 1200, 5999);
	FHapticDraft Draft;
	auto* Asset = NewObject<USonyPadHapticEffect>(GetTransientPackage(), NAME_None, RF_Transient);
	Draft.Load(Asset);
	Draft.Settings.Strength = .25f;
	Draft.Settings.Pan = .5f;
	Draft.Settings.SpeakerVolume = .2f;
	const auto Before = Draft.Settings;
	if (!TestTrue(TEXT("Create temporary stereo WAV"), FFileHelper::SaveArrayToFile(Stereo, *Grip))) { return false; }
	TestTrue(TEXT("No partial edit on missing partner"), !Draft.ImportPair(Grip) &&
		Draft.Settings == Before && Draft.Message.Contains(TEXT("_SE.wav")));
	TestTrue(TEXT("No partial edit on invalid second track"),
		FFileHelper::SaveArrayToFile(TArray<uint8>{1, 2}, *Speaker) && !Draft.ImportPair(Speaker) && Draft.Settings == Before);
	if (!TestTrue(TEXT("Discover matching partner by either name"),
		FFileHelper::SaveArrayToFile(Mono, *Speaker) && Draft.ImportPair(Speaker) && Draft.ImportPair(Grip)))
	{
		AddError(Draft.Message);
		return false;
	}
	TestTrue(TEXT("Gains, unequal lengths, loop warnings and clean names preserved"),
		Draft.Message.Contains(TEXT("50.00 ms")) && Draft.Message.Contains(NSLOCTEXT("SonyPadTester",
			"IndependentTrackLoops", "Loop points differ. Each track repeats independently.").ToString()) &&
		Draft.Settings.Strength == .25f && Draft.Settings.Pan == .5f && Draft.Settings.SpeakerVolume == .2f &&
		Draft.Settings.GripFileName == FPaths::GetCleanFilename(Grip) &&
		Draft.Settings.SpeakerFileName == FPaths::GetCleanFilename(Speaker) &&
		Draft.Mono.Num() == 4800 && Draft.Samples.Num() == 14400 && Draft.ApplyChanges());
	Draft.ClearWave(EWaveTarget::Grips);
	Draft.ClearWave(EWaveTarget::Speaker);
	TestTrue(TEXT("Clear removes both markers"), !Draft.Settings.GripLoop.IsSet() && !Draft.Settings.SpeakerLoop.IsSet());
	Draft.Load(Asset);
	TestTrue(TEXT("Effect reload retains both markers"), Draft.Settings.GripLoop.StartFrame == 1200 &&
		Draft.Settings.GripLoop.EndFrame == 6000 && Draft.Settings.SpeakerLoop.EndFrame == 4800);
	FMixerPreview Mix;
	auto* Saved = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestTrue(TEXT("Pair is one reversible mixer edit"), Mix.Load(Saved) && Mix.ImportPair(Speaker) &&
		Mix.Layers.Num() == 1 && Mix.HistorySize() == 1 && Mix.Undo() && Mix.Layers.IsEmpty() &&
		Mix.Speaker.Samples.IsEmpty() && Mix.Redo() && Mix.Layers.Num() == 1)) { return false; }
	auto& Row = *Mix.Layers[0];
	TestTrue(TEXT("Each lane keeps only its own source and marker"), Row.Grip.GripLoop == Draft.Settings.GripLoop &&
		Row.Grip.SpeakerSamples.IsEmpty() && !Row.Grip.SpeakerLoop.IsSet() && Mix.Speaker.WaveLoop == Draft.Settings.SpeakerLoop &&
		!Row.bLoop && !Mix.Speaker.bLoop && Mix.SpanFrames(&Row) == 7200);
	Mix.SetLoop(&Row, true);
	Mix.SetLoop(nullptr, true);
	TestTrue(TEXT("Save and reload an aligned marked pair"), Mix.SpanFrames(&Row) == 6000 && Mix.ApplyChanges() &&
		Saved->IsMixValid() && Mix.Load(Saved) && Mix.Layers[0]->Grip.GripLoop == Draft.Settings.GripLoop &&
		Mix.Speaker.WaveLoop == Draft.Settings.SpeakerLoop && !Mix.HasEdits());
	if (!TestTrue(TEXT("Preview the restored mix"), Mix.Play() == ESonyPadResult::Pending)) { return false; }
	Mix.Tick(.15625);
	TestTrue(TEXT("After 7500 frames both loop cursors are at frame 2700"),
		Mix.Layers[0]->Live.Progress == .375f && Mix.SpeakerProgress == .5625f);
	Mix.Stop();
	TestTrue(TEXT("Failed pair leaves history and both sources alone"), !Mix.ImportPair(Grip, {.12f, .02f}) &&
		Mix.HistorySize() == 0 && !Mix.HasEdits() && Mix.Layers.Num() == 1 && Mix.Speaker.WaveLoop.EndFrame == 4800);
	TestTrue(TEXT("Marker-only speaker edit is undoable"), Mix.ImportSpeaker(Wave(48000, 1, 16, 4800), Speaker) &&
		!Mix.Speaker.WaveLoop.IsSet() && Mix.HasEdits() && Mix.Undo() && !Mix.HasEdits() && Mix.Speaker.WaveLoop.IsSet());

	// Optional read-only compatibility check with a local folder of authored pairs.
	FString Directory;
	if (FParse::Value(FCommandLine::Get(), TEXT("SonyPadWaveDir="), Directory))
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Directory / TEXT("*_Vibration.wav")), true, false);
		TestFalse(TEXT("Wave directory contains at least one pair"), Files.IsEmpty());
		for (const auto& File : Files)
		{
			if (!TestTrue(File, Draft.ImportPair(Directory / File) && Draft.Settings.IsValid()))
			{
				AddError(Draft.Message);
			}
			else
			{
				AddInfo(Draft.Message + WaveImport::LoopDescription(Draft.Settings.GripLoop) +
					WaveImport::LoopDescription(Draft.Settings.SpeakerLoop));
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaveImportTest, "SonyGamepadFeatures.Editor.WaveImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWaveImportTest::RunTest(const FString&)
{
	FHapticDraft Draft;
	auto* Asset = NewObject<USonyPadHapticEffect>(GetTransientPackage(), NAME_None, RF_Transient);
	Draft.Load(Asset);
	TArray<uint8> File = Wave(48000, 2, 24, 480);
	File[46] = 0x80;
	File[49] = 0x40;
	if (!TestTrue(TEXT("Import 24-bit L/R PCM"), Draft.ImportWave(EWaveTarget::Grips, File, FPaths::AutomationTransientDir() / TEXT("Hit.wav")) &&
		Draft.Settings.GripFileName == TEXT("Hit.wav") && Draft.Settings.Source == ESonyPadHapticSource::Wave &&
		Draft.Samples.Num() == 960 && Draft.Samples[0] == -.35f && Draft.Samples[1] == .175f))
	{
		return false;
	}
	TestTrue(TEXT("Previous source does not leak into signed samples"), Draft.Samples[2] == 0.f);
	TestTrue(TEXT("Stereo downmix uses both sides"), Draft.ImportWave(EWaveTarget::Speaker, File, TEXT("Stereo.wav")) &&
		Draft.Mono.Num() == 480 && Draft.Mono[0] == -.25f * Draft.Settings.SpeakerVolume);
	FMixerPreview Mixer;
	TestTrue(TEXT("Direct speaker import embeds mono without the source path or volume scaling"),
		Mixer.ImportSpeaker(File, FPaths::AutomationTransientDir() / TEXT("Click.wav")) && Mixer.Speaker.FileName == TEXT("Click.wav") &&
		Mixer.Speaker.Samples == Draft.Settings.SpeakerSamples && Mixer.HasEdits());
	TestTrue(TEXT("A failed import preserves the speaker cue"),
		!Mixer.ImportSpeaker({}, TEXT("Missing.wav")) && !Mixer.Message.IsEmpty() &&
		Mixer.Speaker.FileName == TEXT("Click.wav") && Mixer.Speaker.Samples == Draft.Settings.SpeakerSamples);
	File = Wave(44100, 1, 16, 4410);
	for (int32 I = 0; I < 4410; ++I)
	{
		Put(File, 44 + 2 * I, static_cast<int16>(16384 * FMath::Sin(UE_TWO_PI * I / 100.f)));
	}
	TestTrue(TEXT("44.1 kHz speaker resampled on a shared time axis"),
		Draft.ImportWave(EWaveTarget::Speaker, File, TEXT("Tick.wav")) &&
		FMath::Abs(Draft.Mono.Num() - 4800) <= 1 && FMath::IsNearlyEqual(Draft.Plot.DurationMs, 100.f, .03f) &&
		FMath::IsNearlyEqual(Draft.Plot.Peak[2], .075f, .002f) && Draft.Plot.Trace[0].Last() == 0.f);
	TestTrue(TEXT("Changes stay in the draft"), Asset->Settings.GripSamples.IsEmpty() && Draft.HasEdits());
	TestTrue(TEXT("Both tracks applied together"), Draft.ApplyChanges() && Asset->Settings == Draft.Settings);
	const auto Original = Draft.Settings;
	const auto OldTrace = Draft.Plot.Trace[2];
	for (const auto& Bad : {TArray<uint8>{1, 2}, Wave(48000, 1, 16, 0),
		Wave(48000, 3, 16, 16), Wave(0, 2, 16, 16), Wave(48000, 2, 16, 16, true)})
	{
		TestFalse(TEXT("Reject invalid formats and empty data"),
			Draft.ImportWave(EWaveTarget::Speaker, Bad, TEXT("Invalid.wav")));
	}
	Put<uint32>(File, 40, 0xffffffffu);
	TestFalse(TEXT("Oversized chunk"), Draft.ImportWave(EWaveTarget::Speaker, File, TEXT("Invalid.wav")));
	File = Wave(48000, 1, 32, 120, true);
	Put(File, 44, std::numeric_limits<float>::quiet_NaN());
	TestFalse(TEXT("Reject non-finite float"), Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Invalid.wav")));
	TestTrue(TEXT("Failure keeps samples, name, settings and plot intact"), !Draft.Message.IsEmpty() &&
		Draft.Settings == Original && Draft.Plot.Trace[2] == OldTrace && !Draft.HasEdits());
	Put(File, 44, .5f);
	TestTrue(TEXT("Float mono duplicates to both grips"), Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Mono.wav")) &&
		Draft.Samples.Num() == 240 && Draft.Samples[0] == .175f && Draft.Samples[1] == .175f);
	Draft.ClearWave(EWaveTarget::Grips);
	TestTrue(TEXT("Keep speaker with procedural grips"), Draft.Settings.Source == ESonyPadHapticSource::Preset &&
		!Draft.Samples.IsEmpty() && !Draft.Mono.IsEmpty() && Draft.Settings.GripSamples.IsEmpty());
	Draft.ClearWave(EWaveTarget::Speaker);
	TestTrue(TEXT("Remove optional track"), Draft.Mono.IsEmpty() && Draft.Plot.Trace[2].IsEmpty() &&
		Draft.Settings.SpeakerFileName.IsEmpty() && Draft.Settings.IsValid());
	for (int32 Channels : {4, 6})
	{
		File = Wave(48000, Channels, 16, 1);
		Put<int16>(File, 44, 8192);
		Put<int16>(File, 46, 16384);
		if (Channels == 6)
		{
			Put<int16>(File, 48, 32767);
			Put<int16>(File, 50, -32768);
		}
		Put<int16>(File, File.Num() - 4, -16384);
		Put<int16>(File, File.Num() - 2, 8192);
		TestTrue(TEXT("Quad and 5.1 route only the last pair to the grips"),
			Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Surround.wav")) &&
			Draft.Settings.GripSamples == TArray<float>{-.5f, .25f});
		TestTrue(TEXT("Speaker uses front L/R only, ignoring center, LFE and grips"),
			Draft.ImportWave(EWaveTarget::Speaker, File, TEXT("Surround.wav")) &&
			Draft.Settings.SpeakerSamples == TArray<float>{.375f});
	}
	return true;
}
}
#endif
