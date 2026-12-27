#include "SonyPadHapticAssetIO.h"

#include "ContentBrowserModule.h"
#include "Engine/DataAsset.h"
#include "Factories/DataAssetFactory.h"
#include "FileHelpers.h"
#include "IAssetTools.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad::HapticAssets
{
UDataAsset* Create(UClass* Type, const UDataAsset* Current, const FText& Title,
	const TCHAR* DefaultName, FString& Message)
{
	FSaveAssetDialogConfig Dialog;
	Dialog.DialogTitleOverride = Title;
	Dialog.DefaultPath = Current ? FPackageName::GetLongPackagePath(Current->GetPackage()->GetName()) : TEXT("/Game");
	Dialog.DefaultAssetName = Current ? Current->GetName() + TEXT("_Copy") : DefaultName;
	Dialog.AssetClassNames.Add(Type->GetClassPathName());
	Dialog.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
	auto& Browser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get();
	const FString Path = Browser.CreateModalSaveAssetDialog(Dialog);
	if (Path.IsEmpty()) { return nullptr; }

	const FString Package = FPackageName::ObjectPathToPackageName(Path);
	auto* Factory = NewObject<UDataAssetFactory>();
	Factory->DataAssetClass = Type;
	auto* Target = Cast<UDataAsset>(IAssetTools::Get().CreateAsset(
		FPackageName::GetLongPackageAssetName(Package), FPackageName::GetLongPackagePath(Package), Type, Factory));
	if (!Target)
	{
		Message = LOCTEXT("CouldNotCreateTheAssetChoose", "Could not create the asset. Choose a new name in a writable folder.").ToString();
	}
	return Target;
}

void Save(UDataAsset& Asset, FString& Message)
{
	// Scope source control and the save to the chosen package. A cancelled save stays editable and dirty.
	const auto Result = FEditorFileUtils::PromptForCheckoutAndSave({Asset.GetPackage()}, false, false);
	Message = Result == FEditorFileUtils::PR_Success
		? FText::Format(LOCTEXT("Saved0", "Saved {0}."), FText::FromString(Asset.GetName())).ToString()
		: LOCTEXT("ChangesAreInTheEditorBut", "Changes are in the editor but were not saved to disk. Retry Save or use Save As.").ToString();
}
}

#undef LOCTEXT_NAMESPACE
