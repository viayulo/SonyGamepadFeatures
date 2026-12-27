#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/Quat.h"
#include "SonyGamepadTypes.h"
#include "Subsystems/LocalPlayerSubsystem.h"

#include "SonyGamepadLocalPlayerSubsystem.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

class USonyPadFeedback;
class USonyPadHapticEffect;
class USonyPadHapticMix;
class USonyPadTriggerEffectAsset;

/** Device selection and feedback only. Bind SonyPad_* keys in Enhanced Input for gameplay. */
UCLASS()
class UE_API USonyGamepadLocalPlayerSubsystem final : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;

	/** On the target controller press and release Square, Triangle, Circle within ten seconds. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult BeginPairing();

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	void CancelPairing();

	/** Returns the controllers paired to this player, with their current connection handles. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad")
	TArray<FSonyPadCapabilities> GetDevices() const;

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult GetCapabilities(FSonyPadHandle Handle, FSonyPadCapabilities& Capabilities) const;

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult GetDeviceStatus(FSonyPadHandle Handle, FSonyPadDeviceStatus& Status) const;

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult SelectDevice(FSonyPadHandle Handle);

	/** Restart stationary gyro bias calibration and reset accumulated orientation. Hold the pad still. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult Recenter(FSonyPadHandle Handle);

	/** Retrieve the accumulated controller orientation in pad space (+X forward, +Y right, +Z up). */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult GetOrientation(FSonyPadHandle Handle, FQuat& Orientation) const;

	/** Reset the accumulated controller orientation to identity without clearing learned gyro bias. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult ResetOrientation(FSonyPadHandle Handle);

	/** Configure optional gravity tilt correction (default off) and angular velocity deadband (default on). */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult SetMotionFilters(FSonyPadHandle Handle, bool bEnableTiltCorrection, bool bEnableGyroDeadband = true);

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult SetLightBar(FSonyPadHandle Handle, UObject* Owner, FColor Color, float Duration = 1.0f, int32 Priority = 0);

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult SetTriggerEffect(FSonyPadHandle Handle, UObject* Owner, ESonyPadTrigger Trigger,
		FSonyPadTriggerEffect Effect, float Duration = 1.0f, int32 Priority = 0);

	/** Atomically apply independent L2 and R2 trigger effects in a single report when supported. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult SetTriggerEffects(FSonyPadHandle Handle, UObject* Owner, FSonyPadTriggerEffect LeftEffect,
		FSonyPadTriggerEffect RightEffect, float Duration = 1.0f, int32 Priority = 0);

	/**
	 * Apply a preset to L2, R2 or both triggers on the selected controller.
	 * @param Duration Time in seconds above 0 through 60. Repeat to refresh the timer.
	 * @param StrengthScale Multiply strength by 0–1. Zero skips playback. Positive values use at least level 1.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Triggers",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="StrengthScale,Priority", Keywords="adaptive L2 R2 resistance"))
	[[nodiscard]] ESonyPadResult PlayTriggerPreset(UObject* Owner, ESonyPadTriggerPreset Preset,
		UPARAM(DisplayName="Triggers") ESonyPadTriggerTarget Target = ESonyPadTriggerTarget::Right,
		float Duration = 1.f, float StrengthScale = 1.f, int32 Priority = 0);

	/** Set a different preset on each trigger in one submission. Duration is in seconds up to 60. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Triggers",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="StrengthScale,Priority", Keywords="adaptive L2 R2 both"))
	[[nodiscard]] ESonyPadResult PlayTriggerPresetPair(UObject* Owner, ESonyPadTriggerPreset LeftPreset,
		ESonyPadTriggerPreset RightPreset, float Duration = 1.f, float StrengthScale = 1.f, int32 Priority = 0);

	/**
	 * Play the saved target and response on the selected controller. Both triggers start together for a pair.
	 * @param StrengthScale Multiply both levels by 0–1. Zero skips playback.
	 * @param DurationOverride Leave at zero for the asset duration or choose up to 60 seconds.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Triggers",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="DurationOverride,Priority", Keywords="adaptive L2 R2 asset"))
	[[nodiscard]] ESonyPadResult PlayTriggerEffect(UObject* Owner, const USonyPadTriggerEffectAsset* Effect,
		float StrengthScale = 1.f, float DurationOverride = 0.f, int32 Priority = 0);

	/** Release only this owner's targeted triggers. Safe to call again after expiration or takeover. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Triggers",
		meta=(DefaultToSelf="Owner", Keywords="adaptive L2 R2 release reset"))
	[[nodiscard]] ESonyPadResult StopTriggerEffect(UObject* Owner,
		UPARAM(DisplayName="Triggers") ESonyPadTriggerTarget Target = ESonyPadTriggerTarget::Both);

	/** Check the feedback asset, selected routes and current owners without submitting output or reserving a slot. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Feedback",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="TriggerScale,GripScale,SpeakerScale,Priority,StartSeconds"))
	[[nodiscard]] ESonyPadResult CheckFeedback(UObject* Owner, const USonyPadFeedback* Feedback,
		float TriggerScale = 1.f, float GripScale = 1.f, float SpeakerScale = 1.f, int32 Priority = 0, float StartSeconds = 0.f) const;

	/**
	 * Start a Sony Feedback asset on the selected pad. Trigger cues use separate reports on the game thread.
	 * Audio shares one sample clock. Each scale multiplies its saved level by 0–1.
	 * @param StartSeconds Start at this absolute time, skipping completed cues.
	 * @param Playback Keep this handle for Stop Feedback. Pending means audio was queued.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Feedback",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="TriggerScale,GripScale,SpeakerScale,Priority,StartSeconds",
			Keywords="synchronized adaptive trigger speaker grips haptics"))
	[[nodiscard]] ESonyPadResult PlayFeedback(UObject* Owner, const USonyPadFeedback* Feedback,
		FSonyPadFeedbackHandle& Playback, float TriggerScale = 1.f, float GripScale = 1.f,
		float SpeakerScale = 1.f, int32 Priority = 0, float StartSeconds = 0.f);

	/** Release the outputs and hold this playback's position. Stop Feedback also discards a paused play. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Feedback", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult PauseFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback);

	/** Reacquire the required outputs at the paused frame. A busy route leaves the play paused. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Feedback", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult ResumeFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback);

	/** Move all outputs to the same absolute time. A paused play stays paused. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Feedback", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult SeekFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback, float PositionSeconds);

	/** Read the shared playhead. Finished or superseded plays return Stale Handle. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Feedback", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult GetFeedbackPosition(UObject* Owner, const FSonyPadFeedbackHandle& Playback,
		float& PositionSeconds, bool& bPaused) const;

	/** Release this play's triggers immediately and fade its remaining audio over 0–5 seconds. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Feedback", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult StopFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback,
		float FadeOutSeconds = 0.f);

	/** True while at least one trigger, grip layer or speaker voice still belongs to this play. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Feedback", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] bool IsFeedbackPlaying(UObject* Owner, const FSonyPadFeedbackHandle& Playback) const;

	/** Up to 60 seconds of interleaved 48 kHz floating-point left/right grip samples. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult PlayHapticWaveform(FSonyPadHandle Handle, UObject* Owner, const TArray<float>& Samples, int32 Priority = 0);

	/**
	 * Play once on this player's selected pad. Pending means queued. Requires waveform haptics.
	 * @param Strength Level from 0 (skip playback) to 1.
	 * @param Pan -1 for left only, 0 for both grips, +1 for right only.
	 * @param Seed Change to vary Explosion, Rain, Wind and Surface Friction.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="Priority,Seed", Keywords="vibration haptic impact"))
	[[nodiscard]] ESonyPadResult PlayGripPreset(UObject* Owner, ESonyPadGripPreset Preset,
		float Strength = 0.65f, float Pan = 0.0f, int32 Priority = 0, int32 Seed = 0);

	/**
	 * Play a single sine pulse on this player's selected pad. Pending means queued.
	 * @param FrequencyHz Carrier frequency in Hz (10 to 400).
	 * @param Duration Length in seconds (0.005 to 5).
	 * @param Strength Level from 0 (skip playback) to 1.
	 * @param Pan -1 for left only, 0 for both grips, +1 for right only.
	 * @param Decay 0 sustains the tone, 1 fades it rapidly. Both ends are always tapered.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="Decay,Priority", Keywords="vibration haptic sine"))
	[[nodiscard]] ESonyPadResult PlayGripPulse(UObject* Owner, float FrequencyHz = 120.0f, float Duration = 0.1f,
		float Strength = 0.65f, float Pan = 0.0f, float Decay = 0.35f, int32 Priority = 0);

	/**
	 * Play only the grips of a Sony Haptic Effect once on the selected pad. Pending means queued.
	 * @param StrengthScale Multiply the authored strength by 0–1 without modifying the asset.
	 * @param PanOffset Add a signed offset (-1 to +1) to the authored pan. The result stops at either grip.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="Priority", Keywords="vibration haptic asset"))
	[[nodiscard]] ESonyPadResult PlayGripEffect(UObject* Owner, const USonyPadHapticEffect* Effect,
		float StrengthScale = 1.0f, float PanOffset = 0.0f, int32 Priority = 0);

	/** Queue speaker and grips on a shared clock. Requires a speaker WAV and both routes. Scales range from 0 to 1. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="PanOffset,Priority", Keywords="play speaker grips WAV synchronized"))
	[[nodiscard]] ESonyPadResult PlaySynchronizedEffect(UObject* Owner, const USonyPadHapticEffect* Effect,
		float StrengthScale = 1.0f, float SpeakerScale = 1.0f, float PanOffset = 0.0f, int32 Priority = 0);

	/** Stop this owner's current speaker and grip slots on the selected controller. Leaves light and triggers alone. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult StopSynchronizedEffect(UObject* Owner);

	/**
	 * Add a grip effect to the selected pad's mix. Each call returns a separate layer, even for the same owner.
	 * Loop plays the intro once, then repeats the embedded WAV loop or the whole clip until stopped. The speaker stays silent.
	 * @param StrengthScale Multiplier for the authored strength (0–1). Zero starts a muted layer.
	 * @param PanOffset Offset from the authored pan (-1 to +1).
	 * @param Priority Higher priorities reduce lower layers and can replace a lower layer if all eight are occupied.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="FadeInSeconds,Priority", Keywords="mix loop vibration asset"))
	[[nodiscard]] ESonyPadResult PlayGripLayer(UObject* Owner, const USonyPadHapticEffect* Effect,
		FSonyPadGripLayerHandle& Layer, bool bLoop = false, float StrengthScale = 1.0f, float PanOffset = 0.0f,
		float FadeInSeconds = 0.0f, int32 Priority = 0);

	/** Add a preset to the mix without creating an asset. Enable Loop for continuous playback. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="FadeInSeconds,Priority,Seed", Keywords="mix loop vibration wind"))
	[[nodiscard]] ESonyPadResult PlayGripPresetLayer(UObject* Owner, ESonyPadGripPreset Preset,
		FSonyPadGripLayerHandle& Layer, bool bLoop = false, float Strength = 0.65f, float Pan = 0.0f,
		float FadeInSeconds = 0.0f, int32 Priority = 0, int32 Seed = 0);

	/** Add up to 60 seconds of interleaved stereo 48 kHz samples in [-1, 1]. Accepts Generate Grip Pulse output. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="FadeInSeconds,Priority", Keywords="mix loop vibration pulse PCM"))
	[[nodiscard]] ESonyPadResult PlayGripWaveformLayer(UObject* Owner, const TArray<float>& Samples,
		FSonyPadGripLayerHandle& Layer, bool bLoop = false, float StrengthScale = 1.0f, float Pan = 0.0f,
		float FadeInSeconds = 0.0f, int32 Priority = 0);

	/**
	 * Schedule enabled grip layers on one clock using their saved delays, lengths and fades.
	 * Pending returns a playback handle that also controls layers waiting for their start.
	 * Muted, solo-excluded and zero-strength rows are skipped. A silent mix returns Success with no handle.
	 * @param StrengthScale Multiply authored strengths by 0–1.
	 * @param PanOffset Offset each authored pan by -1 to +1.
	 * @param FadeInSeconds Additional 0–5 second level ramp from each layer's first sample.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="FadeInSeconds", Keywords="live mixer vibration grip layers asset"))
	[[nodiscard]] ESonyPadResult PlayHapticMix(UObject* Owner, const USonyPadHapticMix* Mix,
		FSonyPadHapticMixHandle& Playback, float StrengthScale = 1.0f, float PanOffset = 0.0f, float FadeInSeconds = 0.0f);

	/**
	 * Schedule a mix and its speaker cue on the same timeline. Requires synchronized audio.
	 * Priority arbitrates the shared start. Grip layers keep their own priorities after submission.
	 * A muted or zero-level speaker uses ordinary grip-only playback. A missing track is invalid.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics",
		meta=(DefaultToSelf="Owner", AdvancedDisplay="PanOffset,FadeInSeconds,Priority", Keywords="live mixer audio speaker WAV"))
	[[nodiscard]] ESonyPadResult PlaySynchronizedMix(UObject* Owner, const USonyPadHapticMix* Mix,
		FSonyPadHapticMixHandle& Playback, float StrengthScale = 1.0f, float SpeakerScale = 1.0f,
		float PanOffset = 0.0f, float FadeInSeconds = 0.0f, int32 Priority = 0);

	/** Scale the saved speaker volume by 0–1 on this playback. Zero mutes without stopping the playhead. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult SetHapticMixSpeakerScale(UObject* Owner, const FSonyPadHapticMixHandle& Playback,
		float SpeakerScale = 1.0f, float FadeSeconds = 0.025f);

	/** Set grip scale and pan relative to the saved mix on surviving layers. Leaves the speaker unchanged. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult UpdateHapticMix(UObject* Owner, const FSonyPadHapticMixHandle& Playback,
		float StrengthScale = 1.0f, float PanOffset = 0.0f, float FadeSeconds = 0.025f);

	/** Fade out only this playback instance, including its synchronized speaker. Zero stops immediately. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult StopHapticMix(UObject* Owner, const FSonyPadHapticMixHandle& Playback,
		float FadeOutSeconds = 0.025f);

	/** True while a grip or speaker voice of this playback is active, including fade-out. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] bool IsHapticMixPlaying(UObject* Owner, const FSonyPadHapticMixHandle& Playback) const;

	/** Change a layer's strength scale and pan offset without restarting it. Fade time is 0–5 seconds. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner", Keywords="mix loop gain"))
	[[nodiscard]] ESonyPadResult UpdateGripLayer(UObject* Owner, FSonyPadGripLayerHandle Layer,
		float StrengthScale = 1.0f, float PanOffset = 0.0f, float FadeSeconds = 0.025f);

	/** Fade and release just this layer. Pass zero for an immediate stop. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner", Keywords="mix loop"))
	[[nodiscard]] ESonyPadResult StopGripLayer(UObject* Owner, FSonyPadGripLayerHandle Layer, float FadeOutSeconds = 0.025f);

	/** True while this owner's layer is active, including fade-out. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] bool IsGripLayerPlaying(UObject* Owner, FSonyPadGripLayerHandle Layer) const;

	/** Stop this owner's grip waveform and all their layers, leaving other owners, triggers, light and speaker alone. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(DefaultToSelf="Owner"))
	[[nodiscard]] ESonyPadResult StopGripHaptics(UObject* Owner);

	/** Play up to 60 seconds of mono 48 kHz float PCM on the selected pad. Pending means queued. */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult PlaySpeakerCue(FSonyPadHandle Handle, UObject* Owner, const TArray<float>& MonoSamples);

	UFUNCTION(BlueprintCallable, Category="Sony Gamepad")
	ESonyPadResult StopEffects(FSonyPadHandle Handle, UObject* Owner);
};

#undef UE_API
