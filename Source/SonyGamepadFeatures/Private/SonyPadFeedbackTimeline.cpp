#include "SonyPadFeedbackTimeline.h"

#include "Math/UnrealMathUtility.h"
#include "SonyPadFeedback.h"
#include "SonyPadGrips.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Object.h"

namespace SonyPad
{
#if WITH_EDITOR
bool FFeedbackTimeline::BuildCuePreview(const FSonyPadFeedbackSettings& Source, int32 Index, bool bAllowSilent)
{
	// Audition one trigger immediately, even in an unfinished draft. Never copy the audio tracks
	// or publish this temporary timeline as a valid gameplay asset.
	*this = {};
	if (Index < 0 || Index > Source.TriggerCues.Num() || !Grips::ValidLevels(Source.TriggerScale, 0.f)) { return false; }
	FSonyPadFeedbackSettings Single;
	Single.TriggerScale = Source.TriggerScale;
	const auto* Cue = Index ? &Source.TriggerCues[Index - 1] : nullptr;
	Single.TriggerEffect = Cue ? Cue->TriggerEffect : Source.TriggerEffect;
	Single.TriggerDurationSeconds = Cue ? Cue->DurationSeconds : Source.TriggerDurationSeconds;
	Single.FirstCueScale = Cue ? Cue->StrengthScale : Source.FirstCueScale;
	if (!Build(Single)) { return false; }
	if (bAllowSilent) { End = FMath::Max(End, MutedEnd); }
	return End > 0;
}

bool FFeedbackTimeline::CanRepeat(FMixLoopRegion Range) const
{
	// An authored loop can retain a muted tail, but a wholly silent pass has nothing to play.
	if (!Range.IsSet() || Range.End > FMath::Max(End, MutedEnd) || Range.End - Range.First < Grips::SampleRate / 1000) { return false; }
	const auto Inside = [Range](const FFeedbackSpan& Span) { return Span.Intersects(Range); };
	return Inside(Speaker) || Grips.ContainsByPredicate(Inside) ||
		Side[0].ContainsByPredicate(Inside) || Side[1].ContainsByPredicate(Inside);
}

bool FFeedbackTimeline::SelectRegion(FMixLoopRegion Range)
{
	if (!CanRepeat(Range)) { return false; }
	Region = Range;
	// Only intersecting lanes need a route. Keep these routes through the silent part of each pass.
	const auto Outside = [Range](const FFeedbackSpan& Span) { return !Span.Intersects(Range); };
	for (auto& Lane : Side) { Lane.RemoveAll(Outside); }
	Grips.RemoveAll(Outside);
	GripEnd = Grips.IsEmpty() ? 0 : Range.End;
	if (Outside(Speaker)) { Speaker = {}; }
	else { Speaker.End = Range.End; }
	End = Range.End;
	return true;
}
#endif

bool FFeedbackTimeline::Build(const FSonyPadFeedbackSettings& Source, float TriggerScale, float GripScale, float SpeakerScale)
{
	*this = {};
	const auto Time = [](float Value) { return FMath::IsFinite(Value) && Value >= 0.f && Value <= 60.f; };
	if (!Time(Source.AudioDelaySeconds)) { return false; }
	AudioDelay = static_cast<int32>(Frames(Source.AudioDelaySeconds));
	const bool bSoloCue = Source.HasSoloCue();
	const auto AddTrigger = [&](int32 Index, const USonyPadTriggerEffectAsset* Asset, float Start, float Duration,
		float Scale, const FSonyPadCueMix& Mix)
	{
		InvalidCue = Index;
		if (!IsValid(Asset) || !Time(Start) || !Time(Duration) || !Grips::ValidLevels(Scale, 0.f)) { return false; }
		FSonyPadTriggerEffect Response[2];
		const float Strength = Source.TriggerScale * TriggerScale * Scale;
		if (!Asset->Settings.Resolve(Response[0], Response[1], Strength)) { return false; }
		const int64 First = Frames(Start);
		const int64 Last = First + FMath::Max<int64>(1, Frames(Duration > 0.f ? Duration : Asset->Settings.Duration));
		for (int32 Lane = 0; Lane < 2; ++Lane)
		{
			const FTriggerSpan Span{{First, Last}, Response[Lane], Index};
			const bool bEnabled = Response[Lane].Mode != ESonyPadTriggerMode::Off;
			if (bEnabled && !Mix.Muted(bSoloCue)) { Side[Lane].Add(Span); }
#if WITH_EDITOR
			else if (bEnabled || (Strength == 0.f && Asset->Settings.Target !=
				(Lane ? ESonyPadTriggerTarget::Left : ESonyPadTriggerTarget::Right)))
			{
				// Keep a zero-strength block editable so the user can bring it back mid-pass.
				MutedSide[Lane].Add(Span);
				MutedEnd = FMath::Max(MutedEnd, Last);
			}
#endif
		}
		return true;
	};
	if (!AddTrigger(0, Source.TriggerEffect, Source.TriggerDelaySeconds, Source.TriggerDurationSeconds,
		Source.FirstCueScale, Source.FirstCueMix)) { return false; }
	for (int32 I = 0; I < Source.TriggerCues.Num(); ++I)
	{
		const auto& Cue = Source.TriggerCues[I];
		if (!AddTrigger(I + 1, Cue.TriggerEffect, Cue.StartSeconds, Cue.DurationSeconds, Cue.StrengthScale, Cue.Mix)) { return false; }
	}
	for (auto& Lane : Side)
	{
		Lane.Sort([](const FTriggerSpan& A, const FTriggerSpan& B)
		{
			return A.Start == B.Start ? A.Cue < B.Cue : A.Start < B.Start;
		});
		for (int32 I = 1; I < Lane.Num(); ++I)
		{
			if (Lane[I].Start < Lane[I - 1].End)
			{
				InvalidCue = Lane[I].Cue;
				return false;
			}
		}
	}
	InvalidCue = INDEX_NONE;
	PreviewEnd = FMath::Max(TriggerEnd(0), TriggerEnd(1));

	const auto Span = [&](int32 Count, bool bLoop, const FSonyPadMixTiming& Timing)
	{
		FMixTimeline Track;
		Track.Configure(Timing);
		const int64 Start = AudioDelay + Track.Start;
		const int64 Length = Track.Limit ? (bLoop ? Track.Limit : FMath::Min(Track.Limit, Count)) : Count;
		PreviewEnd = FMath::Max(PreviewEnd, Start + Length);
		return FFeedbackSpan{Start, bLoop && !Track.Limit ? MAX_int64 : Start + Length};
	};
	const auto AddGrip = [&](const FSonyPadHapticSettings& Grip, bool bLoop, const FSonyPadMixTiming& Timing)
	{
		const auto Range = Span(Grip.GripFrameCount(), bLoop, Timing);
		Grips.Add(Range);
		GripEnd = FMath::Max(GripEnd, Range.End);
	};
	const bool bGrips = GripScale > 0.f && Source.HasGrips();
	const bool bSpeaker = SpeakerScale > 0.f && Source.HasSpeaker();
	if (Source.HapticEffect)
	{
		const auto& Effect = Source.HapticEffect->Settings;
		if (bGrips) { AddGrip(Effect, Source.bLoopEffect, {}); }
		if (bSpeaker) { Speaker = Span(Effect.SpeakerSamples.Num(), Source.bLoopEffect, {}); }
	}
	else if (Source.HapticMix)
	{
		const auto& Mix = *Source.HapticMix;
		const bool bSolo = Mix.HasSolo();
		if (bGrips)
		{
			for (const auto& Row : Mix.Layers)
			{
				if (Row.Enabled(bSolo)) { AddGrip(Row.Grip, Row.bLoop, Row.Timing); }
			}
		}
		if (bSpeaker) { Speaker = Span(Mix.Speaker.Samples.Num(), Mix.Speaker.bLoop, Mix.Speaker.Timing); }
	}
	End = FMath::Max3(PreviewEnd, GripEnd, Speaker.End);
	return true;
}
}
