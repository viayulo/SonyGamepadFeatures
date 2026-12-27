#include "SonyPadSpeaker.h"

#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHid.h"
#include "SonyPadHidReports.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
// UE links the standalone Opus-prefixed resampler library.
#define OUTSIDE_SPEEX
#include <speex_resampler.h>
#undef OUTSIDE_SPEEX
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogSonyPadSpeaker, Log, All);

namespace SonyPad
{
FPadResampler::~FPadResampler()
{
	if (Filter)
	{
		speex_resampler_destroy(Filter);
	}
}

bool FPadResampler::Initialize(int32 Rate, int32 InChannels)
{
	Mix.Reset();
	Voice.Reset();
	LeadFrames = 0;
	SamplesLeft = 0;
	if (Filter)
	{
		speex_resampler_destroy(Filter);
	}
	int Error = 0;
	Filter = speex_resampler_init(InChannels, 48000, Rate, SPEEX_RESAMPLER_QUALITY_DEFAULT, &Error);
	if (!Filter || Error != RESAMPLER_ERR_SUCCESS || speex_resampler_skip_zeros(Filter) != RESAMPLER_ERR_SUCCESS)
	{
		return false;
	}
	Channels = InChannels;
	Offset = 0;
	return true;
}

bool FPadResampler::Load(TArray<float>&& Samples, int32 Rate, int32 InChannels)
{
	SamplesLeft = 0;
	if ((InChannels != 1 && InChannels != 2) || Samples.IsEmpty() || Samples.Num() % InChannels != 0 ||
		Samples.Num() > Grips::MaxClipFrames * InChannels || Rate <= 0 || Rate > 48000 || !Initialize(Rate, InChannels))
	{
		return false;
	}
	Source = MoveTemp(Samples);
	const int32 Frames = Source.Num() / Channels;
	SamplesLeft = static_cast<int32>((int64{Frames} * Rate + 47999) / 48000) * Channels;
	Source.AddZeroed((speex_resampler_get_input_latency(Filter) + 2) * Channels);
	return true;
}

namespace
{
constexpr int32 MixInputFrames = Hid::GripFrames * 48000 / Hid::GripRate;
}

bool FPadResampler::LoadMix(TSharedPtr<FGripMixer> InMix, int32 DelayFrames)
{
	if (!InMix || DelayFrames < 0 || DelayFrames > Hid::GripRate || !Initialize(Hid::GripRate, 2)) { return false; }
	Mix = MoveTemp(InMix);
	// Delay the live input, including the partial packet for Opus lookahead, without advancing the grip playheads.
	LeadFrames = DelayFrames * (48000 / Hid::GripRate);
	// Prime once. Every subsequent report consumes exactly 512 new stereo frames with the same filter history.
	Source.SetNumUninitialized((MixInputFrames + speex_resampler_get_input_latency(Filter)) * Channels);
	SamplesLeft = Hid::GripFrames * Channels;
	return true;
}

bool FPadResampler::LoadSpeaker(TSharedPtr<FMixSpeaker> InVoice)
{
	if (!InVoice || !Initialize(45000, 1)) { return false; }
	Voice = MoveTemp(InVoice);
	Source.SetNumUninitialized(MixInputFrames + speex_resampler_get_input_latency(Filter));
	SamplesLeft = 480;
	return true;
}

bool FPadResampler::Read(TArrayView<float> Output)
{
	if (Output.IsEmpty() || Output.Num() > SamplesLeft || Output.Num() % Channels)
	{
		return false;
	}
	uint32 InputFrames = (Source.Num() - Offset) / Channels;
	uint32 OutputFrames = Output.Num() / Channels;
	if (Mix || Voice)
	{
		if (Output.Num() != SamplesLeft) { return false; }
		const int32 Count = static_cast<int32>(InputFrames);
		const int32 Silence = FMath::Min(LeadFrames, Count);
		float* Dest = Source.GetData() + Offset;
		for (int32 I = 0; I < Silence * Channels; ++I) { Dest[I] = 0.f; }
		LeadFrames -= Silence;
		TArrayView<float> Input{Dest + Silence * Channels, (Count - Silence) * Channels};
		const int32 Rendered = Mix ? Mix->Render(Input) : Voice->Render(Input);
		// Both sources zero-fill their final block. Keep the filter state through loop boundaries.
		if (Rendered < Count - Silence && (!Voice || Rendered + speex_resampler_get_input_latency(Filter) <= Count))
		{
			Mix.Reset();
			Voice.Reset();
		}
	}
	const int Error = speex_resampler_process_interleaved_float(Filter, Source.GetData() + Offset, &InputFrames,
		Output.GetData(), &OutputFrames);
	if (Error != RESAMPLER_ERR_SUCCESS || OutputFrames != static_cast<uint32>(Output.Num() / Channels))
	{
		return false;
	}
	Offset += static_cast<int32>(InputFrames) * Channels;
	if (Mix || Voice)
	{
		if (Offset != Source.Num()) { return false; }
		Offset -= MixInputFrames * Channels;
		return true;
	}
	SamplesLeft -= Output.Num();
	return true;
}

bool Speaker::Resample(TArray<float>& Mono, int32 Rate)
{
	if (Rate == 48000)
	{
		return !Mono.IsEmpty() && Mono.Num() <= Grips::MaxClipFrames;
	}
	FPadResampler Filter;
	if (!Filter.Load(MoveTemp(Mono), Rate, 1))
	{
		return false;
	}
	Mono.SetNumUninitialized(Filter.Remaining());
	return Filter.Read(Mono);
}

FUsbSpeakerPlayer::~FUsbSpeakerPlayer()
{
	Stop();
	if (Probe.IsValid())
	{
		Probe.Wait();
	}
}

bool FUsbSpeakerPlayer::UpdateRoute(FHidPad& Pad, const FString& Container, bool bDS4)
{
	if (!Pad.CanSpeak() || Container.IsEmpty())
	{
		return false;
	}
	if (Probe.IsValid() && Probe.IsReady())
	{
		UsbEndpoint = Probe.Get();
		Probe = {};
	}
	// Windows can enumerate USB audio after input. Keep COM discovery off the game thread.
	const double Now = FPlatformTime::Seconds();
	if (!Probe.IsValid() && Now >= NextProbe && Finished())
	{
		NextProbe = Now + (UsbEndpoint.Id.IsEmpty() ? 1. : 5.);
		Probe = Async(EAsyncExecution::ThreadPool, [Container, bDS4]() { return Speaker::FindUsbEndpoint(Container, bDS4); });
	}
	return !UsbEndpoint.Id.IsEmpty();
}

bool FUsbSpeakerPlayer::Play(FHidPad& Pad, const FString& Container, bool bDS4,
	TConstArrayView<float> Samples)
{
	if (Samples.IsEmpty() || Samples.Num() > Grips::MaxClipFrames || !UpdateRoute(Pad, Container, bDS4))
	{
		return false;
	}
	Stop();
	bStop.store(false);
	bFailed.store(false);
	bDone.store(false);
	Task = Async(EAsyncExecution::Thread, [this, &Pad, Container, bDS4, Endpoint = UsbEndpoint.Id,
		Mono = TArray<float>{Samples}]() mutable
	{
		for (float& Sample : Mono)
		{
			Sample = FMath::Clamp(Sample, -1.f, 1.f);
		}
		const bool bSuccess = Speaker::RenderUsb(Pad, Endpoint, Container, bDS4, Mono, bStop);
		if (!bSuccess && !bStop.load())
		{
			bFailed.store(true);
			UE_LOGFMT(LogSonyPadSpeaker, Warning, "Controller speaker stream failed. Check the HID or USB audio route.");
		}
		bDone.store(true);
	});
	return true;
}

void FUsbSpeakerPlayer::Stop()
{
	bStop.store(true);
	if (Task.IsValid())
	{
		Task.Wait();
		Task = {};
	}
}
}
