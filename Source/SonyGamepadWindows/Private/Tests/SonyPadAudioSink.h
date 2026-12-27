#pragma once

#include "SonyPadHid.h"
#include "SonyPadHidReports.h"
#include <atomic>

namespace SonyPad::Tests
{
// Captures the audio worker's output without opening a device. Inspect buffers only after stop.
struct FAudioSink final : FHidPad
{
	bool bSbc = false;
	int32 RumbleWrites = 0;
	bool bRumbling = false;
	bool bWritable = true;
	bool bEnabled = false;
	bool bReject = false;
	bool bRejectRelease = false;
	std::atomic<bool> bHeadset{false};
	std::atomic<bool> bLive{true};
	bool bSupportsGrips = true;
	bool bSupportsSpeaker = true;
	int32 GripStarts = 0;
	std::atomic<int32> Combined{0};
	std::atomic<int32> GripOnly{0};
	std::atomic<int32> SpeakerOnly{0};
	TArray<uint8> GripData;
	int32 Arms = 0;
	int32 Resets = 0;
	int32 Packets = 0;
	TArray<uint8> Audio;

	virtual void Flush() override {}
	virtual void Read(TArray<FSample>&, FHidChannels) override {}
	[[nodiscard]] virtual bool HasSpeakerReports() const override { return bSupportsSpeaker; }
	[[nodiscard]] virtual bool HasHapticReports() const override { return !bSbc && bSupportsGrips; }
	[[nodiscard]] virtual FHidSnapshot Snapshot() const override
	{
		if (!bLive.load())
		{
			return {};
		}
		FHidSnapshot Result{true, bWritable, {}};
		Result.Status.bValid = true;
		Result.Status.HeadsetState = bHeadset.load() ? ESonyPadHeadsetType::Headset : ESonyPadHeadsetType::None;
		return Result;
	}
	[[nodiscard]] virtual bool RouteSpeaker(bool bEnable) override
	{
		bEnabled = bEnable;
		++(bEnable ? Arms : Resets);
		return bEnable || !bRejectRelease;
	}
	[[nodiscard]] virtual bool BeginGrips() override
	{
		++GripStarts;
		return CanPlayGrips();
	}
	[[nodiscard]] virtual bool SendAudio(uint16 FrameNumber, TConstArrayView<uint8> Encoded,
		TConstArrayView<uint8> Grips) override
	{
		if (bReject || FrameNumber != Packets * (bSbc ? 4 : 1) ||
			(Encoded.IsEmpty() && Grips.IsEmpty()) ||
			(!Encoded.IsEmpty() && (!bEnabled || !CanSpeak() ||
				Encoded.Num() != (bSbc ? Hid::SbcPayloadSize : Hid::OpusPayloadSize))) ||
			(!Grips.IsEmpty() && (!GripStarts || !CanPlayGrips() || Grips.Num() != Hid::GripPayloadSize)))
		{
			return false;
		}
		++Packets;
		Audio.Append(Encoded);
		GripData.Append(Grips);
		if (Grips.IsEmpty())
		{
			++SpeakerOnly;
		}
		else if (Encoded.IsEmpty())
		{
			++GripOnly;
		}
		else
		{
			++Combined;
		}
		return true;
	}
	[[nodiscard]] virtual bool Send(const FOutput&) override { return false; }
	[[nodiscard]] virtual bool SendRumble(uint8 Low, uint8 High) override
	{
		++RumbleWrites;
		bRumbling = Low || High;
		return true;
	}
	[[nodiscard]] virtual bool SendTriggers(const FSonyPadTriggerEffect&, const FSonyPadTriggerEffect&) override { return false; }
	[[nodiscard]] virtual FString Describe() const override { return {}; }
};
}
