#include "SonyGamepadHaptics.h"

#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadGrips.h"

namespace SonyPad::Grips
{
[[nodiscard]] bool ValidLevels(float Strength, float Pan)
{
	return FMath::IsFinite(Strength) && Strength >= 0.f && Strength <= 1.f &&
		FMath::IsFinite(Pan) && Pan >= -1.f && Pan <= 1.f;
}

// Linear balance keeps both grips at full level in the center.
void ApplyLevels(TArray<float>& Samples, float Strength, float Pan)
{
	const float Left = Strength * FMath::Min(1.f, 1.f - Pan);
	const float Right = Strength * FMath::Min(1.f, 1.f + Pan);
	for (int32 I = 0; I < Samples.Num(); I += 2)
	{
		Samples[I] *= Left;
		Samples[I + 1] *= Right;
	}
}

namespace
{
constexpr int32 FramesPerMs = SampleRate / 1000;

// Fade even sustained or non-integral cycles to zero at both ends of each layer.
[[nodiscard]] float Taper(int32 Frame, int32 Frames, int32 FadeFrames)
{
	const int32 Edge = FMath::Min(Frame, Frames - 1 - Frame);
	return FMath::Min(1.f, static_cast<float>(Edge) / FadeFrames);
}

void AddTone(TArray<float>& Samples, int32 Start, int32 Frames, float Hz, float Level, float Damping, float Pan = 0.f)
{
	check(Start >= 0 && Frames > 0 && (Start + Frames) * 2 <= Samples.Num());
	const float Step = UE_TWO_PI * Hz / SampleRate;
	const float Falloff = FMath::Exp(-Damping / Frames);
	const float Left = FMath::Min(1.f, 1.f - Pan);
	const float Right = FMath::Min(1.f, 1.f + Pan);
	for (int32 I = 0; I < Frames; ++I)
	{
		const float Value = Level * Taper(I, Frames, 2 * FramesPerMs) * FMath::Sin(Step * I);
		Samples[2 * (Start + I)] += Value * Left;
		Samples[2 * (Start + I) + 1] += Value * Right;
		Level *= Falloff;
	}
}

// Remove slow drift and cascade low-pass stages before normalizing the noise layer.
void FillNoise(TArray<float>& Samples, FRandomStream& Random, float CutoffHz, float Level, int32 FadeMs, float Damping)
{
	const int32 Frames = Samples.Num() / 2;
	const float LowPass = 1.f - FMath::Exp(-UE_TWO_PI * CutoffHz / SampleRate);
	const float Drift = 1.f - FMath::Exp(-UE_TWO_PI * 20.f / SampleRate);
	const float Falloff = FMath::Exp(-Damping / Frames);
	float Stages[3]{};
	float Mean = 0.f;
	float Peak = 0.f;
	float Envelope = 1.f;
	for (int32 I = 0; I < Frames; ++I)
	{
		float Value = 2.f * Random.GetFraction() - 1.f;
		for (float& Stage : Stages)
		{
			Stage += LowPass * (Value - Stage);
			Value = Stage;
		}
		Mean += Drift * (Value - Mean);
		Value = (Value - Mean) * Envelope * Taper(I, Frames, FadeMs * FramesPerMs);
		Samples[2 * I] = Samples[2 * I + 1] = Value;
		Peak = FMath::Max(Peak, FMath::Abs(Value));
		Envelope *= Falloff;
	}
	const float Scale = Level / FMath::Max(Peak, UE_SMALL_NUMBER);
	for (float& Sample : Samples)
	{
		Sample *= Scale;
	}
}

template <typename TEffect>
[[nodiscard]] ESonyPadResult Generate(const TEffect& Effect, TArray<float>& Samples)
{
	if (!Effect.IsValid())
	{
		Samples.Reset();
		return ESonyPadResult::InvalidArgument;
	}
	Effect.Render(Samples);
	return ESonyPadResult::Success;
}
}

bool FPulse::IsValid() const
{
	return ValidLevels(Strength, Pan) && FMath::IsFinite(FrequencyHz) && FrequencyHz >= 10.f && FrequencyHz <= 400.f &&
		FMath::IsFinite(Duration) && Duration >= .005f && Duration <= MaxSeconds &&
		FMath::IsFinite(Decay) && Decay >= 0.f && Decay <= 1.f;
}

void FPulse::Render(TArray<float>& Samples) const
{
	const int32 Frames = FMath::RoundToInt(Duration * SampleRate);
	Samples.Reset();
	Samples.AddZeroed(2 * Frames);
	AddTone(Samples, 0, Frames, FrequencyHz, Strength, 6.f * Decay, Pan);
}

bool FPreset::IsValid() const
{
	return Preset <= ESonyPadGripPreset::SurfaceFriction && ValidLevels(Strength, Pan);
}

int32 FPreset::Frames(ESonyPadGripPreset Value)
{
	switch (Value)
	{
	case ESonyPadGripPreset::LightHit: return 15 * FramesPerMs;
	case ESonyPadGripPreset::HeavyHit: return 15 * FramesPerMs + 5 * SampleRate / 30;
	case ESonyPadGripPreset::Explosion: return 450 * FramesPerMs;
	case ESonyPadGripPreset::MetalTap: return 195 * FramesPerMs;
	case ESonyPadGripPreset::Footstep: return 100 * FramesPerMs;
	case ESonyPadGripPreset::Rain: return 800 * FramesPerMs;
	case ESonyPadGripPreset::Wind: return SampleRate;
	case ESonyPadGripPreset::SurfaceFriction: return 500 * FramesPerMs;
	default: return 0;
	}
}

void FPreset::Render(TArray<float>& Samples) const
{
	Samples.Reset();
	FRandomStream Random{Seed};
	constexpr int32 Hit = 15 * FramesPerMs;
	Samples.AddZeroed(2 * Frames(Preset));
	const auto BeginHit = [&]()
	{
		AddTone(Samples, 0, Hit, 200.f, 1.f, .6f);
	};
	switch (Preset)
	{
	case ESonyPadGripPreset::LightHit:
		BeginHit();
		break;
	case ESonyPadGripPreset::HeavyHit:
	{
		constexpr int32 Tail = 5 * SampleRate / 30;
		BeginHit();
		AddTone(Samples, Hit, Tail, 30.f, .88f, 2.5f);
		break;
	}
	case ESonyPadGripPreset::Explosion:
		FillNoise(Samples, Random, 160.f, .32f, 12, 3.5f);
		AddTone(Samples, 0, 150 * FramesPerMs, 60.f, .68f, 3.f);
		break;
	case ESonyPadGripPreset::MetalTap:
		BeginHit();
		AddTone(Samples, Hit, 180 * FramesPerMs, 280.f, .68f, 3.3f);
		break;
	case ESonyPadGripPreset::Footstep:
		AddTone(Samples, 0, 75 * FramesPerMs, 80.f, 1.f, 2.8f);
		AddTone(Samples, 50 * FramesPerMs, 50 * FramesPerMs, 140.f, .44f, 2.f);
		break;
	case ESonyPadGripPreset::Rain:
		for (int32 Ms = 0; Ms + 20 <= 800; Ms += Random.RandRange(24, 75))
		{
			const float Hz = 100.f + 200.f * Random.GetFraction();
			const float Level = .3f + .5f * Random.GetFraction();
			const float Side = 1.6f * Random.GetFraction() - .8f;
			AddTone(Samples, Ms * FramesPerMs, 20 * FramesPerMs, Hz, Level, 2.2f, Side);
		}
		break;
	case ESonyPadGripPreset::Wind:
		FillNoise(Samples, Random, 85.f, .65f, 350, 0.f);
		break;
	case ESonyPadGripPreset::SurfaceFriction:
		FillNoise(Samples, Random, 290.f, .8f, 20, 0.f);
		break;
	}
	ApplyLevels(Samples, Strength, Pan);
}
}

ESonyPadResult USonyGamepadHaptics::GenerateGripPreset(ESonyPadGripPreset Preset, TArray<float>& Samples,
	float Strength, float Pan, int32 Seed)
{
	return SonyPad::Grips::Generate(SonyPad::Grips::FPreset{Preset, Strength, Pan, Seed}, Samples);
}

ESonyPadResult USonyGamepadHaptics::GenerateGripPulse(TArray<float>& Samples, float FrequencyHz, float Duration,
	float Strength, float Pan, float Decay)
{
	return SonyPad::Grips::Generate(SonyPad::Grips::FPulse{FrequencyHz, Duration, Strength, Pan, Decay}, Samples);
}
