#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/DataAsset.h"
#include "SonyGamepadTypes.h"
#include "SonyPadHapticMix.h"
#include "UObject/ObjectPtr.h"

#include "SonyPadFeedback.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

class USonyPadHapticEffect;
class USonyPadTriggerEffectAsset;

/** Editor presentation for a single cue, including a response shared by both triggers. */
USTRUCT()
struct UE_API FSonyPadCueStyle
{
	GENERATED_BODY()

	/** Empty names use the Trigger Effect name in the tester. */
	UPROPERTY(EditAnywhere, Category="Feedback")
	FString Name;

	/** Automatic uses the L2 and R2 track colors. */
	UPROPERTY(EditAnywhere, Category="Feedback")
	ESonyPadLayerColor Color = ESonyPadLayerColor::Automatic;

	/** Protect the cue in the tester while allowing playback and copying. */
	UPROPERTY(EditAnywhere, Category="Feedback")
	bool bLocked = false;

	[[nodiscard]] bool operator==(const FSonyPadCueStyle& Other) const
	{
		return Name.Equals(Other.Name, ESearchCase::CaseSensitive) && Color == Other.Color && bLocked == Other.bLocked;
	}
};

/** Saved trigger routing. These switches never mute grip or speaker audio. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadCueMix
{
	GENERATED_BODY()

	/** Suppress this response, even if soloed. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	bool bMute = false;

	/** If any cue is soloed, only soloed cues can drive the triggers. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	bool bSolo = false;

	[[nodiscard]] bool Muted(bool bAnySolo) const { return bMute || (bAnySolo && !bSolo); }
	[[nodiscard]] bool operator==(const FSonyPadCueMix&) const = default;
};

/** One additional response on the shared feedback timeline. Times are absolute, in seconds. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadTriggerCue
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	TObjectPtr<USonyPadTriggerEffectAsset> TriggerEffect;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float StartSeconds = 0.f;

	/** Zero uses the referenced effect's duration. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float DurationSeconds = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="1"))
	float StrengthScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	FSonyPadCueMix Mix;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category="Feedback")
	FSonyPadCueStyle Style;
#endif

	[[nodiscard]] bool operator==(const FSonyPadTriggerCue&) const = default;
};

/** A trigger sequence plus one source of grip and controller speaker audio. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadFeedbackSettings
{
	GENERATED_BODY()

	/** First trigger cue. By default it starts at launch with the duration saved in the effect. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	TObjectPtr<USonyPadTriggerEffectAsset> TriggerEffect;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float TriggerDelaySeconds = 0.f;

	/** Zero uses the first trigger effect's duration. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float TriggerDurationSeconds = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="1"))
	float FirstCueScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	FSonyPadCueMix FirstCueMix;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category="Feedback")
	FSonyPadCueStyle FirstCueStyle;
#endif

	/** Additional absolute cues. L2 and R2 can run together. Cues on the same side must not overlap. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(TitleProperty="TriggerEffect"))
	TArray<FSonyPadTriggerCue> TriggerCues;

	/** Delay the whole audio source, preserving all relative mix timings. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="60", Units="s"))
	float AudioDelaySeconds = 0.f;

	/** Play one grip effect, including its optional speaker WAV. Leave Haptic Mix empty. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	TObjectPtr<USonyPadHapticEffect> HapticEffect;

	/** Play the saved timeline instead of a single effect. Leave Haptic Effect empty. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback")
	TObjectPtr<USonyPadHapticMix> HapticMix;

	/** Repeat the single effect's audio using its WAV loops where present. Mixes use their own loop switches. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(EditCondition="HapticEffect != nullptr", EditConditionHides))
	bool bLoopEffect = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="1"))
	float TriggerScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="1"))
	float GripScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="0", ClampMax="1"))
	float SpeakerScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ClampMin="-1", ClampMax="1"))
	float PanOffset = 0.f;

	[[nodiscard]] bool operator==(const FSonyPadFeedbackSettings&) const = default;
	[[nodiscard]] bool IsValid() const;
	[[nodiscard]] bool HasGrips() const;
	[[nodiscard]] bool HasSpeaker() const;
	[[nodiscard]] bool HasSoloCue() const
	{
		return FirstCueMix.bSolo || TriggerCues.ContainsByPredicate([](const auto& Cue) { return Cue.Mix.bSolo; });
	}
	[[nodiscard]] bool IsSilent() const
	{
		const bool bSolo = HasSoloCue();
		return (TriggerScale == 0.f || ((FirstCueScale == 0.f || FirstCueMix.Muted(bSolo)) &&
			!TriggerCues.ContainsByPredicate([bSolo](const auto& Cue) { return Cue.StrengthScale > 0.f && !Cue.Mix.Muted(bSolo); }))) &&
			!HasGrips() && !HasSpeaker();
	}
};

/** Combines existing Trigger Effect and Haptic Effect or Haptic Mix assets without copying their WAVs. */
UCLASS(BlueprintType, meta=(DisplayName="Sony Feedback"))
class UE_API USonyPadFeedback final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Feedback", meta=(ShowOnlyInnerProperties))
	FSonyPadFeedbackSettings Settings;

	/** Validate source references and levels offline. Use Check Feedback to also check the selected device. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Feedback")
	[[nodiscard]] bool IsFeedbackValid() const { return Settings.IsValid(); }

	/** Seconds until the last active cue ends. Returns -1 for an endless loop and zero for invalid or silent assets. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Feedback")
	[[nodiscard]] float GetFeedbackDuration() const;

#if WITH_EDITOR
	[[nodiscard]] virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

#undef UE_API
