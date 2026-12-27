#include "SonyPadLayerRow.h"

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GenericPlatform/ICursor.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Layout/Geometry.h"
#include "Layout/Margin.h"
#include "Misc/App.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadMixerPreview.h"
#include "SonyPadTimelineView.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Textures/SlateIcon.h"
#include "UObject/Class.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
class FTimelineRowDrag final : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FTimelineRowDrag, FDecoratedDragDropOp)
	TWeakPtr<SSonyPadLayerRow> Source;
	uint64 Revision = 0;
};

[[nodiscard]] bool BelowCenter(const FGeometry& Geometry, const FDragDropEvent& Event)
{
	const FVector2f Position = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
	return Position.Y >= Geometry.GetLocalSize().Y * .5f;
}
}

FSlateColor LayerTint(ESonyPadLayerColor Color, int32 Number)
{
	switch (Color)
	{
	case ESonyPadLayerColor::Blue: return FStyleColors::AccentBlue;
	case ESonyPadLayerColor::Orange: return FStyleColors::AccentOrange;
	case ESonyPadLayerColor::Purple: return FStyleColors::AccentPurple;
	case ESonyPadLayerColor::Green: return FStyleColors::AccentGreen;
	case ESonyPadLayerColor::Red: return FStyleColors::AccentRed;
	case ESonyPadLayerColor::Pink: return FStyleColors::AccentPink;
	case ESonyPadLayerColor::Yellow: return FStyleColors::AccentYellow;
	case ESonyPadLayerColor::Gray: return FStyleColors::AccentGray;
	default:
		const FSlateColor Palette[]{FStyleColors::AccentGreen, FStyleColors::AccentBlue,
			FStyleColors::AccentOrange, FStyleColors::AccentPurple};
		return Palette[Number % UE_ARRAY_COUNT(Palette)];
	}
}

namespace
{
template <typename Query, typename Action>
[[nodiscard]] TSharedRef<SWidget> LockButton(Query IsLocked, Action Toggle, TWeakPtr<SWidget> FocusTarget)
{
	return SNew(SButton).ButtonStyle(FAppStyle::Get(), TEXT("NoBorder")).ContentPadding(FMargin{3, 2})
		.IsFocusable(false)
		.ToolTipText_Lambda([IsLocked]()
		{
			return IsLocked() ? LOCTEXT("UnlockThisRowForEditingCtrl", "Unlock this row for editing. Ctrl+L toggles the selection.")
				: LOCTEXT("LockThisRowAgainstEditsAnd", "Lock this row against edits and removal. Ctrl+L toggles the selection.");
		})
		.OnClicked_Lambda([Toggle, FocusTarget]()
		{
			Toggle();
			FReply Reply = FReply::Handled();
			if (const auto Focus = FocusTarget.Pin()) { Reply.SetUserFocus(Focus.ToSharedRef(), EFocusCause::Mouse); }
			return Reply;
		})
		[
			SNew(SImage).Image_Lambda([IsLocked]()
			{
				return FAppStyle::GetBrush(IsLocked() ? TEXT("Icons.Lock") : TEXT("Icons.Unlock"));
			})
			.ColorAndOpacity_Lambda([IsLocked]() { return IsLocked() ? FStyleColors::Warning : FStyleColors::Foreground; })
		];
}
}

TSharedRef<SWidget> LayerLockButton(FMixerPreview& Mix, TSharedRef<FPreviewLayer> Row, TWeakPtr<SWidget> FocusTarget)
{
	return LockButton([Row]() { return Row->bLocked; }, [&Mix, Row]() { Mix.SetLocked(*Row, !Row->bLocked); }, FocusTarget);
}

bool SSonyPadLayerRow::Selected() const
{
	return Feedback ? Feedback->IsSelected(Number - 1) : Row->bSelected;
}

bool SSonyPadLayerRow::Locked() const
{
	return Feedback ? Feedback->Style(Number - 1).bLocked : Row->bLocked;
}

bool SSonyPadLayerRow::EditLocked() const
{
	return Feedback ? Feedback->EditLocked(Number - 1) : Mixer->EditLocked(Row.Get());
}

FString SSonyPadLayerRow::DisplayName() const
{
	return Feedback ? Feedback->CueName(Number - 1) : Row->Name;
}

ESonyPadLayerColor SSonyPadLayerRow::RowColor() const
{
	return Feedback ? Feedback->Style(Number - 1).Color : Row->LayerColor;
}

FSlateColor SSonyPadLayerRow::Tint(ESonyPadLayerColor Color) const
{
	if (Feedback && Color == ESonyPadLayerColor::Automatic) { return FStyleColors::Foreground; }
	return LayerTint(Color, Number);
}

void SSonyPadLayerRow::Construct(const FArguments& Args)
{
	Feedback = Args._Feedback;
	OnActivated = Args._OnActivated;
	Mixer = Args._Mixer;
	Row = Args._Row;
	Number = Args._Number;
	FocusTarget = Args._FocusTarget;
	ScrollBox = Args._ScrollBox;
	OnReordered = Args._OnReordered;

	const auto Handle = SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("NoBorder"))).Padding(0.f)
		.Cursor_Lambda([this]() { return EditLocked() ? EMouseCursor::Default : EMouseCursor::GrabHand; })
		.ToolTipText_Lambda([this]()
		{
			return EditLocked() ? LOCTEXT("UnlockTheSelectionBeforeMovingIt", "Unlock the selection before moving it.")
				: LOCTEXT("DragAboveOrBelowAnotherRow", "Drag above or below another row. Selected rows move together without shifting their start times.");
		})
		.OnMouseButtonDown_Lambda([this](const FGeometry&, const FPointerEvent& Event) { return Select(Event, true); })
		[
			SNew(SImage).Image(FAppStyle::GetBrush(TEXT("Icons.DragHandle")))
				.ColorAndOpacity_Lambda([this]() { return Locked() ? FStyleColors::SelectInactive : FStyleColors::Foreground; })
		];

	const auto Swatch = SNew(SComboButton).HasDownArrow(false).IsFocusable(false)
		.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder")).ContentPadding(FMargin{3, 2})
		.IsEnabled_Lambda([this]() { return !EditLocked(); })
		.ToolTipText(LOCTEXT("SetTheColorASelectedRow", "Set the color. A selected row colors the whole selection."))
		.OnGetMenuContent(this, &SSonyPadLayerRow::ColorMenu)
		.ButtonContent()
		[
			SNew(SBox).WidthOverride(12.f).HeightOverride(18.f)
			[
				SNew(SImage).Image(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				.ColorAndOpacity_Lambda([this]() { return Tint(RowColor()); })
			]
		];

	const auto Name = SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("NoBorder"))).Padding(0.f)
		.OnMouseButtonDown_Lambda([this](const FGeometry&, const FPointerEvent& Event) { return Select(Event, false); })
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 5, 0)
				[
					SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%02d"), Number)))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
					.ColorAndOpacity_Lambda([this]() { return Tint(RowColor()); })
				]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SAssignNew(Label, SInlineEditableTextBlock)
					.Text_Lambda([this]() { return FText::FromString(DisplayName()); })
					.HintText(Feedback ? LOCTEXT("UnnamedCue", "Unnamed cue") : LOCTEXT("UnnamedGrip", "Unnamed grip"))
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.ColorAndOpacity_Lambda([this]() { return Selected() ? FStyleColors::AccentBlue : FStyleColors::Foreground; })
					.DoubleSelectDelay(0.f).IsSelected_Lambda([this]() { return Selected(); })
					.IsReadOnly_Lambda([this]() { return EditLocked(); })
					.ToolTipText_Lambda([this]()
					{
						return FText::FromString(DisplayName() + TEXT("\n") + LOCTEXT("LayerRenameHint", "Double-click or press F2 to rename. Ctrl toggles a row. Shift selects a range.").ToString());
					})
					.OnVerifyTextChanged_Lambda([](const FText& Text, FText& Error)
					{
						if (TimelineView::ValidName(Text.ToString())) { return true; }
						Error = LOCTEXT("EnterANameOnOneLine", "Enter a name on one line.");
						return false;
					})
					.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type Commit)
					{
						if (Commit == ETextCommit::OnCleared) { return; }
						if (Feedback) { (void)Feedback->RenameCue(Number - 1, Text.ToString()); }
						else { (void)Mixer->Rename(*Row, Text.ToString()); }
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()[Args._Status.Widget]
		];

	const auto Controls = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Handle]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Swatch]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(4, 0)[Name];
	TSharedRef<SWidget> Body = Controls;
	if (Feedback)
	{
		Controls->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0, 5, 0)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%.3f s"), Feedback->CueStart(Number - 1))); })
		];
		Controls->AddSlot().AutoWidth().VAlign(VAlign_Center)[Args._Content.Widget];
		Controls->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			LockButton([this]() { return Locked(); }, [this]() { Feedback->SetCueLocked(Number - 1, !Locked()); }, FocusTarget)
		];
	}
	else
	{
		Controls->AddSlot().AutoWidth().VAlign(VAlign_Center)[LayerLockButton(*Mixer, Row.ToSharedRef(), FocusTarget)];
		Body = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(LabelWidth)[Controls]]
			+ SHorizontalBox::Slot().FillWidth(1)[Args._Content.Widget];
	}

	const auto Indicator = [this](int32 Edge)
	{
		return SNew(SBox).HeightOverride(2.f)
			.Visibility_Lambda([this, Edge]() { return DropEdge == Edge ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			[SNew(SImage).Image(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"))).ColorAndOpacity(FStyleColors::AccentBlue)];
	};
	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder).Padding(Feedback ? FMargin{4, 1} : FMargin{10, 2}).BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.BorderBackgroundColor_Lambda([this]() { return Selected() ? FStyleColors::SelectParent : FStyleColors::Panel; })
			[Body]
		]
		+ SOverlay::Slot().VAlign(VAlign_Top)[Indicator(-1)]
		+ SOverlay::Slot().VAlign(VAlign_Bottom)[Indicator(1)]
	];
}

void SSonyPadLayerRow::BeginRename()
{
	if (EditLocked()) { return; }
	if (const auto Box = ScrollBox.Pin()) { Box->ScrollDescendantIntoView(SharedThis(this), false); }
	Label->EnterEditingMode();
}

FReply SSonyPadLayerRow::Select(const FPointerEvent& Event, bool bHandle)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton || Label->IsInEditMode()) { return FReply::Unhandled(); }
	const bool bModifier = Event.IsControlDown() || Event.IsShiftDown();
	if (bModifier || !bHandle || !Selected())
	{
		if (Feedback)
		{
			Feedback->SelectCue(Number - 1, Event.IsControlDown(), Event.IsShiftDown(), true);
			if (!bModifier && !bHandle) { OnActivated.ExecuteIfBound(); }
		}
		else { Mixer->SelectLayer(Row.ToSharedRef(), Event.IsControlDown(), Event.IsShiftDown()); }
	}
	FReply Reply = FReply::Handled();
	if (const auto Focus = FocusTarget.Pin()) { Reply.SetUserFocus(Focus.ToSharedRef(), EFocusCause::Mouse); }
	if (!bModifier && (bHandle || !Feedback) && !EditLocked()) { Reply.DetectDrag(SharedThis(this), EKeys::LeftMouseButton); }
	return Reply;
}

TSharedRef<SWidget> SSonyPadLayerRow::ColorMenu()
{
	FMenuBuilder Menu{true, nullptr};
	Menu.BeginSection(NAME_None, Feedback ? LOCTEXT("CueColor", "Cue color") : LOCTEXT("LayerColor", "Layer color"));
	const auto* Colors = StaticEnum<ESonyPadLayerColor>();
	for (int32 I = 0; I <= static_cast<int32>(ESonyPadLayerColor::Gray); ++I)
	{
		const auto Color = static_cast<ESonyPadLayerColor>(I);
		const auto Entry = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(12.f).HeightOverride(12.f)
				[SNew(SImage).Image(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"))).ColorAndOpacity(Tint(Color))]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
			[SNew(STextBlock).Text(Colors->GetDisplayNameTextByValue(I))];
		Menu.AddMenuEntry(FUIAction{
			FExecuteAction::CreateSPLambda(SharedThis(this), [this, Color]()
			{
				if (Feedback) { Feedback->SetCueColor(Number - 1, Color); }
				else { Mixer->SetLayerColor(*Row, Color); }
				if (const auto Focus = FocusTarget.Pin()) { (void)FSlateApplication::Get().SetKeyboardFocus(Focus); }
			}),
			FCanExecuteAction{}, FIsActionChecked::CreateSPLambda(SharedThis(this), [this, Color]() { return RowColor() == Color; })},
			Entry, NAME_None, Color == ESonyPadLayerColor::Automatic ?
				(Feedback ? LOCTEXT("FollowTheTriggerSide", "Follow the trigger side.") : LOCTEXT("FollowTheRowPosition", "Follow the row position.")) :
				LOCTEXT("KeepThisColorWhenMovingThe", "Keep this color when moving the row."), EUserInterfaceActionType::RadioButton);
	}
	Menu.EndSection();
	return Menu.MakeWidget();
}

FReply SSonyPadLayerRow::OnDragDetected(const FGeometry&, const FPointerEvent& Event)
{
	if (!Event.IsMouseButtonDown(EKeys::LeftMouseButton) || EditLocked() ||
		(Feedback ? Feedback->InGesture() : Mixer->InGesture()) || Label->IsInEditMode()) { return FReply::Unhandled(); }
	const auto Op = MakeShared<FTimelineRowDrag>();
	Op->Source = SharedThis(this);
	Op->Revision = Feedback ? Feedback->CueRevision() : 0;
	const int32 Count = Selected() ? (Feedback ? Feedback->SelectionCount() : Mixer->SelectionCount()) : 1;
	Op->CurrentHoverText = FText::FromString(Count > 1 ? FText::Format(LOCTEXT("Move01", "Move {0} {1}"), Count, Feedback ? LOCTEXT("Cues", "cues") : LOCTEXT("GripsLabel", "grips")).ToString() : DisplayName());
	Op->CurrentIconBrush = FAppStyle::GetBrush(TEXT("Icons.DragHandle"));
	Op->CurrentIconColorAndOpacity = Tint(RowColor());
	Op->SetupDefaults();
	if (FApp::CanEverRender()) { Op->Construct(); }
	return FReply::Handled().BeginDragDrop(Op);
}

void SSonyPadLayerRow::ScrollAtEdge(const FDragDropEvent& Event)
{
	const auto Box = ScrollBox.Pin();
	if (!Box) { return; }
	const auto& Bounds = Box->GetCachedGeometry();
	const FVector2f Local = Bounds.AbsoluteToLocal(Event.GetScreenSpacePosition());
	const float Direction = Local.Y < 13.f ? -1.f : Local.Y > Bounds.GetLocalSize().Y - 13.f ? 1.f : 0.f;
	if (Direction != 0.f) { Box->SetScrollOffset(Box->GetScrollOffset() + Direction * 4.f); }
}

bool SSonyPadLayerRow::MoveRow(const SSonyPadLayerRow& Source, uint64 Revision, bool bAfter, bool bCommit)
{
	if (Feedback)
	{
		if (Source.Feedback != Feedback || Revision != Feedback->CueRevision()) { return false; }
		return bCommit ? Feedback->Reorder(Source.Number - 1, Number - 1, bAfter)
			: Feedback->CanReorder(Source.Number - 1, Number - 1, bAfter);
	}
	if (Source.Mixer != Mixer) { return false; }
	return bCommit ? Mixer->Reorder(*Source.Row, *Row, bAfter) : Mixer->CanReorder(*Source.Row, *Row, bAfter);
}

FReply SSonyPadLayerRow::OnDragOver(const FGeometry& Geometry, const FDragDropEvent& Event)
{
	const auto Op = Event.GetOperationAs<FTimelineRowDrag>();
	if (!Op) { return FReply::Unhandled(); }
	const auto Source = Op->Source.Pin();
	const bool bAfter = BelowCenter(Geometry, Event);
	const bool bAllowed = Source && MoveRow(*Source, Op->Revision, bAfter, false);
	DropEdge = bAllowed ? (bAfter ? 1 : -1) : 0;
	Op->SetCursorOverride(bAllowed ? EMouseCursor::GrabHandClosed : EMouseCursor::SlashedCircle);
	ScrollAtEdge(Event);
	return FReply::Handled();
}

void SSonyPadLayerRow::OnDragLeave(const FDragDropEvent& Event)
{
	DropEdge = 0;
	if (const auto Op = Event.GetOperationAs<FTimelineRowDrag>()) { Op->SetCursorOverride({}); }
	SCompoundWidget::OnDragLeave(Event);
}

FReply SSonyPadLayerRow::OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event)
{
	DropEdge = 0;
	const auto Op = Event.GetOperationAs<FTimelineRowDrag>();
	if (!Op) { return FReply::Unhandled(); }
	const auto Source = Op->Source.Pin();
	FReply Reply = FReply::Handled();
	if (const auto Focus = FocusTarget.Pin()) { Reply.SetUserFocus(Focus.ToSharedRef(), EFocusCause::Mouse); }
	if (Source && MoveRow(*Source, Op->Revision, BelowCenter(Geometry, Event), true)) { OnReordered.ExecuteIfBound(); }
	return Reply;
}
}

#undef LOCTEXT_NAMESPACE
