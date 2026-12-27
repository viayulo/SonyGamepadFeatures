#include "SonyPadState.h"

#include "EnhancedActionKeyMapping.h"
#include "EnhancedPlayerInput.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "HAL/UnrealMemory.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "SonyPadGripMixer.h"
#include "SonyPadGrips.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadPreparedMix.h"
#include "UObject/Object.h"

namespace SonyPad
{
namespace
{
struct FInputKey
{
	FName Name;
	FText Label;
};

const FInputKey AxisNames[] = {
	{TEXT("SonyPad_GyroX"), NSLOCTEXT("SonyGamepad", "SonyPad_GyroX", "SonyPad_GyroX")},
	{TEXT("SonyPad_GyroY"), NSLOCTEXT("SonyGamepad", "SonyPad_GyroY", "SonyPad_GyroY")},
	{TEXT("SonyPad_GyroZ"), NSLOCTEXT("SonyGamepad", "SonyPad_GyroZ", "SonyPad_GyroZ")},
	{TEXT("SonyPad_AccelX"), NSLOCTEXT("SonyGamepad", "SonyPad_AccelX", "SonyPad_AccelX")},
	{TEXT("SonyPad_AccelY"), NSLOCTEXT("SonyGamepad", "SonyPad_AccelY", "SonyPad_AccelY")},
	{TEXT("SonyPad_AccelZ"), NSLOCTEXT("SonyGamepad", "SonyPad_AccelZ", "SonyPad_AccelZ")},
	{TEXT("SonyPad_YawDelta"), NSLOCTEXT("SonyGamepad", "SonyPad_YawDelta", "SonyPad_YawDelta")},
	{TEXT("SonyPad_PitchDelta"), NSLOCTEXT("SonyGamepad", "SonyPad_PitchDelta", "SonyPad_PitchDelta")},
	{TEXT("SonyPad_RollDelta"), NSLOCTEXT("SonyGamepad", "SonyPad_RollDelta", "SonyPad_RollDelta")},
	{TEXT("SonyPad_Touch0X"), NSLOCTEXT("SonyGamepad", "SonyPad_Touch0X", "SonyPad_Touch0X")},
	{TEXT("SonyPad_Touch0Y"), NSLOCTEXT("SonyGamepad", "SonyPad_Touch0Y", "SonyPad_Touch0Y")},
	{TEXT("SonyPad_Touch1X"), NSLOCTEXT("SonyGamepad", "SonyPad_Touch1X", "SonyPad_Touch1X")},
	{TEXT("SonyPad_Touch1Y"), NSLOCTEXT("SonyGamepad", "SonyPad_Touch1Y", "SonyPad_Touch1Y")}
};
const FInputKey ButtonNames[] = {
	{TEXT("SonyPad_Touch0Down"), NSLOCTEXT("SonyGamepad", "SonyPad_Touch0Down", "SonyPad_Touch0Down")},
	{TEXT("SonyPad_Touch1Down"), NSLOCTEXT("SonyGamepad", "SonyPad_Touch1Down", "SonyPad_Touch1Down")},
	{TEXT("SonyPad_TouchClick"), NSLOCTEXT("SonyGamepad", "SonyPad_TouchClick", "SonyPad_TouchClick")},
	{TEXT("SonyPad_Tap"), NSLOCTEXT("SonyGamepad", "SonyPad_Tap", "SonyPad_Tap")},
	{TEXT("SonyPad_SwipeLeft"), NSLOCTEXT("SonyGamepad", "SonyPad_SwipeLeft", "SonyPad_SwipeLeft")},
	{TEXT("SonyPad_SwipeRight"), NSLOCTEXT("SonyGamepad", "SonyPad_SwipeRight", "SonyPad_SwipeRight")},
	{TEXT("SonyPad_SwipeUp"), NSLOCTEXT("SonyGamepad", "SonyPad_SwipeUp", "SonyPad_SwipeUp")},
	{TEXT("SonyPad_SwipeDown"), NSLOCTEXT("SonyGamepad", "SonyPad_SwipeDown", "SonyPad_SwipeDown")}
};
static_assert(UE_ARRAY_COUNT(AxisNames) == static_cast<int32>(EAxis::Count));
static_assert(UE_ARRAY_COUNT(ButtonNames) == static_cast<int32>(EButton::Count));
constexpr uint64 MaxGapUs = 100000;
constexpr int32 BiasWindow = 64;
constexpr double TiltTimeConstantSeconds = 0.35;

[[nodiscard]] bool SanitizeTrigger(FSonyPadTriggerEffect& Effect)
{
	Effect.Strength = FMath::Clamp(Effect.Strength, 0, 8);
	Effect.Position = FMath::Clamp(Effect.Position, 0, 9);
	Effect.Frequency = FMath::Clamp(Effect.Frequency, 0, 255);
	if (Effect.Mode == ESonyPadTriggerMode::Weapon)
	{
		Effect.Position = FMath::Clamp(Effect.Position, 2, 7);
		Effect.EndPosition = FMath::Clamp(Effect.EndPosition, Effect.Position + 1, 8);
	}
	if (Effect.Mode == ESonyPadTriggerMode::Off || Effect.Strength == 0 ||
		(Effect.Mode == ESonyPadTriggerMode::Vibration && Effect.Frequency == 0))
	{
		Effect = {};
		return false;
	}
	return true;
}
}

void RegisterKeys()
{
	const FName Category{TEXT("SonyGamepad")};
	EKeys::AddMenuCategoryDisplayInfo(Category, NSLOCTEXT("SonyGamepad", "Category", "Sony Gamepad"), TEXT("GraphEditor.PadEvent_16x"));
	const auto Add = [Category](const FInputKey& KeyDefinition, uint32 Flags)
	{
		const FKey Key{KeyDefinition.Name};
		if (!Key.IsValid())
		{
			EKeys::AddKey(FKeyDetails{Key, KeyDefinition.Label, Flags, Category});
		}
	};
	for (const FInputKey& AxisKey : AxisNames)
	{
		Add(AxisKey, FKeyDetails::GamepadKey | FKeyDetails::Axis1D);
	}
	for (const FInputKey& ButtonKey : ButtonNames)
	{
		Add(ButtonKey, FKeyDetails::GamepadKey);
	}
}

FValues FValues::MappedTo(const UEnhancedPlayerInput& Player) const
{
	// In particular, gravity alone must not switch a game's active input device.
	const auto Mappings = Player.GetEnhancedActionMappingsView();
	auto HasMapping = [Mappings](FName Name)
	{
		return Mappings.ContainsByPredicate([Name](const FEnhancedActionKeyMapping& Mapping)
		{
			return Mapping.Key.GetFName() == Name;
		});
	};
	FValues Result;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Axes); ++Index)
	{
		if (Axes[Index] != 0.f && HasMapping(AxisNames[Index].Name))
		{
			Result.Axes[Index] = Axes[Index];
		}
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Buttons); ++Index)
	{
		Result.Buttons[Index] = Buttons[Index] && HasMapping(ButtonNames[Index].Name);
	}
	return Result;
}

void FValues::Send(FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device,
	const FValues& Previous) const
{
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Axes); ++Index)
	{
		if (Axes[Index] != 0.f || Previous.Axes[Index] != 0.f)
		{
			Handler.OnControllerAnalog(AxisNames[Index].Name, User, Device, Axes[Index]);
		}
	}
	SendButtons(Handler, User, Device, Previous);
}

void FValues::SendButtons(FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device,
	const FValues& Previous) const
{
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Buttons); ++Index)
	{
		if (Buttons[Index] == Previous.Buttons[Index])
		{
			continue;
		}
		if (Buttons[Index])
		{
			Handler.OnControllerButtonPressed(ButtonNames[Index].Name, User, Device, false);
		}
		else
		{
			Handler.OnControllerButtonReleased(ButtonNames[Index].Name, User, Device, false);
		}
	}
}

void FState::Dispatch(TConstArrayView<FSample> Samples, double Now, const UEnhancedPlayerInput& Player,
	FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device, FValues& Sent)
{
	// Preserve down/up transitions within one game frame. Analog deltas are sent once.
	FValues Previous = Values;
	auto SendChanges = [&]()
	{
		if (FMemory::Memcmp(Previous.Buttons, Values.Buttons, sizeof(Values.Buttons)) != 0)
		{
			const FValues Current = Values.MappedTo(Player);
			Current.SendButtons(Handler, User, Device, Sent);
			FMemory::Memcpy(Sent.Buttons, Current.Buttons, sizeof(Sent.Buttons));
			Previous = Values;
		}
	};
	BeginFrame();
	SendChanges();
	for (const FSample& Sample : Samples)
	{
		Consume(Sample);
		if (Sample.Type != ESample::Motion)
		{
			SendChanges();
		}
	}
	EndFrame(Now);
	const FValues Current = Values.MappedTo(Player);
	Current.Send(Handler, User, Device, Sent);
	Sent = Current;
}

void FState::BeginFrame()
{
	Values.Axes[static_cast<int32>(EAxis::YawDelta)] = 0;
	Values.Axes[static_cast<int32>(EAxis::PitchDelta)] = 0;
	Values.Axes[static_cast<int32>(EAxis::RollDelta)] = 0;
	for (int32 Index = static_cast<int32>(EButton::Tap); Index < static_cast<int32>(EButton::Count); ++Index)
	{
		Values.Buttons[Index] = false;
	}
	bReceivedMotion = false;
}

void FState::EndFrame(double Now)
{
	if (bReceivedMotion)
	{
		LastMotionSeconds = Now;
	}
	else if (Now - LastMotionSeconds > 0.1)
	{
		ClearMotion();
	}
}

void FState::ClearMotion()
{
	for (int32 Index = 0; Index < static_cast<int32>(EAxis::Touch0X); ++Index)
	{
		Values.Axes[Index] = 0;
	}
	PreviousGyroUs = PreviousAccelUs = 0;
	StillCount = 0;
	StillSum = FVector::ZeroVector;
	bGyroReady = bAccelReady = false;
}

void FState::Recenter()
{
	ClearMotion();
	Bias = FVector::ZeroVector;
	Orientation = FQuat::Identity;
}

void FState::ResetOrientation()
{
	Orientation = FQuat::Identity;
}

void FState::SetMotionFilters(bool bInTiltCorrection, bool bInGyroDeadband)
{
	bTiltCorrection = bInTiltCorrection;
	bGyroDeadband = bInGyroDeadband;
}

void FState::SetTouchResolution(FIntPoint Resolution)
{
	TouchAspectY = Resolution.X > 0 && Resolution.Y > 0
		? static_cast<double>(Resolution.Y) / static_cast<double>(Resolution.X)
		: 1.0;
}

void FState::Reset()
{
	const bool bSavedTilt = bTiltCorrection;
	const bool bSavedDeadband = bGyroDeadband;
	const double SavedAspect = TouchAspectY;
	*this = FState{};
	bTiltCorrection = bSavedTilt;
	bGyroDeadband = bSavedDeadband;
	TouchAspectY = SavedAspect;
}

void FState::Consume(const FSample& Sample)
{
	switch (Sample.Type)
	{
	case ESample::Discontinuity: Reset(); break;
	case ESample::Motion: Motion(Sample); break;
	case ESample::Touch: Touch(Sample); break;
	case ESample::Click: Values.Buttons[static_cast<int32>(EButton::Click)] = Sample.Count != 0; break;
	case ESample::PairingPress: break;
	}
}

void FState::Motion(const FSample& Sample)
{
	if (Sample.Rate.ContainsNaN() || Sample.Acceleration.ContainsNaN())
	{
		ClearMotion();
		return;
	}
	bReceivedMotion = true;
	// GameInput and HID can supply different sensors on unrelated clocks.
	// For combined reports integrate rotation before correcting tilt.
	if (Sample.bGyro)
	{
		Gyro(Sample);
	}
	if (Sample.bAccel)
	{
		Accel(Sample);
	}
}

void FState::Gyro(const FSample& Sample)
{
	bGyroReady = true;
	if (PreviousGyroUs && Sample.TimeUs <= PreviousGyroUs)
	{
		return;
	}
	const uint64 ElapsedUs = Sample.TimeUs - PreviousGyroUs;
	const bool bContinuous = PreviousGyroUs && ElapsedUs <= MaxGapUs;
	const bool bStill = Sample.Rate.SizeSquared() < 0.02 * 0.02 &&
		(!Sample.bAccel || FMath::Abs(Sample.Acceleration.Size() - 9.80665) < 0.25);
	if (!bContinuous || !bStill)
	{
		StillCount = 0;
		StillSum = FVector::ZeroVector;
	}
	if (bStill)
	{
		StillSum += Sample.Rate;
		if (++StillCount == BiasWindow)
		{
			Bias = StillSum / BiasWindow;
			StillSum = FVector::ZeroVector;
			StillCount = 0;
		}
	}

	FVector Rate = Sample.Rate - Bias;
	if (bGyroDeadband && Rate.SizeSquared() < 0.003 * 0.003)
	{
		Rate = FVector::ZeroVector;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Values.Axes[Axis] = static_cast<float>(Rate[Axis]);
	}
	if (bContinuous)
	{
		const double Dt = 1.e-6 * static_cast<double>(ElapsedUs);
		const FVector DeltaRad = (Rate + LastRate) * (0.5 * Dt);
		const FVector Degrees = DeltaRad * FMath::RadiansToDegrees(1.0);
		Values.Axes[static_cast<int32>(EAxis::YawDelta)] += static_cast<float>(Degrees.Z);
		// UE positive pitch raises the nose, the negative rotation about the local Y axis.
		Values.Axes[static_cast<int32>(EAxis::PitchDelta)] -= static_cast<float>(Degrees.Y);
		// UE positive roll tilts clockwise looking forward, the negative rotation about the local X axis.
		Values.Axes[static_cast<int32>(EAxis::RollDelta)] -= static_cast<float>(Degrees.X);
		const double Angle = DeltaRad.Size();
		if (Angle > UE_DOUBLE_SMALL_NUMBER)
		{
			const FQuat Step{DeltaRad / Angle, Angle};
			Orientation = (Orientation * Step).GetNormalized();
		}
	}
	PreviousGyroUs = Sample.TimeUs;
	LastRate = Rate;
}

void FState::Accel(const FSample& Sample)
{
	if (PreviousAccelUs && Sample.TimeUs <= PreviousAccelUs)
	{
		return;
	}
	bAccelReady = true;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Values.Axes[static_cast<int32>(EAxis::AccelX) + Axis] = static_cast<float>(Sample.Acceleration[Axis]);
	}

	const uint64 ElapsedUs = Sample.TimeUs - PreviousAccelUs;
	const bool bContinuous = PreviousAccelUs && ElapsedUs <= MaxGapUs;
	PreviousAccelUs = Sample.TimeUs;
	if (!bTiltCorrection || !bGyroReady || !bContinuous)
	{
		return;
	}
	const double Magnitude = Sample.Acceleration.Size();
	if (FMath::Abs(Magnitude - 9.80665) >= 2.0)
	{
		return;
	}
	const FVector WorldUp = Orientation.RotateVector(Sample.Acceleration / Magnitude);
	if (FVector::DotProduct(WorldUp, FVector::UpVector) < 0.999999)
	{
		const FQuat Correction = FQuat::FindBetweenNormals(WorldUp, FVector::UpVector);
		const double Dt = 1.e-6 * static_cast<double>(ElapsedUs);
		const double Alpha = 1.0 - FMath::Exp(-Dt / TiltTimeConstantSeconds);
		Orientation = (FQuat::Slerp(FQuat::Identity, Correction, Alpha) * Orientation).GetNormalized();
	}
}

void FState::Lift(int32 Index, uint64 TimeUs)
{
	FTrack& Track = Tracks[Index];
	if (Track.bSingle && TimeUs >= Track.Start)
	{
		const uint64 Elapsed = TimeUs - Track.Start;
		const FVector2D RawDelta = Track.Last - Track.Origin;
		const FVector2D Delta{RawDelta.X, RawDelta.Y * TouchAspectY};
		if (Elapsed <= 250000 && Track.Travel < 0.04)
		{
			Values.Buttons[static_cast<int32>(EButton::Tap)] = true;
		}
		else if (Elapsed <= 650000 && Delta.Size() >= 0.25)
		{
			const EButton Swipe = FMath::Abs(Delta.X) > FMath::Abs(Delta.Y)
				? (Delta.X < 0 ? EButton::Left : EButton::Right)
				: (Delta.Y < 0 ? EButton::Up : EButton::Down);
			Values.Buttons[static_cast<int32>(Swipe)] = true;
		}
	}
	Track = {};
	Values.Buttons[Index] = false;
	const int32 X = static_cast<int32>(EAxis::Touch0X) + Index * 2;
	Values.Axes[X] = Values.Axes[X + 1] = 0;
}

void FState::Touch(const FSample& Sample)
{
	if (Sample.Count < 0 || Sample.Count > 2 ||
		(Sample.Count > 0 && Sample.Contacts[0].Position.ContainsNaN()) ||
		(Sample.Count > 1 && Sample.Contacts[1].Position.ContainsNaN()) ||
		(Sample.Count == 2 && Sample.Contacts[0].Id == Sample.Contacts[1].Id))
	{
		return;
	}
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const FTrack& Track = Tracks[Index];
		if (Track.bDown && !(Sample.Count > 0 && Track.Id == Sample.Contacts[0].Id) &&
			!(Sample.Count > 1 && Track.Id == Sample.Contacts[1].Id))
		{
			Lift(Index, Sample.TimeUs);
		}
	}
	for (int32 I = 0; I < Sample.Count; ++I)
	{
		const FContact& Contact = Sample.Contacts[I];
		const int32 Index = Tracks[1].bDown && Tracks[1].Id == Contact.Id ? 1 :
			(Tracks[0].bDown && Tracks[0].Id != Contact.Id ? 1 : 0);
		FTrack& Track = Tracks[Index];
		if (!Track.bDown)
		{
			Track = {true, true, Contact.Id, Sample.TimeUs, Contact.Position, Contact.Position, 0};
		}
		Track.bSingle &= Sample.Count == 1;
		Track.Last = Contact.Position;
		const FVector2D RawDelta = Track.Last - Track.Origin;
		const FVector2D ScaledDelta{RawDelta.X, RawDelta.Y * TouchAspectY};
		Track.Travel = FMath::Max(Track.Travel, ScaledDelta.Size());
		const int32 X = static_cast<int32>(EAxis::Touch0X) + Index * 2;
		Values.Axes[X] = static_cast<float>(Track.Last.X);
		Values.Axes[X + 1] = static_cast<float>(Track.Last.Y);
		Values.Buttons[Index] = true;
	}
}

ESonyPadResult FEffects::Apply(IController& Pad, FOutput Output, UObject* Owner, float Seconds, int32 Priority, double Now)
{
	// A full-length audio clip still needs its normal transport drain allowance.
	const bool bAudio = Output.Slot == ESlot::Haptics || Output.Slot == ESlot::Speaker;
	const float MaxDuration = bAudio ? Grips::MaxClipSeconds + .5f : 60.f;
	if (!IsValid(Owner) || !FMath::IsFinite(Seconds) || Seconds <= 0 || Seconds > MaxDuration)
	{
		return ESonyPadResult::InvalidArgument;
	}
	const bool bTrigger = Output.Slot == ESlot::Left || Output.Slot == ESlot::Right;
	if ((bTrigger && !Pad.Caps.bAdaptiveTriggers) || (Output.Slot == ESlot::Light && !Pad.Caps.bLightBar) ||
		(Output.Slot == ESlot::Haptics && !Pad.Caps.bWaveformHaptics) ||
		(Output.Slot == ESlot::Speaker && !Pad.Caps.bSpeaker))
	{
		return ESonyPadResult::Unsupported;
	}

	FLease& Lease = Leases[static_cast<int32>(Output.Slot)];
	if ((Lease.Active() && !Lease.Expired(Now) && Lease.Owner.Get() != Owner && Priority <= Lease.Priority) ||
		(Output.Slot == ESlot::Haptics && GripMix && !GripMix->CanReplace(Owner, Priority)))
	{
		return ESonyPadResult::Busy;
	}
	if (bTrigger && !SanitizeTrigger(Output.Trigger))
	{
		if (Lease.Active())
		{
			Pad.Stop(Output.Slot);
			Lease = {};
		}
		return ESonyPadResult::Success;
	}
	const bool bRepeatable = bAudio
#if WITH_EDITOR
		|| Output.Slot == ESlot::TestRumble
#endif
		;
	const bool bUnchanged = Lease.Active() && Lease.Color == Output.Color && Lease.Trigger == Output.Trigger && !bRepeatable;
	if (!bUnchanged && !Pad.Set(Output))
	{
		return ESonyPadResult::DeviceError;
	}
	if (Output.Slot == ESlot::Haptics) { GripMix.Reset(); }
	if (Output.Slot == ESlot::Speaker) { MixSpeaker.Reset(); }
	Lease = {Owner, Now + Seconds, Priority, Output.Color, Output.Trigger};
	return bAudio ? ESonyPadResult::Pending : ESonyPadResult::Success;
}

ESonyPadResult FEffects::PlayGrips(IController& Pad, TConstArrayView<float> Samples, UObject* Owner,
	int32 Priority, double Now)
{
	FOutput Output;
	Output.Slot = ESlot::Haptics;
	Output.Samples = Samples;
	const float Duration = static_cast<float>(Samples.Num()) / Grips::SamplesPerSecond;
	return Apply(Pad, Output, Owner, Duration + .25f, Priority, Now);
}

ESonyPadResult FEffects::PlayLayer(IController& Pad, UObject* Owner, TArray<float>&& Stereo,
	const FGripLayerParams& Params, FSonyPadGripLayerHandle& Layer, double Now)
{
	Layer = {};
	if (!IsValid(Owner) || !Params.IsValid()) { return ESonyPadResult::InvalidArgument; }
	if (!Pad.Caps.bWaveformHaptics) { return ESonyPadResult::Unsupported; }
	FLease& Grip = Leases[static_cast<int32>(ESlot::Haptics)];
	if (Grip.Active() && !Grip.Expired(Now) && Grip.Owner.Get() != Owner && Params.Priority <= Grip.Priority)
	{
		return ESonyPadResult::Busy;
	}
	if (GripMix && !Pad.HapticsFinished())
	{
		const auto Result = GripMix->Add(Owner, MoveTemp(Stereo), Params, Layer);
		if (Result != ESonyPadResult::StaleHandle) { return Result; }
	}
	// Do not release an exclusive lease until the transport accepts the first layer.
	FOutput Output;
	Output.Slot = ESlot::Haptics;
	Output.GripMix = MakeShared<FGripMixer>();
	const auto Result = Output.GripMix->Add(Owner, MoveTemp(Stereo), Params, Layer);
	if (Result != ESonyPadResult::Pending) { return Result; }
	if (!Pad.Set(Output))
	{
		Layer = {};
		return ESonyPadResult::DeviceError;
	}
	Grip = {};
	GripMix = MoveTemp(Output.GripMix);
	return Result;
}

ESonyPadResult FPreparedMix::AddSource(UObject* Owner, const FSonyPadHapticSettings& Source,
	FGripLayerParams Params, int32 Index)
{
	// Bake strength only. The layer mixer applies authored pan plus the live offset.
	TArray<float> Stereo;
	if (Source.Generate(Stereo, 1.f, -Source.Pan) != ESonyPadResult::Success) { return ESonyPadResult::InvalidArgument; }
	Params.BasePan = Source.Pan;
	Params.WaveLoop = Source.ActiveGripLoop();
	return Grips->Add(Owner, MoveTemp(Stereo), Params, Handle.Layers[Index]);
}

ESonyPadResult FPreparedMix::AddRows(UObject* Owner, const USonyPadHapticMix& Mix, FGripLayerParams Params,
	TOptional<int32> BlockedPriority)
{
	const bool bSolo = Mix.HasSolo();
	Handle.Layers.SetNum(Mix.Layers.Num());
	for (int32 Index = 0; Index < Mix.Layers.Num(); ++Index)
	{
		const auto& Row = Mix.Layers[Index];
		if (!Row.Enabled(bSolo) || Params.Strength == 0.f) { continue; }
		if (BlockedPriority.IsSet() && Row.Priority <= BlockedPriority.GetValue()) { return ESonyPadResult::Busy; }
		Params.bLoop = Row.bLoop;
		Params.Priority = Row.Priority;
		Params.Timing = Row.Timing;
		const auto Added = AddSource(Owner, Row.Grip, Params, Index);
		if (Added != ESonyPadResult::Pending) { return Added; }
	}
	return ESonyPadResult::Success;
}

ESonyPadResult FEffects::PlayMix(IController& Pad, UObject* Owner, const USonyPadHapticMix& Mix,
	FSonyPadHapticMixHandle& Playback, float StrengthScale, float PanOffset, float FadeInSeconds, double Now,
	TSharedPtr<FMixSpeaker> Speaker, int32 Priority)
{
	Playback = {};
	FGripLayerParams Params{StrengthScale, PanOffset, 0.f, FadeInSeconds};
	if (!IsValid(Owner) || !Params.IsValid() || Mix.Layers.IsEmpty() || Mix.Layers.Num() > FGripMixer::MaxLayers)
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (!Pad.Caps.bWaveformHaptics) { return ESonyPadResult::Unsupported; }

	FLease& Grip = Leases[static_cast<int32>(ESlot::Haptics)];
	const bool bOtherLease = Grip.Active() && !Grip.Expired(Now) && Grip.Owner.Get() != Owner;
	FPreparedMix Batch;
	const auto Added = Batch.AddRows(Owner, Mix, Params,
		!Speaker && bOtherLease ? TOptional<int32>{Grip.Priority} : TOptional<int32>{});
	if (Added != ESonyPadResult::Success) { return Added; }
	const auto& Prepared = Batch.Grips;
	auto& Pending = Batch.Handle;
	if (Speaker)
	{
		const auto Started = StartPairedMix(Pad, Owner, Prepared, Speaker.ToSharedRef(), Priority, Now);
		if (Started == ESonyPadResult::Pending)
		{
			Pending.SpeakerId = Speaker->GetId();
			Playback = MoveTemp(Pending);
		}
		return Started;
	}
	if (!Prepared->HasLayers()) { return ESonyPadResult::Success; }

	// A failed preflight, insertion or device submission must leave the previous playback intact.
	const auto Result = GripMix && !Pad.HapticsFinished() ? GripMix->AppendPrepared(*Prepared) : ESonyPadResult::StaleHandle;
	if (Result == ESonyPadResult::StaleHandle)
	{
		FOutput Output;
		Output.Slot = ESlot::Haptics;
		Output.GripMix = Prepared;
		if (!Pad.Set(Output)) { return ESonyPadResult::DeviceError; }
		Grip = {};
		GripMix = Prepared;
	}
	else if (Result != ESonyPadResult::Pending) { return Result; }
	Playback = MoveTemp(Pending);
	return ESonyPadResult::Pending;
}

ESonyPadResult FEffects::StopLayer(IController& Pad, UObject* Owner, FSonyPadGripLayerHandle Layer, float FadeSeconds)
{
	return StopLayers(Pad, Owner, {&Layer, 1}, FadeSeconds);
}

ESonyPadResult FEffects::StopLayers(IController& Pad, UObject* Owner,
	TConstArrayView<FSonyPadGripLayerHandle> Layers, float FadeSeconds)
{
	if (!GripMix) { return ESonyPadResult::StaleHandle; }
	const auto Result = GripMix->StopLayers(Owner, Layers, FadeSeconds);
	if (Result == ESonyPadResult::Success && FadeSeconds == 0.f && !GripMix->HasLayers())
	{
		Pad.Stop(ESlot::Haptics);
		GripMix.Reset();
	}
	return Result;
}

ESonyPadResult FEffects::CanPair(const IController& Pad, UObject* Owner, int32 Priority, double Now) const
{
	if (!IsValid(Owner)) { return ESonyPadResult::InvalidArgument; }
	if (!Pad.Caps.bSpeaker || !Pad.Caps.bWaveformHaptics || !Pad.Caps.bSynchronizedAudio)
	{
		return ESonyPadResult::Unsupported;
	}
	const FLease& Speaker = Leases[static_cast<int32>(ESlot::Speaker)];
	const FLease& Grip = Leases[static_cast<int32>(ESlot::Haptics)];
	const auto Busy = [&](const FLease& Lease)
	{
		return Lease.Active() && !Lease.Expired(Now) && Lease.Owner.Get() != Owner && Priority <= Lease.Priority;
	};
	if (Busy(Speaker) || Busy(Grip) || (GripMix && !GripMix->CanReplace(Owner, Priority)))
	{
		return ESonyPadResult::Busy;
	}
	return ESonyPadResult::Success;
}

ESonyPadResult FEffects::StartPairedMix(IController& Pad, UObject* Owner, const TSharedRef<FGripMixer>& Grips,
	const TSharedRef<FMixSpeaker>& Speaker, int32 Priority, double Now)
{
	if (!Speaker->Playing()) { return ESonyPadResult::InvalidArgument; }
	const auto Ready = CanPair(Pad, Owner, Priority, Now);
	if (Ready != ESonyPadResult::Success) { return Ready; }
	if (!Pad.SetSynchronizedMix(Speaker, Grips)) { return ESonyPadResult::DeviceError; }
	GripMix = Grips;
	MixSpeaker = Speaker;
	Leases[static_cast<int32>(ESlot::Haptics)] = {};
	// Both lanes finish on the device clock. A looping cue must not expire on a game-time timeout.
	Leases[static_cast<int32>(ESlot::Speaker)] = FLease{Owner, TNumericLimits<double>::Max(), Priority};
	return ESonyPadResult::Pending;
}

FMixSpeaker* FEffects::GetMixSpeaker(UObject* Owner, FGuid Id) const
{
	return MixSpeaker && MixSpeaker->GetId() == Id && Leases[static_cast<int32>(ESlot::Speaker)].Owner.Get() == Owner
		? MixSpeaker.Get() : nullptr;
}

ESonyPadResult FEffects::StopMix(IController& Pad, UObject* Owner, const FSonyPadHapticMixHandle& Playback, float FadeSeconds)
{
	if (!IsValid(Owner) || !FMath::IsFinite(FadeSeconds) || FadeSeconds < 0.f || FadeSeconds > Grips::MaxSeconds)
	{
		return ESonyPadResult::InvalidArgument;
	}
	const auto Result = StopLayers(Pad, Owner, Playback.Layers, FadeSeconds);
	if (auto* Voice = GetMixSpeaker(Owner, Playback.SpeakerId))
	{
		if (FadeSeconds == 0.f) { StopSlot(Pad, ESlot::Speaker, Owner); }
		else { (void)Voice->Stop(FadeSeconds); }
		return ESonyPadResult::Success;
	}
	return Result;
}

ESonyPadResult FEffects::PlaySynchronized(IController& Pad, TConstArrayView<float> Mono, TConstArrayView<float> Stereo,
	UObject* Owner, int32 Priority, double Now)
{
	if (!Grips::ValidClip(Mono, 1) || !Grips::ValidClip(Stereo, 2)) { return ESonyPadResult::InvalidArgument; }
	const auto Ready = CanPair(Pad, Owner, Priority, Now);
	if (Ready != ESonyPadResult::Success) { return Ready; }
	if (!Pad.SetSynchronized(Mono, Stereo))
	{
		return ESonyPadResult::DeviceError;
	}
	GripMix.Reset();
	MixSpeaker.Reset();
	// Either lane may finish or be cancelled independently after the shared start.
	const double Until = Now + Grips::PairTimeout(Mono.Num(), Stereo.Num());
	Leases[static_cast<int32>(ESlot::Speaker)] = Leases[static_cast<int32>(ESlot::Haptics)] = FLease{Owner, Until, Priority};
	return ESonyPadResult::Pending;
}

ESonyPadResult FEffects::ApplyTriggers(IController& Pad, FSonyPadTriggerEffect Left, FSonyPadTriggerEffect Right,
	UObject* Owner, float Seconds, int32 Priority, double Now, ESonyPadTriggerTarget Target)
{
	if (Target == ESonyPadTriggerTarget::Left || Target == ESonyPadTriggerTarget::Right)
	{
		// A single-side request must neither claim nor clear the other side's lease.
		FOutput Output;
		Output.Slot = Target == ESonyPadTriggerTarget::Left ? ESlot::Left : ESlot::Right;
		Output.Trigger = Target == ESonyPadTriggerTarget::Left ? Left : Right;
		return Apply(Pad, Output, Owner, Seconds, Priority, Now);
	}
	if (Target != ESonyPadTriggerTarget::Both || !IsValid(Owner) || !FMath::IsFinite(Seconds) || Seconds <= 0 || Seconds > 60)
	{
		return ESonyPadResult::InvalidArgument;
	}
	if (!Pad.Caps.bAdaptiveTriggers)
	{
		return ESonyPadResult::Unsupported;
	}
	FLease& LeftLease = Leases[static_cast<int32>(ESlot::Left)];
	FLease& RightLease = Leases[static_cast<int32>(ESlot::Right)];
	auto IsBusy = [&](const FLease& Lease)
	{
		return Lease.Active() && !Lease.Expired(Now) && Lease.Owner.Get() != Owner && Priority <= Lease.Priority;
	};
	if (IsBusy(LeftLease) || IsBusy(RightLease))
	{
		return ESonyPadResult::Busy;
	}
	const bool bLeftActive = SanitizeTrigger(Left);
	const bool bRightActive = SanitizeTrigger(Right);
	const bool bLeftUnchanged = bLeftActive ? (LeftLease.Active() && LeftLease.Trigger == Left) : !LeftLease.Active();
	const bool bRightUnchanged = bRightActive ? (RightLease.Active() && RightLease.Trigger == Right) : !RightLease.Active();
	if (!(bLeftUnchanged && bRightUnchanged) && !Pad.SetTriggers(Left, Right))
	{
		return ESonyPadResult::DeviceError;
	}
	LeftLease = bLeftActive ? FLease{Owner, Now + Seconds, Priority, FColor::Black, Left} : FLease{};
	RightLease = bRightActive ? FLease{Owner, Now + Seconds, Priority, FColor::Black, Right} : FLease{};
	return ESonyPadResult::Success;
}

ESonyPadResult FEffects::StopTriggers(IController& Pad, UObject* Owner, ESonyPadTriggerTarget Target)
{
	if (!IsValid(Owner) || Target > ESonyPadTriggerTarget::Both) { return ESonyPadResult::InvalidArgument; }
	if (!Pad.Caps.bAdaptiveTriggers) { return ESonyPadResult::Unsupported; }
	auto& Left = Leases[static_cast<int32>(ESlot::Left)];
	auto& Right = Leases[static_cast<int32>(ESlot::Right)];
	if (Target == ESonyPadTriggerTarget::Both && Left.Owner.Get() == Owner && Right.Owner.Get() == Owner)
	{
		if (!Pad.SetTriggers({}, {})) { return ESonyPadResult::DeviceError; }
		Left = Right = {};
	}
	else
	{
		if (Target != ESonyPadTriggerTarget::Right) { StopSlot(Pad, ESlot::Left, Owner); }
		if (Target != ESonyPadTriggerTarget::Left) { StopSlot(Pad, ESlot::Right, Owner); }
	}
	return ESonyPadResult::Success;
}

void FEffects::Expire(IController& Pad, double Now)
{
	TickFeedback(Pad, Now);
	if (GripMix && (!Pad.Caps.bWaveformHaptics || Pad.HapticsFinished() || GripMix->PruneOwners()))
	{
		Pad.Stop(ESlot::Haptics);
		GripMix.Reset();
	}
	for (int32 I = 0; I < UE_ARRAY_COUNT(Leases); ++I)
	{
		if (!Leases[I].Active())
		{
			continue;
		}
		const ESlot Slot = static_cast<ESlot>(I);
		if (Leases[I].Expired(Now) ||
			(Slot == ESlot::Speaker && (!Pad.Caps.bSpeaker || Pad.SpeakerFinished())) ||
			(Slot == ESlot::Haptics && (!Pad.Caps.bWaveformHaptics || Pad.HapticsFinished())))
		{
			StopSlot(Pad, Slot);
		}
	}
}

void FEffects::Stop(IController& Pad, UObject* Owner)
{
	ForgetFeedback(Owner);
	if (GripMix) { StopSlot(Pad, ESlot::Haptics, Owner); }
	for (int32 I = 0; I < UE_ARRAY_COUNT(Leases); ++I)
	{
		if (Leases[I].Active() && (!Owner || Leases[I].Owner.Get() == Owner))
		{
			StopSlot(Pad, static_cast<ESlot>(I), Owner);
		}
	}
}

void FEffects::StopSlot(IController& Pad, ESlot Slot, UObject* Owner)
{
	if (Slot == ESlot::Haptics && GripMix)
	{
		GripMix->RemoveOwner(Owner);
		if (!GripMix->HasLayers())
		{
			Pad.Stop(Slot);
			GripMix.Reset();
		}
		return;
	}
	const int32 Index = static_cast<int32>(Slot);
	if (Index >= 0 && Index < UE_ARRAY_COUNT(Leases) && Leases[Index].Active() &&
		(!Owner || Leases[Index].Owner.Get() == Owner))
	{
		// A silent trigger reservation during a gap has no physical effect to clear.
		if ((Slot != ESlot::Left && Slot != ESlot::Right) || Leases[Index].Trigger.Mode != ESonyPadTriggerMode::Off)
		{
			Pad.Stop(Slot);
		}
		if (Slot == ESlot::Speaker) { MixSpeaker.Reset(); }
		Leases[Index] = {};
	}
}

void FEffects::ExtendSlot(ESlot Slot, double Now, float Seconds)
{
	const int32 Index = static_cast<int32>(Slot);
	if (Index >= 0 && Index < UE_ARRAY_COUNT(Leases) && Leases[Index].Active())
	{
		Leases[Index].Expires = Now + Seconds;
	}
}
}
