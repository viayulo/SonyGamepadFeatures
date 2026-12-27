#include "SonyGamepadTester.h"

#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "SonyGamepadTypes.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadQuickPreview.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
void SSonyGamepadTester::StopQuickPreview()
{
	if (Quick.OnController())
	{
		if (Quick.Page == EQuickPage::Feedback) { Diagnostics().StopFeedback(); }
		else if (Quick.Page == EQuickPage::Grips) { StopGripPreview(); }
		else
		{
			const auto Target = Quick.Triggers[Quick.TriggerIndex].Settings.Target;
			if (Target != ESonyPadTriggerTarget::Right) { Diagnostics().StopSlot(ESlot::Left); }
			if (Target != ESonyPadTriggerTarget::Left) { Diagnostics().StopSlot(ESlot::Right); }
		}
	}
	Quick.ClearPlayback();
	Error.Reset();
	Notice.Reset();
}

void SSonyGamepadTester::SelectPreset(EQuickPage Page, int32 Row)
{
	if (Quick.Page == Page && Quick.Index() == Row) { return; }
	StopQuickPreview();
	const bool bChangePage = Page != Quick.Page;
	if (!Quick.Select(Page, Row)) { return; }
	if (bChangePage)
	{
		Quick.Filter.Reset();
		PresetSearch->SetText(FText::GetEmpty());
		RefreshPresetList();
	}
	QuickDetails->SetContent(PresetDetails());
}

FReply SSonyGamepadTester::PlayPreset(bool bHardware)
{
	if (Workspace != EWorkspace::Simple) { return FReply::Handled(); }
	if (const auto Problem = Quick.Problem(View, Feedback, Quick.Index(), bHardware, bFocused, bPaused))
	{
		Error = Problem->ToString();
		return FReply::Handled();
	}
	StopQuickPreview();
	return HandleResult(Quick.Play(Diagnostics(), Feedback, FPlatformTime::Seconds(), bHardware, bFocused, bPaused));
}

FReply SSonyGamepadTester::EditPreset()
{
	StopQuickPreview();
	// The Advanced button alone restores its previous workspace. Only this explicit action imports a preset.
	if (Quick.Page == EQuickPage::Grips)
	{
		if (!CanDiscardGripDraft()) { return FReply::Handled(); }
		Grip.Load(nullptr);
		Grip.Settings = Quick.Grips[Quick.GripIndex].Settings;
		Grip.Rebuild();
		ChangeWorkspace(EWorkspace::Grips);
	}
	else if (Quick.Page == EQuickPage::Triggers)
	{
		if (!CanDiscardTriggerDraft() || !Trigger.Load(nullptr)) { return FReply::Handled(); }
		Trigger.Settings = Quick.Triggers[Quick.TriggerIndex].Settings;
		Trigger.SelectSide(false);
		SyncTriggerRanges();
		ChangeWorkspace(EWorkspace::Outputs);
	}
	else { ChangeWorkspace(EWorkspace::Feedback); }
	return FReply::Handled();
}

FReply SSonyGamepadTester::SavePreset()
{
	StopQuickPreview();
	if (Quick.Page == EQuickPage::Feedback)
	{
		Feedback.Message.Reset();
		Feedback.Save(true);
		Notice = Feedback.Message;
	}
	else if (Quick.Page == EQuickPage::Grips)
	{
		auto& Draft = Quick.Grips[Quick.GripIndex];
		Draft.Message.Reset();
		Draft.Save(true);
		Notice = Draft.Message;
	}
	else
	{
		auto& Draft = Quick.Triggers[Quick.TriggerIndex];
		Draft.Message.Reset();
		Draft.Save(true);
		Notice = Draft.Message;
	}
	return FReply::Handled();
}

FText SSonyGamepadTester::QuickStatus() const
{
	if (Quick.Playing())
	{
		if (!Quick.OnController()) { return LOCTEXT("VisualPreviewOnlyNoEffectsAre", "Visual preview only. No effects are sent to the controller."); }
		if (Quick.Page == EQuickPage::Triggers)
		{
			const auto Side = Quick.Triggers[Quick.TriggerIndex].Settings.Target;
			return Side == ESonyPadTriggerTarget::Both ? LOCTEXT("SqueezeL2AndR2ToCompare", "Squeeze L2 and R2 to compare the response.") :
				Side == ESonyPadTriggerTarget::Left ? LOCTEXT("SqueezeL2ToFeelTheResponse", "Squeeze L2 to feel the response.") : LOCTEXT("SqueezeR2ToFeelTheResponse", "Squeeze R2 to feel the response.");
		}
		return Quick.Page == EQuickPage::Grips && Quick.bLoopGrips ?
			LOCTEXT("LoopingOnTheSelectedControllerPress", "Looping on the selected controller. Press Stop to end the loop.") : LOCTEXT("PlayingOnTheSelectedController", "Playing on the selected controller.");
	}
	if (!Notice.IsEmpty()) { return FText::FromString(Notice); }
	if (const auto Problem = Quick.Problem(View, Feedback, Quick.Index(), true, bFocused, bPaused))
	{
		return *Problem;
	}
	return LOCTEXT("UseAPlayButtonToTry", "Use a play button to try the effect on the selected controller. Selecting a row stays silent.");
}
}

#undef LOCTEXT_NAMESPACE
