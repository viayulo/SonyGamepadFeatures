#include "SonyPadThumbnailRefresh.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "ContentBrowserMenuContexts.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Internationalization/Text.h"
#include "Logging/StructuredLog.h"
#include "Misc/App.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/ScopedSlowTask.h"
#include "ObjectTools.h"
#include "SonyPadAssetActions.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadThumbnailRenderer.h"
#include "SonyPadTriggerEffect.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "ToolMenuSection.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "SonyPadThumbnails"

namespace SonyPad::Thumbnails
{
namespace
{
DEFINE_LOG_CATEGORY_STATIC(LogSonyPadThumbnails, Log, All);

[[nodiscard]] bool Supported(const FAssetData& Data)
{
	return !Data.HasAnyPackageFlags(PKG_Cooked | PKG_PlayInEditor | PKG_CompiledIn) && IsSonyAsset(Data);
}

[[nodiscard]] bool CanRender()
{
	return FApp::CanEverRender() && GEditor && !GEditor->IsPlaySessionInProgress() && !UE::IsSavingPackage() && !IsGarbageCollecting();
}

void NotifyPool(UObject* Asset)
{
	// Invalidate every live tile size, without synthesizing a property edit or changing the asset.
	if (auto* Manager = UThumbnailManager::TryGet()) { Manager->GetOnThumbnailDirtied().Broadcast(FSoftObjectPath{Asset}); }
}

void RefreshIfReferenced(USonyPadFeedback* Feedback, const TSet<TWeakObjectPtr<UObject>>& Sources)
{
	if (!IsValid(Feedback) || !Feedback->IsAsset() || Feedback->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad)) { return; }
	const auto& Settings = Feedback->Settings;
	const auto Uses = [&Sources](UObject* Object) { return Object && Sources.Contains(Object); };
	if (!Uses(Settings.HapticEffect) && !Uses(Settings.HapticMix) && !Uses(Settings.TriggerEffect) &&
		!Settings.TriggerCues.ContainsByPredicate([&Uses](const auto& Cue) { return Uses(Cue.TriggerEffect); })) { return; }

	Invalidate(Feedback);
	// Unreal regenerates a dirty thumbnail on the next normal save. Do not dirty the package.
	if (auto* Cached = ThumbnailTools::GetThumbnailForObject(Feedback)) { Cached->MarkAsDirty(); }
	NotifyPool(Feedback);
}
}

void FRefresh::Start()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(AsShared(), &FRefresh::OnChanged);
	FCoreUObjectDelegates::GetPostGarbageCollect().AddSP(AsShared(), &FRefresh::OnGC);
	UPackage::PackageSavedWithContextEvent.AddSP(AsShared(), &FRefresh::OnSaved);
}

void FRefresh::Stop()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	FCoreUObjectDelegates::GetPostGarbageCollect().RemoveAll(this);
	UPackage::PackageSavedWithContextEvent.RemoveAll(this);
	if (Tick.IsValid()) { FTSTicker::RemoveTicker(Tick); Tick.Reset(); }
	ChangedSources.Reset();
	Pending.Reset();
	Reset();
}

void FRefresh::OnSaved(const FString&, UPackage* Package, FObjectPostSaveContext Context)
{
	if (IsInGameThread() && Context.SaveSucceeded() && !Context.IsProceduralSave() &&
		!Context.IsFromAutoSave() && !(Context.GetSaveFlags() & SAVE_KeepDirty))
	{
		Release(Package);
	}
}

void FRefresh::OnGC()
{
	Release(nullptr);
}

void FRefresh::OnChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (!IsInGameThread() || !IsValid(Object) || (Event.ChangeType & EPropertyChangeType::Interactive)) { return; }
	if (!AssetTypes().Contains(Object->GetClass()) || !Object->IsAsset()) { return; }
	// UThumbnailManager already dirties the edited asset and broadcasts its path.
	Invalidate(Object);
	if (Object->IsA<USonyPadFeedback>()) { return; }
	ChangedSources.Add(Object);
	if (!Tick.IsValid())
	{
		Tick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FRefresh::Pump));
	}
}

bool FRefresh::Pump(float)
{
	if (!CanRender()) { return true; }
	if (!ChangedSources.IsEmpty())
	{
		// In-memory links include unsaved changes, newly authored cues and undo/redo.
		FSources Sources = MoveTemp(ChangedSources);
		for (TObjectIterator<USonyPadFeedback> It; It; ++It) { RefreshIfReferenced(*It, Sources); }

		// Look up hard package referencers only. Never load maps, unrelated assets or an entire folder.
		if (const auto* Registry = IAssetRegistry::Get())
		{
			for (const auto& Weak : Sources)
			{
				const auto* Source = Weak.Get();
				if (!Source || Source->GetOutermost()->HasAnyPackageFlags(PKG_NewlyCreated)) { continue; }
				TArray<FName> Packages;
				Registry->GetReferencers(Source->GetOutermost()->GetFName(), Packages,
					UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
				for (FName Name : Packages)
				{
					TArray<FAssetData> Assets;
					Registry->GetAssetsByPackageName(Name, Assets, true);
					for (const auto& Data : Assets)
					{
						if (Data.AssetClassPath == USonyPadFeedback::StaticClass()->GetClassPathName() && !Data.IsAssetLoaded())
						{
							Pending.FindOrAdd(Data.GetSoftObjectPath().GetAssetPath()).Add(Weak);
						}
					}
				}
			}
		}
	}
	// Bound background work even when a popular trigger is shared by many sequences.
	if (!bLoading && !Pending.IsEmpty())
	{
		bLoading = true;
		const auto Path = Pending.CreateConstIterator().Key();
		LoadAssetAsync(Path, FLoadAssetAsyncDelegate::CreateSP(AsShared(), &FRefresh::OnLoaded));
	}
	if (bLoading || !Pending.IsEmpty() || !ChangedSources.IsEmpty()) { return true; }
	Tick.Reset();
	return false;
}

void FRefresh::OnLoaded(const FTopLevelAssetPath& Path, UObject* Asset, EAsyncLoadingResult::Type Result)
{
	bLoading = false;
	FSources Sources;
	if (Pending.RemoveAndCopyValue(Path, Sources) && Result == EAsyncLoadingResult::Succeeded)
	{
		RefreshIfReferenced(Cast<USonyPadFeedback>(Asset), Sources);
	}
}

FBatchResult Regenerate(TConstArrayView<FAssetData> Selection)
{
	FBatchResult Result;
	TSet<FSoftObjectPath> Seen;
	TArray<const FAssetData*> Targets;
	for (const auto& Data : Selection)
	{
		if (!Supported(Data)) { continue; }
		bool bDuplicate = false;
		Seen.Add(Data.GetSoftObjectPath(), &bDuplicate);
		if (!bDuplicate) { Targets.Add(&Data); }
	}
	Result.Requested = Targets.Num();
	if (!Result.Requested || !CanRender()) { return Result; }

	FScopedSlowTask Progress{float(Targets.Num()), LOCTEXT("Progress", "Regenerating Sony thumbnails")};
	Progress.MakeDialogDelayed(.5f, true);
	for (const auto* Data : Targets)
	{
		if (Progress.ShouldCancel() || !CanRender()) { Result.bCancelled = true; break; }
		Progress.EnterProgressFrame(1.f, FText::FromName(Data->AssetName));
		UObject* Asset = Data->GetAsset();
		if (!IsValid(Asset) || !Asset->IsAsset() || Asset->GetClass()->GetClassPathName() != Data->AssetClassPath ||
			FSoftObjectPath{Asset} != Data->GetSoftObjectPath() || Asset->GetOutermost()->HasAnyPackageFlags(PKG_Cooked))
		{
			UE_LOGFMT(LogSonyPadThumbnails, Warning, "Skipped unavailable Sony asset {Path}", Data->GetSoftObjectPath().ToString());
			continue;
		}
		Invalidate(Asset);
		const auto* Image = ThumbnailTools::GenerateThumbnailForObjectToSaveToDisk(Asset);
		if (!Image || Image->IsEmpty() || !Asset->MarkPackageDirty())
		{
			UE_LOGFMT(LogSonyPadThumbnails, Warning, "Could not prepare thumbnail for {Path}", Asset->GetPathName());
			continue;
		}
		NotifyPool(Asset);
		++Result.Regenerated;
	}
	return Result;
}

void AddRegenerateEntry(FToolMenuSection& Section)
{
	const auto* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(Section);
	if (!Context || !Context->bCanBeModified) { return; }
	// A mixed selection may have only UObject in common. Filter using registry metadata, without loading.
	auto Selection = Context->SelectedAssets.FilterByPredicate(Supported);
	if (Selection.IsEmpty()) { return; }
	const auto Label = Selection.Num() == 1 ? LOCTEXT("RegenerateOne", "Regenerate Sony Thumbnail")
		: FText::Format(LOCTEXT("Regenerate", "Regenerate Sony Thumbnails ({0})"), Selection.Num());
	Section.AddMenuEntry(TEXT("SonyPadRegenerateThumbnails"), Label,
		LOCTEXT("RegenerateTip", "Rebuild the selected Sony thumbnails from their current settings. Save the assets to keep the new images. Other asset types are skipped."),
		FSlateIcon{FAppStyle::GetAppStyleSetName(), TEXT("Icons.Refresh")},
		FUIAction{FExecuteAction::CreateLambda([Assets = MoveTemp(Selection)]()
		{
			const auto Result = Regenerate(Assets);
			const auto Message = Result.bCancelled
				? LOCTEXT("Cancelled", "Cancelled after rebuilding {0} of {1} Sony thumbnails.")
				: LOCTEXT("Complete", "Rebuilt {0} of {1} Sony thumbnails. Save the assets to keep the new images.");
			FNotificationInfo Info{FText::Format(Message, Result.Regenerated, Result.Requested)};
			Info.ExpireDuration = 5.f;
			if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(Result.Regenerated == Result.Requested ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
			}
		}), FCanExecuteAction::CreateStatic(&CanRender)});
}
}

#undef LOCTEXT_NAMESPACE
