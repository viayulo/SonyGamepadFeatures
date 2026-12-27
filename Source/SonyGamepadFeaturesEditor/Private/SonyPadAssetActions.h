#pragma once

#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

class SNotificationItem;
class UClass;
class UDataAsset;
struct FAssetData;

namespace SonyPad
{
struct IDiagnostics;

[[nodiscard]] TConstArrayView<UClass*> AssetTypes();
[[nodiscard]] bool IsSonyAsset(const FAssetData& Data);

// False means the tab is unavailable. A cancelled asset change is handled by the tester.
[[nodiscard]] bool OpenTesterAsset(UDataAsset* Asset);
[[nodiscard]] bool IsPreviewingAsset(const FSoftObjectPath& Path);
void ToggleAssetPreview(const FAssetData& Data);

class FBrowserPreview final : public TSharedFromThis<FBrowserPreview>
{
public:
	explicit FBrowserPreview(IDiagnostics& InOutput) : Output{InOutput} {}
	~FBrowserPreview() { Stop(); }

	// The Content Browser owns the inspector exclusively for the duration of this audition.
	[[nodiscard]] FText Play(const UDataAsset& Asset);
	[[nodiscard]] bool Playing() const;
	[[nodiscard]] bool IsPlayingAsset(const FSoftObjectPath& Path) const { return PlayingAsset == Path && Playing(); }
	void ShowStopButton(const FText& AssetName);
	void Stop();

private:
	IDiagnostics& Output;
	FSoftObjectPath PlayingAsset;
	int32 Device = 0;
	TWeakPtr<SNotificationItem> Notification;
};
}
