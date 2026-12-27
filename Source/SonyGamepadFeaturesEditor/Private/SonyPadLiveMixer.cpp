#include "SonyGamepadTester.h"

#include "AssetRegistry/AssetData.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadPlots.h"
#include "SonyPadQuickPreview.h"
#include "SonyPadWaveImport.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "Types/SlateStructs.h"
#include "UObject/Class.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
[[nodiscard]] FString SourceName(const FSonyPadHapticSettings& Settings)
{
	switch (Settings.Source)
	{
	case ESonyPadHapticSource::Preset:
		return StaticEnum<ESonyPadGripPreset>()->GetDisplayNameTextByValue(static_cast<int64>(Settings.Preset)).ToString();
	case ESonyPadHapticSource::Pulse:
		return FText::Format(LOCTEXT("Pulse0Hz", "Pulse  ·  {0} Hz"),
			FText::FromString(FString::Printf(TEXT("%.0f"), Settings.FrequencyHz))).ToString();
	default:
		return Settings.GripFileName.IsEmpty() ? LOCTEXT("GripWAV", "Grip WAV").ToString() : Settings.GripFileName;
	}
}

void AddExample(FMixerPreview& Mix)
{
	const FMixerPreview::FEdit Edit{Mix, LOCTEXT("AddWindHeavyHit", "Add Wind + Heavy Hit").ToString()};
	FSonyPadHapticSettings Settings;
	Settings.Preset = ESonyPadGripPreset::Wind;
	Settings.Strength = .25f;
	if (Mix.Add(Settings, SourceName(Settings))) { Mix.Layers.Last()->bLoop = true; }
	Settings.Preset = ESonyPadGripPreset::HeavyHit;
	Settings.Strength = .5f;
	if (Mix.Add(Settings, SourceName(Settings))) { Mix.Layers.Last()->Priority = 1; }
}
}

void SSonyGamepadTester::AddToMixer(const FSonyPadHapticSettings& Settings, const FString& Name)
{
	if (!Mix.Add(Settings, Name.IsEmpty() ? SourceName(Settings) : Name))
	{
		Error = Mix.Full() ? LOCTEXT("RemoveALayerBeforeAddingAnother", "Remove a layer before adding another.").ToString() : LOCTEXT("ThisEffectHasNoValidGrip", "This effect has no valid grip waveform.").ToString();
		return;
	}
	ChangeWorkspace(EWorkspace::Mixer);
	Error.Reset();
	RebuildMixerRows(true);
}

void SSonyGamepadTester::RebuildMixerRows(bool bScrollToEnd)
{
	MixerRows->ClearChildren();
	TimelineRows.Reset();
	Mix.DragSpan = 0.f;
	if (bTimeline)
	{
		MixerRows->AddSlot()
		[
			SNew(SBox).Visibility_Lambda([this]()
			{
				return Mix.Layers.IsEmpty() || Mix.Speaker.Samples.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
			})
			[TimelineRow(nullptr, 0)]
		];
	}
	for (int32 Index = 0; Index < Mix.Layers.Num(); ++Index)
	{
		const auto& Row = Mix.Layers[Index];
		MixerRows->AddSlot().Padding(0, bTimeline ? 3 : 0, 0, bTimeline ? 0 : 4)
			[bTimeline ? TimelineRow(Row, Index + 1) : MixerRow(Row, Index + 1)];
	}
	if (bScrollToEnd) { MixerRows->ScrollToEnd(); }
}

bool SSonyGamepadTester::CanPlayMix(bool bNeedsSpeaker) const
{
	if (!bFocused || bPaused || Mix.Layers.IsEmpty()) { return false; }
	if (!Mix.Hardware()) { return true; }
	if (!Available(ESlot::Haptics) || IsSlotActive(ESlot::TestRumble) ||
		(IsSlotActive(ESlot::Haptics) && !View.MixerPreview)) { return false; }
	return !bNeedsSpeaker || (View.Caps.bSynchronizedAudio && Available(ESlot::Speaker) &&
		(!IsSlotActive(ESlot::Speaker) || View.MixerSpeaker.IsValid()));
}

FText SSonyGamepadTester::MixerStatus() const
{
	if (Mix.LoopingRegion())
	{
		return FText::Format(LOCTEXT("LoopSelectionHint", "{0}  {1} – {2} s. Stop Mix keeps the selected region."),
			Mix.Paused() ? LOCTEXT("LoopPaused", "Loop paused") : LOCTEXT("Looping", "Looping"),
			FText::FromString(FString::Printf(TEXT("%.3f"), Mix.LoopStart())),
			FText::FromString(FString::Printf(TEXT("%.3f"), Mix.LoopEnd())));
	}
	if (bTimeline && !Mix.HasSession() && Mix.LoopRegion().IsSet() && !Mix.CanPlayLoop())
	{
		return LOCTEXT("TheLoopContainsNoTracksDrag", "The loop contains no tracks. Drag a blue boundary to include a clip.");
	}
	if (Mix.ShowingSelection() && !Mix.CanPlaySelection())
	{
		return LOCTEXT("NoTracksRemainHereSelectAn", "No tracks remain here. Select an earlier time or use Play All.");
	}
	if (Mix.ShowingSelection() && CanPlayMix(Mix.SpeakerAtSelection()))
	{
		return LOCTEXT("ShowingTheNext250MsPlay", "Showing the next 250 ms. Play From Here starts at the orange marker.");
	}
	if (Mix.Paused() && CanPlayMix(Mix.SpeakerPlaying()))
	{
		return LOCTEXT("ResumeContinuesAtTheWhitePlayhead", "Resume continues at the white playhead. Play From Here returns to the orange marker.");
	}
	if (!Mix.Hardware())
	{
		return LOCTEXT("PreviewTheMixWithoutSendingVibration", "Preview the mix without sending vibration or sound to a controller.");
	}
	if (!View.Selected || !View.Caps.bWaveformHaptics) { return GripStatus(); }
	if (IsSlotActive(ESlot::TestRumble) || (IsSlotActive(ESlot::Haptics) && !View.MixerPreview))
	{
		return LOCTEXT("StopTheActiveGripOrRumble", "Stop the active grip or rumble test before starting the mix.");
	}
	if (Mix.Speaker.Enabled())
	{
		if (!View.Caps.bSynchronizedAudio || !View.Caps.bSpeaker)
		{
			return LOCTEXT("SynchronizedAudioUnavailableMuteTheSpeaker", "Synchronized audio unavailable. Mute the speaker to play grips only.");
		}
		if (IsSlotActive(ESlot::Speaker) && !View.MixerSpeaker)
		{
			return LOCTEXT("StopTheSpeakerTestOrMute", "Stop the speaker test or mute the speaker to play grips only.");
		}
		return LOCTEXT("PlayAllStartsGripsAndSpeaker", "Play All starts grips and speaker together. Start with low levels.");
	}
	return LOCTEXT("SendsTheGripsToTheSelected", "Sends the grips to the selected controller. Start with low strengths.");
}

FReply SSonyGamepadTester::PlayMix(FPreviewLayer* Only)
{
	if ((Only && (Mix.Paused() || Mix.LoopingRegion())) || !CanPlayMix(!Only && Mix.Speaker.Enabled())) { return FReply::Handled(); }
	Notice.Reset();
	if (!Only || !Mix.Running()) { LastMixTime = FPlatformTime::Seconds(); }
	return HandleResult(Mix.Play(Only));
}

TSharedRef<SWidget> SSonyGamepadTester::MixerPresets()
{
	FMenuBuilder Menu{true, nullptr};
	const auto* Enum = StaticEnum<ESonyPadGripPreset>();
	for (int32 Index = 0; Index <= static_cast<int32>(ESonyPadGripPreset::SurfaceFriction); ++Index)
	{
		Menu.AddMenuEntry(Enum->GetDisplayNameTextByValue(Index),
			PresetGuides(EQuickPage::Grips)[Index].Tooltip(), FSlateIcon{},
			FUIAction{FExecuteAction::CreateSPLambda(SharedThis(this), [this, Index]()
			{
				FSonyPadHapticSettings Settings;
				Settings.Preset = static_cast<ESonyPadGripPreset>(Index);
				AddToMixer(Settings);
			})});
	}
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SSonyGamepadTester::MixerRow(TSharedRef<FPreviewLayer> Row, int32 Number)
{
	const auto Toggle = [this, Row](const FText& Label, const FText& HintText, bool& Value)
	{
		return SNew(SCheckBox)
			.ToolTipText(HintText)
			.IsChecked_Lambda([&Value]() { return Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, Row, &Value, Label](ECheckBoxState Check)
			{
				const FMixerPreview::FEdit Edit{Mix, Label.ToString(), *Row->Name};
				Value = Check == ECheckBoxState::Checked;
				Mix.Update();
			})
			[SNew(STextBlock).Text(Label)];
	};
	const auto LevelsChanged = [this, Row]() { Mix.Update(); };
	const auto Info = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%02d   %s"), Number, *Row->Name)))
				.ToolTipText(FText::FromString(Row->Name + WaveImport::LoopDescription(Row->Grip.ActiveGripLoop())))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
				.ColorAndOpacity_Lambda([Row, Number]() { return LayerTint(Row->LayerColor, Number); })
			]
			+ SHorizontalBox::Slot().AutoWidth()[LayerLockButton(Mix, Row)]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
			.ColorAndOpacity_Lambda([this, Row]()
			{
				return Row->Playing() && !Mix.Muted(*Row) ? FStyleColors::AccentBlue : FStyleColors::Foreground;
			})
			.Text_Lambda([this, Row]()
			{
				if (Row->Playing() && Row->Live.Timeline.Waiting())
				{
					const auto& Head = Row->Live.Timeline;
					return FText::Format(LOCTEXT("StartsIn0S", "Starts in {0} s"),
						FText::FromString(FString::Printf(TEXT("%.2f"), static_cast<float>(Head.FramesUntilStart()) / Grips::SampleRate)));
				}
				const FString Status = Mix.Muted(*Row) ? LOCTEXT("Muted", "Muted").ToString() : !Row->Playing() ? LOCTEXT("Ready", "Ready").ToString() :
					Mix.Paused() ? LOCTEXT("Paused", "Paused").ToString() : Row->Live.Duck < .98f ? LOCTEXT("Ducked", "Ducked").ToString() :
					Row->bLoop ? LOCTEXT("Looping", "Looping").ToString() : LOCTEXT("Playing", "Playing").ToString();
				return FText::FromString(FString::Printf(TEXT("%s  ·  %.0f ms"), *Status, Row->Samples().Num() / 96.f));
			})
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(4.f)
			[
				SNew(SProgressBar).Percent_Lambda([Row]() { return TOptional<float>{Row->Live.Progress}; })
				.FillColorAndOpacity(FStyleColors::AccentBlue)
			]
		];

	const auto Actions = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin{6, 4})
				.Text_Lambda([Row]() { return Row->Playing() ? LOCTEXT("Restart", "Restart") : LOCTEXT("Play", "Play"); })
				.IsEnabled_Lambda([this]() { return !Mix.Paused() && !Mix.LoopingRegion() && CanPlayMix(false); })
				.ToolTipText(LOCTEXT("PlayThisLayerIndependentlyStopRegion", "Play this layer independently. Stop region playback or resume a paused mix first."))
				.OnClicked_Lambda([this, Row]() { return PlayMix(&*Row); })
			]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(5, 0)
			[
				SNew(SButton).Text(LOCTEXT("Stop", "Stop")).HAlign(HAlign_Center)
				.IsEnabled_Lambda([Row]() { return Row->Playing(); })
				.OnClicked_Lambda([this, Row]() { Mix.StopLayer(*Row); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SButton).Text(LOCTEXT("Remove", "Remove")).HAlign(HAlign_Center)
				.IsEnabled_Lambda([Row]() { return !Row->bLocked; })
				.ToolTipText(LOCTEXT("StopAndRemoveThisLayerThe", "Stop and remove this layer. The source stays unchanged."))
				.OnClicked_Lambda([this, Row]()
				{
					Mix.Remove(Row);
					RebuildMixerRows();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(SHorizontalBox).IsEnabled_Lambda([Row]() { return !Row->bLocked; })
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[Toggle(LOCTEXT("Loop", "Loop"), LOCTEXT("RepeatTheEmbeddedWAVLoopOr", "Repeat the embedded WAV loop or the full clip. Turn off to play through the tail."), Row->bLoop)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)
			[Toggle(LOCTEXT("Mute", "Mute"), LOCTEXT("SilenceThisLayerWhileItsClock", "Silence this layer while its clock runs. If a buried hit comes back, reduce this layer’s strength."), Row->bMute)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[Toggle(LOCTEXT("Solo", "Solo"), LOCTEXT("PreviewOnlySoloedLayersMuteStill", "Preview only soloed layers. Mute still applies."), Row->bSolo)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 5, 0)
			[SNew(STextBlock).Text(LOCTEXT("Priority", "Priority"))]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SSpinBox<int32>).MinSliderValue(-10).MaxSliderValue(10).Delta(1)
				.ToolTipText(LOCTEXT("HigherPrioritiesSoftenLowerOnesDuring", "Higher priorities soften lower ones during active vibration. Give a landing priority over road texture if the hit is getting lost."))
				.Value_Lambda([Row]() { return Row->Priority; })
				.OnBeginSliderMovement_Lambda([this]() { Mix.BeginGesture(); })
				.OnEndSliderMovement_Lambda([this](int32) { Mix.EndGesture(); })
				.OnValueChanged_Lambda([this, Row](int32 Priority)
				{
					const FMixerPreview::FEdit Edit{Mix, LOCTEXT("Priority", "Priority").ToString(), *Row->Name};
					Row->Priority = Priority;
					Mix.Update();
				})
			]
		];

	return SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(FMargin{12, 8})
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(.34f).VAlign(VAlign_Center).Padding(0, 0, 18, 0)[Info]
		+ SHorizontalBox::Slot().FillWidth(.66f).VAlign(VAlign_Center).Padding(0, 0, 18, 0)
		[
			SNew(SVerticalBox).IsEnabled_Lambda([Row]() { return !Row->bLocked; })
			+ SVerticalBox::Slot().AutoHeight()
			[FloatControl(LOCTEXT("Strength", "Strength"), LOCTEXT("Value0IsSilent1IsFull", "0 is silent. 1 is full level."), Row->Grip.Strength, 0.f, 1.f, .01f, LevelsChanged, EWorkspace::Mixer)]
			+ SVerticalBox::Slot().AutoHeight()
			[FloatControl(LOCTEXT("Pan", "Pan"), LOCTEXT("Value1Left0BothGrips1", "−1 left, 0 both grips, +1 right."), Row->Grip.Pan, -1.f, 1.f, .01f, LevelsChanged, EWorkspace::Mixer)]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(292.f)[Actions]]
	];
}

bool SSonyGamepadTester::CanDiscardMix() const
{
	return !Mix.HasEdits() || FMessageDialog::Open(EAppMsgType::YesNo,
		LOCTEXT("DiscardTheUnsavedChangesInLive", "Discard the unsaved changes in Live Mixer?")) == EAppReturnType::Yes;
}

bool SSonyGamepadTester::LoadMix(USonyPadHapticMix* Asset)
{
	if (!CanDiscardMix()) { return false; }
	Error.Reset();
	Notice.Reset();
	if (!Mix.Load(Asset)) { Error = Mix.Message; return false; }
	RebuildMixerRows();
	MixerRows->ScrollToStart();
	return true;
}

TSharedRef<SWidget> SSonyGamepadTester::MixerAssetBar()
{
	const auto SaveButton = [this](bool bCopy)
	{
		return SNew(SButton).ContentPadding(FMargin{8, 4})
			.NormalPaddingOverride(FMargin{1}).PressedPaddingOverride(FMargin{1, 2, 1, 0})
			.Text(bCopy ? LOCTEXT("SaveAsDialog", "Save As…") : LOCTEXT("Save", "Save"))
			.ToolTipText(bCopy ? LOCTEXT("SaveANewSonyHapticMix", "Save a new Sony Haptic Mix with all rows and their current settings.")
				: LOCTEXT("UpdateTheSelectedMixAndSave", "Update the selected mix and save its package. Original grip effects stay unchanged."))
			.IsEnabled_Lambda([this, bCopy]() { return !bPaused && !Mix.Layers.IsEmpty() && (bCopy || Mix.GetAsset()); })
			.OnClicked_Lambda([this, bCopy]()
			{
				Error.Reset();
				Mix.Save(bCopy);
				return FReply::Handled();
			});
	};
	return SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Header")))
	.Padding_Lambda([this]() { return FMargin{10, bTimeline ? 4.f : 7.f}; })
	[
		SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding({6, 5})
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
			.Text(LOCTEXT("SonyHapticMix", "Sony Haptic Mix"))
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(196.f)
			[
				SNew(SObjectPropertyEntryBox).AllowedClass(USonyPadHapticMix::StaticClass())
				.DisplayThumbnail(false).AllowClear(true).DisplayUseSelected(true).DisplayBrowse(true)
				.ToolTipText(LOCTEXT("LoadASavedMixPlaybackStays", "Load a saved mix. Playback stays stopped until you press Play."))
				.ObjectPath_Lambda([this]()
				{
					const auto* Asset = Mix.GetAsset();
					return Asset ? Asset->GetPathName() : FString{};
				})
				.OnObjectChanged_Lambda([this](const FAssetData& Data)
				{
					auto* Asset = Cast<USonyPadHapticMix>(Data.GetAsset());
					if (!Data.IsValid() || Asset) { LoadMix(Asset); }
					else { Error = LOCTEXT("CouldNotLoadTheSelectedMix", "Could not load the selected mix.").ToString(); }
				})
			]
		]
		+ SWrapBox::Slot()[SaveButton(true)]
		+ SWrapBox::Slot()[SaveButton(false)]
		+ SWrapBox::Slot()
		[
			SNew(SButton).ContentPadding(FMargin{8, 4}).Text(LOCTEXT("Reload", "Reload"))
			.NormalPaddingOverride(FMargin{1}).PressedPaddingOverride(FMargin{1, 2, 1, 0})
			.IsEnabled_Lambda([this]() { return Mix.GetAsset() != nullptr; })
			.OnClicked_Lambda([this]() { LoadMix(Mix.GetAsset()); return FReply::Handled(); })
		]
		+ SWrapBox::Slot()
		[
			SNew(SButton).ContentPadding(FMargin{8, 4}).Text(LOCTEXT("New", "New"))
			.NormalPaddingOverride(FMargin{1}).PressedPaddingOverride(FMargin{1, 2, 1, 0})
			.ToolTipText(LOCTEXT("StartABlankMixWithoutChanging", "Start a blank mix without changing the saved asset."))
			.OnClicked_Lambda([this]() { LoadMix(nullptr); return FReply::Handled(); })
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(8, 0)[MixerHistoryTools()]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(STextBlock).ColorAndOpacity(FStyleColors::Warning)
			.Text_Lambda([this]() { return Mix.HasEdits() ? LOCTEXT("Unsaved", "Unsaved") : FText::GetEmpty(); })
			.ToolTipText(LOCTEXT("TheWorkingMixHasUnsavedChanges", "The working mix has unsaved changes."))
		]
	];
}

TSharedRef<SWidget> SSonyGamepadTester::MixerSpeakerBar()
{
	const auto HasCue = [this]() { return !Mix.Speaker.Samples.IsEmpty(); };
	const auto Toggle = [this](const FText& Label, const FText& HintText, bool& Value, bool bSolo = false)
	{
		return SNew(SCheckBox)
			.ToolTipText(HintText)
			.IsEnabled_Lambda([this, bSolo]() { return bSolo ? Mix.SpeakerPlaying() : !Mix.Speaker.Samples.IsEmpty(); })
			.IsChecked_Lambda([&Value]() { return Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, &Value, bSolo](ECheckBoxState Check)
			{
				if (bSolo)
				{
					Value = Check == ECheckBoxState::Checked;
					Mix.Update();
					return;
				}
				const FMixerPreview::FEdit Edit{Mix, &Value == &Mix.Speaker.bLoop ? LOCTEXT("LoopSpeaker", "Loop speaker").ToString() : LOCTEXT("MuteSpeaker", "Mute speaker").ToString()};
				Value = Check == ECheckBoxState::Checked;
				Mix.UpdateSpeaker();
			})
			[SNew(STextBlock).Text(Label)];
	};

	return SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel")))
	.Padding_Lambda([this]() { return FMargin{12, bTimeline ? 4.f : 8.f}; })
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(.34f).VAlign(VAlign_Center).Padding(0, 0, 18, 0)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Text(LOCTEXT("ControllerSpeaker", "Controller Speaker"))
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.ToolTipText_Lambda([this]() { return FText::FromString(Mix.Speaker.FileName +
					WaveImport::LoopDescription(Mix.Speaker.WaveLoop)); })
				.Text_Lambda([this, HasCue]()
				{
					if (!HasCue()) { return LOCTEXT("OptionalWAVUpTo60S", "Optional  ·  WAV up to 60 s"); }
					const auto& Track = Mix.Speaker;
					return FText::FromString(FString::Printf(TEXT("%.0f ms  ·  %s"), Track.Samples.Num() / 48.f,
						Track.FileName.IsEmpty() ? *LOCTEXT("SpeakerWAV", "Speaker WAV").ToString() : *Track.FileName));
				})
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).HeightOverride(4.f)
				[
					SNew(SProgressBar).Percent_Lambda([this]() { return TOptional<float>{Mix.SpeakerProgress}; })
					.FillColorAndOpacity(FStyleColors::AccentGreen)
				]
			]
		]
		+ SHorizontalBox::Slot().FillWidth(.66f).VAlign(VAlign_Center).Padding(0, 0, 18, 0)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).IsEnabled_Lambda(HasCue)
				[FloatControl(LOCTEXT("Volume", "Volume"), LOCTEXT("Value0IsSilent1IsFull", "0 is silent. 1 is full level."), Mix.Speaker.Volume,
					0.f, 1.f, .01f, [this]() { Mix.UpdateSpeaker(); }, EWorkspace::Mixer)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[
				SNew(STextBlock).ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this]()
				{
					if (Mix.Speaker.Samples.IsEmpty()) { return LOCTEXT("OneSharedCueForTheWhole", "One shared cue for the whole mix"); }
					if (!Mix.Speaker.Enabled()) { return LOCTEXT("Muted", "Muted"); }
					if (!Mix.SpeakerPlaying()) { return LOCTEXT("StartsWithPlayAll", "Starts with Play All"); }
					if (Mix.SpeakerPosition.Waiting())
					{
						return FText::Format(LOCTEXT("StartsIn0S", "Starts in {0} s"),
							FText::FromString(FString::Printf(TEXT("%.2f"), static_cast<float>(Mix.SpeakerPosition.FramesUntilStart()) / Grips::SampleRate)));
					}
					return Mix.Paused() ? LOCTEXT("Paused", "Paused") : Mix.Speaker.bLoop ? LOCTEXT("Looping", "Looping") : LOCTEXT("Playing", "Playing");
				})
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(292.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.35f)
					[
						SNew(SComboButton).OnGetMenuContent(this, &SSonyGamepadTester::WaveImportOptions, true)
						.ButtonContent()[SNew(STextBlock).Text(LOCTEXT("ImportWAV", "Import WAV"))]
					]
					+ SHorizontalBox::Slot().FillWidth(1.2f).Padding(5, 0)
					[
						SNew(SButton).ContentPadding(FMargin{2, 4}).HAlign(HAlign_Center)
						.Text(LOCTEXT("UseDraft", "Use Draft"))
						.ToolTipText(LOCTEXT("CopyTheSpeakerWAVAndVolume", "Copy the speaker WAV and volume from Grip Haptics."))
						.IsEnabled_Lambda([this]() { return !Grip.Mono.IsEmpty(); })
						.OnClicked_Lambda([this]()
						{
							Mix.Stop();
							Error.Reset();
							(void)Mix.UseSpeaker(Grip.Settings);
							return FReply::Handled();
						})
					]
					+ SHorizontalBox::Slot().FillWidth(1)
					[
						SNew(SButton).ContentPadding(FMargin{2, 4}).HAlign(HAlign_Center)
						.Text(LOCTEXT("Remove", "Remove"))
						.IsEnabled_Lambda(HasCue)
						.OnClicked_Lambda([this]() { Mix.RemoveSpeaker(); return FReply::Handled(); })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[Toggle(LOCTEXT("Loop", "Loop"), LOCTEXT("RepeatTheSpeakerSEmbeddedWAV", "Repeat the speaker's embedded WAV loop or the full cue independently."), Mix.Speaker.bLoop)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)
					[Toggle(LOCTEXT("Mute", "Mute"), LOCTEXT("SilenceTheCueAMutedCue", "Silence the cue. A muted cue is skipped on Play All."), Mix.Speaker.bMute)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[Toggle(LOCTEXT("Solo", "Solo"), LOCTEXT("SilenceTheGripsForThisPreview", "Silence the grips for this preview only."), Mix.bSpeakerSolo, true)]
					+ SHorizontalBox::Slot().FillWidth(1).Padding(10, 0, 0, 0)
					[
						SNew(SButton).Text(LOCTEXT("StopSpeaker", "Stop Speaker")).HAlign(HAlign_Center)
						.IsEnabled_Lambda([this]() { return Mix.SpeakerPlaying(); })
						.OnClicked_Lambda([this]() { Mix.StopSpeaker(); return FReply::Handled(); })
					]
				]
			]
		]
	];
}

TSharedRef<SWidget> SSonyGamepadTester::TimelineRow(TSharedPtr<FPreviewLayer> Row, int32 Number, bool bHeader)
{
	const auto Line = SNew(SHorizontalBox);
	const auto Status = SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
		.Text_Lambda([this, Row]()
		{
			const auto& Head = Row ? Row->Live.Timeline : Mix.SpeakerPosition;
			const auto& Timing = Row ? Row->Timing : Mix.Speaker.Timing;
			const bool bPlaying = Row ? Row->Playing() : Mix.SpeakerPlaying();
			if (bPlaying && Head.Waiting())
			{
				return FText::Format(LOCTEXT("StartsIn0S", "Starts in {0} s"),
					FText::FromString(FString::Printf(TEXT("%.2f"), static_cast<float>(Head.FramesUntilStart()) / Grips::SampleRate)));
			}
			const bool bOpen = (Row ? Row->bLoop : Mix.Speaker.bLoop) && Timing.DurationSeconds == 0.f;
			const bool bMuted = Row ? Mix.Muted(*Row) || !Row->Grip.Strength : !Mix.Speaker.Enabled();
			const FString State = bMuted ? LOCTEXT("Muted", "Muted").ToString() : !bPlaying ? LOCTEXT("Ready", "Ready").ToString() :
				Mix.Paused() ? LOCTEXT("Paused", "Paused").ToString() : LOCTEXT("Playing", "Playing").ToString();
			const FString Length = bOpen ? LOCTEXT("Continuous", "Continuous").ToString() : FString::Printf(TEXT("%.0f ms"),
				Mix.SpanFrames(Row.Get()) / 48.f);
			return FText::FromString(FString::Printf(TEXT("%s  ·  %s"), *State, *Length));
		}).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
	if (bHeader)
	{
		const auto Arrange = [this](bool bSequence)
		{
			return SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin{1, 3})
				.Text(bSequence ? LOCTEXT("Sequence", "Sequence") : LOCTEXT("Align", "Align"))
				.ToolTipText_Lambda([this, bSequence]()
				{
					if (Mix.HasLockedLayers(Mix.SelectionCount() > 1))
					{
						return LOCTEXT("UnlockTheAffectedGripsBeforeArranging", "Unlock the affected grips before arranging them.");
					}
					if (Mix.SelectionCount() > 1)
					{
						return bSequence
							? LOCTEXT("SequenceTheSelectedGripsInRow", "Sequence the selected grips in row order from their earliest start.")
							: LOCTEXT("AlignTheSelectedGripsToTheir", "Align the selected grips to their earliest start.");
					}
					return bSequence
						? LOCTEXT("SequenceAllGripsFromZeroAn", "Sequence all grips from zero. An endless loop counts as one pass.")
						: LOCTEXT("SetAllGripStartsToZero", "Set all grip starts to zero. Select two or more to align only those grips.");
				})
				.IsEnabled_Lambda([this]() { return !Mix.Layers.IsEmpty() && !Mix.HasLockedLayers(Mix.SelectionCount() > 1); })
				.OnClicked_Lambda([this, bSequence]()
				{
					Error.Reset();
					if (!Mix.Arrange(bSequence)) { Error = Mix.Message; }
					return FReply::Handled();
				});
		};
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(SSonyPadLayerRow::LabelWidth)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.35f).Padding(0, 0, 5, 0)[Arrange(true)]
			+ SHorizontalBox::Slot().FillWidth(1)[Arrange(false)]
		]];
	}
	else if (!Row)
	{
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(SSonyPadLayerRow::LabelWidth)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
					.Text(LOCTEXT("Speaker", "Speaker"))
					.ToolTipText_Lambda([this]() { return FText::FromString(Mix.Speaker.FileName); })
				]
				+ SVerticalBox::Slot().AutoHeight()[Status]
			]
		];
	}
	Line->AddSlot().FillWidth(1).Padding(12, 0, 8, 0).VAlign(VAlign_Center)
	[
		SNew(SSonyPadTimeline).Mixer(&Mix).Row(Row).Number(Number).Ruler(bHeader).FocusTarget(SharedThis(this))
		.Cursor_Lambda([this, bHeader, Row]()
		{
			return bHeader ? EMouseCursor::ResizeLeftRight : Mix.EditLocked(Row.Get()) ? EMouseCursor::Default : EMouseCursor::GrabHand;
		})
		.ToolTipText_Lambda([this, bHeader, Row]()
		{
			if (bHeader) { return LOCTEXT("DragToScrubShiftDragTo", "Drag to scrub. Shift+drag to select a loop or drag a blue boundary to resize it. Ctrl+wheel zooms."); }
			const auto Loop = Row ? Row->Grip.ActiveGripLoop() : Mix.Speaker.WaveLoop;
			const FString HintText = Row ? LOCTEXT("CtrlClickToToggleShiftClick", "Ctrl-click to toggle, Shift-click for a range. Drag a selected clip to move the group.").ToString()
				: LOCTEXT("DragOrClickToMoveThe", "Drag or click to move the shared speaker cue independently.").ToString();
			return FText::FromString(HintText + WaveImport::LoopDescription(Loop));
		})
	];

	const auto AddTime = [this, &Line, Row, bHeader](const FText& Label, const FText& HintText,
		float FSonyPadMixTiming::* Field, float Max)
	{
		const auto Box = SNew(SBox).WidthOverride(74.f);
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3, 0)[Box];
		if (bHeader)
		{
			Box->SetContent(SNew(STextBlock).Justification(ETextJustify::Center).Text(Label)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9)).ToolTipText(HintText));
			return;
		}
		Box->SetContent(SNew(SSpinBox<float>).MinValue(0.f).MaxValue(Max).Delta(.001f)
			.MinFractionalDigits(2).MaxFractionalDigits(3)
			.IsEnabled_Lambda([this, Row]() { return !Mix.EditLocked(Row.Get()); })
			.ToolTipText(HintText)
			.Value_Lambda([this, Row, Field]() { return (Row ? Row->Timing : Mix.Speaker.Timing).*Field; })
			.OnBeginSliderMovement_Lambda([this]() { Mix.BeginGesture(); })
			.OnEndSliderMovement_Lambda([this](float) { Mix.EndGesture(); })
			.OnValueChanged_Lambda([this, Row, Field](float Value)
			{
				Mix.SetTiming(Row.Get(), Field, Value);
			}));
	};
	AddTime(LOCTEXT("StartS", "Start (s)"), LOCTEXT("MoveThisClipAndAnyOther", "Move this clip and any other selected grips together, keeping their spacing."),
		&FSonyPadMixTiming::StartDelaySeconds, 60.f);
	AddTime(LOCTEXT("LengthS", "Length (s)"), LOCTEXT("MaximumPlayingTimeAfterTheDelay", "Maximum playing time after the delay. Zero uses the full clip or loops indefinitely."),
		&FSonyPadMixTiming::DurationSeconds, 60.f);
	AddTime(LOCTEXT("FadeInS", "Fade in (s)"), LOCTEXT("FadeInOnceAfterTheDelay", "Fade in once after the delay, in seconds."), &FSonyPadMixTiming::FadeInSeconds, 5.f);
	AddTime(LOCTEXT("FadeOutS", "Fade out (s)"), LOCTEXT("FadeIntoSilenceAtTheEnd", "Fade into silence at the end. Set a length for a timed loop."),
		&FSonyPadMixTiming::FadeOutSeconds, 5.f);

	const auto Loop = SNew(SBox).WidthOverride(44.f).HAlign(HAlign_Center);
	Line->AddSlot().AutoWidth().VAlign(VAlign_Center)[Loop];
	if (bHeader)
	{
		Loop->SetContent(SNew(STextBlock).Text(LOCTEXT("Loop", "Loop"))
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9)));
	}
	else
	{
		Loop->SetContent(SNew(SCheckBox).IsEnabled_Lambda([this, Row]() { return !Mix.EditLocked(Row.Get()); })
		.IsChecked_Lambda([this, Row]()
		{
			return (Row ? Row->bLoop : Mix.Speaker.bLoop) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		}).OnCheckStateChanged_Lambda([this, Row](ECheckBoxState Check)
		{
			Mix.SetLoop(Row.Get(), Check == ECheckBoxState::Checked);
		}));
	}
	if (Row)
	{
		const auto Widget = SNew(SSonyPadLayerRow).Mixer(&Mix).Row(Row).Number(Number)
			.FocusTarget(SharedThis(this)).ScrollBox(MixerRows)
			.OnReordered_Lambda([this]() { RebuildMixerRows(); })
			.Status()[Status]
			[Line];
		TimelineRows.Add(Widget);
		return Widget;
	}
	return SNew(SBorder).Padding(FMargin{10, bHeader ? 1.f : 2.f})
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(bHeader ? FStyleColors::Header : FStyleColors::Panel)[Line];
}

TSharedRef<SWidget> SSonyGamepadTester::MixerTransportBar()
{
	const auto SelectTime = [this](float Seconds)
	{
		Error.Reset();
		Notice.Reset();
		Mix.Scrub(Seconds);
	};
	return SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(FMargin{10, 4})
		.Visibility_Lambda([this]() { return Mix.Layers.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(84.f)
				[
					SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin{4, 3})
					.Text_Lambda([this]() { return Mix.Paused() ? LOCTEXT("Resume", "Resume") : LOCTEXT("Pause", "Pause"); })
					.ToolTipText(LOCTEXT("FreezeOrContinueAllActiveTracks", "Freeze or continue all active tracks at their current positions."))
					.IsEnabled_Lambda([this]() { return Mix.Running() || (Mix.Paused() && CanPlayMix(Mix.SpeakerPlaying())); })
					.OnClicked_Lambda([this]()
					{
						if (Mix.Paused())
						{
							LastMixTime = FPlatformTime::Seconds();
							return HandleResult(Mix.Resume());
						}
						Mix.Pause();
						return FReply::Handled();
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)
			[
				SNew(SBox).MinDesiredWidth(121.f)
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 9))
					.Text_Lambda([this]()
					{
						return FText::FromString(FString::Printf(TEXT("%.3f / %.3f s"), Mix.PositionSeconds(), Mix.TimelineSeconds()));
					})
					.ToolTipText(LOCTEXT("PlayheadAndFullTimelineSpanContinuous", "Playhead and full timeline span. Continuous loops can run past the ruler."))
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(SSlider).StepSize(.001f)
				.Value_Lambda([this]() { return FMath::Min(1.f, Mix.PositionSeconds() / Mix.TimelineSeconds()); })
				.SliderHandleColor_Lambda([this]() { return Mix.HasSession() ? FStyleColors::White : FStyleColors::AccentOrange; })
				.ToolTipText(LOCTEXT("ScrubSilentlyMovingThePlayheadStops", "Scrub silently. Moving the playhead stops playback and sets the start marker."))
				.OnValueChanged_Lambda([this, SelectTime](float Value)
				{
					const float At = Value * Mix.TimelineSeconds();
					SelectTime(FSlateApplication::Get().GetModifierKeys().IsAltDown() ? At : Mix.Snap(At));
				})
				.OnMouseCaptureEnd_Lambda([this]() { Mix.EndScrub(); })
				.OnControllerCaptureEnd_Lambda([this]() { Mix.EndScrub(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(14, 0, 6, 0)
			[
				SNew(STextBlock).ColorAndOpacity(FStyleColors::AccentOrange).Text(LOCTEXT("MarkerS", "Marker (s)"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(87.f)
				[
					SNew(SSpinBox<float>).MinValue(0.f).Delta(.001f).MinFractionalDigits(3).MaxFractionalDigits(3)
					.MaxValue_Lambda([this]() { return TOptional<float>{Mix.TimelineSeconds()}; })
					.Value_Lambda([this]() { return Mix.SelectedSeconds(); })
					.ToolTipText(LOCTEXT("PreviewStartInSecondsThisMarker", "Preview start in seconds. This marker is never saved to the mix."))
					.OnValueChanged_Lambda(SelectTime)
					.OnEndSliderMovement_Lambda([this](float) { Mix.EndScrub(); })
					.OnValueCommitted_Lambda([this](float, ETextCommit::Type) { Mix.EndScrub(); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
			[
				SNew(SButton).ContentPadding(FMargin{12, 3}).Text(LOCTEXT("PlayFromHere", "Play From Here"))
				.IsEnabled_Lambda([this]() { return Mix.CanPlaySelection() && CanPlayMix(Mix.SpeakerAtSelection()); })
				.ToolTipText(LOCTEXT("PlayFromTheOrangeMarkerSkip", "Play from the orange marker. Skip completed tracks and preserve the remaining delays and fades."))
				.OnClicked_Lambda([this]()
				{
					Notice.Reset();
					LastMixTime = FPlatformTime::Seconds();
					return HandleResult(Mix.PlayFromSelection());
				})
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::MixerWorkspace()
{
	const auto Transport = SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel"))).Padding(FMargin{14, 10})
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
				.Text_Lambda([this]()
				{
					const FString Title = Mix.Running() ? LOCTEXT("LiveOutput", "Live output").ToString() :
						Mix.Paused() ? LOCTEXT("Paused", "Paused").ToString() : Mix.ShowingSelection() ? LOCTEXT("FromMarker", "From marker").ToString() :
						Mix.Plot.DurationMs > 0.f ? LOCTEXT("LastOutput", "Last output").ToString() : LOCTEXT("MixOutput", "Mix output").ToString();
					return FText::Format(LOCTEXT("MixerPlotHeader", "{0}   ·   250 ms   ·   48 kHz"), FText::FromString(Title));
				})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 9, 0, 6)
			[
				SNew(SSegmentedControl<bool>)
				.Value_Lambda([this]() { return Mix.Hardware(); })
				.OnValueChanged_Lambda([this](bool bPad) { Mix.SetHardware(bPad); Error.Reset(); })
				+ SSegmentedControl<bool>::Slot(false).Text(LOCTEXT("VisualOnlyLabel", "Visual Only"))
				+ SSegmentedControl<bool>::Slot(true).Text(LOCTEXT("Controller", "Controller"))
			]
			+ SVerticalBox::Slot().FillHeight(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).AutoWrapText(true).Text(this, &SSonyGamepadTester::MixerStatus)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 6, 0)
				[
					SNew(SButton).ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton")))
					.ContentPadding(FMargin{8, 6}).HAlign(HAlign_Center)
					.IsEnabled_Lambda([this]() { return CanPlayMix(Mix.Speaker.Enabled()); })
					.Text_Lambda([this]() { return Mix.HasSession() ? LOCTEXT("RestartAll", "Restart All") : LOCTEXT("PlayAll", "Play All"); })
					.ToolTipText(LOCTEXT("PlayTheTimelineFromZeroIncluding", "Play the timeline from zero, including all grip layers and the enabled speaker."))
					.OnClicked_Lambda([this]() { return PlayMix(); })
				]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SButton).HAlign(HAlign_Center).Text(LOCTEXT("StopMix", "Stop Mix"))
					.IsEnabled_Lambda([this]() { return Mix.HasSession(); })
					.OnClicked_Lambda([this]() { Mix.Stop(); Error.Reset(); return FReply::Handled(); })
				]
			]
		];

	const auto Sources = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding({5, 5})
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))
			.Text_Lambda([this]()
			{
				return FText::Format(LOCTEXT("Layers01", "Layers   {0} / {1}"), Mix.Layers.Num(), FGripMixer::MaxLayers);
			})
		]
		+ SWrapBox::Slot()
		[
			SNew(SComboButton).IsEnabled_Lambda([this]() { return !Mix.Full(); })
			.OnGetMenuContent(this, &SSonyGamepadTester::MixerPresets)
			.ButtonContent()[SNew(STextBlock).Text(LOCTEXT("AddPreset", "Add Preset"))]
		]
		+ SWrapBox::Slot()
		[
			SNew(SButton).ContentPadding(FMargin{4, 4}).Text(LOCTEXT("AddDraft", "Add Draft"))
			.ToolTipText(LOCTEXT("CopyTheCurrentGripHapticsWaveform", "Copy the current Grip Haptics waveform, including unsaved edits."))
			.IsEnabled_Lambda([this]() { return !Mix.Full() && !Grip.Samples.IsEmpty(); })
			.OnClicked_Lambda([this]()
			{
				AddToMixer(Grip.Settings, Grip.GetAsset() ? Grip.GetAsset()->GetName() : FString{});
				return FReply::Handled();
			})
		]
		+ SWrapBox::Slot()[ImportPairButton(true)]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[SNew(STextBlock).Text(LOCTEXT("AddEffect", "Add Effect"))]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(178.f)
			[
				SNew(SObjectPropertyEntryBox).AllowedClass(USonyPadHapticEffect::StaticClass())
				.DisplayThumbnail(false).DisplayBrowse(false).DisplayUseSelected(true).AllowClear(false)
				.IsEnabled_Lambda([this]() { return !Mix.Full(); })
				.ToolTipText(LOCTEXT("PickOrDropASonyHaptic", "Pick or drop a Sony Haptic Effect to add a copy of its grips."))
				.ObjectPath_Lambda([]() { return FString{}; })
				.OnObjectChanged_Lambda([this](const FAssetData& Data)
				{
					if (const auto* Asset = Cast<USonyPadHapticEffect>(Data.GetAsset()))
					{
						AddToMixer(Asset->Settings, Asset->GetName());
					}
				})
			]
		]
		+ SWrapBox::Slot()
		[
			SNew(SButton).Text(LOCTEXT("ClearLayers", "Clear Layers")).ContentPadding(FMargin{3, 4})
			.IsEnabled_Lambda([this]() { return !Mix.Layers.IsEmpty() && !Mix.HasLockedLayers(); })
			.ToolTipText_Lambda([this]()
			{
				return Mix.HasLockedLayers() ? LOCTEXT("UnlockAllGripsBeforeClearingThe", "Unlock all grips before clearing the mix.")
					: LOCTEXT("StopTheMixAndRemoveAll", "Stop the mix and remove all temporary layers.");
			})
			.OnClicked_Lambda([this]()
			{
				Mix.Stop();
				if (CanDiscardMix())
				{
					Mix.Clear();
					RebuildMixerRows();
					Error.Reset();
				}
				return FReply::Handled();
			})
		]
		+ SWrapBox::Slot().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(154.f)
			[
				SNew(SSegmentedControl<bool>)
				.Value_Lambda([this]() { return bTimeline; })
				.OnValueChanged_Lambda([this](bool bShowTimeline)
				{
					bTimeline = bShowTimeline;
					RebuildMixerRows();
					MixerRows->ScrollToStart();
				})
				+ SSegmentedControl<bool>::Slot(false).Text(LOCTEXT("Levels", "Levels"))
				+ SSegmentedControl<bool>::Slot(true).Text(LOCTEXT("Timeline", "Timeline"))
			]
		];

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)[MixerAssetBar()]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 8, 0)
			[
				SNew(SBox).HeightOverride_Lambda([this]() { return FOptionalSize{bTimeline ? 146.f : 168.f}; })
				[SNew(SSonyPadPlot).Plot(EPlot::Grips).Grips(&Mix.Plot)]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(300.f)[Transport]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[MixerTransportBar()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[MixerSpeakerBar()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 3)
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Header")))
			.Padding_Lambda([this]() { return FMargin{10, bTimeline ? 4.f : 6.f}; })[Sources]
		]
		+ SVerticalBox::Slot().AutoHeight()[TimelineSelectionTools(EWorkspace::Mixer)]
		+ SVerticalBox::Slot().AutoHeight()[MixerTimelineTools()]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 25, 0, 0)
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([this]() { return Mix.Layers.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 11))
				.Text(LOCTEXT("AddAPresetADraftOr", "Add a preset, a draft or a saved grip effect"))
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 8, 0, 12)
			[
				SNew(STextBlock).Text(LOCTEXT("TryALoopingBackgroundWithA", "Try a looping background with a higher-priority impact."))
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SNew(SButton).Text(LOCTEXT("LoadWindHeavyHit", "Load Wind + Heavy Hit")).ContentPadding(FMargin{12, 6})
				.OnClicked_Lambda([this]() { AddExample(Mix); RebuildMixerRows(); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).Padding_Lambda([this]()
			{
				// Match the scroll box's reserved gutter when extra tracks need a scrollbar.
				return FMargin{0, 0, bMixerScrollbarVisible ? 12.f : 0.f, 0};
			})
			.Visibility_Lambda([this]()
			{
				return bTimeline && !Mix.Layers.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
			})[TimelineRow(nullptr, 0, true)]
		]
		+ SVerticalBox::Slot().FillHeight(1)
		[
			SAssignNew(MixerRows, SScrollBox).ScrollBarThickness({8.f, 8.f}).ScrollBarPadding(FMargin{2})
			.OnScrollBarVisibilityChanged_Lambda([this](EVisibility Value) { bMixerScrollbarVisible = Value.IsVisible(); })
		];
}

#if WITH_DEV_AUTOMATION_TESTS
bool SSonyGamepadTester::ShowMixerForCapture(bool bShowTimeline, bool bShowLoop, bool bShowLayers)
{
	ChangeWorkspace(EWorkspace::Mixer);
	Mix.SetHardware(false);
	AddExample(Mix);
	FSonyPadHapticSettings Settings;
	Settings.Preset = ESonyPadGripPreset::Rain;
	Settings.Pan = -.45f;
	{
		const FMixerPreview::FEdit Edit{Mix, LOCTEXT("AddLoopingRain", "Add looping Rain").ToString()};
		AddToMixer(Settings);
		if (Mix.Layers.Num() != 3) { return false; }
		Mix.Layers.Last()->bLoop = true;
	}
	Settings.SpeakerFileName = TEXT("Impact_Speaker.wav");
	for (int32 I = 0; I < 48000; ++I)
	{
		Settings.SpeakerSamples.Add(.9f * FMath::Sin(.047f * I) * FMath::Exp(-.00025f * (I % 12000)));
	}
	Settings.SpeakerVolume = .35f;
	{
		const FMixerPreview::FEdit Edit{Mix, LOCTEXT("AddLoopingSpeaker", "Add looping speaker").ToString()};
		if (!Mix.UseSpeaker(Settings)) { return false; }
		Mix.Speaker.bLoop = true;
	}
	if (bShowTimeline)
	{
		bTimeline = true;
		{
			const FMixerPreview::FEdit Edit{Mix, LOCTEXT("SetDelaysAndFades", "Set delays and fades").ToString()};
			Mix.Speaker.Timing.DurationSeconds = 2.f;
			Mix.Speaker.Timing.FadeInSeconds = .1f;
			Mix.Speaker.Timing.FadeOutSeconds = .25f;
			Mix.Layers[0]->Timing.DurationSeconds = 1.6f;
			Mix.Layers[0]->Timing.FadeInSeconds = .2f;
			Mix.Layers[0]->Timing.FadeOutSeconds = .45f;
			Mix.Layers[1]->Timing.StartDelaySeconds = .95f;
			Mix.Layers[1]->Timing.FadeOutSeconds = .06f;
			Mix.Layers[2]->Timing.StartDelaySeconds = .4f;
			Mix.Layers[2]->Timing.DurationSeconds = 1.6f;
			Mix.Layers[2]->Timing.FadeInSeconds = .3f;
			Mix.Layers[2]->Timing.FadeOutSeconds = .2f;
		}
		if (bShowLayers)
		{
			const auto Wind = Mix.Layers[0], Hit = Mix.Layers[1], Rain = Mix.Layers[2];
			if (!Mix.Rename(*Wind, TEXT("Wind bed")) || !Mix.Rename(*Hit, TEXT("Door impact")) ||
				!Mix.Rename(*Rain, TEXT("Rain on glass"))) { return false; }
			Mix.SetLayerColor(*Wind, ESonyPadLayerColor::Blue);
			Mix.SetLayerColor(*Hit, ESonyPadLayerColor::Orange);
			Mix.SetLayerColor(*Rain, ESonyPadLayerColor::Purple);
			Mix.SetLocked(*Wind, true);
			if (!Mix.Reorder(*Rain, *Hit, false)) { return false; }
		}
		RebuildMixerRows();
		Mix.Scrub(.45f);
		Mix.EndScrub();
		if (bShowLoop)
		{
			Mix.SnapMilliseconds = 50;
			Mix.SetZoom(2.f, .6f);
			Mix.SetLoopRegion(.60f, 1.20f);
			if (Mix.PlayLoop() != ESonyPadResult::Pending) { return false; }
			Mix.Tick(.25);
			Mix.Tick(.25);
			Mix.Tick(.25);
			Mix.Pause();
			return Mix.Paused() && Mix.LoopingRegion() && Mix.PositionSeconds() == .75f &&
				Mix.Plot.Peak[0] > 0.f && Mix.Plot.Peak[1] > 0.f && Mix.Plot.Peak[2] > 0.f;
		}
		Mix.SelectLayer(Mix.Layers[1], false, false);
		Mix.SelectLayer(Mix.Layers[2], true, false);
		if (!Mix.CopySelection() || Mix.ClipboardCount() != 2) { return false; }
		Mix.NudgeSelection(1);
		if (!Mix.Undo() || !Mix.CanRedo() || Mix.PlayFromSelection() != ESonyPadResult::Pending) { return false; }
		Mix.Tick(.25);
		Mix.Pause();
		return Mix.Paused() && Mix.Plot.Peak[0] > 0.f && Mix.Plot.Peak[1] > 0.f && Mix.Plot.Peak[2] > 0.f;
	}
	if (Mix.Play() != ESonyPadResult::Pending) { return false; }
	Mix.Tick(.15);
	LastMixTime = FPlatformTime::Seconds();
	return Mix.Running() && Mix.Plot.Peak[0] > 0.f && Mix.Plot.Peak[1] > 0.f && Mix.Plot.Peak[2] > 0.f;
}
#endif
}

#undef LOCTEXT_NAMESPACE
