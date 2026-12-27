#include "SonyPadHidReports.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Crc.h"

namespace SonyPad::Hid
{
namespace
{
[[nodiscard]] int16 Signed(const uint8* Data)
{
	return static_cast<int16>(Data[0] | (Data[1] << 8));
}

[[nodiscard]] uint32 Word(const uint8* Data)
{
	return Data[0] | (Data[1] << 8) | (Data[2] << 16) | (uint32{Data[3]} << 24);
}

void Store(uint8* Dest, uint32 Value)
{
	for (int32 I = 0; I < 4; ++I)
	{
		Dest[I] = static_cast<uint8>(Value >> (8 * I));
	}
}

[[nodiscard]] uint32 Checksum(uint8 Prefix, const uint8* Data, int32 Size)
{
	return FCrc::MemCrc32(Data, Size, FCrc::MemCrc32(&Prefix, 1));
}

void FinishBluetooth(FPacket& Packet)
{
	Store(Packet.Bytes + Packet.Size - 4, Checksum(0xa2, Packet.Bytes, Packet.Size - 4));
}

[[nodiscard]] bool IsBluetoothSize(int32 Size)
{
	return Size == MaxReportSize || (Size >= 78 && Size <= 526 && (Size - 78) % 64 == 0);
}

[[nodiscard]] ESonyPadTriggerEffectState DecodeTriggerState(uint8 Effect, uint8 Status)
{
	switch (Effect)
	{
	case 0: return ESonyPadTriggerEffectState::Off;
	case 1: return Status ? ESonyPadTriggerEffectState::FeedbackActive : ESonyPadTriggerEffectState::FeedbackStandby;
	case 2: return Status == 0 ? ESonyPadTriggerEffectState::WeaponStandby
		: (Status == 1 ? ESonyPadTriggerEffectState::WeaponPulling : ESonyPadTriggerEffectState::WeaponFired);
	case 3: return Status ? ESonyPadTriggerEffectState::VibrationActive : ESonyPadTriggerEffectState::VibrationStandby;
	default: return ESonyPadTriggerEffectState::Unknown;
	}
}

[[nodiscard]] FStandardControls DecodeControls(const uint8* Data, bool bDS4)
{
	// Both revisions can rest at either center byte. Preserve the full range at both ends.
	const auto Axis = [](int32 Byte) { return (Byte - (Byte < 128 ? 127 : 128)) / 127.; };
	const uint8* Buttons = Data + (bDS4 ? 5 : 8);
	const uint8* Triggers = Data + (bDS4 ? 8 : 5);
	constexpr uint32 Up = 0x40, Down = 0x80, Left = 0x100, Right = 0x200;
	constexpr uint32 Hat[]{Up, Up | Right, Right, Down | Right, Down, Down | Left, Left, Up | Left};
	const uint8 Direction = Buttons[0] & 15;
	uint32 Mask = Direction < 8 ? Hat[Direction] : 0;
	Mask |= Buttons[0] & 0x10; // Square
	Mask |= (Buttons[0] & 0x60) >> 3; // Cross, Circle
	Mask |= (Buttons[0] & 0x80) >> 2; // Triangle
	Mask |= (Buttons[1] & 3) << 10; // L1, R1
	Mask |= (Buttons[1] & 0xc0) << 6; // L3, R3
	Mask |= (Buttons[1] & 0x10) >> 3; // Share / Create
	Mask |= (Buttons[1] & 0x20) >> 5; // Options
	return {true, {Axis(Data[1]), -Axis(Data[2])}, {Axis(Data[3]), -Axis(Data[4])},
		Triggers[0] / 255.f, Triggers[1] / 255.f, Mask};
}

[[nodiscard]] FSonyPadDeviceStatus DecodeStatus(const uint8* Data, bool bDS4)
{
	FSonyPadDeviceStatus Status;
	Status.bValid = true;
	if (bDS4)
	{
		const uint8 Raw = Data[30];
		const uint8 Level = Raw & 0x0fu;
		const bool bCable = (Raw & 0x10u) != 0;
		const bool bHeadphone = (Raw & 0x20u) != 0;
		const bool bMic = (Raw & 0x40u) != 0;
		Status.HeadsetState = bMic ? ESonyPadHeadsetType::Headset
			: (bHeadphone ? ESonyPadHeadsetType::Headphone : ESonyPadHeadsetType::None);
		if (bCable)
		{
			if (Level < 10)
			{
				Status.BatteryState = ESonyPadBatteryState::Charging;
				Status.BatteryPercent = FMath::Min(Level * 10 + 5, 100);
			}
			else if (Level == 10)
			{
				Status.BatteryState = ESonyPadBatteryState::Charging;
				Status.BatteryPercent = 100;
			}
			else if (Level == 11)
			{
				Status.BatteryState = ESonyPadBatteryState::Full;
				Status.BatteryPercent = 100;
			}
			else
			{
				Status.BatteryState = ESonyPadBatteryState::Error;
				Status.BatteryPercent = -1;
			}
		}
		else if (Level <= 10)
		{
			Status.BatteryState = ESonyPadBatteryState::Discharging;
			Status.BatteryPercent = FMath::Min(Level * 10 + 5, 100);
		}
		return Status;
	}

	// DualSense / DualSense Edge USB-aligned offsets (including report ID at Data[0]).
	Status.RightTriggerState = DecodeTriggerState(Data[48] & 0x0fu, Data[42] >> 4);
	Status.LeftTriggerState = DecodeTriggerState(Data[48] >> 4, Data[43] >> 4);
	const uint8 Battery = Data[53];
	const uint8 Level = Battery & 0x0fu;
	switch (Battery >> 4)
	{
	case 0:
		Status.BatteryState = ESonyPadBatteryState::Discharging;
		Status.BatteryPercent = FMath::Min(Level * 10 + 5, 100);
		break;
	case 1:
		Status.BatteryState = ESonyPadBatteryState::Charging;
		Status.BatteryPercent = FMath::Min(Level * 10 + 5, 100);
		break;
	case 2:
		Status.BatteryState = ESonyPadBatteryState::Full;
		Status.BatteryPercent = 100;
		break;
	case 0x0a:
	case 0x0b:
	case 0x0f:
		Status.BatteryState = ESonyPadBatteryState::Error;
		Status.BatteryPercent = -1;
		break;
	default:
		break;
	}
	const uint8 Jack = Data[54];
	const bool bHeadphone = (Jack & 0x01u) != 0;
	const bool bMic = (Jack & 0x02u) != 0;
	Status.HeadsetState = bMic ? ESonyPadHeadsetType::Headset
		: (bHeadphone ? ESonyPadHeadsetType::Headphone : ESonyPadHeadsetType::None);
	Status.bMicMuted = (Jack & 0x04u) != 0;
	return Status;
}

void EncodeTrigger(uint8* Block, const FSonyPadTriggerEffect& Effect)
{
	const int32 Strength = FMath::Clamp(Effect.Strength, 0, 8);
	const int32 Start = FMath::Clamp(Effect.Position, 0, 9);
	const int32 Frequency = FMath::Clamp(Effect.Frequency, 0, 255);
	const bool bVibrate = Effect.Mode == ESonyPadTriggerMode::Vibration;
	if (Effect.Mode == ESonyPadTriggerMode::Off || !Strength || (bVibrate && !Frequency))
	{
		Block[0] = 0x05;
		return;
	}
	if (Effect.Mode == ESonyPadTriggerMode::Weapon)
	{
		const int32 From = FMath::Clamp(Start, 2, 7);
		const int32 To = FMath::Clamp(Effect.EndPosition, From + 1, 8);
		Block[0] = 0x25;
		Store(Block + 1, (1u << From) | (1u << To));
		Block[3] = static_cast<uint8>(Strength - 1);
		return;
	}
	Block[0] = bVibrate ? 0x26 : 0x21;
	const uint32 Zones = (0x3ffu << Start) & 0x3ffu;
	Block[1] = static_cast<uint8>(Zones);
	Block[2] = static_cast<uint8>(Zones >> 8);
	uint32 Levels = 0;
	for (int32 I = Start; I < 10; ++I)
	{
		Levels |= static_cast<uint32>(Strength - 1) << (3 * I);
	}
	Store(Block + 3, Levels);
	Block[9] = static_cast<uint8>(bVibrate ? Frequency : 0);
}
}

bool FFormat::AcceptsInput(int32 Maximum) const
{
	return bBluetooth ? (Maximum == 10 || IsBluetoothSize(Maximum)) : Maximum == InputSize();
}

bool FFormat::AcceptsOutput(int32 Maximum) const
{
	// Some DualSense USB descriptors end at the last effect byte, others include 15 reserved bytes.
	return bBluetooth ? IsBluetoothSize(Maximum) : Maximum == OutputSize() || (!bDS4 && Maximum == 48);
}

bool FDecoder::Calibrate(TConstArrayView<uint8> Report)
{
	const bool bUsb4 = Format.bDS4 && !Format.bBluetooth;
	if (Report.Num() < (bUsb4 ? 37 : 41) || Report[0] != (bUsb4 ? 2 : 5))
	{
		return false;
	}
	const uint8* Data = Report.GetData();
	if (Format.bBluetooth && Checksum(0xa3, Data, 37) != Word(Data + 37))
	{
		return false;
	}
	// USB DS4 and DualSense alternate +/- measurements. Wireless DS4 groups the positive samples first.
	const bool bGrouped = Format.bBluetooth && Format.bDS4;
	const double Speed = Signed(Data + 19) + Signed(Data + 21);
	FVector Bias{}, Center{}, Gyro{}, Accel{};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const uint8* G = Data + 7 + Axis * (bGrouped ? 2 : 4);
		const uint8* A = Data + 23 + Axis * 4;
		const int32 Span = Signed(G) - Signed(G + (bGrouped ? 6 : 2));
		const int32 Range = Signed(A) - Signed(A + 2);
		if (Span <= 0 || Range <= 0)
		{
			return false;
		}
		Bias[Axis] = Signed(Data + 1 + Axis * 2);
		Center[Axis] = (Signed(A) + Signed(A + 2)) * 0.5;
		Gyro[Axis] = Speed / Span;
		Accel[Axis] = 2. / Range;
		if (FMath::Abs(Bias[Axis]) > 1024 || FMath::Abs(Center[Axis]) > 1024 ||
			FMath::Abs(16 * Gyro[Axis] - 1) > .5 || FMath::Abs(8192 * Accel[Axis] - 1) > .5)
		{
			return false;
		}
	}
	GyroBias = Bias;
	AccelBias = Center;
	DegreesPerUnit = Gyro;
	GravityPerUnit = Accel;
	return true;
}

bool FDecoder::Decode(TConstArrayView<uint8> Report, FFrame& Frame)
{
	const bool bDS4 = Format.bDS4;
	const bool bBT = Format.bBluetooth;
	if (!Format.AcceptsInput(Report.Num()))
	{
		return false;
	}
	const uint8 Id = Report[0];
	if (bBT && Id == 1)
	{
		// Both models can start in basic mode. Only the first ten bytes have meaning.
		// Once in full mode never let an unchecksummed packet replace a validated reading.
		if (bReceivedFullReport || (Report[5] & 15) > 8)
		{
			return false;
		}
		Frame = {};
		Frame.bBasic = true;
		Frame.Controls = DecodeControls(Report.GetData(), true);
		return true;
	}
	if (bBT)
	{
		// The HID collection advertises a maximum, which can include several larger audio IDs.
		// Only consume reports carrying gamepad state and verify the CRC at this ID's wire boundary.
		if (bDS4 ? (Id < 0x11 || Id > 0x19 || (Id != 0x11 && !(Report[1] & 0x80)))
			: (Id != 0x31 || (Report[1] & 2)))
		{
			return false;
		}
		const int32 Size = bDS4 ? FMath::Min(78 + 64 * (Id - 0x11), MaxReportSize) : 78;
		if (Report.Num() < Size || Checksum(0xa1, Report.GetData(), Size - 4) != Word(Report.GetData() + Size - 4))
		{
			return false;
		}
	}
	else if (Id != 1)
	{
		return false;
	}
	// Offsets below use the USB layout, including its report ID.
	const uint8* Data = Report.GetData() + (bBT ? (bDS4 ? 2 : 1) : 0);
	if (bDS4 && Data[33] > (bBT ? 4 : 3))
	{
		return false;
	}
	bReceivedFullReport = true;
	const uint32 Tick = bDS4 ? static_cast<uint16>(Signed(Data + 10)) : Word(Data + 28);
	const uint32 Delta = bDS4 ? static_cast<uint16>(Tick - LastTick) : Tick - LastTick;
	LastTick = Tick;
	// Both clocks are multiples of a third of a microsecond. Keep fractional time over wraps.
	ThirdsUs += ThirdsUs ? uint64{Delta} * (bDS4 ? 16 : 1) : 3;
	Frame = {};
	Frame.Controls = DecodeControls(Data, bDS4);
	Frame.Motion.TimeUs = Frame.Touch.TimeUs = ThirdsUs / 3;
	const uint8* Imu = Data + (bDS4 ? 13 : 16);
	FVector Rate{}, Accel{};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Rate[Axis] = FMath::DegreesToRadians((Signed(Imu + Axis * 2) - GyroBias[Axis]) * DegreesPerUnit[Axis]);
		Accel[Axis] = (Signed(Imu + 6 + Axis * 2) - AccelBias[Axis]) * GravityPerUnit[Axis] * 9.80665;
	}
	Frame.Motion.Rate = {Rate.Z, -Rate.X, -Rate.Y};
	Frame.Motion.Acceleration = {-Accel.Z, Accel.X, Accel.Y};
	Frame.Motion.bGyro = Frame.Motion.bAccel = true;
	Frame.bClick = (Data[bDS4 ? 7 : 10] & 2) != 0;
	Frame.Status = DecodeStatus(Data, bDS4);
	Frame.Touch.Type = ESample::Touch;
	// DS4 can repeat older touch history. Use the current record only.
	Frame.bTouchFrame = !bDS4 || Data[33] != 0;
	if (Frame.bTouchFrame)
	{
		const uint8* Point = Data + (bDS4 ? 35 : 33);
		for (int32 I = 0; I < 2; ++I, Point += 4)
		{
			if (Point[0] & 0x80)
			{
				continue;
			}
			const int32 X = Point[1] | ((Point[2] & 15) << 8);
			const int32 Y = (Point[2] >> 4) | (Point[3] << 4);
			Frame.Touch.Contacts[Frame.Touch.Count++] = {Point[0] & 0x7fu,
				FVector2D{FMath::Min(X / 1920., 1.), FMath::Min(double(Y) / Format.Height(), 1.)}};
		}
	}
	return true;
}

FPacket Encode(FFormat Format, uint8 Sequence, const FOutput* Effect, bool bEndAnimation)
{
	FPacket Packet;
	const bool bDS4 = Format.bDS4;
	const bool bBT = Format.bBluetooth;
	if (Effect && Effect->Slot != ESlot::Light &&
		(bDS4 || (Effect->Slot != ESlot::Left && Effect->Slot != ESlot::Right)))
	{
		return Packet;
	}
	Packet.Size = Format.OutputSize();
	Packet.Bytes[0] = bDS4 ? (bBT ? 0x11 : 5) : (bBT ? 0x31 : 2);
	if (bBT)
	{
		Packet.Bytes[1] = bDS4 ? 0xc0 : static_cast<uint8>(Sequence << 4);
		Packet.Bytes[2] = bDS4 ? 0 : 0x10;
	}
	uint8* Payload = Packet.Bytes + (bBT ? 3 : 1);
	if (bEndAnimation && !bDS4)
	{
		Payload[38] = Payload[41] = 2;
	}
	if (Effect && Effect->Slot == ESlot::Light)
	{
		Payload[bDS4 ? 0 : 1] = bDS4 ? 2 : 4;
		uint8* RGB = Payload + (bDS4 ? 5 : 44);
		RGB[0] = Effect->Color.R;
		RGB[1] = Effect->Color.G;
		RGB[2] = Effect->Color.B;
	}
	else if (Effect)
	{
		const bool bLeft = Effect->Slot == ESlot::Left;
		Payload[0] = bLeft ? 8 : 4;
		EncodeTrigger(Payload + (bLeft ? 21 : 10), Effect->Trigger);
	}
	if (bBT)
	{
		FinishBluetooth(Packet);
	}
	return Packet;
}

FPacket EncodeTriggers(FFormat Format, uint8 Sequence,
	const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right)
{
	FPacket Packet;
	if (Format.bDS4)
	{
		return Packet;
	}
	const bool bBT = Format.bBluetooth;
	Packet.Size = Format.OutputSize();
	Packet.Bytes[0] = bBT ? 0x31 : 2;
	if (bBT)
	{
		Packet.Bytes[1] = static_cast<uint8>(Sequence << 4);
		Packet.Bytes[2] = 0x10;
	}
	uint8* Payload = Packet.Bytes + (bBT ? 3 : 1);
	Payload[0] = 0x0c; // Right (0x04) | Left (0x08).
	EncodeTrigger(Payload + 10, Right);
	EncodeTrigger(Payload + 21, Left);
	if (bBT)
	{
		FinishBluetooth(Packet);
	}
	return Packet;
}

void SetDs4AudioMode(FPacket& Packet)
{
	Packet.Bytes[2] = 0xa0; // Keep ordinary input reports flowing during the speaker session.
	FinishBluetooth(Packet);
}

FPacket EncodeRumble(FFormat Format, uint8 Sequence, uint8 Low, uint8 High)
{
	FPacket Packet = Encode(Format, Sequence, nullptr);
	uint8* Payload = Packet.Bytes + (Format.bBluetooth ? 3 : 1);
	// Only update the two motors. DualSense uses compatible vibration with haptics select.
	Payload[0] = Format.bDS4 ? 0x01 : 0x03;
	const int32 Motor = Format.bDS4 ? 3 : 2;
	Payload[Motor] = High;
	Payload[Motor + 1] = Low;
	if (Format.bBluetooth)
	{
		FinishBluetooth(Packet);
	}
	return Packet;
}

FPacket SpeakerControl(FFormat Format, uint8 Sequence, bool bEnable)
{
	FPacket Packet = Encode(Format, Sequence, nullptr);
	uint8* Common = Packet.Bytes + (Format.bBluetooth ? 3 : 1);
	if (Format.bDS4)
	{
		// Arm only the volume fields we own. Leave motors, light bar and microphone alone.
		Common[0] = Format.bBluetooth && bEnable ? 0xb0 : 0x80;
		Common[21] = bEnable ? 0x4f : 0;
		if (Format.bBluetooth)
		{
			Packet.Bytes[2] = bEnable ? 0xa0 : 0;
		}
		else
		{
			Common[22] = 0x85;
		}
	}
	else
	{
		Common[0] = 0xa0; // Speaker volume and output path only.
		Common[5] = bEnable ? 0x55 : 0;
		Common[7] = bEnable ? 0x30 : 0;
	}
	if (Format.bBluetooth)
	{
		FinishBluetooth(Packet);
	}
	return Packet;
}

FPacket BluetoothAudio(bool bDS4, uint8 Sequence, uint16 FrameNumber,
	TConstArrayView<uint8> Speaker, TConstArrayView<uint8> Grips)
{
	FPacket Packet;
	if ((Speaker.IsEmpty() && Grips.IsEmpty()) ||
		(!Speaker.IsEmpty() && Speaker.Num() != (bDS4 ? SbcPayloadSize : OpusPayloadSize)) ||
		(!Grips.IsEmpty() && (bDS4 || Grips.Num() != GripPayloadSize)))
	{
		return Packet;
	}
	uint8* Data = Packet.Bytes;
	if (bDS4)
	{
		Packet.Size = Ds4SpeakerSize;
		Data[0] = 0x17;
		Data[1] = 0x40;
		Data[2] = 0xa0;
		Data[3] = static_cast<uint8>(FrameNumber);
		Data[4] = static_cast<uint8>(FrameNumber >> 8);
		Data[5] = 0x02; // Internal speaker.
		FMemory::Memcpy(Data + 6, Speaker.GetData(), Speaker.Num());
	}
	else
	{
		// One session header and counter per tick, even when both outputs are playing.
		Packet.Size = Speaker.IsEmpty() ? DualSenseHapticSize : DualSenseSpeakerSize;
		Data[0] = Speaker.IsEmpty() ? 0x32 : 0x35;
		Data[1] = static_cast<uint8>(Sequence << 4);
		Data[2] = 0x91;
		Data[3] = 7;
		Data[4] = 0xfe;
		Data[9] = 0x10;
		Data[10] = static_cast<uint8>(FrameNumber);
		int32 Offset = 11;
		if (!Grips.IsEmpty())
		{
			Data[Offset++] = 0x92;
			Data[Offset++] = GripPayloadSize;
			FMemory::Memcpy(Data + Offset, Grips.GetData(), GripPayloadSize);
			Offset += GripPayloadSize;
		}
		if (!Speaker.IsEmpty())
		{
			Data[Offset++] = 0x93;
			Data[Offset++] = OpusPayloadSize;
			FMemory::Memcpy(Data + Offset, Speaker.GetData(), OpusPayloadSize);
		}
	}
	FinishBluetooth(Packet);
	return Packet;
}
}
