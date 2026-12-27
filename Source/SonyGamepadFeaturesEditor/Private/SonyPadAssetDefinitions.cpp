#include "SonyPadAssetDefinitions.h"

#include "AssetDefinition.h"
#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/DataAsset.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/AssetCategoryPath.h"
#include "SonyPadAssetActions.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticAssetIO.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Input/SButton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SonyPadAssetDefinitions)

FText UAssetDefinition_SonyPad::GetAssetDisplayName() const
{
	return GetAssetClass()->GetDisplayNameText();
}

FText UAssetDefinition_SonyPad::GetAssetDisplayName(const FAssetData&) const
{
	// Use the same short name in the asset list and the creation menu.
	return GetAssetDisplayName();
}

FText UAssetDefinition_SonyPad::GetAssetDescription(const FAssetData&) const
{
	return GetAssetClass()->GetToolTipText();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_SonyPad::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[]{
		{EAssetCategoryPaths::Input, NSLOCTEXT("SonyGamepadFeaturesEditor", "SonyGamepadSection", "Sony Gamepad"),
			ECategoryMenuType::Section}
	};
	return Categories;
}

bool UAssetDefinition_SonyPad::GetThumbnailActionOverlay(const FAssetData& Data, FAssetActionThumbnailOverlayInfo& Overlay) const
{
	if (!Data.IsValid() || Data.AssetClassPath != GetAssetClass()->GetClassPathName()) { return false; }
	// Slate queries this while browsing. Only the click handler may load the asset.
	const auto IsPlaying = [Path = Data.GetSoftObjectPath()]() { return SonyPad::IsPreviewingAsset(Path); };
	Overlay.IsActionPlayingDelegate = FIsActionPlaying::CreateLambda(IsPlaying);
	Overlay.ActionButtonArgs = SButton::FArguments()
		.IsFocusable(false)
		.IsEnabled_Lambda([]() { return GEditor && !GEditor->IsPlaySessionInProgress(); })
		.ToolTipText_Lambda([IsPlaying]()
		{
			return IsPlaying()
				? NSLOCTEXT("SonyGamepadFeaturesEditor", "Stop", "Stop Controller Preview")
				: NSLOCTEXT("SonyGamepadFeaturesEditor", "PreviewTip", "Play the asset from the beginning on the controller selected in Sony Gamepad Tester. Unsaved tester edits stay separate.");
		})
		.OnClicked_Lambda([Data]()
		{
			SonyPad::ToggleAssetPreview(Data);
			return FReply::Handled();
		});
	return true;
}

EAssetCommandResult UAssetDefinition_SonyPad::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	// There is one draft per workspace. Keep Unreal's standard editor for bulk and non-edit opens.
	if (OpenArgs.OpenMethod == EAssetOpenMethod::Edit && OpenArgs.Assets.Num() == 1)
	{
		if (auto* Asset = OpenArgs.LoadFirstValid<UDataAsset>(); Asset && Asset->GetClass() == GetAssetClass().Get() &&
			SonyPad::OpenTesterAsset(Asset))
		{
			return EAssetCommandResult::Handled;
		}
	}
	return Super::OpenAssets(OpenArgs);
}

USonyPadAssetFactory::USonyPadAssetFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* USonyPadAssetFactory::FactoryCreateNew(UClass* Class, UObject* Parent, FName Name,
	EObjectFlags Flags, UObject*, FFeedbackContext*)
{
	if (Class != GetSupportedClass()) { return nullptr; }
	return NewObject<UDataAsset>(Parent, Class, Name, Flags | RF_Transactional);
}

TSoftClassPtr<UObject> UAssetDefinition_SonyPadHapticEffect::GetAssetClass() const
{
	return USonyPadHapticEffect::StaticClass();
}

FLinearColor UAssetDefinition_SonyPadHapticEffect::GetAssetColor() const
{
	return FLinearColor{FColor{52, 186, 255}};
}

USonyPadHapticEffectFactory::USonyPadHapticEffectFactory()
{
	SupportedClass = USonyPadHapticEffect::StaticClass();
}

FString USonyPadHapticEffectFactory::GetDefaultNewAssetName() const
{
	return SonyPad::HapticAssets::DefaultHapticEffectName;
}

TSoftClassPtr<UObject> UAssetDefinition_SonyPadHapticMix::GetAssetClass() const
{
	return USonyPadHapticMix::StaticClass();
}

FLinearColor UAssetDefinition_SonyPadHapticMix::GetAssetColor() const
{
	return FLinearColor{FColor{64, 214, 172}};
}

USonyPadHapticMixFactory::USonyPadHapticMixFactory()
{
	SupportedClass = USonyPadHapticMix::StaticClass();
}

FString USonyPadHapticMixFactory::GetDefaultNewAssetName() const
{
	return SonyPad::HapticAssets::DefaultHapticMixName;
}

TSoftClassPtr<UObject> UAssetDefinition_SonyPadTriggerEffectAsset::GetAssetClass() const
{
	return USonyPadTriggerEffectAsset::StaticClass();
}

FLinearColor UAssetDefinition_SonyPadTriggerEffectAsset::GetAssetColor() const
{
	return FLinearColor{FColor{255, 166, 61}};
}

USonyPadTriggerEffectAssetFactory::USonyPadTriggerEffectAssetFactory()
{
	SupportedClass = USonyPadTriggerEffectAsset::StaticClass();
}

FString USonyPadTriggerEffectAssetFactory::GetDefaultNewAssetName() const
{
	return SonyPad::HapticAssets::DefaultTriggerEffectName;
}

TSoftClassPtr<UObject> UAssetDefinition_SonyPadFeedback::GetAssetClass() const
{
	return USonyPadFeedback::StaticClass();
}

FLinearColor UAssetDefinition_SonyPadFeedback::GetAssetColor() const
{
	return FLinearColor{FColor{184, 138, 255}};
}

USonyPadFeedbackFactory::USonyPadFeedbackFactory()
{
	SupportedClass = USonyPadFeedback::StaticClass();
}

FString USonyPadFeedbackFactory::GetDefaultNewAssetName() const
{
	return SonyPad::HapticAssets::DefaultFeedbackName;
}
