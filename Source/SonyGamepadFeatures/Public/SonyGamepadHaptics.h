#pragma once

#include "Containers/Array.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SonyGamepadTypes.h"

#include "SonyGamepadHaptics.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

/** Build interleaved left/right 48 kHz samples for Play Haptic Waveform without a connected pad. */
UCLASS()
class UE_API USonyGamepadHaptics final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Render one preset. Strength is 0 to 1 and Pan is -1 (left) to +1 (right).
	 * Seed controls noise and droplet variation. Invalid arguments clear Samples.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(AdvancedDisplay="Seed"))
	[[nodiscard]] static ESonyPadResult GenerateGripPreset(ESonyPadGripPreset Preset, TArray<float>& Samples,
		float Strength = 0.65f, float Pan = 0.0f, int32 Seed = 0);

	/**
	 * Render a tapered sine pulse (10–400 Hz, 0.005–5 seconds). Invalid arguments clear Samples.
	 * Strength and Decay are 0 to 1. Pan is -1 (left) to +1 (right). Zero decay sustains the tone.
	 */
	UFUNCTION(BlueprintCallable, Category="Sony Gamepad|Haptics", meta=(AdvancedDisplay="Decay"))
	[[nodiscard]] static ESonyPadResult GenerateGripPulse(TArray<float>& Samples, float FrequencyHz = 120.0f,
		float Duration = 0.1f, float Strength = 0.65f, float Pan = 0.0f, float Decay = 0.35f);
};

#undef UE_API
