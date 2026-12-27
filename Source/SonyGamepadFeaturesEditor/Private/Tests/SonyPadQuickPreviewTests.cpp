#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadQuickPreview.h"

#include "InputCoreTypes.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyPadAssetActions.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace SonyPad::Tests
{
namespace
{
// Exercise the dispatch path without starting the editor's controller service.
struct FQuickOutput final : IDiagnostics
{
	int32 Writes = 0;
	int32 Stops = 0;
	TArray<float> Speaker;
	bool bLooped = false;
	bool bReject = false;
	int32 Samples = 0;
	FSonyPadTriggerEffect Left, Right;
	ESonyPadTriggerTarget Target{};
	float Duration = 0.f;
	FSonyPadFeedbackSettings Cue;
	virtual ESonyPadResult PreviewGrips(TConstArrayView<float> Stereo, bool bLoop) override
	{
		++Writes;
		if (bReject) { return ESonyPadResult::DeviceError; }
		bLooped = bLoop;
		Samples = Stereo.Num();
		View.bGripEffectActive = true;
		return ESonyPadResult::Pending;
	}
	virtual ESonyPadResult TestTriggers(FSonyPadTriggerEffect L, FSonyPadTriggerEffect R, float Seconds, ESonyPadTriggerTarget Side) override
	{
		++Writes;
		Left = L;
		Right = R;
		Target = Side;
		Duration = Seconds;
		View.ActiveTriggerMode[0] = L.Mode;
		View.ActiveTriggerMode[1] = R.Mode;
		return ESonyPadResult::Success;
	}
	virtual ESonyPadResult PreviewFeedback(const FSonyPadFeedbackSettings& Settings, float Start, FMixLoopRegion Region) override
	{
		++Writes;
		if (Start != 0.f || Region.IsSet()) { return ESonyPadResult::InvalidArgument; }
		Cue = Settings;
		View.bFeedbackActive = true;
		return ESonyPadResult::Pending;
	}
	virtual void Poll() override {}
	virtual void Suspend() override {}
	virtual void Select(int32) override {}
	virtual void Recenter() override {}
	virtual void ResetOrientation() override {}
	virtual void SetMotionFilters(bool, bool) override {}
	virtual void ClearHistory() override {}
	virtual void Stop() override
	{
		++Stops;
		View.bGripEffectActive = View.bSpeakerEffectActive = View.bFeedbackActive = false;
		View.MixerPreview.Reset();
		View.MixerSpeaker.Reset();
		View.ActiveTriggerMode[0] = View.ActiveTriggerMode[1] = ESonyPadTriggerMode::Off;
	}
	virtual void StopSlot(ESlot) override {}
	virtual void StopFeedback() override {}
	virtual ESonyPadResult Test(ESlot, FColor, FSonyPadTriggerEffect) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult TestRumble(float, float) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult TestSpeaker(float) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult TestHaptics(float, float) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult PreviewFeedbackCue(const FSonyPadFeedbackSettings&, int32) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult UpdateFeedbackTriggers(const FFeedbackTimeline&) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult ControlFeedback(EFeedbackControl, float) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult PreviewLoop(TConstArrayView<float>, FSonyPadWaveLoop, TConstArrayView<float>, FSonyPadWaveLoop) override { return ESonyPadResult::Unsupported; }
	virtual ESonyPadResult PreviewMix(const TSharedRef<FGripMixer>& Mixer, TSharedPtr<FMixSpeaker> Voice) override
	{
		++Writes;
		View.MixerPreview = Mixer;
		View.MixerSpeaker = Voice;
		return ESonyPadResult::Pending;
	}
	virtual ESonyPadResult PreviewCue(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) override
	{
		++Writes;
		Speaker = TArray<float>{Mono};
		Samples = Stereo.Num();
		View.bGripEffectActive = Samples > 0;
		View.bSpeakerEffectActive = true;
		return ESonyPadResult::Pending;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBrowserPreviewTest, "SonyGamepadFeatures.Editor.AssetPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBrowserPreviewTest::RunTest(const FString&)
{
	FQuickOutput Device;
	auto& View = Device.View;
	FBrowserPreview Preview{Device};
	auto* Grip = NewObject<USonyPadHapticEffect>();
	auto* Trigger = NewObject<USonyPadTriggerEffectAsset>();
	auto* Mix = NewObject<USonyPadHapticMix>();
	auto* Feedback = NewObject<USonyPadFeedback>();
	View.Devices.SetNum(2);
	TestTrue(TEXT("No automatic fallback when multiple pads await selection"), !Preview.Play(*Grip).IsEmpty() && !Device.Writes);
	View.Selected = 3;
	View.Caps.Model = ESonyPadModel::DualSense;
	View.Caps.bAdaptiveTriggers = true;
	Trigger->Settings.Duration = 1.25f;
	Trigger->Settings.Target = ESonyPadTriggerTarget::Right;
	TestTrue(TEXT("Trigger-only dispatch needs no audio route"), Preview.Play(*Trigger).IsEmpty() && Preview.Playing() &&
		Device.Duration == 1.25f && Device.Target == ESonyPadTriggerTarget::Right && Device.Writes == 1);
	TestTrue(TEXT("Only the playing thumbnail offers Stop"), Preview.IsPlayingAsset(FSoftObjectPath{Trigger}) &&
		!Preview.IsPlayingAsset(FSoftObjectPath{Grip}));
	View.ActiveTriggerMode[1] = ESonyPadTriggerMode::Off;
	TestFalse(TEXT("Natural completion restores Play"), Preview.IsPlayingAsset(FSoftObjectPath{Trigger}));
	TestFalse(TEXT("Finished triggers release the session"), Preview.Playing());
	View.Caps.bWaveformHaptics = true;
	View.bGripEffectActive = true;
	TestTrue(TEXT("An unrelated test blocks playback"), !Preview.Play(*Grip).IsEmpty() && Device.Writes == 1);
	View.bGripEffectActive = false;
	Device.bReject = true;
	TestTrue(TEXT("A controller refusal leaves no session"), !Preview.Play(*Grip).IsEmpty() && !Preview.Playing());
	Device.bReject = false;
	TestTrue(TEXT("A grip preset plays once"), Preview.Play(*Grip).IsEmpty() && Device.Samples > 0 && !Device.bLooped);
	Preview.Stop();
	TestTrue(TEXT("Stop releases hardware"), !Preview.Playing() && Device.Stops == 1);
	TestFalse(TEXT("Stop restores the grip thumbnail"), Preview.IsPlayingAsset(FSoftObjectPath{Grip}));
	Grip->Settings.SpeakerSamples = {.5f, -.25f};
	Grip->Settings.SpeakerVolume = .5f;
	const int32 BeforePair = Device.Writes;
	TestTrue(TEXT("No partial paired output"), !Preview.Play(*Grip).IsEmpty() && Device.Writes == BeforePair);
	View.Caps.bSpeaker = View.Caps.bSynchronizedAudio = true;
	TestTrue(TEXT("One synchronized request includes authored speaker gain"), Preview.Play(*Grip).IsEmpty() &&
		Device.Samples > 0 && Device.Speaker.Num() == 2 && Device.Speaker[0] == .25f && Device.Writes == BeforePair + 1);
	Preview.Stop();
	TestTrue(TEXT("Empty assets are editable but silent"), !Preview.Play(*Mix).IsEmpty() && !Preview.Play(*Feedback).IsEmpty());
	Mix->Layers.SetNum(2);
	Mix->Layers[0].bLoop = true;
	Mix->Layers[1].bSolo = true;
	Mix->Layers[1].Grip.Source = ESonyPadHapticSource::Wave;
	Mix->Layers[1].Grip.GripSamples = {.3f, .4f, .3f, .4f};
	Mix->Layers[1].Timing.StartDelaySeconds = .01f;
	Mix->Speaker.Samples = {.5f, -.3f};
	if (!TestTrue(TEXT("Mix dispatch includes its speaker"), Preview.Play(*Mix).IsEmpty() && View.MixerPreview && View.MixerSpeaker))
	{
		return false;
	}
	TestTrue(TEXT("Switching assets moves Stop to the mix"), Preview.IsPlayingAsset(FSoftObjectPath{Mix}) &&
		!Preview.IsPlayingAsset(FSoftObjectPath{Grip}));
	TArray<float> Stereo;
	Stereo.SetNumZeroed(2048);
	(void)View.MixerPreview->Render(Stereo);
	TestTrue(TEXT("Solo excludes an infinite layer and preserves the 480-frame delay"),
		Stereo[0] == 0.f && Stereo[958] == 0.f && Stereo[960] > 0.f && !View.MixerPreview->HasLayers());
	Preview.Stop();
	Mix->Layers[1].bMute = true;
	Mix->Speaker.bMute = true;
	TestTrue(TEXT("All-muted mix sends nothing"), !Preview.Play(*Mix).IsEmpty() && !Preview.Playing());
	Feedback->Settings.TriggerEffect = Trigger;
	const int32 BeforeFeedback = Device.Writes;
	TestTrue(TEXT("An incomplete Feedback asset cannot play just its triggers"),
		!Preview.Play(*Feedback).IsEmpty() && Device.Writes == BeforeFeedback);
	Feedback->Settings.HapticEffect = Grip;
	Feedback->Settings.TriggerDelaySeconds = .2f;
	Feedback->Settings.TriggerScale = .7f;
	TestTrue(TEXT("Feedback at zero uses saved levels, timing and both sources"), Preview.Play(*Feedback).IsEmpty() &&
		Preview.Playing() && Device.Cue == Feedback->Settings);
	TestTrue(TEXT("Stop belongs to the sequence, not its sources"), Preview.IsPlayingAsset(FSoftObjectPath{Feedback}) &&
		!Preview.IsPlayingAsset(FSoftObjectPath{Trigger}) && !Preview.IsPlayingAsset(FSoftObjectPath{Mix}));
	const int32 BeforeSwitch = Device.Stops;
	View.Selected = 4;
	Preview.Stop();
	TestTrue(TEXT("A device switch never stops the replacement controller"), Device.Stops == BeforeSwitch && !Preview.Playing());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPresetBrowserTest, "SonyGamepadFeatures.Editor.Simple.PresetBrowser",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPresetBrowserTest::RunTest(const FString&)
{
	FQuickPreview Quick;
	using enum EQuickPage;
	if (!TestTrue(TEXT("All built-ins have a guide and a preview"), Quick.Page == Grips &&
		Quick.MatchCount() == Quick.Grips.Num() && PresetGuides(Grips).Num() == Quick.Grips.Num() &&
		PresetGuides(Triggers).Num() == Quick.Triggers.Num() &&
		Quick.Grips.Num() == StaticEnum<ESonyPadGripPreset>()->GetMaxEnumValue() &&
		Quick.Triggers.Num() == StaticEnum<ESonyPadTriggerPreset>()->GetMaxEnumValue())) { return false; }
	for (const auto Page : {Grips, Triggers})
	{
		for (const auto& Guide : PresetGuides(Page))
		{
			const FString Tooltip = Guide.Tooltip().ToString();
			TestTrue(Guide.Name.ToString(), !Guide.Name.IsEmpty() && !Guide.Feel.IsEmpty() && !Guide.Tip.IsEmpty() &&
				Guide.Matches(Guide.Name.ToString()) && Guide.Matches(Guide.Feel.ToString()) &&
				Tooltip.Contains(Guide.Feel.ToString()) && Tooltip.Contains(Guide.Tip.ToString()));
		}
	}

	const FString& Language = FInternationalization::Get().GetCurrentLanguage()->GetName();
	if (Language == TEXT("ja") || Language == TEXT("ko") || Language == TEXT("zh-Hans") || Language == TEXT("zh-Hant"))
	{
		const auto& Name = PresetGuides(Grips)[static_cast<int32>(ESonyPadGripPreset::HeavyHit)].Name;
		const FKey TouchClick{TEXT("SonyPad_TouchClick")};
		const auto ReflectedName = StaticEnum<ESonyPadGripPreset>()->GetDisplayNameTextByValue(static_cast<int64>(ESonyPadGripPreset::HeavyHit));
		AddInfo(FString::Printf(TEXT("%s | %s | %s"), *Language, *Name.ToString(), *TouchClick.GetDisplayName().ToString()));
		TestTrue(TEXT("Preset and input labels use the active language"),
			Name.ToString() != TEXT("Heavy Hit") && ReflectedName.EqualTo(Name) && TouchClick.IsValid() &&
			TouchClick.GetDisplayName().ToString() != TouchClick.GetFName().ToString());
	}
	for (int32 I = 0; I < Quick.Grips.Num(); ++I)
	{
		const auto& Grip = Quick.Grips[I];
		const auto& Guide = PresetGuides(Grips)[I];
		TestTrue(Guide.Name.ToString(), Grip.Settings.IsValid() && static_cast<int32>(Grip.Settings.Preset) == I &&
			Grip.Plot.DurationMs > 0.f && Grip.Plot.Peak[0] > 0.f && Grip.Plot.Peak[1] > 0.f);
	}
	Quick.Filter = TEXT("LANDING");
	TestTrue(TEXT("Search by design intent"), Quick.MatchCount() == 1 && Quick.Matches(static_cast<int32>(ESonyPadGripPreset::HeavyHit)));
	Quick.Filter = TEXT("no such feel");
	TestTrue(TEXT("Empty results preserve the current selection"), !Quick.MatchCount() && Quick.Index() == Quick.GripIndex);
	Quick.Filter.Reset();
	TestTrue(TEXT("No selection outside the list"), !Quick.Select(Grips, -1) && !Quick.Select(Triggers, Quick.Triggers.Num()));
	for (int32 I = 0; I < Quick.Triggers.Num(); ++I)
	{
		const auto& Trigger = Quick.Triggers[I];
		FSonyPadTriggerEffect L, R;
		const auto& Guide = PresetGuides(Triggers)[I];
		TestTrue(Guide.Name.ToString(), Quick.Select(Triggers, I) && Trigger.Settings.Resolve(L, R) &&
			static_cast<int32>(Trigger.Settings.Effect.Preset) == I &&
			Trigger.Controls == (I == static_cast<int32>(ESonyPadTriggerPreset::Brake) ? L : R));
	}
	Quick.Filter = TEXT("shutter");
	TestTrue(TEXT("Search the practice tips"), Quick.MatchCount() == 1 && Quick.Matches(static_cast<int32>(ESonyPadTriggerPreset::Handgun)));
	auto& First = Quick.Grips[0];
	First.Settings.Strength = .6f;
	First.Rebuild();
	TestTrue(TEXT("Draft settings are per preset"), Quick.Select(Grips, 1) && Quick.Select(Grips, 0) && First.Settings.Strength == .6f);
	Quick.ResetPreset();
	TestTrue(TEXT("Reset keeps the selected preset and restores the level"),
		First.Settings.Preset == ESonyPadGripPreset::LightHit && First.Settings.Strength == FSonyPadHapticSettings{}.Strength);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickPreviewTest, "SonyGamepadFeatures.Editor.Simple.ControllerPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FQuickPreviewTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FQuickPreview Quick;
	FFeedbackDraft Draft;
	FQuickOutput Device;
	auto& View = Device.View;
	const auto Play = [&](bool bHardware, bool bFocused = true, bool bPaused = false)
	{
		return Quick.Play(Device, Draft, 1., bHardware, bFocused, bPaused);
	};
	Quick.bLoopGrips = true;
	TestTrue(TEXT("Offline visual playback never sends a report"), Play(true) == InvalidArgument && Play(false) == Success &&
		!Device.Writes && Quick.Playing() && !Quick.OnController() && !Quick.Select(EQuickPage::Triggers, 0));
	const float Duration = Quick.Seconds(Draft);
	Quick.Tick(View, Draft, 1. + Duration * 2.5);
	TestTrue(TEXT("A visual loop wraps the cursor"), FMath::IsNearlyEqual(Quick.Progress(), .5f) &&
		Quick.Grips[Quick.GripIndex].Plot.CursorMs > 0.f);
	Quick.ClearPlayback();
	View.Selected = 1;
	TestTrue(TEXT("DS4 cannot receive DualSense presets"), Play(true) == InvalidArgument);
	View.Caps.Model = ESonyPadModel::DualSense;
	TestTrue(TEXT("No waveform route"), Play(true) == InvalidArgument);
	View.Caps.bWaveformHaptics = true;
	View.bSlotContinuous[static_cast<int32>(ESlot::TestRumble)] = true;
	TestTrue(TEXT("Rumble, background and PIE all block hardware"), Play(true) == InvalidArgument &&
		Play(true, false) == InvalidArgument && Play(true, true, true) == InvalidArgument && !Device.Writes);
	View.bSlotContinuous[static_cast<int32>(ESlot::TestRumble)] = false;
	auto& Grip = Quick.Grips[Quick.GripIndex];
	Grip.Settings.Strength = 0.f;
	Grip.Rebuild();
	TestTrue(TEXT("A silent grip sends nothing"), Play(true) == InvalidArgument && !Device.Writes);
	Quick.ResetPreset();
	Device.bReject = true;
	TestTrue(TEXT("Rejection leaves transport stopped"), Play(true) == DeviceError && !Quick.Playing() && Device.Writes == 1);
	Device.bReject = false;
	TestTrue(TEXT("One click sends one loop with the selected grip samples"), Play(true) == Pending &&
		Quick.OnController() && Device.bLooped && Device.Samples == Grip.Samples.Num() && Device.Writes == 2);
	View.Selected = 2;
	Quick.Tick(View, Draft, 1.1);
	TestTrue(TEXT("Changing pads clears playback without replaying"), !Quick.Playing() && Device.Writes == 2);
	if (!TestTrue(TEXT("Open trigger presets"), Quick.Select(EQuickPage::Triggers, Quick.TriggerIndex))) { return false; }
	TestTrue(TEXT("Adaptive triggers require support"), Play(true) == InvalidArgument);
	View.Caps.bAdaptiveTriggers = true;
	View.Caps.bWaveformHaptics = false;
	auto& Trigger = Quick.Triggers[Quick.TriggerIndex];
	Trigger.Settings.Target = ESonyPadTriggerTarget::Both;
	Trigger.Settings.Duration = 1.5f;
	Trigger.Controls.Strength = 4;
	Trigger.Customize();
	TestTrue(TEXT("Both sides share one timed request without an audio route"), Play(true) == Success && Device.Writes == 3 &&
		Device.Left == Trigger.Controls && Device.Right == Device.Left && Device.Duration == 1.5f && Device.Target == ESonyPadTriggerTarget::Both);
	View.ActiveTriggerMode[0] = View.ActiveTriggerMode[1] = ESonyPadTriggerMode::Off;
	Quick.Tick(View, Draft, 2.6);
	TestTrue(TEXT("The controller ends the preview"), !Quick.Playing() && !Quick.OnController());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FQuickFeedbackTest, "SonyGamepadFeatures.Editor.Simple.SavedFeedback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FQuickFeedbackTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	FQuickPreview Quick;
	FFeedbackDraft Draft;
	FQuickOutput Device;
	auto& View = Device.View;
	View.Selected = 1;
	View.Caps.Model = ESonyPadModel::DualSenseEdge;
	View.Caps.bAdaptiveTriggers = View.Caps.bWaveformHaptics = true;
	const auto Play = [&]() { return Quick.Play(Device, Draft, 1., true, true, false); };
	TestTrue(TEXT("Incomplete Feedback has no output"), Quick.Select(EQuickPage::Feedback, INDEX_NONE) && Play() == InvalidArgument);
	auto* Asset = NewObject<USonyPadFeedback>();
	Asset->Settings.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Asset->Settings.HapticEffect = NewObject<USonyPadHapticEffect>();
	Asset->Settings.HapticEffect->Settings.SpeakerSamples = {.4f, .1f};
	Draft.Load(Asset);
	Draft.SetLoopRegion(.01f, .1f);
	Draft.SetCursor(.05f);
	Draft.SetZoom(2.f, .05f);
	TestTrue(TEXT("A missing paired route never falls back to partial playback"), Play() == InvalidArgument && !Device.Writes);
	View.Caps.bSpeaker = View.Caps.bSynchronizedAudio = true;
	const auto Range = Draft.LoopRegion();
	TestTrue(TEXT("One click uses the draft levels from zero without changing the source or Advanced cursor"),
		Draft.SetTriggerScale(.5f) && Play() == Pending && Device.Writes == 1 && Device.Cue == Draft.Settings() &&
		Asset->Settings.TriggerScale == 1.f && Draft.Cursor == .05f && Draft.LoopRegion() == Range);
	View.FeedbackSeconds = .25f;
	Quick.Tick(View, Draft, 2.5);
	TestTrue(TEXT("The paired preview follows its own clock without moving the Advanced view"),
		FMath::IsNearlyEqual(Quick.Progress(), .25f / Quick.Seconds(Draft)) && Quick.Cursor() == .25f &&
		Draft.Zoom() == 2.f && Draft.Cursor == .05f && Draft.LoopRegion() == Range);
	View.bFeedbackActive = false;
	Quick.Tick(View, Draft, 3.);
	TestTrue(TEXT("End keeps draft and history"), !Quick.Playing() && Quick.Cursor() < 0.f && Draft.Undo() && Draft.Settings() == Asset->Settings);
	return true;
}
}
#endif
