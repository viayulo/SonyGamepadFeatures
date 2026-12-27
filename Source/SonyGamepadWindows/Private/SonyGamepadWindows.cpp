#include "SonyPadWindowsIO.h"
#include "SonyPadBluetoothAudio.h"
#include "SonyPadHid.h"
#include "SonyPadMixSpeaker.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadSpeaker.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "GameInputBaseModule.h"
#include "GameInputDeveloperSettings.h"
#include "GameInputUtils.h"
#include "HAL/PlatformTime.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Tests/SonyPadAudioSink.h"
#endif
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

#if GAME_INPUT_SUPPORT
static_assert(GAMEINPUT_API_VERSION == 3, "Recheck the UE GameInput interface before retiring the v4 bridge.");
#include "SonyNativeInput.inl"

DEFINE_LOG_CATEGORY_STATIC(LogSonyGamepadFeatures, Log, All);

namespace SonyPad
{
namespace
{
[[nodiscard]] bool SameHardware(const IEndpoint& A, const IEndpoint& B)
{
	if (A.Product != B.Product || (!A.Container.IsEmpty() && !B.Container.IsEmpty() && A.Container != B.Container))
	{
		return false;
	}
	return (!A.Root.IsEmpty() && A.Root == B.Root) || (!A.Container.IsEmpty() && A.Container == B.Container);
}

using FEndpointPtr = TSharedPtr<IEndpoint>;

[[nodiscard]] bool ClaimsControls(const IEndpoint& Endpoint)
{
	if (Endpoint.bGamepad)
	{
		return true;
	}
	const auto* Platform = UGameInputPlatformSettings::Get();
	const auto* Config = GetDefault<UGameInputDeveloperSettings>()->FindDeviceConfiguration(
		FGameInputDeviceIdentifier{0x054c, Endpoint.Product});
	const bool bGeneric = Platform->bProcessController && (Endpoint.Kinds & GameInputKindController) &&
		(Config ? Config->bProcessControllerAxis || Config->bProcessControllerButtons || Config->bProcessControllerSwitchState
			: !Platform->bSpecialDevicesRequireExplicitDeviceConfiguration);
	return bGeneric || (Platform->bProcessRawInput && (Endpoint.Kinds & GameInputKindRawDeviceReport) &&
		Config && Config->bProcessRawReportData);
}

[[nodiscard]] bool NativeOwns(TConstArrayView<FHidDevice> Routes, const FHidDevice& Device)
{
	return Routes.ContainsByPredicate([&](const FHidDevice& Route)
	{
		return Route.Product == Device.Product && (Route.Path == Device.Path ||
			(!Route.Container.IsEmpty() && Route.Container == Device.Container) ||
			(Route.Path.IsEmpty() && Route.Container.IsEmpty()));
	});
}

class FWindowsPad final : public IController
{
public:
	FWindowsPad(uint16 InProduct, ETransport InTransport, const FString& InContainer)
		: Product{InProduct}, Container{InContainer}, Transport{InTransport}
	{
		Caps.Model = Product == 0x0df2 ? ESonyPadModel::DualSenseEdge :
			(Product == 0x0ce6 ? ESonyPadModel::DualSense : ESonyPadModel::DualShock4);
#if WITH_EDITOR
		TransportName = BusName();
#endif
	}

	FWindowsPad(const FEndpointPtr& InAnchor, int32 Version, ETransport InTransport)
		: FWindowsPad{InAnchor->Product, InTransport, InAnchor->Container}
	{
		Anchor = InAnchor;
		Caps.GameInputVersion = Version;
		bNativeTriggers = Anchor->bTriggerReport && Transport == ETransport::Usb;
#if WITH_EDITOR
		bTestRumble = Anchor->bRumble;
		bPhysicalClick = Anchor->ClickIndex >= 0;
#endif
	}

	virtual ~FWindowsPad() override
	{
		if (LastLow || LastHigh)
		{
			(void)SetHidRumble(0.f, 0.f);
		}
	}

	[[nodiscard]] bool OpenGamepad(const FString& Path)
	{
		bHidGamepad = true;
		bAllowClick = true;
		HidPath = Path;
		const auto* Config = GetDefault<UGameInputDeveloperSettings>()->FindDeviceConfiguration(
			FGameInputDeviceIdentifier{0x054c, Product});
		HardwareLabel = Config && Config->bOverrideHardwareDeviceIdString ?
			FName{Config->OverriddenHardwareDeviceId} : FName{TEXT("SonyGamepadHID")};
		Fallback = FHidPad::Open(Path, Product, Transport);
		return Fallback.IsValid();
	}
	[[nodiscard]] bool ReaderExited() const { return !Fallback || Fallback->ReaderExited(); }
	[[nodiscard]] bool MatchesHid(const FHidDevice& Device) const
	{
		return Product == Device.Product && (Device.Path == (Anchor ? Anchor->Path : HidPath) ||
			(!Device.Container.IsEmpty() && Device.Container == Container));
	}
	FString HidPath;

	[[nodiscard]] bool Initialize()
	{
		TComPtr<IGameInputDevice> Device;
		if (FAILED(Device.FromQueryInterface(__uuidof(IGameInputDevice), Anchor->Identity())))
		{
			return false;
		}
		const GameInputDeviceInfo* Info = nullptr;
		if (FAILED(Device->GetDeviceInfo(&Info)) || !Info)
		{
			return false;
		}
		HardwareLabel = FName{UE::GameInput::GetHardwareDeviceIdentifierName(Device)};
		const auto* Config = GetDefault<UGameInputDeveloperSettings>()->FindDeviceConfiguration(Info);
		bSpecificLabel = Config && Config->bOverrideHardwareDeviceIdString && !HardwareLabel.IsNone() && HardwareLabel != TEXT("Hid");
		const auto* Settings = UGameInputPlatformSettings::Get();
		const bool bMapped = Config && Settings->bProcessController && Config->bProcessControllerButtons &&
			Anchor->ClickIndex >= 0 && Anchor->ClickIndex < 32 && Config->ControllerButtonMappingData.Contains(1u << Anchor->ClickIndex);
		// Without a labeled button, a custom controller map might already own the physical click.
		const bool bAmbiguous = Anchor->ClickIndex < 0 && Config && Settings->bProcessController &&
			Config->bProcessControllerButtons && !Config->ControllerButtonMappingData.IsEmpty();
		bAllowClick = !bMapped && !bAmbiguous && !Settings->bProcessRawInput;
		return !HardwareLabel.IsNone();
	}

	void Configure(const TArray<FEndpointPtr>& Collections)
	{
		const auto Pick = [&](auto Supports) -> FEndpointPtr
		{
			if (Supports(*Anchor))
			{
				return Anchor;
			}
			FEndpointPtr Match;
			for (const auto& Collection : Collections)
			{
				if (Supports(*Collection))
				{
					if (Match)
					{
						return nullptr;
					}
					Match = Collection;
				}
			}
			return Match;
		};
		const auto NewMotion = Pick([](const IEndpoint& E) { return E.bGyro || E.bAccel; });
		const auto NewTouch = Pick([](const IEndpoint& E) { return E.Contacts > 0; });
		const auto NewLight = Pick([](const IEndpoint& E) { return E.bLight; });
		if (Motion != NewMotion || Touch != NewTouch)
		{
			bReset = true;
		}
		if (Light != NewLight && bOwnLight)
		{
			Stop(ESlot::Light);
		}
		Motion = NewMotion;
		Touch = NewTouch;
		Light = NewLight;
		// Open shared HID when available for missing capabilities and live hardware telemetry
		// (trigger firmware states, 3.5mm jack plug status, battery level).
		if (!Fallback && (Transport == ETransport::Usb || Transport == ETransport::Bluetooth))
		{
			Fallback = FHidPad::Open(Anchor->Path, Product, Transport);
		}
		UpdateCapabilities();
		if (Transport != ETransport::Usb)
		{
			return;
		}
		Caps.bWaveformHaptics = bEnableHaptics && Caps.Model != ESonyPadModel::DualShock4 &&
			!Anchor->Container.IsEmpty() && Anchor->Haptic.Valid();
#if UE_GAME_INPUT_SUPPORTS_HAPTICS
		Caps.bWaveformHaptics &= UE::GameInput::GetHapticEndpointFactory() == nullptr;
#endif
		if (!Caps.bWaveformHaptics || AudioEndpoint != Anchor->Haptic.Endpoint)
		{
			Haptics.Stop();
			UsbPair.Stop();
		}
		AudioEndpoint = Anchor->Haptic.Endpoint;
		Caps.bSynchronizedAudio = Caps.bSpeaker && Caps.bWaveformHaptics && UsbSpeaker.CanShare(Anchor->Haptic);
	}

	virtual void UpdateCapabilities() override
	{
		const FHidSnapshot Snapshot = Fallback ? Fallback->Snapshot() : FHidSnapshot{};
		const bool bInput = Snapshot.bLive && Snapshot.Status.bValid;
		const bool bOutput = Snapshot.bWritable;
		bHidReady = bHidGamepad && Snapshot.Controls.bReady;
		bHidRumble = bHidGamepad && bOutput;
		if (!bOutput && (LastLow || LastHigh))
		{
			(void)SetHidRumble(0.f, 0.f);
		}
		Caps.bGyroscope = (Motion && Motion->bGyro) || bInput;
		Caps.bAccelerometer = (Motion && Motion->bAccel) || bInput;
		Caps.TouchContacts = Touch ? Touch->Contacts : (bInput ? 2 : 0);
		Caps.TouchPadResolution = Touch
			? FIntPoint{Touch->SurfaceWidth, Touch->SurfaceHeight}
			: (bInput ? FIntPoint{1920, Caps.Model == ESonyPadModel::DualShock4 ? 942 : 1080} : FIntPoint::ZeroValue);
		Caps.bLightBar = Light || bOutput;
		Caps.bAdaptiveTriggers = bNativeTriggers || (bOutput && Caps.Model != ESonyPadModel::DualShock4);
		Caps.bTriggerState = Snapshot.Status.bValid && Caps.Model != ESonyPadModel::DualShock4;
		Caps.bDeviceStatus = Snapshot.Status.bValid;
		Caps.bTouchClick = bAllowClick && ((Anchor && Anchor->ClickIndex >= 0) || bInput);
		if (Transport == ETransport::Bluetooth)
		{
			// Both native and direct HID pads use the radio. Neither needs a Windows audio endpoint.
			Caps.bWaveformHaptics = bEnableHaptics && Caps.Model != ESonyPadModel::DualShock4 &&
				Fallback && Fallback->CanPlayGrips();
			Caps.bSpeaker = Fallback && Fallback->CanSpeak();
			Caps.bSynchronizedAudio = Caps.bSpeaker && Caps.bWaveformHaptics;
		}
		else
		{
			Caps.bSpeaker = Transport == ETransport::Usb && Fallback &&
				UsbSpeaker.UpdateRoute(*Fallback, Container, Caps.Model == ESonyPadModel::DualShock4);
			Caps.bSynchronizedAudio = Caps.bSpeaker && Caps.bWaveformHaptics && Anchor && UsbSpeaker.CanShare(Anchor->Haptic);
		}
#if WITH_EDITOR
		bPhysicalClick = (Anchor && Anchor->ClickIndex >= 0) || bInput;
		bTestRumble = (Anchor && Anchor->bRumble) || bOutput;
#endif
	}

	virtual void Read(TArray<FSample>& Samples, bool bPairing, TArray<FStandardControls>* Controls) override
	{
		if (bReset)
		{
			Flush();
			Samples.AddDefaulted_GetRef().Type = ESample::Discontinuity;
			bReset = false;
		}
		bool bReadClick = bAllowClick;
#if WITH_EDITOR
		bReadClick |= bInspecting;
#endif
		if (Anchor)
		{
			Anchor->Read(Samples, bPairing, Motion == Anchor, Touch == Anchor, bReadClick && Anchor->ClickIndex >= 0);
		}
		if (Motion && Motion != Anchor)
		{
			Motion->Read(Samples, false, true, Touch == Motion, false);
		}
		if (Touch && Touch != Anchor && Touch != Motion)
		{
			Touch->Read(Samples, false, false, true, false);
		}
		if (Fallback)
		{
			Fallback->Read(Samples, {!Motion || !Motion->bGyro, !Motion || !Motion->bAccel,
				!Touch, bReadClick && (!Anchor || Anchor->ClickIndex < 0), bHidGamepad ? Controls : nullptr});
			UpdateCapabilities();
		}
	}

	virtual void Flush() override
	{
		if (Anchor)
		{
			Anchor->Flush();
		}
		if (Fallback)
		{
			Fallback->Flush();
		}
		if (Motion)
		{
			Motion->Flush();
		}
		if (Touch)
		{
			Touch->Flush();
		}
	}

	[[nodiscard]] virtual bool SetHidRumble(float Low, float High) override
	{
		// Even a zero-motor report selects compatible vibration. Resume on fresh input only.
		if (!Bluetooth.GripsFinished() || Haptics.Mixing() || (bPairGrips && !UsbPair.GripsFinished()))
		{
			return true;
		}
		const auto Scale = [](float Value) -> uint8
		{
			return FMath::IsFinite(Value) ? static_cast<uint8>(FMath::RoundToInt(FMath::Clamp(Value, 0.f, 1.f) * 255.f)) : 0;
		};
		const uint8 L = Scale(Low);
		const uint8 H = Scale(High);
		if (L == LastLow && H == LastHigh)
		{
			return true;
		}
		if (!Fallback || !Fallback->SendRumble(L, H))
		{
			return false;
		}
		LastLow = L;
		LastHigh = H;
		return true;
	}

	[[nodiscard]] virtual bool Set(const FOutput& Output) override
	{
		switch (Output.Slot)
		{
#if WITH_EDITOR
		case ESlot::TestRumble:
			if (bInspecting && bTestRumble)
			{
				if (!Anchor || !Anchor->bRumble)
				{
					return SetHidRumble(Output.RumbleLow, Output.RumbleHigh);
				}
				Anchor->PreviewRumble(Output.RumbleLow, Output.RumbleHigh);
				return true;
			}
			return false;
#endif
		case ESlot::Light:
			if (Light ? Light->Light(&Output.Color) : Fallback && Fallback->Send(Output))
			{
				bOwnLight = true;
				return true;
			}
			return false;
		case ESlot::Left:
		case ESlot::Right:
			return Caps.bAdaptiveTriggers && (bNativeTriggers ?
				Anchor->Trigger(Output.Slot == ESlot::Left, Output.Trigger) : Fallback && Fallback->Send(Output));
		case ESlot::Speaker:
			if (bPairSpeaker && Caps.bSpeaker)
			{
				UsbPair.StopSpeaker();
				bPairSpeaker = false;
			}
			return Caps.bSpeaker && Fallback && (Transport == ETransport::Bluetooth
				? Bluetooth.PlaySpeaker(*Fallback, Caps.Model == ESonyPadModel::DualShock4, Output.Samples)
				: UsbSpeaker.Play(*Fallback, Container, Caps.Model == ESonyPadModel::DualShock4, Output.Samples));
		case ESlot::Haptics:
		{
			if (!Caps.bWaveformHaptics)
			{
				return false;
			}
#if WITH_EDITOR
			const bool bLoop = Output.bLoopHaptics;
#else
			constexpr bool bLoop = false;
#endif
			if (Transport == ETransport::Bluetooth)
			{
				return Fallback && SetHidRumble(0.f, 0.f) && (Output.GripMix
					? Bluetooth.PlayMix(*Fallback, Output.GripMix)
					: Bluetooth.PlayGrips(*Fallback, Output.Samples, bLoop));
			}
			if (Transport == ETransport::Usb && Anchor && Anchor->Haptic.Valid())
			{
				if (bPairGrips)
				{
					UsbPair.StopGrips();
					bPairGrips = false;
				}
				Haptics.Play(Anchor->Haptic, Anchor->Container, Output.Samples, bLoop, Output.GripMix);
				return true;
			}
			return false;
		}
		default: return false;
		}
	}

	[[nodiscard]] virtual bool SetSynchronized(TConstArrayView<float> Mono, TConstArrayView<float> Stereo) override
	{
		if (Mono.IsEmpty() || Mono.Num() > Grips::MaxClipFrames || Stereo.IsEmpty() || Stereo.Num() % 2 ||
			Stereo.Num() > Grips::MaxClipFrames * 2)
		{
			return false;
		}
		return StartSynchronized(Mono, Stereo, {}, {});
	}

	[[nodiscard]] virtual bool SetSynchronizedMix(const TSharedRef<FMixSpeaker>& Speaker,
		const TSharedRef<FGripMixer>& Grips) override
	{
		return Speaker->Playing() && StartSynchronized({}, {}, Grips, Speaker);
	}

	[[nodiscard]] bool StartSynchronized(TConstArrayView<float> Mono, TConstArrayView<float> Stereo,
		TSharedPtr<FGripMixer> Grips, TSharedPtr<FMixSpeaker> Speaker)
	{
		if (!Caps.bSynchronizedAudio || !Fallback || !Fallback->CanSpeak()) { return false; }
		if (Transport == ETransport::Bluetooth)
		{
			return SetHidRumble(0.f, 0.f) && (Grips
				? Bluetooth.PlayMix(*Fallback, MoveTemp(Grips), MoveTemp(Speaker))
				: Bluetooth.PlaySynchronized(*Fallback, Mono, Stereo));
		}
		if (Transport != ETransport::Usb || !Anchor || !UsbSpeaker.CanShare(Anchor->Haptic) || Anchor->Container != Container)
		{
			return false;
		}
		UsbSpeaker.Stop();
		Haptics.Stop();
		UsbPair.Play(*Fallback, Anchor->Haptic, Container, Mono, Stereo, MoveTemp(Grips), MoveTemp(Speaker));
		bPairSpeaker = bPairGrips = true;
		return true;
	}

	[[nodiscard]] virtual bool SetTriggers(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) override
	{
		return Caps.bAdaptiveTriggers && (bNativeTriggers
			? Anchor->TriggerPair(Left, Right)
			: Fallback && Fallback->SendTriggers(Left, Right));
	}

	[[nodiscard]] virtual FSonyPadDeviceStatus DeviceStatus() const override
	{
		return Fallback ? Fallback->Snapshot().Status : FSonyPadDeviceStatus{};
	}

	virtual void Stop(ESlot Slot) override
	{
#if WITH_EDITOR
		if (Slot == ESlot::TestRumble)
		{
			if (Anchor && Anchor->bRumble)
			{
				Anchor->PreviewRumble(0.f, 0.f);
			}
			else
			{
				(void)SetHidRumble(0.f, 0.f);
			}
			return;
		}
#endif
		FOutput Reset;
		Reset.Slot = Slot;
		if (Slot == ESlot::Light && bOwnLight)
		{
			if (Light)
			{
				(void)Light->Light(nullptr);
			}
			else if (Fallback)
			{
				(void)Fallback->Send(Reset);
			}
			bOwnLight = false;
		}
		else if (Slot == ESlot::Speaker)
		{
			if (bPairSpeaker) { UsbPair.StopSpeaker(); }
			Bluetooth.StopSpeaker();
			UsbSpeaker.Stop();
		}
		else if (Slot == ESlot::Haptics)
		{
			if (bPairGrips) { UsbPair.StopGrips(); }
			Bluetooth.StopGrips();
			Haptics.Stop();
		}
		else if (Slot == ESlot::Left || Slot == ESlot::Right)
		{
			if (!(bNativeTriggers ? Anchor->Trigger(Slot == ESlot::Left, {}) : Fallback && Fallback->Send(Reset)))
			{
				UE_LOGFMT(LogSonyGamepadFeatures, Display, "The controller did not accept a trigger reset.");
			}
		}
	}

	[[nodiscard]] virtual bool SpeakerFinished() const override
	{
		return bPairSpeaker ? UsbPair.SpeakerFinished() : Bluetooth.SpeakerFinished() && UsbSpeaker.Finished();
	}
	[[nodiscard]] virtual bool HapticsFinished() const override
	{
		return bPairGrips ? UsbPair.GripsFinished() : Transport == ETransport::Bluetooth
			? Bluetooth.GripsFinished() : Haptics.MixFinished();
	}
	[[nodiscard]] bool SpeakerFailed() const { return bPairSpeaker ? UsbPair.Failed() : Bluetooth.SpeakerFailed() || UsbSpeaker.Failed(); }
#if WITH_EDITOR
	[[nodiscard]] virtual FStandardControls PreviewControls() const override
	{
		const auto Native = Anchor ? Anchor->PreviewControls() : FStandardControls{};
		return !Native.bReady && Fallback ? Fallback->Snapshot().Controls : Native;
	}
	[[nodiscard]] virtual bool SpeakerTestFailed() const override { return SpeakerFailed(); }
	[[nodiscard]] virtual bool HapticTestFailed() const override
	{
		return bPairGrips ? UsbPair.Failed() : Bluetooth.GripsFailed() || Haptics.Failed();
	}
#endif

	[[nodiscard]] const TCHAR* BusName() const
	{
		return Transport == ETransport::Usb ? TEXT("USB") :
			Transport == ETransport::Bluetooth ? TEXT("Bluetooth") : TEXT("Unknown");
	}

	[[nodiscard]] virtual FString Describe() const override
	{
		const TCHAR* Bus = BusName();
		const FSonyPadDeviceStatus Status = DeviceStatus();
		const FString Telemetry = Status.bValid
			? FString::Printf(TEXT(" batt=%d%%(%d) jack=%d micMute=%d trigState=%d/%d"),
				Status.BatteryPercent, static_cast<int32>(Status.BatteryState),
				static_cast<int32>(Status.HeadsetState), Status.bMicMuted,
				static_cast<int32>(Status.LeftTriggerState), static_cast<int32>(Status.RightTriggerState))
			: FString{};
		const TCHAR* SpeakerRoute = !Caps.bSpeaker ? TEXT("unavailable") : Transport == ETransport::Usb ? TEXT("USB-WASAPI") :
			Caps.Model == ESonyPadModel::DualShock4 ? TEXT("Bluetooth-SBC") : TEXT("Bluetooth-Opus");
		const bool bBluetoothGrips = Transport == ETransport::Bluetooth && Fallback && Fallback->HasHapticReports();
		return FString::Printf(TEXT("054C:%04X %s kinds=0x%X gyro=%d accel=%d contacts=%d (%dx%d) click=%d light=%d groups=0x%X triggers=%d hapticRoute=%d hapticsEnabled=%d btGripError=%d speaker=%s speakerError=%d gaps=%u reports=[%s]"),
			Product, Bus, Anchor ? Anchor->Kinds : 0, Caps.bGyroscope, Caps.bAccelerometer, Caps.TouchContacts,
			Caps.TouchPadResolution.X, Caps.TouchPadResolution.Y,
			Caps.bTouchClick, Caps.bLightBar,
			Light ? Light->LightingGroups : 0, Caps.bAdaptiveTriggers,
			bBluetoothGrips || (Transport == ETransport::Usb && Anchor && Anchor->Haptic.Valid()),
			Caps.bWaveformHaptics, Bluetooth.GripsFailed(), SpeakerRoute, SpeakerFailed(), Anchor ? Anchor->Discontinuities : 0,
			Anchor ? *Anchor->Reports : TEXT("HID gamepad")) + Telemetry +
			(Fallback ? TEXT(" ") + Fallback->Describe() : FString{TEXT(" HID=inactive")});
	}

	FEndpointPtr Anchor;
	const uint16 Product;
	const FString Container;
private:
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
	friend class FBluetoothOutputTest;
#endif
	ETransport Transport;
	bool bEnableHaptics = FParse::Param(FCommandLine::Get(), TEXT("SonyPadEnableHaptics"));
	FEndpointPtr Motion;
	FEndpointPtr Touch;
	FEndpointPtr Light;
	TUniquePtr<FHidPad> Fallback;
	bool bNativeTriggers = false;
	bool bAllowClick = false;
	bool bReset = false;
	bool bOwnLight = false;
	uint8 LastLow = 0;
	uint8 LastHigh = 0;
	FString AudioEndpoint;
	FHapticPlayer Haptics;
	FUsbSpeakerPlayer UsbSpeaker;
	FUsbPairPlayer UsbPair;
	bool bPairSpeaker = false;
	bool bPairGrips = false;
	FBluetoothAudio Bluetooth;
};

class FWindowsBackend final : public IBackend
{
public:
	virtual ~FWindowsBackend() override
	{
		if (HidScan.IsValid())
		{
			HidScan.Wait();
		}
		if (Lookup.IsValid())
		{
			Lookup.Wait();
		}
		Controllers.Reset();
		Provider.Reset();
	}

	[[nodiscard]] virtual FName GetDeviceClass() const override
	{
		return UE::GameInput::GetDeviceScopeClassName();
	}

	[[nodiscard]] virtual FString Describe() const override
	{
#if WITH_EDITOR
		if (!bGameplayEnabled && !bInspecting)
		{
			return TEXT("Enable GameInput Windows gamepad processing (bProcessGamepad) to register ordinary controls.");
		}
		if (bInspecting && Provider)
		{
			return FString::Printf(TEXT("GameInput v%d    /    Runtime %s    /    %d connected"), Provider->Version(), *Runtime, Controllers.Num());
		}
#endif
		return FString::Printf(TEXT("Sony Gamepad | GameInput v%d, runtime %s, %d pad(s). %s"),
			Provider ? Provider->Version() : 0, *Runtime, Controllers.Num(), *Status);
	}

	virtual void Update() override
	{
		bGameplayEnabled = UGameInputPlatformSettings::Get()->bProcessGamepad;
#if WITH_EDITOR
		const bool bScan = bInspecting || (bGameplayEnabled && bHasPlayers);
#else
		const bool bScan = bGameplayEnabled;
#endif
		if (!bScan)
		{
			Controllers.RemoveAll([](const auto& Pad) { return Pad->bHidGamepad; });
			NextScan = 0.;
			if (!bGameplayEnabled)
			{
				return;
			}
		}
		if (!Provider)
		{
			TryStart();
		}
		if (Provider && Provider->PollChanges())
		{
			Refresh();
		}
		if (bScan)
		{
			PollHidDevices();
		}
	}

private:
	void PollHidDevices()
	{
		const double Now = FPlatformTime::Seconds();
		// Allow the shared GameInput provider to enumerate before claiming new HID devices.
		if (!NextScan)
		{
			NextScan = Now + .35;
		}
		if (HidScan.IsValid() && HidScan.IsReady())
		{
			const auto Scan = HidScan.Get();
			HidScan = {};
			if (!Scan)
			{
				return;
			}
			const auto& Found = Scan.GetValue();
			Controllers.RemoveAll([&](const auto& Item)
			{
				const auto& Pad = static_cast<const FWindowsPad&>(*Item);
				return Pad.bHidGamepad && (Pad.ReaderExited() || !Found.ContainsByPredicate([&](const FHidDevice& Device)
				{
					return Pad.HidPath == Device.Path && Pad.Container == Device.Container;
				}));
			});
			for (const FHidDevice& Device : Found)
			{
				if (NativeOwns(NativeRoutes, Device) || Controllers.ContainsByPredicate([&](const auto& Item)
				{
					return static_cast<const FWindowsPad&>(*Item).MatchesHid(Device);
				}))
				{
					continue;
				}
				auto Pad = MakeShared<FWindowsPad>(Device.Product, Device.Transport, Device.Container);
				if (Pad->OpenGamepad(Device.Path))
				{
					Controllers.Add(Pad);
				}
			}
		}
		if (!HidScan.IsValid() && Now >= NextScan)
		{
			NextScan = Now + 1.;
			HidScan = Async(EAsyncExecution::ThreadPool, []() { return FindHidDevices(); });
		}
	}

	TFuture<TOptional<TArray<FHidDevice>>> HidScan;
	TArray<FHidDevice> NativeRoutes;
	double NextScan = 0;

	void TryStart()
	{
		const double Now = FPlatformTime::Seconds();
		if (bDone || Now < NextAttempt)
		{
			return;
		}
		// UE snapshots the creation delegate when scheduling initialization. A late
		// subscriber can miss it and the getter can block on GameInputCreate.
		if (!Lookup.IsValid())
		{
			Lookup = Async(EAsyncExecution::ThreadPool, []()
			{
				return TComPtr<IGameInput>{FGameInputBaseModule::GetGameInput()};
			});
			return;
		}
		if (!Lookup.IsReady())
		{
			return;
		}
		TComPtr<IGameInput> Shared = Lookup.Get();
		Lookup = {};
		if (!Shared)
		{
			NextAttempt = Now + .25;
			if (++Attempts >= 40)
			{
				bDone = true;
				Status = TEXT("UE has no GameInput instance. Check GameInputWindows and the redistributable.");
				UE_LOGFMT(LogSonyGamepadFeatures, Warning, "{Reason}", Status);
			}
			return;
		}
		Runtime = UE::GameInput::GetInstalledGameInputVersionInfoString();
		bDone = true;
		EV4Result Result{};
		int32 Error = 0;
		Provider = TryGameInputV4(Shared.Get(), Result, Error);
		if (!Provider)
		{
			auto Compatibility = MakeUnique<V3::FNativeInput>(Shared.Get());
			const HRESULT Registration = Compatibility->Start();
			if (FAILED(Registration))
			{
				Status = FString::Printf(TEXT("Provider startup failed (v4 0x%08X, v3 0x%08X)"), Error, Registration);
				UE_LOGFMT(LogSonyGamepadFeatures, Warning, "{Reason}", Status);
				return;
			}
			Provider = MoveTemp(Compatibility);
			const FString Reason = Result == EV4Result::NotBuilt ? TEXT("Built without v4 headers. Use a v4-enabled plugin build.") :
				Result == EV4Result::OlderRuntime ? TEXT("Runtime lacks v4. Update the GameInput redistributable.") :
				FString::Printf(TEXT("v4 startup failed (0x%08X). Check the GameInput runtime."), Error);
			UE_LOGFMT(LogSonyGamepadFeatures, Warning,
				"GameInput v3 compatibility mode (runtime {Version}). Extra features depend on Windows HID. {Reason}",
				Runtime, Reason);
		}
		Status = TEXT("For ambiguous gamepad assignments, call BeginPairing and press Square, Triangle, Circle.");
		UE_LOGFMT(LogSonyGamepadFeatures, Display, "Using UE's GameInput object with API v{Api}, runtime {Version}.",
			Provider->Version(), Runtime);
	}

	void Refresh()
	{
		TArray<TSharedPtr<IController>> Updated;
		NativeRoutes.Reset();
		for (const auto& Anchor : Provider->Endpoints)
		{
			if (ClaimsControls(*Anchor))
			{
				auto& Route = NativeRoutes.Add_GetRef(FHidDevice{Anchor->Path, Anchor->Container, Anchor->Product});
				if (Route.Container.IsEmpty())
				{
					Route.Transport = IdentifyTransport(Route.Path, &Route.Container);
				}
			}
			if (!Anchor->bGamepad)
			{
				continue;
			}
			TSharedPtr<FWindowsPad> Pad;
			for (const auto& Previous : Controllers)
			{
				auto Existing = StaticCastSharedPtr<FWindowsPad>(Previous);
				if (Existing->Anchor == Anchor)
				{
					Pad = Existing;
					break;
				}
			}
			if (!Pad)
			{
				const ETransport Transport = IdentifyTransport(Anchor->Path);
				if (Transport == ETransport::Virtual)
				{
					continue;
				}
				Pad = MakeShared<FWindowsPad>(Anchor, Provider->Version(), Transport);
				if (!Pad->Initialize())
				{
					continue;
				}
			}
			TArray<FEndpointPtr> Siblings;
			for (const auto& Extra : Provider->Endpoints)
			{
				if (Extra->bGamepad || !SameHardware(*Extra, *Anchor))
				{
					continue;
				}
				if (!Provider->Endpoints.ContainsByPredicate([&](const auto& Other)
					{ return Other != Anchor && Other->bGamepad && SameHardware(*Other, *Extra); }))
				{
					Siblings.Add(Extra);
				}
			}
			Pad->Configure(Siblings);
			Updated.Add(Pad);
		}
		// A late native claim retires HID before FInput reads this frame. Keep unrelated pads.
		for (const auto& Previous : Controllers)
		{
			const auto& Pad = static_cast<const FWindowsPad&>(*Previous);
			if (Pad.bHidGamepad && !NativeOwns(NativeRoutes, {Pad.HidPath, Pad.Container, Pad.Product}))
			{
				Updated.Add(Previous);
			}
		}
		Controllers = MoveTemp(Updated);
	}

	TUniquePtr<INativeInput> Provider;
	TFuture<TComPtr<IGameInput>> Lookup;
	FString Runtime;
	FString Status{TEXT("Waiting for UE GameInput.")};
	bool bDone = false;
	int32 Attempts = 0;
	double NextAttempt = 0;
};

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBluetoothOutputTest, "SonyGamepadFeatures.Windows.BluetoothOutputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBluetoothOutputTest::RunTest(const FString&)
{
	for (const uint16 Pid : {uint16{0x09cc}, uint16{0x0ce6}, uint16{0x0df2}})
	{
		FWindowsPad Pad{Pid, ETransport::Bluetooth, {}};
		Pad.bHidGamepad = true;
		auto Device = MakeUnique<Tests::FAudioSink>();
		auto& Sink = *Device;
		Pad.Fallback = MoveTemp(Device);
		Pad.bEnableHaptics = false;
		Pad.UpdateCapabilities();
		TestTrue(TEXT("Speaker is independent of opt-in"), Pad.Caps.bSpeaker && !Pad.Caps.bWaveformHaptics &&
			!Pad.Caps.bSynchronizedAudio);
		Pad.bEnableHaptics = true;
		Pad.UpdateCapabilities();
		if (Pid == 0x09cc)
		{
			TestFalse(TEXT("DS4 stays unsupported even with a matching report"), Pad.Caps.bWaveformHaptics);
			continue;
		}
		TestTrue(TEXT("Direct HID supports synchronized audio without a Windows endpoint"),
			Pad.Caps.bWaveformHaptics && Pad.Caps.bSynchronizedAudio);
		Sink.bWritable = false;
		Pad.UpdateCapabilities();
		TestFalse(TEXT("No read-only output"), Pad.Caps.bWaveformHaptics || Pad.Caps.bSpeaker);
		Sink.bWritable = true;
		Sink.bSupportsGrips = false;
		Pad.UpdateCapabilities();
		TestTrue(TEXT("Speaker report does not imply actuator support"), Pad.Caps.bSpeaker && !Pad.Caps.bWaveformHaptics);
		Sink.bSupportsGrips = true;
		Sink.bHeadset = true;
		Pad.UpdateCapabilities();
		TestTrue(TEXT("Headset allows grips only"), !Pad.Caps.bSpeaker && Pad.Caps.bWaveformHaptics &&
			!Pad.Caps.bSynchronizedAudio);
		TestTrue(TEXT("Direct rumble active"), Pad.SetHidRumble(.5f, .5f) && Sink.bRumbling);
		FOutput Grips;
		Grips.Slot = ESlot::Haptics;
		Grips.bLoopHaptics = true;
		const float Samples[]{.1f, -.1f};
		Grips.Samples = Samples;
		TestTrue(TEXT("Waveform stops existing rumble"), Pad.Set(Grips) && !Sink.bRumbling && Sink.RumbleWrites == 2);
		TestTrue(TEXT("No compatible vibration reports during waveform"),
			Pad.SetHidRumble(.6f, .7f) && Pad.SetHidRumble(0.f, 0.f) && Sink.RumbleWrites == 2);
		Pad.Stop(ESlot::Haptics);
		TestTrue(TEXT("Fresh rumble allowed after stop"), Pad.SetHidRumble(.5f, .5f) && Sink.RumbleWrites == 3);
		Sink.bLive = false;
		Pad.UpdateCapabilities();
		TestFalse(TEXT("Stale HID loses both grip routes"), Pad.Caps.bWaveformHaptics || Sink.bRumbling);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidRouteTest, "SonyGamepadFeatures.Windows.HidRoutes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidRouteTest::RunTest(const FString&)
{
	const FHidDevice Pad{TEXT("Path A"), TEXT("Container A"), 0x09cc, ETransport::Bluetooth};
	TArray<FHidDevice> Native;
	TestFalse(TEXT("No native controller allows direct HID"), NativeOwns(Native, Pad));
	Native.Add(FHidDevice{TEXT("Path B"), TEXT("Container B"), Pad.Product});
	TestFalse(TEXT("Identical controller at another path stays independent"), NativeOwns(Native, Pad));
	Native.Add(FHidDevice{TEXT("PATH A"), {}, Pad.Product});
	TestTrue(TEXT("Case-insensitive interface match"), NativeOwns(Native, Pad));
	Native.Last() = FHidDevice{TEXT("Sibling"), Pad.Container, Pad.Product};
	TestTrue(TEXT("A sibling can claim the same physical controller"), NativeOwns(Native, Pad));
	Native.Last().Product = 0x0ce6;
	TestFalse(TEXT("Different product"), NativeOwns(Native, Pad));
	Native.Last() = FHidDevice{{}, {}, Pad.Product};
	TestTrue(TEXT("Unknown native identity fails closed for that model"), NativeOwns(Native, Pad));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidGamepadHardwareTest, "SonyGamepadFeatures.Windows.ControllerGamepad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidGamepadHardwareTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("SonyPadGamepadCheck")))
	{
		AddInfo(TEXT("Direct HID hardware check skipped. Use -SonyPadGamepadCheck with one HID-only gamepad."));
		return true;
	}
	FWindowsBackend Source;
	Source.bHasPlayers = true;
	const double Start = FPlatformTime::Seconds();
	while (FPlatformTime::Seconds() < Start + 6.)
	{
		Source.Update();
		if (Source.Controllers.Num() == 1)
		{
			Source.Controllers[0]->UpdateCapabilities();
			if (Source.Controllers[0]->bHidReady && FPlatformTime::Seconds() >= Start + 1.5)
			{
				break;
			}
		}
		FPlatformProcess::SleepNoStats(.01f);
	}
	if (!TestEqual(TEXT("Exactly one controller required"), Source.Controllers.Num(), 1))
	{
		return false;
	}
	const auto Pad = Source.Controllers[0];
	AddInfo(Pad->Describe());
	if (!TestTrue(TEXT("HID owns the live gamepad"), Pad->bHidGamepad && Pad->bHidReady))
	{
		return false;
	}
	Pad->Flush();
	const bool bRumble = FParse::Param(FCommandLine::Get(), TEXT("SonyPadRumbleCheck"));
	if (bRumble)
	{
		TestTrue(TEXT("Short rumble accepted"), Pad->bHidRumble && Pad->SetHidRumble(.22f, .18f));
	}
	TArray<FSample> Samples;
	TArray<FStandardControls> Frames;
	int32 Reports = 0;
	uint32 Buttons = 0;
	double Stick = 0.;
	float Trigger = 0.f;
	const double Begin = FPlatformTime::Seconds();
	bool bStopped = !bRumble;
	while (FPlatformTime::Seconds() < Begin + 5.)
	{
		if (!bStopped && FPlatformTime::Seconds() >= Begin + .35)
		{
			bStopped = Pad->SetHidRumble(0.f, 0.f);
		}
		Samples.Reset();
		Frames.Reset();
		Pad->Read(Samples, false, &Frames);
		for (const auto& Frame : Frames)
		{
			if (Frame.bReady)
			{
				++Reports;
				Buttons |= Frame.Buttons;
				Stick = FMath::Max(Stick, FMath::Max(Frame.LeftStick.Size(), Frame.RightStick.Size()));
				Trigger = FMath::Max(Trigger, FMath::Max(Frame.L2, Frame.R2));
			}
		}
		FPlatformProcess::SleepNoStats(.005f);
	}
	TestTrue(TEXT("Motors stopped"), bStopped);
	TestTrue(TEXT("Gameplay samples delivered"), Reports >= 10);
	TestTrue(TEXT("Tester snapshot live"), Pad->PreviewControls().bReady);
	AddInfo(FString::Printf(TEXT("Direct HID frames=%d buttons=0x%x peakStick=%.3f peakTrigger=%.3f"), Reports, Buttons, Stick, Trigger));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidHardwareTest, "SonyGamepadFeatures.Windows.ControllerInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidHardwareTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("SonyPadHidCheck")))
	{
		AddInfo(TEXT("Hardware test skipped. Use -SonyPadHidCheck -UnattendedInput with one controller connected."));
		return true;
	}
	FWindowsBackend Source;
	Source.bInspecting = true;
	const double Deadline = FPlatformTime::Seconds() + 6;
	int32 MotionCount = 0;
	bool bTouch = false;
	while (FPlatformTime::Seconds() < Deadline)
	{
		Source.Update();
		if (Source.Controllers.Num() == 1)
		{
			IController& Controller = *Source.Controllers[0];
			Controller.bInspecting = true;
			TArray<FSample> Samples;
			Controller.Read(Samples, false);
			for (const FSample& Sample : Samples)
			{
				bTouch |= Sample.Type == ESample::Touch;
				if (Sample.Type == ESample::Motion && Sample.bGyro && Sample.bAccel &&
					!Sample.Rate.ContainsNaN() && Sample.Acceleration.Size() > 0)
				{
					++MotionCount;
				}
			}
			if (MotionCount >= 10 && bTouch && Controller.Caps.bLightBar)
			{
				break;
			}
		}
		FPlatformProcess::SleepNoStats(.01f);
	}
	AddInfo(Source.Describe());
	if (!TestEqual(TEXT("One controller required"), Source.Controllers.Num(), 1))
	{
		return false;
	}
	const auto& Pad = Source.Controllers[0];
	AddInfo(Pad->Describe());
	TestTrue(TEXT("Motion reports"), MotionCount >= 10);
	TestTrue(TEXT("Touch reports"), bTouch && Pad->Caps.TouchContacts == 2);
	TestTrue(TEXT("Light output advertised"), Pad->Caps.bLightBar);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpeakerHardwareTest, "SonyGamepadFeatures.Windows.ControllerSpeaker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSpeakerHardwareTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("SonyPadSpeakerCheck")))
	{
		AddInfo(TEXT("Audible hardware test skipped. Use -SonyPadSpeakerCheck with one controller and no headset."));
		return true;
	}
	FWindowsBackend Source;
	Source.bInspecting = true;
	const double Start = FPlatformTime::Seconds();
	while (FPlatformTime::Seconds() < Start + 6.)
	{
		Source.Update();
		if (Source.Controllers.Num() == 1)
		{
			Source.Controllers[0]->UpdateCapabilities();
			if (FPlatformTime::Seconds() >= Start + 1.5 && Source.Controllers[0]->Caps.bSpeaker)
			{
				break;
			}
		}
		FPlatformProcess::SleepNoStats(.01f);
	}
	if (!TestEqual(TEXT("Exactly one controller required"), Source.Controllers.Num(), 1))
	{
		return false;
	}
	const auto Pad = Source.Controllers[0];
	AddInfo(Pad->Describe());
	if (!TestTrue(TEXT("Writable, headset-free speaker route"), Pad->Caps.bSpeaker))
	{
		return false;
	}
	TArray<float> Samples;
	for (int32 I = 0; I < 24000; ++I)
	{
		const float T = static_cast<float>(I) / 24000.f;
		Samples.Add(.08f * FMath::Sin(UE_PI * T) * FMath::Sin(UE_TWO_PI * 440.f * T));
	}
	FOutput Cue;
	Cue.Slot = ESlot::Speaker;
	Cue.Samples = Samples;
	if (!TestTrue(TEXT("Speaker cue submitted"), Pad->Set(Cue)))
	{
		return false;
	}
	const double Deadline = FPlatformTime::Seconds() + 2.;
	while (!Pad->SpeakerFinished() && FPlatformTime::Seconds() < Deadline)
	{
		FPlatformProcess::SleepNoStats(.005f);
	}
	TestTrue(TEXT("Speaker stream finished"), Pad->SpeakerFinished());
	Pad->Stop(ESlot::Speaker);
	AddInfo(Pad->Describe());
	TestFalse(TEXT("No speaker transport error"), Pad->SpeakerTestFailed());
	TestTrue(TEXT("HID input still live after playback"), Pad->DeviceStatus().bValid);
	return true;
}
#endif
}
}
#endif

class FSonyGamepadWindowsModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if GAME_INPUT_SUPPORT
		if (!IsRunningCommandlet() && FApp::CanEverRender() && (!FApp::IsUnattended() || FApp::AllowUnattendedInput()))
		{
			FGameInputBaseModule::Get();
			Platform = MakeUnique<SonyPad::FWindowsBackend>();
			SonyPad::SetBackend(Platform.Get());
		}
#endif
	}

	virtual void ShutdownModule() override
	{
		if (Platform)
		{
			SonyPad::SetBackend(nullptr);
			Platform.Reset();
		}
	}

private:
	TUniquePtr<SonyPad::IBackend> Platform;
};

IMPLEMENT_MODULE(FSonyGamepadWindowsModule, SonyGamepadWindows)
