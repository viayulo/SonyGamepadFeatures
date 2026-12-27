#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "SonyGamepadTypes.h"
#include "SonyPadMixTimeline.h"

namespace SonyPad::Grips
{
inline constexpr int32 SamplesPerSecond = 2 * SampleRate;
inline constexpr int32 MaxSeconds = 5;

[[nodiscard]] bool ValidLevels(float Strength, float Pan);
void ApplyLevels(TArray<float>& Samples, float Strength, float Pan);

[[nodiscard]] inline bool ValidClip(TConstArrayView<float> Samples, int32 Channels)
{
	return !Samples.IsEmpty() && Samples.Num() <= MaxClipFrames * Channels && Samples.Num() % Channels == 0 &&
		!Samples.ContainsByPredicate([](float V) { return !FMath::IsFinite(V) || FMath::Abs(V) > 1.f; });
}

[[nodiscard]] inline double PairTimeout(int32 MonoSamples, int32 StereoSamples)
{
	return static_cast<double>(FMath::Max(MonoSamples, StereoSamples / 2)) / SampleRate + .5;
}

// Validate before routing so unsupported devices never pay for synthesis.
struct FPreset
{
	ESonyPadGripPreset Preset;
	float Strength;
	float Pan;
	int32 Seed;

	[[nodiscard]] static int32 Frames(ESonyPadGripPreset Value);

	[[nodiscard]] bool IsValid() const;
	void Render(TArray<float>& Samples) const;
};

struct FPulse
{
	float FrequencyHz;
	float Duration;
	float Strength;
	float Pan;
	float Decay;

	[[nodiscard]] bool IsValid() const;
	void Render(TArray<float>& Samples) const;
};
}
