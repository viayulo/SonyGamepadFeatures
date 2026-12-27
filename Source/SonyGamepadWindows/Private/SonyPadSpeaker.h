#pragma once

#include "SonyPadWindowsIO.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include <atomic>

struct SpeexResamplerState_;

namespace SonyPad
{
class FHidPad;
class FMixSpeaker;

// One filter per clip. Offsets and remaining counts include all interleaved channels.
class [[nodiscard]] FPadResampler
{
public:
	FPadResampler() = default;
	~FPadResampler();
	FPadResampler(const FPadResampler&) = delete;
	FPadResampler& operator=(const FPadResampler&) = delete;

	[[nodiscard]] bool Load(TArray<float>&& Samples, int32 Rate, int32 InChannels);
	[[nodiscard]] bool LoadMix(TSharedPtr<FGripMixer> InMix, int32 DelayFrames = 0);
	[[nodiscard]] bool LoadSpeaker(TSharedPtr<FMixSpeaker> InVoice);
	[[nodiscard]] bool Read(TArrayView<float> Output);
	[[nodiscard]] int32 Remaining() const { return SamplesLeft; }

private:
	[[nodiscard]] bool Initialize(int32 Rate, int32 InChannels);
	TSharedPtr<FGripMixer> Mix;
	TSharedPtr<FMixSpeaker> Voice;
	int32 LeadFrames = 0;
	SpeexResamplerState_* Filter = nullptr;
	TArray<float> Source;
	int32 Channels = 0;
	int32 Offset = 0;
	int32 SamplesLeft = 0;
};

namespace Speaker
{
struct FUsbEndpoint
{
	FString Id;
	bool bQuad48 = false;

	[[nodiscard]] bool CanShare(const FHapticRoute& Route) const
	{
		return bQuad48 && Route.Valid() && Route.Channels == 4 && Route.Left >= 2 && Route.Right >= 2 && Route.Endpoint == Id;
	}
};

[[nodiscard]] bool Resample(TArray<float>& Mono, int32 Rate);
[[nodiscard]] FUsbEndpoint FindUsbEndpoint(const FString& Container, bool bDS4);
[[nodiscard]] bool RenderUsb(FHidPad& Pad, const FString& Endpoint, const FString& Container, bool bDS4,
	TArray<float>& Mono, const std::atomic<bool>& Stop);
}

// Owned by one Windows controller and destroyed before its HID handle.
class FUsbSpeakerPlayer
{
public:
	~FUsbSpeakerPlayer();
	[[nodiscard]] bool UpdateRoute(FHidPad& Pad, const FString& Container, bool bDS4);
	[[nodiscard]] bool CanShare(const FHapticRoute& Route) const { return UsbEndpoint.CanShare(Route); }
	[[nodiscard]] bool Play(FHidPad& Pad, const FString& Container, bool bDS4,
		TConstArrayView<float> Samples);
	void Stop();
	[[nodiscard]] bool Finished() const { return bDone.load(); }
	[[nodiscard]] bool Failed() const { return bFailed.load(); }

private:
	TFuture<Speaker::FUsbEndpoint> Probe;
	double NextProbe = 0;
	Speaker::FUsbEndpoint UsbEndpoint;
	std::atomic<bool> bStop{false};
	std::atomic<bool> bFailed{false};
	std::atomic<bool> bDone{true};
	TFuture<void> Task;
};
}
