#pragma once

#include "Input/Events.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadHapticDraft.h"
#include "SonyPadMixerPreview.h"
#include "SonyPadPlots.h"
#include "SonyPadQuickPreview.h"
#include "SonyPadTriggerDraft.h"
#include "Templates/Function.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SComboButton;
class SSearchBox;
class SSlider;
class UDataAsset;
class SScrollBox;
class SWrapBox;

namespace SonyPad
{
class SSonyPadLayerRow;

class SSonyGamepadTester final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSonyGamepadTester) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&);
	[[nodiscard]] virtual bool SupportsKeyboardFocus() const override;
	[[nodiscard]] virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	[[nodiscard]] virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	void Refresh(bool bPlaying, bool bVisible);
	void SetBrowserPreview(bool bActive) { bBrowserPreview = bActive; }
	void OpenAsset(UDataAsset* Asset);
	[[nodiscard]] bool HasPreviewSession() const;
	[[nodiscard]] bool CanCloseTester() const;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FQuickUITest;
	friend class FAssetWorkspaceTest;
	void ShowInputsForCapture() { Workspace = EWorkspace::Inputs; }
	void ShowEffectsForCapture() { Workspace = EWorkspace::Outputs; }
	[[nodiscard]] bool SetTriggerCapture(bool bShow);
	[[nodiscard]] bool SetFeedbackCapture(bool bShow, bool bOrganize = false, bool bMix = false);
	FHapticDraft& ShowGripsForCapture() { Workspace = EWorkspace::Grips; return Grip; }
	[[nodiscard]] bool ShowMixerForCapture(bool bShowTimeline, bool bShowLoop, bool bShowLayers);
	[[nodiscard]] FFeedbackDraft& FeedbackForTests() { return Feedback; }
	[[nodiscard]] FMixerPreview& MixerForTests() { return Mix; }
	[[nodiscard]] bool ToggleHistoryForCapture(bool bOpen);
	void FinishMixerCapture() { (void)Mix.Load(nullptr); }
#endif

private:
	enum class EWorkspace : uint8 { Inputs, Outputs, Grips, Mixer, Feedback, Hardware, Simple };
	enum class ETimelineEdit : uint8 { All, None, Earlier, Later, Copy, Paste, Duplicate, Remove };

	[[nodiscard]] TSharedRef<SWidget> TopBar();
	[[nodiscard]] TSharedRef<SWidget> Banner();
	[[nodiscard]] TSharedRef<SWidget> SimpleWorkspace();
	[[nodiscard]] TSharedRef<SWidget> PresetList();
	[[nodiscard]] TSharedRef<SWidget> PresetDetails();
	[[nodiscard]] TSharedRef<SWidget> PresetTransport();
	[[nodiscard]] TSharedRef<SWidget> QuickFeedbackSource();
	[[nodiscard]] TSharedRef<SWidget> QuickFeedbackControls();
	void SelectPreset(EQuickPage Page, int32 Row);
	void RefreshPresetList();
	void StopQuickPreview();
	[[nodiscard]] FReply PlayPreset(bool bHardware);
	[[nodiscard]] FReply EditPreset();
	[[nodiscard]] FReply SavePreset();
	[[nodiscard]] FText QuickStatus() const;
	[[nodiscard]] TSharedRef<SWidget> InputsWorkspace();
	[[nodiscard]] TSharedRef<SWidget> OutputsWorkspace();
	[[nodiscard]] TSharedRef<SWidget> GripsWorkspace();
	[[nodiscard]] TSharedRef<SWidget> FeedbackWorkspace();
	[[nodiscard]] TSharedRef<SWidget> FeedbackSources();
	[[nodiscard]] TSharedRef<SWidget> CueControls(int32 Index);
	[[nodiscard]] bool UpdatePreviewTriggers(const FFeedbackTimeline& Timeline);
	void SetCueStrength(int32 Index, float Value);
	[[nodiscard]] FReply ToggleCueMix(int32 Index, bool FSonyPadCueMix::* Flag);
	[[nodiscard]] FReply PreviewTriggerCue(int32 Index);
	void SyncCueRows();
	void RevealActiveCue();
	[[nodiscard]] TSharedRef<SWidget> FeedbackCueHeader();
	[[nodiscard]] TSharedRef<SWidget> FeedbackCues();
	[[nodiscard]] TSharedRef<SWidget> FeedbackLevels();
	void SeekFeedback(float Seconds);
	void StopFeedbackPreview();
	void SetFeedbackLoop(float First, float End);
	[[nodiscard]] FReply PlayFeedbackPreview(bool bLoop);
	[[nodiscard]] TSharedRef<SWidget> FeedbackTimelineTools();
	bool bFeedbackHardware = false;
	[[nodiscard]] TSharedRef<SWidget> FeedbackTransport();
	[[nodiscard]] bool CanDiscardFeedback() const;
	bool LoadFeedback(USonyPadFeedback* Asset);
	void ChangeFeedback(const FText& Label, bool bRender);
	[[nodiscard]] FText FeedbackStatus() const;
	[[nodiscard]] TSharedRef<SWidget> MixerWorkspace();
	[[nodiscard]] TSharedRef<SWidget> MixerAssetBar();
	[[nodiscard]] TSharedRef<SWidget> MixerHistoryTools();
	template <typename TimelineType>
	[[nodiscard]] TSharedRef<SWidget> HistoryTools(TimelineType& Track, TSharedPtr<SComboButton>& Button);
	template <typename TimelineType>
	[[nodiscard]] TSharedRef<SWidget> HistoryMenu(TimelineType& Track);
	[[nodiscard]] FReply RestoreTimelineEdit(int32 Index);
	[[nodiscard]] TSharedRef<SWidget> MixerSpeakerBar();
	[[nodiscard]] TSharedRef<SWidget> MixerTransportBar();
	template <typename TimelineType>
	[[nodiscard]] TSharedRef<SWidget> BuildTimelineTools(TimelineType& Track);
	[[nodiscard]] TSharedRef<SWidget> MixerTimelineTools();
	[[nodiscard]] TSharedRef<SWidget> TimelineSelectionTools(EWorkspace Target);
	[[nodiscard]] TOptional<FText> CueEditProblem(ETimelineEdit Action) const;
	[[nodiscard]] FReply EditCues(ETimelineEdit Action);
	[[nodiscard]] TOptional<FText> LayerEditProblem(ETimelineEdit Action) const;
	[[nodiscard]] FReply EditLayers(ETimelineEdit Action);
	[[nodiscard]] TSharedRef<SWidget> TimelineRow(TSharedPtr<FPreviewLayer> Row, int32 Number, bool bHeader = false);
	[[nodiscard]] bool CanDiscardMix() const;
	bool LoadMix(USonyPadHapticMix* Asset);
	[[nodiscard]] TSharedRef<SWidget> MixerRow(TSharedRef<FPreviewLayer> Row, int32 Number);
	[[nodiscard]] TSharedRef<SWidget> MixerPresets();
	void ChangeWorkspace(EWorkspace Next);
	void AddToMixer(const FSonyPadHapticSettings& Settings, const FString& Name = {});
	void RebuildMixerRows(bool bScrollToEnd = false);
	[[nodiscard]] bool CanPlayMix(bool bNeedsSpeaker) const;
	[[nodiscard]] FText MixerStatus() const;
	[[nodiscard]] FReply PlayMix(FPreviewLayer* Only = nullptr);
	[[nodiscard]] TSharedRef<SWidget> GripSourcePanel();
	[[nodiscard]] TSharedRef<SWidget> WavePicker(EWaveTarget Target);
	[[nodiscard]] TSharedRef<SWidget> SpeakerTrackPanel();
	[[nodiscard]] TSharedRef<SWidget> ImportPairButton(bool bForMix);
	[[nodiscard]] TSharedRef<SWidget> WaveImportOptions(bool bForMix);
	[[nodiscard]] FReply ImportWave(EWaveTarget Target, bool bForMix = false, WaveImport::FRange Range = {});
	[[nodiscard]] TSharedRef<SWidget> GripParameter(const FText& Label, const FText& Tooltip, float& Value,
		float Min, float Max, float Step);
	[[nodiscard]] TSharedRef<SWidget> FloatControl(const FText& Label, const FText& Tooltip, float& Value,
		float Min, float Max, float Step, TFunction<void()> OnChanged, EWorkspace Target = EWorkspace::Grips,
		TFunction<void(float)> OnSet = {});
	void ChangeGrip();
	void StopGripPreview();
	[[nodiscard]] bool CanDiscardGripDraft() const;
	bool LoadGrip(USonyPadHapticEffect* Effect);
	[[nodiscard]] FReply PlayGripPreview(bool bLoop);
	[[nodiscard]] TSharedRef<SWidget> HardwareWorkspace();
	[[nodiscard]] TSharedRef<SWidget> TriggersPanel();
	[[nodiscard]] TSharedRef<SWidget> TriggerAssetBar();
	[[nodiscard]] TSharedRef<SWidget> TriggerTargets();
	[[nodiscard]] TSharedRef<SWidget> TriggerPresets();
	[[nodiscard]] bool CanDiscardTriggerDraft() const;
	bool LoadTrigger(USonyPadTriggerEffectAsset* Asset);
	[[nodiscard]] TSharedRef<SWidget> LightPanel();
	[[nodiscard]] TSharedRef<SWidget> HapticsPanel();
	[[nodiscard]] TSharedRef<SWidget> SpeakerPanel();
	[[nodiscard]] TSharedRef<SWidget> TriggerLeaseRow(ESlot Side, const TCHAR* Label);
	[[nodiscard]] TSharedRef<SWidget> RgbRow(const TCHAR* Name, int32& Channel, FSlateColor Accent);
	[[nodiscard]] TSharedRef<SWidget> ParamRow(const FText& Label, const FText& Tooltip, int32& Value,
		TAttribute<TOptional<int32>> MinAttr, TAttribute<TOptional<int32>> MaxAttr, TAttribute<bool> EnabledAttr,
		TSharedPtr<SSlider>* OutSlider, TFunction<void(int32)> OnChanged, TFunction<void()> OnCommit = {});
	[[nodiscard]] TSharedRef<SWidget> InfoRow(const FText& Label, TAttribute<FText> Value);

	[[nodiscard]] bool Available(ESlot Slot) const;
	[[nodiscard]] FText GripStatus() const;
	[[nodiscard]] bool IsSlotActive(ESlot Slot) const;
	[[nodiscard]] bool HasActiveTests() const;
	[[nodiscard]] FColor SelectedLightColor() const;
	[[nodiscard]] FReply ApplyLight(bool bFromSlider = false);
	[[nodiscard]] FReply HandleResult(ESonyPadResult Result);
	[[nodiscard]] FReply Send(ESlot Slot, FColor Color, FSonyPadTriggerEffect Effect);
	[[nodiscard]] FReply StartTriggerTest();
	[[nodiscard]] FReply StopTriggerTarget();
	void SyncTriggerRanges();
	void RebuildDevices();
	[[nodiscard]] FText Hint() const;
	[[nodiscard]] FText OutputStatus() const;
	[[nodiscard]] EActiveTimerReturnType Redraw(double, float);

	const FDebugView& View = Diagnostics().View;
	FPlotHistory History;
	FHapticDraft Grip;
	FTriggerDraft Trigger;
	FFeedbackDraft Feedback;
	FMixerPreview Mix;
	bool bTimeline = false;
	bool bMixerScrollbarVisible = false;
	double LastMixTime = 0.;
	TSharedPtr<SScrollBox> CueList;
	TArray<TWeakPtr<SSonyPadLayerRow>> CueRows;
	int32 LastVisibleCue = INDEX_NONE;
	TSharedPtr<SScrollBox> MixerRows;
	TArray<TWeakPtr<SSonyPadLayerRow>> TimelineRows;
	TSharedPtr<SComboButton> MixHistoryButton;
	TSharedPtr<SComboButton> FeedbackHistoryButton;
	TSharedPtr<SWrapBox> DeviceList;
	TSharedPtr<SSlider> StartSlider;
	TSharedPtr<SSlider> EndSlider;
	TArray<int32> ListedIds;
	FString Error;
	FString Notice;
	EWorkspace Workspace = EWorkspace::Simple;
	EWorkspace LastAdvanced = EWorkspace::Inputs;
	FQuickPreview Quick;
	TSharedPtr<SBox> QuickDetails;
	TSharedPtr<SScrollBox> PresetRows;
	TSharedPtr<SSearchBox> PresetSearch;
	int32 LastSelectedId = 0;
	int32 LightR = 0;
	int32 LightG = 112;
	int32 LightB = 224;
	int32 RumbleLowPct = 28;
	int32 RumbleHighPct = 20;
	int32 HapticAmpPct = 18;
	int32 HapticFreqHz = 120;
	int32 SpeakerLevelPct = 15;
	bool bPaused = false;
	bool bBrowserPreview = false;
	bool bFocused = false;
};
}
