#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/CriticalSection.h"
#include "Misc/Guid.h"
#include "SonyGamepadTypes.h"
#include "SonyPadMixTimeline.h"
#include "Templates/SharedPointer.h"

#define UE_API SONYGAMEPADFEATURES_API

namespace SonyPad
{
// The transport consumes 48 kHz mono frames on its audio clock. No UObject access or worker allocations.
class UE_API FMixSpeaker
{
public:
	[[nodiscard]] static TSharedPtr<FMixSpeaker> Create(TConstArrayView<float> Samples, float Volume, bool bLoop,
		float Scale = 1.f, float FadeSeconds = 0.f, const FSonyPadMixTiming& Timing = {}, FSonyPadWaveLoop WaveLoop = {});
	[[nodiscard]] int32 Render(TArrayView<float> Mono);
	[[nodiscard]] bool Playing() const;
	[[nodiscard]] TSharedPtr<FMixSpeaker> StartAt(const FMixStart& Position) const;
	void CaptureLevel(const FMixSpeaker& Playing);
	[[nodiscard]] int64 PlaybackFrame() const;
	[[nodiscard]] bool SetScale(float Scale, float FadeSeconds);
	[[nodiscard]] bool Stop(float FadeSeconds);
	[[nodiscard]] FGuid GetId() const { return Id; }

#if WITH_EDITOR
	void EnablePreview(FMixLoopRegion Region = {});
	void SeekPreview(int64 Frame);
	void UpdatePreview(bool bRepeat, const FSonyPadMixTiming& Timing);
	void ReadPreview(TArray<float>& Mono, float& Progress, FMixTimeline& Position) const;
#endif

private:
	void RampTo(float Level, float Seconds);

	FGuid Id = FGuid::NewGuid();
	mutable FCriticalSection Lock;
	TSharedPtr<const TArray<float>> Source;
	FMixTimeline Timeline;
	int32 Cursor = 0;
	int32 Ramp = 0;
	float BaseVolume = 0.f;
	float Gain = 0.f;
	float Target = 0.f;
	bool bLoop = false;
	bool bReleasing = false;
	bool bDone = true;

#if WITH_EDITOR
	TArray<float> History;
	int32 Head = 0;
#endif
};
}

#undef UE_API
