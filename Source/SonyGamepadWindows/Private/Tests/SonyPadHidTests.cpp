#if WITH_DEV_AUTOMATION_TESTS
#include "SonyPadHidReports.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

namespace SonyPad::Hid
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidInputTest, "SonyGamepadFeatures.Windows.HidInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidInputTest::RunTest(const FString&)
{
	FFrame Frame;
	for (const bool bDS4 : {true, false})
	{
		FDecoder Decoder{{bDS4, false}};
		uint8 Calibration[41]{};
		Calibration[0] = bDS4 ? 2 : 5;
		TestFalse(TEXT("Zero calibration rejected"), Decoder.Calibrate(Calibration));
		Calibration[20] = 4;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Calibration[8 + Axis * 4] = Calibration[24 + Axis * 4] = 0x20;
			Calibration[10 + Axis * 4] = Calibration[26 + Axis * 4] = 0xe0;
		}
		Calibration[1] = 10;
		TestTrue(TEXT("Factory calibration"), Decoder.Calibrate(Calibration));
		uint8 Packet[64]{1};
		const int32 Imu = bDS4 ? 13 : 16;
		Packet[Imu] = 26;
		Packet[Imu + 9] = 0x20;
		Packet[bDS4 ? 7 : 10] = 2;
		if (bDS4)
		{
			Packet[33] = 1;
		}
		const int32 Point = bDS4 ? 35 : 33;
		Packet[Point] = 25;
		Packet[Point + 1] = 0xc0;
		Packet[Point + 2] = 0x13;
		Packet[Point + 3] = 0x12;
		Packet[Point + 4] = 88;
		const int32 Clock = bDS4 ? 10 : 28;
		for (int32 I = 0; I < (bDS4 ? 2 : 4); ++I)
		{
			Packet[Clock + I] = 0xff;
		}
		TestFalse(TEXT("Reject short input"), Decoder.Decode({Packet, 63}, Frame));
		TestTrue(TEXT("USB input"), Decoder.Decode(Packet, Frame));
		TestTrue(TEXT("Gyro sign and bias"), FMath::IsNearlyEqual(Frame.Motion.Rate.Y, -UE_DOUBLE_PI / 180, 1.e-6));
		TestTrue(TEXT("One g upward"), Frame.Motion.Acceleration.Equals(FVector{0, 0, 9.80665}, 1.e-5));
		TestTrue(TEXT("Two independent contacts and click"), Frame.bClick && Frame.bTouchFrame &&
			Frame.Touch.Count == 2 && Frame.Touch.Contacts[0].Id == 25 && Frame.Touch.Contacts[1].Id == 88);
		TestTrue(TEXT("Packed xy"), Frame.Touch.Contacts[0].Position.Equals(
			FVector2D{.5, 289. / (bDS4 ? 942 : 1080)}, 1.e-6));
		const uint64 First = Frame.Motion.TimeUs;
		for (int32 I = 0; I < (bDS4 ? 2 : 4); ++I)
		{
			Packet[Clock + I] = 0;
		}
		Packet[Clock] = 2;
		Packet[Point] |= 0x80;
		Packet[Point + 4] |= 0x80;
		TestTrue(TEXT("Contact lift"), Decoder.Decode(Packet, Frame) && Frame.Touch.Count == 0);
		TestEqual(TEXT("Clock wrap"), Frame.Motion.TimeUs - First, uint64(bDS4 ? 16 : 1));

		// Fixed independent CRC-32 fixtures (zlib, with the Bluetooth input prefix).
		FDecoder Wireless{{bDS4, true}};
		uint8 Basic[MaxReportSize]{1, 127, 128, 128, 127, 0x28, 0x02, 0, 255, 51};
		TestFalse(TEXT("Reject truncated basic frame"), Wireless.Decode({Basic, 9}, Frame));
		TestTrue(TEXT("Basic Bluetooth gamepad with no sensor data"),
			Wireless.Decode({Basic, 10}, Frame) && Frame.bBasic && Frame.Controls.bReady &&
			Frame.Controls.Buttons == 0x804 && Frame.Controls.L2 == 1.f && Frame.Controls.R2 == .2f &&
			!Frame.Motion.bGyro && !Frame.bTouchFrame && !Frame.Status.bValid);
		TestTrue(TEXT("Windows-padded basic Bluetooth gamepad"), Wireless.Decode(Basic, Frame));
		uint8 BT[78]{};
		BT[0] = bDS4 ? 0x11 : 0x31;
		if (bDS4)
		{
			BT[35] = 1;
		}
		BT[bDS4 ? 37 : 34] = 0x81;
		BT[bDS4 ? 41 : 38] = 0x80;
		const uint32 Crc = bDS4 ? 0x8895efa5u : 0x1eebcecau;
		for (int32 I = 0; I < 4; ++I)
		{
			BT[74 + I] = static_cast<uint8>(Crc >> (8 * I));
		}
		TestTrue(TEXT("Bluetooth input"), Wireless.Decode(BT, Frame) && !Frame.Touch.Count);
		TestFalse(TEXT("Basic reports cannot override a full stream"), Wireless.Decode(Basic, Frame));
		uint8 Padded[MaxReportSize]{};
		FMemory::Memcpy(Padded, BT, sizeof(BT));
		Padded[90] = 0xff;
		TestTrue(TEXT("547-byte Windows transfer uses the report CRC, excluding padding"), Wireless.Decode(Padded, Frame));
		Padded[23] ^= 1;
		TestFalse(TEXT("Invalid CRC in padded report"), Wireless.Decode(Padded, Frame));
		BT[11] ^= 1;
		TestFalse(TEXT("Reject damaged wireless frame"), Wireless.Decode(BT, Frame));
	}

	// Telemetry decoding: DS4 battery & 3.5mm jack, DualSense trigger firmware states, battery, jack & mic mute.
	{
		FDecoder Ds4{{true, false}};
		uint8 Ds4Usb[64]{1};
		Ds4Usb[30] = 0x10 | 0x20 | 0x40 | 7; // Cable + headphone + mic + level 7 (75% charging).
		TestTrue(TEXT("DS4 telemetry decode"), Ds4.Decode(Ds4Usb, Frame) && Frame.Status.bValid);
		TestTrue(TEXT("DS4 charging battery"), Frame.Status.BatteryState == ESonyPadBatteryState::Charging && Frame.Status.BatteryPercent == 75);
		TestTrue(TEXT("DS4 headset detected"), Frame.Status.HeadsetState == ESonyPadHeadsetType::Headset);
		TestTrue(TEXT("DS4 has no trigger state"), Frame.Status.LeftTriggerState == ESonyPadTriggerEffectState::Unknown);
		Ds4Usb[30] = 0x10 | 0x20 | 11; // Cable + headphone only + full (11).
		TestTrue(TEXT("DS4 full + headphone"), Ds4.Decode(Ds4Usb, Frame) &&
			Frame.Status.BatteryState == ESonyPadBatteryState::Full && Frame.Status.BatteryPercent == 100 &&
			Frame.Status.HeadsetState == ESonyPadHeadsetType::Headphone);
	}
	{
		FDecoder Ds5{{false, false}};
		uint8 Ds5Usb[64]{1};
		Ds5Usb[42] = 0x20; // Right status = 2 (WeaponFired).
		Ds5Usb[43] = 0x10; // Left status = 1 (FeedbackActive).
		Ds5Usb[48] = 0x12; // Left effect = 1 (Feedback), Right effect = 2 (Weapon).
		Ds5Usb[53] = 0x16; // Charging (1), level 6 (65%).
		Ds5Usb[54] = 0x05; // Headphone (bit 0) + mic muted (bit 2).
		TestTrue(TEXT("DualSense telemetry decode"), Ds5.Decode(Ds5Usb, Frame) && Frame.Status.bValid);
		TestTrue(TEXT("DualSense left feedback active"), Frame.Status.LeftTriggerState == ESonyPadTriggerEffectState::FeedbackActive);
		TestTrue(TEXT("DualSense right weapon fired"), Frame.Status.RightTriggerState == ESonyPadTriggerEffectState::WeaponFired);
		TestTrue(TEXT("DualSense charging 65%"), Frame.Status.BatteryState == ESonyPadBatteryState::Charging && Frame.Status.BatteryPercent == 65);
		TestTrue(TEXT("DualSense headphone + mic mute"), Frame.Status.HeadsetState == ESonyPadHeadsetType::Headphone && Frame.Status.bMicMuted);

		Ds5Usb[42] = 0x10; // Right status = 1 (VibrationActive).
		Ds5Usb[43] = 0x10; // Left status = 1 (WeaponPulling).
		Ds5Usb[48] = 0x23; // Left effect = 2 (Weapon), Right effect = 3 (Vibration).
		Ds5Usb[53] = 0x20; // Full.
		Ds5Usb[54] = 0x03; // Headset (HP + mic), unmuted.
		TestTrue(TEXT("DualSense weapon pulling + vibration active"), Ds5.Decode(Ds5Usb, Frame) &&
			Frame.Status.LeftTriggerState == ESonyPadTriggerEffectState::WeaponPulling &&
			Frame.Status.RightTriggerState == ESonyPadTriggerEffectState::VibrationActive &&
			Frame.Status.BatteryState == ESonyPadBatteryState::Full && Frame.Status.BatteryPercent == 100 &&
			Frame.Status.HeadsetState == ESonyPadHeadsetType::Headset && !Frame.Status.bMicMuted);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpeakerPacketTest, "SonyGamepadFeatures.Windows.SpeakerPackets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpeakerPacketTest::RunTest(const FString&)
{
	const FFormat Wireless{true, true};
	TestTrue(TEXT("Descriptor maxima are not logical lengths"), Wireless.AcceptsInput(547) && Wireless.AcceptsOutput(547) &&
		Wireless.AcceptsInput(78) && !Wireless.AcceptsInput(77) && !Wireless.AcceptsOutput(548));
	const FFormat Wired{false, false};
	TestTrue(TEXT("Known USB DualSense layouts only"), Wired.AcceptsOutput(48) && Wired.AcceptsOutput(63) &&
		!Wired.AcceptsOutput(47) && !Wired.AcceptsInput(547));
	uint8 Input[MaxReportSize]{0x12, 0x80};
	// Independent zlib CRC fixtures at the logical packet boundaries.
	Input[138] = 0x2d;
	Input[139] = 0xc0;
	Input[140] = 0x3a;
	Input[141] = 0xe4;
	FDecoder Decoder{Wireless};
	FFrame Frame;
	TestTrue(TEXT("Larger DS4 state report padded to 547"), Decoder.Decode(Input, Frame));
	TestFalse(TEXT("Larger report truncated to 78"), Decoder.Decode({Input, 78}, Frame));
	const auto Volume4 = SpeakerControl({true, false}, 0, true);
	const auto Volume5 = SpeakerControl(Wired, 0, true);
	TestTrue(TEXT("DS4 USB speaker leaves lights and motors alone"),
		Volume4.Bytes[1] == 0x80 && Volume4.Bytes[22] && Volume4.Bytes[23] == 0x85);
	TestTrue(TEXT("DualSense USB speaker-only route"), Volume5.Bytes[1] == 0xa0 && Volume5.Bytes[6] &&
		Volume5.Bytes[8] == 0x30 && !Volume5.Bytes[10] && !SpeakerControl(Wired, 0, false).Bytes[8]);
	const auto Arm = SpeakerControl(Wireless, 0, true);
	TestTrue(TEXT("DS4 keeps input while streaming"), Arm.Bytes[2] == 0xa0 && Arm.Bytes[24] &&
		!SpeakerControl(Wireless, 0, false).Bytes[2]);
	uint8 Sbc[SbcPayloadSize]{};
	uint8 Opus[OpusPayloadSize]{};
	TestEqual(TEXT("Reject incorrect payload type"), BluetoothAudio(false, 0, 0, Sbc).Size, 0);
	const auto Ds4 = BluetoothAudio(true, 3, 0x1234, Sbc);
	const auto Ds5 = BluetoothAudio(false, 3, 0x1234, Opus);
	TestTrue(TEXT("DS4 speaker frame counter and lane"), Ds4.Size == 462 && Ds4.Bytes[0] == 0x17 &&
		Ds4.Bytes[3] == 0x34 && Ds4.Bytes[4] == 0x12 && Ds4.Bytes[5] == 2);
	TestTrue(TEXT("DualSense Opus header"), Ds5.Size == 334 && Ds5.Bytes[1] == 0x30 &&
		Ds5.Bytes[10] == 0x34 && Ds5.Bytes[11] == 0x93 && Ds5.Bytes[12] == 200);
	for (int32 I = 0; I < 4; ++I)
	{
		TestEqual(TEXT("DS4 speaker CRC"), Ds4.Bytes[458 + I], static_cast<uint8>(0xfada5e91u >> (I * 8)));
		TestEqual(TEXT("DualSense speaker CRC"), Ds5.Bytes[330 + I], static_cast<uint8>(0x0e891002u >> (I * 8)));
	}
	TestTrue(TEXT("Collection padding silent"), !Ds5.Bytes[334] && !Ds4.Bytes[462] && !Ds4.Bytes[546]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripPacketTest, "SonyGamepadFeatures.Windows.GripPackets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGripPacketTest::RunTest(const FString&)
{
	uint8 Pcm[GripPayloadSize]{0x80, 0x7f};
	Pcm[63] = 0xa5;
	uint8 Opus[OpusPayloadSize]{0xf4};
	Opus[199] = 0x57;
	const auto Grips = BluetoothAudio(false, 0x1f, 0x1ff, {}, Pcm);
	const auto Both = BluetoothAudio(false, 0x1f, 0x1ff, Opus, Pcm);
	TestTrue(TEXT("Actuator-only report"), Grips.Size == 142 && Grips.Bytes[0] == 0x32);
	TestTrue(TEXT("Single combined report"), Both.Size == 334 && Both.Bytes[0] == 0x35 &&
		Both.Bytes[77] == 0x93 && Both.Bytes[78] == 200 && Both.Bytes[79] == 0xf4 && Both.Bytes[278] == 0x57);
	for (const auto* Packet : {&Grips, &Both})
	{
		const uint8* Data = Packet->Bytes;
		TestTrue(TEXT("Four-bit sequence and shared eight-bit session counter"), Data[1] == 0xf0 && Data[2] == 0x91 &&
			Data[3] == 7 && Data[4] == 0xfe && Data[9] == 16 && Data[10] == 0xff);
		TestTrue(TEXT("Signed stereo actuator block"), Data[11] == 0x92 && Data[12] == 64 &&
			Data[13] == 0x80 && Data[14] == 0x7f && Data[76] == 0xa5);
		const uint32 Expected = Packet == &Grips ? 0x8d74a2b5u : 0x7a8ca0d0u;
		for (int32 I = 0; I < 4; ++I)
		{
			TestEqual(TEXT("CRC before Windows padding"), Data[Packet->Size - 4 + I], static_cast<uint8>(Expected >> (8 * I)));
		}
		TestTrue(TEXT("Collection padding silent"), !Data[Packet->Size] && !Data[MaxReportSize - 1]);
	}
	TestTrue(TEXT("Reject DS4, empty, truncated or oversized blocks"), !BluetoothAudio(true, 0, 0, {}, Pcm).Size &&
		!BluetoothAudio(false, 0, 0, {}).Size && !BluetoothAudio(false, 0, 0, Opus, {Pcm, 63}).Size &&
		!BluetoothAudio(false, 0, 0, {}, Opus).Size && !BluetoothAudio(false, 0, 0, {Opus, 199}, Pcm).Size);
	const auto Arm = Encode({false, true}, 0, nullptr);
	TestTrue(TEXT("Returning to audio mode clears both rumble styles"), Arm.Bytes[0] == 0x31 &&
		Arm.Bytes[2] == 0x10 && !Arm.Bytes[3] && !Arm.Bytes[41]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidGamepadTest, "SonyGamepadFeatures.Windows.HidGamepad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidGamepadTest::RunTest(const FString&)
{
	for (const bool bDS4 : {true, false})
	{
		for (const bool bBluetooth : {true, false})
		{
			const FFormat Format{bDS4, bBluetooth};
			FDecoder Decoder{Format};
			uint8 Data[MaxReportSize]{};
			Data[0] = bBluetooth ? (bDS4 ? 0x11 : 0x31) : 1;
			uint8* Aligned = Data + (bBluetooth ? (bDS4 ? 2 : 1) : 0);
			Aligned[2] = Aligned[3] = 255;
			const int32 Hat = bDS4 ? 5 : 8;
			const int32 L2 = bDS4 ? 8 : 5;
			Aligned[Hat] = 0xf1;
			Aligned[Hat + 1] = 0xf3;
			Aligned[L2] = 51;
			Aligned[L2 + 1] = 204;
			if (bBluetooth)
			{
				Data[1] = bDS4 ? 0x80 : 1;
				const uint32 Crc = bDS4 ? 0xaaed9f48u : 0xc8c278e5u;
				for (int32 I = 0; I < 4; ++I)
				{
					Data[74 + I] = static_cast<uint8>(Crc >> (8 * I));
				}
			}
			FFrame Frame;
			TestTrue(TEXT("Controller frame"), Decoder.Decode({Data, bBluetooth ? MaxReportSize : 64}, Frame));
			const auto& Controls = Frame.Controls;
			TestTrue(TEXT("Stick range and Y convention"), Controls.bReady && Controls.LeftStick == FVector2D{-1., -1.} &&
				Controls.RightStick == FVector2D{1., 1.});
			TestTrue(TEXT("Analog triggers"), Controls.L2 == .2f && Controls.R2 == .8f);
			TestEqual(TEXT("Face, shoulders, sticks, menu and diagonal D-pad"), Controls.Buttons, 0x3e7fu);
			if (!bBluetooth)
			{
				Aligned[1] = Aligned[3] = 127;
				Aligned[2] = Aligned[4] = 128;
				Aligned[Hat + 1] = 0;
				const uint32 Directions[]{64, 576, 512, 640, 128, 384, 256, 320, 0};
				for (int32 Index = 0; Index < UE_ARRAY_COUNT(Directions); ++Index)
				{
					Aligned[Hat] = static_cast<uint8>(Index);
					TestTrue(TEXT("Hat and neutral sticks"), Decoder.Decode({Data, 64}, Frame) &&
						Controls.Buttons == Directions[Index] && Controls.LeftStick.IsZero() && Controls.RightStick.IsZero());
				}
				const uint32 Faces[]{16, 4, 8, 32};
				for (int32 Index = 0; Index < UE_ARRAY_COUNT(Faces); ++Index)
				{
					Aligned[Hat] = static_cast<uint8>((16 << Index) | 8);
					TestTrue(TEXT("Square cross circle triangle"), Decoder.Decode({Data, 64}, Frame) && Controls.Buttons == Faces[Index]);
				}
			}

			const auto Run = EncodeRumble(Format, 2, 192, 32);
			const auto Stop = EncodeRumble(Format, 2, 0, 0);
			const int32 Base = bBluetooth ? 3 : 1;
			const int32 Motor = Base + (bDS4 ? 3 : 2);
			TestTrue(TEXT("Only motor fields enabled"), Run.Bytes[Base] == (bDS4 ? 1 : 3) && !Run.Bytes[Base + 1] &&
				Run.Bytes[Motor] == 32 && Run.Bytes[Motor + 1] == 192 && Run.Size == Format.OutputSize());
			TestTrue(TEXT("Explicit stop"), Stop.Bytes[Base] == Run.Bytes[Base] && !Stop.Bytes[Motor] && !Stop.Bytes[Motor + 1]);
			if (bBluetooth)
			{
				const uint32 Crc = bDS4 ? 0xb1d7355eu : 0x71dcf430u;
				for (int32 I = 0; I < 4; ++I)
				{
					TestEqual(TEXT("Motor CRC"), Run.Bytes[74 + I], static_cast<uint8>(Crc >> (8 * I)));
				}
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidOutputTest, "SonyGamepadFeatures.Windows.HidOutput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidOutputTest::RunTest(const FString&)
{
	FOutput Out;
	Out.Color = FColor{1, 2, 3};
	for (const bool bDS4 : {true, false})
	{
		const auto Usb = Encode({bDS4, false}, 0, &Out);
		TestTrue(TEXT("USB lighting only"), Usb.Size == (bDS4 ? 32 : 63) && Usb.Bytes[0] == (bDS4 ? 5 : 2) &&
			Usb.Bytes[1] == (bDS4 ? 2 : 0) && Usb.Bytes[bDS4 ? 6 : 45] == 1 && Usb.Bytes[bDS4 ? 8 : 47] == 3);
		const auto BT = Encode({bDS4, true}, 2, &Out);
		const uint32 Crc = bDS4 ? 0x8c74ee98u : 0x2baee977u;
		for (int32 I = 0; I < 4; ++I)
		{
			TestEqual(TEXT("Wireless output CRC"), BT.Bytes[74 + I], static_cast<uint8>(Crc >> (8 * I)));
		}
	}
	Out.Slot = ESlot::Right;
	TestEqual(TEXT("No DS4 trigger reports"), Encode({true, false}, 0, &Out).Size, 0);
	Out.Trigger.Mode = ESonyPadTriggerMode::Weapon;
	const auto Right = Encode({false, false}, 0, &Out);
	TestTrue(TEXT("Right weapon only"), Right.Bytes[1] == 4 && Right.Bytes[11] == 0x25 &&
		Right.Bytes[12] == 0x44 && Right.Bytes[14] == 1 && !Right.Bytes[22]);
	Out.Slot = ESlot::Left;
	Out.Trigger.Mode = ESonyPadTriggerMode::Vibration;
	const auto Left = Encode({false, true}, 0, &Out);
	TestTrue(TEXT("Wireless left vibration"), Left.Bytes[3] == 8 && Left.Bytes[24] == 0x26 &&
		Left.Bytes[25] == 0xfc && Left.Bytes[26] == 3 && Left.Bytes[33] == 8);
	Out.Trigger.Mode = ESonyPadTriggerMode::Feedback;
	TestEqual(TEXT("Feedback"), Encode({false, false}, 0, &Out).Bytes[22], uint8{0x21});
	Out.Trigger.Mode = ESonyPadTriggerMode::Off;
	TestEqual(TEXT("Reset"), Encode({false, false}, 0, &Out).Bytes[22], uint8{5});

	// Atomic dual-trigger encoding over USB and Bluetooth.
	FSonyPadTriggerEffect LeftEffect;
	LeftEffect.Mode = ESonyPadTriggerMode::Feedback;
	LeftEffect.Position = 2;
	LeftEffect.Strength = 4;
	FSonyPadTriggerEffect RightEffect;
	RightEffect.Mode = ESonyPadTriggerMode::Weapon;
	RightEffect.Position = 3;
	RightEffect.EndPosition = 6;
	RightEffect.Strength = 7;
	TestEqual(TEXT("No DS4 dual trigger packet"), EncodeTriggers({true, false}, 0, LeftEffect, RightEffect).Size, 0);
	const auto PairUsb = EncodeTriggers({false, false}, 0, LeftEffect, RightEffect);
	TestTrue(TEXT("Atomic USB dual trigger"), PairUsb.Size == 63 && PairUsb.Bytes[0] == 2 && PairUsb.Bytes[1] == 0x0c &&
		PairUsb.Bytes[11] == 0x25 && PairUsb.Bytes[14] == 6 && PairUsb.Bytes[22] == 0x21);
	const auto PairBt = EncodeTriggers({false, true}, 3, LeftEffect, RightEffect);
	TestTrue(TEXT("Atomic BT dual trigger"), PairBt.Size == 78 && PairBt.Bytes[0] == 0x31 && PairBt.Bytes[1] == 0x30 &&
		PairBt.Bytes[2] == 0x10 && PairBt.Bytes[3] == 0x0c && PairBt.Bytes[13] == 0x25 && PairBt.Bytes[24] == 0x21);
	return true;
}
}
#endif
