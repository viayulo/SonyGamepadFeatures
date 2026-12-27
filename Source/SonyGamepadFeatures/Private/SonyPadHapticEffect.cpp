#include "SonyPadHapticEffect.h"

#include "Math/UnrealMathUtility.h"
#include "SonyGamepadHaptics.h"
#include "SonyPadGrips.h"

#if WITH_EDITOR
#include "Internationalization/Text.h"
#include "Misc/DataValidation.h"
#endif

bool FSonyPadHapticSettings::IsGripValid() const
{
	switch (Source)
	{
	case ESonyPadHapticSource::Preset:
		return SonyPad::Grips::FPreset{Preset, Strength, Pan, Seed}.IsValid();
	case ESonyPadHapticSource::Pulse:
		return SonyPad::Grips::FPulse{FrequencyHz, Duration, Strength, Pan, Decay}.IsValid();
	case ESonyPadHapticSource::Wave:
		return SonyPad::Grips::ValidLevels(Strength, Pan) && GripLoop.IsValidFor(GripSamples.Num() / 2) &&
			SonyPad::Grips::ValidClip(GripSamples, 2);
	}
	return false;
}

int32 FSonyPadHapticSettings::GripFrameCount() const
{
	switch (Source)
	{
	case ESonyPadHapticSource::Preset: return SonyPad::Grips::FPreset::Frames(Preset);
	case ESonyPadHapticSource::Pulse: return FMath::RoundToInt(Duration * SonyPad::Grips::SampleRate);
	case ESonyPadHapticSource::Wave: return GripSamples.Num() / 2;
	}
	return 0;
}

bool FSonyPadHapticSettings::IsValid() const
{
	return IsGripValid() && SpeakerLoop.IsValidFor(SpeakerSamples.Num()) && (SpeakerSamples.IsEmpty() ||
		(SonyPad::Grips::ValidLevels(SpeakerVolume, 0.f) && SonyPad::Grips::ValidClip(SpeakerSamples, 1)));
}

ESonyPadResult FSonyPadHapticSettings::Generate(TArray<float>& Samples, float StrengthScale, float PanOffset) const
{
	if (!IsGripValid() || !SonyPad::Grips::ValidLevels(StrengthScale, PanOffset))
	{
		Samples.Reset();
		return ESonyPadResult::InvalidArgument;
	}
	const float Level = Strength * StrengthScale;
	const float Balance = FMath::Clamp(Pan + PanOffset, -1.f, 1.f);
	switch (Source)
	{
	case ESonyPadHapticSource::Preset:
		return USonyGamepadHaptics::GenerateGripPreset(Preset, Samples, Level, Balance, Seed);
	case ESonyPadHapticSource::Pulse:
		return USonyGamepadHaptics::GenerateGripPulse(Samples, FrequencyHz, Duration, Level, Balance, Decay);
	case ESonyPadHapticSource::Wave:
		Samples = GripSamples;
		SonyPad::Grips::ApplyLevels(Samples, Level, Balance);
		return ESonyPadResult::Success;
	}
	Samples.Reset();
	return ESonyPadResult::InvalidArgument;
}

ESonyPadResult FSonyPadHapticSettings::GenerateSpeaker(TArray<float>& Mono, float VolumeScale) const
{
	if (!SonyPad::Grips::ValidLevels(SpeakerVolume, 0.f) || !SonyPad::Grips::ValidLevels(VolumeScale, 0.f) ||
		!SonyPad::Grips::ValidClip(SpeakerSamples, 1))
	{
		Mono.Reset();
		return ESonyPadResult::InvalidArgument;
	}
	Mono = SpeakerSamples;
	for (float& Value : Mono)
	{
		Value *= SpeakerVolume * VolumeScale;
	}
	return ESonyPadResult::Success;
}

ESonyPadResult USonyPadHapticEffect::GenerateGripEffect(TArray<float>& Samples) const
{
	return Settings.Generate(Samples);
}

ESonyPadResult USonyPadHapticEffect::GenerateSpeakerCue(TArray<float>& MonoSamples) const
{
	return Settings.GenerateSpeaker(MonoSamples);
}

#if WITH_EDITOR
EDataValidationResult USonyPadHapticEffect::IsDataValid(FDataValidationContext& Context) const
{
	const auto Base = Super::IsDataValid(Context);
	if (!Settings.IsValid())
	{
		Context.AddError(NSLOCTEXT("SonyGamepad", "InvalidHapticSettings",
			"Check the grip source, strength, pan, loop points and speaker volume. Import WAV tracks in the Sony Gamepad Tester (60 s maximum)."));
		return EDataValidationResult::Invalid;
	}
	return Base == EDataValidationResult::Invalid ? Base : EDataValidationResult::Valid;
}
#endif
