#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/DataAsset.h"
#include "SonyGamepadTypes.h"

#include "SonyPadHapticEffect.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

UENUM(BlueprintType)
enum class ESonyPadHapticSource : uint8
{
	Preset,
	Pulse,
	Wave UMETA(DisplayName="WAV")
};

/** Parameters shared by the tester and gameplay. Only the active source contributes to the waveform. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadHapticSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	ESonyPadHapticSource Source = ESonyPadHapticSource::Preset;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics",
		meta=(EditCondition="Source == ESonyPadHapticSource::Preset", EditConditionHides))
	ESonyPadGripPreset Preset = ESonyPadGripPreset::HeavyHit;

	/** Vary the noise or raindrops while keeping the result repeatable. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics",
		meta=(EditCondition="Source == ESonyPadHapticSource::Preset", EditConditionHides))
	int32 Seed = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ClampMin="10", ClampMax="400",
		DisplayName="Frequency (Hz)", EditCondition="Source == ESonyPadHapticSource::Pulse", EditConditionHides))
	float FrequencyHz = 120.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ClampMin="0.005", ClampMax="5",
		DisplayName="Duration (s)", EditCondition="Source == ESonyPadHapticSource::Pulse", EditConditionHides))
	float Duration = .1f;

	/** 0 sustains the tone, 1 fades it rapidly. Both ends always taper to zero. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ClampMin="0", ClampMax="1",
		EditCondition="Source == ESonyPadHapticSource::Pulse", EditConditionHides))
	float Decay = .35f;

	/** Peak level multiplier. Zero produces silence. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ClampMin="0", ClampMax="1"))
	float Strength = .35f;

	/** -1 for left only, 0 for both grips, +1 for right only. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ClampMin="-1", ClampMax="1"))
	float Pan = 0.f;

	/** Use Grip Haptics in the Sony Gamepad Tester to import or replace the waveform. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Haptics",
		meta=(EditCondition="Source == ESonyPadHapticSource::Wave", EditConditionHides))
	FString GripFileName;

	/** Used by looping grip layers. A one-shot always includes the entire clip. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Haptics",
		meta=(EditCondition="Source == ESonyPadHapticSource::Wave", EditConditionHides))
	FSonyPadWaveLoop GripLoop;

	/** Optional mono track for Play Synchronized Effect. Import it in the Sony Gamepad Tester. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Haptics")
	FString SpeakerFileName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Haptics")
	FSonyPadWaveLoop SpeakerLoop;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ClampMin="0", ClampMax="1"))
	float SpeakerVolume = .15f;

	// Cook the converted 48 kHz samples. Keep large arrays out of Details and Blueprint pins.
	UPROPERTY()
	TArray<float> GripSamples;

	UPROPERTY()
	TArray<float> SpeakerSamples;

	[[nodiscard]] bool operator==(const FSonyPadHapticSettings&) const = default;
	[[nodiscard]] FSonyPadWaveLoop ActiveGripLoop() const
	{
		return Source == ESonyPadHapticSource::Wave ? GripLoop : FSonyPadWaveLoop{};
	}
	[[nodiscard]] bool IsGripValid() const;
	// Source length for validated settings, without synthesizing or copying any PCM.
	[[nodiscard]] int32 GripFrameCount() const;
	[[nodiscard]] bool IsValid() const;
	[[nodiscard]] ESonyPadResult Generate(TArray<float>& Samples, float StrengthScale = 1.f, float PanOffset = 0.f) const;
	[[nodiscard]] ESonyPadResult GenerateSpeaker(TArray<float>& Mono, float VolumeScale = 1.f) const;
};

/** A reusable DualSense grip effect with an optional synchronized controller speaker track. */
UCLASS(BlueprintType, meta=(DisplayName="Sony Haptic Effect"))
class UE_API USonyPadHapticEffect final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(ShowOnlyInnerProperties))
	FSonyPadHapticSettings Settings;

	/** Generate the asset's 48 kHz interleaved L/R samples without a connected controller. */
	UFUNCTION(BlueprintCallable, BlueprintPure=false, Category="Sony Gamepad|Haptics")
	[[nodiscard]] ESonyPadResult GenerateGripEffect(TArray<float>& Samples) const;

	/** Render the optional speaker track as mono 48 kHz floats at the authored volume. */
	UFUNCTION(BlueprintCallable, BlueprintPure=false, Category="Sony Gamepad|Haptics")
	[[nodiscard]] ESonyPadResult GenerateSpeakerCue(TArray<float>& MonoSamples) const;

#if WITH_EDITOR
	[[nodiscard]] virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

#undef UE_API
