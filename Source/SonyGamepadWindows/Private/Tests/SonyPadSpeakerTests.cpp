#if WITH_DEV_AUTOMATION_TESTS
#include "SonyPadSpeaker.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyPadBluetoothAudio.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHidReports.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadSbc.h"
#include "Tests/SonyPadAudioSink.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include <opus.h>
THIRD_PARTY_INCLUDES_END

namespace SonyPad::Tests
{
namespace
{
template<typename Predicate>
[[nodiscard]] bool WaitForAudio(Predicate Ready)
{
	const double Deadline = FPlatformTime::Seconds() + 2.;
	while (!Ready() && FPlatformTime::Seconds() < Deadline)
	{
		FPlatformProcess::SleepNoStats(.001f);
	}
	return Ready();
}

[[nodiscard]] bool EncodeGrips(TArray<float> Input, TArray<uint8>& Pcm)
{
	Bluetooth::FGripEncoder Encoder;
	if (!Encoder.Load(MoveTemp(Input), false))
	{
		return false;
	}
	Pcm.Reset();
	while (Encoder.HasFrames() && Pcm.Num() < 30000)
	{
		uint8 Block[Hid::GripPayloadSize];
		if (!Encoder.Read(Block))
		{
			return false;
		}
		Pcm.Append(Block, Hid::GripPayloadSize);
	}
	return !Encoder.HasFrames();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripConversionTest, "SonyGamepadFeatures.Windows.GripConversion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGripConversionTest::RunTest(const FString&)
{
	TArray<uint8> Pcm;
	TArray<float> Input{.5f};
	TestFalse(TEXT("Reject incomplete stereo pair"), EncodeGrips(Input, Pcm));
	Input.Add(-.5f);
	TestTrue(TEXT("One frame"), EncodeGrips(Input, Pcm) && Pcm.Num() == 64 && !Pcm[2]);
	Input.Reset();
	Input.AddZeroed(5 * 48000 * 2);
	TestTrue(TEXT("Five-second stereo duration"), EncodeGrips(Input, Pcm) && Pcm.Num() == 469 * 64);

	Input.Reset();
	for (int32 Frame = 0; Frame < 4801; ++Frame)
	{
		Input.Add(2.f);
		Input.Add(-2.f);
	}
	TestTrue(TEXT("Partial frame rounds up with signed saturation"), EncodeGrips(Input, Pcm) &&
		Pcm.Num() == 640 && Pcm[300] == 0x7f && Pcm[301] == 0x80 && Pcm[600] && Pcm[601] && !Pcm[602]);
	Input.Reset();
	for (int32 Frame = 0; Frame < 4800; ++Frame)
	{
		Input.Add(.5f * FMath::Sin(UE_TWO_PI * 150.f * Frame / 48000.f));
		Input.Add(.8f * FMath::Sin(UE_TWO_PI * 6150.f * Frame / 48000.f));
	}
	if (!TestTrue(TEXT("Downsample both channels"), EncodeGrips(Input, Pcm) && Pcm.Num() == 640))
	{
		return false;
	}
	int32 PeakLeft = 0;
	int32 PeakRight = 0;
	for (int32 I = 100; I < 500; I += 2)
	{
		PeakLeft = FMath::Max(PeakLeft, FMath::Abs(static_cast<int32>(static_cast<int8>(Pcm[I]))));
		PeakRight = FMath::Max(PeakRight, FMath::Abs(static_cast<int32>(static_cast<int8>(Pcm[I + 1]))));
	}
	TestTrue(TEXT("Preserve 150 Hz on left without aliasing 6150 Hz on right"), PeakLeft >= 62 && PeakLeft <= 65 && PeakRight <= 1);
	constexpr double Interval = double{Hid::GripFrames} / Hid::GripRate;
	TestTrue(TEXT("512 input frames per Bluetooth tick"), FMath::IsNearlyEqual(Interval * 48000., 512.));
	TestTrue(TEXT("Ordinary jitter does not drift"), FMath::IsNearlyEqual(Bluetooth::NextDeadline(1., 1.001, Interval), 1. + Interval));
	TestTrue(TEXT("Radio stalls do not cause catch-up bursts"), Bluetooth::NextDeadline(1., 2., Interval) >= 2. + Interval * .5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripStreamTest, "SonyGamepadFeatures.Windows.GripStream",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGripStreamTest::RunTest(const FString&)
{
	FAudioSink Sink;
	FBluetoothAudio Player;
	TArray<float> Wave;
	for (int32 I = 0; I < 513; ++I)
	{
		Wave.Add(.25f);
		Wave.Add(-.5f);
	}
	Sink.bSbc = true;
	TestFalse(TEXT("DS4 cannot play actuator frames"), Player.PlayGrips(Sink, Wave, false));
	Sink.bSbc = false;
	Sink.bSupportsGrips = false;
	TestFalse(TEXT("Require haptic report"), Player.PlayGrips(Sink, Wave, false));
	Sink.bSupportsGrips = true;
	Sink.bSupportsSpeaker = false;
	Sink.bHeadset = true;
	TestFalse(TEXT("No partial pair"), Player.PlayGrips(Sink, {Wave.GetData(), 1}, false));
	TestTrue(TEXT("No speaker report or open jack needed"), Player.PlayGrips(Sink, Wave, false));
	if (!TestTrue(TEXT("One shot completes"), WaitForAudio([&]() { return Player.GripsFinished(); })))
	{
		return false;
	}
	TestTrue(TEXT("No speaker activity"), !Player.GripsFailed() && !Sink.Arms && !Sink.Resets && Sink.Audio.IsEmpty());
	if (!TestTrue(TEXT("Two grip blocks plus silent release"), Sink.GripData.Num() == 3 * Hid::GripPayloadSize))
	{
		return false;
	}
	TestTrue(TEXT("Stereo signs"), Sink.GripData[32] > 0 && Sink.GripData[32] < 128 && Sink.GripData[33] > 128);
	bool bSilent = true;
	for (int32 I = 66; I < Sink.GripData.Num(); ++I)
	{
		bSilent &= !Sink.GripData[I];
	}
	TestTrue(TEXT("Final partial packet and release are zero padded"), bSilent);
	Sink.Packets = 0;
	Sink.GripData.Reset();
	Sink.GripOnly = 0;
	TestTrue(TEXT("Loop begins"), Player.PlayGrips(Sink, Wave, true));
	TestTrue(TEXT("Loop crosses a packet boundary"), WaitForAudio([&]() { return Sink.GripOnly.load() >= 4; }));
	Player.StopGrips();
	TestTrue(TEXT("Manual cancellation completes"), Player.GripsFinished() && !Player.GripsFailed());
	TArray<uint8> Expected;
	if (!TestTrue(TEXT("Reference waveform"), EncodeGrips(Wave, Expected) && Expected.Num() == 128))
	{
		return false;
	}
	bool bSeamless = true;
	for (int32 I = 0; I < Sink.GripData.Num(); ++I)
	{
		const bool bTail = I >= Sink.GripData.Num() - Hid::GripPayloadSize;
		bSeamless &= Sink.GripData[I] == (bTail ? 0 : Expected[I % 66]);
	}
	TestTrue(TEXT("Loop with no inter-packet gaps and silent stop"), bSeamless);
	Sink.Packets = 0;
	Sink.bReject = true;
	TestTrue(TEXT("Failed writes complete and report error"), Player.PlayGrips(Sink, Wave, true) &&
		WaitForAudio([&]() { return Player.GripsFinished(); }) && Player.GripsFailed());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixedGripStreamTest, "SonyGamepadFeatures.Windows.MixedGripStream",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMixedGripStreamTest::RunTest(const FString&)
{
	auto* Owner = GetTransientPackage();
	auto Mix = MakeShared<FGripMixer>();
	FGripLayerParams Params;
	Params.bLoop = true;
	FSonyPadGripLayerHandle Left, Right;
	TArray<float> Clip, Reference;
	for (int32 I = 0; I < 321; ++I)
	{
		Clip.Add(.35f * FMath::Sin(UE_TWO_PI * I / 321.f));
		Clip.Add(0.f);
	}
	for (int32 I = 0; I < 30; ++I) { Reference.Append(Clip); }
	TArray<uint8> Pcm;
	Bluetooth::FGripEncoder Encoder;
	if (!TestTrue(TEXT("Prepare continuous and pre-rendered versions"),
		EncodeGrips(MoveTemp(Reference), Pcm) && Mix->Add(Owner, TArray<float>{Clip}, Params, Left) ==
		ESonyPadResult::Pending && Encoder.LoadMix(Mix)))
	{
		return false;
	}
	uint8 Block[Hid::GripPayloadSize];
	for (int32 Packet = 0; Packet < 12; ++Packet)
	{
		if (!TestTrue(TEXT("Continuous filter supplies a complete report"), Encoder.HasFrames() && Encoder.Read(Block)))
		{
			return false;
		}
		for (int32 I = 0; I < Hid::GripPayloadSize; ++I)
		{
			if (Block[I] != Pcm[Packet * Hid::GripPayloadSize + I])
			{
				AddError(TEXT("Loop boundaries or resampler history differ from continuous PCM."));
				return false;
			}
		}
	}
	TestTrue(TEXT("Stop stream and flush filter"), Mix->Stop(Owner, Left, 0.f) == ESonyPadResult::Success);
	int32 Tail = 0;
	while (Encoder.HasFrames() && Tail++ < 10)
	{
		if (!TestTrue(TEXT("Tail packet"), Encoder.Read(Block))) { return false; }
	}
	TestFalse(TEXT("No endless silent stream"), Encoder.HasFrames());
	Mix = MakeShared<FGripMixer>();
	FAudioSink Sink;
	FBluetoothAudio Player;
	if (!TestTrue(TEXT("Radio worker starts the loop"), Mix->Add(Owner, MoveTemp(Clip), Params, Left)
		== ESonyPadResult::Pending && Player.PlayMix(Sink, Mix) &&
		WaitForAudio([&]() { return Sink.GripOnly.load() >= 3; })))
	{
		return false;
	}
	TArray<float> Mono;
	Mono.Init(.05f, 48000);
	TestTrue(TEXT("New layer and separate speaker join one session"),
		Mix->Add(Owner, {0.f, .4f}, Params, Right) == ESonyPadResult::Pending &&
		Player.PlaySpeaker(Sink, false, Mono) && WaitForAudio([&]() { return Sink.Combined.load() >= 4; }));
	TestTrue(TEXT("Stopping left keeps right playing"), Mix->Stop(Owner, Left, 0.f) == ESonyPadResult::Success &&
		Mix->IsPlaying(Owner, Right) && WaitForAudio([&]() { return Sink.Combined.load() >= 9; }));
	TestTrue(TEXT("Fade right then release independently"), Mix->Stop(Owner, Right, .01f) == ESonyPadResult::Success &&
		WaitForAudio([&]() { return Player.GripsFinished() && Sink.SpeakerOnly.load() > 0; }) && !Player.SpeakerFinished());
	Player.StopSpeaker();
	TestTrue(TEXT("One hardware start and clean finish"), Sink.GripStarts == 1 && !Player.GripsFailed() &&
		!Player.SpeakerFailed() && !Sink.bEnabled);
	bool bRightOnly = false;
	for (int32 I = 0; I < Sink.GripData.Num(); I += 2)
	{
		bRightOnly |= Sink.GripData[I] == 0 && Sink.GripData[I + 1] > 40;
	}
	TestTrue(TEXT("Right grip output reaches the combined transport"), bRightOnly);
	return true;
}

static bool CheckSynchronizedStream(FAutomationTestBase& Test, bool bLive)
{
	FAudioSink Sink;
	FBluetoothAudio Player;
	TArray<float> Cue, Wave;
	for (int32 I = 0; I < 4800; ++I)
	{
		const float Value = I >= 960 && I < 2400 ? .5f * FMath::Sin(UE_TWO_PI * (I - 960) / 240.f) : 0.f;
		Cue.Add(Value);
		Wave.Add(Value);
		Wave.Add(0.f);
	}
	const auto Mix = MakeShared<FGripMixer>();
	// Represent the same 20 ms lead-in with a timeline delay for live mixes.
	FGripLayerParams Params;
	if (bLive)
	{
		Cue.RemoveAt(0, 960, EAllowShrinking::No);
		Wave.RemoveAt(0, 1920, EAllowShrinking::No);
		Params.Timing.StartDelaySeconds = .02f;
	}
	const auto Speaker = FMixSpeaker::Create(Cue, 1.f, false, 1.f, 0.f, Params.Timing);
	FSonyPadGripLayerHandle Layer;
	if (bLive && !Test.TestTrue(TEXT("Prepare live pair"), Speaker &&
		Mix->Add(GetTransientPackage(), MoveTemp(Wave), Params, Layer) == ESonyPadResult::Pending)) { return false; }
	const auto Play = [&]() { return bLive ? Player.PlayMix(Sink, Mix, Speaker) : Player.PlaySynchronized(Sink, Cue, Wave); };
	Sink.bHeadset = true;
	Test.TestFalse(TEXT("Missing route queues neither track"), Play());
	Sink.bHeadset = false;
	if (!bLive) { Test.TestFalse(TEXT("Incomplete stereo pair rejected"), Player.PlaySynchronized(Sink, Cue, {Wave.GetData(), 1})); }
	if (!Test.TestTrue(TEXT("Pair completes"), Play() &&
		WaitForAudio([&]() { return Player.SpeakerFinished() && Player.GripsFinished(); })))
	{
		return false;
	}
	Player.StopSpeaker();
	Test.TestTrue(TEXT("Priming packets include both lanes"), !Player.SpeakerFailed() && !Player.GripsFailed() &&
		Sink.Combined.load() >= 12 && (bLive || !Sink.GripOnly.load()) && Sink.Arms == 1 && Sink.Resets == 1);
	int32 FirstGrip = INDEX_NONE;
	bool bRightSilent = true;
	for (int32 I = 0; I < Sink.GripData.Num(); I += 2)
	{
		bRightSilent &= Sink.GripData[I + 1] == 0;
		if (FirstGrip == INDEX_NONE && FMath::Abs(static_cast<int32>(static_cast<int8>(Sink.GripData[I]))) >= 13)
		{
			FirstGrip = I / 2;
		}
	}
	int Error = 0;
	OpusDecoder* Decoder = opus_decoder_create(48000, 2, &Error);
	if (!Test.TestNotNull(TEXT("Create reference decoder"), Decoder)) { return false; }
	int32 FirstSpeaker = INDEX_NONE;
	for (int32 I = 0; I < Sink.Audio.Num(); I += Hid::OpusPayloadSize)
	{
		float Stereo[960]{};
		Test.TestEqual(TEXT("Decode synchronized frame"),
			opus_decode_float(Decoder, Sink.Audio.GetData() + I, Hid::OpusPayloadSize, Stereo, 480, 0), 480);
		for (int32 Frame = 0; Frame < 480 && FirstSpeaker == INDEX_NONE; ++Frame)
		{
			if (FMath::Abs(Stereo[Frame * 2]) >= .1f)
			{
				FirstSpeaker = I / Hid::OpusPayloadSize * 480 + Frame;
			}
		}
	}
	opus_decoder_destroy(Decoder);
	// Compare decoded audio in report time. A 480-frame speaker packet spans 32 actuator frames.
	Test.TestTrue(TEXT("Leading silence, Opus priming and lookahead preserved within 1 ms"), bRightSilent &&
		FirstGrip >= 2 * Hid::GripFrames + 60 && FirstSpeaker > 0 && FMath::Abs(FirstSpeaker - FirstGrip * 15) <= 45);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSynchronizedStreamTest, "SonyGamepadFeatures.Windows.SynchronizedStream",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSynchronizedStreamTest::RunTest(const FString&)
{
	return CheckSynchronizedStream(*this, false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSynchronizedMixTest, "SonyGamepadFeatures.Windows.SynchronizedMix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSynchronizedMixTest::RunTest(const FString&)
{
	if (!CheckSynchronizedStream(*this, true)) { return false; }
	FAudioSink Sink;
	FAudioSink Second;
	FBluetoothAudio Player;
	const auto Mix = MakeShared<FGripMixer>();
	const float Mono[]{.2f, .3f, .4f};
	const auto Voice = FMixSpeaker::Create(Mono, .5f, true);
	FSonyPadGripLayerHandle Hit;
	if (!TestTrue(TEXT("Longer speaker continues alone after the hit"), Voice &&
		Mix->Add(GetTransientPackage(), {.2f, 0.f}, {}, Hit) == ESonyPadResult::Pending &&
		Player.PlayMix(Sink, Mix, Voice) && WaitForAudio([&]() { return Sink.SpeakerOnly.load() >= 3; })))
	{
		return false;
	}
	TestTrue(TEXT("Loop can be muted and faded out after grip completion"), Player.GripsFinished() &&
		!Player.SpeakerFinished() && Voice->SetScale(0.f, .01f) && Voice->Stop(.02f) &&
		WaitForAudio([&]() { return Player.SpeakerFinished(); }));
	Player.StopSpeaker();
	TestTrue(TEXT("Clean routing and drain"), Sink.Combined.load() > 2 && !Sink.bEnabled &&
		!Player.GripsFailed() && !Player.SpeakerFailed() && Sink.Arms == 1 && Sink.Resets == 1);
	const auto Both = MakeShared<FGripMixer>();
	FGripLayerParams Params;
	Params.bLoop = true;
	if (!TestTrue(TEXT("Start both loops"), Both->Add(GetTransientPackage(), {.4f, .3f}, Params, Hit) ==
		ESonyPadResult::Pending && Player.PlayMix(Second, Both, FMixSpeaker::Create(Mono, .5f, true)) &&
		WaitForAudio([&]() { return Second.Combined.load() >= 5; })))
	{
		Player.StopSpeaker();
		Player.StopGrips();
		return false;
	}
	Second.bHeadset = true;
	TestTrue(TEXT("Inserting a headset releases only the speaker"), WaitForAudio([&]()
	{
		return Player.SpeakerFinished() && Second.GripOnly.load() >= 3;
	}) && !Player.GripsFinished() && !Player.GripsFailed());
	Player.StopGrips();
	Player.StopSpeaker();
	TestTrue(TEXT("Speaker route released once"), Second.Resets == 1 && !Second.bEnabled && Second.GripStarts == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombinedStreamTest, "SonyGamepadFeatures.Windows.CombinedStream",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCombinedStreamTest::RunTest(const FString&)
{
	FAudioSink Sink;
	FBluetoothAudio Player;
	TArray<float> Wave;
	Wave.Init(.2f, 1024);
	TArray<float> Cue;
	Cue.Init(.1f, 48000);
	TestTrue(TEXT("Grips alone start the session"), Player.PlayGrips(Sink, Wave, true) &&
		WaitForAudio([&]() { return Sink.GripOnly.load() >= 2; }));
	TestTrue(TEXT("Speaker joins on the same counter"), Player.PlaySpeaker(Sink, false, Cue) &&
		WaitForAudio([&]() { return Sink.Combined.load() >= 3; }));
	Player.StopGrips();
	TestTrue(TEXT("Stopping grips leaves Opus running"), Player.GripsFinished() && !Player.SpeakerFinished() &&
		WaitForAudio([&]() { return Sink.SpeakerOnly.load() >= 2; }));
	const int32 Before = Sink.Combined.load();
	TestTrue(TEXT("Grips rejoin and cue can be replaced"), Player.PlayGrips(Sink, Wave, true) &&
		Player.PlaySpeaker(Sink, false, Cue) && WaitForAudio([&]() { return Sink.Combined.load() >= Before + 3; }));
	Player.StopSpeaker();
	const int32 GripCount = Sink.GripOnly.load();
	TestTrue(TEXT("Stopping speaker leaves grips running"), Player.SpeakerFinished() && !Player.SpeakerFailed() &&
		!Player.GripsFinished() && WaitForAudio([&]() { return Sink.GripOnly.load() > GripCount; }));
	const int32 Rejoin = Sink.Combined.load();
	TestTrue(TEXT("Speaker re-arms"), Player.PlaySpeaker(Sink, false, Cue) &&
		WaitForAudio([&]() { return Sink.Combined.load() > Rejoin; }));
	Sink.bHeadset = true;
	TestTrue(TEXT("Headset mutes speaker only"), WaitForAudio([&]() { return Player.SpeakerFinished(); }) &&
		Player.SpeakerFailed() && !Player.GripsFinished());
	Sink.bLive = false;
	if (!TestTrue(TEXT("Stale input aborts grips"), WaitForAudio([&]() { return Player.GripsFinished(); }) && Player.GripsFailed()))
	{
		return false;
	}
	Player.StopGrips();
	TestTrue(TEXT("Same session, two arms per route, no counter discontinuity"),
		Sink.GripStarts == 2 && Sink.Arms == 2 && Sink.Resets == 2 && !Sink.bEnabled);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpeakerStreamTest, "SonyGamepadFeatures.Windows.SpeakerStream",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpeakerStreamTest::RunTest(const FString&)
{
	for (const int32 Rate : {32000, 44100, 45000, 48000})
	{
		TArray<float> Single{.1f};
		TestTrue(TEXT("One-sample cue survives conversion"), Speaker::Resample(Single, Rate) && Single.Num() == 1);
		TArray<float> Long;
		Long.AddZeroed(48000 * 60);
		TestTrue(TEXT("Full minute preserves duration"), Speaker::Resample(Long, Rate) && Long.Num() == 60 * Rate);
	}
	TArray<float> Tone;
	for (int32 I = 0; I < 2401; ++I)
	{
		Tone.Add(.2f * FMath::Sin(UE_TWO_PI * I / 48.f));
	}
	for (const bool bSbc : {true, false})
	{
		FAudioSink Sink;
		Sink.bSbc = bSbc;
		const auto Stream = [&]()
		{
			FBluetoothAudio Player;
			return Player.PlaySpeaker(Sink, bSbc, Tone) && WaitForAudio([&]() { return Player.SpeakerFinished(); }) &&
				!Player.SpeakerFailed();
		};
		TestTrue(TEXT("Audio packet sizes and counters"), Stream());
		TestTrue(TEXT("Short final packet and decoder tail"), Sink.Packets >= 8);
		TestTrue(TEXT("Single arm and release"), Sink.Arms == 1 && Sink.Resets == 1 && !Sink.bEnabled);
		if (bSbc)
		{
			for (int32 I = 0; I < Sink.Audio.Num(); I += FSbcEncoder::Bytes)
			{
				TestTrue(TEXT("32 kHz joint stereo SBC with bitpool 48"), Sink.Audio[I] == 0x9c &&
					Sink.Audio[I + 1] == 0x7f && Sink.Audio[I + 2] == 48);
			}
		}
		else
		{
			int Error = 0;
			OpusDecoder* Decoder = opus_decoder_create(48000, 2, &Error);
			if (!TestNotNull(TEXT("Opus decoder"), Decoder))
			{
				return false;
			}
			float Peak = 0;
			for (int32 I = 0; I < Sink.Audio.Num(); I += Hid::OpusPayloadSize)
			{
				float Stereo[960]{};
				TestEqual(TEXT("Opus frame decodes"), opus_decode_float(Decoder, Sink.Audio.GetData() + I,
					Hid::OpusPayloadSize, Stereo, 480, 0), 480);
				for (int32 Frame = 0; Frame < 480; ++Frame)
				{
					Peak = FMath::Max(Peak, FMath::Abs(Stereo[2 * Frame + 1]));
				}
			}
			opus_decoder_destroy(Decoder);
			TestTrue(TEXT("Signal reaches speaker channel"), Peak > .1f && Peak < .4f);
		}
		Sink.bReject = true;
		Sink.Packets = 0;
		TestFalse(TEXT("Device error aborts playback"), Stream());
		TestTrue(TEXT("Error disarms speaker"), Sink.Resets == 2 && !Sink.bEnabled);
		Sink.bReject = false;
		Sink.bRejectRelease = true;
		TestFalse(TEXT("Route release failure reported"), Stream());
		TestTrue(TEXT("Release attempted after streaming"), Sink.Resets == 3 && Sink.Packets >= 8);
	}
	FAudioSink Sink;
	// The worker may send a DS4 packet before StopSpeaker runs.
	Sink.bSbc = true;
	Sink.bHeadset = true;
	FBluetoothAudio Player;
	TestFalse(TEXT("Headset prevents speaker playback"), Player.PlaySpeaker(Sink, true, Tone));
	Sink.bHeadset = false;
	FUsbSpeakerPlayer Usb;
	TestFalse(TEXT("Never use a default endpoint"), Usb.Play(Sink, {}, false, Tone));
	TestTrue(TEXT("Asynchronous playback accepted"), Player.PlaySpeaker(Sink, true, Tone));
	Player.StopSpeaker();
	TestTrue(TEXT("Stop joins the writer and releases routing"), Player.SpeakerFinished() && !Player.SpeakerFailed() && !Sink.bEnabled);
	return true;
}
}
#endif
