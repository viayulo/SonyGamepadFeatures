#include "SonyPadWindowsIO.h"

#include "Async/Async.h"
#include "Containers/Array.h"
#include "HAL/PlatformProcess.h"
#include "HAL/UnrealMemory.h"
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHid.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadSpeaker.h"
#include "Misc/Optional.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#endif
#include "String/BytesToHex.h"
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include "Microsoft/COMPointer.h"
#include <cfgmgr32.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <initguid.h>
#include <devguid.h>
#include <devpkey.h>
#include <usbiodef.h>
#include <wdmguid.h>
#include <functiondiscoverykeys_devpkey.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogSonyPadAudio, Log, All);

namespace SonyPad
{
namespace
{
[[nodiscard]] GUID ReadGuid(DEVINST Node, const DEVPROPKEY& Key)
{
	GUID Value{};
	ULONG Bytes = sizeof(Value);
	DEVPROPTYPE Type{};
	if (CM_Get_DevNode_PropertyW(Node, &Key, &Type, reinterpret_cast<PBYTE>(&Value), &Bytes, 0) != CR_SUCCESS ||
		Type != DEVPROP_TYPE_GUID || Bytes != sizeof(Value))
	{
		return {};
	}
	return Value;
}

[[nodiscard]] FString ReadEnumerator(DEVINST Node)
{
	WCHAR Name[MAX_DEVICE_ID_LEN]{};
	ULONG Bytes = sizeof(Name);
	DEVPROPTYPE Type{};
	if (CM_Get_DevNode_PropertyW(Node, &DEVPKEY_Device_EnumeratorName, &Type,
		reinterpret_cast<PBYTE>(Name), &Bytes, 0) != CR_SUCCESS || Type != DEVPROP_TYPE_STRING ||
		Bytes < sizeof(WCHAR) || Bytes > sizeof(Name) || Bytes % sizeof(WCHAR) || Name[Bytes / sizeof(WCHAR) - 1])
	{
		return {};
	}
	return FString{Name};
}

[[nodiscard]] bool HasUsbDeviceInterface(DEVINST Node)
{
	// Pass the opaque instance ID back to Configuration Manager. An empty ID selects every device.
	WCHAR Id[MAX_DEVICE_ID_LEN]{};
	if (CM_Get_Device_IDW(Node, Id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS || !Id[0])
	{
		return false;
	}
	GUID Interface = GUID_DEVINTERFACE_USB_DEVICE;
	constexpr ULONG Flags = CM_GET_DEVICE_INTERFACE_LIST_PRESENT;
	TArray<WCHAR> Paths;
	for (int32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		ULONG Count = 0;
		if (CM_Get_Device_Interface_List_SizeW(&Count, &Interface, Id, Flags) != CR_SUCCESS ||
			Count <= 1 || Count > MAX_int32)
		{
			return false;
		}
		Paths.SetNumZeroed(static_cast<int32>(Count));
		const auto Result = CM_Get_Device_Interface_ListW(&Interface, Id, Paths.GetData(), Count, Flags);
		if (Result != CR_BUFFER_SMALL)
		{
			return Result == CR_SUCCESS && Paths[0] != 0;
		}
	}
	return false;
}

struct FTransportNode
{
	FString Enumerator;
	GUID Bus{};
	GUID SetupClass{};
	GUID Container{};
	bool bUsbInterface = false;
};

// An unset result means an intermediate collection (e.g. HID or a composite function).
[[nodiscard]] TOptional<ETransport> ClassifyNode(const FTransportNode& Info, const GUID& ControllerContainer)
{
	const FString& Name = Info.Enumerator;
	if (Info.Bus == GUID_BUS_TYPE_SW_DEVICE || Name == TEXT("ROOT") || Name == TEXT("SWD"))
	{
		return ETransport::Virtual;
	}
	// A Bluetooth radio can itself be a USB device.
	if (Info.SetupClass == GUID_DEVCLASS_BLUETOOTH || Name == TEXT("BTHENUM") || Name == TEXT("BTH") ||
		Name == TEXT("BTHLE") || Name == TEXT("BTHLEDEVICE") || Name == TEXT("BTHLEENUM"))
	{
		return ETransport::Bluetooth;
	}
	if (Info.bUsbInterface)
	{
		return Info.Bus == GUID_BUS_TYPE_USB && ControllerContainer != GUID{} && Info.Container == ControllerContainer
			? ETransport::Usb : ETransport::Unknown;
	}
	return {};
}
}

ETransport IdentifyTransport(const FString& Path, FString* Container)
{
	if (Path.IsEmpty())
	{
		return ETransport::Unknown;
	}
	WCHAR Id[MAX_DEVICE_ID_LEN]{};
	ULONG Bytes = sizeof(Id);
	DEVPROPTYPE Type{};
	if (CM_Get_Device_Interface_PropertyW(*Path, &DEVPKEY_Device_InstanceId, &Type,
		reinterpret_cast<PBYTE>(Id), &Bytes, 0) != CR_SUCCESS || Type != DEVPROP_TYPE_STRING ||
		Bytes < sizeof(WCHAR) || Bytes > sizeof(Id) || Bytes % sizeof(WCHAR) || Id[Bytes / sizeof(WCHAR) - 1] || !Id[0])
	{
		// Some providers return the PnP instance ID directly.
		if (Path.Len() >= MAX_DEVICE_ID_LEN)
		{
			return ETransport::Unknown;
		}
		FCString::Strncpy(Id, *Path, MAX_DEVICE_ID_LEN);
	}
	DEVINST Node{};
	if (CM_Locate_DevNodeW(&Node, Id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
	{
		return ETransport::Unknown;
	}
	const GUID ControllerContainer = ReadGuid(Node, DEVPKEY_Device_ContainerId);
	if (Container && ControllerContainer != GUID{})
	{
		*Container = BytesToHex(reinterpret_cast<const uint8*>(&ControllerContainer), sizeof(ControllerContainer));
	}
	for (int32 Depth = 0; Depth < 12; ++Depth)
	{
		FTransportNode Info;
		Info.Enumerator = ReadEnumerator(Node);
		Info.Bus = ReadGuid(Node, DEVPKEY_Device_BusTypeGuid);
		Info.SetupClass = ReadGuid(Node, DEVPKEY_Device_ClassGuid);
		if (Info.Bus == GUID_BUS_TYPE_USB)
		{
			Info.Container = ReadGuid(Node, DEVPKEY_Device_ContainerId);
			Info.bUsbInterface = HasUsbDeviceInterface(Node);
		}
		if (const auto Result = ClassifyNode(Info, ControllerContainer))
		{
			return Result.GetValue();
		}
		DEVINST Parent{};
		if (CM_Get_Parent(&Parent, Node, 0) != CR_SUCCESS)
		{
			break;
		}
		Node = Parent;
	}
	return ETransport::Unknown;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSonyTransportTest, "SonyGamepadFeatures.Windows.Transport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSonyTransportTest::RunTest(const FString&)
{
	const GUID Pad{1, 0, 0, {}};
	const GUID Adapter{2, 0, 0, {}};
	TestTrue(TEXT("Missing path"), IdentifyTransport({}) == ETransport::Unknown);
	TestFalse(TEXT("Unknown properties provide no evidence"), ClassifyNode({}, Pad).IsSet());
	TestFalse(TEXT("Walk past HID"), ClassifyNode({TEXT("HID"), GUID_BUS_TYPE_HID}, Pad).IsSet());
	TestFalse(TEXT("Match whole enumerator names"), ClassifyNode({TEXT("BTHOTHER")}, Pad).IsSet());
	for (const TCHAR* Name : {TEXT("BthEnum"), TEXT("BTHLEDEVICE"), TEXT("BTHLE"), TEXT("BTH"), TEXT("BTHLEENUM")})
	{
		TestTrue(TEXT("Bluetooth enumerator"), ClassifyNode({Name}, Pad) == ETransport::Bluetooth);
	}
	TestTrue(TEXT("Root enumerator"), ClassifyNode({TEXT("ROOT")}, Pad) == ETransport::Virtual);
	TestTrue(TEXT("Software enumerator"), ClassifyNode({TEXT("SWD")}, Pad) == ETransport::Virtual);
	TestTrue(TEXT("Software bus"), ClassifyNode({{}, GUID_BUS_TYPE_SW_DEVICE}, Pad) == ETransport::Virtual);

	FTransportNode Usb{TEXT("USB"), GUID_BUS_TYPE_USB, {}, Pad};
	TestFalse(TEXT("Composite function alone is insufficient"), ClassifyNode(Usb, Pad).IsSet());
	Usb.bUsbInterface = true;
	TestTrue(TEXT("Active USB interface on controller"), ClassifyNode(Usb, Pad) == ETransport::Usb);
	TestTrue(TEXT("Unrelated USB ancestor"), ClassifyNode(Usb, Adapter) == ETransport::Unknown);
	Usb.Container = {};
	TestTrue(TEXT("Missing containers never match"), ClassifyNode(Usb, {}) == ETransport::Unknown);
	Usb.Container = Adapter;
	Usb.SetupClass = GUID_DEVCLASS_BLUETOOTH;
	TestTrue(TEXT("USB Bluetooth radio"), ClassifyNode(Usb, Pad) == ETransport::Bluetooth);
	TestTrue(TEXT("Bluetooth overrides matching USB metadata"), ClassifyNode(Usb, Adapter) == ETransport::Bluetooth);
	return true;
}
#endif

namespace
{
[[nodiscard]] bool MatchesContainer(IMMDevice& Device, const FString& Container)
{
	TComPtr<IPropertyStore> Properties;
	PROPVARIANT Value{};
	if (Container.IsEmpty() || FAILED(Device.OpenPropertyStore(STGM_READ, &Properties)) ||
		FAILED(Properties->GetValue(PKEY_Device_ContainerId, &Value)))
	{
		return false;
	}
	const bool bMatches = Value.vt == VT_CLSID && Value.puuid &&
		BytesToHex(reinterpret_cast<const uint8*>(Value.puuid), sizeof(GUID)) == Container;
	PropVariantClear(&Value);
	return bMatches;
}

[[nodiscard]] bool FloatMix(const WAVEFORMATEX& Format)
{
	constexpr GUID FloatSubtype{WAVE_FORMAT_IEEE_FLOAT, 0, 0x10, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
	return Format.wBitsPerSample == 32 && Format.nBlockAlign == Format.nChannels * sizeof(float) &&
		(Format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
		(Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE && Format.cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX) &&
			reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(Format).SubFormat == FloatSubtype));
}

[[nodiscard]] bool SpeakerMix(const WAVEFORMATEX& Format, bool bDS4)
{
	if (!FloatMix(Format) || (Format.nChannels != 2 && (bDS4 || Format.nChannels != 4)) ||
		(Format.nSamplesPerSec != 48000 && Format.nSamplesPerSec != 44100 && Format.nSamplesPerSec != 32000))
	{
		return false;
	}
	// Only front left/right may carry audio. Reject nonstandard channel assignments.
	const DWORD Mask = Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE
		? reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(Format).dwChannelMask : 0;
	return !Mask || (Mask & 3) == 3;
}

[[nodiscard]] bool OpenClient(IMMDevice& Device, TComPtr<IAudioClient>& Client, WAVEFORMATEX*& Format)
{
	return SUCCEEDED(Device.Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, reinterpret_cast<void**>(&Client))) &&
		SUCCEEDED(Client->GetMixFormat(&Format)) && Format;
}

struct FChannelPair
{
	int32 Left;
	int32 Right;
	int32 InputStride;

	void Fill(float* Out, int32 Frames, int32 Channels, TConstArrayView<float> Samples, int32& Index,
		TConstArrayView<float> Mono = {}, bool bMuteGrips = false) const
	{
		FMemory::Memzero(Out, Frames * Channels * sizeof(float));
		for (int32 Frame = 0; Frame < Frames; ++Frame, Out += Channels)
		{
			// Only a looping client requests frames past the end of the source.
			if (Index == Samples.Num())
			{
				Index = 0;
			}
			if (!bMuteGrips)
			{
				Out[Left] = FMath::Clamp(Samples[Index], -1.f, 1.f);
				Out[Right] = FMath::Clamp(Samples[Index + InputStride - 1], -1.f, 1.f);
			}
			if (Mono.IsValidIndex(Index / 2))
			{
				Out[0] = Out[1] = FMath::Clamp(Mono[Index / 2], -1.f, 1.f);
			}
			Index += InputStride;
		}
	}
};
constexpr FChannelPair SpeakerChannels{0, 1, 1};

// Both sources advance by the same requested frame count. Remember each end in the WASAPI
// timeline so a short speaker cue can release its route while the grip layers keep looping.
struct FUsbMixBlock
{
	static constexpr int32 Capacity = 512;
	float Stereo[Capacity * 2];
	float Mono[Capacity];
	int64 Written = 0;
	int64 GripEnd = MAX_int64;
	int64 SpeakerEnd = MAX_int64;

	[[nodiscard]] int32 Pull(FGripMixer* Grips, FMixSpeaker* Voice, int32 Requested)
	{
		check(Requested <= Capacity);
		const int32 GripFrames = Grips ? Grips->Render({Stereo, 2 * Requested}) : 0;
		const int32 SpeakerFrames = Voice ? Voice->Render({Mono, Requested}) : 0;
		if (!Grips) { FMemory::Memzero(Stereo, Requested * 2 * sizeof(float)); }
		if (!Voice) { FMemory::Memzero(Mono, Requested * sizeof(float)); }
		if (GripFrames < Requested) { GripEnd = FMath::Min(GripEnd, Written + GripFrames); }
		if (SpeakerFrames < Requested) { SpeakerEnd = FMath::Min(SpeakerEnd, Written + SpeakerFrames); }
		const int32 Frames = FMath::Max(GripFrames, SpeakerFrames);
		Written += Frames;
		return Frames;
	}
};

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsbMixTest, "SonyGamepadFeatures.Windows.UsbGripMix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUsbMixTest::RunTest(const FString&)
{
	FGripMixer Mixer;
	FGripLayerParams Params;
	Params.bLoop = true;
	FSonyPadGripLayerHandle Loop, Hit;
	auto* Owner = GetTransientPackage();
	TestTrue(TEXT("Loop and one-shot"), Mixer.Add(Owner, {.1f, 0.f, .2f, 0.f}, Params, Loop) ==
		ESonyPadResult::Pending && Mixer.Add(Owner, {0.f, -.5f}, {}, Hit) == ESonyPadResult::Pending);
	float Stereo[6]{};
	float Usb[12]{};
	int32 Index = 0;
	TestEqual(TEXT("Read a partial loop"), Mixer.Render(Stereo), 3);
	FChannelPair{3, 2, 2}.Fill(Usb, 3, 4, Stereo, Index);
	TestTrue(TEXT("Only mapped grips contain mixed samples"), !Usb[0] && !Usb[1] && Usb[2] == -.5f && Usb[3] == .1f &&
		!Usb[4] && !Usb[5] && !Usb[6] && Usb[7] == .2f && !Usb[8] && !Usb[9] && !Usb[10] && Usb[11] == .1f);
	TestTrue(TEXT("Next pull continues and does not replay the hit"), Mixer.Render(Stereo) == 3 && Stereo[0] == .2f &&
		Stereo[1] == 0.f && Mixer.IsPlaying(Owner, Loop) && !Mixer.IsPlaying(Owner, Hit));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsbPairedMixTest, "SonyGamepadFeatures.Windows.UsbSynchronizedMix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUsbPairedMixTest::RunTest(const FString&)
{
	FGripMixer Grips;
	FGripLayerParams Params;
	Params.bLoop = true;
	FSonyPadGripLayerHandle Loop;
	const float Mono[]{0.f, .5f, -.25f};
	const auto Voice = FMixSpeaker::Create(Mono, .5f, false);
	FUsbMixBlock Block;
	if (!TestTrue(TEXT("Prepare a looping layer and one-shot speaker"), Voice &&
		Grips.Add(GetTransientPackage(), {0.f, 0.f, .75f, -.5f}, Params, Loop) == ESonyPadResult::Pending &&
		Block.Pull(&Grips, Voice.Get(), 2) == 2)) { return false; }
	const FChannelPair Pair{3, 2, 2};
	float Quad[8]{};
	int32 Index = 0;
	Pair.Fill(Quad, 2, 4, {Block.Stereo, 4}, Index, {Block.Mono, 2});
	TestTrue(TEXT("Shared first nonzero frame on front and mapped rear channels"),
		!Quad[0] && !Quad[1] && !Quad[2] && !Quad[3] &&
		Quad[4] == .25f && Quad[5] == .25f && Quad[6] == -.5f && Quad[7] == .75f);
	Index = 0;
	TestEqual(TEXT("The longer track sets the block size"), Block.Pull(&Grips, Voice.Get(), 2), 2);
	Pair.Fill(Quad, 2, 4, {Block.Stereo, 4}, Index, {Block.Mono, 2});
	TestTrue(TEXT("Speaker drains at its own frame and never repeats"), Block.SpeakerEnd == 3 && Block.Written == 4 &&
		Quad[0] == -.125f && Quad[1] == -.125f && !Quad[4] && !Quad[5] && Quad[6] == -.5f && Quad[7] == .75f);
	const auto Longer = FMixSpeaker::Create(Mono, 1.f, true);
	FUsbMixBlock Other;
	TestTrue(TEXT("Stopping grips leaves a looping cue on the front pair"), Longer &&
		Other.Pull(nullptr, Longer.Get(), 5) == 5 && Other.GripEnd == 0 && Other.Mono[4] == .5f &&
		!Other.Stereo[8] && !Other.Stereo[9]);
	FGripMixer Delayed;
	Params.Timing.StartDelaySeconds = 4.f / 48000.f;
	Params.Timing.DurationSeconds = 2.f / 48000.f;
	auto SpeakerTiming = Params.Timing;
	SpeakerTiming.StartDelaySeconds = 2.f / 48000.f;
	const float Cue[]{.75f};
	const auto Early = FMixSpeaker::Create(Cue, 1.f, true, 1.f, 0.f, SpeakerTiming);
	FUsbMixBlock Timed;
	TestTrue(TEXT("USB preserves an intentional two-frame speaker lead across pulls"), Early &&
		Delayed.Add(GetTransientPackage(), {.5f, 0.f}, Params, Loop) == ESonyPadResult::Pending &&
		Timed.Pull(&Delayed, Early.Get(), 3) == 3 && !Timed.Mono[1] && Timed.Mono[2] == .75f && !Timed.Stereo[4] &&
		Timed.Pull(&Delayed, Early.Get(), 4) == 4 && Timed.Mono[0] == .75f && !Timed.Mono[1] && Timed.SpeakerEnd == 4 &&
		!Timed.Stereo[0] && Timed.Stereo[2] == .5f && Timed.Stereo[4] == .5f && !Timed.Stereo[6]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUsbSpeakerTest, "SonyGamepadFeatures.Windows.UsbSpeaker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUsbSpeakerTest::RunTest(const FString&)
{
	WAVEFORMATEXTENSIBLE Mix{};
	auto& Format = Mix.Format;
	Format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
	Format.nChannels = 2;
	Format.nBlockAlign = 8;
	Format.wBitsPerSample = 32;
	for (const DWORD Rate : {32000u, 44100u, 48000u})
	{
		Format.nSamplesPerSec = Rate;
		TestTrue(TEXT("Supported shared stereo format"), SpeakerMix(Format, true) && SpeakerMix(Format, false));
	}
	Format.nChannels = 4;
	Format.nBlockAlign = 16;
	Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
	Format.cbSize = sizeof(Mix) - sizeof(Format);
	Mix.SubFormat = GUID{WAVE_FORMAT_IEEE_FLOAT, 0, 0x10, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
	Mix.dwChannelMask = 0x33;
	TestTrue(TEXT("Only DualSense accepts four channels"), SpeakerMix(Format, false) && !SpeakerMix(Format, true));
	Mix.dwChannelMask = 0x3c;
	TestFalse(TEXT("Reject layout without front outputs"), SpeakerMix(Format, false));
	Mix.dwChannelMask = 0x33;
	Format.nSamplesPerSec = 96000;
	TestFalse(TEXT("Reject unsupported rates"), SpeakerMix(Format, false));
	Format.nSamplesPerSec = 48000;
	Mix.SubFormat.Data1 = WAVE_FORMAT_PCM;
	TestFalse(TEXT("Reject integer paths"), SpeakerMix(Format, false));

	const float Mono[]{.25f, -2.f};
	float Quad[8]{1, 1, 1, 1, 1, 1, 1, 1};
	int32 Index = 0;
	SpeakerChannels.Fill(Quad, 1, 4, Mono, Index);
	SpeakerChannels.Fill(Quad + 4, 1, 4, Mono, Index);
	TestTrue(TEXT("Mono reaches both front channels across buffers"), Index == 2 &&
		Quad[0] == .25f && Quad[1] == .25f && Quad[4] == -1.f && Quad[5] == -1.f);
	TestTrue(TEXT("Speaker leaves both grips silent"), !Quad[2] && !Quad[3] && !Quad[6] && !Quad[7]);
	Index = 0;
	FChannelPair{2, 3, 2}.Fill(Quad, 2, 4, Mono, Index);
	TestTrue(TEXT("Looping grips leave the speaker silent"), !Quad[0] && !Quad[1] && !Quad[4] && !Quad[5] &&
		Quad[2] == .25f && Quad[3] == -1.f && Quad[6] == .25f && Quad[7] == -1.f);
	const float Stereo[]{.3f, -.3f, .1f, .5f};
	const float Front[]{.4f};
	Index = 0;
	FChannelPair{3, 2, 2}.Fill(Quad, 1, 4, Stereo, Index, Front);
	FChannelPair{3, 2, 2}.Fill(Quad + 4, 1, 4, Stereo, Index, Front);
	TestTrue(TEXT("Shared start respects grip indices and pads a shorter speaker with silence"),
		Quad[0] == .4f && Quad[1] == .4f && Quad[2] == -.3f && Quad[3] == .3f &&
		!Quad[4] && !Quad[5] && Quad[6] == .5f && Quad[7] == .1f && Index == 4);
	Index = 0;
	FChannelPair{2, 3, 2}.Fill(Quad, 1, 4, Stereo, Index, Front, true);
	TestTrue(TEXT("Stopping grips preserves front channels"), Quad[0] == .4f && Quad[1] == .4f && !Quad[2] && !Quad[3]);
	const Speaker::FUsbEndpoint Endpoint{TEXT("Controller"), true};
	TestTrue(TEXT("Shared clock requires 48 kHz quad with matching endpoint and distinct rear channels"),
		Endpoint.CanShare({TEXT("Controller"), 4, 2, 3}) && !Endpoint.CanShare({TEXT("Other"), 4, 2, 3}) &&
		!Endpoint.CanShare({TEXT("Controller"), 4, 0, 3}) && !Endpoint.CanShare({TEXT("Controller"), 4, 2, 2}) &&
		!Speaker::FUsbEndpoint{TEXT("Controller"), false}.CanShare({TEXT("Controller"), 4, 2, 3}));
	return true;
}
#endif

struct FPairedTrack
{
	FHidPad& Pad;
	TConstArrayView<float> Mono;
	std::atomic<bool>& StopSpeaker;
	std::atomic<bool>& StopGrips;
	FEventRef& Released;
	FMixSpeaker* Voice;
};

[[nodiscard]] bool Render(IAudioClient& Client, WAVEFORMATEX& Format, TConstArrayView<float> Samples,
	FChannelPair Pair, const std::atomic<bool>& Stop, bool bLoop, FHidPad* SpeakerPad, FPairedTrack* Track = nullptr,
	FGripMixer* Mix = nullptr)
{
	if (Track && Track->StopSpeaker.load())
	{
		SpeakerPad = nullptr;
		Track->Released->Trigger();
	}
	TComPtr<IAudioRenderClient> Stream;
	UINT32 Capacity = 0;
	if (FAILED(Client.Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 400000, 0, &Format, nullptr)) ||
		FAILED(Client.GetBufferSize(&Capacity)) || !Capacity || FAILED(Client.GetService(IID_PPV_ARGS(&Stream))) ||
		(Stop.load() && !(Track && SpeakerPad)) || (SpeakerPad && !SpeakerPad->RouteSpeaker(true)))
	{
		return false;
	}
	int32 Index = 0;
	FUsbMixBlock Mixed;
	bool bDraining = false;
	bool bStarted = false;
	bool bOk = true;
	while (!Stop.load() || (Track && SpeakerPad))
	{
		if (Track && SpeakerPad && (Track->StopSpeaker.load() || !SpeakerPad->CanSpeak()))
		{
			// Release routing before a standalone speaker request can take over.
			Track->StopSpeaker.store(true);
			bOk &= SpeakerPad->RouteSpeaker(false);
			SpeakerPad = nullptr;
			Track->Released->Trigger();
			if (Stop.load()) { break; }
		}
		UINT32 Padding = 0;
		if (FAILED(Client.GetCurrentPadding(&Padding)) || Padding > Capacity || (!Track && SpeakerPad && !SpeakerPad->CanSpeak()))
		{
			bOk = false;
			break;
		}
		const int32 Available = static_cast<int32>(Capacity - Padding);
		if (Mix && Track)
		{
			const int64 Played = Mixed.Written - Padding;
			if (Played >= Mixed.GripEnd) { Track->StopGrips.store(true); }
			if (Played >= Mixed.SpeakerEnd && SpeakerPad)
			{
				Track->StopSpeaker.store(true);
				continue;
			}
		}
		int32 Frames = Mix ? 0 : bLoop ? Available : FMath::Min(Available, (Samples.Num() - Index) / Pair.InputStride);
		if (Mix && Available && !bDraining)
		{
			const int32 Requested = FMath::Min(Available, FUsbMixBlock::Capacity);
			Frames = Mixed.Pull(Stop.load() ? nullptr : Mix, Track && SpeakerPad ? Track->Voice : nullptr, Requested);
			bDraining = Frames < Requested;
			Index = 0;
		}
		if (Frames > 0)
		{
			BYTE* Buffer = nullptr;
			if (FAILED(Stream->GetBuffer(Frames, &Buffer)))
			{
				bOk = false;
				break;
			}
			const auto Audio = Track && SpeakerPad ?
				(Mix ? TConstArrayView<float>{Mixed.Mono, Frames} : Track->Mono) : TConstArrayView<float>{};
			Pair.Fill(reinterpret_cast<float*>(Buffer), Frames, Format.nChannels,
				Mix ? TConstArrayView<float>{Mixed.Stereo, 2 * Frames} : Samples, Index, Audio, Track && Stop.load());
			if (FAILED(Stream->ReleaseBuffer(Frames, 0)) || (!bStarted && FAILED(Client.Start())))
			{
				bOk = false;
				break;
			}
			bStarted = true;
		}
		else if (!Padding)
		{
			break;
		}
		FPlatformProcess::SleepNoStats(.002f);
	}
	// Stop the client before switching the controller back to its headset path, even on failure.
	const bool bStopped = !bStarted || SUCCEEDED(Client.Stop());
	const bool bReleased = !SpeakerPad || SpeakerPad->RouteSpeaker(false);
	return bOk && bStopped && bReleased;
}

[[nodiscard]] bool RenderGrips(const FHapticRoute& Route, const FString& Container, TConstArrayView<float> Samples,
	const std::atomic<bool>& Stop, bool bLoop, FPairedTrack* Track = nullptr, FGripMixer* Mix = nullptr)
{
	TComPtr<IMMDeviceEnumerator> Enumerator;
	TComPtr<IMMDevice> Device;
	TComPtr<IAudioClient> Client;
	WAVEFORMATEX* Format = nullptr;
	ON_SCOPE_EXIT { CoTaskMemFree(Format); };
	return Route.Valid() && (Mix || (Samples.Num() >= 2 && Samples.Num() % 2 == 0)) &&
		SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&Enumerator))) && SUCCEEDED(Enumerator->GetDevice(*Route.Endpoint, &Device)) &&
		MatchesContainer(*Device.Get(), Container) && OpenClient(*Device.Get(), Client, Format) &&
		FloatMix(*Format) && Format->nSamplesPerSec == 48000 && Format->nChannels == Route.Channels &&
		(!Track || (Route.Channels == 4 && Route.Left >= 2 && Route.Right >= 2 && SpeakerMix(*Format, false))) &&
		Render(*Client.Get(), *Format, Samples, {Route.Left, Route.Right, 2}, Stop, bLoop, Track ? &Track->Pad : nullptr, Track, Mix);
}
}

Speaker::FUsbEndpoint Speaker::FindUsbEndpoint(const FString& Container, bool bDS4)
{
	if (Container.IsEmpty() || FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
	{
		return {};
	}
	ON_SCOPE_EXIT { CoUninitialize(); };
	TComPtr<IMMDeviceEnumerator> Enumerator;
	TComPtr<IMMDeviceCollection> Devices;
	UINT Count = 0;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Enumerator))) ||
		FAILED(Enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &Devices)) || FAILED(Devices->GetCount(&Count)))
	{
		return {};
	}
	FUsbEndpoint Match;
	for (UINT Index = 0; Index < Count; ++Index)
	{
		TComPtr<IMMDevice> Device;
		if (FAILED(Devices->Item(Index, &Device)) || !MatchesContainer(*Device.Get(), Container))
		{
			continue;
		}
		TComPtr<IAudioClient> Client;
		WAVEFORMATEX* Format = nullptr;
		LPWSTR Id = nullptr;
		ON_SCOPE_EXIT { CoTaskMemFree(Format); CoTaskMemFree(Id); };
		if (!Match.Id.IsEmpty() || !OpenClient(*Device.Get(), Client, Format) || !SpeakerMix(*Format, bDS4) ||
			FAILED(Device->GetId(&Id)) || !Id || !*Id)
		{
			return {}; // Ambiguous or incompatible. Never fall back to the system default.
		}
		Match.Id = Id;
		Match.bQuad48 = Format->nChannels == 4 && Format->nSamplesPerSec == 48000;
	}
	return Match;
}

bool Speaker::RenderUsb(FHidPad& Pad, const FString& Endpoint, const FString& Container, bool bDS4,
	TArray<float>& Mono, const std::atomic<bool>& Stop)
{
	if (Endpoint.IsEmpty() || FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
	{
		return false;
	}
	ON_SCOPE_EXIT { CoUninitialize(); };
	TComPtr<IMMDeviceEnumerator> Enumerator;
	TComPtr<IMMDevice> Device;
	TComPtr<IAudioClient> Client;
	WAVEFORMATEX* Format = nullptr;
	ON_SCOPE_EXIT { CoTaskMemFree(Format); };
	return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&Enumerator))) && SUCCEEDED(Enumerator->GetDevice(*Endpoint, &Device)) &&
		MatchesContainer(*Device.Get(), Container) && OpenClient(*Device.Get(), Client, Format) &&
		SpeakerMix(*Format, bDS4) && Resample(Mono, Format->nSamplesPerSec) &&
		Render(*Client.Get(), *Format, Mono, SpeakerChannels, Stop, false, &Pad);
}

void FUsbPairPlayer::Play(FHidPad& Pad, const FHapticRoute& Route, const FString& Container,
	TConstArrayView<float> Mono, TConstArrayView<float> Stereo, TSharedPtr<FGripMixer> Mix, TSharedPtr<FMixSpeaker> Voice)
{
	Stop();
	bStopGrips.store(false);
	bStopSpeaker.store(false);
	bFailed.store(false);
	Released->Reset();
	Task = Async(EAsyncExecution::Thread, [this, &Pad, Route, Container,
		Audio = TArray<float>{Mono}, Grips = TArray<float>{Stereo}, Mix = MoveTemp(Mix), Voice = MoveTemp(Voice)]() mutable
	{
		ON_SCOPE_EXIT { Released->Trigger(); };
		if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
		{
			ON_SCOPE_EXIT { CoUninitialize(); };
			// Drive both lanes with one frame index and zero-fill whichever finishes first.
			Grips.AddZeroed(FMath::Max(0, 2 * Audio.Num() - Grips.Num()));
			FPairedTrack Track{Pad, Audio, bStopSpeaker, bStopGrips, Released, Voice.Get()};
			if (RenderGrips(Route, Container, Grips, bStopGrips, false, &Track, Mix.Get()))
			{
				return;
			}
		}
		if (!bStopGrips.load() || !bStopSpeaker.load())
		{
			bFailed.store(true);
			UE_LOGFMT(LogSonyPadAudio, Warning, "Synchronized playback requires a matching 48 kHz quad USB endpoint.");
		}
	});
}

void FUsbPairPlayer::StopSpeaker()
{
	bStopSpeaker.store(true);
	if (Task.IsValid())
	{
		Released->Wait();
	}
}

void FUsbPairPlayer::StopGrips()
{
	bStopGrips.store(true);
	if (bStopSpeaker.load()) { Stop(); }
}

void FUsbPairPlayer::Stop()
{
	bStopGrips.store(true);
	bStopSpeaker.store(true);
	if (Task.IsValid())
	{
		Task.Wait();
		Task = {};
	}
}

void FHapticPlayer::Play(const FHapticRoute& Route, const FString& Container, TConstArrayView<float> Samples,
	bool bLoop, TSharedPtr<FGripMixer> Mix)
{
	Stop();
	bMixing = Mix.IsValid();
	bStop.store(false);
#if WITH_EDITOR
	bFailed.store(false);
#endif
	Task = Async(EAsyncExecution::Thread, [this, Route, Container, Audio = TArray<float>{Samples}, bLoop, Mix = MoveTemp(Mix)]()
	{
		if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
		{
			const bool bSuccess = RenderGrips(Route, Container, Audio, bStop, bLoop, nullptr, Mix.Get());
			CoUninitialize();
			if (bSuccess)
			{
				return;
			}
		}
#if WITH_EDITOR
		bFailed.store(true);
#endif
		UE_LOGFMT(LogSonyPadAudio, Warning, "The matched controller haptic stream is unavailable or has an incompatible format.");
	});
}

void FHapticPlayer::Stop()
{
	bStop.store(true);
	if (Task.IsValid())
	{
		Task.Wait();
		Task = {};
	}
}
}
