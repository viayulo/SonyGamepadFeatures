// Compile each version in its own module. No GameInput types cross the boundary.
#include "HAL/CriticalSection.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "String/BytesToHex.h"

#if GAMEINPUT_API_VERSION == 4
namespace SonyPad::V4
{
using namespace GameInput::v4;
#else
namespace SonyPad::V3
{
using namespace GameInput::v3;
#endif

template <typename T>
[[nodiscard]] FString NonZeroId(const T& Id)
{
	const T Empty{};
	return FMemory::Memcmp(&Id, &Empty, sizeof(T)) == 0 ? FString{} :
		BytesToHex(reinterpret_cast<const uint8*>(&Id), sizeof(T));
}

class FEndpoint final : public IEndpoint
{
public:
	FEndpoint(IGameInput* InInput, IGameInputDevice* InDevice) : Input{InInput}, Device{InDevice} {}

	[[nodiscard]] virtual IUnknown* Identity() const override { return Canonical.Get(); }

	[[nodiscard]] bool Inspect()
	{
		if (FAILED(Canonical.FromQueryInterface(__uuidof(IUnknown), Device.Get())))
		{
			return false;
		}
#if GAMEINPUT_API_VERSION == 4
		if (Device->GetDeviceFamily() != GameInputFamilyHid || Device->GetVendorId() != 0x054c)
		{
			return false;
		}
		Product = Device->GetProductId();
		Kinds = Device->GetSupportedInput();
#if WITH_EDITOR
		Motors = Device->GetSupportedRumbleMotors();
#endif
		APP_LOCAL_DEVICE_ID NativeId{}, RootId{};
		GUID ContainerId{};
		Device->GetDeviceId(&NativeId);
		DeviceId = NonZeroId(NativeId);
		Device->GetDeviceRootId(&RootId);
		Device->GetContainerId(&ContainerId);
		Root = NonZeroId(RootId);
		Container = NonZeroId(ContainerId);
		char Pnp[2048]{};
		const uint32 Length = Device->GetPnpPath(sizeof(Pnp) - 1, Pnp);
		if (Length && Length < sizeof(Pnp))
		{
			Path = UTF8_TO_TCHAR(Pnp);
		}
		GameInputSensorsInfo Sensors{};
		if ((Kinds & GameInputKindSensors) && Device->GetSensorsInfo(&Sensors))
		{
			bGyro = (Sensors.supportedSensors & GameInputSensorsGyrometer) != 0;
			bAccel = (Sensors.supportedSensors & GameInputSensorsAccelerometer) != 0;
		}
		const auto Groups = Device->GetSupportedLightingGroups();
		LightingGroups = Groups;
		bLight = (Groups & GameInputLightingGroupCenterLight) != 0;
		if (Kinds & GameInputKindTouch)
		{
			for (uint32 Index = 0; Index < Device->GetTouchSurfaceCount(); ++Index)
			{
				GameInputTouchSurfaceInfo Surface{};
				if (SUCCEEDED(Device->GetTouchSurfaceInfo(Index, &Surface)) &&
					Surface.type == GameInputTouchSurfaceTypeTouchpad && Surface.padWidth && Surface.padHeight &&
					Surface.maxContactCount > 0 && Surface.maxContactCount <= 2)
				{
					SurfaceIndex = Index;
					SurfaceWidth = static_cast<int32>(Surface.padWidth);
					SurfaceHeight = static_cast<int32>(Surface.padHeight);
					Contacts = static_cast<int32>(Surface.maxContactCount);
					break;
				}
			}
		}

		GameInputRawDeviceReportInfo Data[64]{};
		const uint32 InCount = Device->GetInputReportInfo(UE_ARRAY_COUNT(Data), Data);
		AddReports(Data, InCount, false);
		const uint32 OutCount = Device->GetOutputReportInfo(UE_ARRAY_COUNT(Data), Data);
		AddReports(Data, OutCount, true);
		InspectClick();
#else
		const GameInputDeviceInfo* Info = nullptr;
		if (FAILED(Device->GetDeviceInfo(&Info)) || !Info || Info->deviceFamily != GameInputFamilyHid || Info->vendorId != 0x054c)
		{
			return false;
		}
		Product = Info->productId;
		DeviceId = NonZeroId(Info->deviceId);
		Kinds = Info->supportedInput;
#if WITH_EDITOR
		Motors = Info->supportedRumbleMotors;
#endif
		Root = NonZeroId(Info->deviceRootId);
		Container = NonZeroId(Info->containerId);
		if (Info->pnpPath)
		{
			Path = UTF8_TO_TCHAR(Info->pnpPath);
		}
		if ((Kinds & GameInputKindSensors) && Info->sensorsInfo)
		{
			bGyro = (Info->sensorsInfo->supportedSensors & GameInputSensorsGyrometer) != 0;
			bAccel = (Info->sensorsInfo->supportedSensors & GameInputSensorsAccelerometer) != 0;
		}
		AddReports(Info->inputReportInfo, Info->inputReportCount, false);
		AddReports(Info->outputReportInfo, Info->outputReportCount, true);
#endif
		bGamepad = (Kinds & GameInputKindGamepad) != 0;
#if WITH_EDITOR
		bRumble = (Motors & (GameInputRumbleLowFrequency | GameInputRumbleHighFrequency)) != 0;
#endif
		return !DeviceId.IsEmpty() && (Product == 0x05c4 || Product == 0x09cc || Product == 0x0ce6 || Product == 0x0df2);
	}

#if WITH_EDITOR
	// A snapshot for the editor display only. Never dispatch ordinary controls.
	[[nodiscard]] virtual FStandardControls PreviewControls() const override
	{
		TComPtr<IGameInputReading> Reading;
		GameInputGamepadState State{};
		if (FAILED(Input->GetCurrentReading(GameInputKindGamepad, Device, &Reading)) || !Reading ||
			!Reading->GetGamepadState(&State))
		{
			return {};
		}
		return {true, {State.leftThumbstickX, State.leftThumbstickY}, {State.rightThumbstickX, State.rightThumbstickY},
			State.leftTrigger, State.rightTrigger, static_cast<uint32>(State.buttons)};
	}

	virtual void PreviewRumble(float Low, float High) override
	{
		GameInputRumbleParams Params{};
		Params.lowFrequency = (Motors & GameInputRumbleLowFrequency) ? FMath::Clamp(Low, 0.f, 1.f) : 0.f;
		Params.highFrequency = (Motors & GameInputRumbleHighFrequency) ? FMath::Clamp(High, 0.f, 1.f) : 0.f;
		Device->SetRumbleState(&Params);
	}
#endif

	void RefreshHaptics()
	{
		Haptic = {};
		GameInputHapticInfo Info{};
		if (FAILED(Device->GetHapticInfo(&Info)) || Info.locationCount > UE_ARRAY_COUNT(Info.locations))
		{
			return;
		}
		Haptic.Endpoint = Info.audioEndpointId;
		Haptic.Channels = static_cast<int32>(Info.locationCount);
		// v3 declares the location GUIDs as externs without definitions in the UE import library.
		constexpr GUID Left = {0x08c707c2,0x66bb,0x406c,{0xa8,0x4a,0xdf,0xe0,0x85,0x12,0x0a,0x92}};
		constexpr GUID Right = {0x155a0b77,0x8bb2,0x40db,{0x86,0x90,0xb6,0xd4,0x11,0x26,0xdf,0xc1}};
		for (int32 I = 0; I < Haptic.Channels; ++I)
		{
			if (Info.locations[I] == Left)
			{
				Haptic.Left = I;
			}
			if (Info.locations[I] == Right)
			{
				Haptic.Right = I;
			}
		}
	}

	virtual void Flush() override
	{
		Cursor.Reset();
		bHaveButtons = false;
	}

	virtual void Read(TArray<FSample>& Samples, bool bPairing, bool bMotion, bool bTouch, bool bClick) override
	{
		GameInputKind Mask = GameInputKindUnknown;
		if (bPairing && bGamepad)
		{
			Mask |= GameInputKindGamepad;
		}
		if (bMotion && (bGyro || bAccel))
		{
			Mask |= GameInputKindSensors;
		}
#if GAMEINPUT_API_VERSION == 4
		if (bTouch && Contacts)
		{
			Mask |= GameInputKindTouch;
		}
		if (bClick && ClickIndex >= 0)
		{
			Mask |= GameInputKindControllerButton;
		}
#endif
		if (Mask == GameInputKindUnknown)
		{
			Flush();
			return;
		}
		if (Mask != LastMask)
		{
			Flush();
			LastMask = Mask;
		}
		if (!Cursor)
		{
			if (SUCCEEDED(Input->GetCurrentReading(Mask, Device, &Cursor)) && Cursor)
			{
				Consume(Samples, Mask);
			}
			return;
		}
		const int32 First = Samples.Num();
		for (int32 I = 0; I < 256; ++I)
		{
			TComPtr<IGameInputReading> Next;
			const HRESULT Result = Input->GetNextReading(Cursor, Mask, Device, &Next);
			if (Result == GAMEINPUT_E_READING_NOT_FOUND)
			{
				return;
			}
			if (FAILED(Result) || !Next)
			{
				break;
			}
			Cursor = MoveTemp(Next);
			Consume(Samples, Mask);
		}
		// Never replay a backlog as a single large camera rotation or a tap.
		++Discontinuities;
		Samples.SetNum(First, EAllowShrinking::No);
		Samples.AddDefaulted_GetRef().Type = ESample::Discontinuity;
		Flush();
	}

	[[nodiscard]] virtual bool Light(const FColor* Color) override
	{
#if GAMEINPUT_API_VERSION == 4
		if (bLight)
		{
			if (Color)
			{
				Device->SetLightingColor({Color->R, Color->G, Color->B}, GameInputLightingGroupCenterLight);
				Device->ApplyLightingColors();
			}
			else
			{
				Device->ApplyLightingSystemDefault();
			}
			return true;
		}
#endif
		return false;
	}

	[[nodiscard]] virtual bool Trigger(bool bLeft, const FSonyPadTriggerEffect& Effect) override
	{
#if GAMEINPUT_API_VERSION == 4
		if (!bTriggerReport)
		{
			return false;
		}
		namespace DS = GameInput::DualSense;
		const auto Side = bLeft ? DS::Trigger::Left : DS::Trigger::Right;
		switch (Effect.Mode)
		{
		case ESonyPadTriggerMode::Off: return SUCCEEDED(DS::SetDualSenseTriggerOff(Device, Side));
		case ESonyPadTriggerMode::Feedback: return SUCCEEDED(DS::SetDualSenseTriggerFeedback(Device, Side, Effect.Position, Effect.Strength));
		case ESonyPadTriggerMode::Weapon: return SUCCEEDED(DS::SetDualSenseTriggerWeapon(Device, Side, Effect.Position, Effect.EndPosition, Effect.Strength));
		case ESonyPadTriggerMode::Vibration: return SUCCEEDED(DS::SetDualSenseTriggerVibration(Device, Side, Effect.Position, Effect.Strength, Effect.Frequency));
		}
#endif
		return false;
	}

	[[nodiscard]] virtual bool TriggerPair(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) override
	{
#if GAMEINPUT_API_VERSION == 4
		if (!bTriggerReport)
		{
			return false;
		}
		namespace DS = GameInput::DualSense;
		uint8 Buf[DS::Detail::ReportSize] = {DS::Detail::UsbOutputReportId};
		auto EncodeSide = [&](DS::Trigger Side, const FSonyPadTriggerEffect& Effect) -> bool
		{
			DS::Detail::EnableTriggerEffect(Buf, Side);
			uint8* Block = &Buf[DS::Detail::GetTriggerOffset(Side)];
			const int32 Strength = FMath::Clamp(Effect.Strength, 0, 8);
			const int32 Position = FMath::Clamp(Effect.Position, 0, 9);
			const int32 Frequency = FMath::Clamp(Effect.Frequency, 0, 255);
			const bool bVibrate = Effect.Mode == ESonyPadTriggerMode::Vibration;
			if (Effect.Mode == ESonyPadTriggerMode::Off || Strength == 0 || (bVibrate && Frequency == 0))
			{
				Block[0] = 0x05;
				return true;
			}
			if (Effect.Mode == ESonyPadTriggerMode::Weapon)
			{
				const int32 Start = FMath::Clamp(Position, 2, 7);
				const int32 End = FMath::Clamp(Effect.EndPosition, Start + 1, 8);
				const uint32 Mask = (1u << Start) | (1u << End);
				Block[0] = 0x25;
				Block[1] = static_cast<uint8>(Mask);
				Block[2] = static_cast<uint8>(Mask >> 8);
				Block[3] = static_cast<uint8>(Strength - 1);
				return true;
			}
			Block[0] = bVibrate ? 0x26 : 0x21;
			DS::Detail::SetTriggerZones(Block, static_cast<uint32>(Position), static_cast<uint32>(Strength));
			Block[9] = static_cast<uint8>(bVibrate ? Frequency : 0);
			return true;
		};
		return EncodeSide(DS::Trigger::Left, Left) && EncodeSide(DS::Trigger::Right, Right) &&
			SUCCEEDED(DS::Detail::SendReport(Device, Buf));
#else
		return false;
#endif
	}

private:
	void AddReports(const GameInputRawDeviceReportInfo* Data, uint32 Count, bool bOutput)
	{
		for (uint32 I = 0; Data && I < Count && I < 64; ++I)
		{
			Reports += FString::Printf(TEXT("%c%02X/%u "), bOutput ? 'O' : 'I', Data[I].id, Data[I].size);
#if GAMEINPUT_API_VERSION == 4
			if (bOutput && GameInput::DualSense::IsDualSense(0x054c, Product) &&
				Data[I].id == GameInput::DualSense::Detail::UsbOutputReportId &&
				Data[I].size == GameInput::DualSense::Detail::ReportSize)
			{
				bTriggerReport = true;
			}
#endif
		}
	}

#if GAMEINPUT_API_VERSION == 4
	void InspectClick()
	{
		GameInputGamepadInfo Info{};
		if (!(Kinds & GameInputKindControllerButton) || !Device->GetGamepadInfo(&Info) ||
			!Info.extraButtonCount || Info.extraButtonCount > 64)
		{
			return;
		}
		GameInputLabel Labels[64]{};
		uint8 Extras[64]{};
		const uint32 Count = Device->GetControllerButtonLabels(UE_ARRAY_COUNT(Labels), Labels);
		if (SUCCEEDED(Device->GetExtraButtonIndexes(GameInputKindGamepad, Info.extraButtonCount, Extras)))
		{
			for (uint32 I = 0; I < Info.extraButtonCount; ++I)
			{
				if (Extras[I] < Count && Extras[I] < UE_ARRAY_COUNT(Labels) && Labels[Extras[I]] == GameInputLabelTouchpadButton)
				{
					ClickIndex = Extras[I];
					break;
				}
			}
		}
	}

	void ReadTouch(TArray<FSample>& Samples, uint64 TimeUs)
	{
		GameInputTouchContact State[2]{};
		const uint32 Count = Cursor->GetTouchContactCount(SurfaceIndex);
		if (Count > static_cast<uint32>(Contacts) ||
			Cursor->GetTouchSurfaceState(SurfaceIndex, UE_ARRAY_COUNT(State), State) != Count)
		{
			return;
		}
		FSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.Type = ESample::Touch;
		Sample.TimeUs = TimeUs;
		Sample.Count = static_cast<int32>(Count);
		for (int32 I = 0; I < Sample.Count; ++I)
		{
			Sample.Contacts[I] = {State[I].contactId, FVector2D{
				FMath::Clamp(static_cast<double>(State[I].padX) / SurfaceWidth, 0., 1.),
				FMath::Clamp(static_cast<double>(State[I].padY) / SurfaceHeight, 0., 1.)}};
		}
	}
	uint32 SurfaceIndex = 0;
#endif

	void Consume(TArray<FSample>& Samples, GameInputKind Mask)
	{
		const auto Kind = Cursor->GetInputKind() & Mask;
		const uint64 Timestamp = Cursor->GetTimestamp();
		GameInputSensorsState State{};
		if ((Kind & GameInputKindSensors) && Input->GetCurrentTimestamp() <= Timestamp + 100000 &&
			Cursor->GetSensorsState(&State))
		{
			FSample& Sample = Samples.AddDefaulted_GetRef();
			Sample.TimeUs = Timestamp;
			Sample.bGyro = bGyro;
			Sample.bAccel = bAccel;
			// Right/up/toward player -> forward/right/up. Angular velocity is an axial vector.
			Sample.Rate = FVector{State.angularVelocityInRadPerSecZ, -State.angularVelocityInRadPerSecX, -State.angularVelocityInRadPerSecY};
			Sample.Acceleration = FVector{-State.accelerationInGZ, State.accelerationInGX, State.accelerationInGY} * 9.80665;
		}
		GameInputGamepadState Buttons{};
		if ((Kind & GameInputKindGamepad) && Cursor->GetGamepadState(&Buttons))
		{
			const uint32 Pressed = static_cast<uint32>(Buttons.buttons) & ~PreviousButtons;
			const GameInputGamepadButtons Challenge[] = {GameInputGamepadX, GameInputGamepadY, GameInputGamepadB};
			for (int32 I = 0; bHaveButtons && I < UE_ARRAY_COUNT(Challenge); ++I)
			{
				if (Pressed & Challenge[I])
				{
					FSample& Press = Samples.AddDefaulted_GetRef();
					Press.Type = ESample::PairingPress;
					Press.TimeUs = Timestamp;
					Press.Count = I;
				}
			}
			PreviousButtons = Buttons.buttons;
			bHaveButtons = true;
		}
#if GAMEINPUT_API_VERSION == 4
		if (Kind & GameInputKindTouch)
		{
			ReadTouch(Samples, Timestamp);
		}
		if (Kind & GameInputKindControllerButton)
		{
			bool Down[64]{};
			if (Cursor->GetControllerButtonState(UE_ARRAY_COUNT(Down), Down) > static_cast<uint32>(ClickIndex))
			{
				FSample& Sample = Samples.AddDefaulted_GetRef();
				Sample.Type = ESample::Click;
				Sample.TimeUs = Timestamp;
				Sample.Count = Down[ClickIndex] ? 1 : 0;
			}
		}
#endif
	}

	TComPtr<IGameInput> Input;
	TComPtr<IGameInputDevice> Device;
	TComPtr<IUnknown> Canonical;
	TComPtr<IGameInputReading> Cursor;
	GameInputKind LastMask = GameInputKindUnknown;
	uint32 PreviousButtons = 0;
#if WITH_EDITOR
	GameInputRumbleMotors Motors = GameInputRumbleNone;
#endif
	bool bHaveButtons = false;
};

enum class ENotice : uint8 { Added, Removed, Haptic, LostHaptic };

struct FNotice
{
	TComPtr<IGameInputDevice> Device;
	ENotice Event;
};

class FNativeInput final : public INativeInput
{
public:
	explicit FNativeInput(IGameInput* Shared) : Input{Shared} {}

	virtual ~FNativeInput() override
	{
		Stop();
	}

	void Stop()
	{
		if (Token)
		{
			// Unregister on the game thread, outside callbacks and without holding Lock.
			Input->UnregisterCallback(Token);
			Token = 0;
		}
	}

	[[nodiscard]] HRESULT Start()
	{
		// Generic and raw collections may have a UE mapping that already emits gamepad keys.
		const auto Mask = GameInputKindGamepad | GameInputKindSensors | GameInputKindController | GameInputKindRawDeviceReport;
#if GAMEINPUT_API_VERSION == 4
		return Input->RegisterDeviceCallback(nullptr, Mask | GameInputKindTouch | GameInputKindLighting,
			this, &DeviceChanged, &Token);
#else
		return Input->RegisterDeviceCallback(nullptr, Mask, GameInputDeviceConnected | GameInputDeviceHapticInfoReady,
			GameInputAsyncEnumeration, this, &DeviceChanged, &Token);
#endif
	}

	[[nodiscard]] virtual int32 Version() const override { return GAMEINPUT_API_VERSION; }

	[[nodiscard]] virtual bool PollChanges() override
	{
		TArray<FNotice> Changes;
		bool bRescan = false;
		{
			FScopeLock Guard{&Lock};
			Swap(Changes, Pending);
			bRescan = bOverflow;
		}
		if (bRescan)
		{
			// A lost disconnect could leave an output bound to a stale device.
			Stop();
			Pending.Reset();
			Endpoints.Reset();
			bOverflow = false;
			(void)Start();
			return true;
		}
		bool bChanged = false;
		for (const FNotice& Notice : Changes)
		{
			TComPtr<IUnknown> Identity;
			if (FAILED(Identity.FromQueryInterface(__uuidof(IUnknown), Notice.Device.Get())))
			{
				continue;
			}
			const int32 Index = Endpoints.IndexOfByPredicate([&](const auto& Entry) { return Entry->Identity() == Identity.Get(); });
			if (Notice.Event == ENotice::Added && Index == INDEX_NONE)
			{
				auto NewEndpoint = MakeShared<FEndpoint>(Input.Get(), Notice.Device.Get());
				if (NewEndpoint->Inspect())
				{
					Endpoints.RemoveAllSwap([&](const auto& Existing) { return Existing->DeviceId == NewEndpoint->DeviceId; });
					Endpoints.Add(NewEndpoint);
					bChanged = true;
				}
			}
			else if (Index != INDEX_NONE)
			{
				if (Notice.Event == ENotice::Removed)
				{
					Endpoints.RemoveAtSwap(Index);
				}
				else if (Notice.Event == ENotice::Haptic)
				{
					static_cast<FEndpoint&>(*Endpoints[Index]).RefreshHaptics();
				}
				else if (Notice.Event == ENotice::LostHaptic)
				{
					Endpoints[Index]->Haptic = {};
				}
				bChanged = true;
			}
		}
		return bChanged;
	}

private:
	void Queue(IGameInputDevice* Device, ENotice Event)
	{
		FScopeLock Guard{&Lock};
		if (Pending.Num() < 256)
		{
			Pending.Add(FNotice{Device, Event});
		}
		else
		{
			bOverflow = true;
		}
	}

#if GAMEINPUT_API_VERSION == 4
	static void CALLBACK DeviceChanged(GameInputCallbackToken, void* Context, GameInputDeviceEvent Event, IGameInputDevice* Device)
	{
		auto& Self = *static_cast<FNativeInput*>(Context);
		switch (Event)
		{
		case GameInputDeviceEventConnected: Self.Queue(Device, ENotice::Added); break;
		case GameInputDeviceEventDisconnected: Self.Queue(Device, ENotice::Removed); break;
		case GameInputDeviceEventHapticInfoUpdated: Self.Queue(Device, ENotice::Haptic); break;
		default: break;
		}
	}
#else
	static void CALLBACK DeviceChanged(GameInputCallbackToken, void* Context, IGameInputDevice* Device, uint64,
		GameInputDeviceStatus Current, GameInputDeviceStatus Previous)
	{
		auto& Self = *static_cast<FNativeInput*>(Context);
		if ((Current ^ Previous) & GameInputDeviceConnected)
		{
			Self.Queue(Device, Current & GameInputDeviceConnected ? ENotice::Added : ENotice::Removed);
		}
		if ((Current & GameInputDeviceConnected) && ((Current ^ Previous) & GameInputDeviceHapticInfoReady))
		{
			Self.Queue(Device, Current & GameInputDeviceHapticInfoReady ? ENotice::Haptic : ENotice::LostHaptic);
		}
	}
#endif

	TComPtr<IGameInput> Input;
	FCriticalSection Lock;
	TArray<FNotice> Pending;
	bool bOverflow = false;
	GameInputCallbackToken Token = 0;
};
}
