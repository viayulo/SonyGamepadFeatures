#pragma once

#include "SonyPadState.h"
#include "Containers/Map.h"
#include "GenericPlatform/IInputInterface.h"
#include "IInputDevice.h"
#include "Templates/SharedPointer.h"

class USonyGamepadLocalPlayerSubsystem;
class ULocalPlayer;

namespace SonyPad
{
class FPairObserver;

struct FSequence
{
	double Times[3]{};
	int32 Count = 0;

	void Press(int32 Button, double Now);
	[[nodiscard]] bool Matches(const FSequence& Other) const;
};

// Per-device, game-thread state. Preserve every digital edge and coalesce axes per UE tick.
struct FGamepadState
{
	void Dispatch(TConstArrayView<FStandardControls> Frames, double Now, FGenericApplicationMessageHandler& Handler,
		FPlatformUserId User, FInputDeviceId Device);
	void Release(FGenericApplicationMessageHandler& Handler, FPlatformUserId User, FInputDeviceId Device);

private:
	uint32 Held = 0;
	double RepeatAt[24]{};
	float Axes[6]{};
};

struct FConnection
{
	TSharedPtr<IController> Pad;
	FInputDeviceId Device;
	FPlatformUserId User;
	FSonyPadHandle Handle;
	FState Input;
	FValues Sent;
	FEffects Effects;
	FGamepadState Gamepad;
	FForceFeedbackValues Motors;
	bool bOwnDevice = false;
	FSequence Sequence;
	bool bSending = false;
	bool bSelected = false;
	bool bExplicitSelection = false;
	TWeakObjectPtr<UEnhancedPlayerInput> ActivePlayer;

	void ReleaseSelection(FGenericApplicationMessageHandler& Handler);
	void Release(FGenericApplicationMessageHandler& Handler);
	void Unpair(FGenericApplicationMessageHandler& Handler);
	void Bind(FInputDeviceId Id, FPlatformUserId PlatformUser);
	void BindHid();
	void SetMotors(const FForceFeedbackValues& Values);
	[[nodiscard]] FInputDeviceId UniqueDevice(const TMap<FInputDeviceId, FName>& Labels,
		TConstArrayView<FConnection> All) const;
	void UpdateSelection(TConstArrayView<FConnection> All, FGenericApplicationMessageHandler& Handler);
	[[nodiscard]] FSonyPadCapabilities Capabilities() const;
};

class FInput final : public IInputDevice
{
public:
	explicit FInput(const TSharedRef<FGenericApplicationMessageHandler>& InHandler);
	virtual ~FInput() override;
	virtual void Tick(float) override {}
	virtual void SendControllerEvents() override;
	virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InHandler) override;
	[[nodiscard]] virtual bool Exec(UWorld*, const TCHAR* Cmd, FOutputDevice& Ar) override;
	virtual void SetChannelValue(int32 ControllerId, FForceFeedbackChannelType Type, float Value) override;
	virtual void SetChannelValues(int32 ControllerId, const FForceFeedbackValues& Values) override;
	[[nodiscard]] virtual bool SupportsForceFeedback(int32 ControllerId) override;
	[[nodiscard]] virtual bool IsGamepadAttached() const override;

	void Reset();
	void Suspend();
	void ReleasePlayer(const USonyGamepadLocalPlayerSubsystem& Player);
	[[nodiscard]] ESonyPadResult BeginPairing(USonyGamepadLocalPlayerSubsystem& Player);
	void CancelPairing();
	void Select(FConnection& Connection);
	[[nodiscard]] FSonyPadHandle SelectedHandle(FPlatformUserId User) const;
	[[nodiscard]] ESonyPadResult Resolve(const USonyGamepadLocalPlayerSubsystem& Player, FSonyPadHandle Handle,
		FConnection*& Out, bool bRequireSelection = true);
	void Describe(FOutputDevice& Ar) const;
	TArray<FConnection> Connections;
	TWeakObjectPtr<USonyGamepadLocalPlayerSubsystem> PairingPlayer;

private:
	[[nodiscard]] FConnection* FeedbackTarget(int32 ControllerId);
	void Reconcile();
	void UpdatePairing(double Now);
	void OnActivation(bool bActive);
	[[nodiscard]] UEnhancedPlayerInput* FindPlayer(FPlatformUserId User,
		const USonyGamepadLocalPlayerSubsystem* Requester = nullptr) const;

	TSharedRef<FGenericApplicationMessageHandler> Handler;
	TSharedPtr<FPairObserver> Observer;
	TArray<FSample> Samples;
	TArray<FStandardControls> Controls;
	double PairingTimeout = 0;
	double FinishAt = 0;
	FDelegateHandle ActivationHandle;
};

extern IBackend* Backend;
extern TWeakPtr<FInput> Input;
extern TArray<TWeakObjectPtr<USonyGamepadLocalPlayerSubsystem>> Players;
}
