#include "SonyPadInput.h"

#include "SonyGamepadLocalPlayerSubsystem.h"
#include "SonyPadDiagnostics.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/InputDeviceRegistry.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Logging/StructuredLog.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogSonyPadInput, Log, All);

namespace SonyPad
{
IBackend* Backend = nullptr;
TWeakPtr<FInput> Input;
TArray<TWeakObjectPtr<USonyGamepadLocalPlayerSubsystem>> Players;

static FAutoConsoleCommandWithOutputDevice InspectControllers{
	TEXT("SonyPad.Devices"), TEXT("Describe Sony controller capabilities, UE pairing and active input."),
	FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Ar)
	{
		if (const auto Current = Input.Pin())
		{
			Current->Describe(Ar);
		}
		else
		{
			Ar.Log(TEXT("Sony Gamepad input inactive. Check the GameInput preferred API, Win64 target and application input mode."));
		}
	})};

void SetBackend(IBackend* NewBackend)
{
#if WITH_EDITOR
	Diagnostics().Suspend();
#endif
	if (const auto Current = Input.Pin())
	{
		Current->Reset();
	}
	Backend = NewBackend;
}

void FSequence::Press(int32 Button, double Now)
{
	if (Count == 3 || Button != Count || (Count && Now - Times[Count - 1] > 3.0))
	{
		Count = 0;
	}
	if (Button == Count)
	{
		Times[Count++] = Now;
	}
}

bool FSequence::Matches(const FSequence& Other) const
{
	if (Count != 3 || Other.Count != 3)
	{
		return false;
	}
	for (int32 I = 0; I < 3; ++I)
	{
		if (FMath::Abs(Times[I] - Other.Times[I]) > 0.15)
		{
			return false;
		}
	}
	return true;
}

// Installed only for a pairing challenge. Never consumes or forwards gameplay events.
class FPairObserver final : public IInputProcessor
{
public:
	TMap<FInputDeviceId, FSequence> Sequences;

	virtual void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		const FKey Key = Event.GetKey();
		const int32 Code = Key == EKeys::Gamepad_FaceButton_Left ? 0 : Key == EKeys::Gamepad_FaceButton_Top ? 1 :
			Key == EKeys::Gamepad_FaceButton_Right ? 2 : INDEX_NONE;
		if (Code >= 0 && !Event.IsRepeat() && Event.GetInputDeviceId().IsValid())
		{
			Sequences.FindOrAdd(Event.GetInputDeviceId()).Press(Code, FPlatformTime::Seconds());
		}
		return false;
	}
};

void FConnection::ReleaseSelection(FGenericApplicationMessageHandler& Handler)
{
	Effects.Stop(*Pad);
	if (bSending)
	{
		if (bOwnDevice)
		{
			SetMotors({});
			Motors = {};
		}
		FValues{}.Send(Handler, User, Device, Sent);
		Sent = {};
		Input.Reset();
	}
}

void FConnection::Release(FGenericApplicationMessageHandler& Handler)
{
	ReleaseSelection(Handler);
	if (bSending)
	{
		bSending = false;
		ActivePlayer.Reset();
		if (bOwnDevice)
		{
			Gamepad.Release(Handler, User, Device);
		}
		Pad->Flush();
	}
}

void FConnection::Unpair(FGenericApplicationMessageHandler& Handler)
{
	Release(Handler);
	if (bOwnDevice)
	{
		bOwnDevice = false;
		(void)IPlatformInputDeviceMapper::Get().Internal_SetInputDeviceConnectionState(Device,
			EInputDeviceConnectionState::Disconnected);
		FInputDeviceRegistry::RemoveDevice(Device);
	}
	Device = INPUTDEVICEID_NONE;
	User = PLATFORMUSERID_NONE;
	Handle = {};
	bSelected = false;
	bExplicitSelection = false;
	Sequence = {};
}

void FConnection::Bind(FInputDeviceId Id, FPlatformUserId PlatformUser)
{
	static int64 NextGeneration = 0;
	// Transient input resets preserve filters, but a new handle gets its own defaults.
	Input = {};
	Device = Id;
	User = PlatformUser;
	Handle.DeviceId = Id.GetId();
	Handle.Generation = ++NextGeneration;
}

FInputDeviceId FConnection::UniqueDevice(const TMap<FInputDeviceId, FName>& Labels, TConstArrayView<FConnection> All) const
{
	if (Pad->bHidGamepad || Device.IsValid() || !Pad->bSpecificLabel)
	{
		return INPUTDEVICEID_NONE;
	}
	FInputDeviceId Candidate;
	for (const auto& Pair : Labels)
	{
		if (Pair.Value == Pad->HardwareLabel)
		{
			if (Candidate.IsValid())
			{
				return INPUTDEVICEID_NONE;
			}
			Candidate = Pair.Key;
		}
	}
	if (!Candidate.IsValid() || All.ContainsByPredicate([&](const FConnection& Other)
		{ return &Other != this && ((!Other.Pad->bHidGamepad && Other.Pad->HardwareLabel == Pad->HardwareLabel) ||
			Other.Device == Candidate); }))
	{
		return INPUTDEVICEID_NONE;
	}
	return Candidate;
}

void FConnection::UpdateSelection(TConstArrayView<FConnection> All, FGenericApplicationMessageHandler& Handler)
{
	if (!User.IsValid() || bExplicitSelection)
	{
		return;
	}
	const bool bOnlyPad = !All.ContainsByPredicate([&](const FConnection& Other)
		{ return &Other != this && Other.User == User; });
	if (bSelected && !bOnlyPad)
	{
		// Selection changes affect Sony features and feedback. Keep held controls down.
		ReleaseSelection(Handler);
	}
	bSelected = bOnlyPad;
}

FSonyPadCapabilities FConnection::Capabilities() const
{
	Pad->UpdateCapabilities();
	FSonyPadCapabilities Result = Pad->Caps;
	Result.Handle = Handle;
	Result.bSelected = bSelected;
	Result.bGyroscope &= Input.bGyroReady;
	Result.bAccelerometer &= Input.bAccelReady;
	return Result;
}

FInput::FInput(const TSharedRef<FGenericApplicationMessageHandler>& InHandler) : Handler{InHandler}
{
	if (FSlateApplication::IsInitialized())
	{
		ActivationHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddRaw(this, &FInput::OnActivation);
	}
}

FInput::~FInput()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(ActivationHandle);
	}
	Reset();
}

void FInput::OnActivation(bool bActive)
{
	if (!bActive)
	{
		Suspend();
	}
}

void FInput::SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InHandler)
{
	Suspend();
	Handler = InHandler;
}

void FInput::Suspend()
{
#if WITH_EDITOR
	Diagnostics().Suspend();
#endif
	CancelPairing();
	for (FConnection& Connection : Connections)
	{
		Connection.Release(*Handler);
	}
}

void FInput::Reset()
{
	Suspend();
	for (FConnection& Connection : Connections)
	{
		Connection.Unpair(*Handler);
	}
	Connections.Reset();
}

void FInput::ReleasePlayer(const USonyGamepadLocalPlayerSubsystem& Player)
{
	if (PairingPlayer.Get() == &Player)
	{
		CancelPairing();
	}
	for (FConnection& Connection : Connections)
	{
		if (Connection.User == Player.GetLocalPlayer()->GetPlatformUserId())
		{
			Connection.Release(*Handler);
			Connection.bSelected = false;
			Connection.bExplicitSelection = false;
		}
	}
}

UEnhancedPlayerInput* FInput::FindPlayer(FPlatformUserId User, const USonyGamepadLocalPlayerSubsystem* Requester) const
{
	if (!User.IsValid() || !FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsActive())
	{
		return nullptr;
	}

	UEnhancedPlayerInput* Match = nullptr;
	for (const auto& Weak : Players)
	{
		const auto* Player = Weak.Get();
		ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
		if (!Local || Local->GetPlatformUserId() != User || !Local->ViewportClient)
		{
			continue;
		}
		const FViewport* Viewport = Local->ViewportClient->Viewport;
		if (!Viewport || (!Viewport->HasFocus() && !Viewport->HasMouseCapture()))
		{
			continue;
		}
		const auto* Enhanced = Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
		const auto* Controller = Local->GetPlayerController(Local->GetWorld());
		if (!Controller || !Controller->PlayerInput)
		{
			continue;
		}
		if (!Enhanced || !Enhanced->GetPlayerInput() || !Controller->InputComponent ||
			!Controller->InputComponent->IsA<UEnhancedInputComponent>())
		{
			static bool bWarned = false;
			if (!bWarned)
			{
				UE_LOGFMT(LogSonyPadInput, Warning, "Sony gamepad keys require Enhanced Player Input and an Enhanced Input Component.");
				bWarned = true;
			}
			continue;
		}
		if (Match || (Requester && Requester != Player))
		{
			return nullptr;
		}
		Match = Enhanced->GetPlayerInput();
	}
	return Match;
}

void FInput::Reconcile()
{
	IPlatformInputDeviceMapper& Mapper = IPlatformInputDeviceMapper::Get();
	TArray<FInputDeviceId> Ids;
	Mapper.GetAllConnectedInputDevices(Ids);
	TMap<FInputDeviceId, FName> Labels;
	for (const FInputDeviceId Id : Ids)
	{
		const auto Descriptor = FInputDeviceRegistry::FindDescriptor(Id);
		if (Descriptor && Descriptor->InputDeviceName == Backend->GetDeviceClass() && Mapper.GetUserForInputDevice(Id).IsValid())
		{
			Labels.Add(Id, Descriptor->HardwareDeviceIdentifier);
		}
	}
	for (int32 I = Connections.Num() - 1; I >= 0; --I)
	{
		FConnection& Connection = Connections[I];
		if (!Backend->Controllers.Contains(Connection.Pad) || (Connection.Pad->bHidGamepad && Players.IsEmpty()))
		{
			CancelPairing();
			Connection.Unpair(*Handler);
			Connections.RemoveAtSwap(I);
			continue;
		}
		if (Connection.bOwnDevice)
		{
			const FPlatformUserId CurrentUser = Mapper.GetUserForInputDevice(Connection.Device);
			if (CurrentUser != Connection.User)
			{
				CancelPairing();
				Connection.Release(*Handler);
				Connection.bSelected = Connection.bExplicitSelection = false;
				Connection.Bind(Connection.Device, CurrentUser);
			}
			continue;
		}
		if (Connection.Device.IsValid() && (!Labels.Contains(Connection.Device) ||
			Labels.FindRef(Connection.Device) != Connection.Pad->HardwareLabel ||
			Mapper.GetUserForInputDevice(Connection.Device) != Connection.User))
		{
			CancelPairing();
			Connection.Unpair(*Handler);
		}
	}
	for (const auto& Pad : Backend->Controllers)
	{
		if (Pad->bHidGamepad && Players.IsEmpty())
		{
			continue;
		}
		if (!Connections.ContainsByPredicate([&](const FConnection& Item) { return Item.Pad == Pad; }))
		{
			Connections.AddDefaulted_GetRef().Pad = Pad;
		}
	}
	for (FConnection& Connection : Connections)
	{
		if (Connection.Pad->bHidGamepad)
		{
			Connection.Pad->UpdateCapabilities();
			Connection.BindHid();
			continue;
		}
		const FInputDeviceId Candidate = Connection.UniqueDevice(Labels, Connections);
		if (Candidate.IsValid())
		{
			Connection.Bind(Candidate, Mapper.GetUserForInputDevice(Candidate));
		}
	}
	for (FConnection& Connection : Connections)
	{
		Connection.UpdateSelection(Connections, *Handler);
	}
}

ESonyPadResult FInput::BeginPairing(USonyGamepadLocalPlayerSubsystem& Player)
{
	if (Observer)
	{
		return ESonyPadResult::Busy;
	}
	if (!Backend || !FindPlayer(Player.GetLocalPlayer()->GetPlatformUserId(), &Player) || Connections.IsEmpty())
	{
		return ESonyPadResult::Unpaired;
	}
	Observer = MakeShared<FPairObserver>();
	if (!FSlateApplication::Get().RegisterInputPreProcessor(Observer, 0))
	{
		Observer.Reset();
		return ESonyPadResult::DeviceError;
	}
	PairingPlayer = &Player;
	PairingTimeout = FPlatformTime::Seconds() + 10;
	FinishAt = 0;
	for (FConnection& Connection : Connections)
	{
		Connection.Sequence = {};
	}
	return ESonyPadResult::Pending;
}

void FInput::CancelPairing()
{
	if (Observer && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(Observer);
	}
	Observer.Reset();
	PairingPlayer.Reset();
}

void FInput::UpdatePairing(double Now)
{
	if (!Observer)
	{
		return;
	}
	if (!PairingPlayer.IsValid() || Now > PairingTimeout)
	{
		CancelPairing();
		return;
	}
	const FPlatformUserId User = PairingPlayer->GetLocalPlayer()->GetPlatformUserId();
	if (!FindPlayer(User, PairingPlayer.Get()))
	{
		CancelPairing();
		return;
	}
	if (!FinishAt)
	{
		for (const auto& Pair : Observer->Sequences)
		{
			if (Pair.Value.Count == 3)
			{
				FinishAt = Now + 0.2;
				break;
			}
		}
		return;
	}
	if (Now < FinishAt)
	{
		return;
	}
	FInputDeviceId Candidate;
	FConnection* Match = nullptr;
	int32 Matches = 0;
	for (const auto& Pair : Observer->Sequences)
	{
		for (FConnection& Connection : Connections)
		{
			if (Connection.bOwnDevice ? (Connection.Device == Pair.Key && Pair.Value.Count == 3) :
				Connection.Sequence.Matches(Pair.Value))
			{
				Match = &Connection;
				Candidate = Pair.Key;
				++Matches;
			}
		}
	}
	if (Matches != 1 || !Candidate.IsValid())
	{
		UE_LOGFMT(LogSonyPadInput, Display, "No unique Sony controller pairing. Retry one controller at a time.");
		CancelPairing();
		return;
	}
	const auto Descriptor = FInputDeviceRegistry::FindDescriptor(Candidate);
	if (Descriptor && (Match->bOwnDevice ? Match->Device == Candidate : Descriptor->InputDeviceName == Backend->GetDeviceClass()) &&
		Descriptor->HardwareDeviceIdentifier == Match->Pad->HardwareLabel &&
		IPlatformInputDeviceMapper::Get().GetUserForInputDevice(Candidate) == User &&
		(!Match->Device.IsValid() || Match->Device == Candidate) &&
		!Connections.ContainsByPredicate([&](const FConnection& Other) { return &Other != Match && Other.Device == Candidate; }))
	{
		if (!Match->Device.IsValid())
		{
			Match->Bind(Candidate, User);
		}
		Select(*Match);
		UE_LOGFMT(LogSonyPadInput, Display, "Paired Sony controller with UE device {Id}", Candidate.GetId());
	}
	else
	{
		UE_LOGFMT(LogSonyPadInput, Display, "No unique Sony controller pairing. Retry one controller at a time.");
	}
	CancelPairing();
}

void FInput::Select(FConnection& Connection)
{
	for (FConnection& Other : Connections)
	{
		if (Other.User == Connection.User && &Other != &Connection && Other.bSelected)
		{
			Other.ReleaseSelection(*Handler);
			Other.bSelected = false;
			Other.bExplicitSelection = false;
		}
	}
	Connection.bSelected = true;
	Connection.bExplicitSelection = true;
}

FSonyPadHandle FInput::SelectedHandle(FPlatformUserId User) const
{
	FSonyPadHandle Result;
	for (const FConnection& Connection : Connections)
	{
		if (Connection.bSelected && Connection.User == User && User.IsValid())
		{
			if (Result.Generation > 0)
			{
				return {};
			}
			Result = Connection.Handle;
		}
	}
	return Result;
}

ESonyPadResult FInput::Resolve(const USonyGamepadLocalPlayerSubsystem& Player, FSonyPadHandle Handle,
	FConnection*& Out, bool bRequireSelection)
{
	Out = nullptr;
	if (!Backend || Handle.Generation <= 0)
	{
		return ESonyPadResult::Unpaired;
	}
	for (FConnection& Connection : Connections)
	{
		if (Connection.Handle == Handle)
		{
			if (Connection.User != Player.GetLocalPlayer()->GetPlatformUserId() ||
				IPlatformInputDeviceMapper::Get().GetUserForInputDevice(Connection.Device) != Connection.User ||
				!FindPlayer(Connection.User, &Player) ||
				(bRequireSelection && (!Connection.bSelected || !Connection.bSending)))
			{
				return ESonyPadResult::Unpaired;
			}
			Out = &Connection;
			return ESonyPadResult::Success;
		}
	}
	return ESonyPadResult::StaleHandle;
}

void FInput::SendControllerEvents()
{
	if (!Backend)
	{
		return;
	}
#if WITH_EDITOR
	Backend->bHasPlayers = !Players.IsEmpty();
	if (Backend->bInspecting && !Players.IsEmpty())
	{
		Diagnostics().Suspend();
	}
#endif
	Backend->Update();
	if (!Backend->bGameplayEnabled)
	{
		CancelPairing();
		for (FConnection& Connection : Connections)
		{
			Connection.Unpair(*Handler);
		}
		Connections.Reset();
		return;
	}
	Reconcile();
	const double Now = FPlatformTime::Seconds();
	for (FConnection& Connection : Connections)
	{
		// Ordinary controls, like stock Windows gamepads, work before selecting a pad for Sony effects.
		auto* Target = (Connection.bSelected || Connection.bOwnDevice) ? FindPlayer(Connection.User) : nullptr;
		if (Connection.bSending && Connection.ActivePlayer.Get() != Target)
		{
			Connection.Release(*Handler);
		}
		const bool bSend = Target != nullptr;
		if (!bSend)
		{
			Connection.Release(*Handler);
			if (!Observer)
			{
				continue;
			}
		}
		// Release the previous player before dispatching any trigger cue due this frame.
		if (bSend) { Connection.Effects.Expire(*Connection.Pad, Now); }
		if (bSend && !Connection.bSending)
		{
			Connection.Pad->Flush();
			Connection.bSending = true;
			Connection.ActivePlayer = Target;
		}
		Samples.Reset();
		Controls.Reset();
		Connection.Pad->Read(Samples, Observer.IsValid(), bSend && Connection.bOwnDevice ? &Controls : nullptr);
		if (bSend && Connection.bOwnDevice)
		{
			Connection.Gamepad.Dispatch(Controls, Now, *Handler, Connection.User, Connection.Device);
			if (!Connection.Pad->bHidReady)
			{
				Connection.Motors = {};
			}
		}
		if (Observer)
		{
			for (const FSample& Sample : Samples)
			{
				if (Sample.Type == ESample::PairingPress)
				{
					Connection.Sequence.Press(Sample.Count, Now);
				}
				else if (Sample.Type == ESample::Discontinuity)
				{
					Connection.Sequence = {};
				}
			}
		}
		if (bSend && Connection.bSelected)
		{
			Connection.Input.SetTouchResolution(Connection.Pad->Caps.TouchPadResolution);
			Connection.Input.Dispatch(Samples, Now, *Target, *Handler, Connection.User, Connection.Device, Connection.Sent);
		}
	}
	UpdatePairing(Now);
}

void FInput::Describe(FOutputDevice& Ar) const
{
	Ar.Log(Backend ? Backend->Describe() : FString{TEXT("Sony Gamepad provider unavailable")});
	for (const FConnection& Connection : Connections)
	{
		Ar.Logf(TEXT("%s | UE=%d user=%d selected=%d active=%d gyroLive=%d accelLive=%d"),
			*Connection.Pad->Describe(), Connection.Device.GetId(), Connection.User.GetInternalId(),
			Connection.bSelected, Connection.bSending, Connection.Input.bGyroReady, Connection.Input.bAccelReady);
	}
}

bool FInput::Exec(UWorld*, const TCHAR* Cmd, FOutputDevice& Ar)
{
	if (FParse::Command(&Cmd, TEXT("SonyPad.Devices")))
	{
		Describe(Ar);
		return true;
	}
	return false;
}
}
