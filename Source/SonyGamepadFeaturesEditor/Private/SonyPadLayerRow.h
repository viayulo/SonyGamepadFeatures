#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Input/DragAndDrop.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "SonyPadHapticMix.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SInlineEditableTextBlock;
class SScrollBox;

namespace SonyPad
{
class FMixerPreview;
struct FPreviewLayer;
struct FFeedbackDraft;

[[nodiscard]] FSlateColor LayerTint(ESonyPadLayerColor Color, int32 Number);
[[nodiscard]] TSharedRef<SWidget> LayerLockButton(FMixerPreview& Mix, TSharedRef<FPreviewLayer> Row,
	TWeakPtr<SWidget> FocusTarget = {});

// Shared organization controls for a mixer layer or an ordered trigger cue.
class SSonyPadLayerRow final : public SCompoundWidget
{
public:
	static constexpr float LabelWidth = 208.f;

	SLATE_BEGIN_ARGS(SSonyPadLayerRow) : _Feedback(nullptr), _Mixer(nullptr), _Number(0) {}
		SLATE_ARGUMENT(FFeedbackDraft*, Feedback)
		SLATE_EVENT(FSimpleDelegate, OnActivated)
		SLATE_ARGUMENT(FMixerPreview*, Mixer)
		SLATE_ARGUMENT(TSharedPtr<FPreviewLayer>, Row)
		SLATE_ARGUMENT(int32, Number)
		SLATE_ARGUMENT(TWeakPtr<SWidget>, FocusTarget)
		SLATE_ARGUMENT(TWeakPtr<SScrollBox>, ScrollBox)
		SLATE_EVENT(FSimpleDelegate, OnReordered)
		SLATE_NAMED_SLOT(FArguments, Status)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	void BeginRename();
	[[nodiscard]] virtual FReply OnDragDetected(const FGeometry& Geometry, const FPointerEvent& MouseEvent) override;
	[[nodiscard]] virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& Event) override;
	virtual void OnDragLeave(const FDragDropEvent& Event) override;
	[[nodiscard]] virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event) override;

private:
	[[nodiscard]] bool Selected() const;
	[[nodiscard]] bool Locked() const;
	[[nodiscard]] bool EditLocked() const;
	[[nodiscard]] FString DisplayName() const;
	[[nodiscard]] ESonyPadLayerColor RowColor() const;
	[[nodiscard]] FSlateColor Tint(ESonyPadLayerColor Color) const;
	[[nodiscard]] bool MoveRow(const SSonyPadLayerRow& Source, uint64 Revision, bool bAfter, bool bCommit);
	[[nodiscard]] FReply Select(const FPointerEvent& Event, bool bHandle);
	[[nodiscard]] TSharedRef<SWidget> ColorMenu();
	void ScrollAtEdge(const FDragDropEvent& Event);
	FFeedbackDraft* Feedback = nullptr;
	FSimpleDelegate OnActivated;
	FMixerPreview* Mixer = nullptr;
	TSharedPtr<FPreviewLayer> Row;
	int32 Number = 0;
	TWeakPtr<SWidget> FocusTarget;
	TWeakPtr<SScrollBox> ScrollBox;
	TSharedPtr<SInlineEditableTextBlock> Label;
	FSimpleDelegate OnReordered;
	int32 DropEdge = 0;
};
}
