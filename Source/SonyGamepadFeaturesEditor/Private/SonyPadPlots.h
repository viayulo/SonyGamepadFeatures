#pragma once

#include "Delegates/Delegate.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Misc/Attribute.h"
#include "SonyGamepadTypes.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedbackTimeline.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

namespace SonyPad
{
struct FFeedbackDraft;

enum class EFeedbackCueEdit : uint8 { Move, TrimStart, TrimEnd };

// The timeline paints this proposal while dragging. Only a valid drop changes the draft.
struct FFeedbackCueEdit
{
	int32 Index = INDEX_NONE;
	FFeedbackSpan Span;
	int64 StartDelta = 0;
	int64 EndDelta = 0;
	bool bAllowed = false;

	[[nodiscard]] FFeedbackSpan Transform(FFeedbackSpan Source) const
	{
		return {Source.Start + StartDelta, Source.End + EndDelta};
	}
};

DECLARE_DELEGATE_TwoParams(FOnFeedbackRegion, float, float);

class SSonyPadFeedbackTimeline final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SSonyPadFeedbackTimeline) {}
		SLATE_ARGUMENT(FFeedbackDraft*, Draft)
		// An independent preview clock requests a read-only overview of the whole sequence.
		SLATE_ATTRIBUTE(float, PreviewSeconds)
		SLATE_ARGUMENT(TWeakPtr<SWidget>, FocusTarget)
		SLATE_EVENT(FSimpleDelegate, OnSeek)
		SLATE_EVENT(FOnFeedbackRegion, OnRegion)
		SLATE_EVENT(FSimpleDelegate, OnCueChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	[[nodiscard]] virtual FVector2D ComputeDesiredSize(float) const override { return {280., 113.}; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool) const override;
	[[nodiscard]] virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override;

private:
	enum class EDrag : uint8 { None, Scrub, Cue, Region, Select };
	TWeakPtr<SWidget> FocusTarget;
	int32 PressedCue = INDEX_NONE;
	bool bRange = false;
	bool bToggle = false;
	void DragTo(const FGeometry& Geometry, const FPointerEvent& Event);
	FFeedbackDraft* Draft = nullptr;
	TAttribute<float> PreviewSeconds;
	FSimpleDelegate OnSeek, OnCueChanged;
	FOnFeedbackRegion OnRegion;
	EDrag Drag = EDrag::None;
	EFeedbackCueEdit Kind = EFeedbackCueEdit::Move;
	FFeedbackCueEdit Proposal;
	float DragRange = 0.f;
	float DragOrigin = 0.f;
	float DragOffset = 0.f;
	float PressX = 0.f;
	float Anchor = 0.f;
	float Endpoint = 0.f;
	float OriginalTime = 0.f;
};

class FMixerPreview;
struct FPreviewLayer;

// One reusable strip on the mixer's shared scale. Number zero is the speaker.
class SSonyPadTimeline final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SSonyPadTimeline) {}
		SLATE_ARGUMENT(FMixerPreview*, Mixer)
		SLATE_ARGUMENT(TWeakPtr<SWidget>, FocusTarget)
		SLATE_ARGUMENT(TSharedPtr<FPreviewLayer>, Row)
		SLATE_ARGUMENT(int32, Number)
		SLATE_ARGUMENT(bool, Ruler)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	[[nodiscard]] virtual FVector2D ComputeDesiredSize(float) const override { return {220., 30.}; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;
	[[nodiscard]] virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override;

private:
	[[nodiscard]] float SecondsAt(const FGeometry& Geometry, const FPointerEvent& Event) const;
	void DragRuler(const FGeometry& Geometry, const FPointerEvent& Event);
	FMixerPreview* Mixer = nullptr;
	TWeakPtr<SWidget> FocusTarget;
	TSharedPtr<FPreviewLayer> Row;
	int32 Number = 0;
	float PressX = 0.f;
	float DragOffset = 0.f;
	float RegionAnchor = 0.f;
	bool bDraggingClip = false;
	bool bSelectingRegion = false;
	bool bRuler = false;
};

enum class EPlot : uint8 { Controls, GyroCurve, Touch, TriggerCurve, Grips, PresetShape };

// Visual approximation of resistance across trigger travel, shared with asset thumbnails.
struct FTriggerCurve
{
	explicit FTriggerCurve(const FSonyPadTriggerEffect& Effect);
	[[nodiscard]] float Force(float Zone) const;

	bool bWeapon, bVib, bActive;
	int32 Start, End, Strength;
	float Cycles;
};

// A bounded display cache. Building the waveform and scanning PCM never happens in OnPaint.
struct FGripPlot
{
	TArray<float> Trace[3];
	float Peak[3]{};
	float DurationMs = 0.f;
	float CursorMs = -1.f;
	FSonyPadWaveLoop GripLoop;
	FSonyPadWaveLoop SpeakerLoop;

	void Update(TConstArrayView<float> Stereo, TConstArrayView<float> Mono = {});
};

struct FPlotHistory
{
	static constexpr int32 GyroSamples = 90;
	static constexpr int32 TrailPoints = 24;

	FVector Gyro[GyroSamples]{};
	int32 GyroHead = 0;
	int32 GyroCount = 0;

	FVector2D Trails[2][TrailPoints]{};
	int32 TrailCount[2]{};

	void Reset();
	void ResetMotion();
	void Push(const FDebugView& View);
};

class SSonyPadPlot final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SSonyPadPlot) {}
		SLATE_ARGUMENT(EPlot, Plot)
		SLATE_ARGUMENT(const FPlotHistory*, History)
		SLATE_ARGUMENT(const FGripPlot*, Grips)
		SLATE_ATTRIBUTE(FSonyPadTriggerEffect, TriggerEffect)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	[[nodiscard]] virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;

private:
	EPlot Plot = EPlot::Controls;
	const FPlotHistory* History = nullptr;
	const FGripPlot* Grips = nullptr;
	TAttribute<FSonyPadTriggerEffect> TriggerEffect;
};
}
