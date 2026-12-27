#include "SonyPadMixerPreview.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTimelineView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
bool FMixerPreview::HasLockedLayers(bool bSelectedOnly) const
{
	return Layers.ContainsByPredicate([bSelectedOnly](const auto& Row)
	{
		return Row->bLocked && (!bSelectedOnly || Row->bSelected);
	});
}

bool FMixerPreview::EditLocked(const FPreviewLayer* Row) const
{
	return Row && (Row->bLocked || (Row->bSelected && HasLockedLayers(true)));
}

bool FMixerPreview::ValidName(const FString& Name)
{
	return TimelineView::ValidName(Name);
}

bool FMixerPreview::Rename(FPreviewLayer& Row, const FString& Name)
{
	if (Row.bLocked || !ValidName(Name) ||
		!Layers.ContainsByPredicate([&Row](const auto& Item) { return &*Item == &Row; })) { return false; }
	const FString Trimmed = Name.TrimStartAndEnd();
	if (Row.Name.Equals(Trimmed)) { return false; }
	const FEdit Edit{*this, LOCTEXT("RenameGrip", "Rename grip").ToString(), *Trimmed};
	Row.Name = Trimmed;
	return true;
}

void FMixerPreview::SetLayerColor(FPreviewLayer& Row, ESonyPadLayerColor Color)
{
	if (EditLocked(&Row)) { return; }
	const FEdit Edit{*this, LOCTEXT("ChangeColor", "Change color").ToString(), Row.bSelected && SelectionCount() > 1 ? LOCTEXT("SelectedGrips", "Selected grips").ToString() : *Row.Name};
	for (const auto& Item : Layers)
	{
		if (&*Item == &Row || (Row.bSelected && Item->bSelected)) { Item->LayerColor = Color; }
	}
}

void FMixerPreview::SetLocked(FPreviewLayer& Row, bool bLocked)
{
	const FEdit Edit{*this, bLocked ? LOCTEXT("LockGrip", "Lock grip").ToString() : LOCTEXT("UnlockGrip", "Unlock grip").ToString(), *Row.Name};
	Row.bLocked = bLocked;
}

void FMixerPreview::ToggleSelectionLock()
{
	// A mixed selection locks first. Only a fully locked selection is unlocked in one step.
	const bool bLock = Layers.ContainsByPredicate([](const auto& Row) { return Row->bSelected && !Row->bLocked; });
	const FEdit Edit{*this, bLock ? LOCTEXT("LockSelectedGrips", "Lock selected grips").ToString() : LOCTEXT("UnlockSelectedGrips", "Unlock selected grips").ToString()};
	for (const auto& Row : Layers)
	{
		if (Row->bSelected) { Row->bLocked = bLock; }
	}
}

namespace
{
// Both drag feedback and drop use this plan. A stale drag cannot insert a row from another mix.
using FLayerOrder = TArray<TSharedRef<FPreviewLayer>, TInlineAllocator<FGripMixer::MaxLayers>>;

[[nodiscard]] FLayerOrder PlanOrder(const FMixerPreview& Mix, const FPreviewLayer& Source,
	const FPreviewLayer& Target, bool bAfter)
{
	if (Mix.EditLocked(&Source) || &Source == &Target || (Source.bSelected && Target.bSelected)) { return {}; }
	FLayerOrder Moving, Next;
	int32 InsertAt = INDEX_NONE;
	bool bFoundSource = false;
	for (const auto& Row : Mix.Layers)
	{
		const bool bSource = &*Row == &Source;
		bFoundSource |= bSource;
		if (bSource || (Source.bSelected && Row->bSelected)) { Moving.Add(Row); }
		else
		{
			if (&*Row == &Target) { InsertAt = Next.Num() + (bAfter ? 1 : 0); }
			Next.Add(Row);
		}
	}
	if (!bFoundSource || InsertAt == INDEX_NONE) { return {}; }
	Next.Insert(Moving, InsertAt);
	bool bChanged = false;
	for (int32 I = 0; I < Next.Num(); ++I)
	{
		if (Next[I] == Mix.Layers[I]) { continue; }
		if (Mix.Layers[I]->bLocked) { return {}; }
		bChanged = true;
	}
	if (!bChanged) { return {}; }
	return Next;
}
}

bool FMixerPreview::CanReorder(const FPreviewLayer& Source, const FPreviewLayer& Target, bool bAfter) const
{
	return !PlanOrder(*this, Source, Target, bAfter).IsEmpty();
}

bool FMixerPreview::Reorder(const FPreviewLayer& Source, const FPreviewLayer& Target, bool bAfter)
{
	auto Next = PlanOrder(*this, Source, Target, bAfter);
	if (Next.IsEmpty()) { return false; }
	const FEdit Edit{*this, LOCTEXT("Reorder", "Reorder").ToString(), Source.bSelected && SelectionCount() > 1 ? LOCTEXT("SelectedGrips", "Selected grips").ToString() : *Source.Name};
	Layers = MoveTemp(Next);
	// Playback addresses rows by handle. Reordering preserves the current voices and authored starts.
	Message.Reset();
	return true;
}
}

#undef LOCTEXT_NAMESPACE
