#pragma once

#include "SonyPadBackend.h"

namespace SonyPad::Hid
{
// HID wire formats (zero-based offsets in the USB layout including report ID).
//
// Input reports:
//   Both models have LX, LY, RX, RY at 1..4. DS4 has buttons at 5..7 and L2/R2 at 8..9.
//   DualSense has L2/R2 at 5..6 and buttons at 8..10. Both use DS4 offsets for basic BT ID 0x01.
//   USB (64 B, ID 0x01):
//     DS4 (05C4/09CC)     : click@7 (&0x02), clock@10 (u16, 16/3 us), gyro@13, accel@19,
//                           touchCount@33 (<=3 USB / <=4 BT), contacts@35 (2x4 B, 1920x942)
//     DualSense (0CE6/0DF2): click@10 (&0x02), gyro@16, accel@22, clock@28 (u32, 1/3 us),
//                           contacts@33 (2x4 B, 1920x1080)
//   Bluetooth (normally 78 B, CRC-32 at the end of the report, before Windows padding):
//     DS4                 : ID 0x11, USB offsets shifted +2
//     DualSense           : ID 0x31, USB offsets shifted +1
//   Touch contact (4 B)   : [0] bit7=inactive, bits6..0=id; [1..3] packed 12-bit X, Y
//
// Calibration feature reports (gyroBias@1, gyroRefs@7, speedRefs@19, accelRefs@23; nominal 1/16 deg/s, 1/8192 g):
//   DS4 USB               : ID 0x02 (>=37 B), alternating +/- gyro/accel pairs
//   DS4 BT                : request 0x02 then ID 0x05 (>=41 B), grouped + then - gyro, CRC-32@37..40 (prefix 0xA3)
//   DualSense USB / BT    : ID 0x05 (>=41 B), alternating +/- pairs; BT validates CRC-32@37..40 (prefix 0xA3)
//
// Output reports (Payload starts at byte 1 on USB, byte 3 on BT; BT CRC-32@74..77 with prefix 0xA2):
//   Rumble                : high then low at Payload+3 (DS4, mask 0x01) or Payload+2 (DualSense, mask 0x03).
//   DS4                   : USB 32 B ID 0x05; BT 78 B ID 0x11 (hdr 0xC0 0x00); Light: Payload[0]=0x02, RGB@Payload+5
//   DualSense             : USB 63 B ID 0x02; BT 78 B ID 0x31 (hdr seq<<4, 0x10);
//                           EndAnim: Payload[38]=Payload[41]=0x02; Light: Payload[1]=0x04, RGB@Payload+44;
//                           Triggers: Payload[0]=0x04 (R2@Payload+10) / 0x08 (L2@Payload+21),
//                           opcodes 0x05 Off, 0x21 Feedback, 0x25 Weapon, 0x26 Vibration (freq@Block+9).
inline constexpr int32 MaxReportSize = 547;
inline constexpr int32 Ds4SpeakerSize = 462;
inline constexpr int32 DualSenseSpeakerSize = 334;
inline constexpr int32 DualSenseHapticSize = 142;
inline constexpr int32 GripRate = 3000;
inline constexpr int32 GripFrames = 32;
inline constexpr int32 GripPayloadSize = 2 * GripFrames;
inline constexpr int32 SbcPayloadSize = 4 * 109;
inline constexpr int32 OpusPayloadSize = 200;

struct FFormat
{
	bool bDS4;
	bool bBluetooth;

	[[nodiscard]] int32 InputSize() const { return bBluetooth ? 78 : 64; }
	[[nodiscard]] int32 OutputSize() const { return bBluetooth ? 78 : (bDS4 ? 32 : 63); }
	[[nodiscard]] int32 Height() const { return bDS4 ? 942 : 1080; }
	[[nodiscard]] bool AcceptsInput(int32 Maximum) const;
	[[nodiscard]] bool AcceptsOutput(int32 Maximum) const;
};

struct FFrame
{
	FStandardControls Controls;
	FSample Motion;
	FSample Touch;
	FSonyPadDeviceStatus Status;
	bool bBasic = false;
	bool bTouchFrame = false;
	bool bClick = false;
};

class FDecoder
{
public:
	explicit FDecoder(FFormat InFormat) : Format{InFormat} {}
	[[nodiscard]] bool Calibrate(TConstArrayView<uint8> Report);
	[[nodiscard]] bool Decode(TConstArrayView<uint8> Report, FFrame& Frame);

private:
	FFormat Format;
	bool bReceivedFullReport = false;
	FVector GyroBias{};
	FVector AccelBias{};
	FVector DegreesPerUnit{1. / 16.};
	FVector GravityPerUnit{1. / 8192.};
	uint32 LastTick = 0;
	uint64 ThirdsUs = 0;
};

struct FPacket
{
	// Windows transfers the collection maximum. Size is the logical report length including its CRC.
	uint8 Bytes[MaxReportSize]{};
	int32 Size = 0;
};

// A null effect requests full reports without setting motor or trigger flags.
[[nodiscard]] FPacket Encode(FFormat Format, uint8 Sequence, const FOutput* Effect, bool bEndAnimation = false);
[[nodiscard]] FPacket EncodeRumble(FFormat Format, uint8 Sequence, uint8 Low, uint8 High);
// Atomically encodes both L2 and R2 trigger effects into a single DualSense USB or Bluetooth report.
[[nodiscard]] FPacket EncodeTriggers(FFormat Format, uint8 Sequence,
	const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right);
[[nodiscard]] FPacket SpeakerControl(FFormat Format, uint8 Sequence, bool bEnable);
[[nodiscard]] FPacket BluetoothAudio(bool bDS4, uint8 Sequence, uint16 FrameNumber,
	TConstArrayView<uint8> Speaker, TConstArrayView<uint8> Grips = {});
void SetDs4AudioMode(FPacket& Packet);
}
