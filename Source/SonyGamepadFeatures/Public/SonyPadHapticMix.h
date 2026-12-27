#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/DataAsset.h"
#include "SonyGamepadTypes.h"
#include "SonyPadHapticEffect.h"

#include "SonyPadHapticMix.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

/** Live Mixer palette. Automatic follows the row position in the timeline. */
UENUM()
enum class ESonyPadLayerColor : uint8
{
	Automatic,
	Blue,
	Orange,
	Purple,
	Green,
	Red,
	Pink,
	Yellow,
	Gray
};

/** One saved row of the Live Mixer. Only the grip source participates in playback. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadHapticMixLayer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	FString Name;

	/** Preset, pulse or embedded grip WAV, with the mixer's absolute strength and pan. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	FSonyPadHapticSettings Grip;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	FSonyPadMixTiming Timing;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	bool bLoop = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	int32 Priority = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	bool bMute = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	bool bSolo = false;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category="Live Mixer")
	ESonyPadLayerColor LayerColor = ESonyPadLayerColor::Automatic;

	/** Protect this grip from Live Mixer edits. Playback and copying remain available. */
	UPROPERTY(EditAnywhere, Category="Live Mixer")
	bool bLocked = false;
#endif

	[[nodiscard]] bool operator==(const FSonyPadHapticMixLayer&) const = default;
	[[nodiscard]] bool IsValid() const { return Grip.IsGripValid() && Timing.IsValid(); }
	[[nodiscard]] bool Muted(bool bAnySolo) const { return bMute || (bAnySolo && !bSolo); }
	[[nodiscard]] bool Enabled(bool bAnySolo) const { return Grip.Strength > 0.f && !Muted(bAnySolo); }
};

/** A single optional controller-speaker track shared by the whole mix. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadMixSpeaker
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Speaker")
	FString FileName;

	/** Embedded WAV loop points, used only while Loop is enabled. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Speaker")
	FSonyPadWaveLoop WaveLoop;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Speaker")
	FSonyPadMixTiming Timing;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Speaker", meta=(ClampMin="0", ClampMax="1"))
	float Volume = .15f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Speaker")
	bool bMute = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Speaker")
	bool bLoop = false;

	// Converted mono 48 kHz PCM. The original WAV is only needed at import.
	UPROPERTY()
	TArray<float> Samples;

	[[nodiscard]] bool operator==(const FSonyPadMixSpeaker&) const = default;
	[[nodiscard]] bool IsValid() const;
	[[nodiscard]] bool Enabled() const { return !Samples.IsEmpty() && !bMute && Volume > 0.f; }
};

/** Reusable grip layers and an optional synchronized speaker cue. Author in Sony Gamepad Tester > Live Mixer. */
UCLASS(BlueprintType, meta=(DisplayName="Sony Haptic Mix"))
class UE_API USonyPadHapticMix final : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Rows share a clock and start at their authored delays. A solo excludes non-solo rows and mute always wins. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics", meta=(TitleProperty="Name"))
	TArray<FSonyPadHapticMixLayer> Layers;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Haptics")
	FSonyPadMixSpeaker Speaker;

	[[nodiscard]] bool AreGripsValid() const;
	[[nodiscard]] bool IsMixValid() const;
	[[nodiscard]] bool HasSolo() const;

#if WITH_EDITOR
	[[nodiscard]] virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

#undef UE_API
