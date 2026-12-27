#pragma once

#if WITH_EDITOR
#include "SonyPadDiagnostics.h"
#include "SonyPadState.h"

namespace SonyPad
{
class FInspector final : public IDiagnostics
{
public:
	virtual void Poll() override;
	virtual void Suspend() override;
	virtual void Select(int32 Id) override;
	virtual void Recenter() override;
	virtual void ResetOrientation() override;
	virtual void SetMotionFilters(bool bTiltCorrection, bool bGyroDeadband) override;
	virtual void ClearHistory() override;
	virtual void Stop() override;
	virtual void StopSlot(ESlot Slot) override;
	[[nodiscard]] virtual ESonyPadResult Test(ESlot Slot, FColor Color, FSonyPadTriggerEffect Trigger) override;
	[[nodiscard]] virtual ESonyPadResult TestTriggers(FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
		float Duration, ESonyPadTriggerTarget Target) override;
	[[nodiscard]] virtual ESonyPadResult PreviewFeedback(const FSonyPadFeedbackSettings& Settings, float StartSeconds = 0.f, FMixLoopRegion Region = {}) override;
	[[nodiscard]] virtual ESonyPadResult PreviewFeedbackCue(const FSonyPadFeedbackSettings& Settings, int32 Index) override;
	[[nodiscard]] virtual ESonyPadResult UpdateFeedbackTriggers(const FFeedbackTimeline& Timeline) override;
	[[nodiscard]] virtual ESonyPadResult ControlFeedback(EFeedbackControl Control, float Seconds = 0.f) override;
	virtual void StopFeedback() override;
	[[nodiscard]] virtual ESonyPadResult TestRumble(float Low, float High) override;
	[[nodiscard]] virtual ESonyPadResult TestHaptics(float Amplitude, float FrequencyHz) override;
	[[nodiscard]] virtual ESonyPadResult PreviewGrips(TConstArrayView<float> Stereo, bool bLoop) override;
	[[nodiscard]] virtual ESonyPadResult PreviewLoop(TConstArrayView<float> Stereo, FSonyPadWaveLoop GripLoop,
		TConstArrayView<float> Mono, FSonyPadWaveLoop SpeakerLoop) override;
	[[nodiscard]] virtual ESonyPadResult PreviewMix(const TSharedRef<FGripMixer>& Mixer,
		TSharedPtr<FMixSpeaker> Speaker = {}) override;
	[[nodiscard]] virtual ESonyPadResult PreviewCue(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) override;
	[[nodiscard]] virtual ESonyPadResult TestSpeaker(float Amplitude) override;

	// Also used with isolated devices in editor automation.
	void Refresh(IBackend& Source, double Now);
	[[nodiscard]] ESonyPadResult Apply(IBackend& Source, FOutput Output, double Now);
	[[nodiscard]] ESonyPadResult ApplyFeedback(IBackend& Source, const FSonyPadFeedbackSettings& Settings, double Now,
		float StartSeconds = 0.f, FMixLoopRegion Region = {});
	[[nodiscard]] ESonyPadResult ApplyFeedbackCue(IBackend& Source, const FSonyPadFeedbackSettings& Settings, int32 Index, double Now);
	[[nodiscard]] ESonyPadResult ApplyFeedbackTriggers(const FFeedbackTimeline& Timeline, double Now);
	[[nodiscard]] ESonyPadResult MoveFeedback(EFeedbackControl Control, double Now, float Seconds = 0.f);
	[[nodiscard]] ESonyPadResult ApplyPairedMix(IBackend& Source, const TSharedRef<FGripMixer>& Mixer,
		const TSharedRef<FMixSpeaker>& Speaker, double Now);
	[[nodiscard]] ESonyPadResult ApplyCue(IBackend& Source, TConstArrayView<float> Mono, TConstArrayView<float> Stereo, double Now);
	[[nodiscard]] ESonyPadResult ApplyLoop(IBackend& Source, TConstArrayView<float> Stereo, FSonyPadWaveLoop GripLoop,
		TConstArrayView<float> Mono, FSonyPadWaveLoop SpeakerLoop, double Now);
	[[nodiscard]] ESonyPadResult ApplyTriggers(IBackend& Source, FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
		double Now, float Duration = 3.f, ESonyPadTriggerTarget Target = ESonyPadTriggerTarget::Both);

private:
	void Detach();
	void UpdateDisplay(double Now);
	[[nodiscard]] ESonyPadResult StartFeedback(IBackend& Source, FFeedbackRequest& Request, double Now, FMixLoopRegion Region = {});
	void UpdateFeedback(double Now);
	void ClearFeedbackView();
	FSonyPadFeedbackHandle Feedback;
	FFeedbackTimeline FeedbackTimeline;
	[[nodiscard]] bool CanInspect() const;

	TSharedPtr<IController> Current;
	FState State;
	FEffects Effects;
	TArray<FSample> Samples;
	int32 Wanted = 0;
	bool bAutoSelect = true;
	bool bManual = false;
};
}
#endif
