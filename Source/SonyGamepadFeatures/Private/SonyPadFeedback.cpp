#include "SonyPadFeedback.h"

#include "SonyPadFeedbackPlayback.h"
#include "SonyPadGrips.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Object.h"

#if WITH_EDITOR
#include "Internationalization/Text.h"
#include "Misc/DataValidation.h"
#endif

namespace
{
[[nodiscard]] bool ValidSource(const FSonyPadFeedbackSettings& Source)
{
	if (!SonyPad::Grips::ValidLevels(Source.TriggerScale, 0.f) ||
		!SonyPad::Grips::ValidLevels(Source.GripScale, Source.PanOffset) ||
		!SonyPad::Grips::ValidLevels(Source.SpeakerScale, 0.f)) { return false; }
	if (Source.HapticEffect)
	{
		return !Source.HapticMix && IsValid(Source.HapticEffect.Get()) && Source.HapticEffect->Settings.IsValid();
	}
	return IsValid(Source.HapticMix.Get()) && Source.HapticMix->IsMixValid();
}
}

SonyPad::FFeedbackRequest::FFeedbackRequest(const FSonyPadFeedbackSettings& Source, float TriggerScale,
	float GripScale, float SpeakerScale, float StartSeconds) : Settings{Source}, Frame{FFeedbackTimeline::Frames(StartSeconds)}
{
	if (Frame < 0 || !Grips::ValidLevels(TriggerScale, 0.f) || !Grips::ValidLevels(GripScale, 0.f) ||
		!Grips::ValidLevels(SpeakerScale, 0.f) || !ValidSource(Source) ||
		!Timeline.Build(Source, TriggerScale, GripScale, SpeakerScale) || (Frame > 0 && Frame >= Timeline.End)) { return; }
	GripLevel = Timeline.GripEnd ? GripScale * Source.GripScale : 0.f;
	SpeakerLevel = Timeline.Speaker.End ? SpeakerScale * Source.SpeakerScale : 0.f;
	bValid = true;
}

bool FSonyPadFeedbackSettings::IsValid() const
{
	return SonyPad::FFeedbackRequest{*this}.bValid;
}

float USonyPadFeedback::GetFeedbackDuration() const
{
	const SonyPad::FFeedbackRequest Request{Settings};
	if (!Request.bValid) { return 0.f; }
	return Request.Timeline.End == MAX_int64 ? -1.f : SonyPad::FFeedbackTimeline::Seconds(Request.Timeline.End);
}

bool FSonyPadFeedbackSettings::HasGrips() const
{
	if (GripScale <= 0.f) { return false; }
	if (HapticEffect) { return HapticEffect->Settings.Strength > 0.f; }
	return HapticMix && HapticMix->Layers.ContainsByPredicate(
		[bSolo = HapticMix->HasSolo()](const auto& Row) { return Row.Enabled(bSolo); });
}

bool FSonyPadFeedbackSettings::HasSpeaker() const
{
	if (SpeakerScale <= 0.f) { return false; }
	if (!HapticEffect) { return HapticMix && HapticMix->Speaker.Enabled(); }
	const auto& Effect = HapticEffect->Settings;
	return !Effect.SpeakerSamples.IsEmpty() && Effect.SpeakerVolume > 0.f;
}

#if WITH_EDITOR
EDataValidationResult USonyPadFeedback::IsDataValid(FDataValidationContext& Context) const
{
	const auto Base = Super::IsDataValid(Context);
	if (!Settings.IsValid())
	{
		if (!IsValid(Settings.TriggerEffect.Get()) || !Settings.TriggerEffect->Settings.IsValid())
		{
			Context.AddError(NSLOCTEXT("SonyGamepad", "BadFeedbackTrigger", "Choose a valid Sony Trigger Effect."));
		}
		else if (!!Settings.HapticEffect == !!Settings.HapticMix)
		{
			Context.AddError(NSLOCTEXT("SonyGamepad", "BadFeedbackSource", "Choose exactly one Sony Haptic Effect or Sony Haptic Mix."));
		}
		else if (ValidSource(Settings))
		{
			Context.AddError(NSLOCTEXT("SonyGamepad", "BadFeedbackTiming",
				"Check trigger cue assets, strength (0–1), delays and durations (0–60 s). Cues on the same trigger cannot overlap."));
		}
		else
		{
			Context.AddError(NSLOCTEXT("SonyGamepad", "BadFeedbackLevels",
				"Validate the haptic source and check all scales (0–1) and pan offset (−1 to +1)."));
		}
		return EDataValidationResult::Invalid;
	}
	return Base == EDataValidationResult::Invalid ? Base : EDataValidationResult::Valid;
}
#endif
