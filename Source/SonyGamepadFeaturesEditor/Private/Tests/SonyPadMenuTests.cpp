#if WITH_DEV_AUTOMATION_TESTS

#include "Audio.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Children.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SonyGamepadTester.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadHapticDraft.h"
#include "SonyPadMixerPreview.h"
#include "SonyPadQuickPreview.h"
#include "Templates/SharedPointer.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SWidget.h"

namespace SonyPad
{
namespace
{
[[nodiscard]] TSharedPtr<SWidget> FindTaggedWidget(const TSharedRef<SWidget>& Widget, FName Tag)
{
	if (Widget->GetTag() == Tag) { return Widget; }
	auto* Children = Widget->GetChildren();
	for (int32 I = 0; Children && I < Children->Num(); ++I)
	{
		if (const auto Found = FindTaggedWidget(Children->GetChildAt(I), Tag)) { return Found; }
	}
	return {};
}
}

struct FQuickUITest
{
	using EWorkspace = SSonyGamepadTester::EWorkspace;

	static void Setup(FAutomationTestBase& Test, SSonyGamepadTester& Tester, EQuickPage Page)
	{
		Test.TestTrue(TEXT("The tester opens in Simple mode"), Tester.Workspace == EWorkspace::Simple &&
			Tester.Quick.Page == EQuickPage::Grips && !Tester.Quick.Playing());
		if (Page == EQuickPage::Triggers)
		{
			Tester.SelectPreset(Page, Tester.Quick.TriggerIndex);
		}
		if (Page == EQuickPage::Feedback)
		{
			Test.TestTrue(TEXT("Prepare a temporary saved feedback example"), Tester.SetFeedbackCapture(true, true, true));
			const float Cursor = Tester.Feedback.Cursor;
			const auto Range = Tester.Feedback.LoopRegion();
			Tester.ChangeWorkspace(EWorkspace::Simple);
			Tester.SelectPreset(Page, INDEX_NONE);
			Test.TestTrue(TEXT("Entering Simple keeps the Advanced cursor and loop range"),
				Tester.Feedback.Cursor == Cursor && Tester.Feedback.LoopRegion() == Range);
		}
	}

	static void Check(FAutomationTestBase& Test, const TSharedRef<SSonyGamepadTester>& Tester)
	{
		auto& Quick = Tester->Quick;
		const auto Button = [&](FName Tag) { return StaticCastSharedPtr<SButton>(FindTaggedWidget(Tester, Tag)); };
		const auto Play = Button(TEXT("SonyPadQuickPlay"));
		const auto Visual = Button(TEXT("SonyPadQuickVisual"));
		const auto Stop = Button(TEXT("SonyPadQuickStop"));
		if (!Test.TestTrue(TEXT("The simple transport is visible and offers an offline visual preview"),
			Play && Visual && Stop && Visual->IsEnabled() && Visual->GetCachedGeometry().GetLocalSize().X > 0 &&
			(Tester->View.Selected || !Play->IsEnabled()))) { return; }
		Visual->SimulateClick();
		Test.TestTrue(TEXT("Play Visual is silent and leaves timeline shortcuts inactive"),
			Quick.Playing() && !Quick.OnController() && !Tester->SupportsKeyboardFocus());
		// SimulateClick is synchronous. Normally Slate refreshes the enabled state on the following frame.
		Stop->UpdateAllAttributes();
		Test.TestTrue(TEXT("Visual preview enables Stop"), Stop->IsEnabled());
		Stop->SimulateClick();
		Test.TestTrue(TEXT("Stop ends visual playback"), !Quick.Playing());
		Tester->SelectPreset(EQuickPage::Grips, Quick.GripIndex);
		Tester->PresetSearch->SetText(FText::FromString(TEXT("  Scrape  ")));
		const auto Row = Button(TEXT("SonyPadPresetRow"));
		if (!Test.TestTrue(TEXT("The search box filters by feel"), Row && Quick.MatchCount() == 1)) { return; }
		Row->SimulateClick();
		Test.TestTrue(TEXT("Selection only changes the draft"), Quick.GripIndex == static_cast<int32>(ESonyPadGripPreset::SurfaceFriction) &&
			!Quick.Playing() && !Tester->Grip.HasEdits());
		Tester->SelectPreset(EQuickPage::Triggers, Quick.TriggerIndex);
		Test.TestTrue(TEXT("Changing categories clears the search"), Quick.Filter.IsEmpty() && Quick.MatchCount() == 12);
		auto& Draft = Quick.Triggers[Quick.TriggerIndex];
		Draft.Controls.Strength = 4;
		Draft.Customize();
		Visual->SimulateClick();
		const auto Edit = Button(TEXT("SonyPadQuickEdit"));
		if (!Test.TestTrue(TEXT("Open the matching Advanced workspace"), Edit.IsValid())) { return; }
		Edit->SimulateClick();
		Test.TestTrue(TEXT("Handoff stops playback and copies the tuned response without binding an asset"),
			!Quick.Playing() && Tester->Workspace == EWorkspace::Outputs && Tester->Trigger.Settings == Draft.Settings &&
			!Tester->Trigger.GetAsset());
		Tester->ChangeWorkspace(EWorkspace::Simple);
		Quick.ResetPreset();
		Tester->ChangeWorkspace(Tester->LastAdvanced);
		Test.TestTrue(TEXT("The previous workspace and unsaved draft survive a mode round trip"),
			Tester->Workspace == EWorkspace::Outputs && Tester->Trigger.Controls.Strength == 4 && Draft.Controls.Strength == 7);
		Test.TestTrue(TEXT("Release the temporary trigger draft"), Tester->Trigger.Load(nullptr));
	}
};
}

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMenuTest, "SonyGamepadFeatures.Editor.ToolsMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMenuTest::RunTest(const FString&)
{
	const FName Id{TEXT("SonyGamepadFeatures.Tester")};
	const auto Manager = FGlobalTabmanager::Get();
	TestTrue(TEXT("Tab spawner installed"), Manager->HasTabSpawner(Id));
	const UToolMenu* Menu = UToolMenus::Get()->FindMenu(TEXT("LevelEditor.MainMenu.Tools"));
	TestTrue(TEXT("Tester in the Level Editor Tools menu"), Menu && Menu->GetSectionName(Id) == TEXT("SonyGamepad"));
	const bool bCheckGamepad = FParse::Param(FCommandLine::Get(), TEXT("SonyPadGamepadCheck"));
	const bool bOffscreenCheck = bCheckGamepad && FApp::IsUnattended() && FApp::AllowUnattendedInput() &&
		FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));
	const bool bExisting = Manager->FindExistingLiveTab(Id).IsValid();
	if (!FApp::CanEverRender() || (bExisting && !bOffscreenCheck))
	{
		// Leave a user's existing session and test effects alone.
		AddInfo(TEXT("Interactive tester skipped in headless mode or with an existing user tab."));
		return true;
	}
	const auto Tab = Manager->TryInvokeTab(Id);
	if (!TestTrue(TEXT("Tester opens"), Tab.IsValid()))
	{
		return false;
	}
	const bool bSimpleTriggers = FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureSimpleTriggers"));
	const bool bSimpleFeedback = FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureSimpleFeedback"));
	const bool bSimple = !bExisting && (bSimpleTriggers || bSimpleFeedback || FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureSimple")));
	const bool bFeedbackHistory = !bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureFeedbackHistory"));
	const bool bFeedbackCues = !bExisting && !bFeedbackHistory && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureFeedbackCues"));
	const bool bFeedbackLive = !bExisting && !bFeedbackHistory && !bFeedbackCues && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureFeedbackLive"));
	const bool bFeedbackMix = bFeedbackLive || (!bExisting && !bFeedbackHistory && !bFeedbackCues && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureFeedbackMix")));
	const bool bCaptureFeedback = bFeedbackMix || bFeedbackCues || bFeedbackHistory || (!bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureFeedback")));
	const bool bCaptureTriggers = !bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureTriggers"));
	const bool bCaptureEffects = bCaptureTriggers || FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureEffects"));
	const bool bCaptureLoop = !bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureLoop"));
	const bool bCaptureHistory = !bExisting && !bCaptureLoop && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureHistory"));
	const bool bCaptureLayers = !bExisting && !bCaptureLoop && !bCaptureHistory && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureLayers"));
	const bool bCaptureTimeline = bCaptureLoop || bCaptureHistory || bCaptureLayers ||
		(!bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureTimeline")));
	const bool bCaptureMixer = bCaptureTimeline || (!bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureMixer")));
	const bool bCaptureCue = !bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureCue"));
	const bool bCaptureGrips = bCaptureCue || FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureGrips"));
	// An offscreen automation process has no OS foreground window. Exercise the normal
	// Slate activation path and restore it on close, without changing the real editor.
	const bool bLiveOffscreen = (bFeedbackLive || bSimple) && FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));
	const bool bActivate = (bOffscreenCheck || bLiveOffscreen) && !FSlateApplication::Get().IsActive();
	if (bActivate)
	{
		FSlateApplication::Get().OnApplicationActivationChanged(true);
	}
	if (bSimple)
	{
		FQuickUITest::Setup(*this, *StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent()),
			bSimpleFeedback ? EQuickPage::Feedback : bSimpleTriggers ? EQuickPage::Triggers : EQuickPage::Grips);
	}
	else if (bCaptureMixer)
	{
		TestTrue(TEXT("Visual mix produces a stereo preview"),
			StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent())->ShowMixerForCapture(bCaptureTimeline, bCaptureLoop, bCaptureLayers));
	}
	else if (bCaptureGrips)
	{
		auto& Draft = StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent())->ShowGripsForCapture();
		if (bCaptureCue)
		{
			// Exercise the importer with two in-memory test signals and no project content.
			TArray<int16> Stereo, Mono;
			for (int32 I = 0; I < 9600; ++I)
			{
				const float T = I / 48000.f;
				const float Hit = 24000.f * FMath::Sin(UE_TWO_PI * 65.f * T) * FMath::Exp(-17.f * T);
				Stereo.Add(static_cast<int16>(Hit));
				Stereo.Add(static_cast<int16>(Hit * .65f));
				if (I < 7200)
				{
					Mono.Add(static_cast<int16>(27000.f * FMath::Sin(UE_TWO_PI * 850.f * T) * FMath::Exp(-31.f * T)));
				}
			}
			TArray<uint8> File;
			SerializeWaveFile(File, reinterpret_cast<const uint8*>(Stereo.GetData()), Stereo.Num() * sizeof(int16), 2, 48000);
			TestTrue(TEXT("Load stereo capture track"), Draft.ImportWave(EWaveTarget::Grips, File, TEXT("Impact_Vibration.wav")));
			File.Reset();
			SerializeWaveFile(File, reinterpret_cast<const uint8*>(Mono.GetData()), Mono.Num() * sizeof(int16), 1, 48000);
			TestTrue(TEXT("Load mono capture track"), Draft.ImportWave(EWaveTarget::Speaker, File, TEXT("Impact_SE.wav")));
			Draft.Settings.GripLoop.StartFrame = 1440;
			Draft.Settings.GripLoop.EndFrame = 5760;
			Draft.Settings.SpeakerLoop = Draft.Settings.GripLoop;
			Draft.Rebuild();
			TestTrue(TEXT("Both waveform lanes show the embedded range"),
				Draft.Plot.GripLoop.IsSet() && Draft.Plot.SpeakerLoop == Draft.Plot.GripLoop);
		}
	}
	else if (bCaptureFeedback)
	{
		const auto Tester = StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent());
		TestTrue(TEXT("Plot a combined feedback asset"), Tester->SetFeedbackCapture(true, bFeedbackCues || bFeedbackMix, bFeedbackMix));
		if (bFeedbackLive)
		{
			auto& Draft = Tester->FeedbackForTests();
			TestTrue(TEXT("Adjust the active row and master trigger level in a running visual loop"),
				Draft.PlayVisual(FPlatformTime::Seconds(), true) && Draft.SetCueStrength(0, .65f) && Draft.SetTriggerScale(.85f));
		}
	}
	else if (bCaptureEffects)
	{
		const auto Tester = StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent());
		Tester->ShowEffectsForCapture();
		if (bCaptureTriggers) { TestTrue(TEXT("Edit an independent R2 response"), Tester->SetTriggerCapture(true)); }
	}
	else if (!bExisting && FParse::Param(FCommandLine::Get(), TEXT("SonyPadCapture")))
	{
		StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent())->ShowInputsForCapture();
	}
	if (bCaptureHistory || bFeedbackHistory)
	{
		ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Tab]()
		{
			TestTrue(TEXT("Open the edit history menu"),
				StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent())->ToggleHistoryForCapture(true));
		}, .4f));
	}
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Tab, bCaptureEffects, bCaptureGrips, bCaptureTriggers, bCaptureFeedback, bFeedbackHistory, bFeedbackCues, bFeedbackMix, bFeedbackLive,
		bSimple, bSimpleTriggers, bSimpleFeedback, bActivate, bCheckGamepad, bExisting, bCaptureCue, bCaptureMixer, bCaptureTimeline, bCaptureLoop, bCaptureHistory, bCaptureLayers]()
	{
		const TSharedRef<SWidget> Panel = Tab->GetContent();
		TestTrue(TEXT("Tester has a visible layout"), Panel->GetCachedGeometry().GetLocalSize().X > 0);
		if (bCheckGamepad)
		{
			const auto& View = Diagnostics().View;
			TestTrue(TEXT("A single live HID gamepad drives the tester"),
				View.Devices.Num() == 1 && View.Selected && !View.Caps.GameInputVersion && View.Controls.bReady);
			TestTrue(TEXT("Tester offers rumble"), View.bRumble);
		}
		if (bSimple || bCaptureMixer || bCaptureGrips || bCaptureEffects || bCaptureFeedback || FParse::Param(FCommandLine::Get(), TEXT("SonyPadCapture")))
		{
			TArray<FColor> Pixels;
			FIntVector Size{};
			if (TestTrue(TEXT("Read tester pixels"), FSlateApplication::Get().TakeScreenshot(Panel, Pixels, Size)))
			{
				for (auto& Pixel : Pixels)
				{
					Pixel.A = 255;
				}
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
				const FString File = FPaths::ProjectLogDir() /
					(bSimpleFeedback ? TEXT("SonyGamepadSimpleFeedback.png") : bSimpleTriggers ? TEXT("SonyGamepadSimpleTriggers.png") :
						bSimple ? TEXT("SonyGamepadSimple.png") : bCaptureHistory ? TEXT("SonyGamepadHistory.png") : bCaptureLoop ? TEXT("SonyGamepadLoop.png") :
						bCaptureLayers ? TEXT("SonyGamepadLayers.png") : bCaptureTimeline ? TEXT("SonyGamepadTimeline.png") :
						bCaptureMixer ? TEXT("SonyGamepadMixer.png") : bCaptureCue ? TEXT("SonyGamepadCue.png") :
						bCaptureGrips ? TEXT("SonyGamepadGrips.png") :
						bFeedbackLive ? TEXT("SonyGamepadFeedbackLive.png") :
						bFeedbackMix ? TEXT("SonyGamepadFeedbackMix.png") : bFeedbackCues ? TEXT("SonyGamepadFeedbackCues.png") :
						bFeedbackHistory ? TEXT("SonyGamepadFeedbackHistory.png") : bCaptureFeedback ? TEXT("SonyGamepadFeedback.png") :
						bCaptureTriggers ? TEXT("SonyGamepadTriggers.png") :
						bCaptureEffects ? TEXT("SonyGamepadEffects.png") : TEXT("SonyGamepadTester.png"));
				TestTrue(TEXT("Save requested tester capture"), FFileHelper::SaveArrayToFile(Png, *File));
			}
		}
		if (!bExisting)
		{
			if (bCaptureHistory || bFeedbackHistory)
			{
				TestTrue(TEXT("Close edit history"), StaticCastSharedRef<SSonyGamepadTester>(Panel)->ToggleHistoryForCapture(false));
			}
			const auto Tester = StaticCastSharedRef<SSonyGamepadTester>(Panel);
			const auto Press = [&](FKey Key, bool bCtrl, bool bShift = false)
			{
				const FModifierKeysState Mods{bShift, false, bCtrl, false, false, false, false, false, false};
				const FKeyEvent Event{Key, Mods, 0u, false, 0u, 0u};
				return Tester->OnKeyDown(Tester->GetCachedGeometry(), Event).IsEventHandled();
			};
			if (bSimple && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
			{
				FQuickUITest::Check(*this, Tester);
			}
			else if (bFeedbackLive && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
			{
				auto& Draft = Tester->FeedbackForTests();
				const auto Strength = FindTaggedWidget(Panel, TEXT("SonyPadCueStrength"));
				const float Cursor = Draft.Cursor;
				const auto Range = Draft.LoopRegion();
				const FKeyEvent Nudge{EKeys::Right, FModifierKeysState{}, 0u, false, 0u, 0u};
				TestTrue(TEXT("The inline strength control edits the active cue without restarting"),
					Strength && Strength->GetCachedGeometry().GetLocalSize().X > 0 &&
					Strength->OnKeyDown(Strength->GetCachedGeometry(), Nudge).IsEventHandled() &&
					FMath::IsNearlyEqual(Draft.CueStrength(0), .651f) && Draft.bVisualLoop && Draft.Cursor == Cursor);
				(void)FSlateApplication::Get().SetKeyboardFocus(Tester);
				TestTrue(TEXT("M and S update the running loop in place"),
					Press(EKeys::M, false) && Draft.CueMix(0).bMute && Draft.Timeline.Side[0].IsEmpty() &&
					Press(EKeys::M, false) && Press(EKeys::S, false) && !Draft.CueMix(0).bSolo &&
					Draft.Timeline.Side[0].Num() == 1 && Draft.bVisual && Draft.bVisualLoop &&
					Draft.Cursor == Cursor && Draft.LoopRegion() == Range);
				TestTrue(TEXT("Undo stops the preview and restores the last switch"),
					Press(EKeys::Z, true) && !Draft.bVisual && Draft.CueMix(0).bSolo);
			}
			else if (bFeedbackMix && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
			{
				auto& Draft = Tester->FeedbackForTests();
				auto& Slate = FSlateApplication::Get();
				(void)Slate.SetKeyboardFocus(Tester);
				const auto Before = Draft.Settings();
				const int32 Index = Draft.HistoryIndex();
				const float Cursor = Draft.Cursor;
				Draft.SelectCue(1);
				TestTrue(TEXT("Space auditions a muted row without moving the playhead or editing the asset"),
					Press(EKeys::SpaceBar, false) && Draft.PreviewCue() == 1 && Draft.bVisual &&
					Press(EKeys::SpaceBar, false) && !Draft.PreviewingCue() && !Draft.bVisual &&
					Draft.Settings() == Before && Draft.HistoryIndex() == Index && Draft.Cursor == Cursor);
				TestTrue(TEXT("M and S toggle the selected cue and can be undone separately"),
					Press(EKeys::M, false) && !Draft.CueMix(1).bMute && Press(EKeys::S, false) && Draft.CueMix(1).bSolo &&
					Press(EKeys::Z, true) && Press(EKeys::Z, true) && Draft.Settings() == Before);
				TestTrue(TEXT("Lock prevents mixing without blocking audition"),
					Press(EKeys::L, true) && Press(EKeys::M, false) && Press(EKeys::S, false) && Draft.CueMix(1).bMute &&
					!Draft.CueMix(1).bSolo && Press(EKeys::SpaceBar, false) && Draft.PreviewCue() == 1 &&
					Press(EKeys::SpaceBar, false) && !Draft.PreviewingCue());
				Slate.ClearKeyboardFocus();
				TestTrue(TEXT("Outside the timeline all three keys pass through"),
					!Press(EKeys::M, false) && !Press(EKeys::S, false) && !Press(EKeys::SpaceBar, false));
			}
			else if (bFeedbackCues && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
			{
				auto& Draft = Tester->FeedbackForTests();
				auto& Slate = FSlateApplication::Get();
				(void)Slate.SetKeyboardFocus(Tester);
				if (TestTrue(TEXT("F2 focuses only the cue name editor"), Press(EKeys::F2, false) &&
					Tester->HasFocusedDescendants() && !Press(EKeys::Delete, false) && !Press(EKeys::L, true) && !Press(EKeys::Z, true) &&
					!Press(EKeys::M, false) && !Press(EKeys::S, false) && !Press(EKeys::SpaceBar, false)))
				{
					const auto Field = Slate.GetKeyboardFocusedWidget();
					const FCharacterEvent Letter{TEXT('K'), FModifierKeysState{}, 0u, false};
					const FKeyEvent Enter{EKeys::Enter, FModifierKeysState{}, 0u, false, 0u, 0u};
					(void)Field->OnKeyChar(Field->GetCachedGeometry(), Letter);
					(void)Field->OnKeyDown(Field->GetCachedGeometry(), Enter);
					TestTrue(TEXT("Inline rename committed to the first cue"), Draft.CueName(0).Equals(TEXT("K")));
				}
				(void)Slate.SetKeyboardFocus(Tester);
				TestTrue(TEXT("Undo and redo rename, lock a mixed selection, then unlock all"),
					Press(EKeys::Z, true) && Draft.CueName(0).Equals(TEXT("Impact")) && Press(EKeys::Y, true) &&
					Press(EKeys::A, true) && Press(EKeys::L, true) && Draft.Style(0).bLocked && Draft.Style(1).bLocked &&
					Press(EKeys::L, true) && !Draft.HasLockedSelection() && Press(EKeys::Z, true));
				Draft.SelectCue(1);
				TestTrue(TEXT("The lock prevents F2, nudging and Delete without blocking copy or duplication"),
					Press(EKeys::F2, false) && Tester->HasKeyboardFocus() && Press(EKeys::Right, false) && Draft.TriggerStart() == .3f &&
					Press(EKeys::Delete, false) && Draft.CueCount() == 2 && Press(EKeys::C, true) && Press(EKeys::D, true) &&
					Draft.CueCount() == 3 && Draft.Style(1).bLocked && !Draft.Style(2).bLocked && Draft.CueName(2).Equals(TEXT("Pulse")));
				Slate.ClearKeyboardFocus();
				TestTrue(TEXT("Unfocused tester leaves cue names and locks alone"), !Press(EKeys::L, true) && !Press(EKeys::F2, false));
			}
			else if (bCaptureFeedback && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
			{
				auto& Draft = Tester->FeedbackForTests();
				auto& Slate = FSlateApplication::Get();
				(void)Slate.SetKeyboardFocus(Tester);
				TestTrue(TEXT("Focused cue selection keeps the required first cue"),
					Tester->HasKeyboardFocus() && Press(EKeys::Delete, false) && Draft.CueCount() == 2 &&
					Press(EKeys::Escape, false) && Draft.SelectionCount() == 0);
				TestTrue(TEXT("Select, copy and duplicate both cues"),
					Press(EKeys::A, true) && Press(EKeys::C, true) && Draft.ClipboardCount() == 2 &&
					Press(EKeys::D, true) && Draft.CueCount() == 4 && Draft.SelectionCount() == 2 && Draft.IsSelected(2));
				TestTrue(TEXT("A real edit replaces the old redo branch"), Draft.HistorySize() == 2 && !Draft.CanRedo());
				TestTrue(TEXT("Undo and both redo shortcuts restore cue selections without touching the mixer"),
					Press(EKeys::Z, true) && Draft.CueCount() == 2 && Draft.SelectionCount() == 2 && Draft.IsSelected(0) &&
					Press(EKeys::Y, true) && Draft.CueCount() == 4 && Draft.IsSelected(3) &&
					Press(EKeys::Z, true) && Press(EKeys::Z, true, true) && Draft.IsSelected(2) &&
					Press(EKeys::Y, true) && Tester->MixerForTests().HistorySize() == 0);
				TestTrue(TEXT("Feedback owns its history shortcut"), Press(EKeys::H, true));
				TestTrue(TEXT("Close the shortcut menu"), Tester->ToggleHistoryForCapture(false));
				(void)Slate.SetKeyboardFocus(Tester);
				TestTrue(TEXT("Nudges use the captured 25 ms grid and reject overlap"),
					Press(EKeys::Left, false) && Draft.TriggerStart() == .4f &&
					Press(EKeys::Right, false) && Draft.TriggerStart() == .425f);
				TestTrue(TEXT("Delete the copies and paste into an empty draft"),
					Press(EKeys::Delete, false) && Draft.CueCount() == 2 && !Draft.HasEdits());
				Draft.Load(nullptr);
				TestTrue(TEXT("Cue clipboard survives a draft change"),
					Press(EKeys::V, true) && Draft.CueCount() == 2 && Draft.SelectionCount() == 2 && Draft.bTimelineValid);
				Slate.ClearKeyboardFocus();
				TestTrue(TEXT("Unfocused tester leaves cue shortcuts alone"),
					!Press(EKeys::D, true) && !Press(EKeys::Delete, false) && !Press(EKeys::Z, true) &&
					!Press(EKeys::H, true) && Draft.CueCount() == 2);
			}
			if (bCaptureTimeline && !bCaptureLoop && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
			{
				// Only exercise the temporary offscreen draft, after capturing its selected rows.
				auto& Mix = Tester->MixerForTests();
				auto& Slate = FSlateApplication::Get();
				(void)Slate.SetKeyboardFocus(Tester);
				TestTrue(TEXT("Lock blocks Delete and unlock restores the selection"),
					Press(EKeys::L, true) && Mix.HasLockedLayers(true) && Press(EKeys::Delete, false) && Mix.Layers.Num() == 3 &&
					Press(EKeys::L, true) && !Mix.HasLockedLayers(true));
				TestTrue(TEXT("Focused timeline duplicates only the selected grips"),
					Tester->HasKeyboardFocus() && Press(EKeys::D, true) && Mix.Layers.Num() == 5 && Mix.SelectionCount() == 2);
				TestTrue(TEXT("Remove, select all and copy the original three layers"),
					Press(EKeys::Delete, false) && Mix.Layers.Num() == 3 && Press(EKeys::A, true) &&
					Press(EKeys::C, true) && Mix.ClipboardCount() == 3);
				TestTrue(TEXT("Paste and clear selection"), Press(EKeys::V, true) && Mix.Layers.Num() == 6 &&
					Press(EKeys::Escape, false) && Mix.SelectionCount() == 0);
				TestTrue(TEXT("Undo and both redo shortcuts return the pasted selection"),
					Press(EKeys::Z, true) && Mix.Layers.Num() == 3 && !Mix.HasSession() &&
					Press(EKeys::Y, true) && Mix.Layers.Num() == 6 && Mix.SelectionCount() == 3 &&
					Press(EKeys::Z, true) && Press(EKeys::Z, true, true) && Mix.Layers.Num() == 6);
				TestTrue(TEXT("Redo at history end stays local"), Press(EKeys::Y, true) && !Mix.CanRedo() &&
					Press(EKeys::Escape, false));
				if (Mix.Layers.Num() == 6)
				{
					const auto Row = Mix.Layers[1];
					Mix.SelectLayer(Row, false, false);
					if (TestTrue(TEXT("F2 focuses the inline editor"), Press(EKeys::F2, false) &&
						!Tester->HasKeyboardFocus() && Tester->HasFocusedDescendants() && !Press(EKeys::Delete, false)))
					{
						const auto Field = Slate.GetKeyboardFocusedWidget();
						const FCharacterEvent Letter{TEXT('K'), FModifierKeysState{}, 0u, false};
						const FKeyEvent Enter{EKeys::Enter, FModifierKeysState{}, 0u, false, 0u, 0u};
						(void)Field->OnKeyChar(Field->GetCachedGeometry(), Letter);
						(void)Field->OnKeyDown(Field->GetCachedGeometry(), Enter);
						TestTrue(TEXT("Inline rename committed to the selected grip"), Row->Name.Equals(TEXT("K")));
					}
					(void)Slate.SetKeyboardFocus(Tester);
					TestTrue(TEXT("Locked grip keeps F2 out of the name editor"), Press(EKeys::L, true) && Row->bLocked &&
						Press(EKeys::F2, false) && Tester->HasKeyboardFocus());
					Mix.SelectAll(false);
				}
				Slate.ClearKeyboardFocus();
				TestTrue(TEXT("Unfocused tester leaves shortcuts to the active editor"),
					!Press(EKeys::A, true) && !Mix.SelectionCount() && !Press(EKeys::Z, true) && Mix.Layers.Num() == 6);
			}
			if (bCaptureMixer) { StaticCastSharedRef<SSonyGamepadTester>(Panel)->FinishMixerCapture(); }
			if (bCaptureFeedback || (bSimple && bSimpleFeedback))
			{
				TestTrue(TEXT("Release the temporary feedback draft"), StaticCastSharedRef<SSonyGamepadTester>(Panel)->SetFeedbackCapture(false));
			}
			if (bCaptureTriggers)
			{
				TestTrue(TEXT("Discard the temporary trigger draft"), StaticCastSharedRef<SSonyGamepadTester>(Panel)->SetTriggerCapture(false));
			}
			if (bCaptureCue) { StaticCastSharedRef<SSonyGamepadTester>(Panel)->ShowGripsForCapture().Load(nullptr); }
			TestTrue(TEXT("Tester closes"), Tab->RequestCloseTab());
			TestEqual(TEXT("Close releases selection"), Diagnostics().View.Selected, 0);
		}
		if (bActivate)
		{
			FSlateApplication::Get().OnApplicationActivationChanged(false);
		}
	}, bCheckGamepad ? 2.f : .5f));
	return true;
}
}
#endif
