#pragma once

#include "AssetDefinition_DataAsset.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Factories/Factory.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "UObject/SoftObjectPtr.h"

#include "SonyPadAssetDefinitions.generated.h"

UCLASS(Abstract)
class UAssetDefinition_SonyPad : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	[[nodiscard]] FText GetAssetDisplayName() const final;
	[[nodiscard]] FText GetAssetDisplayName(const FAssetData& AssetData) const final;
	[[nodiscard]] FText GetAssetDescription(const FAssetData& AssetData) const final;
	[[nodiscard]] TConstArrayView<FAssetCategoryPath> GetAssetCategories() const final;
	[[nodiscard]] bool ShouldFindEditorForAsset() const final { return false; }
	[[nodiscard]] bool GetThumbnailActionOverlay(const FAssetData& Data, FAssetActionThumbnailOverlayInfo& Overlay) const final;
	EAssetCommandResult OpenAssets(const FAssetOpenArgs& OpenArgs) const final;
};

UCLASS(Abstract)
class USonyPadAssetFactory : public UFactory
{
	GENERATED_BODY()

public:
	USonyPadAssetFactory();
	[[nodiscard]] UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) final;
};

UCLASS()
class UAssetDefinition_SonyPadHapticEffect final : public UAssetDefinition_SonyPad
{
	GENERATED_BODY()

public:
	[[nodiscard]] TSoftClassPtr<UObject> GetAssetClass() const override;
	[[nodiscard]] FLinearColor GetAssetColor() const override;
};

UCLASS()
class USonyPadHapticEffectFactory final : public USonyPadAssetFactory
{
	GENERATED_BODY()

public:
	USonyPadHapticEffectFactory();
	[[nodiscard]] FString GetDefaultNewAssetName() const override;
};

UCLASS()
class UAssetDefinition_SonyPadHapticMix final : public UAssetDefinition_SonyPad
{
	GENERATED_BODY()

public:
	[[nodiscard]] TSoftClassPtr<UObject> GetAssetClass() const override;
	[[nodiscard]] FLinearColor GetAssetColor() const override;
};

UCLASS()
class USonyPadHapticMixFactory final : public USonyPadAssetFactory
{
	GENERATED_BODY()

public:
	USonyPadHapticMixFactory();
	[[nodiscard]] FString GetDefaultNewAssetName() const override;
};

UCLASS()
class UAssetDefinition_SonyPadTriggerEffectAsset final : public UAssetDefinition_SonyPad
{
	GENERATED_BODY()

public:
	[[nodiscard]] TSoftClassPtr<UObject> GetAssetClass() const override;
	[[nodiscard]] FLinearColor GetAssetColor() const override;
};

UCLASS()
class USonyPadTriggerEffectAssetFactory final : public USonyPadAssetFactory
{
	GENERATED_BODY()

public:
	USonyPadTriggerEffectAssetFactory();
	[[nodiscard]] FString GetDefaultNewAssetName() const override;
};

UCLASS()
class UAssetDefinition_SonyPadFeedback final : public UAssetDefinition_SonyPad
{
	GENERATED_BODY()

public:
	[[nodiscard]] TSoftClassPtr<UObject> GetAssetClass() const override;
	[[nodiscard]] FLinearColor GetAssetColor() const override;
};

UCLASS()
class USonyPadFeedbackFactory final : public USonyPadAssetFactory
{
	GENERATED_BODY()

public:
	USonyPadFeedbackFactory();
	[[nodiscard]] FString GetDefaultNewAssetName() const override;
};
