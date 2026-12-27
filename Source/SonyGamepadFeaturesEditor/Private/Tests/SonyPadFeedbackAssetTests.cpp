#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadFeedback.h"

#include "Factories/DataAssetFactory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyGamepadLocalPlayerSubsystem.h"
#include "SonyGamepadTester.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

namespace SonyPad
{
bool SSonyGamepadTester::SetFeedbackCapture(bool bShow, bool bOrganize, bool bMix)
{
	if (!bShow)
	{
		Feedback.Load(nullptr);
		return !Feedback.HasEdits();
	}
	Workspace = EWorkspace::Feedback;
	const auto Example = []<typename T>(T*, const TCHAR* Name)
	{
		auto* Outer = GetTransientPackage();
		return NewObject<T>(Outer, MakeUniqueObjectName(Outer, T::StaticClass(), FName{Name}), RF_Transient);
	};
	auto* Cue = Example(static_cast<USonyPadFeedback*>(nullptr), TEXT("DA_Impact"));
	auto& Settings = Cue->Settings;
	Settings.TriggerEffect = Example(static_cast<USonyPadTriggerEffectAsset*>(nullptr), TEXT("DA_SoftAndRifle"));
	Settings.HapticEffect = Example(static_cast<USonyPadHapticEffect*>(nullptr), TEXT("DA_HeavyHit"));
	auto& TriggerSettings = Settings.TriggerEffect->Settings;
	TriggerSettings.bSeparateRight = true;
	TriggerSettings.RightEffect.Preset = ESonyPadTriggerPreset::Rifle;
	TriggerSettings.Duration = .24f;
	Settings.AudioDelaySeconds = .06f;
	auto& Tail = Settings.TriggerCues.AddDefaulted_GetRef();
	Tail.TriggerEffect = Example(static_cast<USonyPadTriggerEffectAsset*>(nullptr), TEXT("DA_Pulse"));
	Tail.TriggerEffect->Settings.Target = ESonyPadTriggerTarget::Right;
	Tail.TriggerEffect->Settings.Effect.Preset = ESonyPadTriggerPreset::Pulse;
	Tail.StartSeconds = .3f;
	Tail.DurationSeconds = .1f;
	Tail.StrengthScale = .7f;
	if (bOrganize)
	{
		Settings.FirstCueStyle.Name = TEXT("Impact");
		Settings.FirstCueStyle.Color = ESonyPadLayerColor::Purple;
		Tail.Style.Name = TEXT("Pulse");
		Tail.Style.Color = ESonyPadLayerColor::Green;
		Tail.Style.bLocked = !bMix;
		Settings.FirstCueMix.bSolo = bMix;
		Tail.Mix.bMute = bMix;
	}
	auto& Audio = Settings.HapticEffect->Settings;
	Audio.SpeakerSamples.SetNumUninitialized(7200);
	for (int32 I = 0; I < Audio.SpeakerSamples.Num(); ++I)
	{
		const float T = I / 48000.f;
		Audio.SpeakerSamples[I] = .9f * FMath::Sin(UE_TWO_PI * 800.f * T) * FMath::Exp(-32.f * T);
	}
	Settings.GripScale = .8f;
	Settings.SpeakerScale = .65f;
	Settings.PanOffset = .25f;
	Feedback.Load(Cue);
	Feedback.SetCursor(.095f);
	Feedback.SnapMilliseconds = 25;
	Feedback.SetLoopRegion(.05f, bMix ? .225f : .375f);
	SyncCueRows();
	if (bOrganize)
	{
		return Feedback.SelectionCount() == 1 && Feedback.CanPlayLoop() && !Feedback.HasEdits() &&
			Feedback.Render(Feedback.LoopRegion()) && Feedback.Response(true).Mode == ESonyPadTriggerMode::Weapon;
	}
	Feedback.SelectAll(true);
	if (!Feedback.CopySelection() || !Feedback.PasteSelection(true) || !Feedback.NudgeSelection(1)) { return false; }
	Feedback.RemoveCue();
	return Feedback.GoToEdit(1) && Feedback.CanRedo() && Feedback.SelectionCount() == 2 &&
		Feedback.CanPlayLoop() && !Feedback.HasEdits() && Feedback.Render(Feedback.LoopRegion()) &&
		Feedback.Plot.Peak[0] > 0.f && Feedback.Plot.Peak[2] > 0.f && Feedback.Response(true).Mode == ESonyPadTriggerMode::Weapon;
}
}

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackDraftTest, "SonyGamepadFeatures.Feedback.Draft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackDraftTest::RunTest(const FString&)
{
	FFeedbackDraft Draft;
	TestTrue(TEXT("An incomplete draft cannot render or save"), !Draft.HasSources() && !Draft.Render() && !Draft.ApplyChanges());
	auto* Asset = NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient);
	auto& Cue = Asset->Settings;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	auto& Fx = Cue.HapticEffect->Settings;
	Fx.Source = ESonyPadHapticSource::Wave;
	Fx.GripSamples = {1.f, -.5f};
	Fx.SpeakerSamples = {1.f};
	Fx.Strength = Fx.SpeakerVolume = .5f;
	Cue.bLoopEffect = true;
	Draft.Load(Asset);
	TestTrue(TEXT("Preview is bounded to two seconds and includes all three channels"),
		Draft.HasSources() && !Draft.HasEdits() && Draft.Plot.DurationMs == 2000.f && Draft.Plot.Peak[0] == .5f &&
		Draft.Plot.Peak[1] == .25f && Draft.Plot.Peak[2] == .5f);
	Draft.Settings().PanOffset = .5f;
	Draft.Settings().SpeakerScale = .5f;
	Draft.Settings().TriggerScale = .5f;
	Draft.Changed();
	TestTrue(TEXT("Changes invalidate the plot, leaving the asset and source tracks intact"),
		Draft.HasEdits() && Draft.bPlotDirty && Draft.Plot.Trace[0].IsEmpty() && Cue.PanOffset == 0.f &&
		Draft.Render() && Draft.Plot.Peak[0] == .25f && Draft.Plot.Peak[2] == .25f && Draft.Response(false).Strength == 2);
	TestTrue(TEXT("Save updates only feedback settings"), Draft.ApplyChanges() && !Draft.HasEdits() && Cue.PanOffset == .5f &&
		Fx.SpeakerVolume == .5f && Fx.Strength == .5f);
	Cue.PanOffset = -.5f;
	TestTrue(TEXT("Concurrent changes prevent overwrite"), Draft.HasConflict() && !Draft.ApplyChanges());
	Draft.Load(Asset);
	TestTrue(TEXT("Reload restored the external version"), !Draft.HasConflict() && Draft.Settings().PanOffset == -.5f);
	Draft.Load(nullptr);
	TestTrue(TEXT("Reset clears the preview and selection"), !Draft.HasEdits() && !Draft.GetAsset() && !Draft.HasSources());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackTimelineDraftTest, "SonyGamepadFeatures.Feedback.TimelineDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackTimelineDraftTest::RunTest(const FString&)
{
	auto* Asset = NewObject<USonyPadFeedback>(GetTransientPackage(), NAME_None, RF_Transient);
	auto& Cue = Asset->Settings;
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.Duration = .2f;
	Cue.TriggerDelaySeconds = .1f;
	Cue.HapticMix = NewObject<USonyPadHapticMix>();
	auto& Row = Cue.HapticMix->Layers.AddDefaulted_GetRef();
	Row.Grip.Source = ESonyPadHapticSource::Wave;
	Row.Grip.GripSamples = {1.f, -1.f, .5f, -.5f};
	Row.Grip.Strength = 1.f;
	Row.bLoop = true;
	Row.Timing.StartDelaySeconds = .05f;
	Row.Timing.DurationSeconds = .1f;
	auto& Voice = Cue.HapticMix->Speaker;
	Voice.Timing = Row.Timing;
	Voice.Volume = 1.f;
	Voice.bLoop = true;
	Voice.Samples = {.5f, .25f};
	Cue.AudioDelaySeconds = .05f;
	FFeedbackDraft Draft;
	Draft.Load(Asset);
	TestTrue(TEXT("Mix and feedback offsets add on both tracks"), Draft.Timeline.Grips.Num() == 1 &&
		Draft.Timeline.Grips[0].Start == 4800 && Draft.Timeline.Speaker.Start == 4800 &&
		Draft.Timeline.Speaker.End == 9600 && Asset->GetFeedbackDuration() == .3f &&
		Draft.Response(false).Mode == ESonyPadTriggerMode::Off);
	Draft.AddCue();
	TestTrue(TEXT("New cues append without modifying the asset"), Draft.Extra() && Draft.TriggerStart() == .3f &&
		Draft.bTimelineValid && Cue.TriggerCues.IsEmpty());
	Draft.TriggerStart() = .25f;
	Draft.Changed();
	TestTrue(TEXT("Conflicting intervals cannot be saved"), !Draft.bTimelineValid && !Draft.ApplyChanges());
	Draft.TriggerStart() = .4f;
	Draft.TriggerDuration() = .1f;
	Draft.Changed();
	TestTrue(TEXT("Timing survives save"), Draft.ApplyChanges() && Asset->GetFeedbackDuration() == .5f);
	Draft.SetCursor(.1f);
	if (!TestTrue(TEXT("Visual play resolves a trigger and the exact audio offset"), Draft.PlayVisual(1.) &&
		Draft.Response(false).Mode == ESonyPadTriggerMode::Feedback && Draft.Plot.Trace[0].Num() &&
		Draft.Plot.Peak[0] == 1.f && Draft.Plot.Peak[2] == .5f && Draft.PlotStart == .1f)) { return false; }
	Draft.TickVisual(1.25);
	Draft.PauseVisual(1.25);
	Draft.TickVisual(3.);
	TestTrue(TEXT("Paused gap"), Draft.bVisualPaused && FMath::IsNearlyEqual(Draft.Cursor, .35f) &&
		Draft.Response(false).Mode == ESonyPadTriggerMode::Off);
	Draft.SetCursor(.45f);
	TestTrue(TEXT("Paused scrub into the second cue"), Draft.Response(true).Mode == ESonyPadTriggerMode::Feedback);
	Draft.PauseVisual(3.);
	Draft.TickVisual(3.1);
	TestTrue(TEXT("Preview returns to the start after the last cue"), !Draft.bVisual && Draft.Cursor == 0.f);
	Draft.RemoveCue();
	TestTrue(TEXT("Removing a cue preserves the first reference"), Draft.SelectedCue == 0 && Draft.HasEdits() &&
		Draft.TriggerAsset() == Cue.TriggerEffect && Draft.Settings().TriggerCues.IsEmpty());
	Draft.Load(Asset);
	TestTrue(TEXT("Reload restores the sequence"), Draft.Settings().TriggerCues.Num() == 1 && !Draft.HasEdits());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackAssetTest, "SonyGamepadFeatures.Feedback.Asset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackAssetTest::RunTest(const FString&)
{
	auto* Factory = NewObject<UDataAssetFactory>();
	Factory->DataAssetClass = USonyPadFeedback::StaticClass();
	auto* Asset = Cast<USonyPadFeedback>(Factory->FactoryCreateNew(USonyPadFeedback::StaticClass(),
		GetTransientPackage(), NAME_None, RF_Transient, nullptr, nullptr));
	if (!TestNotNull(TEXT("Create Sony Feedback through the standard Data Asset factory"), Asset)) { return false; }
	auto& Cue = Asset->Settings;
	FDataValidationContext Validation;
	TestTrue(TEXT("Empty feedback reports a validation error"), !Asset->IsFeedbackValid() &&
		Asset->IsDataValid(Validation) == EDataValidationResult::Invalid && Validation.GetNumErrors() == 1);
	Cue.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Cue.TriggerEffect->Settings.bSeparateRight = true;
	Cue.TriggerEffect->Settings.RightEffect.Preset = ESonyPadTriggerPreset::MachineGun;
	TestFalse(TEXT("A haptic source is required"), Cue.IsValid());
	Cue.HapticEffect = NewObject<USonyPadHapticEffect>();
	Cue.HapticEffect->Settings.SpeakerSamples.SetNumZeroed(48000);
	Cue.bLoopEffect = true;
	Cue.TriggerScale = .8f;
	Cue.GripScale = .6f;
	Cue.SpeakerScale = .2f;
	Cue.PanOffset = -.5f;
	Cue.TriggerDelaySeconds = .25f;
	Cue.AudioDelaySeconds = .1f;
	Cue.TriggerDurationSeconds = .25f;
	auto& Tail = Cue.TriggerCues.AddDefaulted_GetRef();
	Tail.TriggerEffect = Cue.TriggerEffect;
	Tail.StartSeconds = .5f;
	Tail.DurationSeconds = .1f;
	Tail.StrengthScale = .5f;
	FDataValidationContext Valid;
	TestTrue(TEXT("Trigger and haptic sources are valid"), Asset->IsFeedbackValid() &&
		Asset->IsDataValid(Valid) == EDataValidationResult::Valid && Cue.HasGrips() && Cue.HasSpeaker());
	TArray<uint8> Bytes;
	FObjectWriter Writer{Asset, Bytes};
	auto* Copy = NewObject<USonyPadFeedback>();
	FObjectReader Reader{Copy, Bytes};
	TestTrue(TEXT("Round trip references and levels without copying PCM"), !Reader.IsError() && !Writer.IsError() &&
		Bytes.Num() < 4096 && Copy->Settings == Cue);
	TestEqual(TEXT("Infinite loops have an open duration"), Copy->GetFeedbackDuration(), -1.f);
	Tail.StartSeconds = .45f;
	TestFalse(TEXT("Overlaps on the same trigger are rejected"), Asset->IsFeedbackValid());
	Tail.StartSeconds = .5f;
	Cue.AudioDelaySeconds = std::numeric_limits<float>::infinity();
	TestFalse(TEXT("Invalid audio delay"), Asset->IsFeedbackValid());
	Cue.AudioDelaySeconds = .1f;
	Cue.TriggerEffect->Settings.Duration = 0.f;
	TestFalse(TEXT("Source edits invalidate all referencing assets"), Copy->IsFeedbackValid());
	Cue.TriggerEffect->Settings.Duration = 1.f;
	Cue.HapticMix = NewObject<USonyPadHapticMix>();
	Cue.HapticMix->Layers.AddDefaulted();
	TestFalse(TEXT("Ambiguous audio source rejected"), Cue.IsValid());
	Cue.HapticEffect = nullptr;
	TestTrue(TEXT("Grip-only mix accepted"), Cue.IsValid() && !Cue.HasSpeaker() && Cue.HasGrips());
	Cue.HapticMix->Layers[0].Timing.StartDelaySeconds = -1.f;
	TestFalse(TEXT("Invalid timeline rejected"), Cue.IsValid());
	Cue.HapticMix->Layers[0].Timing.StartDelaySeconds = .3f;
	Cue.PanOffset = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("Non-finite level rejected"), Cue.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeedbackNodesTest, "SonyGamepadFeatures.Feedback.Blueprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFeedbackNodesTest::RunTest(const FString&)
{
	using enum ESonyPadResult;
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	for (const TCHAR* Name : {TEXT("CheckFeedback"), TEXT("PlayFeedback"), TEXT("StopFeedback"), TEXT("IsFeedbackPlaying"),
		TEXT("PauseFeedback"), TEXT("ResumeFeedback"), TEXT("SeekFeedback"), TEXT("GetFeedbackPosition")})
	{
		const auto* Node = Player->GetClass()->FindFunctionByName(FName{Name});
		TestTrue(Name, Node && Node->HasAllFunctionFlags(FUNC_BlueprintCallable) &&
			Node->GetMetaData(TEXT("DefaultToSelf")) == TEXT("Owner"));
	}
	FSonyPadFeedbackHandle Handle;
	Handle.Id = FGuid::NewGuid();
	Handle.Audio.Layers.AddDefaulted();
	auto* Asset = NewObject<USonyPadFeedback>();
	TestTrue(TEXT("Missing sources and owners fail before lookup and clear output handles"),
		Player->PlayFeedback(Player, nullptr, Handle) == InvalidArgument && !Handle.Id.IsValid() &&
		Handle.Audio.Layers.IsEmpty() && Player->CheckFeedback(nullptr, Asset) == InvalidArgument &&
		Player->PlayFeedback(Player, Asset, Handle) == InvalidArgument && Player->StopFeedback(nullptr, Handle) == InvalidArgument);
	Asset->Settings.TriggerEffect = NewObject<USonyPadTriggerEffectAsset>();
	Asset->Settings.HapticEffect = NewObject<USonyPadHapticEffect>();
	const auto Original = Asset->Settings;
	TestTrue(TEXT("Invalid scales and fade rejected"), Player->CheckFeedback(Player, Asset, 1.01f) == InvalidArgument &&
		Player->PlayFeedback(Player, Asset, Handle, 1.f, -.1f) == InvalidArgument &&
		Player->PlayFeedback(Player, Asset, Handle, 0.f, 0.f, std::numeric_limits<float>::infinity()) == InvalidArgument &&
		Player->StopFeedback(Player, Handle, 5.1f) == InvalidArgument &&
		Player->PlayFeedback(Player, Asset, Handle, 1.f, 1.f, 1.f, 0, -1.f) == InvalidArgument &&
		Player->SeekFeedback(Player, Handle, -1.f) == InvalidArgument && Player->PauseFeedback(Player, Handle) == StaleHandle &&
		Player->ResumeFeedback(Player, Handle) == StaleHandle);
	TestTrue(TEXT("Silent requests require no hardware and never edit the source"),
		Player->CheckFeedback(Player, Asset, 0.f, 0.f, 0.f) == Success &&
		Player->PlayFeedback(Player, Asset, Handle, 0.f, 0.f, 0.f) == Success && !Handle.Id.IsValid() &&
		!Player->IsFeedbackPlaying(Player, Handle) && Player->StopFeedback(Player, Handle) == StaleHandle &&
		Asset->Settings == Original);
	return true;
}
}
#endif
