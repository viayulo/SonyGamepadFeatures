#include "SonyPadBluetoothAudio.h"

#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SonyPadHid.h"
#include "SonyPadHidReports.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadSbc.h"
#include "SonyPadSpeaker.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <opus.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogSonyPadBluetooth, Log, All);

namespace SonyPad
{
bool Bluetooth::FGripEncoder::Load(TArray<float>&& Stereo, bool bInLoop, int32 DelayFrames)
{
	LeadSamples = 2 * DelayFrames;
	bLoop = bInLoop;
	Loop.Reset();
	Cursor = 0;
	for (float& Sample : Stereo)
	{
		Sample = FMath::Clamp(Sample, -1.f, 1.f);
	}
	if (!Filter.Load(MoveTemp(Stereo), Hid::GripRate, 2))
	{
		return false;
	}
	if (bLoop)
	{
		Loop.Reserve(Filter.Remaining());
	}
	return true;
}

bool Bluetooth::FGripEncoder::LoadMix(TSharedPtr<FGripMixer> Mix, int32 DelayFrames)
{
	bLoop = false;
	LeadSamples = 0;
	Loop.Reset();
	return Filter.LoadMix(MoveTemp(Mix), DelayFrames);
}

bool Bluetooth::FGripEncoder::Read(TArrayView<uint8> Block)
{
	if (Block.Num() != Hid::GripPayloadSize || !HasFrames())
	{
		return false;
	}
	// Filter just this tick so loading a five-second waveform cannot delay the speaker.
	const int32 Start = FMath::Min(Block.Num(), LeadSamples);
	for (int32 I = 0; I < Start; ++I)
	{
		Block[I] = 0;
	}
	LeadSamples -= Start;
	const int32 Count = FMath::Min(Block.Num() - Start, Filter.Remaining());
	if (Count)
	{
		float Stereo[Hid::GripPayloadSize];
		if (!Filter.Read({Stereo, Count}))
		{
			return false;
		}
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Signed = FMath::Clamp(FMath::RoundToInt(Stereo[I] * 128.f), -128, 127);
			Block[Start + I] = static_cast<uint8>(Signed);
		}
		if (bLoop)
		{
			Loop.Append(Block.GetData() + Start, Count);
		}
	}
	// The tester loop is not a whole number of packets. Wrap on the exact sample.
	for (int32 I = Start + Count; I < Block.Num(); ++I)
	{
		Block[I] = bLoop ? Loop[Cursor] : 0;
		if (bLoop && ++Cursor == Loop.Num())
		{
			Cursor = 0;
		}
	}
	return true;
}

double Bluetooth::NextDeadline(double Previous, double Now, double Interval)
{
	// Stay on the sample clock. After a radio stall, never send a burst to catch up.
	return FMath::Max(Previous + Interval, Now + Interval * .5);
}

namespace
{
[[nodiscard]] bool WaitForAudioTick(HANDLE Timer, double Deadline)
{
	const double Remaining = Deadline - FPlatformTime::Seconds();
	if (Remaining <= 0.)
	{
		return true;
	}
	LARGE_INTEGER Due{};
	Due.QuadPart = -FMath::Max<int64>(1, static_cast<int64>(Remaining * 1.e7));
	return SetWaitableTimer(Timer, &Due, 0, nullptr, nullptr, false) && WaitForSingleObject(Timer, 100) == WAIT_OBJECT_0;
}

class FSpeakerEncoder
{
public:
	static constexpr int32 PrimePackets = 2;
	explicit FSpeakerEncoder(bool bInDS4) : bDS4{bInDS4} {}
	~FSpeakerEncoder()
	{
		if (Opus)
		{
			opus_encoder_destroy(Opus);
		}
	}

	[[nodiscard]] bool Load(TArray<float>&& Samples, TSharedPtr<FMixSpeaker> Voice = {})
	{
		for (float& Sample : Samples)
		{
			Sample = FMath::Clamp(Sample, -1.f, 1.f);
		}
		// The DualSense consumes 480 Opus samples in the time of 512 input samples.
		bLive = Voice.IsValid();
		if (bLive ? bDS4 || !Filter.LoadSpeaker(MoveTemp(Voice)) : !Filter.Load(MoveTemp(Samples), bDS4 ? 32000 : 45000, 1))
		{
			return false;
		}
		const int32 Frames = bDS4 ? 4 * FSbcEncoder::Samples : 480;
		// Prime two silent frames, then pad the last frame and flush codec lookahead.
		Tick = -PrimePackets;
		End = bLive ? 3 : Filter.Remaining() / Frames + 3;
		if (bDS4)
		{
			Sbc = {};
			return true;
		}
		if (Opus)
		{
			return opus_encoder_ctl(Opus, OPUS_RESET_STATE) == OPUS_OK;
		}
		int Error = OPUS_OK;
		Opus = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &Error);
		return Opus && Error == OPUS_OK && opus_encoder_ctl(Opus, OPUS_SET_BITRATE(160000)) == OPUS_OK &&
			opus_encoder_ctl(Opus, OPUS_SET_VBR(0)) == OPUS_OK && opus_encoder_ctl(Opus, OPUS_SET_FORCE_CHANNELS(2)) == OPUS_OK;
	}

	[[nodiscard]] bool HasFrames() const { return Tick < End; }

	[[nodiscard]] bool GripDelay(int32& Frames) const
	{
		int Lookahead = 0;
		if (!Opus || opus_encoder_ctl(Opus, OPUS_GET_LOOKAHEAD(&Lookahead)) != OPUS_OK)
		{
			return false;
		}
		// The same 10.67 ms report carries 480 decoded speaker frames and 32 grip frames.
		Frames = PrimePackets * Hid::GripFrames + (Lookahead * Hid::GripFrames + 240) / 480;
		return true;
	}

	[[nodiscard]] TConstArrayView<uint8> Encode()
	{
		float Source[4 * FSbcEncoder::Samples]{};
		const int32 Count = FMath::Min(Filter.Remaining(), bDS4 ? 4 * FSbcEncoder::Samples : 480);
		if (Tick >= 0 && Count && !Filter.Read({Source, Count}))
		{
			return {};
		}
		// Streaming cues have no fixed end. Count the last payload and two flush packets after EOF.
		if (!bLive || Tick < 0 || !Filter.Remaining()) { ++Tick; }
		if (bDS4)
		{
			static_assert(4 * FSbcEncoder::Bytes == Hid::SbcPayloadSize);
			for (int32 Frame = 0; Frame < 4; ++Frame)
			{
				Sbc.Encode(Source + Frame * FSbcEncoder::Samples, Encoded + Frame * FSbcEncoder::Bytes);
			}
			return Encoded;
		}

		float Stereo[960];
		for (int32 I = 0; I < 480; ++I)
		{
			Stereo[2 * I] = Stereo[2 * I + 1] = Source[I];
		}
		if (opus_encode_float(Opus, Stereo, 480, Encoded, Hid::OpusPayloadSize) != Hid::OpusPayloadSize)
		{
			return {};
		}
		return {Encoded, Hid::OpusPayloadSize};
	}

private:
	const bool bDS4;
	bool bLive = false;
	FSbcEncoder Sbc;
	OpusEncoder* Opus = nullptr;
	FPadResampler Filter;
	int32 Tick = 0;
	int32 End = 0;
	uint8 Encoded[Hid::SbcPayloadSize]{};
};
}

FBluetoothAudio::~FBluetoothAudio()
{
	StopGrips();
	StopSpeaker();
}

bool FBluetoothAudio::PlaySpeaker(FHidPad& Pad, bool bDS4, TConstArrayView<float> Mono)
{
	if (Mono.IsEmpty() || Mono.Num() > Grips::MaxClipFrames || !Pad.CanSpeak())
	{
		return false;
	}
	Queue(Pad, bDS4, Mono, {}, false);
	return true;
}

bool FBluetoothAudio::PlayGrips(FHidPad& Pad, TConstArrayView<float> Stereo, bool bLoop)
{
	if (Stereo.IsEmpty() || Stereo.Num() % 2 || Stereo.Num() > Grips::MaxClipFrames * 2 || !Pad.CanPlayGrips())
	{
		return false;
	}
	Queue(Pad, false, {}, Stereo, bLoop);
	return true;
}

bool FBluetoothAudio::PlayMix(FHidPad& Pad, TSharedPtr<FGripMixer> Mix, TSharedPtr<FMixSpeaker> Voice)
{
	if (!Mix || !Pad.CanPlayGrips() || (Voice && (!Voice->Playing() || !Pad.CanSpeak()))) { return false; }
	Queue(Pad, false, {}, {}, false, MoveTemp(Mix), MoveTemp(Voice));
	return true;
}

bool FBluetoothAudio::PlaySynchronized(FHidPad& Pad, TConstArrayView<float> Mono, TConstArrayView<float> Stereo)
{
	if (Mono.IsEmpty() || Mono.Num() > Grips::MaxClipFrames || Stereo.IsEmpty() || Stereo.Num() % 2 ||
		Stereo.Num() > Grips::MaxClipFrames * 2 || !Pad.CanSpeak() || !Pad.CanPlayGrips())
	{
		return false;
	}
	Queue(Pad, false, Mono, Stereo, false);
	return true;
}

void FBluetoothAudio::Queue(FHidPad& Pad, bool bDS4, TConstArrayView<float> Mono, TConstArrayView<float> Stereo,
	bool bLoop, TSharedPtr<FGripMixer> Mix, TSharedPtr<FMixSpeaker> Voice)
{
	TArray<float> Audio{Mono}, Wave{Stereo};
	const auto Replace = [](FStream& Stream, TArray<float>& Copy, bool bRepeat, bool bStream = false)
	{
		if (bStream || !Copy.IsEmpty())
		{
			Stream.Pending = MoveTemp(Copy);
			Stream.bLoop = bRepeat;
			Stream.bFailed.store(false);
			Stream.bStop.store(false);
			Stream.Stopped->Reset();
			Stream.bDone.store(false);
		}
	};
	bool bStart;
	{
		FScopeLock Guard{&Lock};
		bStart = SpeakerFinished() && GripsFinished();
		bPendingPair = (Voice && Mix) || (!Mono.IsEmpty() && !Stereo.IsEmpty());
		if (Voice || !Audio.IsEmpty())
		{
			PendingSpeaker = MoveTemp(Voice);
			Replace(Speaker, Audio, false, PendingSpeaker.IsValid());
		}
		if (Mix || !Wave.IsEmpty())
		{
			PendingMix = MoveTemp(Mix);
			Replace(Grips, Wave, bLoop, PendingMix.IsValid());
		}
	}
	if (bStart)
	{
		// The previous worker committed both completions under Lock and cannot take new requests.
		if (Task.IsValid())
		{
			Task.Wait();
		}
		Task = Async(EAsyncExecution::Thread, [this, &Pad, bDS4]() { Run(Pad, bDS4); });
	}
}

void FBluetoothAudio::Stop(FStream& Stream)
{
	if (!Stream.bDone.load())
	{
		Stream.bStop.store(true);
		Stream.Stopped->Wait();
	}
	if (SpeakerFinished() && GripsFinished() && Task.IsValid())
	{
		Task.Wait();
		Task = {};
	}
}

void FBluetoothAudio::Complete(FStream& Stream, bool bFailed)
{
	if (Stream.bDone.load() || !Stream.Pending.IsEmpty() || (&Stream == &Grips && PendingMix) ||
		(&Stream == &Speaker && PendingSpeaker))
	{
		return;
	}
	if (bFailed && !Stream.bStop.load())
	{
		Stream.bFailed.store(true);
		UE_LOGFMT(LogSonyPadBluetooth, Display, "Bluetooth {Output} playback failed. Check the controller HID route.",
			&Stream == &Speaker ? TEXT("speaker") : TEXT("grip"));
	}
	Stream.bDone.store(true);
	Stream.Stopped->Trigger();
}

void FBluetoothAudio::Run(FHidPad& Pad, bool bDS4)
{
	HANDLE Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
	if (!Timer)
	{
		Timer = CreateWaitableTimerW(nullptr, false, nullptr);
	}
	ON_SCOPE_EXIT { if (Timer) { CloseHandle(Timer); } };

	const double Interval = bDS4 ? 4. * FSbcEncoder::Samples / 32000. : double{Hid::GripFrames} / Hid::GripRate;
	double Next = FPlatformTime::Seconds();
	uint16 Counter = 0;
	FSpeakerEncoder Encoder{bDS4};
	bool bSpeaking = false;
	double DrainUntil = 0.;
	Bluetooth::FGripEncoder GripEncoder;
	bool bGripping = false;

	while (Timer && WaitForAudioTick(Timer, Next))
	{
		TArray<float> Mono;
		TArray<float> Stereo;
		TSharedPtr<FGripMixer> Mix;
		TSharedPtr<FMixSpeaker> Voice;
		bool bLoop;
		bool bPair;
		{
			FScopeLock Guard{&Lock};
			Mono = MoveTemp(Speaker.Pending);
			Stereo = MoveTemp(Grips.Pending);
			Mix = MoveTemp(PendingMix);
			Voice = MoveTemp(PendingSpeaker);
			bLoop = Grips.bLoop;
			bPair = bPendingPair && !Speaker.bStop.load() && !Grips.bStop.load();
			bPendingPair = false;
		}

		bool bSpeakerError = false;
		bool bGripError = false;
		if ((Voice || !Mono.IsEmpty()) && !Speaker.bStop.load())
		{
			bSpeakerError = !Encoder.Load(MoveTemp(Mono), MoveTemp(Voice));
			if (!bSpeakerError && !bSpeaking)
			{
				bSpeaking = Pad.RouteSpeaker(true);
				bSpeakerError = !bSpeaking;
			}
		}
		int32 Delay = 0;
		if (bPair && !bSpeakerError)
		{
			bSpeakerError = !Encoder.GripDelay(Delay);
		}
		if ((Mix || !Stereo.IsEmpty()) && !Grips.bStop.load())
		{
			bGripError = Mix ? !GripEncoder.LoadMix(MoveTemp(Mix), Delay) : !GripEncoder.Load(MoveTemp(Stereo), bLoop, Delay);
			if (!bGripError && !bGripping)
			{
				bGripping = Pad.BeginGrips();
				bGripError = !bGripping;
			}
		}

		TConstArrayView<uint8> Audio;
		if (bSpeaking && !bSpeakerError && !Speaker.bStop.load())
		{
			bSpeakerError = !Pad.CanSpeak();
			if (!bSpeakerError && Encoder.HasFrames())
			{
				Audio = Encoder.Encode();
				bSpeakerError = Audio.IsEmpty();
			}
		}
		uint8 Block[Hid::GripPayloadSize]{};
		TConstArrayView<uint8> Actuators;
		if (bGripping)
		{
			bGripError |= !Pad.CanPlayGrips();
			if (!bGripError)
			{
				if (!Grips.bStop.load() && GripEncoder.HasFrames())
				{
					bGripError = !GripEncoder.Read(Block);
				}
				else
				{
					// Send one silent block on natural completion or cancellation.
					bGripping = false;
				}
				if (!bGripError)
				{
					Actuators = Block;
				}
			}
		}

		if (bPair && (bSpeakerError || bGripError))
		{
			// No partial first tick when a route or encoder fails during startup.
			bGripError = bSpeakerError = true;
			Audio = {};
			Actuators = {};
		}
		if (!Audio.IsEmpty() || !Actuators.IsEmpty())
		{
			bool bSent = Pad.SendAudio(Counter, Audio, Actuators);
			// Jack insertion between the route check and the locked write must not interrupt grips.
			if (!bSent && !bPair && !Audio.IsEmpty() && !Actuators.IsEmpty() && !Pad.CanSpeak() && Pad.CanPlayGrips())
			{
				bSpeakerError = true;
				bSent = Pad.SendAudio(Counter, {}, Actuators);
			}
			bSpeakerError |= !bSent && !Audio.IsEmpty();
			bGripError |= !bSent && !Actuators.IsEmpty();
			Counter += bDS4 ? 4 : 1;
		}
		Next = Bluetooth::NextDeadline(Next, FPlatformTime::Seconds(), Interval);
		if (!Audio.IsEmpty())
		{
			DrainUntil = Next + .04;
		}
		if (bSpeaking && (bSpeakerError || Speaker.bStop.load() ||
			(!Encoder.HasFrames() && FPlatformTime::Seconds() >= DrainUntil)))
		{
			bSpeakerError |= !Pad.RouteSpeaker(false);
			bSpeaking = false;
		}
		if (bGripError)
		{
			bGripping = false;
		}

		FScopeLock Guard{&Lock};
		if (!bSpeaking)
		{
			Complete(Speaker, bSpeakerError);
		}
		if (!bGripping)
		{
			Complete(Grips, bGripError);
		}
		if (SpeakerFinished() && GripsFinished())
		{
			return;
		}
	}

	// An unusable clock aborts the entire session, including commands queued while waiting.
	if (bSpeaking)
	{
		(void)Pad.RouteSpeaker(false);
	}
	FScopeLock Guard{&Lock};
	Speaker.Pending.Reset();
	Grips.Pending.Reset();
	PendingMix.Reset();
	PendingSpeaker.Reset();
	Complete(Speaker, true);
	Complete(Grips, true);
}
}
