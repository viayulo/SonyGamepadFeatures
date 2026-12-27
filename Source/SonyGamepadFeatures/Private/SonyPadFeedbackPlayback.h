#pragma once

#include "SonyGamepadTypes.h"
#include "SonyPadFeedbackTimeline.h"

struct FSonyPadFeedbackSettings;

namespace SonyPad
{
// A synchronous game-thread view. Validate large sample buffers once before looking up the selected device.
struct FFeedbackRequest
{
	explicit FFeedbackRequest(const FSonyPadFeedbackSettings& Source, float TriggerScale = 1.f,
		float GripScale = 1.f, float SpeakerScale = 1.f, float StartSeconds = 0.f);

	const FSonyPadFeedbackSettings& Settings;
	FFeedbackTimeline Timeline;
	int64 Frame = 0;
	float GripLevel = 0.f;
	float SpeakerLevel = 0.f;
	bool bValid = false;

#if WITH_EDITOR
	struct FSingleCue { int32 Index; };
	FFeedbackRequest(const FSonyPadFeedbackSettings& Source, FSingleCue Cue) : Settings{Source}
	{
		bValid = Timeline.BuildCuePreview(Source, Cue.Index);
	}
	[[nodiscard]] bool SetPreviewRegion(FMixLoopRegion Region)
	{
		if (!bValid) { return false; }
		if (Region == FMixLoopRegion{}) { return true; }
		if (!Timeline.SelectRegion(Region)) { return false; }
		Frame = Region.First;
		if (!Timeline.GripEnd) { GripLevel = 0.f; }
		if (!Timeline.Speaker.End) { SpeakerLevel = 0.f; }
		return true;
	}
#endif

	[[nodiscard]] bool Audio() const { return Timeline.Audio(Frame); }
	[[nodiscard]] bool Silent() const { return Timeline.End == 0; }
};
}
