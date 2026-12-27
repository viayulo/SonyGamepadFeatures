#pragma once

#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadMixTimeline.h"

namespace SonyPad::TimelineView
{
[[nodiscard]] inline bool ValidName(const FString& Name)
{
	return !Name.TrimStartAndEnd().IsEmpty() && !Name.Contains(TEXT("\n")) && !Name.Contains(TEXT("\r"));
}

// Both tester rulers use reversible powers of two and a minimum visible span of 20 ms.
[[nodiscard]] inline float MaxZoom(float Seconds)
{
	float Factor = 1.f;
	while (Factor < 256.f && Seconds >= Factor * .04f) { Factor *= 2.f; }
	return Factor;
}

inline void ZoomAt(float Seconds, float Factor, float Anchor, float& Zoom, float& Offset)
{
	if (!FMath::IsFinite(Factor) || !FMath::IsFinite(Anchor)) { return; }
	const float Span = Seconds / Zoom;
	const float Fraction = FMath::Clamp((Anchor - Offset) / Span, 0.f, 1.f);
	Zoom = FMath::Clamp(Factor, 1.f, MaxZoom(Seconds));
	Offset = FMath::Clamp(Offset + Fraction * (Span - Seconds / Zoom), 0.f, Seconds - Seconds / Zoom);
}

[[nodiscard]] inline float Snap(float Seconds, int32 Milliseconds)
{
	if (Milliseconds <= 0 || !FMath::IsFinite(Seconds)) { return Seconds; }
	return FMath::RoundToFloat(Seconds * 1000.f / Milliseconds) * Milliseconds / 1000.f;
}

[[nodiscard]] inline FMixLoopRegion Region(float First, float End, float Duration)
{
	const auto Frame = [Duration](float Seconds)
	{
		const double Time = FMath::Clamp(Seconds, 0.f, Duration);
		return static_cast<int32>(FMath::Min<int64>(MAX_int32, FMath::RoundToInt64(Time * Grips::SampleRate)));
	};
	const FMixLoopRegion Next{Frame(First), Frame(End)};
	return Next.End - Next.First < Grips::SampleRate / 1000 ? FMixLoopRegion{} : Next;
}
}
