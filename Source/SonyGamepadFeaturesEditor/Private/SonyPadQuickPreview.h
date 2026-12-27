#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SonyGamepadTypes.h"
#include "SonyPadHapticDraft.h"
#include "SonyPadTriggerDraft.h"

namespace SonyPad
{
struct FDebugView;
struct FFeedbackDraft;
struct IDiagnostics;

enum class EQuickPage : uint8 { Grips, Triggers, Feedback };

struct FPresetGuide
{
	FText Name;
	FText Feel;
	FText Tip;

	[[nodiscard]] bool Matches(const FString& Query) const;
	[[nodiscard]] FText Tooltip() const;
};

[[nodiscard]] TConstArrayView<FPresetGuide> PresetGuides(EQuickPage Page);
[[nodiscard]] TOptional<FText> ControllerPreviewProblem(const FDebugView& View, bool bTrigger, bool bGrips, bool bSpeaker);

// Browsing and tuning never bind to a loaded Advanced asset. The Feedback page uses its existing draft.
struct FQuickPreview
{
	FQuickPreview();
	EQuickPage Page = EQuickPage::Grips;
	TArray<FHapticDraft> Grips;
	TArray<FTriggerDraft> Triggers;
	int32 GripIndex = static_cast<int32>(ESonyPadGripPreset::HeavyHit);
	int32 TriggerIndex = static_cast<int32>(ESonyPadTriggerPreset::Rifle);
	FString Filter;
	bool bLoopGrips = false;

	[[nodiscard]] int32 Index() const;
	[[nodiscard]] bool Matches(int32 Row) const;
	[[nodiscard]] int32 MatchCount() const;
	[[nodiscard]] bool Select(EQuickPage Next, int32 Row);
	void ResetPreset();
	[[nodiscard]] TOptional<FText> Problem(const FDebugView& View, const FFeedbackDraft& Feedback, int32 Row,
		bool bHardware, bool bFocused, bool bPaused) const;
	[[nodiscard]] ESonyPadResult Play(IDiagnostics& Output, const FFeedbackDraft& Feedback, double Now,
		bool bHardware, bool bFocused, bool bPaused);
	void Tick(const FDebugView& View, const FFeedbackDraft& Feedback, double Now);
	void ClearPlayback();
	[[nodiscard]] bool Playing() const { return bPlaying; }
	[[nodiscard]] bool OnController() const { return DeviceId != 0; }
	[[nodiscard]] float Progress() const { return Fraction; }
	[[nodiscard]] float Cursor() const { return bPlaying ? Position : -1.f; }
	[[nodiscard]] float Seconds(const FFeedbackDraft& Feedback) const;

private:
	void InitializeGrip(int32 Row);
	void InitializeTrigger(int32 Row);
	bool bPlaying = false;
	int32 DeviceId = 0;
	double Started = 0.;
	float Fraction = 0.f;
	float Position = 0.f;
};
}
