#include "SonyGamepadLocalPlayerSubsystem.h"

#include "Engine/LocalPlayer.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackPlayback.h"
#include "SonyPadGripMixer.h"
#include "SonyPadGrips.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadInput.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadTriggerEffect.h"
#include "UObject/Object.h"

using namespace SonyPad;

void USonyGamepadLocalPlayerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Players.AddUnique(this);
}

void USonyGamepadLocalPlayerSubsystem::Deinitialize()
{
	if (const auto Device = Input.Pin())
	{
		Device->ReleasePlayer(*this);
	}
	Players.Remove(this);
	Super::Deinitialize();
}

void USonyGamepadLocalPlayerSubsystem::PlayerControllerChanged(APlayerController* NewPlayerController)
{
	Super::PlayerControllerChanged(NewPlayerController);
	if (const auto Device = Input.Pin())
	{
		Device->ReleasePlayer(*this);
	}
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::BeginPairing()
{
	const auto Device = Input.Pin();
	return Device ? Device->BeginPairing(*this) : ESonyPadResult::Unsupported;
}

void USonyGamepadLocalPlayerSubsystem::CancelPairing()
{
	if (const auto Device = Input.Pin(); Device && Device->PairingPlayer.Get() == this)
	{
		Device->CancelPairing();
	}
}

TArray<FSonyPadCapabilities> USonyGamepadLocalPlayerSubsystem::GetDevices() const
{
	TArray<FSonyPadCapabilities> Result;
	if (const auto Device = Input.Pin())
	{
		for (const FConnection& Connection : Device->Connections)
		{
			if (Connection.User.IsValid() && Connection.User == GetLocalPlayer()->GetPlatformUserId())
			{
				Result.Add(Connection.Capabilities());
			}
		}
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::GetCapabilities(FSonyPadHandle Handle, FSonyPadCapabilities& Capabilities) const
{
	Capabilities = {};
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection, false) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		Capabilities = Connection->Capabilities();
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::GetDeviceStatus(FSonyPadHandle Handle, FSonyPadDeviceStatus& Status) const
{
	Status = {};
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection, false) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		Status = Connection->Pad->DeviceStatus();
		return Status.bValid ? ESonyPadResult::Success : ESonyPadResult::Unsupported;
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SelectDevice(FSonyPadHandle Handle)
{
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection, false) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		Device->Select(*Connection);
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::Recenter(FSonyPadHandle Handle)
{
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		if (!Connection->Pad->Caps.bGyroscope)
		{
			return ESonyPadResult::Unsupported;
		}
		Connection->Input.Recenter();
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::GetOrientation(FSonyPadHandle Handle, FQuat& Orientation) const
{
	Orientation = FQuat::Identity;
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		if (!Connection->Pad->Caps.bGyroscope)
		{
			return ESonyPadResult::Unsupported;
		}
		Orientation = Connection->Input.Orientation;
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::ResetOrientation(FSonyPadHandle Handle)
{
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		if (!Connection->Pad->Caps.bGyroscope)
		{
			return ESonyPadResult::Unsupported;
		}
		Connection->Input.ResetOrientation();
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SetMotionFilters(FSonyPadHandle Handle,
	bool bEnableTiltCorrection, bool bEnableGyroDeadband)
{
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		if (!Connection->Pad->Caps.bGyroscope)
		{
			return ESonyPadResult::Unsupported;
		}
		Connection->Input.SetMotionFilters(bEnableTiltCorrection, bEnableGyroDeadband);
	}
	return Result;
}

namespace
{
[[nodiscard]] ESonyPadResult ResolveSelected(const USonyGamepadLocalPlayerSubsystem& Player, FConnection*& Connection)
{
	const auto Device = Input.Pin();
	if (!Device)
	{
		return ESonyPadResult::Unsupported;
	}
	const ULocalPlayer* Local = Player.GetLocalPlayer();
	return Local ? Device->Resolve(Player, Device->SelectedHandle(Local->GetPlatformUserId()), Connection)
		: ESonyPadResult::Unpaired;
}

template <typename TEffect>
[[nodiscard]] ESonyPadResult PlayGenerated(const USonyGamepadLocalPlayerSubsystem& Player, UObject* Owner,
	const TEffect& Effect, int32 Priority)
{
	if (!IsValid(Owner) || !Effect.IsValid())
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (Effect.Strength == 0.f)
	{
		return ESonyPadResult::Success;
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(Player, Connection);
	if (!Connection)
	{
		return Result;
	}
	if (!Connection->Pad->Caps.bWaveformHaptics)
	{
		return ESonyPadResult::Unsupported;
	}
	TArray<float> Samples;
	Effect.Render(Samples);
	return Connection->Effects.PlayGrips(*Connection->Pad, Samples, Owner, Priority, FPlatformTime::Seconds());
}

[[nodiscard]] ESonyPadResult PlayTriggers(const USonyGamepadLocalPlayerSubsystem& Player, UObject* Owner,
	const FSonyPadTriggerSettings& Settings, float StrengthScale, float DurationOverride, int32 Priority)
{
	FSonyPadTriggerEffect Left, Right;
	if (!IsValid(Owner) || !Settings.Resolve(Left, Right, StrengthScale) ||
		!FMath::IsFinite(DurationOverride) || DurationOverride < 0.f || DurationOverride > 60.f)
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (StrengthScale == 0.f) { return ESonyPadResult::Success; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(Player, Connection);
	const float Duration = DurationOverride > 0.f ? DurationOverride : Settings.Duration;
	return Connection ? Connection->Effects.ApplyTriggers(*Connection->Pad, Left, Right, Owner, Duration, Priority,
		FPlatformTime::Seconds(), Settings.Target) : Result;
}

ESonyPadResult Apply(const USonyGamepadLocalPlayerSubsystem& Player, FSonyPadHandle Handle, UObject* Owner,
	FOutput Output, float Duration, int32 Priority)
{
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(Player, Handle, Connection) : ESonyPadResult::Unsupported;
	return Connection ? Connection->Effects.Apply(*Connection->Pad, Output, Owner, Duration, Priority, FPlatformTime::Seconds()) : Result;
}
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SetLightBar(FSonyPadHandle Handle, UObject* Owner,
	FColor Color, float Duration, int32 Priority)
{
	FOutput Output;
	Output.Color = Color;
	return Apply(*this, Handle, Owner, Output, Duration, Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SetTriggerEffect(FSonyPadHandle Handle, UObject* Owner,
	ESonyPadTrigger Trigger, FSonyPadTriggerEffect Effect, float Duration, int32 Priority)
{
	FOutput Output;
	Output.Slot = Trigger == ESonyPadTrigger::Left ? ESlot::Left : ESlot::Right;
	Output.Trigger = Effect;
	return Apply(*this, Handle, Owner, Output, Duration, Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SetTriggerEffects(FSonyPadHandle Handle, UObject* Owner,
	FSonyPadTriggerEffect LeftEffect, FSonyPadTriggerEffect RightEffect, float Duration, int32 Priority)
{
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection) : ESonyPadResult::Unsupported;
	return Connection ? Connection->Effects.ApplyTriggers(*Connection->Pad, LeftEffect, RightEffect, Owner, Duration, Priority,
		FPlatformTime::Seconds()) : Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayTriggerPreset(UObject* Owner, ESonyPadTriggerPreset Preset,
	ESonyPadTriggerTarget Target, float Duration, float StrengthScale, int32 Priority)
{
	FSonyPadTriggerSettings Settings;
	Settings.Target = Target;
	Settings.Duration = Duration;
	Settings.Effect.Preset = Preset;
	return PlayTriggers(*this, Owner, Settings, StrengthScale, 0.f, Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayTriggerPresetPair(UObject* Owner, ESonyPadTriggerPreset LeftPreset,
	ESonyPadTriggerPreset RightPreset, float Duration, float StrengthScale, int32 Priority)
{
	FSonyPadTriggerSettings Settings;
	Settings.Duration = Duration;
	Settings.Target = ESonyPadTriggerTarget::Both;
	Settings.bSeparateRight = true;
	Settings.Effect.Preset = LeftPreset;
	Settings.RightEffect.Preset = RightPreset;
	return PlayTriggers(*this, Owner, Settings, StrengthScale, 0.f, Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayTriggerEffect(UObject* Owner, const USonyPadTriggerEffectAsset* Effect,
	float StrengthScale, float DurationOverride, int32 Priority)
{
	return IsValid(Effect) ? PlayTriggers(*this, Owner, Effect->Settings, StrengthScale, DurationOverride, Priority)
		: ESonyPadResult::InvalidArgument;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopTriggerEffect(UObject* Owner, ESonyPadTriggerTarget Target)
{
	if (!IsValid(Owner) || Target > ESonyPadTriggerTarget::Both) { return ESonyPadResult::InvalidArgument; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	return Connection ? Connection->Effects.StopTriggers(*Connection->Pad, Owner, Target) : Result;
}

namespace
{
[[nodiscard]] ESonyPadResult SubmitFeedback(const USonyGamepadLocalPlayerSubsystem& Player, UObject* Owner,
	const USonyPadFeedback* Feedback, FSonyPadFeedbackHandle* Playback, float TriggerScale, float GripScale,
	float SpeakerScale, int32 Priority, float StartSeconds)
{
	if (Playback) { *Playback = {}; }
	if (!IsValid(Owner) || !IsValid(Feedback)) { return ESonyPadResult::InvalidArgument; }
	const FFeedbackRequest Request{Feedback->Settings, TriggerScale, GripScale, SpeakerScale, StartSeconds};
	if (!Request.bValid) { return ESonyPadResult::InvalidArgument; }
	if (Request.Silent()) { return ESonyPadResult::Success; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(Player, Connection);
	if (!Connection) { return Result; }
	const double Now = FPlatformTime::Seconds();
	return Playback ? Connection->Effects.PlayFeedback(*Connection->Pad, Owner, Request, *Playback, Priority, Now)
		: Connection->Effects.CheckFeedback(*Connection->Pad, Owner, Request, Priority, Now);
}

[[nodiscard]] ESonyPadResult ChangePlayback(const USonyGamepadLocalPlayerSubsystem& Player, UObject* Owner,
	const FSonyPadFeedbackHandle& Playback, EFeedbackControl Control, float Seconds = 0.f)
{
	if (!IsValid(Owner) || FFeedbackTimeline::Frames(Seconds) < 0) { return ESonyPadResult::InvalidArgument; }
	if (!Playback.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(Player, Connection);
	return Connection ? Connection->Effects.ControlFeedback(*Connection->Pad, Owner, Playback, Control,
		FPlatformTime::Seconds(), Seconds) : Result;
}
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::CheckFeedback(UObject* Owner, const USonyPadFeedback* Feedback,
	float TriggerScale, float GripScale, float SpeakerScale, int32 Priority, float StartSeconds) const
{
	return SubmitFeedback(*this, Owner, Feedback, nullptr, TriggerScale, GripScale, SpeakerScale, Priority, StartSeconds);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayFeedback(UObject* Owner, const USonyPadFeedback* Feedback,
	FSonyPadFeedbackHandle& Playback, float TriggerScale, float GripScale, float SpeakerScale, int32 Priority, float StartSeconds)
{
	return SubmitFeedback(*this, Owner, Feedback, &Playback, TriggerScale, GripScale, SpeakerScale, Priority, StartSeconds);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PauseFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback)
{
	return ChangePlayback(*this, Owner, Playback, EFeedbackControl::Pause);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::ResumeFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback)
{
	return ChangePlayback(*this, Owner, Playback, EFeedbackControl::Resume);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SeekFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	float PositionSeconds)
{
	return ChangePlayback(*this, Owner, Playback, EFeedbackControl::Seek, PositionSeconds);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::GetFeedbackPosition(UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	float& PositionSeconds, bool& bPaused) const
{
	PositionSeconds = 0.f;
	bPaused = false;
	if (!IsValid(Owner)) { return ESonyPadResult::InvalidArgument; }
	if (!Playback.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	return Connection ? Connection->Effects.FeedbackPosition(Owner, Playback, FPlatformTime::Seconds(),
		PositionSeconds, bPaused) : Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopFeedback(UObject* Owner, const FSonyPadFeedbackHandle& Playback,
	float FadeOutSeconds)
{
	if (!IsValid(Owner) || !FMath::IsFinite(FadeOutSeconds) || FadeOutSeconds < 0.f || FadeOutSeconds > Grips::MaxSeconds)
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (!Playback.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	return Connection ? Connection->Effects.StopFeedback(*Connection->Pad, Owner, Playback, FadeOutSeconds) : Result;
}

bool USonyGamepadLocalPlayerSubsystem::IsFeedbackPlaying(UObject* Owner, const FSonyPadFeedbackHandle& Playback) const
{
	FConnection* Connection = nullptr;
	return IsValid(Owner) && Playback.Id.IsValid() && ResolveSelected(*this, Connection) == ESonyPadResult::Success &&
		Connection && Connection->Effects.IsFeedbackPlaying(Owner, Playback, FPlatformTime::Seconds());
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayHapticWaveform(FSonyPadHandle Handle, UObject* Owner,
	const TArray<float>& Samples, int32 Priority)
{
	if (Samples.IsEmpty() || Samples.Num() % 2 != 0 || Samples.Num() > Grips::MaxClipFrames * 2 ||
		Samples.ContainsByPredicate([](float Value) { return !FMath::IsFinite(Value); }))
	{
		return ESonyPadResult::InvalidArgument;
	}
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection) : ESonyPadResult::Unsupported;
	return Connection ? Connection->Effects.PlayGrips(*Connection->Pad, Samples, Owner, Priority,
		FPlatformTime::Seconds()) : Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayGripPreset(UObject* Owner, ESonyPadGripPreset Preset,
	float Strength, float Pan, int32 Priority, int32 Seed)
{
	return PlayGenerated(*this, Owner, Grips::FPreset{Preset, Strength, Pan, Seed}, Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayGripPulse(UObject* Owner, float FrequencyHz, float Duration,
	float Strength, float Pan, float Decay, int32 Priority)
{
	return PlayGenerated(*this, Owner, Grips::FPulse{FrequencyHz, Duration, Strength, Pan, Decay}, Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayGripEffect(UObject* Owner, const USonyPadHapticEffect* Effect,
	float StrengthScale, float PanOffset, int32 Priority)
{
	if (!IsValid(Owner) || !IsValid(Effect) || !Effect->Settings.IsGripValid() || !Grips::ValidLevels(StrengthScale, PanOffset))
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (Effect->Settings.Strength * StrengthScale == 0.f)
	{
		return ESonyPadResult::Success;
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (!Connection || !Connection->Pad->Caps.bWaveformHaptics)
	{
		return Connection ? ESonyPadResult::Unsupported : Result;
	}
	TArray<float> Stereo;
	const auto Generated = Effect->Settings.Generate(Stereo, StrengthScale, PanOffset);
	return Generated == ESonyPadResult::Success ? Connection->Effects.PlayGrips(*Connection->Pad, Stereo, Owner,
		Priority, FPlatformTime::Seconds()) : Generated;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlaySynchronizedEffect(UObject* Owner,
	const USonyPadHapticEffect* Effect, float StrengthScale, float SpeakerScale, float PanOffset, int32 Priority)
{
	if (!IsValid(Owner) || !IsValid(Effect) || !Effect->Settings.IsValid() || Effect->Settings.SpeakerSamples.IsEmpty() ||
		!Grips::ValidLevels(StrengthScale, PanOffset) || !Grips::ValidLevels(SpeakerScale, 0.f))
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (Effect->Settings.Strength * StrengthScale == 0.f && Effect->Settings.SpeakerVolume * SpeakerScale == 0.f)
	{
		return ESonyPadResult::Success;
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (!Connection || !Connection->Pad->Caps.bSynchronizedAudio)
	{
		return Connection ? ESonyPadResult::Unsupported : Result;
	}
	TArray<float> Stereo, Mono;
	if (Effect->Settings.Generate(Stereo, StrengthScale, PanOffset) != ESonyPadResult::Success ||
		Effect->Settings.GenerateSpeaker(Mono, SpeakerScale) != ESonyPadResult::Success)
	{
		return ESonyPadResult::InvalidArgument;
	}
	return Connection->Effects.PlaySynchronized(*Connection->Pad, Mono, Stereo, Owner, Priority, FPlatformTime::Seconds());
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopSynchronizedEffect(UObject* Owner)
{
	if (!IsValid(Owner))
	{
		return ESonyPadResult::InvalidArgument;
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (Connection)
	{
		Connection->Effects.StopSlot(*Connection->Pad, ESlot::Speaker, Owner);
		Connection->Effects.StopSlot(*Connection->Pad, ESlot::Haptics, Owner);
	}
	return Result;
}

namespace
{
template <typename TGenerate>
[[nodiscard]] ESonyPadResult StartGripLayer(const USonyGamepadLocalPlayerSubsystem& Player, UObject* Owner,
	FSonyPadGripLayerHandle& Layer, const FGripLayerParams& Params, TGenerate Generate)
{
	Layer = {};
	if (!IsValid(Owner) || !Params.IsValid()) { return ESonyPadResult::InvalidArgument; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(Player, Connection);
	if (!Connection) { return Result; }
	if (!Connection->Pad->Caps.bWaveformHaptics) { return ESonyPadResult::Unsupported; }
	TArray<float> Stereo;
	if (!Generate(Stereo)) { return ESonyPadResult::InvalidArgument; }
	return Connection->Effects.PlayLayer(*Connection->Pad, Owner, MoveTemp(Stereo), Params, Layer, FPlatformTime::Seconds());
}
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayGripLayer(UObject* Owner, const USonyPadHapticEffect* Effect,
	FSonyPadGripLayerHandle& Layer, bool bLoop, float StrengthScale, float PanOffset, float FadeInSeconds, int32 Priority)
{
	if (!IsValid(Effect) || !Effect->Settings.IsGripValid())
	{
		Layer = {};
		return ESonyPadResult::InvalidArgument;
	}
	const auto& Settings = Effect->Settings;
	// Bake the authored strength once and leave balance to the mixer so it can pan across either grip.
	return StartGripLayer(*this, Owner, Layer,
		{StrengthScale, PanOffset, Settings.Pan, FadeInSeconds, Priority, bLoop, {}, Settings.ActiveGripLoop()},
		[&Settings](TArray<float>& Stereo) { return Settings.Generate(Stereo, 1.f, -Settings.Pan) == ESonyPadResult::Success; });
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayGripPresetLayer(UObject* Owner, ESonyPadGripPreset Preset,
	FSonyPadGripLayerHandle& Layer, bool bLoop, float Strength, float Pan, float FadeInSeconds, int32 Priority, int32 Seed)
{
	const Grips::FPreset Source{Preset, 1.f, 0.f, Seed};
	if (!Source.IsValid())
	{
		Layer = {};
		return ESonyPadResult::InvalidArgument;
	}
	return StartGripLayer(*this, Owner, Layer, {Strength, Pan, 0.f, FadeInSeconds, Priority, bLoop},
		[&Source](TArray<float>& Stereo) { Source.Render(Stereo); return true; });
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayGripWaveformLayer(UObject* Owner, const TArray<float>& Samples,
	FSonyPadGripLayerHandle& Layer, bool bLoop, float StrengthScale, float Pan, float FadeInSeconds, int32 Priority)
{
	if (!Grips::ValidClip(Samples, 2))
	{
		Layer = {};
		return ESonyPadResult::InvalidArgument;
	}
	return StartGripLayer(*this, Owner, Layer, {StrengthScale, Pan, 0.f, FadeInSeconds, Priority, bLoop},
		[&Samples](TArray<float>& Stereo) { Stereo = Samples; return true; });
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlayHapticMix(UObject* Owner, const USonyPadHapticMix* Mix,
	FSonyPadHapticMixHandle& Playback, float StrengthScale, float PanOffset, float FadeInSeconds)
{
	Playback = {};
	const FGripLayerParams Params{StrengthScale, PanOffset, 0.f, FadeInSeconds};
	if (!IsValid(Owner) || !IsValid(Mix) || !Params.IsValid() || !Mix->AreGripsValid())
	{
		return ESonyPadResult::InvalidArgument;
	}
	const bool bSolo = Mix->HasSolo();
	if (StrengthScale == 0.f || !Mix->Layers.ContainsByPredicate([bSolo](const auto& Row) { return Row.Enabled(bSolo); }))
	{
		return ESonyPadResult::Success;
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	return Connection ? Connection->Effects.PlayMix(*Connection->Pad, Owner, *Mix, Playback, StrengthScale,
		PanOffset, FadeInSeconds, FPlatformTime::Seconds()) : Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlaySynchronizedMix(UObject* Owner, const USonyPadHapticMix* Mix,
	FSonyPadHapticMixHandle& Playback, float StrengthScale, float SpeakerScale, float PanOffset, float FadeInSeconds,
	int32 Priority)
{
	Playback = {};
	const FGripLayerParams Params{StrengthScale, PanOffset, 0.f, FadeInSeconds};
	if (!IsValid(Owner) || !IsValid(Mix) || !Params.IsValid() || !Grips::ValidLevels(SpeakerScale, 0.f) ||
		!Mix->IsMixValid() || Mix->Speaker.Samples.IsEmpty())
	{
		return ESonyPadResult::InvalidArgument;
	}
	const auto& Speaker = Mix->Speaker;
	if (!Speaker.Enabled() || SpeakerScale == 0.f)
	{
		return PlayHapticMix(Owner, Mix, Playback, StrengthScale, PanOffset, FadeInSeconds);
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (!Connection) { return Result; }
	if (!Connection->Pad->Caps.bSynchronizedAudio) { return ESonyPadResult::Unsupported; }
	auto Voice = FMixSpeaker::Create(Speaker.Samples, Speaker.Volume, Speaker.bLoop, SpeakerScale, FadeInSeconds,
		Speaker.Timing, Speaker.WaveLoop);
	if (!Voice) { return ESonyPadResult::InvalidArgument; }
	return Connection->Effects.PlayMix(*Connection->Pad, Owner, *Mix, Playback, StrengthScale, PanOffset,
		FadeInSeconds, FPlatformTime::Seconds(), MoveTemp(Voice), Priority);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::SetHapticMixSpeakerScale(UObject* Owner,
	const FSonyPadHapticMixHandle& Playback, float SpeakerScale, float FadeSeconds)
{
	if (!IsValid(Owner) || !Grips::ValidLevels(SpeakerScale, 0.f) || !FMath::IsFinite(FadeSeconds) ||
		FadeSeconds < 0.f || FadeSeconds > Grips::MaxSeconds) { return ESonyPadResult::InvalidArgument; }
	if (!Playback.SpeakerId.IsValid()) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (!Connection) { return Result; }
	auto* Voice = Connection->Effects.GetMixSpeaker(Owner, Playback.SpeakerId);
	return Voice && Voice->SetScale(SpeakerScale, FadeSeconds) ? ESonyPadResult::Success : ESonyPadResult::StaleHandle;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::UpdateHapticMix(UObject* Owner, const FSonyPadHapticMixHandle& Playback,
	float StrengthScale, float PanOffset, float FadeSeconds)
{
	const FGripLayerParams Params{StrengthScale, PanOffset, 0.f, FadeSeconds};
	if (!IsValid(Owner) || !Params.IsValid()) { return ESonyPadResult::InvalidArgument; }
	if (Playback.Layers.IsEmpty() || Playback.Layers.Num() > FGripMixer::MaxLayers) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (!Connection) { return Result; }
	auto* Mixer = Connection->Effects.GetGripMix();
	return Mixer ? Mixer->UpdateLayers(Owner, Playback.Layers, StrengthScale, PanOffset, FadeSeconds) : ESonyPadResult::StaleHandle;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopHapticMix(UObject* Owner, const FSonyPadHapticMixHandle& Playback,
	float FadeOutSeconds)
{
	if (!IsValid(Owner) || !FMath::IsFinite(FadeOutSeconds) || FadeOutSeconds < 0.f || FadeOutSeconds > Grips::MaxSeconds)
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (Playback.Layers.IsEmpty() || Playback.Layers.Num() > FGripMixer::MaxLayers) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	return Connection ? Connection->Effects.StopMix(*Connection->Pad, Owner, Playback, FadeOutSeconds) : Result;
}

bool USonyGamepadLocalPlayerSubsystem::IsHapticMixPlaying(UObject* Owner, const FSonyPadHapticMixHandle& Playback) const
{
	FConnection* Connection = nullptr;
	if (!IsValid(Owner) || Playback.Layers.IsEmpty() || Playback.Layers.Num() > FGripMixer::MaxLayers ||
		ResolveSelected(*this, Connection) != ESonyPadResult::Success || !Connection) { return false; }
	const auto* Grips = Connection->Effects.GetGripMix();
	const auto* Speaker = Connection->Effects.GetMixSpeaker(Owner, Playback.SpeakerId);
	return (Grips && Grips->AnyPlaying(Owner, Playback.Layers)) || (Speaker && Speaker->Playing());
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::UpdateGripLayer(UObject* Owner, FSonyPadGripLayerHandle Layer,
	float StrengthScale, float PanOffset, float FadeSeconds)
{
	if (!IsValid(Owner) || !Grips::ValidLevels(StrengthScale, PanOffset) || !FMath::IsFinite(FadeSeconds) ||
		FadeSeconds < 0.f || FadeSeconds > Grips::MaxSeconds) { return ESonyPadResult::InvalidArgument; }
	if (!Layer.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (!Connection) { return Result; }
	FGripMixer* Mix = Connection->Effects.GetGripMix();
	return Mix ? Mix->Update(Owner, Layer, StrengthScale, PanOffset, FadeSeconds) : ESonyPadResult::StaleHandle;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopGripLayer(UObject* Owner, FSonyPadGripLayerHandle Layer, float FadeOutSeconds)
{
	if (!IsValid(Owner) || !FMath::IsFinite(FadeOutSeconds) || FadeOutSeconds < 0.f || FadeOutSeconds > Grips::MaxSeconds)
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (!Layer.Id.IsValid()) { return ESonyPadResult::StaleHandle; }
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	return Connection ? Connection->Effects.StopLayer(*Connection->Pad, Owner, Layer, FadeOutSeconds) : Result;
}

bool USonyGamepadLocalPlayerSubsystem::IsGripLayerPlaying(UObject* Owner, FSonyPadGripLayerHandle Layer) const
{
	FConnection* Connection = nullptr;
	return IsValid(Owner) && Layer.Id.IsValid() && ResolveSelected(*this, Connection) == ESonyPadResult::Success &&
		Connection && Connection->Effects.GetGripMix() && Connection->Effects.GetGripMix()->IsPlaying(Owner, Layer);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopGripHaptics(UObject* Owner)
{
	if (!IsValid(Owner))
	{
		return ESonyPadResult::InvalidArgument;
	}
	FConnection* Connection = nullptr;
	const auto Result = ResolveSelected(*this, Connection);
	if (Connection)
	{
		Connection->Effects.StopSlot(*Connection->Pad, ESlot::Haptics, Owner);
	}
	return Result;
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::PlaySpeakerCue(FSonyPadHandle Handle, UObject* Owner,
	const TArray<float>& MonoSamples)
{
	if (MonoSamples.IsEmpty() || MonoSamples.Num() > Grips::MaxClipFrames ||
		MonoSamples.ContainsByPredicate([](float Value) { return !FMath::IsFinite(Value); }))
	{
		return ESonyPadResult::InvalidArgument;
	}
	FOutput Output;
	Output.Slot = ESlot::Speaker;
	Output.Samples = MonoSamples;
	return Apply(*this, Handle, Owner, Output, static_cast<float>(MonoSamples.Num()) / 48000.f + .5f, 0);
}

ESonyPadResult USonyGamepadLocalPlayerSubsystem::StopEffects(FSonyPadHandle Handle, UObject* Owner)
{
	if (!Owner)
	{
		return ESonyPadResult::InvalidArgument;
	}
	const auto Device = Input.Pin();
	FConnection* Connection = nullptr;
	const auto Result = Device ? Device->Resolve(*this, Handle, Connection, false) : ESonyPadResult::Unsupported;
	if (Connection)
	{
		Connection->Effects.Stop(*Connection->Pad, Owner);
	}
	return Result;
}
