#include "SonyPadQuickPreview.h"

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "SonyPadBackend.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadTriggerEffect.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
namespace
{
// Entries follow the reflected preset indices. The browser and the Advanced grids share the same advice.
const FPresetGuide GripGuides[]{
	{LOCTEXT("LightHit", "Light Hit"), LOCTEXT("ACrispTapForALatch", "A crisp tap for a latch or button"),
		LOCTEXT("LineUpTheTapWithThe", "Line up the tap with the click. Check that two quick presses still feel like two separate events.")},
	{LOCTEXT("HeavyHit", "Heavy Hit"), LOCTEXT("ASharpHitFollowedByA", "A sharp hit followed by a low thump"),
		LOCTEXT("TryThisForALandingOr", "Try this for a landing or recoil. Match the first hit to contact and leave room for the low tail to fade.")},
	{LOCTEXT("Explosion", "Explosion"), LOCTEXT("ADeepImpactWithARough", "A deep impact with a rough tail"),
		LOCTEXT("KeepBothGripsCenteredForWeight", "Keep both grips centered for weight. Lower background vibration if the initial blast gets lost.")},
	{LOCTEXT("MetalTap", "Metal Tap"), LOCTEXT("ABrightStrikeWithAFine", "A bright strike with a fine ring"),
		LOCTEXT("TryADoorBoltOrA", "Try a door bolt or a blade strike. Compare it with Light Hit at the same strength to feel what the ring adds.")},
	{LOCTEXT("Footstep", "Footstep"), LOCTEXT("OneShortFootfall", "One short footfall"),
		LOCTEXT("PlayOnceAtFootContactAlternate", "Play once at foot contact. Alternate the balance slightly left and right, and leave some steps quiet.")},
	{LOCTEXT("Rain", "Rain"), LOCTEXT("ScatteredDropsAcrossBothHands", "Scattered drops across both hands"),
		LOCTEXT("KeepRainLightEnoughToFeel", "Keep rain light enough to feel a nearby impact. Change the seed in Advanced for a different pattern of drops.")},
	{LOCTEXT("Wind", "Wind"), LOCTEXT("ASoftSwellOfRumblingAir", "A soft swell of rumbling air"),
		LOCTEXT("TryALowLevelForA", "Try a low level for a passing gust. Lower the wind under impacts so important cues stay distinct.")},
	{LOCTEXT("SurfaceFriction", "Surface Friction"), LOCTEXT("AShortScrapeOverARough", "A short scrape over a rough surface"),
		LOCTEXT("FavorTheSideTouchingAWall", "Favor the side touching a wall or curb. In gameplay, stop the texture when contact ends.")}
};
const FPresetGuide TriggerGuides[]{
	{LOCTEXT("Soft", "Soft"), LOCTEXT("GentleSpringResistance", "Gentle spring resistance"),
		LOCTEXT("TryALightPullForFrequent", "Try a light pull for frequent actions. Check that partial presses and a long hold still feel comfortable.")},
	{LOCTEXT("Rifle", "Rifle"), LOCTEXT("AFirmPullThatBreaksLate", "A firm pull that breaks late"),
		LOCTEXT("SqueezeSlowlyThenQuicklyMatchThe", "Squeeze slowly, then quickly. Match the release of resistance to the shot and play grip recoil when it fires.")},
	{LOCTEXT("Pulse", "Pulse"), LOCTEXT("FastTicksUnderYourFinger", "Fast ticks under your finger"),
		LOCTEXT("TryASlippingClutchOrA", "Try a slipping clutch or a powered tool. Move the start zone in Advanced to change when the pulses begin.")},
	{LOCTEXT("Bow", "Bow"), LOCTEXT("StrongResistanceLateInTheDraw", "Strong resistance late in the draw"),
		LOCTEXT("LetThePlayerFeelTensionNear", "Let the player feel tension near full draw. Clear resistance on release or cancel. Reserve the grip snap for firing.")},
	{LOCTEXT("Handgun", "Handgun"), LOCTEXT("AShortDistinctBreak", "A short, distinct break"),
		LOCTEXT("TryACameraShutterOrA", "Try a camera shutter or a light weapon. Align the break with the action and require some release before the next shot.")},
	{LOCTEXT("Shotgun", "Shotgun"), LOCTEXT("AHeavyBreakMidwayThrough", "A heavy break midway through"),
		LOCTEXT("CompareWithHandgunOnTheSame", "Compare with Handgun on the same trigger. Lower the strength if repeated shots make the pull tiring.")},
	{LOCTEXT("MachineGun", "Machine Gun"), LOCTEXT("RepeatedRecoilWhilePressed", "Repeated recoil while pressed"),
		LOCTEXT("MatchThePulseRateToThe", "Match the pulse rate to the firing rhythm. Stop on release or reload, and check that individual shots remain clear.")},
	{LOCTEXT("BowDraw", "Bow Draw"), LOCTEXT("TensionFromEarlyInThePull", "Tension from early in the pull"),
		LOCTEXT("TrySteadyResistanceWhileHoldingThe", "Try steady resistance while holding the string. Use a separate grip tick only when the draw changes.")},
	{LOCTEXT("BowTension", "Bow Tension"), LOCTEXT("AFineTremorAtFullDraw", "A fine tremor at full draw"),
		LOCTEXT("StartThisCueWhenTheBow", "Start this cue when the bow reaches full tension. Cancel it without a release snap if the player lowers the bow.")},
	{LOCTEXT("Chainsaw", "Chainsaw"), LOCTEXT("AFastSustainedToolBuzz", "A fast, sustained tool buzz"),
		LOCTEXT("UseTheTriggerForTheRunning", "Use the trigger for the running motor. Add a distinct grip impact only when the blade makes contact.")},
	{LOCTEXT("Accelerator", "Accelerator"), LOCTEXT("LightPressureThroughThePull", "Light pressure through the pull"),
		LOCTEXT("TryR2ForPedalEffortPut", "Try R2 for pedal effort. Put road texture in the grips and stop that texture when the wheels leave the ground.")},
	{LOCTEXT("Brake", "Brake"), LOCTEXT("FirmPedalResistanceNearRest", "Firm pedal resistance near rest"),
		LOCTEXT("TryL2ForBrakingEffortTest", "Try L2 for braking effort. Test gentle and hard stops and check the player can still feather the pedal.")}
};
static_assert(UE_ARRAY_COUNT(GripGuides) == static_cast<int32>(ESonyPadGripPreset::SurfaceFriction) + 1);
static_assert(UE_ARRAY_COUNT(TriggerGuides) == static_cast<int32>(ESonyPadTriggerPreset::Brake) + 1);
}

TConstArrayView<FPresetGuide> PresetGuides(EQuickPage Page)
{
	if (Page == EQuickPage::Grips) { return GripGuides; }
	if (Page == EQuickPage::Triggers) { return TriggerGuides; }
	return {};
}

bool FPresetGuide::Matches(const FString& Query) const
{
	// Keep English design terms searchable alongside the active translation.
	const auto Contains = [&Query](const FText& Field)
	{
		const FString* Source = FTextInspector::GetSourceString(Field);
		return Field.ToString().Contains(Query) || (Source && Source->Contains(Query));
	};
	return Query.IsEmpty() || Contains(Name) || Contains(Feel) || Contains(Tip);
}

FText FPresetGuide::Tooltip() const
{
	return FText::Format(INVTEXT("{0}\n{1}"), Feel, Tip);
}

FQuickPreview::FQuickPreview()
{
	Grips.SetNum(UE_ARRAY_COUNT(GripGuides));
	Triggers.SetNum(UE_ARRAY_COUNT(TriggerGuides));
	for (int32 I = 0; I < Grips.Num(); ++I) { InitializeGrip(I); }
	for (int32 I = 0; I < Triggers.Num(); ++I) { InitializeTrigger(I); }
}

void FQuickPreview::InitializeGrip(int32 Row)
{
	auto& Draft = Grips[Row];
	Draft.Settings = {};
	Draft.Settings.Preset = static_cast<ESonyPadGripPreset>(Row);
	Draft.Rebuild();
}

void FQuickPreview::InitializeTrigger(int32 Row)
{
	auto& Draft = Triggers[Row];
	const auto Preset = static_cast<ESonyPadTriggerPreset>(Row);
	Draft.Settings = {};
	Draft.Settings.Target = Preset == ESonyPadTriggerPreset::Brake ? ESonyPadTriggerTarget::Left : ESonyPadTriggerTarget::Right;
	Draft.UsePreset(Preset);
}

int32 FQuickPreview::Index() const
{
	return Page == EQuickPage::Grips ? GripIndex : Page == EQuickPage::Triggers ? TriggerIndex : INDEX_NONE;
}

bool FQuickPreview::Matches(int32 Row) const
{
	const auto Guides = PresetGuides(Page);
	return Guides.IsValidIndex(Row) && Guides[Row].Matches(Filter);
}

int32 FQuickPreview::MatchCount() const
{
	int32 Count = 0;
	for (const auto& Guide : PresetGuides(Page)) { Count += Guide.Matches(Filter) ? 1 : 0; }
	return Count;
}

bool FQuickPreview::Select(EQuickPage Next, int32 Row)
{
	if (Playing() || (Next == EQuickPage::Feedback ? Row != INDEX_NONE : !PresetGuides(Next).IsValidIndex(Row))) { return false; }
	if (Next == EQuickPage::Grips) { GripIndex = Row; }
	if (Next == EQuickPage::Triggers) { TriggerIndex = Row; }
	Page = Next;
	return true;
}

void FQuickPreview::ResetPreset()
{
	if (Playing()) { return; }
	if (Page == EQuickPage::Grips) { InitializeGrip(GripIndex); }
	if (Page == EQuickPage::Triggers) { InitializeTrigger(TriggerIndex); }
}

TOptional<FText> FQuickPreview::Problem(const FDebugView& View, const FFeedbackDraft& Feedback, int32 Row,
	bool bHardware, bool bFocused, bool bPaused) const
{
	if (bPaused) { return LOCTEXT("StopPlayOrSimulateToPreview", "Stop Play or Simulate to preview an effect."); }
	if (!bFocused) { return LOCTEXT("BringTheTesterToTheForeground", "Bring the tester to the foreground to preview."); }
	if (Page == EQuickPage::Feedback)
	{
		if (!Feedback.HasSources()) { return LOCTEXT("ChooseASonyFeedbackAssetOr", "Choose a Sony Feedback asset or build one in Advanced."); }
		if (!Feedback.bTimelineValid) { return LOCTEXT("CheckCueTimingAndSourcesIn", "Check cue timing and sources in Advanced."); }
		if (!Feedback.Timeline.End) { return LOCTEXT("RaiseAnOutputLevelOrUnmute", "Raise an output level or unmute a cue in Advanced."); }
	}
	else if (!PresetGuides(Page).IsValidIndex(Row)) { return LOCTEXT("ChooseAPreset", "Choose a preset."); }
	else if (Page == EQuickPage::Grips && (Grips[Row].Samples.IsEmpty() || Grips[Row].Settings.Strength <= 0.f))
	{
		return LOCTEXT("RaiseTheGripStrengthToPreview", "Raise the grip strength to preview this preset.");
	}
	if (!bHardware) { return {}; }
	const bool bFeedback = Page == EQuickPage::Feedback;
	const auto& Timeline = Feedback.Timeline;
	const bool bTrigger = Page == EQuickPage::Triggers || (bFeedback && (Timeline.TriggerEnd(0) || Timeline.TriggerEnd(1)));
	const bool bSpeaker = bFeedback && Timeline.Speaker.End;
	const bool bGrips = Page == EQuickPage::Grips || (bFeedback && Timeline.GripEnd) || bSpeaker;
	return ControllerPreviewProblem(View, bTrigger, bGrips, bSpeaker);
}

TOptional<FText> ControllerPreviewProblem(const FDebugView& View, bool bTrigger, bool bGrips, bool bSpeaker)
{
	if (!View.Selected)
	{
		return View.Devices.IsEmpty() ? LOCTEXT("ConnectAndSelectADualSenseOr", "Connect and select a DualSense or DualSense Edge to feel the preview.")
			: LOCTEXT("SelectAControllerInToolsSony", "Select a controller in Tools → Sony Gamepad Tester, then preview again.");
	}
	if (View.Caps.Model == ESonyPadModel::DualShock4) { return LOCTEXT("UseADualSenseOrDualSenseEdge", "Use a DualSense or DualSense Edge for these effects. Try rumble in Advanced for DUALSHOCK 4."); }
	if (bTrigger && !View.Caps.bAdaptiveTriggers) { return LOCTEXT("AdaptiveTriggersAreUnavailableOnThis", "Adaptive triggers are unavailable on this controller."); }
	if (bGrips && !View.Caps.bWaveformHaptics) { return LOCTEXT("GripPlaybackNeedsSonyPadEnableHapticsAndA", "Grip playback needs -SonyPadEnableHaptics and a working controller audio connection."); }
	if (bSpeaker && !bGrips && !View.Caps.bSpeaker) { return LOCTEXT("ControllerSpeakerUnavailableUnplugTheHeadset", "Controller speaker unavailable. Unplug the headset and check the audio connection."); }
	if (bSpeaker && bGrips && (!View.Caps.bSpeaker || !View.Caps.bSynchronizedAudio))
	{
		return LOCTEXT("TheSpeakerNeedsSynchronizedAudioUnplug", "The speaker needs synchronized audio. Unplug the headset or lower Speaker to zero.");
	}
	if (bGrips && View.bSlotContinuous[static_cast<int32>(ESlot::TestRumble)]) { return LOCTEXT("StopRumbleBeforePlayingGripVibration", "Stop rumble before playing grip vibration."); }
	return {};
}

ESonyPadResult FQuickPreview::Play(IDiagnostics& Output, const FFeedbackDraft& Feedback, double Now,
	bool bHardware, bool bFocused, bool bPaused)
{
	if (Playing()) { return ESonyPadResult::Busy; }
	if (Problem(Output.View, Feedback, Index(), bHardware, bFocused, bPaused)) { return ESonyPadResult::InvalidArgument; }
	// Validate large sample arrays once on play. The inspector already does this for controller playback.
	if (!bHardware && Page == EQuickPage::Feedback && !Feedback.Settings().IsValid()) { return ESonyPadResult::InvalidArgument; }
	auto Result = ESonyPadResult::Success;
	if (bHardware)
	{
		if (Page == EQuickPage::Grips) { Result = Output.PreviewGrips(Grips[GripIndex].Samples, bLoopGrips); }
		else if (Page == EQuickPage::Triggers)
		{
			const auto& Settings = Triggers[TriggerIndex].Settings;
			FSonyPadTriggerEffect Left, Right;
			if (!Settings.Resolve(Left, Right)) { return ESonyPadResult::InvalidArgument; }
			Result = Output.TestTriggers(Left, Right, Settings.Duration, Settings.Target);
		}
		else { Result = Output.PreviewFeedback(Feedback.Settings()); }
	}
	if (Result == ESonyPadResult::Success || Result == ESonyPadResult::Pending)
	{
		DeviceId = bHardware ? Output.View.Selected : 0;
		Started = Now;
		bPlaying = true;
	}
	return Result;
}

float FQuickPreview::Seconds(const FFeedbackDraft& Feedback) const
{
	if (Page == EQuickPage::Grips) { return Grips[GripIndex].Plot.DurationMs * .001f; }
	if (Page == EQuickPage::Triggers) { return Triggers[TriggerIndex].Settings.Duration; }
	return Feedback.Timeline.End == MAX_int64 ? -1.f : FFeedbackTimeline::Seconds(Feedback.Timeline.End);
}

void FQuickPreview::Tick(const FDebugView& View, const FFeedbackDraft& Feedback, double Now)
{
	if (!Playing()) { return; }
	if (OnController() && (DeviceId != View.Selected ||
		(Page == EQuickPage::Feedback && !View.bFeedbackActive) ||
		(Page == EQuickPage::Grips && !View.bGripEffectActive) ||
		(Page == EQuickPage::Triggers && View.ActiveTriggerMode[0] == ESonyPadTriggerMode::Off &&
			View.ActiveTriggerMode[1] == ESonyPadTriggerMode::Off)))
	{
		ClearPlayback();
		return;
	}
	const float Length = Seconds(Feedback);
	const double Elapsed = OnController() && Page == EQuickPage::Feedback ? View.FeedbackSeconds : FMath::Max(0., Now - Started);
	const bool bRepeating = Page == EQuickPage::Grips && bLoopGrips;
	if (!OnController() && !bRepeating && Length >= 0.f && Elapsed >= Length) { ClearPlayback(); return; }
	const double Time = bRepeating && Length > 0.f ? FMath::Fmod(Elapsed, double(Length)) : Elapsed;
	Position = static_cast<float>(Time);
	Fraction = Length > 0.f ? FMath::Min(1.f, static_cast<float>(Time / Length)) : 0.f;
	if (Page == EQuickPage::Grips) { Grips[GripIndex].Plot.CursorMs = static_cast<float>(Time * 1000.); }
}

void FQuickPreview::ClearPlayback()
{
	if (Page == EQuickPage::Grips) { Grips[GripIndex].Plot.CursorMs = -1.f; }
	bPlaying = false;
	DeviceId = 0;
	Fraction = 0.f;
	Position = 0.f;
}
}

#undef LOCTEXT_NAMESPACE
