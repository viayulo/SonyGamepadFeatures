#pragma once

#include "SonyPadWindowsIO.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

namespace SonyPad
{
struct FHidChannels
{
	bool bGyro;
	bool bAccel;
	bool bTouch;
	bool bClick;
	TArray<FStandardControls>* Controls = nullptr;
};

struct FHidSnapshot
{
	bool bLive = false;
	bool bWritable = false;
	FSonyPadDeviceStatus Status;
	FStandardControls Controls;
};

struct FHidDevice
{
	FString Path;
	FString Container;
	uint16 Product = 0;
	ETransport Transport{};
};
[[nodiscard]] TOptional<TArray<FHidDevice>> FindHidDevices();

class FHidPad
{
public:
	[[nodiscard]] static TUniquePtr<FHidPad> Open(const FString& Path, uint16 Product, ETransport Transport);
	virtual ~FHidPad() = default;
	virtual void Flush() = 0;
	virtual void Read(TArray<FSample>& Samples, FHidChannels Channels) = 0;
	[[nodiscard]] virtual FHidSnapshot Snapshot() const = 0;
	[[nodiscard]] virtual bool ReaderExited() const { return false; }
	[[nodiscard]] virtual bool HasSpeakerReports() const = 0;
	[[nodiscard]] virtual bool HasHapticReports() const = 0;
	[[nodiscard]] bool CanPlayGrips() const
	{
		const FHidSnapshot State = Snapshot();
		return HasHapticReports() && State.bLive && State.bWritable && State.Status.bValid;
	}
	[[nodiscard]] bool CanSpeak() const
	{
		const FHidSnapshot State = Snapshot();
		return HasSpeakerReports() && State.bWritable && State.Status.bValid &&
			State.Status.HeadsetState == ESonyPadHeadsetType::None;
	}
	[[nodiscard]] virtual bool RouteSpeaker(bool bEnable) = 0;
	[[nodiscard]] virtual bool BeginGrips() = 0;
	[[nodiscard]] virtual bool SendAudio(uint16 FrameNumber, TConstArrayView<uint8> Speaker, TConstArrayView<uint8> Grips) = 0;
	[[nodiscard]] virtual bool Send(const FOutput& Effect) = 0;
	[[nodiscard]] virtual bool SendRumble(uint8 Low, uint8 High) = 0;
	[[nodiscard]] virtual bool SendTriggers(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) = 0;
	[[nodiscard]] virtual FString Describe() const = 0;
};
}
