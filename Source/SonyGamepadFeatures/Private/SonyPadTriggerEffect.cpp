#include "SonyPadTriggerEffect.h"

#include "Math/UnrealMathUtility.h"

#if WITH_EDITOR
#include "Internationalization/Text.h"
#include "Misc/DataValidation.h"
#endif

namespace
{
// Keep the four original tester responses, including their starting values when switching modes.
[[nodiscard]] FSonyPadTriggerEffect PresetResponse(ESonyPadTriggerPreset Preset)
{
	using enum ESonyPadTriggerPreset;
	using enum ESonyPadTriggerMode;
	switch (Preset)
	{
	//                   Mode       Start  End  Strength  Frequency
	case Soft:        return {Feedback,  2, 6, 3, 12};
	case Rifle:       return {Weapon,    2, 6, 7, 12};
	case Pulse:       return {Vibration, 3, 6, 6, 24};
	case Bow:         return {Feedback,  4, 7, 8, 12};
	case Handgun:     return {Weapon,    2, 5, 5, 12};
	case Shotgun:     return {Weapon,    2, 5, 8, 12};
	case MachineGun:  return {Vibration, 1, 6, 8, 10};
	case BowDraw:     return {Feedback,  1, 6, 5, 12};
	case BowTension:  return {Vibration, 1, 6, 3, 12};
	case Chainsaw:    return {Vibration, 2, 6, 5, 36};
	case Accelerator: return {Feedback,  0, 6, 2, 12};
	case Brake:       return {Feedback,  1, 6, 7, 12};
	default:          return {};
	}
}

[[nodiscard]] bool ValidResponse(const FSonyPadTriggerEffect& Effect)
{
	if (Effect.Strength < 1 || Effect.Strength > 8 || Effect.Position < 0 || Effect.Position > 9) { return false; }
	switch (Effect.Mode)
	{
	case ESonyPadTriggerMode::Feedback: return true;
	case ESonyPadTriggerMode::Weapon:
		return Effect.Position >= 2 && Effect.Position < Effect.EndPosition && Effect.EndPosition <= 8;
	case ESonyPadTriggerMode::Vibration: return Effect.Frequency >= 1 && Effect.Frequency <= 255;
	default: return false;
	}
}
}

ESonyPadResult USonyGamepadTriggers::MakeTriggerPreset(ESonyPadTriggerPreset Preset, FSonyPadTriggerEffect& Effect,
	float StrengthScale)
{
	FSonyPadTriggerProfile Profile;
	Profile.Preset = Preset;
	return Profile.Resolve(Effect, StrengthScale) ? ESonyPadResult::Success : ESonyPadResult::InvalidArgument;
}

bool FSonyPadTriggerProfile::Resolve(FSonyPadTriggerEffect& Out, float StrengthScale) const
{
	const auto Source = bUsePreset ? PresetResponse(Preset) : Custom;
	Out = {};
	if (!FMath::IsFinite(StrengthScale) || StrengthScale < 0.f || StrengthScale > 1.f || !ValidResponse(Source))
	{
		return false;
	}
	if (StrengthScale > 0.f)
	{
		Out = Source;
		// Level zero turns a trigger off. Keep even a very light positive setting active.
		Out.Strength = FMath::Max(1, FMath::RoundToInt(Source.Strength * StrengthScale));
	}
	return true;
}

bool FSonyPadTriggerSettings::Resolve(FSonyPadTriggerEffect& Left, FSonyPadTriggerEffect& Right, float StrengthScale) const
{
	Left = Right = {};
	if (Target > ESonyPadTriggerTarget::Both || !FMath::IsFinite(Duration) || Duration <= 0.f || Duration > 60.f)
	{
		return false;
	}
	FSonyPadTriggerEffect Primary, Secondary;
	if (!Effect.Resolve(Primary, StrengthScale) || (IsSplit() && !RightEffect.Resolve(Secondary, StrengthScale)))
	{
		return false;
	}
	if (Target != ESonyPadTriggerTarget::Right) { Left = Primary; }
	if (Target != ESonyPadTriggerTarget::Left) { Right = IsSplit() ? Secondary : Primary; }
	return true;
}

bool FSonyPadTriggerSettings::IsValid() const
{
	FSonyPadTriggerEffect Left, Right;
	return Resolve(Left, Right);
}

ESonyPadResult USonyPadTriggerEffectAsset::ResolveTriggerEffect(FSonyPadTriggerEffect& Left, FSonyPadTriggerEffect& Right,
	float StrengthScale) const
{
	return Settings.Resolve(Left, Right, StrengthScale) ? ESonyPadResult::Success : ESonyPadResult::InvalidArgument;
}

#if WITH_EDITOR
EDataValidationResult USonyPadTriggerEffectAsset::IsDataValid(FDataValidationContext& Context) const
{
	const auto Base = Super::IsDataValid(Context);
	if (!Settings.IsValid())
	{
		Context.AddError(NSLOCTEXT("SonyGamepad", "InvalidTriggerSettings",
			"Choose a trigger target and duration above zero through 60 seconds. Each active response needs strength 1–8 "
			"and position 0–9. Weapon needs 2 ≤ start < end ≤ 8. Vibration needs frequency 1–255. Off is for stopping."));
		return EDataValidationResult::Invalid;
	}
	return Base == EDataValidationResult::Invalid ? Base : EDataValidationResult::Valid;
}
#endif
