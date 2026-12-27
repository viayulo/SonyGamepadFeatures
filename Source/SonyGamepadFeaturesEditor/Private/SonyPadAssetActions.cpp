#include "SonyPadAssetActions.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/ArrayView.h"
#include "Engine/DataAsset.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Internationalization/Text.h"
#include "SonyGamepadTypes.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadQuickPreview.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "SonyPadAssetActions"

namespace SonyPad
{
TConstArrayView<UClass*> AssetTypes()
{
	static UClass* const Types[]{USonyPadHapticEffect::StaticClass(), USonyPadHapticMix::StaticClass(),
		USonyPadTriggerEffectAsset::StaticClass(), USonyPadFeedback::StaticClass()};
	return Types;
}

bool IsSonyAsset(const FAssetData& Data)
{
	return Data.IsValid() && AssetTypes().ContainsByPredicate(
		[&Data](const UClass* Type) { return Data.AssetClassPath == Type->GetClassPathName(); });
}

namespace
{
[[nodiscard]] bool HasOutput(const FDebugView& View)
{
	if (View.bFeedbackActive || View.bGripEffectActive || View.bSpeakerEffectActive || View.MixerPreview || View.MixerSpeaker ||
		View.ActiveTriggerMode[0] != ESonyPadTriggerMode::Off || View.ActiveTriggerMode[1] != ESonyPadTriggerMode::Off) { return true; }
	for (const double Until : View.ActiveUntil) { if (Until > 0.) { return true; } }
	return false;
}
}

FText FBrowserPreview::Play(const UDataAsset& Asset)
{
	const auto& View = Output.View;
	if (HasOutput(View)) { return LOCTEXT("Busy", "Stop the current controller test before previewing another asset."); }
	if (const auto Problem = ControllerPreviewProblem(View, false, false, false)) { return *Problem; }

	auto Result = ESonyPadResult::InvalidArgument;
	if (const auto* Effect = Cast<USonyPadHapticEffect>(&Asset))
	{
		const auto& Settings = Effect->Settings;
		const bool bGrips = Settings.Strength > 0.f;
		const bool bSpeaker = Settings.SpeakerVolume > 0.f && !Settings.SpeakerSamples.IsEmpty();
		if (!bGrips && !bSpeaker) { return LOCTEXT("SilentEffect", "Raise grip strength or speaker volume to preview this effect."); }
		if (const auto Problem = ControllerPreviewProblem(View, false, bGrips, bSpeaker)) { return *Problem; }
		TArray<float> Stereo, Mono;
		if (!Settings.IsValid() || (bGrips && Settings.Generate(Stereo) != ESonyPadResult::Success) ||
			(bSpeaker && Settings.GenerateSpeaker(Mono) != ESonyPadResult::Success))
		{
			return LOCTEXT("BadEffect", "Check the grip and speaker tracks in Grip Haptics.");
		}
		Result = bSpeaker ? Output.PreviewCue(Mono, Stereo) : Output.PreviewGrips(Stereo, false);
	}
	else if (const auto* Mix = Cast<USonyPadHapticMix>(&Asset))
	{
		if (const auto Problem = ControllerPreviewProblem(View, false, true, Mix->Speaker.Enabled())) { return *Problem; }
		Result = Output.PreviewSavedMix(*Mix);
		if (Result == ESonyPadResult::InvalidArgument) { return LOCTEXT("BadMix", "Check the layers in Live Mixer. Enable at least one grip or speaker track."); }
	}
	else if (const auto* Trigger = Cast<USonyPadTriggerEffectAsset>(&Asset))
	{
		if (const auto Problem = ControllerPreviewProblem(View, true, false, false)) { return *Problem; }
		const auto& Settings = Trigger->Settings;
		FSonyPadTriggerEffect Left, Right;
		if (!Settings.Resolve(Left, Right) || (Left.Mode == ESonyPadTriggerMode::Off && Right.Mode == ESonyPadTriggerMode::Off))
		{
			return LOCTEXT("BadTrigger", "Choose an active trigger response and a valid duration in Triggers & Effects.");
		}
		Result = Output.TestTriggers(Left, Right, Settings.Duration, Settings.Target);
	}
	else if (const auto* Feedback = Cast<USonyPadFeedback>(&Asset))
	{
		FFeedbackTimeline Timeline;
		if (!Feedback->Settings.IsValid() || !Timeline.Build(Feedback->Settings) || !Timeline.End)
		{
			return LOCTEXT("BadFeedback", "Check the Feedback sources, timing and output levels. Enable at least one cue or track.");
		}
		const bool bTriggers = Timeline.TriggerEnd(0) || Timeline.TriggerEnd(1);
		if (const auto Problem = ControllerPreviewProblem(View, bTriggers, Timeline.Audio(0), Timeline.Speaker.End != 0))
		{
			return *Problem;
		}
		Result = Output.PreviewFeedback(Feedback->Settings);
	}

	switch (Result)
	{
	case ESonyPadResult::Pending:
	case ESonyPadResult::Success:
		Device = View.Selected;
		PlayingAsset = FSoftObjectPath{&Asset};
		return FText::GetEmpty();
	case ESonyPadResult::InvalidArgument: return LOCTEXT("Invalid", "Check the asset settings and referenced sources in Sony Gamepad Tester.");
	case ESonyPadResult::Busy: return LOCTEXT("Busy", "Stop the current controller test before previewing another asset.");
	case ESonyPadResult::Unsupported: return LOCTEXT("Unsupported", "The selected controller does not support this effect.");
	default: return LOCTEXT("Failed", "Controller preview failed. Check the connection in Tools → Sony Gamepad Tester.");
	}
}

bool FBrowserPreview::Playing() const
{
	return Device && Device == Output.View.Selected && HasOutput(Output.View);
}

void FBrowserPreview::ShowStopButton(const FText& AssetName)
{
	FNotificationInfo Info{FText::Format(LOCTEXT("Playing", "Previewing {0} on controller #{1}"), AssetName, Device)};
	Info.bFireAndForget = false;
	Info.bUseThrobber = false;
	Info.ExpireDuration = 0.f;
	Info.ButtonDetails.Emplace(LOCTEXT("Stop", "Stop"), LOCTEXT("StopTip", "Stop this controller preview."),
		FSimpleDelegate::CreateSP(this, &FBrowserPreview::Stop));
	if (const auto Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Pending);
		Notification = Item;
	}
}

void FBrowserPreview::Stop()
{
	if (Playing()) { Output.Stop(); }
	Device = 0;
	PlayingAsset.Reset();
	if (const auto Item = Notification.Pin()) { Item->ExpireAndFadeout(); }
	Notification.Reset();
}
}

#undef LOCTEXT_NAMESPACE
