#include "SonyPadGripMixer.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "SonyPadGrips.h"
#include "UObject/Object.h"

namespace SonyPad
{
namespace
{
[[nodiscard]] bool ValidFade(float Seconds)
{
	return FMath::IsFinite(Seconds) && Seconds >= 0.f && Seconds <= Grips::MaxSeconds;
}
}

bool FGripLayerParams::IsValid() const
{
	return Grips::ValidLevels(Strength, PanOffset) && Grips::ValidLevels(1.f, BasePan) &&
		ValidFade(FadeInSeconds) && Timing.IsValid();
}

void FGripMixer::FVoice::SetLevels(float Strength, float PanOffset, float Seconds)
{
	const float Pan = FMath::Clamp(BasePan + PanOffset, -1.f, 1.f);
	TargetLeft = Strength * FMath::Min(1.f, 1.f - Pan);
	TargetRight = Strength * FMath::Min(1.f, 1.f + Pan);
	Ramp = FMath::RoundToInt(Seconds * Grips::SampleRate);
	if (Ramp == 0)
	{
		Left = TargetLeft;
		Right = TargetRight;
	}
}

ESonyPadResult FGripMixer::Add(UObject* Owner, TArray<float>&& Stereo, const FGripLayerParams& Params,
	FSonyPadGripLayerHandle& Handle)
{
	Handle = {};
	if (!IsValid(Owner) || !Params.IsValid() || !Params.WaveLoop.IsValidFor(Stereo.Num() / 2) || !Grips::ValidClip(Stereo, 2))
	{
		return ESonyPadResult::InvalidArgument;
	}
	const FGuid Id = FGuid::NewGuid();
	FScopeLock Guard{&Lock};
	if (bClosed)
	{
		// The worker already committed its last block. The caller can submit the intact clip to a fresh stream.
		return ESonyPadResult::StaleHandle;
	}
	Voices.RemoveAll([](const FVoice& V) { return V.bDone || !V.Owner.IsValid(); });
	if (Voices.Num() == MaxLayers)
	{
		int32 Lowest = 0;
		for (int32 I = 1; I < Voices.Num(); ++I)
		{
			if (Voices[I].Priority < Voices[Lowest].Priority) { Lowest = I; }
		}
		if (Params.Priority <= Voices[Lowest].Priority) { return ESonyPadResult::Busy; }
		// Keep insertion order so a higher priority steals the oldest of the lowest-priority layers.
		Voices.RemoveAt(Lowest, EAllowShrinking::No);
	}
	FVoice& V = Voices.AddDefaulted_GetRef();
	V.Owner = Owner;
	V.Handle.Id = Id;
	V.Priority = Params.Priority;
	V.bLoop = Params.bLoop;
	V.BasePan = Params.BasePan;
	V.Samples = MakeShared<TArray<float>>(MoveTemp(Stereo));
	V.Timeline.Configure(Params.Timing);
	V.Timeline.WaveLoop = Params.WaveLoop;
	V.SetLevels(Params.Strength, Params.PanOffset, Params.FadeInSeconds);
	Handle = V.Handle;
	return ESonyPadResult::Pending;
}

TSharedRef<FGripMixer> FGripMixer::StartAt(const FMixStart& Position) const
{
	auto Mix = MakeShared<FGripMixer>();
	// Only the game thread accesses the pristine template. Each worker gets its own mutable cursors.
	Mix->Voices = Voices;
	for (auto& V : Mix->Voices)
	{
		V.Timeline.StartAt(Position, V.Cursor, V.bDone, V.Samples->Num(), 2, V.bLoop);
	}
	return Mix;
}

void FGripMixer::CaptureLevels(const FGripMixer& Playing)
{
	// Called only on an unpublished feedback template. Preserve live pan and gain targets across seeks.
	FScopeLock Guard{&Playing.Lock};
	for (auto& V : Voices)
	{
		const auto* Live = Playing.Voices.FindByPredicate([&V](const FVoice& Other) { return Other.Handle == V.Handle; });
		if (Live && !Live->bReleasing)
		{
			V.Left = V.TargetLeft = Live->TargetLeft;
			V.Right = V.TargetRight = Live->TargetRight;
		}
	}
}

int64 FGripMixer::PlaybackFrame(TConstArrayView<FSonyPadGripLayerHandle> Handles) const
{
	FScopeLock Guard{&Lock};
	for (const auto& V : Voices)
	{
		if (!V.bDone && Handles.Contains(V.Handle)) { return V.Timeline.Frame; }
	}
	return -1;
}

bool FGripMixer::HasOtherLayers(TConstArrayView<FSonyPadGripLayerHandle> Handles) const
{
	FScopeLock Guard{&Lock};
	return Voices.ContainsByPredicate([Handles](const auto& V) { return !V.bDone && !Handles.Contains(V.Handle); });
}

ESonyPadResult FGripMixer::AppendPrepared(FGripMixer& Prepared)
{
	FScopeLock Guard{&Lock};
	if (bClosed) { return ESonyPadResult::StaleHandle; }
	Voices.RemoveAll([](const FVoice& V) { return V.bDone || !V.Owner.IsValid(); });
	const int32 Excess = Voices.Num() + Prepared.Voices.Num() - MaxLayers;
	if (Excess > 0)
	{
		// Match the strongest incoming rows to the weakest existing voices. Never evict a sibling
		// from this batch, or change any live voice if even one replacement would be denied.
		TArray<int32, TInlineAllocator<MaxLayers>> Victims, Priorities;
		for (int32 I = 0; I < Voices.Num(); ++I) { Victims.Add(I); }
		for (const auto& V : Prepared.Voices) { Priorities.Add(V.Priority); }
		Victims.Sort([this](int32 A, int32 B)
		{
			return Voices[A].Priority == Voices[B].Priority ? A < B : Voices[A].Priority < Voices[B].Priority;
		});
		Priorities.Sort();
		for (int32 I = 0; I < Excess; ++I)
		{
			if (Priorities[Priorities.Num() - Excess + I] <= Voices[Victims[I]].Priority) { return ESonyPadResult::Busy; }
		}
		Victims.SetNum(Excess, EAllowShrinking::No);
		Victims.Sort();
		for (int32 I = Excess - 1; I >= 0; --I) { Voices.RemoveAt(Victims[I], EAllowShrinking::No); }
	}
	Voices.Append(MoveTemp(Prepared.Voices));
	return ESonyPadResult::Pending;
}

ESonyPadResult FGripMixer::Update(UObject* Owner, FSonyPadGripLayerHandle Handle,
	float Strength, float PanOffset, float FadeSeconds)
{
	return UpdateLayers(Owner, {&Handle, 1}, Strength, PanOffset, FadeSeconds);
}

ESonyPadResult FGripMixer::UpdateLayers(UObject* Owner, TConstArrayView<FSonyPadGripLayerHandle> Handles,
	float Strength, float PanOffset, float FadeSeconds)
{
	if (!IsValid(Owner) || !Grips::ValidLevels(Strength, PanOffset) || !ValidFade(FadeSeconds))
	{
		return ESonyPadResult::InvalidArgument;
	}
	bool bFound = false;
	FScopeLock Guard{&Lock};
	for (FVoice& V : Voices)
	{
		if (!V.bDone && !V.bReleasing && V.Owner.Get() == Owner && Handles.Contains(V.Handle))
		{
			V.SetLevels(Strength, PanOffset, V.Timeline.Waiting() ? 0.f : FadeSeconds);
			bFound = true;
		}
	}
	return bFound ? ESonyPadResult::Success : ESonyPadResult::StaleHandle;
}

ESonyPadResult FGripMixer::Stop(UObject* Owner, FSonyPadGripLayerHandle Handle, float FadeSeconds)
{
	return StopLayers(Owner, {&Handle, 1}, FadeSeconds);
}

ESonyPadResult FGripMixer::StopLayers(UObject* Owner, TConstArrayView<FSonyPadGripLayerHandle> Handles, float FadeSeconds)
{
	if (!IsValid(Owner) || !ValidFade(FadeSeconds)) { return ESonyPadResult::InvalidArgument; }
	bool bFound = false;
	FScopeLock Guard{&Lock};
	for (FVoice& V : Voices)
	{
		if (!V.bDone && V.Owner.Get() == Owner && Handles.Contains(V.Handle))
		{
			if (!V.bReleasing || FadeSeconds == 0.f)
			{
				V.SetLevels(0.f, 0.f, FadeSeconds);
				V.bReleasing = true;
				V.bDone = V.Ramp == 0 || (V.Timeline.Start > 0 && V.Timeline.Frame <= V.Timeline.Start);
			}
			bFound = true;
		}
	}
	return bFound ? ESonyPadResult::Success : ESonyPadResult::StaleHandle;
}

bool FGripMixer::IsPlaying(UObject* Owner, FSonyPadGripLayerHandle Handle) const
{
	return AnyPlaying(Owner, {&Handle, 1});
}

bool FGripMixer::AnyPlaying(UObject* Owner, TConstArrayView<FSonyPadGripLayerHandle> Handles) const
{
	if (!IsValid(Owner)) { return false; }
	FScopeLock Guard{&Lock};
	return Voices.ContainsByPredicate([&](const FVoice& V)
	{
		return !V.bDone && V.Owner.Get() == Owner && Handles.Contains(V.Handle);
	});
}

bool FGripMixer::CanReplace(UObject* Owner, int32 Priority) const
{
	FScopeLock Guard{&Lock};
	return !Voices.ContainsByPredicate([&](const FVoice& V)
	{
		return !V.bDone && V.Owner.IsValid() && V.Owner.Get() != Owner && V.Priority >= Priority;
	});
}

bool FGripMixer::HasLayers() const
{
	FScopeLock Guard{&Lock};
	return Voices.ContainsByPredicate([](const FVoice& V) { return !V.bDone; });
}

void FGripMixer::RemoveOwner(UObject* Owner)
{
	FScopeLock Guard{&Lock};
	Voices.RemoveAll([Owner](const FVoice& V) { return V.bDone || !Owner || V.Owner.Get() == Owner; });
}

bool FGripMixer::PruneOwners()
{
	FScopeLock Guard{&Lock};
	bool bLost = false;
	Voices.RemoveAll([&](const FVoice& V)
	{
		if (V.bDone) { return true; }
		if (V.Owner.IsValid()) { return false; }
		bLost = true;
		return true;
	});
	return bLost && Voices.IsEmpty();
}

void FGripMixer::FVoice::Mix(float& L, float& R, int32 TopPriority)
{
	if (Timeline.Waiting())
	{
		++Timeline.Frame;
		return;
	}
	if (Ramp > 0)
	{
		Left += (TargetLeft - Left) / Ramp;
		Right += (TargetRight - Right) / Ramp;
		if (--Ramp == 0)
		{
			Left = TargetLeft;
			Right = TargetRight;
			bDone = bReleasing;
		}
	}
	// Duck the background by up to 9 dB, with a fast attack and a gentler return.
	Duck = Priority < TopPriority ? FMath::Max(.35f, Duck - .65f / 96.f) : FMath::Min(1.f, Duck + .65f / 1440.f);
	L += (*Samples)[Cursor] * Left * Duck * Envelope;
	R += (*Samples)[Cursor + 1] * Right * Duck * Envelope;
	Timeline.Advance(Cursor, bDone, Samples->Num(), 2, bLoop);
}

#if WITH_EDITOR
TSharedRef<FGripMixer> FGripMixer::DetachPreview()
{
	// A paired device stop removes all voices. Move them between worker pulls so the
	// paused session retains the exact cursors, ramps and limiter without copying PCM.
	auto Paused = MakeShared<FGripMixer>();
	FScopeLock Guard{&Lock};
	Paused->Voices = MoveTemp(Voices);
	Paused->TailFrames = TailFrames;
	Paused->Limiter = Limiter;
	Paused->Preview = MoveTemp(Preview);
	Paused->PreviewHead = PreviewHead;
	bClosed = true;
	return Paused;
}

void FGripMixer::SeekPreview(int64 Frame)
{
	FScopeLock Guard{&Lock};
	bClosed = false;
	TailFrames = 0;
	Limiter = 1.f;
	for (auto& V : Voices)
	{
		V.Timeline.PositionAt(Frame, V.Cursor, V.bDone, V.Samples->Num(), 2, V.bLoop);
		V.Duck = 1.f;
	}
}

void FGripMixer::EnablePreview(FMixLoopRegion Region)
{
	FScopeLock Guard{&Lock};
	if (Region.IsSet())
	{
		for (auto& V : Voices)
		{
			V.Timeline.Region = Region;
			V.Timeline.PositionAt(Region.First, V.Cursor, V.bDone, V.Samples->Num(), 2, V.bLoop);
		}
	}
	Preview.SetNumZeroed(Grips::SamplesPerSecond / 4);
}

void FGripMixer::RecordPreview(TConstArrayView<float> Stereo)
{
	// Called with Lock held. Copy the last 250 ms after limiting, without allocating on the worker.
	if (Preview.IsEmpty() || Stereo.IsEmpty()) { return; }
	const int32 Count = FMath::Min(Preview.Num(), Stereo.Num());
	const float* Src = Stereo.GetData() + Stereo.Num() - Count;
	const int32 First = FMath::Min(Count, Preview.Num() - PreviewHead);
	FMemory::Memcpy(Preview.GetData() + PreviewHead, Src, First * sizeof(float));
	FMemory::Memcpy(Preview.GetData(), Src + First, (Count - First) * sizeof(float));
	PreviewHead = (PreviewHead + Count) % Preview.Num();
}

void FGripMixer::ReadPreview(TArray<float>& Stereo, TArray<FGripPreviewState>& Active) const
{
	Stereo.Reset(Grips::SamplesPerSecond / 4);
	Active.Reset(MaxLayers);
	FScopeLock Guard{&Lock};
	if (Preview.IsEmpty()) { return; }
	Stereo.Append(Preview.GetData() + PreviewHead, Preview.Num() - PreviewHead);
	Stereo.Append(Preview.GetData(), PreviewHead);
	for (const FVoice& V : Voices)
	{
		if (!V.bDone)
		{
			Active.Add({V.Handle, static_cast<float>(V.Cursor) / V.Samples->Num(), V.Duck, V.Timeline});
		}
	}
}

bool FGripMixer::UpdatePreview(UObject* Owner, FSonyPadGripLayerHandle Handle, const FGripLayerParams& Params)
{
	if (!IsValid(Owner) || !Params.IsValid()) { return false; }
	FScopeLock Guard{&Lock};
	for (FVoice& V : Voices)
	{
		if (V.Handle == Handle && V.Owner.Get() == Owner && !V.bDone && !V.bReleasing)
		{
			V.bLoop = Params.bLoop;
			V.Priority = Params.Priority;
			V.Timeline.Configure(Params.Timing);
			if (V.Timeline.Region.IsSet())
			{
				V.Timeline.PositionAt(V.Timeline.Frame, V.Cursor, V.bDone, V.Samples->Num(), 2, V.bLoop);
			}
			else { V.bDone = V.Timeline.Finished(); }
			V.SetLevels(Params.Strength, Params.PanOffset, V.Timeline.Waiting() ? 0.f : .025f);
			return true;
		}
	}
	return false;
}
#endif

int32 FGripMixer::Render(TArrayView<float> Stereo)
{
	if (Stereo.IsEmpty() || Stereo.Num() % 2) { return 0; }
	FMemory::Memzero(Stereo.GetData(), Stereo.Num() * sizeof(float));
	FScopeLock Guard{&Lock};
	if (bClosed) { return 0; }
	for (int32 I = 0; I < Stereo.Num(); I += 2)
	{
		int32 TopPriority = MIN_int32;
		bool bActive = false;
		for (FVoice& V : Voices)
		{
			if (!V.bDone)
			{
				bActive = true;
				if (V.Timeline.Waiting()) { continue; }
				V.Envelope = V.Timeline.Gain((V.Samples->Num() - V.Cursor) / 2, V.bLoop);
				// Leading silence, a muted layer or an empty channel must not bury another effect.
				if (FMath::Abs((*V.Samples)[V.Cursor] * V.Left * V.Envelope) > .0001f ||
					FMath::Abs((*V.Samples)[V.Cursor + 1] * V.Right * V.Envelope) > .0001f)
				{
					TopPriority = FMath::Max(TopPriority, V.Priority);
				}
			}
		}
		if (!bActive)
		{
			// Keep short bursts on the same device stream and let transport filters drain.
			if (TailFrames == 0)
			{
				bClosed = true;
#if WITH_EDITOR
				RecordPreview(Stereo.Left(I));
#endif
				return I / 2;
			}
			--TailFrames;
		}
		else
		{
			TailFrames = Grips::SampleRate / 20;
		}
		float L = 0.f, R = 0.f;
		for (FVoice& V : Voices)
		{
			if (V.bDone) { continue; }
			V.Mix(L, R, TopPriority);
#if WITH_EDITOR
			if (!V.bReleasing) { V.Timeline.WrapPreview(V.Cursor, V.bDone, V.Samples->Num(), 2, V.bLoop); }
#endif
		}
		// Linked peak limiting preserves stereo balance. Release over 50 ms instead of clipping each channel.
		const float Peak = FMath::Max(FMath::Abs(L), FMath::Abs(R));
		Limiter = FMath::Min(Limiter + 1.f / 2400.f, Peak > 1.f ? 1.f / Peak : 1.f);
		Stereo[I] = FMath::Clamp(L * Limiter, -1.f, 1.f);
		Stereo[I + 1] = FMath::Clamp(R * Limiter, -1.f, 1.f);
	}
#if WITH_EDITOR
	RecordPreview(Stereo);
#endif
	return Stereo.Num() / 2;
}
}
