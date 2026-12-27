#include "SonyPadHid.h"

#include "Async/Async.h"
#include "Async/Future.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include "Misc/ScopeLock.h"
#include "SonyPadHidReports.h"
#include <atomic>

#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <cfgmgr32.h>
extern "C"
{
#include <hidsdi.h>
}
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

namespace SonyPad
{
namespace
{
// The worker publishes status even when gameplay isn't draining this pad's input.
class FHidReportBuffer
{
public:
	void Push(const Hid::FFrame& Frame, double Now)
	{
		FScopeLock Guard{&Lock};
		if (Queue.Num() >= 128 || Now - LastPacket > .1 || (!Queue.IsEmpty() && Now - FirstPacket > .1))
		{
			bGap = true;
			Queue.Reset();
		}
		if (Queue.IsEmpty())
		{
			FirstPacket = Now;
		}
		LastPacket = Now;
		LatestStatus = Frame.Status;
		LatestControls = Frame.Controls;
		Queue.Add(Frame);
	}

	[[nodiscard]] FHidSnapshot Snapshot(double Now, bool bCanWrite) const
	{
		FScopeLock Guard{&Lock};
		return IsLive(Now) ? FHidSnapshot{true, bCanWrite, LatestStatus, LatestControls} : FHidSnapshot{};
	}

	void Flush()
	{
		FScopeLock Guard{&Lock};
		Queue.Reset();
		bGap = false;
		bDelivered = false;
	}

	void Read(TArray<FSample>& Samples, FHidChannels Channels, double Now)
	{
		{
			FScopeLock Guard{&Lock};
			const bool bLive = IsLive(Now);
			if (!bLive || bGap)
			{
				if (bDelivered)
				{
					Samples.AddDefaulted_GetRef().Type = ESample::Discontinuity;
					if (Channels.Controls)
					{
						Channels.Controls->AddDefaulted();
					}
				}
				bDelivered = false;
				bGap = false;
			}
			if (!bLive)
			{
				Queue.Reset();
				return;
			}
			Swap(Queue, Batch);
		}
		for (Hid::FFrame& Frame : Batch)
		{
			if (Channels.Controls)
			{
				Channels.Controls->Add(Frame.Controls);
			}
			if (Frame.bBasic)
			{
				bDelivered |= Channels.Controls != nullptr;
				continue;
			}
			if (Channels.bGyro || Channels.bAccel)
			{
				Frame.Motion.bGyro = Channels.bGyro;
				Frame.Motion.bAccel = Channels.bAccel;
				Samples.Add(Frame.Motion);
			}
			if (Channels.bTouch && Frame.bTouchFrame)
			{
				Samples.Add(Frame.Touch);
			}
			if (Channels.bClick)
			{
				FSample& Click = Samples.AddDefaulted_GetRef();
				Click.Type = ESample::Click;
				Click.TimeUs = Frame.Motion.TimeUs;
				Click.Count = Frame.bClick ? 1 : 0;
			}
			bDelivered = Channels.Controls || Channels.bGyro || Channels.bAccel || Channels.bTouch || Channels.bClick;
		}
		Batch.Reset();
	}

private:
	[[nodiscard]] bool IsLive(double Now) const { return LastPacket > 0 && Now < LastPacket + .15; }

	mutable FCriticalSection Lock;
	TArray<Hid::FFrame> Queue;
	FSonyPadDeviceStatus LatestStatus;
	FStandardControls LatestControls;
	double FirstPacket = 0;
	double LastPacket = 0;
	bool bGap = false;
	// Only the game thread consumes batches.
	TArray<Hid::FFrame> Batch;
	bool bDelivered = false;
};

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidStatusLifetimeTest, "SonyGamepadFeatures.Windows.HidStatusLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FHidStatusLifetimeTest::RunTest(const FString&)
{
	FHidReportBuffer Buffer;
	Hid::FFrame Frame;
	Frame.Status.bValid = true;
	Frame.Status.BatteryPercent = 65;
	Buffer.Push(Frame, 1.);
	TestTrue(TEXT("Status is available before polling"), Buffer.Snapshot(1.01, true).Status == Frame.Status);

	// Deselecting flushes input. The worker keeps publishing status without any Read calls.
	Buffer.Flush();
	Frame.Status.BatteryPercent = 75;
	Frame.Status.bMicMuted = true;
	Buffer.Push(Frame, 2.);
	const auto Fresh = Buffer.Snapshot(2.149, true);
	TestTrue(TEXT("Unselected pad reports the latest status"), Fresh.bLive && Fresh.bWritable && Fresh.Status == Frame.Status);
	const auto Expired = Buffer.Snapshot(2.15, true);
	TestTrue(TEXT("Stale status and HID capabilities expire without polling"),
		!Expired.bLive && !Expired.bWritable && Expired.Status == FSonyPadDeviceStatus{});

	Frame.Status.BatteryPercent = 85;
	Buffer.Push(Frame, 3.);
	const auto Resumed = Buffer.Snapshot(3., false);
	TestTrue(TEXT("Read-only telemetry recovers"), Resumed.bLive && !Resumed.bWritable && Resumed.Status == Frame.Status);
	TArray<FSample> Samples;
	Buffer.Read(Samples, {true, false, false, false}, 3.01);
	TestEqual(TEXT("Status queries leave the current motion sample queued"), Samples.Num(), 1);
	Frame.Controls.bReady = true;
	Frame.Controls.Buttons = 4;
	Buffer.Push(Frame, 3.02);
	TestEqual(TEXT("Tester sees the live gamepad snapshot"), Buffer.Snapshot(3.021, true).Controls.Buttons, 4u);
	Frame.Controls.Buttons = 0;
	Buffer.Push(Frame, 3.03);
	TArray<FStandardControls> Controls;
	Buffer.Read(Samples, {false, false, false, false, &Controls}, 3.04);
	TestTrue(TEXT("Unconsumed digital edges"), Controls.Num() == 2 && Controls[0].Buttons == 4 && !Controls[1].Buttons);
	Buffer.Read(Samples, {false, false, false, false, &Controls}, 3.3);
	Buffer.Read(Samples, {false, false, false, false, &Controls}, 3.4);
	TestTrue(TEXT("Stale stream sends exactly one release"), Controls.Num() == 3 && !Controls.Last().bReady &&
		!Buffer.Snapshot(3.4, true).Controls.bReady);
	return true;
}
#endif

class FHidConnection final : public FHidPad
{
public:
	FHidConnection(HANDLE InFile, Hid::FFormat InFormat, bool bWrite, const HIDP_CAPS& Caps, bool bSpeaker, bool bHaptics)
		: File{InFile}, Format{InFormat}, bCanWrite{bWrite}, InputSize{Caps.InputReportByteLength},
		  OutputSize{Caps.OutputReportByteLength}, FeatureSize{Caps.FeatureReportByteLength}, bSpeakerReports{bSpeaker},
		  bHapticReports{bHaptics}
	{
		Worker = Async(EAsyncExecution::Thread, [this]() { Pump(); });
	}

	virtual ~FHidConnection() override
	{
		bStop.store(true);
		CancelIoEx(File, nullptr);
		Worker.Wait();
		CloseHandle(File);
	}

	virtual void Flush() override { Reports.Flush(); }
	[[nodiscard]] virtual bool ReaderExited() const override { return Worker.IsReady(); }
	virtual void Read(TArray<FSample>& Samples, FHidChannels Channels) override
	{
		Reports.Read(Samples, Channels, FPlatformTime::Seconds());
	}
	[[nodiscard]] virtual FHidSnapshot Snapshot() const override
	{
		return Reports.Snapshot(FPlatformTime::Seconds(), bCanWrite);
	}
	[[nodiscard]] virtual FString Describe() const override
	{
		return FString::Printf(TEXT("HID=%s calibration=%s error=%u maxIn=%d maxOut=%d speakerReports=%d hapticReports=%d"),
			Snapshot().bLive ? (bCanWrite ? TEXT("read/write") : TEXT("read")) : TEXT("waiting"),
			bCalibrated.load() ? TEXT("factory") : TEXT("nominal"), LastError.load(), InputSize, OutputSize,
			bSpeakerReports, bHapticReports);
	}

	[[nodiscard]] virtual bool HasSpeakerReports() const override { return bSpeakerReports; }
	[[nodiscard]] virtual bool HasHapticReports() const override { return bHapticReports; }

	[[nodiscard]] virtual bool RouteSpeaker(bool bEnable) override
	{
		FScopeLock Guard{&WriteLock};
		if (!bCanWrite || !bSpeakerReports || (bEnable && !CanSpeak()))
		{
			return false;
		}
		const bool bVolume = WriteLocked(Hid::SpeakerControl(Format, Sequence++, bEnable));
		bool bRoute = true;
		if (Format.bDS4 && !Format.bBluetooth && (bVolume || !bEnable))
		{
			// CUH-ZCT2 routes USB playback via a separate feature report. Restore stereo on release.
			TArray<uint8> Route;
			Route.SetNumZeroed(FeatureSize);
			Route[0] = 0xe0;
			Route[2] = bEnable ? 3 : 0;
			bRoute = HidD_SetFeature(File, Route.GetData(), 3) ||
				(FeatureSize > 3 && HidD_SetFeature(File, Route.GetData(), FeatureSize));
			if (!bRoute)
			{
				LastError.store(GetLastError());
			}
		}
		bSpeaking = bEnable && bVolume && bRoute;
		return bVolume && bRoute;
	}

	[[nodiscard]] virtual bool BeginGrips() override
	{
		FScopeLock Guard{&WriteLock};
		// Clear compatible vibration and haptics-select, including after a zero-motor rumble stop.
		return CanPlayGrips() && WriteLocked(Hid::Encode(Format, Sequence++, nullptr));
	}

	[[nodiscard]] virtual bool SendAudio(uint16 FrameNumber, TConstArrayView<uint8> Speaker,
		TConstArrayView<uint8> Grips) override
	{
		FScopeLock Guard{&WriteLock};
		return Format.bBluetooth && (Speaker.IsEmpty() || (bSpeaking && CanSpeak())) &&
			(Grips.IsEmpty() || CanPlayGrips()) &&
			WriteLocked(Hid::BluetoothAudio(Format.bDS4, Sequence++, FrameNumber, Speaker, Grips));
	}

	[[nodiscard]] virtual bool Send(const FOutput& Effect) override
	{
		// Resets are allowed even if fresh input has stopped arriving.
		if (!bCanWrite)
		{
			return false;
		}
		FScopeLock Guard{&WriteLock};
		if (!Format.bDS4 && Effect.Slot == ESlot::Light && !bLightInitialized)
		{
			// End the DualSense startup animation without enabling the motors.
			bLightInitialized = WriteLocked(Hid::Encode(Format, Sequence++, nullptr, true));
		}
		return WriteEffectLocked(Hid::Encode(Format, Sequence++, &Effect));
	}

	[[nodiscard]] virtual bool SendRumble(uint8 Low, uint8 High) override
	{
		FScopeLock Guard{&WriteLock};
		return bCanWrite && ((!Low && !High) || Snapshot().bLive) &&
			WriteEffectLocked(Hid::EncodeRumble(Format, Sequence++, Low, High));
	}

	[[nodiscard]] virtual bool SendTriggers(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) override
	{
		if (!bCanWrite || Format.bDS4)
		{
			return false;
		}
		FScopeLock Guard{&WriteLock};
		return WriteLocked(Hid::EncodeTriggers(Format, Sequence++, Left, Right));
	}

private:
	[[nodiscard]] bool WriteEffectLocked(Hid::FPacket Packet)
	{
		if (bSpeaking && Format.bDS4 && Format.bBluetooth && Packet.Size)
		{
			Hid::SetDs4AudioMode(Packet);
		}
		return WriteLocked(Packet);
	}

	// Allocate the sequence and submit under the same lock across game, audio and reader threads.
	[[nodiscard]] bool WriteLocked(const Hid::FPacket& Packet)
	{
		if (!Packet.Size || (Packet.Size > OutputSize && (Format.bBluetooth || Format.bDS4 || OutputSize != 48)))
		{
			return false;
		}
		OVERLAPPED Request{};
		Request.hEvent = CreateEventW(nullptr, true, false, nullptr);
		if (!Request.hEvent)
		{
			return false;
		}
		DWORD Bytes = 0;
		const DWORD Size = static_cast<DWORD>(OutputSize);
		bool bOk = WriteFile(File, Packet.Bytes, Size, &Bytes, &Request) != 0;
		if (!bOk && GetLastError() == ERROR_IO_PENDING)
		{
			if (WaitForSingleObject(Request.hEvent, 30) != WAIT_OBJECT_0)
			{
				CancelIoEx(File, &Request);
			}
			bOk = GetOverlappedResult(File, &Request, &Bytes, true) != 0;
		}
		if (!bOk || Bytes != Size)
		{
			LastError.store(bOk ? ERROR_WRITE_FAULT : GetLastError());
		}
		CloseHandle(Request.hEvent);
		return bOk && Bytes == Size;
	}

	void Pump()
	{
		Hid::FDecoder Decoder{Format};
		if (FeatureSize >= 35 && FeatureSize <= 4096)
		{
			TArray<uint8> Feature;
			Feature.SetNumZeroed(FeatureSize);
			if (Format.bDS4 && Format.bBluetooth)
			{
				Feature[0] = 2;
				HidD_GetFeature(File, Feature.GetData(), FeatureSize);
				Feature.Reset();
				Feature.SetNumZeroed(FeatureSize);
			}
			Feature[0] = Format.bDS4 && !Format.bBluetooth ? 2 : 5;
			if (HidD_GetFeature(File, Feature.GetData(), FeatureSize))
			{
				bCalibrated.store(Decoder.Calibrate(Feature));
			}
		}

		OVERLAPPED Request{};
		Request.hEvent = CreateEventW(nullptr, true, false, nullptr);
		if (!Request.hEvent)
		{
			LastError.store(GetLastError());
			return;
		}
		bool bRequestedFull = false;
		uint8 Data[Hid::MaxReportSize]{};
		while (!bStop.load())
		{
			DWORD Bytes = 0;
			ResetEvent(Request.hEvent);
			if (!ReadFile(File, Data, InputSize, &Bytes, &Request))
			{
				if (GetLastError() != ERROR_IO_PENDING)
				{
					LastError.store(GetLastError());
					break;
				}
				if (bStop.load())
				{
					CancelIoEx(File, &Request);
				}
				if (!GetOverlappedResult(File, &Request, &Bytes, true))
				{
					LastError.store(GetLastError());
					break;
				}
			}
			if (Format.bBluetooth && Bytes && Data[0] == 1 && bCanWrite && !bRequestedFull)
			{
				// Basic Bluetooth mode carries only ordinary controls. Request full reports once.
				bRequestedFull = true;
				FScopeLock Guard{&WriteLock};
				(void)WriteLocked(Hid::Encode(Format, Sequence++, nullptr));
			}
			Hid::FFrame Frame;
			if (!Decoder.Decode({Data, static_cast<int32>(Bytes)}, Frame))
			{
				continue;
			}
			Reports.Push(Frame, FPlatformTime::Seconds());
		}
		CloseHandle(Request.hEvent);
	}

	const HANDLE File;
	const Hid::FFormat Format;
	const bool bCanWrite;
	const int32 InputSize;
	const int32 OutputSize;
	const int32 FeatureSize;
	const bool bSpeakerReports;
	const bool bHapticReports;
	std::atomic<bool> bStop{false};
	std::atomic<bool> bCalibrated{false};
	std::atomic<uint32> LastError{0};
	uint8 Sequence = 0;
	FHidReportBuffer Reports;
	FCriticalSection WriteLock;
	bool bLightInitialized = false;
	bool bSpeaking = false;
	TFuture<void> Worker;
};

[[nodiscard]] bool HasReport(PHIDP_PREPARSED_DATA Description, HIDP_REPORT_TYPE Type, USHORT Count, uint8 Id, int32 Bytes)
{
	if (!Count || Count > 256)
	{
		return false;
	}
	TArray<HIDP_VALUE_CAPS> Values;
	Values.SetNumZeroed(Count);
	if (HidP_GetValueCaps(Type, Values.GetData(), &Count, Description) != HIDP_STATUS_SUCCESS)
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const auto& Value = Values[Index];
		if (Value.ReportID == Id && Value.BitSize == 8 && Value.ReportCount == Bytes - 1)
		{
			return true;
		}
	}
	return false;
}
}

TOptional<TArray<FHidDevice>> FindHidDevices()
{
	TArray<FHidDevice> Devices;
	GUID HidClass{};
	HidD_GetHidGuid(&HidClass);
	ULONG Length = 0;
	if (CM_Get_Device_Interface_List_SizeW(&Length, &HidClass, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS ||
		Length == 0 || Length > MAX_int32)
	{
		return {};
	}
	TArray<WCHAR> Paths;
	Paths.SetNumZeroed(static_cast<int32>(Length));
	if (CM_Get_Device_Interface_ListW(&HidClass, nullptr, Paths.GetData(), Length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS)
	{
		// A device can arrive between the size and list calls. Keep existing routes until the next scan.
		return {};
	}
	for (const WCHAR* Cursor = Paths.GetData(); *Cursor; Cursor += FCString::Strlen(Cursor) + 1)
	{
		const FString Path{Cursor};
		if (!Path.Contains(TEXT("VID_054C")) && !Path.Contains(TEXT("VID&0002054C")) && !Path.Contains(TEXT("VID&0001054C")))
		{
			continue;
		}
		HANDLE File = CreateFileW(Cursor, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (File == INVALID_HANDLE_VALUE)
		{
			continue;
		}
		HIDD_ATTRIBUTES Attributes{};
		Attributes.Size = sizeof(Attributes);
		const bool bSony = HidD_GetAttributes(File, &Attributes) && Attributes.VendorID == 0x054c;
		CloseHandle(File);
		const uint16 Pid = Attributes.ProductID;
		if (!bSony || (Pid != 0x05c4 && Pid != 0x09cc && Pid != 0x0ce6 && Pid != 0x0df2))
		{
			continue;
		}
		FString Container;
		const auto Transport = IdentifyTransport(Path, &Container);
		if (Transport == ETransport::Usb || Transport == ETransport::Bluetooth)
		{
			Devices.Add({Path, Container, Pid, Transport});
		}
	}
	return Devices;
}

TUniquePtr<FHidPad> FHidPad::Open(const FString& Path, uint16 Product, ETransport Transport)
{
	if (Path.IsEmpty() || (Transport != ETransport::Usb && Transport != ETransport::Bluetooth))
	{
		return nullptr;
	}
	const bool bDS4 = Product == 0x05c4 || Product == 0x09cc;
	if (!bDS4 && Product != 0x0ce6 && Product != 0x0df2)
	{
		return nullptr;
	}
	const Hid::FFormat Format{bDS4, Transport == ETransport::Bluetooth};
	const auto OpenPath = [&](DWORD Access)
	{
		return CreateFileW(*Path, Access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
			OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
	};
	HANDLE File = OpenPath(GENERIC_READ | GENERIC_WRITE);
	const bool bWrite = File != INVALID_HANDLE_VALUE;
	if (!bWrite)
	{
		File = OpenPath(GENERIC_READ);
	}
	if (File == INVALID_HANDLE_VALUE)
	{
		return nullptr;
	}
	HIDD_ATTRIBUTES Attributes{};
	Attributes.Size = sizeof(Attributes);
	PHIDP_PREPARSED_DATA Description = nullptr;
	if (!HidD_GetAttributes(File, &Attributes) || Attributes.VendorID != 0x054c ||
		Attributes.ProductID != Product || !HidD_GetPreparsedData(File, &Description))
	{
		CloseHandle(File);
		return nullptr;
	}
	HIDP_CAPS Caps{};
	const auto Result = HidP_GetCaps(Description, &Caps);
	const bool bHaptics = Result == HIDP_STATUS_SUCCESS && Format.bBluetooth && !bDS4 &&
		Caps.OutputReportByteLength >= Hid::DualSenseHapticSize &&
		HasReport(Description, HidP_Output, Caps.NumberOutputValueCaps, 0x32, Hid::DualSenseHapticSize);
	const int32 AudioSize = bDS4 ? Hid::Ds4SpeakerSize : Hid::DualSenseSpeakerSize;
	const bool bSpeaker = Result == HIDP_STATUS_SUCCESS && (Format.bBluetooth
		? Caps.OutputReportByteLength >= AudioSize &&
			HasReport(Description, HidP_Output, Caps.NumberOutputValueCaps, bDS4 ? 0x17 : 0x35, AudioSize)
		: !bDS4 || (Product == 0x09cc && Caps.FeatureReportByteLength >= 3 && Caps.FeatureReportByteLength <= 4096 &&
			HasReport(Description, HidP_Feature, Caps.NumberFeatureValueCaps, 0xe0, 3)));
	HidD_FreePreparsedData(Description);
	if (Result != HIDP_STATUS_SUCCESS || Caps.UsagePage != 1 || Caps.Usage != 5 ||
		!Format.AcceptsInput(Caps.InputReportByteLength))
	{
		CloseHandle(File);
		return nullptr;
	}
	return MakeUnique<FHidConnection>(File, Format, bWrite && Format.AcceptsOutput(Caps.OutputReportByteLength),
		Caps, bSpeaker, bHaptics);
}
}
