#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/CriticalSection.h"
#include "SonyGamepadTypes.h"
#include "SonyPadMixTimeline.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API SONYGAMEPADFEATURES_API

namespace SonyPad
{
struct FGripLayerParams
{
	float Strength = 1.f;
	float PanOffset = 0.f;
	float BasePan = 0.f;
	float FadeInSeconds = 0.f;
	int32 Priority = 0;
	bool bLoop = false;
	FSonyPadMixTiming Timing{};
	FSonyPadWaveLoop WaveLoop{};

	[[nodiscard]] UE_API bool IsValid() const;
};

#if WITH_EDITOR
struct FGripPreviewState
{
	FSonyPadGripLayerHandle Handle;
	float Progress = 0.f;
	float Duck = 1.f;
	FMixTimeline Timeline;
};
#endif

// One instance per live controller stream. The game thread owns layer management and all UObject access.
// The transport worker advances cursors only when it consumes frames, without allocating in Render.
class UE_API FGripMixer
{
public:
	static constexpr int32 MaxLayers = 8;

	[[nodiscard]] ESonyPadResult Add(UObject* Owner, TArray<float>&& Stereo, const FGripLayerParams& Params,
		FSonyPadGripLayerHandle& Handle);
	[[nodiscard]] ESonyPadResult Update(UObject* Owner, FSonyPadGripLayerHandle Handle,
		float Strength, float PanOffset, float FadeSeconds);
	[[nodiscard]] ESonyPadResult Stop(UObject* Owner, FSonyPadGripLayerHandle Handle, float FadeSeconds);
	[[nodiscard]] bool IsPlaying(UObject* Owner, FSonyPadGripLayerHandle Handle) const;
	[[nodiscard]] ESonyPadResult UpdateLayers(UObject* Owner, TConstArrayView<FSonyPadGripLayerHandle> Handles,
		float Strength, float PanOffset, float FadeSeconds);
	[[nodiscard]] ESonyPadResult StopLayers(UObject* Owner, TConstArrayView<FSonyPadGripLayerHandle> Handles, float FadeSeconds);
	[[nodiscard]] bool AnyPlaying(UObject* Owner, TConstArrayView<FSonyPadGripLayerHandle> Handles) const;
	[[nodiscard]] bool CanReplace(UObject* Owner, int32 Priority) const;
	[[nodiscard]] bool HasLayers() const;
	void RemoveOwner(UObject* Owner);
	// True if owner loss removed the last live layer, so the device can be stopped immediately.
	[[nodiscard]] bool PruneOwners();

	// Make a fresh transport from an unpublished feedback template. Only immutable sample data is shared.
	[[nodiscard]] TSharedRef<FGripMixer> StartAt(const FMixStart& Position) const;
	void CaptureLevels(const FGripMixer& Playing);
	[[nodiscard]] int64 PlaybackFrame(TConstArrayView<FSonyPadGripLayerHandle> Handles) const;
	[[nodiscard]] bool HasOtherLayers(TConstArrayView<FSonyPadGripLayerHandle> Handles) const;

	// Interleaved 48 kHz L/R. Returns the number of frames to submit, zero after the silent tail.
	[[nodiscard]] int32 Render(TArrayView<float> Stereo);

#if WITH_EDITOR
	// Opt in before handing a tester stream to the worker. Normal gameplay streams have no history.
	void EnablePreview(FMixLoopRegion Region = {});
	// Only on a prepared, unpublished mix or a local scrub buffer.
	void SeekPreview(int64 Frame);
	[[nodiscard]] TSharedRef<FGripMixer> DetachPreview();
	void ReadPreview(TArray<float>& Stereo, TArray<FGripPreviewState>& Active) const;
	[[nodiscard]] bool UpdatePreview(UObject* Owner, FSonyPadGripLayerHandle Handle, const FGripLayerParams& Params);
#endif

private:
	friend class FEffects;
	// Prepared is an unpublished stream on the game thread. Commit all of it between two worker pulls.
	[[nodiscard]] ESonyPadResult AppendPrepared(FGripMixer& Prepared);

	struct FVoice
	{
		FSonyPadGripLayerHandle Handle;
		TWeakObjectPtr<UObject> Owner;
		TSharedPtr<const TArray<float>> Samples;
		FMixTimeline Timeline;
		int32 Cursor = 0;
		int32 Priority = 0;
		int32 Ramp = 0;
		float BasePan = 0.f;
		float Left = 0.f;
		float Right = 0.f;
		float TargetLeft = 0.f;
		float TargetRight = 0.f;
		float Duck = 1.f;
		float Envelope = 1.f;
		bool bLoop = false;
		bool bReleasing = false;
		bool bDone = false;

		void SetLevels(float Strength, float PanOffset, float Seconds);
		void Mix(float& L, float& R, int32 TopPriority);
	};

	mutable FCriticalSection Lock;
	TArray<FVoice> Voices;
	float Limiter = 1.f;
	int32 TailFrames = 0;
	bool bClosed = false;
#if WITH_EDITOR
	void RecordPreview(TConstArrayView<float> Stereo);
	TArray<float> Preview;
	int32 PreviewHead = 0;
#endif
};
}

#undef UE_API
