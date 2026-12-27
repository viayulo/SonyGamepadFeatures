#pragma once

#include "SonyGameInputBridge.h"
#include "Async/Future.h"
#include "HAL/Event.h"
#include "Templates/SharedPointer.h"
#include <atomic>

namespace SonyPad
{
class FHidPad;
class FGripMixer;
class FMixSpeaker;

enum class ETransport : uint8 { Unknown, Usb, Bluetooth, Virtual };
[[nodiscard]] ETransport IdentifyTransport(const FString& Path, FString* Container = nullptr);

// A synchronized cue uses one quad WASAPI client. Each lane can still be stopped or replaced independently.
class FUsbPairPlayer
{
public:
	~FUsbPairPlayer() { Stop(); }
	void Play(FHidPad& Pad, const FHapticRoute& Route, const FString& Container,
		TConstArrayView<float> Mono, TConstArrayView<float> Stereo,
		TSharedPtr<FGripMixer> Mix = {}, TSharedPtr<FMixSpeaker> Voice = {});
	void StopSpeaker();
	void StopGrips();
	void Stop();
	[[nodiscard]] bool Finished() const { return !Task.IsValid() || Task.IsReady(); }
	[[nodiscard]] bool GripsFinished() const { return bStopGrips.load() || Finished(); }
	[[nodiscard]] bool SpeakerFinished() const { return bStopSpeaker.load() || Finished(); }
	[[nodiscard]] bool Failed() const { return bFailed.load(); }

private:
	std::atomic<bool> bStopGrips{false};
	std::atomic<bool> bStopSpeaker{false};
	std::atomic<bool> bFailed{false};
	FEventRef Released{EEventMode::ManualReset};
	TFuture<void> Task;
};

class FHapticPlayer
{
public:
	~FHapticPlayer() { Stop(); }
	void Play(const FHapticRoute& Route, const FString& Container, TConstArrayView<float> Samples, bool bLoop = false,
		TSharedPtr<FGripMixer> Mix = {});
	[[nodiscard]] bool Mixing() const { return bMixing && Task.IsValid() && !Task.IsReady(); }
	[[nodiscard]] bool MixFinished() const { return bMixing && !Mixing(); }
	void Stop();
#if WITH_EDITOR
	[[nodiscard]] bool Failed() const { return bFailed.load(); }
#endif

private:
#if WITH_EDITOR
	std::atomic<bool> bFailed{false};
#endif
	std::atomic<bool> bStop{false};
	bool bMixing = false;
	TFuture<void> Task;
};
}
