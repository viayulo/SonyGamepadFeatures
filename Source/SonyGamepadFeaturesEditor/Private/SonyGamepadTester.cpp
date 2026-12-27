#include "SonyGamepadTester.h"

#include "AssetRegistry/AssetData.h"
#include "DesktopPlatformModule.h"
#include "Engine/DataAsset.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "IDesktopPlatform.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/MessageDialog.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "PropertyCustomizationHelpers.h"
#include "SonyPadQuickPreview.h"
#include "SonyPadTriggerEffect.h"
#include "SonyPadWaveImport.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/Class.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
[[nodiscard]] FString ModelName(ESonyPadModel Model)
{
	switch (Model)
	{
	case ESonyPadModel::DualShock4: return LOCTEXT("DUALSHOCK4WirelessController", "DUALSHOCK®4 wireless controller").ToString();
	case ESonyPadModel::DualSenseEdge: return LOCTEXT("DualSenseEdgeWirelessController", "DualSense Edge® wireless controller").ToString();
	default: return LOCTEXT("DualSenseWirelessController", "DualSense™ wireless controller").ToString();
	}
}

[[nodiscard]] const TCHAR* ShortModelName(ESonyPadModel Model)
{
	switch (Model)
	{
	case ESonyPadModel::DualShock4: return TEXT("DUALSHOCK®4");
	case ESonyPadModel::DualSenseEdge: return TEXT("DualSense Edge®");
	default: return TEXT("DualSense™");
	}
}

[[nodiscard]] FString TriggerModeName(ESonyPadTriggerMode Mode)
{
	switch (Mode)
	{
	case ESonyPadTriggerMode::Feedback: return LOCTEXT("FeedbackResistance", "Feedback").ToString();
	case ESonyPadTriggerMode::Weapon: return LOCTEXT("Weapon", "Weapon").ToString();
	case ESonyPadTriggerMode::Vibration: return LOCTEXT("Vibration", "Vibration").ToString();
	default: return LOCTEXT("Off", "Off").ToString();
	}
}

[[nodiscard]] FString TriggerStateName(ESonyPadTriggerEffectState State)
{
	switch (State)
	{
	case ESonyPadTriggerEffectState::Off: return LOCTEXT("Off", "Off").ToString();
	case ESonyPadTriggerEffectState::FeedbackStandby: return LOCTEXT("FeedbackStandby", "Feedback Standby").ToString();
	case ESonyPadTriggerEffectState::FeedbackActive: return LOCTEXT("FeedbackActive", "Feedback Active").ToString();
	case ESonyPadTriggerEffectState::WeaponStandby: return LOCTEXT("WeaponStandby", "Weapon Standby").ToString();
	case ESonyPadTriggerEffectState::WeaponPulling: return LOCTEXT("WeaponPulling", "Weapon Pulling").ToString();
	case ESonyPadTriggerEffectState::WeaponFired: return LOCTEXT("WeaponFired", "Weapon Fired").ToString();
	case ESonyPadTriggerEffectState::VibrationStandby: return LOCTEXT("VibStandby", "Vib Standby").ToString();
	case ESonyPadTriggerEffectState::VibrationActive: return LOCTEXT("VibActive", "Vib Active").ToString();
	default: return LOCTEXT("NotApplicable", "N/A").ToString();
	}
}

[[nodiscard]] FString HeadsetName(ESonyPadHeadsetType Type)
{
	switch (Type)
	{
	case ESonyPadHeadsetType::None: return LOCTEXT("NotConnected", "Not connected").ToString();
	case ESonyPadHeadsetType::Headphone: return LOCTEXT("HeadphoneNoMic", "Headphone (no mic)").ToString();
	case ESonyPadHeadsetType::Headset: return LOCTEXT("HeadsetWithMic", "Headset (with mic)").ToString();
	default: return LOCTEXT("Unavailable", "Unavailable").ToString();
	}
}

[[nodiscard]] FString BatterySummary(const FSonyPadDeviceStatus& Status)
{
	if (!Status.bValid)
	{
		return LOCTEXT("Unavailable", "Unavailable").ToString();
	}
	FString State = LOCTEXT("Unknown", "Unknown").ToString();
	switch (Status.BatteryState)
	{
	case ESonyPadBatteryState::Discharging: State = LOCTEXT("Discharging", "Discharging").ToString(); break;
	case ESonyPadBatteryState::Charging: State = LOCTEXT("Charging", "Charging").ToString(); break;
	case ESonyPadBatteryState::Full: State = LOCTEXT("Full", "Full").ToString(); break;
	case ESonyPadBatteryState::Error: State = LOCTEXT("Error", "Error").ToString(); break;
	default: break;
	}
	return Status.BatteryPercent >= 0
		? FString::Printf(TEXT("%d%%  ·  %s"), Status.BatteryPercent, *State)
		: FString{State};
}

[[nodiscard]] FText Text(const FString& S) { return FText::FromString(S); }

[[nodiscard]] TSharedRef<STextBlock> SectionTitle(const FText& Name)
{
	return SNew(STextBlock)
		.Text(Name)
		.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
		.ColorAndOpacity(FStyleColors::ForegroundHeader);
}

[[nodiscard]] TSharedRef<SWidget> PanelCard(TSharedRef<SWidget> HeaderContent, TSharedRef<SWidget> BodyContent, bool bCompact = false)
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.InputOutline")))
		.Padding(1)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Panel")))
			.Padding(0)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Header")))
					.Padding(FMargin{10, bCompact ? 4.f : 6.f})
					[
						HeaderContent
					]
				]
				+ SVerticalBox::Slot().FillHeight(1).Padding(10, bCompact ? 5.f : 8.f)
				[
					BodyContent
				]
			]
		];
}

[[nodiscard]] TSharedRef<SButton> ActionButton(const FText& Label, FOnClicked OnClicked, bool bPrimary = false)
{
	return SNew(SButton)
		.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(bPrimary ? TEXT("PrimaryButton") : TEXT("Button")))
		.IsFocusable(false)
		.ContentPadding(FMargin{10, 4})
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.OnClicked(MoveTemp(OnClicked))
		.Text(Label);
}
}

bool SSonyGamepadTester::HasPreviewSession() const
{
	return Quick.Playing() || Mix.HasSession() || Feedback.bVisual || View.bFeedbackActive || HasActiveTests();
}

void SSonyGamepadTester::OpenAsset(UDataAsset* Asset)
{
	// Reopening a working copy must preserve undo, selection and edits. Refresh a clean copy after a Details edit.
	const auto Open = [this, Asset](auto& Draft, auto* Source, auto Load, EWorkspace Next)
	{
		const bool bReuse = Draft.GetAsset() == Asset && (Draft.HasEdits() || !Draft.HasConflict());
		if (bReuse || (this->*Load)(Source)) { ChangeWorkspace(Next); }
	};
	if (auto* Effect = Cast<USonyPadHapticEffect>(Asset))
	{
		Open(Grip, Effect, &SSonyGamepadTester::LoadGrip, EWorkspace::Grips);
	}
	else if (auto* Layers = Cast<USonyPadHapticMix>(Asset))
	{
		Open(Mix, Layers, &SSonyGamepadTester::LoadMix, EWorkspace::Mixer);
	}
	else if (auto* Response = Cast<USonyPadTriggerEffectAsset>(Asset))
	{
		Open(Trigger, Response, &SSonyGamepadTester::LoadTrigger, EWorkspace::Outputs);
	}
	else if (auto* Cue = Cast<USonyPadFeedback>(Asset))
	{
		Open(Feedback, Cue, &SSonyGamepadTester::LoadFeedback, EWorkspace::Feedback);
	}
}

void SSonyGamepadTester::ChangeWorkspace(EWorkspace Next)
{
	if (Next == Workspace) { return; }
	if (Workspace == EWorkspace::Simple) { StopQuickPreview(); }
	if (Next == EWorkspace::Simple)
	{
		LastAdvanced = Workspace;
		// Do not leave an independent rumble, trigger or speaker test hidden behind Simple mode.
		Diagnostics().Stop();
	}
	if (Workspace == EWorkspace::Grips) { StopGripPreview(); }
	if (Workspace == EWorkspace::Mixer) { Mix.Stop(); }
	if (Workspace == EWorkspace::Feedback)
	{
		// Entering Simple already released the hardware above. Keep the Advanced edit cursor in place.
		if (Next == EWorkspace::Simple) { Feedback.StopVisual(); }
		else { StopFeedbackPreview(); }
	}
	Error.Reset();
	Notice.Reset();
	Workspace = Next;
}

void SSonyGamepadTester::Construct(const FArguments&)
{
	Grip.Rebuild();
	Feedback.OnUpdateTriggers = [this](const FFeedbackTimeline& Timeline) { return UpdatePreviewTriggers(Timeline); };
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Background")))
		.Padding(0)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				TopBar()
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Banner()
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(10, 8, 10, 4)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this]() { return Workspace == EWorkspace::Simple ? EVisibility::Collapsed : EVisibility::Visible; })
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SSegmentedControl<EWorkspace>)
					.IsEnabled_Lambda([this]() { return !bBrowserPreview; })
					.Value_Lambda([this]() { return Workspace; })
					.OnValueChanged(this, &SSonyGamepadTester::ChangeWorkspace)
					+ SSegmentedControl<EWorkspace>::Slot(EWorkspace::Inputs)
						.Text(LOCTEXT("InputsSensors", "Inputs & Sensors"))
						.ToolTip(LOCTEXT("LiveControllerSchematicGyroscopeCurveAcceleration", "Live controller schematic, gyroscope curve, acceleration, touch pad and gestures."))
					+ SSegmentedControl<EWorkspace>::Slot(EWorkspace::Outputs)
						.Text(LOCTEXT("TriggersEffects", "Triggers & Effects"))
						.ToolTip(LOCTEXT("TestAdaptiveTriggersLightBarController", "Test adaptive triggers, light bar, controller speaker, rumble and grip haptics."))
					+ SSegmentedControl<EWorkspace>::Slot(EWorkspace::Grips)
						.Text(LOCTEXT("GripHaptics", "Grip Haptics"))
						.ToolTip(LOCTEXT("DesignPreviewAndSaveSonyHaptic", "Design, preview and save Sony Haptic Effect assets."))
					+ SSegmentedControl<EWorkspace>::Slot(EWorkspace::Mixer)
						.Text(LOCTEXT("LiveMixer", "Live Mixer"))
						.ToolTip(LOCTEXT("LayerGripEffectsAdjustTheMix", "Layer grip effects, adjust the mix and preview the combined waveform."))
					+ SSegmentedControl<EWorkspace>::Slot(EWorkspace::Feedback)
						.Text(LOCTEXT("Feedback", "Feedback"))
						.ToolTip(LOCTEXT("CombineTriggerSpeakerAndGripResponses", "Combine trigger, speaker and grip responses in a Sony Feedback asset."))
					+ SSegmentedControl<EWorkspace>::Slot(EWorkspace::Hardware)
						.Text(LOCTEXT("HardwareInfo", "Hardware Info"))
						.ToolTip(LOCTEXT("InspectBackendVersionTransportCapabilitiesAnd", "Inspect backend version, transport, capabilities and raw HID reports."))
				]
				+ SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Right).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FStyleColors::Foreground)
					.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
					.Text_Lambda([this]()
					{
						if (!View.Selected)
						{
							return Workspace != EWorkspace::Inputs && Workspace != EWorkspace::Hardware
								? LOCTEXT("OfflineEditing", "Offline editing") : LOCTEXT("NoControllerSelected", "No controller selected");
						}
						for (const FDebugDevice& Device : View.Devices)
						{
							if (Device.Id == View.Selected)
							{
								return Text(FString::Printf(TEXT("#%d  %s  (%s)"), Device.Id, *ModelName(Device.Model), *Device.Transport));
							}
						}
						return Text(ModelName(View.Caps.Model));
					})
				]
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(10, 4, 10, 8)
			[
				SNew(SWidgetSwitcher)
				.IsEnabled_Lambda([this]() { return !bBrowserPreview; })
				.WidgetIndex_Lambda([this]() { return static_cast<int32>(Workspace); })
				+ SWidgetSwitcher::Slot()[InputsWorkspace()]
				+ SWidgetSwitcher::Slot()[OutputsWorkspace()]
				+ SWidgetSwitcher::Slot()[GripsWorkspace()]
				+ SWidgetSwitcher::Slot()[MixerWorkspace()]
				+ SWidgetSwitcher::Slot()[FeedbackWorkspace()]
				+ SWidgetSwitcher::Slot()[HardwareWorkspace()]
				+ SWidgetSwitcher::Slot()[SimpleWorkspace()]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
				.Padding(FMargin{12, 6})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
						.Text(this, &SSonyGamepadTester::OutputStatus)
						.ColorAndOpacity_Lambda([this]()
						{
							return !Error.IsEmpty() ? FStyleColors::Warning
								: HasActiveTests() ? FStyleColors::AccentBlue
								: FStyleColors::Foreground;
						})
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 0, 0)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
						.ColorAndOpacity(FStyleColors::Foreground)
						.Text_Lambda([this]()
						{
							return View.Selected && !View.Caps.GameInputVersion ? LOCTEXT("DirectHID", "Direct HID") :
								View.Selected && View.Caps.GameInputVersion < 4
								? LOCTEXT("GameInputV3HIDFallback", "GameInput v3 (HID fallback)")
								: LOCTEXT("PreviewOutsidePlay", "Preview outside Play");
						})
					]
				]
			]
		]
	];

	SyncTriggerRanges();
	RebuildDevices();
	RegisterActiveTimer(1.f / 30.f, FWidgetActiveTimerDelegate::CreateSP(this, &SSonyGamepadTester::Redraw));
}

TSharedRef<SWidget> SSonyGamepadTester::TopBar()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Header")))
		.Padding(FMargin{10, 7})
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SAssignNew(DeviceList, SWrapBox).UseAllottedSize(true).InnerSlotPadding({6, 4})
					.IsEnabled_Lambda([this]() { return !bBrowserPreview; })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
				[
					SNew(SSegmentedControl<bool>).Tag(TEXT("SonyPadTesterMode"))
					.IsEnabled_Lambda([this]() { return !bBrowserPreview; })
					.Value_Lambda([this]() { return Workspace != EWorkspace::Simple; })
					.OnValueChanged_Lambda([this](bool bAdvanced) { ChangeWorkspace(bAdvanced ? LastAdvanced : EWorkspace::Simple); })
					+ SSegmentedControl<bool>::Slot(false).Text(LOCTEXT("Simple", "Simple"))
						.ToolTip(LOCTEXT("BrowseAndTryPresetsSwitchingModes", "Browse and try presets. Switching modes stops playback and keeps your drafts."))
					+ SSegmentedControl<bool>::Slot(true).Text(LOCTEXT("Advanced", "Advanced"))
						.ToolTip(LOCTEXT("ReturnToTheFullTesterFor", "Return to the full tester for WAV import, mixing, trigger timing and diagnostics."))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 0, 0)
				[
					SNew(SButton)
					.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
					.IsFocusable(false)
					.ContentPadding(FMargin{10, 4})
					.IsEnabled_Lambda([this]() { return View.Selected != 0 || Mix.HasSession() || Feedback.bVisual || Quick.Playing(); })
					.ButtonColorAndOpacity_Lambda([this]()
					{
							return HasActiveTests() || Quick.Playing() || Mix.HasSession() || Feedback.bVisual || View.bFeedbackActive ? FSlateColor{FStyleColors::Error} : FSlateColor{FLinearColor::White};
					})
					.ToolTipText(LOCTEXT("ImmediatelyStopAllActiveTestsIncluding", "Immediately stop all active tests, including the controller speaker."))
					.OnClicked_Lambda([this]()
					{
						Mix.Stop();
						Feedback.StopVisual();
						Quick.ClearPlayback();
						Diagnostics().Stop();
						Error.Reset();
						Notice.Reset();
						return FReply::Handled();
					})
					.Text(LOCTEXT("StopAllTests", "Stop All Tests"))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]()
				{
					return Workspace == EWorkspace::Simple || (Workspace != EWorkspace::Inputs && Workspace != EWorkspace::Hardware &&
						!View.Selected && !bPaused)
						? EVisibility::Collapsed : EVisibility::Visible;
				})
				.AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this]()
				{
					return Text(bPaused ? LOCTEXT("PausedDuringPlay", "Paused during Play").ToString() : !bFocused ? LOCTEXT("PreviewPaused", "Preview paused").ToString()
						: View.Service.IsEmpty() ? LOCTEXT("LookingForControllersDialog", "Looking for controllers…").ToString() : View.Service);
				})
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::Banner()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
		.Padding(FMargin{12, 6})
		.Visibility_Lambda([this]() { return Hint().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 9))
			.ColorAndOpacity(FStyleColors::Warning)
			.Text(this, &SSonyGamepadTester::Hint)
		];
}

TSharedRef<SWidget> SSonyGamepadTester::InputsWorkspace()
{
	auto Gestures = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding({8, 4});
	const FString GestureNames[]{LOCTEXT("Tap", "Tap").ToString(), LOCTEXT("Left", "Left").ToString(), LOCTEXT("Right", "Right").ToString(), LOCTEXT("Up", "Up").ToString(), LOCTEXT("Down", "Down").ToString()};
	for (int32 I = 0; I < 5; ++I)
	{
		Gestures->AddSlot()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.BorderBackgroundColor_Lambda([this, I]()
			{
				const bool bRecent = View.LastGesture == I && FPlatformTime::Seconds() - View.GestureTime < 1.5;
				return bRecent ? FSlateColor{FStyleColors::Primary} : FSlateColor{FLinearColor::White};
			})
			.Padding(FMargin{8, 3})
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
				.ColorAndOpacity_Lambda([this, I]()
				{
					const bool bRecent = View.LastGesture == I && FPlatformTime::Seconds() - View.GestureTime < 1.5;
					return bRecent ? FStyleColors::White : FStyleColors::Foreground;
				})
				.Text_Lambda([this, I, Name = GestureNames[I]]()
				{
					return Text(FString::Printf(TEXT("%s  %d"), *Name, View.Gestures[I]));
				})
			]
		];
	}

	auto ControlsHeader = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("ControllerState", "Controller State"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this]()
			{
				return View.Controls.bReady ? LOCTEXT("PressL3OrR3ToHighlight", "Press L3 or R3 to highlight stick rings") : LOCTEXT("WaitingForReadings", "Waiting for readings");
			})
		];

	auto ControlsBody = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SSonyPadPlot).Plot(EPlot::Controls).History(&History)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text(LOCTEXT("TouchThePadToConfirmYour", "Touch the pad to confirm your controller. Contacts and the active light bar color appear in the center panel."))
		];

	auto MotionHeader = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("MotionGyroscope", "Motion & Gyroscope"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
			.IsFocusable(false)
			.ContentPadding(FMargin{7, 2})
			.IsEnabled_Lambda([this]() { return View.Selected && View.Caps.bGyroscope; })
			.ToolTipText(LOCTEXT("ResetAccumulated3DOrientationToIdentity", "Reset accumulated 3D orientation to identity without clearing learned stationary gyro bias."))
			.OnClicked_Lambda([this]()
			{
				Error.Reset();
				Notice.Reset();
				Diagnostics().ResetOrientation();
				return FReply::Handled();
			})
			.Text(LOCTEXT("ResetOri", "Reset Ori"))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
			.IsFocusable(false)
			.ContentPadding(FMargin{8, 2})
			.IsEnabled_Lambda([this]() { return View.Selected && View.Caps.bGyroscope; })
			.ToolTipText(LOCTEXT("ClearStationaryGyroBiasAndReset", "Clear stationary gyro bias and reset orientation while holding the controller still."))
			.OnClicked_Lambda([this]()
			{
				Error.Reset();
				Notice.Reset();
				History.ResetMotion();
				Diagnostics().Recenter();
				return FReply::Handled();
			})
			.Text(LOCTEXT("Recenter", "Recenter"))
		];

	auto MotionBody = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this]()
			{
				if (!View.bGyroLive)
				{
					return LOCTEXT("RestTheControllerFlatToCalibrate", "Rest the controller flat to calibrate stationary bias.");
				}
				const FRotator Ori = View.Orientation.Rotator();
				return FText::Format(LOCTEXT("Y0P1R2", "Δ Y {0}° P {1}° R {2}°   |   Ori P {3}° Y {4}° R {5}°"),
					FText::FromString(FString::Printf(TEXT("%+.2f"), View.Degrees.X)),
					FText::FromString(FString::Printf(TEXT("%+.2f"), View.Degrees.Y)),
					FText::FromString(FString::Printf(TEXT("%+.2f"), View.RollDegrees)),
					FText::FromString(FString::Printf(TEXT("%+.1f"), Ori.Pitch)),
					FText::FromString(FString::Printf(TEXT("%+.1f"), Ori.Yaw)),
					FText::FromString(FString::Printf(TEXT("%+.1f"), Ori.Roll)));
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			.IsEnabled_Lambda([this]() { return View.Selected && View.Caps.bGyroscope; })
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
				.IsFocusable(false)
				.ContentPadding(FMargin{8, 2})
				.ButtonColorAndOpacity_Lambda([this]()
				{
					return View.bTiltCorrection ? FSlateColor{FStyleColors::Primary} : FSlateColor{FLinearColor::White};
				})
				.ToolTipText(LOCTEXT("GravityAssistedPitchRollTiltCorrection", "Gravity-assisted pitch/roll tilt correction on the 3D orientation quaternion (matches Sony tilt correction)."))
				.OnClicked_Lambda([this]()
				{
					Diagnostics().SetMotionFilters(!View.bTiltCorrection, View.bGyroDeadband);
					return FReply::Handled();
				})
				.Text_Lambda([this]() { return View.bTiltCorrection ? LOCTEXT("TiltCorrectionOn", "Tilt Correction: On") : LOCTEXT("TiltCorrectionOff", "Tilt Correction: Off"); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
				.IsFocusable(false)
				.ContentPadding(FMargin{8, 2})
				.ButtonColorAndOpacity_Lambda([this]()
				{
					return View.bGyroDeadband ? FSlateColor{FStyleColors::Primary} : FSlateColor{FLinearColor::White};
				})
				.ToolTipText(LOCTEXT("SuppressMicroAngularVelocityNoiseBelow", "Suppress micro angular velocity noise below 0.003 rad/s."))
				.OnClicked_Lambda([this]()
				{
					Diagnostics().SetMotionFilters(View.bTiltCorrection, !View.bGyroDeadband);
					return FReply::Handled();
				})
				.Text_Lambda([this]() { return View.bGyroDeadband ? LOCTEXT("GyroDeadbandOn", "Gyro Deadband: On") : LOCTEXT("GyroDeadbandOff", "Gyro Deadband: Off"); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SSonyPadPlot).Plot(EPlot::GyroCurve).History(&History)
		];

	auto TouchHeader = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("TouchPadGestures", "Touch Pad & Gestures"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
			.IsFocusable(false)
			.ContentPadding(FMargin{8, 2})
			.ToolTipText(LOCTEXT("ResetAccumulatedTapSwipeAndTouch", "Reset accumulated tap, swipe and touch-click counters."))
			.OnClicked_Lambda([this]()
			{
				Diagnostics().ClearHistory();
				return FReply::Handled();
			})
			.Text(LOCTEXT("ClearCounts", "Clear Counts"))
		];

	auto TouchBody = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SSonyPadPlot).Plot(EPlot::Touch).History(&History)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			Gestures
		];

	return SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		+ SSplitter::Slot().Value(0.52f).MinSize(320.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(0, 0, 6, 0)
			[
				PanelCard(ControlsHeader, ControlsBody)
			]
		]
		+ SSplitter::Slot().Value(0.48f).MinSize(320.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)
			[
				PanelCard(MotionHeader, MotionBody)
			]
			+ SScrollBox::Slot().Padding(6, 0, 0, 0)
			[
				PanelCard(TouchHeader, TouchBody)
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::OutputsWorkspace()
{
	auto PreviewHeader = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("LiveTriggerLightPreview", "Live Trigger & Light Preview"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this]()
			{
				return Text(FString::Printf(TEXT("L2 %.2f  ·  R2 %.2f"), View.Controls.L2, View.Controls.R2));
			})
		];

	return SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		+ SSplitter::Slot().Value(0.52f).MinSize(320.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(0, 0, 6, 0)
			[
				TriggersPanel()
			]
		]
		+ SSplitter::Slot().Value(0.48f).MinSize(300.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)
			[
				SpeakerPanel()
			]
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)
			[
				HapticsPanel()
			]
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)
			[
				LightPanel()
			]
			+ SScrollBox::Slot().Padding(6, 0, 0, 0)
			[
				PanelCard(PreviewHeader, SNew(SSonyPadPlot).Plot(EPlot::Controls).History(&History))
			]
		];
}

void SSonyGamepadTester::StopGripPreview()
{
	if (View.bSpeakerEffectActive)
	{
		Diagnostics().StopSlot(ESlot::Speaker);
	}
	if (View.bGripEffectActive)
	{
		Diagnostics().StopSlot(ESlot::Haptics);
	}
}

void SSonyGamepadTester::ChangeGrip()
{
	// Editing never starts a motor or leaves an old loop running under new settings.
	StopGripPreview();
	Grip.Rebuild();
	Invalidate(EInvalidateWidgetReason::Paint);
}

bool SSonyGamepadTester::CanCloseTester() const
{
	if (!CanDiscardFeedback() || !CanDiscardTriggerDraft()) { return false; }
	if (Grip.HasEdits() && Mix.HasEdits())
	{
		return FMessageDialog::Open(EAppMsgType::YesNo,
			LOCTEXT("DiscardTheUnsavedGripHapticsDraft", "Discard the unsaved Grip Haptics draft and Live Mixer changes?")) == EAppReturnType::Yes;
	}
	return CanDiscardGripDraft() && CanDiscardMix();
}

bool SSonyGamepadTester::CanDiscardGripDraft() const
{
	return !Grip.HasEdits() || FMessageDialog::Open(EAppMsgType::YesNo,
		LOCTEXT("DiscardTheUnsavedChangesInGrip", "Discard the unsaved changes in Grip Haptics?")) == EAppReturnType::Yes;
}

bool SSonyGamepadTester::LoadGrip(USonyPadHapticEffect* Effect)
{
	if (!CanDiscardGripDraft()) { return false; }
	StopGripPreview();
	Grip.Load(Effect);
	Invalidate(EInvalidateWidgetReason::Paint);
	return true;
}

FReply SSonyGamepadTester::PlayGripPreview(bool bLoop)
{
	Notice.Reset();
	if (!Available(ESlot::Haptics) || Grip.Samples.IsEmpty() || Grip.Settings.Strength <= 0.f)
	{
		return FReply::Handled();
	}
	StopGripPreview();
	const auto Loop = Grip.Settings.ActiveGripLoop();
	return HandleResult(bLoop && Loop.IsSet() ? Diagnostics().PreviewLoop(Grip.Samples, Loop)
		: Diagnostics().PreviewGrips(Grip.Samples, bLoop));
}

TSharedRef<SWidget> SSonyGamepadTester::GripParameter(const FText& Label, const FText& Tooltip, float& Value,
	float Min, float Max, float Step)
{
	return FloatControl(Label, Tooltip, Value, Min, Max, Step, [this]() { ChangeGrip(); });
}

TSharedRef<SWidget> SSonyGamepadTester::FloatControl(const FText& Label, const FText& Tooltip, float& Value,
	float Min, float Max, float Step, TFunction<void()> OnChanged, EWorkspace Target, TFunction<void(float)> OnSet)
{
	const auto Read = [&Value, Min, Max]() { return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Min; };
	const auto BeginDrag = [this, Target]()
	{
		if (Target == EWorkspace::Mixer) { Mix.BeginGesture(); }
		if (Target == EWorkspace::Feedback) { Feedback.BeginGesture(); }
	};
	const auto EndDrag = [this, Target]()
	{
		if (Target == EWorkspace::Mixer) { Mix.EndGesture(); }
		if (Target == EWorkspace::Feedback) { Feedback.EndGesture(); }
	};
	const auto Update = [this, OnChanged = MoveTemp(OnChanged), OnSet = MoveTemp(OnSet), &Value, Min, Max, Target, Label](float NewValue)
	{
		if (FMath::IsFinite(NewValue) && Value != NewValue)
		{
			if (OnSet) { OnSet(FMath::Clamp(NewValue, Min, Max)); return; }
			TOptional<FMixerPreview::FEdit> Edit;
			if (Target == EWorkspace::Mixer) { Edit.Emplace(Mix, Label.ToString()); }
			Value = FMath::Clamp(NewValue, Min, Max);
			OnChanged();
		}
	};
	return SNew(SHorizontalBox)
		.ToolTipText(Tooltip)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(98.f)[SNew(STextBlock).Text(Label)]
		]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 3, 10, 3)
		[
			SNew(SSlider).MinValue(Min).MaxValue(Max).StepSize(Step)
			.SliderBarColor(FStyleColors::Primary)
			.OnMouseCaptureBegin_Lambda(BeginDrag)
			.OnMouseCaptureEnd_Lambda(EndDrag)
			.Value_Lambda(Read)
			.OnValueChanged_Lambda([Update, Step](float V) { Update(FMath::RoundToFloat(V / Step) * Step); })
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(70.f)
			[
				SNew(SSpinBox<float>).MinValue(Min).MaxValue(Max).Delta(Step).MaxFractionalDigits(3)
				.Value_Lambda(Read)
				.OnBeginSliderMovement_Lambda(BeginDrag)
				.OnEndSliderMovement_Lambda([EndDrag](float) { EndDrag(); })
				.OnValueChanged_Lambda(Update)
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::ImportPairButton(bool bForMix)
{
	return SNew(SButton).ContentPadding(FMargin{4, 4}).Text(LOCTEXT("ImportPairDialog", "Import Pair…"))
		.IsEnabled_Lambda([this, bForMix]() { return !bForMix || !Mix.Full(); })
		.ToolTipText(bForMix
			? LOCTEXT("ChooseEitherSEWavOrVibration", "Choose either _SE.wav or _Vibration.wav. Add a grip layer and replace the speaker from time zero. Undo restores both.")
			: LOCTEXT("ChooseEitherSEWavOrVibrationWavReplaceBoth", "Choose either _SE.wav or _Vibration.wav. Replace both tracks while keeping strength, pan and volume."))
		.OnClicked_Lambda([this, bForMix]() { return ImportWave(EWaveTarget::Pair, bForMix); });
}

TSharedRef<SWidget> SSonyGamepadTester::WaveImportOptions(bool bForMix)
{
	// The range belongs to this menu only. Subsequent imports default to the full source again.
	const auto Range = MakeShared<WaveImport::FRange>();
	const auto Field = [Range](const FText& Label, float WaveImport::FRange::* Member, float Max)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(Label)]
			+ SHorizontalBox::Slot().FillWidth(1.4f)
			[
				SNew(SSpinBox<float>).MinValue(0.f).MaxValue(Max).Delta(.001f).MaxFractionalDigits(3)
				.Value_Lambda([Range, Member]() { return (*Range).*Member; })
				.OnValueChanged_Lambda([Range, Member](float Value) { (*Range).*Member = Value; })
			];
	};
	const auto Choose = [this, bForMix, Range](EWaveTarget Track, const FText& Label)
	{
		return SNew(SButton).ContentPadding(FMargin{9, 5}).Text(Label)
			.IsEnabled_Lambda([this, bForMix, Track]() { return !bForMix || Track != EWaveTarget::Pair || !Mix.Full(); })
			.OnClicked_Lambda([this, bForMix, Range, Track]() { return ImportWave(Track, bForMix, *Range); });
	};
	const auto Actions = SNew(SHorizontalBox);
	Actions->AddSlot().AutoWidth()[Choose(EWaveTarget::Pair, LOCTEXT("PairDialog", "Pair…"))];
	if (!bForMix) { Actions->AddSlot().AutoWidth().Padding(6, 0, 0, 0)[Choose(EWaveTarget::Grips, LOCTEXT("GripsDialog", "Grips…"))]; }
	Actions->AddSlot().AutoWidth().Padding(6, 0, 0, 0)[Choose(EWaveTarget::Speaker, LOCTEXT("SpeakerDialog", "Speaker…"))];
	return SNew(SBox).WidthOverride(296.f).Padding(12.f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(STextBlock).Text(LOCTEXT("WAVImportRange", "WAV import range")).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 10))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)[Field(LOCTEXT("StartS", "Start (s)"), &WaveImport::FRange::StartSeconds, 22400.f)]
		+ SVerticalBox::Slot().AutoHeight()[Field(LOCTEXT("LengthS", "Length (s)"), &WaveImport::FRange::LengthSeconds, 60.f)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text(LOCTEXT("ZeroLengthKeepsTheRestOf", "Zero length keeps the rest of the file. Import up to 60 s and 64 MiB per file. For a pair, choose either _SE.wav or _Vibration.wav."))
		]
		+ SVerticalBox::Slot().AutoHeight()[Actions]
	];
}

FReply SSonyGamepadTester::ImportWave(EWaveTarget Track, bool bForMix, WaveImport::FRange Range)
{
	FSlateApplication::Get().DismissAllMenus();
	if (bForMix) { Mix.Stop(); }
	else { StopGripPreview(); }
	auto& Message = bForMix ? Mix.Message : Grip.Message;
	Error.Reset();
	Notice.Reset();
	IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
	TArray<FString> Paths;
	const auto* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(SharedThis(this));
	const FString Title = Track == EWaveTarget::Pair ? LOCTEXT("SelectEitherSEWavOrVibration", "Select either _SE.wav or _Vibration.wav").ToString() :
		Track == EWaveTarget::Grips ? LOCTEXT("ImportGripWAV", "Import Grip WAV").ToString() : LOCTEXT("ImportSpeakerWAV", "Import Speaker WAV").ToString();
	const FString Filter = LOCTEXT("WaveAudio", "Wave audio").ToString() + TEXT(" (*.wav)|*.wav");
	if (!Desktop || !Desktop->OpenFileDialog(Parent, Title, {}, {}, Filter, 0, Paths) || Paths.Num() != 1)
	{
		return FReply::Handled();
	}
	if (Track == EWaveTarget::Pair)
	{
		if (bForMix)
		{
			if (Mix.ImportPair(Paths[0], Range)) { RebuildMixerRows(true); }
		}
		else { (void)Grip.ImportPair(Paths[0], Range); }
	}
	else
	{
		TArray<uint8> File;
		if (!WaveImport::ReadWave(Paths[0], File, Message)) { return FReply::Handled(); }
		if (bForMix) { (void)Mix.ImportSpeaker(File, Paths[0], Range); }
		else { (void)Grip.ImportWave(Track, File, Paths[0], Range); }
	}
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Handled();
}

TSharedRef<SWidget> SSonyGamepadTester::WavePicker(EWaveTarget Track)
{
	const bool bGrip = Track == EWaveTarget::Grips;
	const auto HasTrack = [this, bGrip]()
	{
		return bGrip ? !Grip.Settings.GripSamples.IsEmpty() : !Grip.Settings.SpeakerSamples.IsEmpty();
	};
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).ContentPadding(FMargin{10, 4})
				.Text(bGrip ? LOCTEXT("ImportGripWAVDialog", "Import Grip WAV…") : LOCTEXT("ImportSpeakerWAVDialog", "Import Speaker WAV…"))
				.ToolTipText(LOCTEXT("PCMOrFloatWAVUpTo", "PCM or float WAV up to 60 seconds. Use Trim WAV to import an excerpt."))
				.OnClicked_Lambda([this, Track]() { return ImportWave(Track); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			[
				SNew(SButton).ContentPadding(FMargin{10, 4}).Text(LOCTEXT("Remove", "Remove"))
				.IsEnabled_Lambda(HasTrack)
				.OnClicked_Lambda([this, Track]()
				{
					StopGripPreview();
					Grip.ClearWave(Track);
					Invalidate(EInvalidateWidgetReason::Paint);
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text_Lambda([this, bGrip, HasTrack]()
			{
				if (!HasTrack())
				{
					return bGrip ? LOCTEXT("UpTo60SMonoDrives", "Up to 60 s. Mono drives both grips. Stereo uses L/R. Quad and 5.1 use the last pair.")
						: LOCTEXT("OptionalAddUpTo60S", "Optional. Add up to 60 s of sound. Stereo, quad and 5.1 use the front L/R mix.");
				}
				const auto& Settings = Grip.Settings;
				const float Ms = bGrip ? Settings.GripSamples.Num() / 96.f : Settings.SpeakerSamples.Num() / 48.f;
				return Text(FString::Printf(TEXT("%s  ·  %.1f ms  ·  %s"),
					bGrip ? *Settings.GripFileName : *Settings.SpeakerFileName, Ms, bGrip ? *LOCTEXT("Stereo", "Stereo").ToString() : *LOCTEXT("Mono", "Mono").ToString()) +
					WaveImport::LoopDescription(bGrip ? Settings.GripLoop : Settings.SpeakerLoop));
			})
		];
}

TSharedRef<SWidget> SSonyGamepadTester::SpeakerTrackPanel()
{
	const auto CueButton = [this](bool bPair, bool bLoop = false)
	{
		return SNew(SButton).ContentPadding(FMargin{5, 5})
			.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(bPair && !bLoop ? TEXT("PrimaryButton") : TEXT("Button")))
			.Text(bLoop ? LOCTEXT("LoopBoth", "Loop Both") : bPair ? LOCTEXT("PlayBoth", "Play Both") : LOCTEXT("PlaySpeaker", "Play Speaker"))
			.ToolTipText(bLoop ? LOCTEXT("StartTogetherAndRepeatEachMarked", "Start together and repeat each marked range or full clip until stopped.")
				: bPair ? LOCTEXT("StartTheSpeakerAndGripsTogether", "Start the speaker and grips together once.") : LOCTEXT("AuditionTheSpeakerWAVOnIts", "Audition the speaker WAV on its own."))
			.IsEnabled_Lambda([this, bPair]()
			{
				return Available(ESlot::Speaker) && !Grip.Mono.IsEmpty() && Grip.Settings.SpeakerVolume > 0.f &&
					(!bPair || (View.Caps.bSynchronizedAudio && Available(ESlot::Haptics) &&
						!IsSlotActive(ESlot::TestRumble) && !Grip.Samples.IsEmpty() && Grip.Settings.Strength > 0.f));
			})
			.OnClicked_Lambda([this, bPair, bLoop]()
			{
				Notice.Reset();
				StopGripPreview();
				if (bLoop)
				{
					return HandleResult(Diagnostics().PreviewLoop(Grip.Samples, Grip.Settings.ActiveGripLoop(),
						Grip.Mono, Grip.Settings.SpeakerLoop));
				}
				return HandleResult(Diagnostics().PreviewCue(Grip.Mono,
					bPair ? TConstArrayView<float>{Grip.Samples} : TConstArrayView<float>{}));
			});
	};
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[WavePicker(EWaveTarget::Speaker)]
		+ SVerticalBox::Slot().AutoHeight()
		[GripParameter(LOCTEXT("Volume", "Volume"), LOCTEXT("MatchTheSoundToTheFirst", "Match the sound to the first vibration. Listen to each track alone, then play both together at a low level."), Grip.Settings.SpeakerVolume, 0.f, 1.f, .01f)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding({6, 4})
			+ SWrapBox::Slot()[CueButton(true)]
			+ SWrapBox::Slot()[CueButton(true, true)]
			+ SWrapBox::Slot()[CueButton(false)]
			+ SWrapBox::Slot()
			[
				SNew(SButton).ContentPadding(FMargin{5, 5}).Text(LOCTEXT("StopSpeaker", "Stop Speaker"))
				.IsEnabled_Lambda([this]() { return View.bSpeakerEffectActive; })
				.OnClicked_Lambda([this]()
				{
					Diagnostics().StopSlot(ESlot::Speaker);
					Error.Reset();
					Notice.Reset();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text_Lambda([this]()
			{
				if (Grip.Mono.IsEmpty()) { return FText::GetEmpty(); }
				if (Grip.Settings.SpeakerVolume == 0.f) { return LOCTEXT("RaiseVolumeToAuditionTheSpeaker", "Raise Volume to audition the speaker."); }
				if (View.Selected && !View.Caps.bSpeaker) { return LOCTEXT("CheckTheSpeakerRouteAndDisconnect", "Check the speaker route and disconnect any headset."); }
				if (View.Caps.bSpeaker && View.Caps.bWaveformHaptics && !View.Caps.bSynchronizedAudio)
				{
					return LOCTEXT("PlayBothRequiresAShared48", "Play Both requires a shared 48 kHz quad USB endpoint or Bluetooth.");
				}
				return LOCTEXT("BothTracksStartAtZeroLoop", "Both tracks start at zero. Loop Both repeats each shaded range or the full track.");
			})
		];
}

TSharedRef<SWidget> SSonyGamepadTester::GripSourcePanel()
{
	auto& Settings = Grip.Settings;
	const auto Presets = SNew(SUniformGridPanel).SlotPadding(FMargin{2.f});
	const UEnum* Enum = StaticEnum<ESonyPadGripPreset>();
	for (int32 Index = 0; Index <= static_cast<int32>(ESonyPadGripPreset::SurfaceFriction); ++Index)
	{
		const auto Preset = static_cast<ESonyPadGripPreset>(Index);
		Presets->AddSlot(Index % 2, Index / 2)
		[
			SNew(SButton)
			.HAlign(HAlign_Center).ContentPadding(FMargin{6, 7})
			.Text(Enum->GetDisplayNameTextByValue(Index))
			.ToolTipText(PresetGuides(EQuickPage::Grips)[Index].Tooltip())
			.ButtonColorAndOpacity_Lambda([this, Preset]()
			{
				return Grip.Settings.Preset == Preset ? FSlateColor{FStyleColors::Primary} : FSlateColor{FLinearColor::White};
			})
			.OnClicked_Lambda([this, Preset]()
			{
				Grip.Settings.Preset = Preset;
				ChangeGrip();
				return FReply::Handled();
			})
		];
	}
	const auto Source = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 10)
		[
			SNew(SSegmentedControl<ESonyPadHapticSource>)
			.Value_Lambda([this]() { return Grip.Settings.Source; })
			.OnValueChanged_Lambda([this](ESonyPadHapticSource Mode) { Grip.Settings.Source = Mode; ChangeGrip(); })
			+ SSegmentedControl<ESonyPadHapticSource>::Slot(ESonyPadHapticSource::Preset).Text(LOCTEXT("Preset", "Preset"))
			+ SSegmentedControl<ESonyPadHapticSource>::Slot(ESonyPadHapticSource::Pulse).Text(LOCTEXT("CustomPulse", "Custom Pulse"))
			+ SSegmentedControl<ESonyPadHapticSource>::Slot(ESonyPadHapticSource::Wave).Text(Text(TEXT("WAV")))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SWidgetSwitcher)
			.WidgetIndex_Lambda([this]() { return Grip.Settings.Source == ESonyPadHapticSource::Wave ? 2 :
				Grip.Settings.Source == ESonyPadHapticSource::Pulse ? 1 : 0; })
			+ SWidgetSwitcher::Slot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Presets]
				+ SVerticalBox::Slot().AutoHeight().Padding(2, 7, 2, 0)
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text_Lambda([this, Enum]()
					{
						const int32 Index = static_cast<int32>(Grip.Settings.Preset);
						return Index <= static_cast<int32>(ESonyPadGripPreset::SurfaceFriction)
							? Enum->GetToolTipTextByIndex(Index) : LOCTEXT("SelectAValidPreset", "Select a valid preset.");
					})
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(2, 8)
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([this]()
					{
						const auto P = Grip.Settings.Preset;
						return P == ESonyPadGripPreset::Explosion || P == ESonyPadGripPreset::Wind ||
							P == ESonyPadGripPreset::Rain || P == ESonyPadGripPreset::SurfaceFriction
							? EVisibility::Visible : EVisibility::Collapsed;
					})
					.ToolTipText(LOCTEXT("KeepTheSeedToRepeatA", "Keep the seed to repeat a pattern. Try another seed to vary the timing or texture of repeated effects."))
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[SNew(SBox).WidthOverride(96.f)[SNew(STextBlock).Text(LOCTEXT("Seed", "Seed"))]]
					+ SHorizontalBox::Slot().FillWidth(1)
					[
						SNew(SSpinBox<int32>).Delta(1).MinSliderValue(-1000).MaxSliderValue(1000)
						.Value_Lambda([this]() { return Grip.Settings.Seed; })
						.OnValueChanged_Lambda([this](int32 Seed) { Grip.Settings.Seed = Seed; ChangeGrip(); })
					]
				]
			]
			+ SWidgetSwitcher::Slot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[GripParameter(LOCTEXT("FrequencyHz", "Frequency (Hz)"), LOCTEXT("Try3060HzForWeight", "Try 30–60 Hz for weight or 200 Hz for a fine tap. Compare at the same strength. Grip pulses span 10–400 Hz."), Settings.FrequencyHz, 10.f, 400.f, 1.f)]
				+ SVerticalBox::Slot().AutoHeight()
				[GripParameter(LOCTEXT("DurationS", "Duration (s)"), LOCTEXT("ShortenThePulseUntilRapidContacts", "Shorten the pulse until rapid contacts feel separate. Match its start to the animation frame where contact happens."), Settings.Duration, .005f, 5.f, .001f)]
				+ SVerticalBox::Slot().AutoHeight()
				[GripParameter(LOCTEXT("Decay", "Decay"), LOCTEXT("Value0SustainsTheTone1Fades", "0 sustains the tone. 1 fades it rapidly. Try a longer tail for a ringing surface or a short tail for wood."), Settings.Decay, 0.f, 1.f, .01f)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 7, 0, 0)
				[SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("RaiseDecayForAShorterTail", "Raise Decay for a shorter tail. Zero sustains the tone."))]
			]
			+ SWidgetSwitcher::Slot()[WavePicker(EWaveTarget::Grips)]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
		[GripParameter(LOCTEXT("Strength", "Strength"), LOCTEXT("Value0IsSilentStartLightEspecially", "0 is silent. Start light, especially for repeated actions. Check that the hit stays distinct from background vibration."), Settings.Strength, 0.f, 1.f, .01f)]
		+ SVerticalBox::Slot().AutoHeight()
		[GripParameter(LOCTEXT("Pan", "Pan"), LOCTEXT("Use0ForACenteredLanding", "Use 0 for a centered landing. Move toward −1 for a left scrape or +1 for a right scrape."), Settings.Pan, -1.f, 1.f, .01f)];
	return PanelCard(SectionTitle(LOCTEXT("EffectSettings", "Effect Settings")), Source);
}

TSharedRef<SWidget> SSonyGamepadTester::GripsWorkspace()
{
	const auto Picker = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SObjectPropertyEntryBox)
			.AllowedClass(USonyPadHapticEffect::StaticClass())
			.DisplayThumbnail(false).AllowClear(true).DisplayUseSelected(true).DisplayBrowse(true)
			.ObjectPath_Lambda([this]()
			{
				const auto* Asset = Grip.GetAsset();
				return Asset ? Asset->GetPathName() : FString{};
			})
			.OnObjectChanged_Lambda([this](const FAssetData& Data)
			{
				auto* Asset = Cast<USonyPadHapticEffect>(Data.GetAsset());
				if (!Data.IsValid() || Asset) { LoadGrip(Asset); }
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding({6, 4})
			+ SWrapBox::Slot()[ImportPairButton(false)]
			+ SWrapBox::Slot()
			[
				SNew(SComboButton).OnGetMenuContent(this, &SSonyGamepadTester::WaveImportOptions, false)
				.ButtonContent()[SNew(STextBlock).Text(LOCTEXT("TrimWAV", "Trim WAV"))]
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text(LOCTEXT("SaveAsDialog", "Save As…")).ContentPadding(FMargin{10, 4})
				.IsEnabled_Lambda([this]() { return !Grip.Samples.IsEmpty() && !bPaused; })
				.OnClicked_Lambda([this]() { StopGripPreview(); Grip.Save(true); return FReply::Handled(); })
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text(LOCTEXT("Save", "Save")).ContentPadding(FMargin{10, 4})
				.IsEnabled_Lambda([this]()
				{
					return Grip.GetAsset() && !Grip.HasConflict() && !Grip.Samples.IsEmpty() && !bPaused;
				})
				.OnClicked_Lambda([this]() { StopGripPreview(); Grip.Save(false); return FReply::Handled(); })
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).ContentPadding(FMargin{10, 4})
				.Text_Lambda([this]() { return Grip.GetAsset() ? LOCTEXT("Reload", "Reload") : LOCTEXT("Reset", "Reset"); })
				.OnClicked_Lambda([this]() { LoadGrip(Grip.GetAsset()); return FReply::Handled(); })
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text(LOCTEXT("AddToMixer", "Add to Mixer")).ContentPadding(FMargin{10, 4})
				.IsEnabled_Lambda([this]() { return !Grip.Samples.IsEmpty() && !Mix.Full(); })
				.ToolTipText_Lambda([this]()
				{
					return Mix.Full() ? LOCTEXT("RemoveALayerInLiveMixer", "Remove a layer in Live Mixer to make room.")
						: LOCTEXT("CopyTheCurrentGripSettingsInto", "Copy the current grip settings into Live Mixer. This leaves the draft and its speaker track alone.");
				})
				.OnClicked_Lambda([this]()
				{
					AddToMixer(Grip.Settings, Grip.GetAsset() ? Grip.GetAsset()->GetName() : FString{});
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text_Lambda([this]()
			{
				if (Grip.HasConflict()) { return LOCTEXT("AssetChangedReloadItOrSave", "Asset changed. Reload it or save a separate copy."); }
				if (!Grip.Message.IsEmpty()) { return Text(Grip.Message); }
				if (Grip.HasEdits()) { return LOCTEXT("UnsavedChangesInTheTester", "Unsaved changes in the tester."); }
				return Grip.GetAsset() ? LOCTEXT("EditingAWorkingCopySaveUpdates", "Editing a working copy. Save updates the selected asset.")
					: LOCTEXT("ChooseAnEffectOrUseSave", "Choose an effect or use Save As to create one.");
			})
		];

	const auto PlayButton = [this](bool bLoop)
	{
		return SNew(SButton)
			.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(bLoop ? TEXT("Button") : TEXT("PrimaryButton")))
			.ContentPadding(FMargin{12, 5})
			.IsEnabled_Lambda([this]()
			{
				return Available(ESlot::Haptics) && !IsSlotActive(ESlot::TestRumble) &&
					!Grip.Samples.IsEmpty() && Grip.Settings.Strength > 0.f;
			})
			.OnClicked_Lambda([this, bLoop]() { return PlayGripPreview(bLoop); })
			.Text(bLoop ? LOCTEXT("LoopGrips", "Loop Grips") : LOCTEXT("PlayGripsOnce", "Play Grips Once"))
			.ToolTipText(bLoop ? LOCTEXT("RepeatUntilStoppedOrEditedFor", "Repeat until stopped or edited. For gameplay, enable Loop on Play Grip Layer.")
				: LOCTEXT("SendTheDisplayedWaveformOnceTo", "Send the displayed waveform once to the selected controller."));
	};
	const auto Preview = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SSonyPadPlot).Plot(EPlot::Grips).Grips(&Grip.Plot)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding({6, 4})
			+ SWrapBox::Slot()[PlayButton(false)]
			+ SWrapBox::Slot()[PlayButton(true)]
			+ SWrapBox::Slot()
			[
				SNew(SButton).ContentPadding(FMargin{12, 5}).Text(LOCTEXT("StopGrips", "Stop Grips"))
				.IsEnabled_Lambda([this]() { return IsSlotActive(ESlot::Haptics); })
				.OnClicked_Lambda([this]()
				{
					Diagnostics().StopSlot(ESlot::Haptics);
					Error.Reset();
					Notice.Reset();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text_Lambda([this]()
			{
				if (IsSlotActive(ESlot::TestRumble)) { return LOCTEXT("StopRumbleBeforePreviewingAGrip", "Stop rumble before previewing a grip effect."); }
				if (Grip.Settings.Strength == 0.f) { return LOCTEXT("RaiseStrengthAboveZeroToPreview", "Raise Strength above zero to preview."); }
				if (!View.Selected) { return LOCTEXT("YouCanEditAndSaveOffline", "You can edit and save offline. Select a DualSense to feel the effect."); }
				return GripStatus();
			})
		];
	return SNew(SSplitter)
		+ SSplitter::Slot().Value(.45f).MinSize(300.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(0, 0, 6, 8)[PanelCard(SectionTitle(LOCTEXT("SonyHapticEffect", "Sony Haptic Effect")), Picker)]
			+ SScrollBox::Slot().Padding(0, 0, 6, 0)[GripSourcePanel()]
		]
		+ SSplitter::Slot().Value(.55f).MinSize(300.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)[PanelCard(SectionTitle(LOCTEXT("Waveforms48KHz", "Waveforms  ·  48 kHz")), Preview)]
			+ SScrollBox::Slot().Padding(6, 0, 0, 0)[PanelCard(SectionTitle(LOCTEXT("ControllerSpeaker", "Controller Speaker")), SpeakerTrackPanel())]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::FeedbackWorkspace()
{
	const auto Response = [this](bool bRight)
	{
		const auto Header = SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
			.Text_Lambda([this, bRight]()
			{
				const auto Effect = Feedback.Response(bRight);
				const auto* Side = bRight ? TEXT("R2") : TEXT("L2");
				if (Effect.Mode == ESonyPadTriggerMode::Off) { return FText::Format(LOCTEXT("Value0Off", "{0}   ·   Off"), FText::FromString(Side)); }
				return Text(FString::Printf(TEXT("%s   ·   %s   ·   %d/8"), Side, *TriggerModeName(Effect.Mode), Effect.Strength));
			});
		return PanelCard(Header, SNew(SBox).HeightOverride(88.f)
		[
			SNew(SSonyPadPlot).Plot(EPlot::TriggerCurve)
			.TriggerEffect_Lambda([this, bRight]() { return Feedback.Response(bRight); })
		], true);
	};
	auto TimelineHeader = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("FeedbackTimeline", "Feedback timeline"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SNumericEntryBox<float>).AllowSpin(false).MinDesiredValueWidth(76.f)
			.MinFractionalDigits(3).MaxFractionalDigits(3).MinValue(0.f)
			.ToolTipText(LOCTEXT("EnterThePlayheadPositionInSeconds", "Enter the playhead position in seconds."))
			.Value_Lambda([this]() -> TOptional<float> { return Feedback.Cursor; })
			.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { SeekFeedback(Value); })
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(5, 0, 0, 0).VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text_Lambda([this]()
			{
				const auto End = FMath::Max(Feedback.Timeline.End, Feedback.Timeline.MutedEnd);
				return End == MAX_int64 ? LOCTEXT("SLoop", "s  /  Loop") :
					Text(FString::Printf(TEXT("s  /  %.3f s"), FFeedbackTimeline::Seconds(End)));
			})
		];
	auto AudioHeader = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("GripsAndSpeaker", "Grips and speaker"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.Text_Lambda([this]()
			{
				if (Feedback.PreviewingCue()) { return LOCTEXT("SilentDuringCuePreview", "Silent during cue preview"); }
				return Text(Feedback.bPlotDirty ? FString{LOCTEXT("RefreshPlot", "Refresh plot").ToString()} :
					FText::Format(LOCTEXT("From0S48KHz", "From {0} s   ·   48 kHz"),
						FText::FromString(FString::Printf(TEXT("%.3f"), Feedback.PlotStart))).ToString());
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
		[
			SNew(SButton).Text(LOCTEXT("PlotAudio", "Plot Audio"))
			.ToolTipText(LOCTEXT("RenderUpToTwoSecondsFrom", "Render up to two seconds from the playhead without sending output."))
			.IsEnabled_Lambda([this]() { return !bPaused && Feedback.HasSources() && Feedback.bTimelineValid; })
			.OnClicked_Lambda([this]() { (void)Feedback.Render(Feedback.bVisualLoop ? Feedback.LoopRegion() : View.FeedbackRegion); return FReply::Handled(); })
		];
	auto Panels = SNew(SSplitter).Orientation(Orient_Horizontal)
		+ SSplitter::Slot().Value(.44f).MinSize(340.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(0, 0, 6, 8)[PanelCard(SectionTitle(LOCTEXT("SonyFeedback", "Sony Feedback")), FeedbackSources(), true)]
			+ SScrollBox::Slot().Padding(0, 0, 6, 8)[PanelCard(FeedbackCueHeader(), FeedbackCues(), true)]
			+ SScrollBox::Slot().Padding(0, 0, 6, 0)[PanelCard(SectionTitle(LOCTEXT("PlaybackLevels", "Playback levels")), FeedbackLevels(), true)]
		]
		+ SSplitter::Slot().Value(.56f).MinSize(380.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)[PanelCard(TimelineHeader, FeedbackTransport(), true)]
			+ SScrollBox::Slot().Padding(6, 0, 0, 8)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 4, 0)[Response(false)]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)[Response(true)]
			]
			+ SScrollBox::Slot().Padding(6, 0, 0, 0)
			[PanelCard(AudioHeader, SNew(SBox).HeightOverride(130.f)[SNew(SSonyPadPlot).Plot(EPlot::Grips).Grips(&Feedback.Plot)], true)]
		];
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)[FeedbackTimelineTools()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)[TimelineSelectionTools(EWorkspace::Feedback)]
		+ SVerticalBox::Slot().FillHeight(1)[Panels];
}

TSharedRef<SWidget> SSonyGamepadTester::TriggersPanel()
{
	auto Header = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("AdaptiveTriggers", "Adaptive Triggers"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this]()
			{
				const auto& Profile = Trigger.Profile();
				return Profile.bUsePreset ? StaticEnum<ESonyPadTriggerPreset>()->GetDisplayNameTextByValue(
					static_cast<int64>(Profile.Preset)) : LOCTEXT("Custom", "Custom");
			})
		];

	auto Body = SNew(SVerticalBox)
		.IsEnabled_Lambda([this]() { return !bPaused; })
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)[TriggerAssetBar()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[TriggerTargets()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[TriggerPresets()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(SBox).WidthOverride(47)[SNew(STextBlock).Text(LOCTEXT("Mode", "Mode")).ColorAndOpacity(FStyleColors::Foreground)]
			]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SSegmentedControl<ESonyPadTriggerMode>)
				.Value_Lambda([this]() { return Trigger.Controls.Mode; })
				.OnValueChanged_Lambda([this](ESonyPadTriggerMode Next)
				{
					Trigger.Controls.Mode = Next;
					SyncTriggerRanges();
					Trigger.Customize();
				})
				+ SSegmentedControl<ESonyPadTriggerMode>::Slot(ESonyPadTriggerMode::Feedback).Text(LOCTEXT("FeedbackResistance", "Feedback"))
					.ToolTip(LOCTEXT("ResistanceBeginsAtStartAndContinues", "Resistance begins at Start and continues through the pull."))
				+ SSegmentedControl<ESonyPadTriggerMode>::Slot(ESonyPadTriggerMode::Weapon).Text(LOCTEXT("Weapon", "Weapon"))
					.ToolTip(LOCTEXT("ResistanceBeginsAtStartAndReleases", "Resistance begins at Start and releases past End."))
				+ SSegmentedControl<ESonyPadTriggerMode>::Slot(ESonyPadTriggerMode::Vibration).Text(LOCTEXT("Vibration", "Vibration"))
					.ToolTip(LOCTEXT("VibrationBeginsAtStartStrengthControls", "Vibration begins at Start. Strength controls its amplitude."))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SSonyPadPlot)
			.Plot(EPlot::TriggerCurve)
			.TriggerEffect_Lambda([this]() { return Trigger.Controls; })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.Padding(FMargin{8, 4})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					ParamRow(LOCTEXT("StartZone", "Start Zone"),
						LOCTEXT("WhereThePullStartsToChange", "Where the pull starts to change. 0 is near rest and 9 near full press. Weapon starts at 2–7. Test slow and fast pulls against the gameplay threshold."),
						Trigger.Controls.Position,
						TAttribute<TOptional<int32>>::CreateLambda([this]() -> TOptional<int32> { return Trigger.Controls.Mode == ESonyPadTriggerMode::Weapon ? 2 : 0; }),
						TAttribute<TOptional<int32>>::CreateLambda([this]() -> TOptional<int32> { return Trigger.Controls.Mode == ESonyPadTriggerMode::Weapon ? 7 : 9; }),
						true, &StartSlider,
						[this](int32 Value)
						{
							Trigger.Controls.Position = Value;
							SyncTriggerRanges();
							Trigger.Customize();
						})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.Visibility_Lambda([this]()
					{
						return Trigger.Controls.Mode == ESonyPadTriggerMode::Weapon ? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						ParamRow(LOCTEXT("EndWeapon", "End (Weapon)"),
							LOCTEXT("WhereResistanceGivesWayMatchThe", "Where resistance gives way. Match the break to the shot or shutter click. Choose a zone after Start, up to 8."),
							Trigger.Controls.EndPosition,
							TAttribute<TOptional<int32>>::CreateLambda([this]() -> TOptional<int32> { return FMath::Clamp(Trigger.Controls.Position + 1, 3, 8); }),
							TOptional<int32>{8},
							true, &EndSlider,
							[this](int32 Value)
							{
								Trigger.Controls.EndPosition = Value;
								SyncTriggerRanges();
								Trigger.Customize();
							})
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					ParamRow(LOCTEXT("Strength", "Strength"),
						LOCTEXT("ResistanceOrPulseStrengthFrom1", "Resistance or pulse strength from 1 to 8. Start lighter for a long hold. Check repeated pulls for comfort."),
						Trigger.Controls.Strength, TOptional<int32>{1}, TOptional<int32>{8}, true, nullptr,
						[this](int32 Value) { Trigger.Controls.Strength = FMath::Clamp(Value, 1, 8); Trigger.Customize(); })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.Visibility_Lambda([this]()
					{
						return Trigger.Controls.Mode == ESonyPadTriggerMode::Vibration ? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						ParamRow(LOCTEXT("FreqHz", "Freq (Hz)"),
							LOCTEXT("PulsesPerSecondFrom1To", "Pulses per second, from 1 to 255. Try a slow tremor for tension or faster pulses for a running tool."),
							Trigger.Controls.Frequency, TOptional<int32>{1}, TOptional<int32>{255},
							true, nullptr,
							[this](int32 Value) { Trigger.Controls.Frequency = FMath::Clamp(Value, 1, 255); Trigger.Customize(); })
					]
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			.IsEnabled_Lambda([this]() { return Available(ESlot::Left); })
			+ SHorizontalBox::Slot().FillWidth(1.4f).Padding(0, 0, 6, 0)
			[
				ActionButton(LOCTEXT("StartTriggerTest", "Start Trigger Test"), FOnClicked::CreateSP(this, &SSonyGamepadTester::StartTriggerTest), true)
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				ActionButton(LOCTEXT("TurnOff", "Turn Off"), FOnClicked::CreateSP(this, &SSonyGamepadTester::StopTriggerTarget), false)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			TriggerLeaseRow(ESlot::Left, TEXT("L2"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			TriggerLeaseRow(ESlot::Right, TEXT("R2"))
		];

	return PanelCard(Header, Body);
}

TSharedRef<SWidget> SSonyGamepadTester::TriggerLeaseRow(ESlot Side, const TCHAR* Label)
{
	const int32 SlotIndex = static_cast<int32>(Side);
	const int32 TriggerIdx = Side == ESlot::Right ? 1 : 0;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
				.ColorAndOpacity_Lambda([this, SlotIndex]()
				{
					return View.ActiveUntil[SlotIndex] > FPlatformTime::Seconds()
						? FStyleColors::AccentBlue : FStyleColors::Foreground;
				})
				.Text(Text(Label))
			]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this, SlotIndex, TriggerIdx]()
				{
					const double Remaining = View.ActiveUntil[SlotIndex] - FPlatformTime::Seconds();
					FString Base = Remaining > 0.
						? FString::Printf(TEXT("%s (%.1fs)"), *TriggerModeName(View.ActiveTriggerMode[TriggerIdx]), Remaining)
						: FString{LOCTEXT("Off", "Off").ToString()};
					if (View.Caps.bTriggerState && View.Status.bValid)
					{
						const ESonyPadTriggerEffectState FwState = TriggerIdx == 0
							? View.Status.LeftTriggerState : View.Status.RightTriggerState;
						Base += TEXT("  ·  ") + FText::Format(LOCTEXT("FirmwareState", "FW: {0}"),
							FText::FromString(TriggerStateName(FwState))).ToString();
					}
					return Text(Base);
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this, TriggerIdx]()
				{
					const float Travel = TriggerIdx == 0 ? View.Controls.L2 : View.Controls.R2;
					return FText::Format(LOCTEXT("Pull0", "Pull {0}%"),
						FText::FromString(FString::Printf(TEXT("%.0f"), Travel * 100.f)));
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(5.f)
			[
				SNew(SProgressBar)
				.Percent_Lambda([this, SlotIndex, TriggerIdx]() -> TOptional<float>
				{
					const double Remaining = View.ActiveUntil[SlotIndex] - FPlatformTime::Seconds();
					if (Remaining > 0.)
					{
						return FMath::Clamp(static_cast<float>(Remaining / View.TriggerDuration[TriggerIdx]), 0.f, 1.f);
					}
					return FMath::Clamp(TriggerIdx == 0 ? View.Controls.L2 : View.Controls.R2, 0.f, 1.f);
				})
				.FillColorAndOpacity_Lambda([this, SlotIndex]()
				{
					return View.ActiveUntil[SlotIndex] > FPlatformTime::Seconds()
						? FStyleColors::Primary : FStyleColors::Hover;
				})
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::LightPanel()
{
	auto Header = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("LightBarRGB", "Light Bar (RGB)"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this]()
			{
				const double Remaining = View.ActiveUntil[static_cast<int32>(ESlot::Light)] - FPlatformTime::Seconds();
				const FColor Color = SelectedLightColor();
				const FString Hex = FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B);
				return Remaining > 0. ? Text(FString::Printf(TEXT("%s  ·  %.1fs"), *Hex, Remaining)) : Text(Hex);
			})
		];

	auto Body = SNew(SVerticalBox)
		.IsEnabled_Lambda([this]() { return Available(ESlot::Light); })
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.InputOutline")))
			.Padding(1)
			[
				SNew(SBox).HeightOverride(16.f)
				[
					SNew(SBorder)
					.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.BorderBackgroundColor_Lambda([this]() { return FSlateColor{FLinearColor{SelectedLightColor()}}; })
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.Padding(FMargin{8, 4})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[RgbRow(TEXT("R"), LightR, FStyleColors::AccentRed)]
				+ SVerticalBox::Slot().AutoHeight()[RgbRow(TEXT("G"), LightG, FStyleColors::AccentGreen)]
				+ SVerticalBox::Slot().AutoHeight()[RgbRow(TEXT("B"), LightB, FStyleColors::AccentBlue)]
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.4f).Padding(0, 0, 6, 0)
			[
				ActionButton(LOCTEXT("ApplyLight3s", "Apply Light (3s)"), FOnClicked::CreateLambda([this]() { return ApplyLight(false); }), true)
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				ActionButton(LOCTEXT("ResetLight", "Reset Light"), FOnClicked::CreateLambda([this]()
				{
					Error.Reset();
					Notice.Reset();
					Diagnostics().StopSlot(ESlot::Light);
					return FReply::Handled();
				}), false)
			]
		];

	return PanelCard(Header, Body);
}

TSharedRef<SWidget> SSonyGamepadTester::RgbRow(const TCHAR* Name, int32& Channel, FSlateColor Accent)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 2, 8, 2)
		[
			SNew(SBox).WidthOverride(16.f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
				.ColorAndOpacity(Accent)
				.Text(Text(Name))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 2, 8, 2)
		[
			SNew(SSlider)
			.IsFocusable(false)
			.MinValue(0.f)
			.MaxValue(255.f)
			.StepSize(1.f)
			.SliderBarColor(Accent)
			.Value_Lambda([&Channel]() { return static_cast<float>(Channel); })
			.OnValueChanged_Lambda([this, &Channel](float NewVal)
			{
				const int32 Rounded = FMath::Clamp(FMath::RoundToInt(NewVal), 0, 255);
				if (Rounded != Channel)
				{
					Channel = Rounded;
					if (View.ActiveUntil[static_cast<int32>(ESlot::Light)] > FPlatformTime::Seconds())
					{
						(void)ApplyLight(true);
					}
				}
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 2)
		[
			SNew(SBox).WidthOverride(52.f)
			[
				SNew(SSpinBox<int32>)
				.MinValue(0)
				.MaxValue(255)
				.Delta(1)
				.Value_Lambda([&Channel]() { return Channel; })
				.OnValueChanged_Lambda([this, &Channel](int32 NewVal)
				{
					Channel = FMath::Clamp(NewVal, 0, 255);
					if (View.ActiveUntil[static_cast<int32>(ESlot::Light)] > FPlatformTime::Seconds())
					{
						(void)ApplyLight(true);
					}
				})
			]
		];
}

TSharedRef<SWidget> SSonyGamepadTester::SpeakerPanel()
{
	auto Body = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			ParamRow(LOCTEXT("Level", "Level %"), LOCTEXT("TestSignalAmplitudeStartLowAnd", "Test signal amplitude. Start low and increase if needed."),
				SpeakerLevelPct, TOptional<int32>{1}, TOptional<int32>{50},
				TAttribute<bool>::CreateLambda([this]() { return Available(ESlot::Speaker) && !IsSlotActive(ESlot::Speaker); }),
				nullptr, [this](int32 Value) { SpeakerLevelPct = FMath::Clamp(Value, 1, 50); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton")))
				.HAlign(HAlign_Center)
				.IsFocusable(false)
				.IsEnabled_Lambda([this]() { return Available(ESlot::Speaker) && !IsSlotActive(ESlot::Speaker); })
				.OnClicked_Lambda([this]()
				{
					Notice.Reset();
					return HandleResult(Diagnostics().TestSpeaker(SpeakerLevelPct / 100.f));
				})
				.Text(LOCTEXT("TestSpeaker", "Test Speaker"))
			]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.IsFocusable(false)
				.IsEnabled_Lambda([this]()
				{
					return Available(ESlot::Speaker) && Available(ESlot::Haptics) && !IsSlotActive(ESlot::TestRumble) &&
						!IsSlotActive(ESlot::Speaker) && !IsSlotActive(ESlot::Haptics);
				})
				.ToolTipText(LOCTEXT("PlayOneSpeakerSweepAndLoop", "Play one speaker sweep and loop the left and right grip pulses until you click Stop Grips."))
				.OnClicked_Lambda([this]()
				{
					Notice.Reset();
					const auto GripResult = Diagnostics().TestHaptics(HapticAmpPct / 100.f, static_cast<float>(HapticFreqHz));
					if (GripResult != ESonyPadResult::Pending)
					{
						return HandleResult(GripResult);
					}
					const auto SpeakerResult = Diagnostics().TestSpeaker(SpeakerLevelPct / 100.f);
					if (SpeakerResult != ESonyPadResult::Pending)
					{
						Diagnostics().StopSlot(ESlot::Haptics);
					}
					return HandleResult(SpeakerResult);
				})
				.Text(LOCTEXT("SpeakerGrips", "Speaker + Grips"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.IsFocusable(false)
				.IsEnabled_Lambda([this]() { return IsSlotActive(ESlot::Speaker); })
				.OnClicked_Lambda([this]()
				{
					Notice.Reset();
					Error.Reset();
					Diagnostics().StopSlot(ESlot::Speaker);
					return FReply::Handled();
				})
				.Text(LOCTEXT("StopSpeaker", "Stop Speaker"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.Text_Lambda([this]()
			{
				if (View.Caps.bSpeaker)
				{
					return View.Caps.bWaveformHaptics
						? LOCTEXT("SpeakerGripsPlaysAOneSecond", "Speaker + Grips plays a one-second sweep. Grip pulses continue until you click Stop Grips.")
						: LOCTEXT("PlaysAOneSecondSweepThrough", "Plays a one-second sweep through the selected controller’s built-in speaker.");
				}
				if (!View.Selected)
				{
					return LOCTEXT("SelectAControllerToCheckIts", "Select a controller to check its speaker.");
				}
				if (View.Status.bValid && View.Status.HeadsetState != ESonyPadHeadsetType::None)
				{
					return LOCTEXT("UnplugTheHeadsetToTestThe", "Unplug the headset to test the built-in speaker.");
				}
				return LOCTEXT("RequiresWritableHIDAndASupported", "Requires writable HID and a supported Bluetooth audio report or active USB audio device.");
			})
		];
	return PanelCard(SectionTitle(LOCTEXT("ControllerSpeaker", "Controller Speaker")), Body);
}

FText SSonyGamepadTester::GripStatus() const
{
	if (!View.Selected)
	{
		return LOCTEXT("SelectAControllerToCheckAvailable", "Select a controller to check available vibration outputs.");
	}
	if (View.Caps.Model == ESonyPadModel::DualShock4)
	{
		return LOCTEXT("GripWaveformsRequireADualSenseOr", "Grip waveforms require a DualSense or DualSense Edge.");
	}
	if (!View.Caps.bWaveformHaptics && !FParse::Param(FCommandLine::Get(), TEXT("SonyPadEnableHaptics")))
	{
		return LOCTEXT("RestartTheEditorWithSonyPadEnableHapticsTo", "Restart the editor with -SonyPadEnableHaptics to enable grip playback.");
	}
	const auto* Device = View.Devices.FindByPredicate([this](const FDebugDevice& Pad) { return Pad.Id == View.Selected; });
	if (!Device || Device->Transport == LOCTEXT("Unknown", "Unknown").ToString())
	{
		return LOCTEXT("ConnectADualSenseOrDualSenseEdge", "Connect a DualSense or DualSense Edge over Bluetooth or USB to test grips.");
	}
	if (Device->Transport == TEXT("Bluetooth"))
	{
		return View.Caps.bWaveformHaptics
			? LOCTEXT("BluetoothGripsUse3KHzStereo", "Bluetooth grips use 3 kHz stereo PCM. Stop Grips to switch to rumble.")
			: LOCTEXT("BluetoothGripsRequireALiveWritable", "Bluetooth grips require a live, writable HID connection with report 0x32.");
	}
	return View.Caps.bWaveformHaptics
		? LOCTEXT("USBGripsUse48KHzStereo", "USB grips use 48 kHz stereo PCM. Stop Grips to switch to rumble.")
		: LOCTEXT("USBGripsRequireAMappedHaptic", "USB grips require a mapped haptic endpoint and stock GameInput haptics disabled.");
}

TSharedRef<SWidget> SSonyGamepadTester::HapticsPanel()
{
	auto Header = SectionTitle(LOCTEXT("RumbleGripHaptics", "Rumble & Grip Haptics"));

	auto UpdateRumbleLive = [this]()
	{
		if (IsSlotActive(ESlot::TestRumble))
		{
			(void)HandleResult(Diagnostics().TestRumble(RumbleLowPct / 100.f, RumbleHighPct / 100.f));
		}
	};
	auto UpdateHapticsLive = [this]()
	{
		if (IsSlotActive(ESlot::Haptics))
		{
			(void)HandleResult(Diagnostics().TestHaptics(HapticAmpPct / 100.f, static_cast<float>(HapticFreqHz)));
		}
	};

	auto Body = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.Padding(FMargin{8, 4})
			.IsEnabled_Lambda([this]() { return Available(ESlot::TestRumble); })
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					ParamRow(LOCTEXT("LowMotor", "Low Motor %"),
						LOCTEXT("LowFrequencyLeftLargeRumbleMotor", "Low-frequency (left/large) rumble motor intensity (0–100%). Updates live while running."),
						RumbleLowPct, TOptional<int32>{0}, TOptional<int32>{100}, true, nullptr,
						[this, UpdateRumbleLive](int32 Value)
						{
							RumbleLowPct = FMath::Clamp(Value, 0, 100);
							UpdateRumbleLive();
						})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					ParamRow(LOCTEXT("HighMotor", "High Motor %"),
						LOCTEXT("HighFrequencyRightSmallRumbleMotor", "High-frequency (right/small) rumble motor intensity (0–100%). Updates live while running."),
						RumbleHighPct, TOptional<int32>{0}, TOptional<int32>{100}, true, nullptr,
						[this, UpdateRumbleLive](int32 Value)
						{
							RumbleHighPct = FMath::Clamp(Value, 0, 100);
							UpdateRumbleLive();
						})
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.4f).Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton")))
				.IsFocusable(false)
				.ContentPadding(FMargin{10, 4})
				.HAlign(HAlign_Center)
				.IsEnabled_Lambda([this]()
				{
					return Available(ESlot::TestRumble) && (RumbleLowPct > 0 || RumbleHighPct > 0) &&
						!IsSlotActive(ESlot::Haptics);
				})
				.ToolTipText(LOCTEXT("StartContinuousRumbleUsingTheLow", "Start continuous rumble using the Low and High motor intensities above. Click Stop Rumble when done."))
				.OnClicked_Lambda([this]()
				{
					Notice.Reset();
					return HandleResult(Diagnostics().TestRumble(RumbleLowPct / 100.f, RumbleHighPct / 100.f));
				})
				.Text_Lambda([this]()
				{
					return IsSlotActive(ESlot::TestRumble) ? LOCTEXT("RumbleRunning", "Rumble Running") : LOCTEXT("StartRumble", "Start Rumble");
				})
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
				.IsFocusable(false)
				.ContentPadding(FMargin{10, 4})
				.HAlign(HAlign_Center)
				.IsEnabled_Lambda([this]() { return IsSlotActive(ESlot::TestRumble); })
				.ToolTipText(LOCTEXT("StopTheActiveRumbleTest", "Stop the active rumble test."))
				.OnClicked_Lambda([this]()
				{
					Error.Reset();
					Notice.Reset();
					Diagnostics().StopSlot(ESlot::TestRumble);
					return FReply::Handled();
				})
				.Text(LOCTEXT("StopRumble", "Stop Rumble"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.Padding(FMargin{8, 4})
			.IsEnabled_Lambda([this]() { return Available(ESlot::Haptics); })
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					ParamRow(LOCTEXT("GripAmp", "Grip Amp %"),
						LOCTEXT("PeakAmplitudeForDualSenseLeftRight", "Peak amplitude for DualSense left/right grip waveform pulses (5–100%)."),
						HapticAmpPct, TOptional<int32>{5}, TOptional<int32>{100}, true, nullptr,
						[this](int32 Value) { HapticAmpPct = FMath::Clamp(Value, 5, 100); },
						UpdateHapticsLive)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					ParamRow(LOCTEXT("GripFreqHz", "Grip Freq Hz"),
						LOCTEXT("CarrierFrequencyForDualSenseGripWaveform", "Carrier frequency for DualSense grip waveform pulses (40–300 Hz)."),
						HapticFreqHz, TOptional<int32>{40}, TOptional<int32>{300}, true, nullptr,
						[this](int32 Value) { HapticFreqHz = FMath::Clamp(Value, 40, 300); },
						UpdateHapticsLive)
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.4f).Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton")))
				.IsFocusable(false)
				.ContentPadding(FMargin{10, 4})
				.HAlign(HAlign_Center)
				.IsEnabled_Lambda([this]() { return Available(ESlot::Haptics) && !IsSlotActive(ESlot::TestRumble); })
				.ToolTipText_Lambda([this]()
				{
					return Available(ESlot::Haptics)
						? LOCTEXT("LoopLeftThenRightGripPulses", "Loop left then right grip pulses until Stop Grips is clicked. You can play the speaker at the same time.")
						: GripStatus();
				})
				.OnClicked_Lambda([this]()
				{
					Notice.Reset();
					return HandleResult(Diagnostics().TestHaptics(HapticAmpPct / 100.f, static_cast<float>(HapticFreqHz)));
				})
				.Text_Lambda([this]()
				{
					return IsSlotActive(ESlot::Haptics) ? LOCTEXT("GripsRunning", "Grips Running") : LOCTEXT("StartGripsLR", "Start Grips L → R");
				})
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
				.IsFocusable(false)
				.ContentPadding(FMargin{10, 4})
				.HAlign(HAlign_Center)
				.IsEnabled_Lambda([this]() { return IsSlotActive(ESlot::Haptics); })
				.ToolTipText(LOCTEXT("StopTheLoopingGripWaveformTest", "Stop the looping grip waveform test."))
				.OnClicked_Lambda([this]()
				{
					Error.Reset();
					Notice.Reset();
					Diagnostics().StopSlot(ESlot::Haptics);
					return FReply::Handled();
				})
				.Text(LOCTEXT("StopGrips", "Stop Grips"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text_Lambda([this]() { return GripStatus(); })
		];

	return PanelCard(Header, Body);
}

TSharedRef<SWidget> SSonyGamepadTester::HardwareWorkspace()
{
	auto Header = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SectionTitle(LOCTEXT("HardwareDetailsReportDiagnostics", "Hardware Details & Report Diagnostics"))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			ActionButton(LOCTEXT("CopyDiagnostics", "Copy Diagnostics"), FOnClicked::CreateLambda([this]()
			{
				const FString Payload = FString::Printf(TEXT("%s\n%s"), *View.Service,
					View.Selected ? *View.Hardware : *LOCTEXT("NoControllerSelectedLabel", "No controller selected.").ToString());
				FPlatformApplicationMisc::ClipboardCopy(*Payload);
				Error.Reset();
				Notice = LOCTEXT("HardwareDiagnosticsCopiedToClipboard", "Hardware diagnostics copied to clipboard.").ToString();
				return FReply::Handled();
			}), true)
		];

	auto Body = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.Padding(FMargin{10, 6})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("ControllerModel", "Controller Model"), TAttribute<FText>::CreateLambda([this]()
					{
						return Text(View.Selected ? ModelName(View.Caps.Model) : LOCTEXT("NoneSelected", "None selected").ToString());
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("Transport", "Transport"), TAttribute<FText>::CreateLambda([this]()
					{
						for (const FDebugDevice& Device : View.Devices)
						{
							if (Device.Id == View.Selected)
							{
								return Text(Device.Transport);
							}
						}
						return Text(TEXT("--"));
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("GameInputService", "GameInput Service"), TAttribute<FText>::CreateLambda([this]()
					{
						return Text(View.Service.IsEmpty() ? LOCTEXT("WaitingForGameInput", "Waiting for GameInput").ToString() : View.Service);
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("GameplayInput", "Gameplay Input"), TAttribute<FText>::CreateLambda([this]()
					{
						if (!View.bGameplayEnabled)
						{
							return LOCTEXT("PreviewOnlyEnableWindowsProcessGamepad", "Preview only. Enable Windows Process Gamepad for gameplay.");
						}
						return Text(!View.Selected ? TEXT("--") : View.Caps.GameInputVersion ? TEXT("GameInput") :
							View.Controls.bReady ? LOCTEXT("DirectHID", "Direct HID").ToString() : LOCTEXT("WaitingForHIDReports", "Waiting for HID reports").ToString());
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("MotionSensors", "Motion Sensors"), TAttribute<FText>::CreateLambda([this]()
					{
						if (!View.Selected)
						{
							return Text(TEXT("--"));
						}
						return FText::Format(LOCTEXT("Gyro0Accel1", "Gyro: {0}  ·  Accel: {1}"),
							View.bGyroLive ? LOCTEXT("Live", "Live") : (View.Caps.bGyroscope ? LOCTEXT("Waiting", "Waiting") : LOCTEXT("Unavailable", "Unavailable")),
							View.bAccelLive ? LOCTEXT("Live", "Live") : (View.Caps.bAccelerometer ? LOCTEXT("Waiting", "Waiting") : LOCTEXT("Unavailable", "Unavailable")));
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("TouchSurface", "Touch Surface"), TAttribute<FText>::CreateLambda([this]()
					{
						if (!View.Selected)
						{
							return Text(TEXT("--"));
						}
						const FString ClickState = View.Caps.bTouchClick ? LOCTEXT("Available", "Available").ToString()
							: View.bPhysicalClick ? LOCTEXT("PreviewOnlyReservedByUEMapping", "Preview only (reserved by UE mapping)").ToString() : LOCTEXT("Unavailable", "Unavailable").ToString();
						return FText::Format(LOCTEXT("MaxContacts01X2", "Max contacts: {0} ({1}x{2})  ·  Touch pad button: {3}"),
							View.Caps.TouchContacts, View.Caps.TouchPadResolution.X, View.Caps.TouchPadResolution.Y,
							FText::FromString(ClickState));
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("BatteryPower", "Battery & Power"), TAttribute<FText>::CreateLambda([this]()
					{
						return Text(View.Selected ? BatterySummary(View.Status) : FString{TEXT("--")});
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("AudioJackMic", "Audio Jack & Mic"), TAttribute<FText>::CreateLambda([this]()
					{
						if (!View.Selected)
						{
							return Text(TEXT("--"));
						}
						if (!View.Status.bValid)
						{
							return LOCTEXT("Unavailable", "Unavailable");
						}
						return View.Caps.Model == ESonyPadModel::DualShock4
							? Text(HeadsetName(View.Status.HeadsetState))
							: FText::Format(LOCTEXT("Value0Mic1", "{0}  ·  Mic: {1}"),
								FText::FromString(HeadsetName(View.Status.HeadsetState)),
								View.Status.bMicMuted ? LOCTEXT("Muted", "Muted") : LOCTEXT("Active", "Active"));
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("TriggerFirmware", "Trigger Firmware"), TAttribute<FText>::CreateLambda([this]()
					{
						if (!View.Selected)
						{
							return Text(TEXT("--"));
						}
						return View.Caps.bTriggerState && View.Status.bValid
							? Text(FString::Printf(TEXT("L2: %s  ·  R2: %s"),
								*TriggerStateName(View.Status.LeftTriggerState),
								*TriggerStateName(View.Status.RightTriggerState)))
							: LOCTEXT("Unavailable", "Unavailable");
					}))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					InfoRow(LOCTEXT("Outputs", "Outputs"), TAttribute<FText>::CreateLambda([this]()
					{
						if (!View.Selected)
						{
							return Text(TEXT("--"));
						}
						return FText::Format(LOCTEXT("Light0Triggers1Rumble2", "Light: {0}  ·  Triggers: {1}  ·  Rumble: {2}  ·  Grips: {3}  ·  Speaker: {4}"),
							View.Caps.bLightBar ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No"),
							View.Caps.bAdaptiveTriggers ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No"),
							View.bRumble ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No"), View.Caps.bWaveformHaptics ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No"),
							View.Caps.bSpeaker ? LOCTEXT("Yes", "Yes") : LOCTEXT("No", "No"));
					}))
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
			.ColorAndOpacity(FStyleColors::ForegroundHeader)
			.Text(LOCTEXT("RawDeviceReport", "Raw Device Report"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush(TEXT("Brushes.Recessed")))
			.Padding(FMargin{10, 8})
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Text_Lambda([this]()
				{
					return Text(View.Selected ? View.Hardware : LOCTEXT("SelectAConnectedDeviceToInspect", "Select a connected device to inspect its HID / GameInput reports.").ToString());
				})
			]
		];

	return SNew(SScrollBox)
		+ SScrollBox::Slot()
		[
			PanelCard(Header, Body)
		];
}

TSharedRef<SWidget> SSonyGamepadTester::InfoRow(const FText& Label, TAttribute<FText> Value)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 3, 12, 3)
		[
			SNew(SBox).WidthOverride(148.f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 8))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Text(Label)
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 3)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"), 8))
			.ColorAndOpacity(FStyleColors::ForegroundHover)
			.Text(MoveTemp(Value))
		];
}

TSharedRef<SWidget> SSonyGamepadTester::ParamRow(const FText& Label, const FText& Tooltip, int32& Value,
	TAttribute<TOptional<int32>> MinAttr, TAttribute<TOptional<int32>> MaxAttr, TAttribute<bool> EnabledAttr,
	TSharedPtr<SSlider>* OutSlider, TFunction<void(int32)> OnChanged, TFunction<void()> OnCommit)
{
	TSharedRef<SSlider> Slider = SNew(SSlider)
		.IsFocusable(false)
		.MinValue(static_cast<float>(MinAttr.Get().Get(0)))
		.MaxValue(static_cast<float>(MaxAttr.Get().Get(1)))
		.StepSize(1.f)
		.SliderBarColor(FStyleColors::Primary)
		.Value_Lambda([&Value]() { return static_cast<float>(Value); })
		.OnValueChanged_Lambda([OnChanged](float NewVal)
		{
			OnChanged(FMath::RoundToInt(NewVal));
		})
		.OnMouseCaptureEnd_Lambda([OnCommit]()
		{
			if (OnCommit)
			{
				OnCommit();
			}
		});
	if (OutSlider)
	{
		*OutSlider = Slider;
	}

	return SNew(SHorizontalBox)
		.IsEnabled(MoveTemp(EnabledAttr))
		.ToolTipText(Tooltip)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 2, 8, 2)
		[
			SNew(SBox).WidthOverride(88.f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 8))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Text(Label)
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 2, 8, 2)
		[
			Slider
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 2)
		[
			SNew(SBox).WidthOverride(52.f)
			[
				SNew(SSpinBox<int32>)
				.MinValue(MinAttr)
				.MaxValue(MaxAttr)
				.MinSliderValue(MinAttr)
				.MaxSliderValue(MaxAttr)
				.Delta(1)
				.Value_Lambda([&Value]() { return Value; })
				.OnValueChanged_Lambda([OnChanged = MoveTemp(OnChanged)](int32 NewVal) { OnChanged(NewVal); })
				.OnValueCommitted_Lambda([OnCommit = MoveTemp(OnCommit)](int32, ETextCommit::Type)
				{
					if (OnCommit)
					{
						OnCommit();
					}
				})
			]
		];
}

void SSonyGamepadTester::SyncTriggerRanges()
{
	auto& Effect = Trigger.Controls;
	const bool bWeapon = Effect.Mode == ESonyPadTriggerMode::Weapon;
	const int32 MinStart = bWeapon ? 2 : 0;
	const int32 MaxStart = bWeapon ? 7 : 9;
	Effect.Position = FMath::Clamp(Effect.Position, MinStart, MaxStart);
	const int32 MinEnd = FMath::Clamp(Effect.Position + 1, 3, 8);
	Effect.EndPosition = FMath::Clamp(Effect.EndPosition, MinEnd, 8);
	if (StartSlider)
	{
		StartSlider->SetMinAndMaxValues(static_cast<float>(MinStart), static_cast<float>(MaxStart));
	}
	if (EndSlider)
	{
		EndSlider->SetMinAndMaxValues(static_cast<float>(MinEnd), 8.f);
	}
}

FColor SSonyGamepadTester::SelectedLightColor() const
{
	return FColor{static_cast<uint8>(FMath::Clamp(LightR, 0, 255)),
		static_cast<uint8>(FMath::Clamp(LightG, 0, 255)),
		static_cast<uint8>(FMath::Clamp(LightB, 0, 255)), 255};
}

bool SSonyGamepadTester::Available(ESlot Slot) const
{
	if (!View.Selected || bPaused || !bFocused)
	{
		return false;
	}
	switch (Slot)
	{
	case ESlot::Left:
	case ESlot::Right: return View.Caps.bAdaptiveTriggers;
	case ESlot::Light: return View.Caps.bLightBar;
	case ESlot::Haptics: return View.Caps.bWaveformHaptics;
	case ESlot::Speaker: return View.Caps.bSpeaker;
	case ESlot::TestRumble: return View.bRumble;
	default: return false;
	}
}

bool SSonyGamepadTester::IsSlotActive(ESlot Slot) const
{
	return Slot < ESlot::Count && View.ActiveUntil[static_cast<int32>(Slot)] > FPlatformTime::Seconds();
}

bool SSonyGamepadTester::HasActiveTests() const
{
	const double Now = FPlatformTime::Seconds();
	for (double Until : View.ActiveUntil)
	{
		if (Until > Now)
		{
			return true;
		}
	}
	return false;
}

FReply SSonyGamepadTester::ApplyLight(bool bFromSlider)
{
	if (!Available(ESlot::Light))
	{
		return FReply::Handled();
	}
	if (!bFromSlider)
	{
		Notice.Reset();
	}
	return Send(ESlot::Light, SelectedLightColor(), FSonyPadTriggerEffect{});
}

FReply SSonyGamepadTester::StartTriggerTest()
{
	if (!Available(ESlot::Left)) { return FReply::Handled(); }
	Notice.Reset();
	FSonyPadTriggerEffect Left, Right;
	if (!Trigger.Settings.Resolve(Left, Right))
	{
		Error = LOCTEXT("CheckTheTriggerSettingsAndDuration", "Check the trigger settings and duration.").ToString();
		return FReply::Handled();
	}
	return HandleResult(Diagnostics().TestTriggers(Left, Right, Trigger.Settings.Duration, Trigger.Settings.Target));
}

FReply SSonyGamepadTester::StopTriggerTarget()
{
	Error.Reset();
	Notice.Reset();
	if (Trigger.Settings.Target == ESonyPadTriggerTarget::Both)
	{
		return HandleResult(Diagnostics().TestTriggers({}, {}));
	}
	Diagnostics().StopSlot(Trigger.Settings.Target == ESonyPadTriggerTarget::Left ? ESlot::Left : ESlot::Right);
	return FReply::Handled();
}

FReply SSonyGamepadTester::HandleResult(ESonyPadResult Result)
{
	switch (Result)
	{
	case ESonyPadResult::Success:
	case ESonyPadResult::Pending: Error.Reset(); break;
	case ESonyPadResult::Busy: Error = LOCTEXT("LetTheCurrentVibrationFinishOr", "Let the current vibration finish or stop it first.").ToString(); break;
	case ESonyPadResult::DeviceError: Error = LOCTEXT("TheDeviceRejectedThisOutputCheck", "The device rejected this output. Check its transport and firmware.").ToString(); break;
	case ESonyPadResult::Unsupported: Error = LOCTEXT("ThisDeviceDoesNotExposeThat", "This device does not expose that output.").ToString(); break;
	default: Error = LOCTEXT("PreviewUnavailableCheckTheConnectionAnd", "Preview unavailable. Check the connection and select the pad again.").ToString(); break;
	}
	return FReply::Handled();
}

FReply SSonyGamepadTester::Send(ESlot Slot, FColor Color, FSonyPadTriggerEffect Effect)
{
	if (!Available(Slot))
	{
		return FReply::Handled();
	}
	return HandleResult(Diagnostics().Test(Slot, Color, Effect));
}

EActiveTimerReturnType SSonyGamepadTester::Redraw(double, float)
{
	// An interrupted spin-box drag can lose capture without OnEndSliderMovement.
	if ((Mix.InGesture() || Feedback.InGesture()) && !FSlateApplication::Get().HasAnyMouseCaptor())
	{
		Mix.EndGesture();
		Feedback.EndGesture();
	}
	if (bFocused && !bPaused && !bBrowserPreview)
	{
		if (Workspace == EWorkspace::Simple && Quick.Playing())
		{
			const bool bController = Quick.OnController();
			Quick.Tick(View, Feedback, FPlatformTime::Seconds());
			if (bController && !Quick.Playing() && View.Selected)
			{
				Notice = Quick.Page == EQuickPage::Triggers ? FString{LOCTEXT("TriggerPreviewFinished", "Trigger preview finished.").ToString()} : View.Result;
			}
		}
		if (Workspace == EWorkspace::Feedback)
		{
			SyncCueRows();
			if (Feedback.bVisual) { Feedback.TickVisual(FPlatformTime::Seconds()); }
			if (Feedback.PreviewingCue()) { Feedback.SyncControllerCue(View.bFeedbackActive, View.FeedbackSeconds); }
			else if (View.bFeedbackActive && !Feedback.bScrubbing) { Feedback.SetCursor(View.FeedbackSeconds); }
			Feedback.Plot.CursorMs = (Feedback.Cursor - Feedback.PlotStart) * 1000.f;
		}
		if (Workspace == EWorkspace::Mixer && Mix.Running())
		{
			// Slate supplies the frame delta, even though this timer runs at most 30 times per second.
			const double Now = FPlatformTime::Seconds();
			Mix.Tick(Now - LastMixTime);
			LastMixTime = Now;
		}
		if (View.Selected != LastSelectedId)
		{
			if (Mix.Hardware() && Mix.Paused()) { Mix.Stop(); }
			LastSelectedId = View.Selected;
			History.Reset();
		}
		if (View.Selected)
		{
			History.Push(View);
		}
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	return EActiveTimerReturnType::Continue;
}

FText SSonyGamepadTester::Hint() const
{
	if (bPaused)
	{
		return LOCTEXT("StopPlayOrSimulateToResume", "Stop Play or Simulate to resume. Gameplay owns the controller while playing.");
	}
	if (!bFocused)
	{
		return LOCTEXT("BringTheTesterBackToThe", "Bring the tester back to the foreground to resume. All test effects are off.");
	}
	if (Workspace == EWorkspace::Simple) { return FText::GetEmpty(); }
	if (View.Devices.IsEmpty())
	{
		if (Workspace != EWorkspace::Inputs && Workspace != EWorkspace::Hardware)
		{
			return FText::GetEmpty();
		}
		return LOCTEXT("ConnectASupportedWirelessControllerTry", "Connect a supported wireless controller. Try USB first and close remappers that hide the pad.");
	}
	if (!View.Selected)
	{
		return LOCTEXT("SelectAControllerAboveTouchIts", "Select a controller above. Touch its pad to confirm the selection before sending an effect.");
	}
	if (!View.bGameplayEnabled)
	{
		return LOCTEXT("HardwarePreviewOnlyWindowsProcessGamepad", "Hardware preview only. Windows Process Gamepad is off in Game Input Plugin Settings.");
	}
	if (!View.Caps.GameInputVersion && !View.Controls.bReady)
	{
		return LOCTEXT("WaitingForControllerInputOverHID", "Waiting for controller input over HID.");
	}
	return FText::GetEmpty();
}

FText SSonyGamepadTester::OutputStatus() const
{
	if (bBrowserPreview) { return LOCTEXT("PlayingAContentBrowserPreviewUse", "Playing a Content Browser preview. Use Stop All Tests to return to editing."); }
	if (!Error.IsEmpty())
	{
		return Text(Error);
	}
	if (Workspace == EWorkspace::Simple) { return QuickStatus(); }
	if (Workspace == EWorkspace::Feedback) { return FeedbackStatus(); }
	if (Workspace == EWorkspace::Mixer && !Mix.Message.IsEmpty() && !Mix.Running())
	{
		return Text(Mix.Message);
	}
	const double Now = FPlatformTime::Seconds();
	FString Active;
	const FText Names[]{LOCTEXT("Light", "Light"), INVTEXT("L2"), INVTEXT("R2"),
		LOCTEXT("Grips", "Grips"), LOCTEXT("Speaker", "Speaker"), LOCTEXT("Rumble", "Rumble")};
	static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(ESlot::Count));
	for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
	{
		const double Remaining = View.ActiveUntil[I] - Now;
		if (Remaining > 0.)
		{
			if (!Active.IsEmpty()) { Active += TEXT("   "); }
			Active += View.bSlotContinuous[I]
				? FText::Format(LOCTEXT("RunningOutput", "{0} (running)"), Names[I]).ToString()
				: FString::Printf(TEXT("%s %.1fs"), *Names[I].ToString(), Remaining);
		}
	}
	if (!Active.IsEmpty())
	{
		return FText::Format(LOCTEXT("ActiveOutputs", "Active: {0}"), FText::FromString(Active));
	}
	if (!Notice.IsEmpty())
	{
		return Text(Notice);
	}
	if (Workspace == EWorkspace::Mixer && (!Mix.Hardware() || View.Result.IsEmpty()))
	{
		if (bTimeline)
		{
			if (Mix.HasLockedLayers(true)) { return LOCTEXT("SelectionIncludesLockedGripsUseThe", "Selection includes locked grips. Use the padlock to unlock a row. Ctrl+L toggles the group."); }
			return Mix.SelectionCount() > 1
				? LOCTEXT("DragAHandleToReorderThe", "Drag a handle to reorder the group. Drag a clip to move it in time. Ctrl+L toggles the group lock.")
				: LOCTEXT("F2RenamesAGripDragA", "F2 renames a grip. Drag a handle to reorder. Ctrl-click toggles grips. Shift+drag the ruler to loop.");
		}
		return Mix.Speaker.Enabled() ? LOCTEXT("UsePlaySynchronizedMixInBlueprint", "Use Play Synchronized Mix in Blueprint for grips and speaker.")
			: LOCTEXT("UsePlayHapticMixInBlueprint", "Use Play Haptic Mix in Blueprint for grips only.");
	}
	if (View.Result.IsEmpty() && Workspace == EWorkspace::Grips)
	{
		return Grip.Mono.IsEmpty() ? LOCTEXT("InBlueprintUsePlayGripLayer", "In Blueprint, use Play Grip Layer to loop or mix effects. Play Grip Effect plays once.")
			: LOCTEXT("UsePlaySynchronizedEffectForBoth", "Use Play Synchronized Effect for both tracks or Play Grip Layer to loop or mix just the grips.");
	}
	if (View.Result.IsEmpty() && Workspace == EWorkspace::Outputs)
	{
		return Available(ESlot::Left) ? LOCTEXT("StartTriggerTestAppliesBothSides", "Start Trigger Test applies both sides together in Split mode.")
			: LOCTEXT("EditAndSaveTriggersOfflineSelect", "Edit and save triggers offline. Select a DualSense or DualSense Edge for hardware preview.");
	}
	return Text(View.Result.IsEmpty() ? LOCTEXT("OutputsIdle", "Outputs idle.").ToString() : View.Result);
}

void SSonyGamepadTester::Refresh(bool bPlaying, bool bVisible)
{
	bPaused = bPlaying;
	bFocused = bVisible;
	if (bPaused || !bFocused)
	{
		Mix.Stop();
		Feedback.StopVisual();
		Quick.ClearPlayback();
		History.Reset();
	}
	bool bChanged = ListedIds.Num() != View.Devices.Num();
	for (int32 I = 0; !bChanged && I < ListedIds.Num(); ++I)
	{
		bChanged = ListedIds[I] != View.Devices[I].Id;
	}
	if (bChanged)
	{
		Error.Reset();
		Notice.Reset();
		RebuildDevices();
	}
}

void SSonyGamepadTester::RebuildDevices()
{
	DeviceList->ClearChildren();
	ListedIds.Reset();
	if (View.Devices.IsEmpty())
	{
		DeviceList->AddSlot()
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 9))
			.ColorAndOpacity(FStyleColors::Foreground)
			.Text(LOCTEXT("NoSupportedControllersDetected", "No supported controllers detected"))
		];
		return;
	}
	for (const auto& Device : View.Devices)
	{
		const int32 Id = Device.Id;
		ListedIds.Add(Id);
		const FString Name = FString::Printf(TEXT("#%d  %s (%s)"), Id, ShortModelName(Device.Model), *Device.Transport);
		DeviceList->AddSlot()
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::GetWidgetStyle<FButtonStyle>(TEXT("Button")))
			.IsFocusable(false)
			.ContentPadding(FMargin{10, 4})
			.Text(Text(Name))
			.ButtonColorAndOpacity_Lambda([this, Id]()
			{
				return View.Selected == Id ? FSlateColor{FStyleColors::Primary} : FSlateColor{FLinearColor::White};
			})
			.OnClicked_Lambda([this, Id]()
			{
				Error.Reset();
				Notice.Reset();
				History.Reset();
				if (Workspace == EWorkspace::Simple) { StopQuickPreview(); }
				Diagnostics().Select(Id);
				return FReply::Handled();
			})
		];
	}
}
}

#undef LOCTEXT_NAMESPACE
