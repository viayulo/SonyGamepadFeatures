#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "SonyPadSpeaker.h"
#include "Templates/SharedPointer.h"
#include <atomic>

namespace SonyPad
{
class FHidPad;

namespace Bluetooth
{
class FGripEncoder
{
public:
	[[nodiscard]] bool Load(TArray<float>&& Stereo, bool bInLoop, int32 DelayFrames = 0);
	[[nodiscard]] bool LoadMix(TSharedPtr<FGripMixer> Mix, int32 DelayFrames = 0);
	[[nodiscard]] bool HasFrames() const { return Filter.Remaining() > 0 || (bLoop && !Loop.IsEmpty()); }
	[[nodiscard]] bool Read(TArrayView<uint8> Block);

private:
	FPadResampler Filter;
	TArray<uint8> Loop;
	int32 Cursor = 0;
	int32 LeadSamples = 0;
	bool bLoop = false;
};

[[nodiscard]] double NextDeadline(double Previous, double Now, double Interval);
}

// One radio session per pad. Only the game thread queues or cancels effects.
// The worker owns the codec, both playheads and the shared frame counter.
class FBluetoothAudio
{
public:
	~FBluetoothAudio();
	[[nodiscard]] bool PlaySpeaker(FHidPad& Pad, bool bDS4, TConstArrayView<float> Mono);
	[[nodiscard]] bool PlayGrips(FHidPad& Pad, TConstArrayView<float> Stereo, bool bLoop);
	[[nodiscard]] bool PlayMix(FHidPad& Pad, TSharedPtr<FGripMixer> Mix, TSharedPtr<FMixSpeaker> Voice = {});
	[[nodiscard]] bool PlaySynchronized(FHidPad& Pad, TConstArrayView<float> Mono, TConstArrayView<float> Stereo);
	void StopSpeaker() { Stop(Speaker); }
	void StopGrips() { Stop(Grips); }
	[[nodiscard]] bool SpeakerFinished() const { return Speaker.bDone.load(); }
	[[nodiscard]] bool GripsFinished() const { return Grips.bDone.load(); }
	[[nodiscard]] bool SpeakerFailed() const { return Speaker.bFailed.load(); }
	[[nodiscard]] bool GripsFailed() const { return Grips.bFailed.load(); }

private:
	struct FStream
	{
		TArray<float> Pending;
		bool bLoop = false;
		std::atomic<bool> bStop{false};
		std::atomic<bool> bDone{true};
		std::atomic<bool> bFailed{false};
		FEventRef Stopped{EEventMode::ManualReset};
	};

	void Queue(FHidPad& Pad, bool bDS4, TConstArrayView<float> Mono, TConstArrayView<float> Stereo, bool bLoop,
		TSharedPtr<FGripMixer> Mix = {}, TSharedPtr<FMixSpeaker> Voice = {});
	void Stop(FStream& Stream);
	void Run(FHidPad& Pad, bool bDS4);
	// Called under Lock. A replacement queued during a write belongs to the next tick.
	void Complete(FStream& Stream, bool bFailed);

	FCriticalSection Lock;
	FStream Speaker;
	FStream Grips;
	TSharedPtr<FGripMixer> PendingMix;
	TSharedPtr<FMixSpeaker> PendingSpeaker;
	bool bPendingPair = false;
	TFuture<void> Task;
};
}
