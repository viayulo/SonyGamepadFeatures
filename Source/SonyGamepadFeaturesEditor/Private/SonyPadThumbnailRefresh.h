#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FObjectPostSaveContext;
struct FPropertyChangedEvent;
struct FToolMenuSection;

namespace SonyPad::Thumbnails
{
// Committed edits invalidate only the Feedback assets that actually use the source.
class FRefresh final : public TSharedFromThis<FRefresh>
{
public:
	void Start();
	void Stop();

private:
	using FSources = TSet<TWeakObjectPtr<UObject>>;
	void OnChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnSaved(const FString&, UPackage* Package, FObjectPostSaveContext Context);
	void OnGC();
	bool Pump(float);
	void OnLoaded(const FTopLevelAssetPath& Path, UObject* Asset, EAsyncLoadingResult::Type Result);

	FSources ChangedSources;
	TMap<FTopLevelAssetPath, FSources> Pending;
	FTSTicker::FDelegateHandle Tick;
	bool bLoading = false;
};

void AddRegenerateEntry(FToolMenuSection& Section);

struct FBatchResult
{
	int32 Requested = 0;
	int32 Regenerated = 0;
	bool bCancelled = false;
};

[[nodiscard]] FBatchResult Regenerate(TConstArrayView<FAssetData> Selection);
}
