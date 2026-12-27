#pragma once

#include "Engine/DataAsset.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "SonyGamepadTypes.h"

#include "SonyPadTriggerEffect.generated.h"

#define UE_API SONYGAMEPADFEATURES_API

/** Resolve a built-in response without a connected pad. */
UCLASS()
class UE_API USonyGamepadTriggers final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Build a raw effect for Set Trigger Effect(s). A zero scale returns Off. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Triggers", meta=(Keywords="adaptive L2 R2 feedback weapon vibration"))
	[[nodiscard]] static ESonyPadResult MakeTriggerPreset(ESonyPadTriggerPreset Preset, FSonyPadTriggerEffect& Effect,
		float StrengthScale = 1.f);
};

/** Only the chosen source contributes to the trigger response. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadTriggerProfile
{
	GENERATED_BODY()

	FSonyPadTriggerProfile() { Custom.Mode = ESonyPadTriggerMode::Feedback; }

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers")
	bool bUsePreset = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers", meta=(EditCondition="bUsePreset", EditConditionHides))
	ESonyPadTriggerPreset Preset = ESonyPadTriggerPreset::Soft;

	/** Strength 1–8. Weapon needs 2 <= Position < End Position <= 8. Vibration needs Frequency 1–255. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers", meta=(EditCondition="!bUsePreset", EditConditionHides))
	FSonyPadTriggerEffect Custom;

	[[nodiscard]] bool operator==(const FSonyPadTriggerProfile&) const = default;
	[[nodiscard]] bool Resolve(FSonyPadTriggerEffect& Out, float StrengthScale = 1.f) const;
};

/** A timed response on one trigger, a mirrored pair or two independent responses applied together. */
USTRUCT(BlueprintType)
struct UE_API FSonyPadTriggerSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers")
	ESonyPadTriggerTarget Target = ESonyPadTriggerTarget::Both;

	/** Replaying the same response refreshes the timer. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers", meta=(ClampMin="0.001", ClampMax="60", Units="s"))
	float Duration = 3.f;

	/** When enabled, Effect controls L2 and Right Effect controls R2. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers",
		meta=(EditCondition="Target == ESonyPadTriggerTarget::Both", EditConditionHides))
	bool bSeparateRight = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers")
	FSonyPadTriggerProfile Effect;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers",
		meta=(EditCondition="Target == ESonyPadTriggerTarget::Both && bSeparateRight", EditConditionHides))
	FSonyPadTriggerProfile RightEffect;

	[[nodiscard]] bool operator==(const FSonyPadTriggerSettings&) const = default;
	[[nodiscard]] bool IsSplit() const { return Target == ESonyPadTriggerTarget::Both && bSeparateRight; }
	[[nodiscard]] bool IsValid() const;
	[[nodiscard]] bool Resolve(FSonyPadTriggerEffect& Left, FSonyPadTriggerEffect& Right, float StrengthScale = 1.f) const;
};

/** Reusable DualSense adaptive trigger settings. Play with Play Trigger Effect on the local player subsystem. */
UCLASS(BlueprintType, meta=(DisplayName="Sony Trigger Effect"))
class UE_API USonyPadTriggerEffectAsset final : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Triggers", meta=(ShowOnlyInnerProperties))
	FSonyPadTriggerSettings Settings;

	/** Inspect the raw responses offline. Unused sides resolve to Off. */
	UFUNCTION(BlueprintPure, Category="Sony Gamepad|Triggers")
	[[nodiscard]] ESonyPadResult ResolveTriggerEffect(FSonyPadTriggerEffect& Left, FSonyPadTriggerEffect& Right,
		float StrengthScale = 1.f) const;

#if WITH_EDITOR
	[[nodiscard]] virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};

#undef UE_API
