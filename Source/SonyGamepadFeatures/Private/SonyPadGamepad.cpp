#include "SonyPadInput.h"

#include "CoreGlobals.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/InputDeviceRegistry.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ConfigCacheIni.h"

namespace SonyPad
{
namespace
{
// Match UE's GameInput gamepad thresholds without exposing the Windows SDK in this module.
constexpr float LeftDeadzone = 7849.f / 32768.f;
constexpr float RightDeadzone = 8689.f / 32768.f;
constexpr float TriggerThreshold = 30.f / 255.f;

struct FRepeatDelays
{
	float Initial = .2f;
	float Subsequent = .1f;

	FRepeatDelays()
	{
		if (GConfig)
		{
			GConfig->GetFloat(TEXT("/Script/Engine.InputSettings"), TEXT("InitialButtonRepeatDelay"), Initial, GInputIni);
			GConfig->GetFloat(TEXT("/Script/Engine.InputSettings"), TEXT("ButtonRepeatDelay"), Subsequent, GInputIni);
		}
	}
};

[[nodiscard]] uint32 Directions(FVector2D Stick, float Threshold)
{
	return (Stick.Y > Threshold ? 1u : 0u) | (Stick.Y < -Threshold ? 2u : 0u) |
		(Stick.X < -Threshold ? 4u : 0u) | (Stick.X > Threshold ? 8u : 0u);
}
}

void FGamepadState::Dispatch(TConstArrayView<FStandardControls> Frames, double Now,
	FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device)
{
	using K = FGamepadKeyNames;
	static const FName Buttons[]{
		K::SpecialRight, K::SpecialLeft, K::FaceButtonBottom, K::FaceButtonRight, K::FaceButtonLeft, K::FaceButtonTop,
		K::DPadUp, K::DPadDown, K::DPadLeft, K::DPadRight, K::LeftShoulder, K::RightShoulder, K::LeftThumb, K::RightThumb,
		K::LeftTriggerThreshold, K::RightTriggerThreshold, K::LeftStickUp, K::LeftStickDown, K::LeftStickLeft, K::LeftStickRight,
		K::RightStickUp, K::RightStickDown, K::RightStickLeft, K::RightStickRight};
	static const FName Analog[]{K::LeftAnalogX, K::LeftAnalogY, K::RightAnalogX, K::RightAnalogY,
		K::LeftTriggerAnalog, K::RightTriggerAnalog};
	static_assert(UE_ARRAY_COUNT(Buttons) == UE_ARRAY_COUNT(RepeatAt));
	static_assert(UE_ARRAY_COUNT(Analog) == UE_ARRAY_COUNT(Axes));
	static const FRepeatDelays Delay;
	for (const auto& Frame : Frames)
	{
		// A queue gap or stale stream supplies an empty frame before any recovered readings.
		const uint32 Down = Frame.bReady ? (Frame.Buttons & 0x3fffu) |
			(Frame.L2 > TriggerThreshold ? 1u << 14 : 0u) | (Frame.R2 > TriggerThreshold ? 1u << 15 : 0u) |
			(Directions(Frame.LeftStick, LeftDeadzone) << 16) | (Directions(Frame.RightStick, RightDeadzone) << 20) : 0;
		if (Down == Held)
		{
			continue;
		}
		for (int32 I = 0; I < UE_ARRAY_COUNT(Buttons); ++I)
		{
			const uint32 Bit = 1u << I;
			if (!((Down ^ Held) & Bit))
			{
				continue;
			}
			if (Down & Bit)
			{
				Handler.OnControllerButtonPressed(Buttons[I], User, Device, false);
				RepeatAt[I] = Now + Delay.Initial;
			}
			else
			{
				Handler.OnControllerButtonReleased(Buttons[I], User, Device, false);
			}
		}
		Held = Down;
	}
	for (int32 I = 0; I < UE_ARRAY_COUNT(Buttons); ++I)
	{
		if ((Held & (1u << I)) && Now >= RepeatAt[I])
		{
			Handler.OnControllerButtonPressed(Buttons[I], User, Device, true);
			RepeatAt[I] = Now + Delay.Subsequent;
		}
	}
	// Match UE GameInput. Forward changes at full precision, then repeat held values above threshold.
	// Enhanced Input applies the game's dead zones and response curves.
	constexpr float Thresholds[]{LeftDeadzone, LeftDeadzone, RightDeadzone, RightDeadzone, TriggerThreshold, TriggerThreshold};
	const FStandardControls Last = Frames.IsEmpty() ? FStandardControls{} : Frames.Last();
	const float Values[]{static_cast<float>(Last.LeftStick.X), static_cast<float>(Last.LeftStick.Y),
		static_cast<float>(Last.RightStick.X), static_cast<float>(Last.RightStick.Y), Last.L2, Last.R2};
	static_assert(UE_ARRAY_COUNT(Values) == UE_ARRAY_COUNT(Axes) && UE_ARRAY_COUNT(Thresholds) == UE_ARRAY_COUNT(Axes));
	for (int32 I = 0; I < UE_ARRAY_COUNT(Axes); ++I)
	{
		const float Next = Frames.IsEmpty() ? Axes[I] : Last.bReady ? Values[I] : 0.f;
		if (Next != Axes[I] || FMath::Abs(Next) > Thresholds[I])
		{
			Handler.OnControllerAnalog(Analog[I], User, Device, Next);
		}
		Axes[I] = Next;
	}
}

void FGamepadState::Release(FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device)
{
	const FStandardControls Neutral[]{FStandardControls{}};
	Dispatch(Neutral, 0., Handler, User, Device);
}

void FConnection::BindHid()
{
	if (Device.IsValid() || !Pad->bHidGamepad || !Pad->bHidReady)
	{
		return;
	}
	auto& Mapper = IPlatformInputDeviceMapper::Get();
	const auto Primary = Mapper.GetPrimaryPlatformUser();
	if (!Primary.IsValid())
	{
		return;
	}
	const auto Id = Mapper.AllocateNewInputDeviceId();
	if (!Id.IsValid() || !FInputDeviceRegistry::RegisterDevice({Id, TEXT("SonyGamepadHID"), Pad->HardwareLabel}))
	{
		return;
	}
	if (!Mapper.Internal_MapInputDeviceToUser(Id, Primary, EInputDeviceConnectionState::Connected))
	{
		FInputDeviceRegistry::RemoveDevice(Id);
		return;
	}
	bOwnDevice = true;
	Bind(Id, Primary);
}

void FConnection::SetMotors(const FForceFeedbackValues& Values)
{
	// UE GameInput uses left/right large for low/high frequency. Fold the extra channels
	// onto their respective side on a controller with only two physical rumble motors.
	const auto Safe = [](float V) { return FMath::IsFinite(V) ? FMath::Clamp(V, 0.f, 1.f) : 0.f; };
	const float Low = FMath::Max(Safe(Values.LeftLarge), Safe(Values.LeftSmall));
	const float High = FMath::Max(Safe(Values.RightLarge), Safe(Values.RightSmall));
	if (Pad->SetHidRumble(Low, High))
	{
		Motors = Values;
	}
}

FConnection* FInput::FeedbackTarget(int32 ControllerId)
{
	if (ControllerId < 0)
	{
		return nullptr;
	}
	auto& Mapper = IPlatformInputDeviceMapper::Get();
	for (auto& Connection : Connections)
	{
		int32 MappedId = INDEX_NONE;
		if (Connection.bOwnDevice && Connection.bSelected && Connection.bSending && Connection.Pad->bHidRumble &&
			Mapper.GetUserForInputDevice(Connection.Device) == Connection.User &&
			Mapper.RemapUserAndDeviceToControllerId(Connection.User, MappedId, Connection.Device) && MappedId == ControllerId)
		{
			return &Connection;
		}
	}
	return nullptr;
}

bool FInput::IsGamepadAttached() const
{
	return Connections.ContainsByPredicate([](const FConnection& Item) { return Item.bOwnDevice && Item.Pad->bHidReady; });
}

bool FInput::SupportsForceFeedback(int32 ControllerId)
{
	return FeedbackTarget(ControllerId) != nullptr;
}

void FInput::SetChannelValues(int32 ControllerId, const FForceFeedbackValues& Values)
{
	if (FConnection* Connection = FeedbackTarget(ControllerId))
	{
		Connection->SetMotors(Values);
	}
}

void FInput::SetChannelValue(int32 ControllerId, FForceFeedbackChannelType Type, float Value)
{
	if (FConnection* Connection = FeedbackTarget(ControllerId))
	{
		auto Values = Connection->Motors;
		switch (Type)
		{
		case FForceFeedbackChannelType::LEFT_LARGE: Values.LeftLarge = Value; break;
		case FForceFeedbackChannelType::RIGHT_LARGE: Values.RightLarge = Value; break;
		case FForceFeedbackChannelType::LEFT_SMALL: Values.LeftSmall = Value; break;
		case FForceFeedbackChannelType::RIGHT_SMALL: Values.RightSmall = Value; break;
		default: return;
		}
		Connection->SetMotors(Values);
	}
}
}
