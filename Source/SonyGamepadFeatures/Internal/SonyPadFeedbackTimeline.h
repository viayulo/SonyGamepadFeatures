#pragma once

#include "Containers/Array.h"
#include "SonyGamepadTypes.h"
#include "SonyPadMixTimeline.h"

struct FSonyPadFeedbackSettings;

namespace SonyPad
{
enum class EFeedbackControl : uint8 { Pause, Resume, Seek };

// All ranges are half-open and measured in the same 48 kHz frames as the two audio voices.
struct FFeedbackSpan
{
	int64 Start = 0;
	int64 End = 0;
	[[nodiscard]] bool Contains(int64 Frame) const { return Frame >= Start && Frame < End; }
#if WITH_EDITOR
	[[nodiscard]] bool Intersects(FMixLoopRegion Range) const { return Start < Range.End && End > Range.First; }
#endif
};

struct FTriggerSpan : FFeedbackSpan
{
	FSonyPadTriggerEffect Effect;
	int32 Cue = 0;
};

struct FFeedbackTimeline
{
	TArray<FTriggerSpan> Side[2];
	TArray<FFeedbackSpan> Grips;
	FFeedbackSpan Speaker;
	int32 AudioDelay = 0;
	int64 End = 0;
	int64 PreviewEnd = 0;
	int64 GripEnd = 0;
	int32 InvalidCue = INDEX_NONE;

	// Source PCM validation happens separately, never while scrubbing or painting.
	[[nodiscard]] SONYGAMEPADFEATURES_API bool Build(const FSonyPadFeedbackSettings& Source,
		float TriggerScale = 1.f, float GripScale = 1.f, float SpeakerScale = 1.f);
	[[nodiscard]] const FTriggerSpan* At(int32 Lane, int64 Frame) const
	{
		return Side[Lane].FindByPredicate([Frame](const auto& Span) { return Span.Contains(Frame); });
	}
	[[nodiscard]] int64 TriggerEnd(int32 Lane) const
	{
		if (Side[Lane].IsEmpty()) { return 0; }
		return Repeating() ? End : Side[Lane].Last().End;
	}

#if WITH_EDITOR
	// Muted blocks remain available to the editor for selection and trimming. They never own an output.
	TArray<FTriggerSpan> MutedSide[2];
	int64 MutedEnd = 0;
	[[nodiscard]] const FTriggerSpan* EditableAt(int32 Lane, int64 Frame) const
	{
		if (const auto* Active = At(Lane, Frame)) { return Active; }
		return MutedSide[Lane].FindByPredicate([Frame](const auto& Span) { return Span.Contains(Frame); });
	}
	[[nodiscard]] SONYGAMEPADFEATURES_API bool BuildCuePreview(const FSonyPadFeedbackSettings& Source, int32 Index,
		bool bAllowSilent = false);
	FMixLoopRegion Region;
	[[nodiscard]] SONYGAMEPADFEATURES_API bool CanRepeat(FMixLoopRegion Range) const;
	[[nodiscard]] bool SelectRegion(FMixLoopRegion Range);
#endif
	// A live tester edit may release the last output before the running transport reaches its end.
	[[nodiscard]] bool HasSilentTail() const
	{
#if WITH_EDITOR
		return End > TriggerEnd(0) && End > TriggerEnd(1) && End > GripEnd && End > Speaker.End;
#else
		return false;
#endif
	}
	[[nodiscard]] bool Repeating() const
	{
#if WITH_EDITOR
		return Region.IsSet();
#else
		return false;
#endif
	}
	[[nodiscard]] FMixStart AudioStart(int64 Frame) const
	{
		FMixStart Result;
		Result.Frame = Frame;
		Result.Delay = AudioDelay;
#if WITH_EDITOR
		Result.Region = Region;
#endif
		return Result;
	}
	[[nodiscard]] bool Audio(int64 Frame) const { return GripEnd > Frame || Speaker.End > Frame; }
	[[nodiscard]] static float Seconds(int64 Frame) { return static_cast<float>(double(Frame) / Grips::SampleRate); }
	[[nodiscard]] static int64 Frames(float Seconds)
	{
		if (!FMath::IsFinite(Seconds) || Seconds < 0.f || Seconds >= double(MAX_int64) / Grips::SampleRate) { return -1; }
		return FMath::RoundToInt64(double(Seconds) * Grips::SampleRate);
	}
};
}
