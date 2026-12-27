#include "SonyPadFeedbackPlayback.h"

#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadFeedback.h"
#include "SonyPadGripMixer.h"
#include "SonyPadGrips.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadPreparedMix.h"
#include "SonyPadState.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Object.h"

#if WITH_EDITOR
#include "SonyPadDiagnostics.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#endif

namespace SonyPad
{
namespace
{
constexpr int32 L2 = static_cast<int32>(ESlot::Left);
constexpr int32 R2 = static_cast<int32>(ESlot::Right);
constexpr int32 GripSlot = static_cast<int32>(ESlot::Haptics);

[[nodiscard]] ESonyPadResult PrepareAudio(const FFeedbackRequest& Request, UObject* Owner, int32 Priority,
	FPreparedMix& Batch, TSharedPtr<FMixSpeaker>& Speaker)
{
	const auto& Source = Request.Settings;
	FGripLayerParams Params{Request.GripLevel, Source.PanOffset};
	if (Source.HapticEffect)
	{
		const auto& Effect = Source.HapticEffect->Settings;
		Batch.Handle.Layers.SetNum(1);
		if (Request.GripLevel > 0.f)
		{
			Params.bLoop = Source.bLoopEffect;
			Params.Priority = Priority;
			const auto Added = Batch.AddSource(Owner, Effect, Params, 0);
			if (Added != ESonyPadResult::Pending) { return Added; }
		}
		if (Request.SpeakerLevel > 0.f)
		{
			Speaker = FMixSpeaker::Create(Effect.SpeakerSamples, Effect.SpeakerVolume, Source.bLoopEffect,
				Request.SpeakerLevel, 0.f, {}, Effect.SpeakerLoop);
		}
	}
	else
	{
		const auto& Mix = *Source.HapticMix;
		const auto Added = Batch.AddRows(Owner, Mix, Params);
		if (Added != ESonyPadResult::Success) { return Added; }
		if (Request.SpeakerLevel > 0.f)
		{
			const auto& Cue = Mix.Speaker;
			Speaker = FMixSpeaker::Create(Cue.Samples, Cue.Volume, Cue.bLoop, Request.SpeakerLevel, 0.f,
				Cue.Timing, Cue.WaveLoop);
		}
	}
	if (Request.SpeakerLevel > 0.f && !Speaker) { return ESonyPadResult::InvalidArgument; }
	if (Speaker) { Batch.Handle.SpeakerId = Speaker->GetId(); }
	return ESonyPadResult::Success;
}

// The output report and the audio queue are separate device operations. If audio rejects a
// prepared start, restore the previous responses and their original owners, IDs and deadlines.
void RestoreTriggers(IController& Pad, FLease* Leases, const FLease& PreviousLeft, const FLease& PreviousRight,
	ESonyPadTriggerTarget Target, double Now)
{
	const FLease Left = PreviousLeft.Expired(Now) ? FLease{} : PreviousLeft;
	const FLease Right = PreviousRight.Expired(Now) ? FLease{} : PreviousRight;
	const bool bLeft = Target != ESonyPadTriggerTarget::Right && Leases[L2].Trigger != Left.Trigger;
	const bool bRight = Target != ESonyPadTriggerTarget::Left && Leases[R2].Trigger != Right.Trigger;
	if (Target != ESonyPadTriggerTarget::Right) { Leases[L2] = Left; }
	if (Target != ESonyPadTriggerTarget::Left) { Leases[R2] = Right; }
	if (bLeft && bRight && Pad.SetTriggers(Left.Trigger, Right.Trigger)) { return; }

	const auto Restore = [&](ESlot Slot, FLease& Lease)
	{
		if (Lease.Active())
		{
			FOutput Output;
			Output.Slot = Slot;
			Output.Trigger = Lease.Trigger;
			if (Pad.Set(Output)) { return; }
		}
		// A disconnected device may reject restoration too. Never claim a response we could not restore.
		Pad.Stop(Slot);
		Lease = {};
	};
	if (bLeft) { Restore(ESlot::Left, Leases[L2]); }
	if (bRight) { Restore(ESlot::Right, Leases[R2]); }
}
}

struct FFeedbackSession
{
	TWeakObjectPtr<UObject> Owner;
	FFeedbackTimeline Timeline;
	FPreparedMix Template;
	TSharedPtr<FMixSpeaker> Speaker;
	FSonyPadFeedbackHandle Playback;
	int32 Priority = 0;
	int64 Anchor = 0;
	double Started = 0.;
	bool bPaused = false;
};

namespace
{
// Reserve just the requested sides through their final cues. Off in a gap must not send a phantom pulse.
// A takeover replaces the lease ID, so later ticks cannot resurrect a superseded response.
[[nodiscard]] bool ArmTriggers(IController& Pad, FLease* Leases, const FFeedbackSession& Session,
	int64 Frame, double Now, bool bLeft, bool bRight, const FFeedbackTimeline* LiveUpdate = nullptr)
{
	const auto& Timeline = LiveUpdate ? *LiveUpdate : Session.Timeline;
	const auto* L = Timeline.At(0, Frame);
	const auto* R = Timeline.At(1, Frame);
	const auto Left = L ? L->Effect : FSonyPadTriggerEffect{};
	const auto Right = R ? R->Effect : FSonyPadTriggerEffect{};
	const bool bChangeLeft = bLeft && Leases[L2].Trigger != Left;
	const bool bChangeRight = bRight && Leases[R2].Trigger != Right;
	if (bChangeLeft && bChangeRight)
	{
		if (!Pad.SetTriggers(Left, Right)) { return false; }
	}
	else if (bChangeLeft || bChangeRight)
	{
		FOutput Output;
		Output.Slot = bChangeLeft ? ESlot::Left : ESlot::Right;
		Output.Trigger = bChangeLeft ? Left : Right;
		// A live reset uses the fallible write so a rejected change cannot silently release its lease.
		if (!LiveUpdate && Output.Trigger.Mode == ESonyPadTriggerMode::Off) { Pad.Stop(Output.Slot); }
		else if (!Pad.Set(Output)) { return false; }
	}
	const auto Reserve = [&](int32 Lane, const FSonyPadTriggerEffect& Effect)
	{
		const int64 End = Timeline.TriggerEnd(Lane);
		if (End <= Frame) { return FLease{}; }
		const auto& Previous = Leases[Lane ? R2 : L2];
		// Editing a held response must not restart its independent real-time deadline.
		const bool bKeepExpiry = LiveUpdate && Previous.FeedbackId == Session.Playback.Id &&
			!Previous.Expired(Now) && End == Session.Timeline.TriggerEnd(Lane);
		const double Until = bKeepExpiry ? Previous.Expires : Timeline.Repeating() ? TNumericLimits<double>::Max() :
			Now + double(End - Frame) / Grips::SampleRate;
		return FLease{Session.Owner, Until, Session.Priority, FColor::Black, Effect, Session.Playback.Id};
	};
	if (bLeft) { Leases[L2] = Reserve(0, Left); }
	if (bRight) { Leases[R2] = Reserve(1, Right); }
	return true;
}
}

#if WITH_EDITOR
ESonyPadResult RenderFeedbackPreview(const FSonyPadFeedbackSettings& Settings, TArray<float>& Stereo, TArray<float>& Mono,
	float StartSeconds, FMixLoopRegion Region)
{
	Stereo.Reset();
	Mono.Reset();
	FFeedbackRequest Request{Settings, 1.f, 1.f, 1.f, StartSeconds};
	if (!Request.SetPreviewRegion(Region)) { return ESonyPadResult::InvalidArgument; }
	if (!Request.Audio()) { return ESonyPadResult::Success; }
	FPreparedMix Batch;
	TSharedPtr<FMixSpeaker> Speaker;
	const auto Prepared = PrepareAudio(Request, GetTransientPackage(), 0, Batch, Speaker);
	if (Prepared != ESonyPadResult::Success) { return Prepared; }
	constexpr int32 MaxFrames = 2 * Grips::SampleRate;
	// Display one pass, including any silence between the source and the out point.
	const int32 Frames = Region.IsSet() ? FMath::Min(MaxFrames, Region.End - Region.First) : MaxFrames;
	Stereo.SetNumUninitialized(Frames * 2);
	const auto Start = Request.Timeline.AudioStart(Request.Frame);
	const int32 GripFrames = Batch.Grips->StartAt(Start)->Render(Stereo);
	if (Speaker) { Speaker = Speaker->StartAt(Start); }
	if (Speaker)
	{
		Mono.SetNumUninitialized(Frames);
		Mono.SetNum(Speaker->Render(Mono));
	}
	Stereo.SetNum(2 * FMath::Max(GripFrames, Mono.Num()));
	return ESonyPadResult::Success;
}
#endif

ESonyPadResult FEffects::CheckFeedback(const IController& Pad, UObject* Owner, const FFeedbackRequest& Request,
	int32 Priority, double Now) const
{
	if (!Request.bValid) { return ESonyPadResult::InvalidArgument; }
	return CheckTimeline(Pad, Owner, Request.Timeline, Request.Frame, Priority, Now);
}

ESonyPadResult FEffects::CheckTimeline(const IController& Pad, UObject* Owner, const FFeedbackTimeline& Timeline,
	int64 Frame, int32 Priority, double Now) const
{
	if (!IsValid(Owner)) { return ESonyPadResult::InvalidArgument; }
	const auto Busy = [&](const FLease& Lease)
	{
		return Lease.Active() && !Lease.Expired(Now) && Lease.Owner.Get() != Owner && Priority <= Lease.Priority;
	};
	for (int32 Lane = 0; Lane < 2; ++Lane)
	{
		if (Timeline.TriggerEnd(Lane) <= Frame) { continue; }
		if (!Pad.Caps.bAdaptiveTriggers) { return ESonyPadResult::Unsupported; }
		if (Busy(Leases[Lane ? R2 : L2])) { return ESonyPadResult::Busy; }
	}
	if (Timeline.Speaker.End > Frame) { return CanPair(Pad, Owner, Priority, Now); }
	if (Timeline.GripEnd > Frame)
	{
		if (!Pad.Caps.bWaveformHaptics) { return ESonyPadResult::Unsupported; }
		if (Busy(Leases[GripSlot]) || (GripMix && !GripMix->CanReplace(Owner, Priority))) { return ESonyPadResult::Busy; }
	}
	return ESonyPadResult::Success;
}

ESonyPadResult FEffects::PlayFeedback(IController& Pad, UObject* Owner, const FFeedbackRequest& Request,
	FSonyPadFeedbackHandle& Playback, int32 Priority, double Now)
{
	Playback = {};
	const auto Ready = CheckFeedback(Pad, Owner, Request, Priority, Now);
	if (Ready != ESonyPadResult::Success || Request.Silent()) { return Ready; }

	const double Before = FPlatformTime::Seconds();
	auto Session = MakeShared<FFeedbackSession>();
	Session->Owner = Owner;
	Session->Priority = Priority;
	Session->Timeline = Request.Timeline;
	if (Request.Timeline.Audio(0))
	{
		// Keep an unpublished template so backward seeks work even after shorter voices finish.
		const auto Prepared = PrepareAudio(Request, Owner, Priority, Session->Template, Session->Speaker);
		if (Prepared != ESonyPadResult::Success) { return Prepared; }
	}
	Session->Playback.Id = FGuid::NewGuid();
	Session->Playback.Audio = MoveTemp(Session->Template.Handle);
	const auto Result = StartFeedback(Pad, *Session, Request.Frame, Now + (FPlatformTime::Seconds() - Before));
	if (Result == ESonyPadResult::Success || Result == ESonyPadResult::Pending)
	{
		Playback = Session->Playback;
		Sessions.Add(Session);
	}
	return Result;
}

ESonyPadResult FEffects::StartFeedback(IController& Pad, FFeedbackSession& Session, int64 Frame, double Now)
{
	const auto& Timeline = Session.Timeline;
	const bool bLeft = Timeline.TriggerEnd(0) > Frame, bRight = Timeline.TriggerEnd(1) > Frame;
	const auto PreviousLeft = Leases[L2], PreviousRight = Leases[R2];
	const auto& Playback = Session.Playback;
	auto* Owner = Session.Owner.Get();
	TSharedPtr<FGripMixer> Mixer;
	TSharedPtr<FMixSpeaker> Speaker;
	if (Timeline.Audio(Frame))
	{
		const auto Start = Timeline.AudioStart(Frame);
		Mixer = Session.Template.Grips->StartAt(Start);
		if (Session.Speaker) { Speaker = Session.Speaker->StartAt(Start); }
	}
	if (!ArmTriggers(Pad, Leases, Session, Frame, Now, bLeft, bRight)) { return ESonyPadResult::DeviceError; }

	ESonyPadResult Result = ESonyPadResult::Success;
	if (Speaker)
	{
		Result = StartPairedMix(Pad, Owner, Mixer.ToSharedRef(), Speaker.ToSharedRef(), Session.Priority, Now);
	}
	else if (Mixer)
	{
		FOutput Output;
		Output.Slot = ESlot::Haptics;
		Output.GripMix = Mixer;
		if (Pad.Set(Output))
		{
			Leases[GripSlot] = {};
			GripMix = Mixer;
			Result = ESonyPadResult::Pending;
		}
		else { Result = ESonyPadResult::DeviceError; }
	}
	if (Mixer && Result != ESonyPadResult::Pending)
	{
		if (bLeft || bRight)
		{
			const auto Target = bLeft && bRight ? ESonyPadTriggerTarget::Both :
				bLeft ? ESonyPadTriggerTarget::Left : ESonyPadTriggerTarget::Right;
			RestoreTriggers(Pad, Leases, PreviousLeft, PreviousRight, Target, Now);
		}
		return Result;
	}
	// A forward seek can cross the end of one output. Release only this session's old parts.
	if (!bLeft && Leases[L2].FeedbackId == Playback.Id) { StopSlot(Pad, ESlot::Left); }
	if (!bRight && Leases[R2].FeedbackId == Playback.Id) { StopSlot(Pad, ESlot::Right); }
	if (!Speaker && GetMixSpeaker(Owner, Playback.Audio.SpeakerId)) { StopSlot(Pad, ESlot::Speaker); }
	if (!Mixer && GripMix && GripMix->AnyPlaying(Owner, Playback.Audio.Layers))
	{
		(void)StopLayers(Pad, Owner, Playback.Audio.Layers, 0.f);
	}
	Session.Anchor = Frame;
	Session.Started = Now;
	Session.bPaused = false;
	return Result;
}

bool FEffects::IsFeedbackPlaying(UObject* Owner, const FSonyPadFeedbackHandle& Playback, double Now) const
{
	if (!IsValid(Owner) || !Playback.Id.IsValid()) { return false; }
	const auto Active = [&](const FLease& Lease)
	{
		return Lease.FeedbackId == Playback.Id && Lease.Owner.Get() == Owner && !Lease.Expired(Now);
	};
	const auto* Speaker = GetMixSpeaker(Owner, Playback.Audio.SpeakerId);
	return Active(Leases[L2]) || Active(Leases[R2]) || (Speaker && Speaker->Playing()) ||
		(GripMix && GripMix->AnyPlaying(Owner, Playback.Audio.Layers));
}

bool FEffects::SessionActive(const FFeedbackSession& Session, double Now) const
{
	if (Session.bPaused || IsFeedbackPlaying(Session.Owner.Get(), Session.Playback, Now)) { return true; }
	// A muted preview needs a clock, but no dummy hardware lease. Normal gameplay has no silent tail.
	return Session.Timeline.HasSilentTail() && FeedbackFrame(Session, Now) < Session.Timeline.End;
}

FFeedbackSession* FEffects::FindFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback, double Now) const
{
	if (!IsValid(Owner) || !Playback.Id.IsValid()) { return nullptr; }
	for (const auto& Session : Sessions)
	{
		if (Session->Owner.Get() == Owner && Session->Playback == Playback &&
			SessionActive(*Session, Now)) { return Session.Get(); }
	}
	return nullptr;
}

int64 FEffects::FeedbackFrame(const FFeedbackSession& Session, double Now, bool* bOnAudioClock) const
{
	if (Session.bPaused) { return Session.Anchor; }
	const auto& Audio = Session.Playback.Audio;
	// The worker advances only when it supplies audio. Never use a game-frame delta to seek a WAV.
	int64 Frame = GripMix ? GripMix->PlaybackFrame(Audio.Layers) : -1;
	if (const auto* Speaker = GetMixSpeaker(Session.Owner.Get(), Audio.SpeakerId))
	{
		// During a wrap, two separately locked reads can straddle the boundary. Prefer the grip clock.
		if (Frame < 0 || !Session.Timeline.Repeating()) { Frame = FMath::Max(Frame, Speaker->PlaybackFrame()); }
	}
	if (bOnAudioClock) { *bOnAudioClock = Frame >= 0; }
	if (Frame >= 0) { return Frame; }
	// No audio, or a trigger tail after the last source frame.
	const int64 Elapsed = FMath::RoundToInt64(FMath::Max(0., Now - Session.Started) * Grips::SampleRate);
#if WITH_EDITOR
	if (const auto Range = Session.Timeline.Region; Range.IsSet())
	{
		return Range.First + (Session.Anchor - Range.First + Elapsed) % (Range.End - Range.First);
	}
#endif
	return Session.Anchor + FMath::Min(Elapsed, Session.Timeline.End - Session.Anchor);
}

ESonyPadResult FEffects::FeedbackPosition(UObject* Owner, const FSonyPadFeedbackHandle& Playback, double Now,
	float& PositionSeconds, bool& bPaused) const
{
	const auto* Session = FindFeedback(Owner, Playback, Now);
	PositionSeconds = Session ? FFeedbackTimeline::Seconds(FeedbackFrame(*Session, Now)) : 0.f;
	bPaused = Session && Session->bPaused;
	return Session ? ESonyPadResult::Success : ESonyPadResult::StaleHandle;
}

#if WITH_EDITOR
ESonyPadResult FEffects::UpdatePreviewTriggers(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	const FFeedbackTimeline& Next, double Now)
{
	auto* Session = FindFeedback(Owner, Playback, Now);
	if (!Session) { return ESonyPadResult::StaleHandle; }
	if (!Session->bPaused)
	{
		const int64 Frame = FeedbackFrame(*Session, Now);
		bool Touch[2]{};
		for (int32 Lane = 0; Lane < 2; ++Lane)
		{
			const auto& Lease = Leases[Lane ? R2 : L2];
			const bool bOwned = Lease.FeedbackId == Playback.Id && Lease.Owner.Get() == Owner;
			const bool bNeeded = Next.TriggerEnd(Lane) > Frame;
			if (bNeeded && !Pad.Caps.bAdaptiveTriggers) { return ESonyPadResult::Unsupported; }
			if (bNeeded && !bOwned && Lease.Active() && !Lease.Expired(Now)) { return ESonyPadResult::Busy; }
			// Audio may lag the wall clock. Editing strength must not restart an expired one-shot.
			if (bNeeded && !Next.Repeating() && Next.TriggerEnd(Lane) == Session->Timeline.TriggerEnd(Lane) &&
				(!bOwned || Lease.Expired(Now))) { continue; }
			Touch[Lane] = bOwned || bNeeded;
		}
		// Both lanes are checked before one device report. Failed writes leave the old schedule and leases intact.
		if (!ArmTriggers(Pad, Leases, *Session, Frame, Now, Touch[0], Touch[1], &Next)) { return ESonyPadResult::DeviceError; }
	}
	// Never replace the prepared audio, seek, or reset the playback anchor. Paused edits take effect on resume.
	Session->Timeline = Next;
	return ESonyPadResult::Success;
}
#endif

ESonyPadResult FEffects::ControlFeedback(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	EFeedbackControl Control, double Now, float PositionSeconds)
{
	if (!IsValid(Owner)) { return ESonyPadResult::InvalidArgument; }
	auto* Session = FindFeedback(Owner, Playback, Now);
	if (!Session) { return ESonyPadResult::StaleHandle; }
	if (!Session->bPaused && Control != EFeedbackControl::Resume)
	{
		if (GripMix) { Session->Template.Grips->CaptureLevels(*GripMix); }
		if (Session->Speaker && MixSpeaker) { Session->Speaker->CaptureLevel(*MixSpeaker); }
	}
	if (Control == EFeedbackControl::Pause)
	{
		if (Session->bPaused) { return ESonyPadResult::Success; }
		const auto Position = FeedbackFrame(*Session, Now);
		const auto Result = ReleaseFeedback(Pad, Owner, Playback, 0.f, Session->Timeline.HasSilentTail());
		if (Result != ESonyPadResult::Success) { return Result; }
		Session->Anchor = Position;
		Session->bPaused = true;
		return ESonyPadResult::Success;
	}
	if (Control == EFeedbackControl::Resume && !Session->bPaused) { return ESonyPadResult::Success; }
	const int64 Frame = Control == EFeedbackControl::Seek ? FFeedbackTimeline::Frames(PositionSeconds) : Session->Anchor;
	const auto& Timeline = Session->Timeline;
	if (Frame < 0 || Frame >= Timeline.End) { return ESonyPadResult::InvalidArgument; }
#if WITH_EDITOR
	if (Frame < Timeline.Region.First) { return ESonyPadResult::InvalidArgument; }
#endif
	if (Session->bPaused && Control == EFeedbackControl::Seek)
	{
		Session->Anchor = Frame;
		return ESonyPadResult::Success;
	}

	const auto Ready = CheckTimeline(Pad, Owner, Timeline, Frame, Session->Priority, Now);
	if (Ready != ESonyPadResult::Success) { return Ready; }
	// Seeking/resuming never displaces an unrelated layer or a newer lease, even from this owner.
	const auto Other = [&](ESlot Slot)
	{
		const auto& Lease = Leases[static_cast<int32>(Slot)];
		return Lease.Active() && !Lease.Expired(Now) && Lease.FeedbackId != Playback.Id;
	};
	if ((Timeline.TriggerEnd(0) > Frame && Other(ESlot::Left)) || (Timeline.TriggerEnd(1) > Frame && Other(ESlot::Right)) ||
		(Timeline.Audio(Frame) && (Other(ESlot::Haptics) || (GripMix && GripMix->HasOtherLayers(Playback.Audio.Layers)))) ||
		(Timeline.Speaker.End > Frame && Other(ESlot::Speaker) && !GetMixSpeaker(Owner, Playback.Audio.SpeakerId)))
	{
		return ESonyPadResult::Busy;
	}
	return StartFeedback(Pad, *Session, Frame, Now);
}

void FEffects::ForgetFeedback(UObject* Owner)
{
	Sessions.RemoveAll([Owner](const auto& Session) { return !Owner || Session->Owner.Get() == Owner; });
}

void FEffects::TickFeedback(IController& Pad, double Now)
{
	for (int32 I = Sessions.Num() - 1; I >= 0; --I)
	{
		auto& Session = *Sessions[I];
		auto* Owner = Session.Owner.Get();
		if (IsValid(Owner) && Session.bPaused) { continue; }
		if (!IsValid(Owner) || !SessionActive(Session, Now))
		{
			Sessions.RemoveAtSwap(I, EAllowShrinking::No);
			continue;
		}
		const auto& Timeline = Session.Timeline;
		bool bOnAudioClock = false;
		const auto Frame = FeedbackFrame(Session, Now, &bOnAudioClock);
		// Once audio ends, measure the tail from one anchor. Rounding each tick accumulates drift.
		if (bOnAudioClock && (Frame > Session.Anchor || Timeline.Repeating()))
		{
			Session.Anchor = Frame;
			Session.Started = Now;
		}
		const auto Armed = [&](int32 Lane)
		{
			const auto& Lease = Leases[Lane ? R2 : L2];
			if (Lease.FeedbackId != Session.Playback.Id) { return false; }
			if (!Pad.Caps.bAdaptiveTriggers || Frame >= Timeline.TriggerEnd(Lane))
			{
				StopSlot(Pad, Lane ? ESlot::Right : ESlot::Left);
				return false;
			}
			// A lone cue at launch keeps its original independent real-time deadline.
			return Timeline.Repeating() || Timeline.Side[Lane].Num() > 1 || Timeline.Side[Lane][0].Start > 0;
		};
		const bool bLeft = Armed(0), bRight = Armed(1);
		if ((bLeft || bRight) && !ArmTriggers(Pad, Leases, Session, Frame, Now, bLeft, bRight))
		{
			// A failed delayed write must never leave the previous resistance latched.
			if (bLeft) { StopSlot(Pad, ESlot::Left); }
			if (bRight) { StopSlot(Pad, ESlot::Right); }
		}
	}
}

ESonyPadResult FEffects::StopFeedback(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	float FadeSeconds)
{
	if (!IsValid(Owner) || !FMath::IsFinite(FadeSeconds) || FadeSeconds < 0.f || FadeSeconds > Grips::MaxSeconds)
	{
		return ESonyPadResult::InvalidArgument;
	}
	bool bSilentTail = false;
	const int32 Index = Sessions.IndexOfByPredicate([&](const auto& Session)
	{
		return Session->Playback == Playback && Session->Owner.Get() == Owner;
	});
	if (Index != INDEX_NONE)
	{
		bSilentTail = Sessions[Index]->Timeline.HasSilentTail();
		const bool bPaused = Sessions[Index]->bPaused;
		Sessions.RemoveAtSwap(Index, EAllowShrinking::No);
		if (bPaused) { return ESonyPadResult::Success; }
	}
	const auto Result = ReleaseFeedback(Pad, Owner, Playback, FadeSeconds, bSilentTail);
	if (Result == ESonyPadResult::DeviceError || Result == ESonyPadResult::Unsupported)
	{
		// Unlike pause, an explicit stop must cancel the scheduled cues even if the paired reset failed.
		if (Leases[L2].FeedbackId == Playback.Id) { StopSlot(Pad, ESlot::Left, Owner); }
		if (Leases[R2].FeedbackId == Playback.Id) { StopSlot(Pad, ESlot::Right, Owner); }
		(void)StopMix(Pad, Owner, Playback.Audio, FadeSeconds);
	}
	return Result;
}

ESonyPadResult FEffects::ReleaseFeedback(IController& Pad, UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	float FadeSeconds, bool bSilentTail)
{
	if (!Playback.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	const auto Matches = [&](const FLease& Lease)
	{
		return Lease.FeedbackId == Playback.Id && Lease.Owner.Get() == Owner;
	};
	const bool bLeft = Matches(Leases[L2]), bRight = Matches(Leases[R2]);
	// A paired reset can fail. Try it before releasing audio so a refused pause leaves the play intact.
	if (bLeft && bRight && Leases[L2].Trigger.Mode != ESonyPadTriggerMode::Off &&
		Leases[R2].Trigger.Mode != ESonyPadTriggerMode::Off)
	{
		const auto Reset = StopTriggers(Pad, Owner, ESonyPadTriggerTarget::Both);
		if (Reset != ESonyPadResult::Success) { return Reset; }
	}
	const auto Audio = StopMix(Pad, Owner, Playback.Audio, FadeSeconds);
	if (!bLeft && !bRight)
	{
		return bSilentTail && Audio == ESonyPadResult::StaleHandle ? ESonyPadResult::Success : Audio;
	}
	if (bLeft) { StopSlot(Pad, ESlot::Left, Owner); }
	if (bRight) { StopSlot(Pad, ESlot::Right, Owner); }
	return ESonyPadResult::Success;
}
}
