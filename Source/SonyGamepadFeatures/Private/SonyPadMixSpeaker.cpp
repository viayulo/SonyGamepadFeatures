#include "SonyPadMixSpeaker.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "SonyPadGrips.h"

namespace SonyPad
{
TSharedPtr<FMixSpeaker> FMixSpeaker::Create(TConstArrayView<float> Samples, float Volume, bool bRepeat,
	float Scale, float FadeSeconds, const FSonyPadMixTiming& Timing, FSonyPadWaveLoop WaveLoop)
{
	if (!Timing.IsValid() || !WaveLoop.IsValidFor(Samples.Num()) ||
		!Grips::ValidClip(Samples, 1) || !Grips::ValidLevels(Volume, 0.f)) { return {}; }
	auto Voice = MakeShared<FMixSpeaker>();
	Voice->Source = MakeShared<TArray<float>>(Samples.GetData(), Samples.Num());
	Voice->bDone = false;
	Voice->BaseVolume = Volume;
	Voice->bLoop = bRepeat;
	if (!Voice->SetScale(Scale, FadeSeconds)) { return {}; }
	Voice->Timeline.Configure(Timing);
	Voice->Timeline.WaveLoop = WaveLoop;
	return Voice;
}

TSharedPtr<FMixSpeaker> FMixSpeaker::StartAt(const FMixStart& Position) const
{
	auto Voice = MakeShared<FMixSpeaker>();
	Voice->Source = Source;
	Voice->Id = Id;
	Voice->BaseVolume = BaseVolume;
	Voice->Gain = Voice->Target = Target;
	Voice->bLoop = bLoop;
	Voice->Timeline = Timeline;
	Voice->Timeline.StartAt(Position, Voice->Cursor, Voice->bDone, Source->Num(), 1, bLoop);
	return Voice->bDone ? TSharedPtr<FMixSpeaker>{} : Voice.ToSharedPtr();
}

void FMixSpeaker::CaptureLevel(const FMixSpeaker& Playing)
{
	FScopeLock Guard{&Playing.Lock};
	if (Playing.Id == Id && !Playing.bReleasing) { Gain = Target = Playing.Target; }
}

int64 FMixSpeaker::PlaybackFrame() const
{
	FScopeLock Guard{&Lock};
	return bDone ? -1 : Timeline.Frame;
}

void FMixSpeaker::RampTo(float Level, float Seconds)
{
	Target = Level;
	Ramp = FMath::RoundToInt(Seconds * Grips::SampleRate);
	if (Ramp == 0) { Gain = Target; }
}

bool FMixSpeaker::Playing() const
{
	FScopeLock Guard{&Lock};
	return !bDone;
}

bool FMixSpeaker::SetScale(float Scale, float FadeSeconds)
{
	if (!Grips::ValidLevels(Scale, 0.f) || !FMath::IsFinite(FadeSeconds) ||
		FadeSeconds < 0.f || FadeSeconds > Grips::MaxSeconds) { return false; }
	FScopeLock Guard{&Lock};
	if (bDone || bReleasing) { return false; }
	RampTo(BaseVolume * Scale, Timeline.Waiting() ? 0.f : FadeSeconds);
	return true;
}

bool FMixSpeaker::Stop(float FadeSeconds)
{
	if (!FMath::IsFinite(FadeSeconds) || FadeSeconds < 0.f || FadeSeconds > Grips::MaxSeconds) { return false; }
	FScopeLock Guard{&Lock};
	if (bDone) { return false; }
	if (!bReleasing || FadeSeconds == 0.f)
	{
		RampTo(0.f, FadeSeconds);
		bReleasing = true;
		bDone = Ramp == 0 || (Timeline.Start > 0 && Timeline.Frame <= Timeline.Start);
	}
	return true;
}

int32 FMixSpeaker::Render(TArrayView<float> Mono)
{
	if (Mono.IsEmpty()) { return 0; }
	FMemory::Memzero(Mono.GetData(), Mono.Num() * sizeof(float));
	FScopeLock Guard{&Lock};
	int32 Count = 0;
	while (Count < Mono.Num() && !bDone)
	{
		if (Timeline.Waiting())
		{
			int32 Until = Timeline.Start;
#if WITH_EDITOR
			if (Timeline.bBetweenPasses) { Until = Timeline.Region.End; }
#endif
			const int32 Silence = FMath::Min(Mono.Num() - Count, Until - static_cast<int32>(Timeline.Frame));
			Count += Silence;
			Timeline.Frame += Silence;
#if WITH_EDITOR
			Timeline.WrapPreview(Cursor, bDone, Source->Num(), 1, bLoop);
#endif
			continue;
		}
		if (Ramp > 0)
		{
			Gain += (Target - Gain) / Ramp;
			if (--Ramp == 0)
			{
				Gain = Target;
				bDone = bReleasing;
			}
		}
		const float Envelope = Timeline.Gain(Source->Num() - Cursor, bLoop);
		Mono[Count++] = (*Source)[Cursor] * Gain * Envelope;
		Timeline.Advance(Cursor, bDone, Source->Num(), 1, bLoop);
#if WITH_EDITOR
		if (!bReleasing) { Timeline.WrapPreview(Cursor, bDone, Source->Num(), 1, bLoop); }
#endif
	}
#if WITH_EDITOR
	if (!History.IsEmpty())
	{
		const int32 Size = FMath::Min(History.Num(), Mono.Num());
		const int32 First = FMath::Min(Size, History.Num() - Head);
		const float* Src = Mono.GetData() + Mono.Num() - Size;
		FMemory::Memcpy(History.GetData() + Head, Src, First * sizeof(float));
		FMemory::Memcpy(History.GetData(), Src + First, (Size - First) * sizeof(float));
		Head = (Head + Size) % History.Num();
	}
#endif
	return Count;
}

#if WITH_EDITOR
void FMixSpeaker::SeekPreview(int64 Frame)
{
	FScopeLock Guard{&Lock};
	Timeline.PositionAt(Frame, Cursor, bDone, Source->Num(), 1, bLoop);
}

void FMixSpeaker::EnablePreview(FMixLoopRegion Region)
{
	FScopeLock Guard{&Lock};
	if (Region.IsSet())
	{
		Timeline.Region = Region;
		Timeline.PositionAt(Region.First, Cursor, bDone, Source->Num(), 1, bLoop);
	}
	History.SetNumZeroed(Grips::SampleRate / 4);
}

void FMixSpeaker::UpdatePreview(bool bRepeat, const FSonyPadMixTiming& Timing)
{
	if (!Timing.IsValid()) { return; }
	FScopeLock Guard{&Lock};
	bLoop = bRepeat;
	Timeline.Configure(Timing);
	if (Timeline.Region.IsSet() && !bDone)
	{
		Timeline.PositionAt(Timeline.Frame, Cursor, bDone, Source->Num(), 1, bLoop);
	}
	else { bDone |= Timeline.Finished(); }
}

void FMixSpeaker::ReadPreview(TArray<float>& Mono, float& Progress, FMixTimeline& Position) const
{
	Mono.Reset(Grips::SampleRate / 4);
	FScopeLock Guard{&Lock};
	Position = Timeline;
	Progress = bDone ? 1.f : static_cast<float>(Cursor) / Source->Num();
	if (!History.IsEmpty())
	{
		Mono.Append(History.GetData() + Head, History.Num() - Head);
		Mono.Append(History.GetData(), Head);
	}
}
#endif
}
