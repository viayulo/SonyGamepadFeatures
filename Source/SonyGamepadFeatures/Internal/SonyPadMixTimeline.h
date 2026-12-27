#pragma once

#include "Math/UnrealMathUtility.h"
#include "SonyGamepadTypes.h"

namespace SonyPad
{
namespace Grips
{
inline constexpr int32 SampleRate = 48000;
inline constexpr int32 MaxClipSeconds = 60;
inline constexpr int32 MaxClipFrames = MaxClipSeconds * SampleRate;
}

#if WITH_EDITOR
// Absolute 48 kHz frames. End is the first frame outside the selection.
struct FMixLoopRegion
{
	int32 First = 0;
	int32 End = 0;

	[[nodiscard]] bool IsSet() const { return First >= 0 && First < End; }
	[[nodiscard]] bool operator==(const FMixLoopRegion&) const = default;
};
#endif

// Absolute transport position and source offset for an unpublished grip or speaker voice.
struct FMixStart
{
	int64 Frame = 0;
	int32 Delay = 0;
#if WITH_EDITOR
	FMixLoopRegion Region;
#endif
};

// Each play starts at frame zero, including when appended to an existing device stream.
// The sample cursor wraps independently. Delay and fades run only once across all repeats.
struct FMixTimeline
{
	int64 Frame = 0;
	int32 Start = 0;
	int32 Limit = 0;
	int32 Attack = 0;
	int32 Release = 0;
	// Validated against the source when the voice is created. Play the intro once.
	FSonyPadWaveLoop WaveLoop;

	void Advance(int32& Cursor, bool& bDone, int32 Samples, int32 Channels, bool bLoop)
	{
		++Frame;
		bDone |= Finished();
		Cursor += Channels;
		if (bLoop && WaveLoop.IsSet() && Cursor >= WaveLoop.EndFrame * Channels)
		{
			Cursor = WaveLoop.StartFrame * Channels;
		}
		else if (Cursor == Samples)
		{
			Cursor = 0;
			bDone |= !bLoop;
		}
	}

	void Configure(const FSonyPadMixTiming& Timing)
	{
		const auto Frames = [](float Seconds) { return FMath::RoundToInt(Seconds * Grips::SampleRate); };
		// A queued preview can be moved. Moving an already playing clip takes effect on restart.
		if (Frame <= Start) { Start = FMath::Max(static_cast<int32>(Frame), Frames(Timing.StartDelaySeconds)); }
#if WITH_EDITOR
		// Repeating previews re-seek every lane at its current absolute time after a timing edit.
		if (Region.IsSet()) { Start = Frames(Timing.StartDelaySeconds); }
#endif
		Limit = Timing.DurationSeconds > 0.f ? FMath::Max(1, Frames(Timing.DurationSeconds)) : 0;
		Attack = Frames(Timing.FadeInSeconds);
		Release = Frames(Timing.FadeOutSeconds);
	}

#if WITH_EDITOR
	// Show one pass through an unbounded loop, including any intro before the WAV loop.
	[[nodiscard]] int32 PreviewFrames(int32 Frames, bool bLoop) const
	{
		if (Limit) { return bLoop ? Limit : FMath::Min(Frames, Limit); }
		return bLoop && WaveLoop.IsSet() ? WaveLoop.EndFrame : Frames;
	}
#endif

	[[nodiscard]] bool Waiting() const
	{
#if WITH_EDITOR
		if (bBetweenPasses) { return true; }
#endif
		return Frame < Start;
	}
	[[nodiscard]] bool Finished() const { return Limit && Frame - Start >= Limit; }

#if WITH_EDITOR
	FMixLoopRegion Region;
	bool bBetweenPasses = false;

	[[nodiscard]] bool Intersects(FMixLoopRegion Range, int32 SourceFrames, bool bLoop) const
	{
		return Range.IsSet() && SourceFrames > 0 && Start < Range.End &&
			(!Limit || Start + Limit > Range.First) && (bLoop || Start + SourceFrames > Range.First);
	}

	[[nodiscard]] int64 FramesUntilStart() const
	{
		return bBetweenPasses ? Region.End - Frame + FMath::Max(0, Start - Region.First) : Start - Frame;
	}

#endif

	// Absolute mix time is independent of the source cursor, even after many repeats.
	[[nodiscard]] int32 Seek(int64 ToFrame, int32 SourceFrames, bool bLoop)
	{
		Frame = ToFrame;
		if (Frame < 0 || SourceFrames <= 0) { return INDEX_NONE; }
#if WITH_EDITOR
		bBetweenPasses = false;
		if (Region.IsSet() && (Frame < Region.First || Frame >= Region.End || !Intersects(Region, SourceFrames, bLoop)))
		{
			return INDEX_NONE;
		}
#endif
		if (Waiting()) { return 0; }
		const int64 Age = Frame - Start;
		if (Finished() || (!bLoop && Age >= SourceFrames))
		{
#if WITH_EDITOR
			bBetweenPasses = Region.IsSet();
			if (bBetweenPasses) { return 0; }
#endif
			return INDEX_NONE;
		}
		if (bLoop && WaveLoop.IsSet() && Age >= WaveLoop.EndFrame)
		{
			const int32 Period = WaveLoop.EndFrame - WaveLoop.StartFrame;
			return WaveLoop.StartFrame + static_cast<int32>((Age - WaveLoop.EndFrame) % Period);
		}
		return static_cast<int32>(Age % SourceFrames);
	}

	void StartAt(const FMixStart& Position, int32& Cursor, bool& bDone, int32 Samples, int32 Channels, bool bLoop)
	{
		Start += Position.Delay;
#if WITH_EDITOR
		Region = Position.Region;
#endif
		PositionAt(Position.Frame, Cursor, bDone, Samples, Channels, bLoop);
	}

	void PositionAt(int64 At, int32& Cursor, bool& bDone, int32 SourceSamples, int32 Channels, bool bLoop)
	{
		const int32 Offset = Seek(At, SourceSamples / Channels, bLoop);
		bDone = Offset == INDEX_NONE;
		Cursor = bDone ? 0 : Channels * Offset;
	}

#if WITH_EDITOR
	// Keep the stream alive through gaps, even when every one-shot has finished.
	// A worker pull can cross the out point more than once. Never wait for a Slate tick.
	void WrapPreview(int32& Cursor, bool& bDone, int32 SourceSamples, int32 Channels, bool bLoop)
	{
		if (!Region.IsSet()) { return; }
		if (Frame >= Region.End)
		{
			PositionAt(Region.First, Cursor, bDone, SourceSamples, Channels, bLoop);
		}
		else if (bDone)
		{
			bBetweenPasses = true;
			bDone = false;
			Cursor = 0;
		}
	}
#endif

	// Input includes this sample. Use the lower gain where fades overlap on a short clip.
	[[nodiscard]] float Gain(int32 FramesToWrap, bool bLoop) const
	{
		const int64 Age = Frame - Start;
		float Level = Attack && Age < Attack ? static_cast<float>(Age + 1) / Attack : 1.f;
		if (Release && (!bLoop || Limit))
		{
			const int64 Left = bLoop ? Limit - Age : Limit ? FMath::Min<int64>(FramesToWrap, Limit - Age) : FramesToWrap;
			if (Left <= Release) { Level = FMath::Min(Level, static_cast<float>(Left - 1) / Release); }
		}
		return Level;
	}
};
}
