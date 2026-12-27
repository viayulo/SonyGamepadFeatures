#include "SonyPadHapticMix.h"

#include "Math/UnrealMathUtility.h"
#include "SonyGamepadTypes.h"
#include "SonyPadGripMixer.h"
#include "SonyPadGrips.h"

#if WITH_EDITOR
#include "Internationalization/Text.h"
#include "Misc/DataValidation.h"
#endif

bool FSonyPadMixTiming::IsValid() const
{
	const auto Valid = [](float Time, float Max) { return FMath::IsFinite(Time) && Time >= 0.f && Time <= Max; };
	return Valid(StartDelaySeconds, 60.f) && Valid(DurationSeconds, 60.f) &&
		Valid(FadeInSeconds, SonyPad::Grips::MaxSeconds) && Valid(FadeOutSeconds, SonyPad::Grips::MaxSeconds);
}

bool FSonyPadMixSpeaker::IsValid() const
{
	return Timing.IsValid() && SonyPad::Grips::ValidLevels(Volume, 0.f) && WaveLoop.IsValidFor(Samples.Num()) &&
		(Samples.IsEmpty() ? FileName.IsEmpty() : SonyPad::Grips::ValidClip(Samples, 1));
}

bool USonyPadHapticMix::IsMixValid() const
{
	return AreGripsValid() && Speaker.IsValid();
}

bool USonyPadHapticMix::AreGripsValid() const
{
	return !Layers.IsEmpty() && Layers.Num() <= SonyPad::FGripMixer::MaxLayers &&
		!Layers.ContainsByPredicate([](const auto& Layer) { return !Layer.IsValid(); });
}

bool USonyPadHapticMix::HasSolo() const
{
	return Layers.ContainsByPredicate([](const auto& Layer) { return Layer.bSolo; });
}

#if WITH_EDITOR
EDataValidationResult USonyPadHapticMix::IsDataValid(FDataValidationContext& Context) const
{
	const auto Base = Super::IsDataValid(Context);
	if (!Speaker.IsValid())
	{
		Context.AddError(NSLOCTEXT("SonyGamepad", "BadMixSpeaker",
			"Check speaker volume, timing and WAV data in Live Mixer."));
		return EDataValidationResult::Invalid;
	}
	if (Layers.IsEmpty() || Layers.Num() > SonyPad::FGripMixer::MaxLayers)
	{
		Context.AddError(NSLOCTEXT("SonyGamepad", "MixLayerCount", "A Sony Haptic Mix needs one to eight grip layers."));
		return EDataValidationResult::Invalid;
	}
	for (int32 Index = 0; Index < Layers.Num(); ++Index)
	{
		if (!Layers[Index].IsValid())
		{
			Context.AddError(FText::Format(NSLOCTEXT("SonyGamepad", "BadMixLayer",
				"Layer {0} has invalid grip settings. Check its source, timing, strength and pan."), Index + 1));
			return EDataValidationResult::Invalid;
		}
	}
	return Base == EDataValidationResult::Invalid ? Base : EDataValidationResult::Valid;
}
#endif
