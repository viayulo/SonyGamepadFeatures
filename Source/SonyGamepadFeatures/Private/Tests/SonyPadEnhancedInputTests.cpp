#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadState.h"
#include "SonyPadInput.h"

#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystemInterface.h"
#include "EnhancedPlayerInput.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformTime.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/UObjectGlobals.h"

namespace SonyPad::Tests
{
// Exercise UE's actual mapping rebuild and action evaluation with transient fixtures.
struct FTestHost final : IEnhancedInputSubsystemInterface, FGenericApplicationMessageHandler
{
	UEnhancedPlayerInput* Player = nullptr;
	TMap<TObjectPtr<const UInputAction>, FInjectedInput> UnusedInputs;
	int32 Events = 0;
	int32 Down = 0;
	int32 Up = 0;
	float LeftX = 0.f;
	float RightTrigger = 0.f;

	virtual UEnhancedPlayerInput* GetPlayerInput() const override { return Player; }
	virtual TMap<TObjectPtr<const UInputAction>, FInjectedInput>& GetContinuouslyInjectedInputs() override
	{
		return UnusedInputs;
	}

	bool Deliver(FName Name, FInputDeviceId Device, EInputEvent Event, float Value)
	{
		++Events;
		return Player->InputKey(FInputKeyEventArgs{nullptr, Device, FKey{Name}, Event, Value, false, FPlatformTime::Cycles64()});
	}

	virtual bool OnControllerAnalog(FName Key, FPlatformUserId, FInputDeviceId Device, float Value) override
	{
		if (Key == FGamepadKeyNames::LeftAnalogX)
		{
			LeftX = Value;
		}
		if (Key == FGamepadKeyNames::RightTriggerAnalog)
		{
			RightTrigger = Value;
		}
		return Deliver(Key, Device, IE_Axis, Value);
	}
	virtual bool OnControllerButtonPressed(FName Key, FPlatformUserId, FInputDeviceId Device, bool) override
	{
		++Down;
		return Deliver(Key, Device, IE_Pressed, 1.f);
	}
	virtual bool OnControllerButtonReleased(FName Key, FPlatformUserId, FInputDeviceId Device, bool) override
	{
		++Up;
		return Deliver(Key, Device, IE_Released, 0.f);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidMappingTest, "SonyGamepadFeatures.EnhancedInput.HidControls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHidMappingTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Transient gameplay world"), World))
	{
		return false;
	}
	FTestHost Host;
	Host.Player = NewObject<UEnhancedPlayerInput>(World);
	auto* Component = NewObject<UEnhancedInputComponent>(World);
	auto* Context = NewObject<UInputMappingContext>();
	auto* Jump = NewObject<UInputAction>();
	auto* Move = NewObject<UInputAction>();
	auto* Aim = NewObject<UInputAction>();
	Move->ValueType = Aim->ValueType = EInputActionValueType::Axis1D;
	Context->MapKey(Jump, EKeys::Gamepad_FaceButton_Bottom);
	// Pin the dead zone so the expected action value is independent of input.GlobalAxisConfigMode.
	auto* DeadZone = NewObject<UInputModifierDeadZone>(Context);
	DeadZone->Type = EDeadZoneType::Axial;
	DeadZone->LowerThreshold = .25f;
	DeadZone->UpperThreshold = 1.f;
	Context->MapKey(Move, EKeys::Gamepad_LeftX).Modifiers.Add(DeadZone);
	Context->MapKey(Aim, EKeys::Gamepad_RightTriggerAxis);
	int32 Starts = 0;
	Component->BindActionValueLambda(Jump, ETriggerEvent::Started, [&Starts](const FInputActionValue&) { ++Starts; });
	Component->BindActionValue(Move);
	Component->BindActionValue(Aim);
	FModifyContextOptions Options;
	Options.bForceImmediately = true;
	Host.AddMappingContext(Context, 0, Options);
	const auto User = FPlatformUserId::CreateFromInternalId(0);
	const auto Device = FInputDeviceId::CreateFromInternalId(0);
	FGamepadState State;
	const auto Evaluate = [&]() { Host.Player->ProcessInputStack({Component}, 1.f / 60.f, false); };
	const FStandardControls Held[]{FStandardControls{true, {.75, 0.}, {}, 0.f, .625f, 4}};
	State.Dispatch(Held, 1., Host, User, Device);
	Evaluate();
	TestTrue(TEXT("Standard gamepad button triggers existing mapping"), Starts == 1);
	TestEqual(TEXT("Raw stick"), Host.LeftX, .75f);
	TestEqual(TEXT("Raw trigger"), Host.RightTrigger, .625f);
	TestEqual(TEXT("Stick after the mapping's dead zone"), Component->GetBoundActionValue(Move).Get<float>(), 2.f / 3.f);
	TestEqual(TEXT("Mapped trigger"), Component->GetBoundActionValue(Aim).Get<float>(), .625f);
	State.Dispatch({}, 1.01, Host, User, Device);
	Evaluate();
	TestTrue(TEXT("Between reports there is no repeated press"), Starts == 1 && Host.Down == 3);
	TestEqual(TEXT("Held stick between reports"), Component->GetBoundActionValue(Move).Get<float>(), 2.f / 3.f);
	State.Release(Host, User, Device);
	Evaluate();
	TestTrue(TEXT("Release clears all actions"), Host.Up == 3 && Component->GetBoundActionValue(Move).Get<float>() == 0.f &&
		Component->GetBoundActionValue(Aim).Get<float>() == 0.f);
	const int32 Before = Host.Events;
	State.Release(Host, User, Device);
	TestEqual(TEXT("No repeated release"), Host.Events, Before);
	const FStandardControls Tap[]{FStandardControls{true, {}, {}, 0.f, 0.f, 4}, FStandardControls{true}};
	State.Dispatch(Tap, 1.02, Host, User, Device);
	TestTrue(TEXT("Press and lift between ticks"), Host.Down == 4 && Host.Up == 4);
	const FStandardControls Small[]{FStandardControls{true, {.1, 0.}, {}, 0.f, .08f}};
	State.Dispatch(Small, 1.03, Host, User, Device);
	Evaluate();
	TestTrue(TEXT("Small analog changes reach the game without a digital press"),
		Host.LeftX == .1f && Host.RightTrigger == .08f && Host.Down == 4);
	TestEqual(TEXT("The mapping filters small stick changes"), Component->GetBoundActionValue(Move).Get<float>(), 0.f);
	State.Release(Host, User, Device);
	Host.RemoveMappingContext(Context, Options);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHidPlayerTest, "SonyGamepadFeatures.Gameplay.HidPlayer",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FHidPlayerTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("SonyPadGamepadCheck")))
	{
		AddInfo(TEXT("Standalone HID check skipped. Use -SonyPadGamepadCheck with one HID-only gamepad."));
		return true;
	}
	if (!TestTrue(TEXT("Slate is running"), FSlateApplication::IsInitialized()))
	{
		return false;
	}
	auto& Slate = FSlateApplication::Get();
	const bool bOffscreen = FApp::IsUnattended() && FApp::AllowUnattendedInput() &&
		FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));
	const bool bActivate = bOffscreen && !Slate.IsActive();
	if (bActivate)
	{
		Slate.OnApplicationActivationChanged(true);
	}
	if (bOffscreen)
	{
		Slate.SetAllUserFocusToGameViewport();
	}
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, bActivate]()
	{
		const auto Device = Input.Pin();
		if (TestTrue(TEXT("One game input connection"), Device && Device->Connections.Num() == 1))
		{
			const auto& Connection = Device->Connections[0];
			AddInfo(Connection.Pad->Describe());
			TestTrue(TEXT("The game owns one live HID device"), Connection.bOwnDevice && Connection.Pad->bHidReady &&
				Connection.Device.IsValid() && Device->IsGamepadAttached());
			TestTrue(TEXT("A focused Enhanced Input player receives the gamepad"),
				Connection.bSending && Connection.bSelected && Connection.ActivePlayer.IsValid());
			int32 Controller = INDEX_NONE;
			TestTrue(TEXT("The player's force feedback reaches the pad"),
				IPlatformInputDeviceMapper::Get().RemapUserAndDeviceToControllerId(Connection.User, Controller, Connection.Device) &&
				Device->SupportsForceFeedback(Controller));
		}
		if (bActivate)
		{
			FSlateApplication::Get().OnApplicationActivationChanged(false);
		}
	}, 2.f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMappingTest, "SonyGamepadFeatures.EnhancedInput.MappingLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMappingTest::RunTest(const FString&)
{
	const FKey Contact{TEXT("SonyPad_Touch0Down")};
	const FKey X{TEXT("SonyPad_Touch0X")};
	const FKey Y{TEXT("SonyPad_Touch0Y")};
	TestTrue(TEXT("Contact key is digital"), Contact.IsValid() && Contact.IsGamepadKey() && !Contact.IsAnalog());
	TestTrue(TEXT("Coordinates have axis keys"), X.IsAxis1D() && Y.IsAxis1D());

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Transient world"), World))
	{
		return false;
	}
	FTestHost Host;
	Host.Player = NewObject<UEnhancedPlayerInput>(World);
	auto* Component = NewObject<UEnhancedInputComponent>(World);
	auto* Button = NewObject<UInputAction>();
	auto* Position = NewObject<UInputAction>();
	Position->ValueType = EInputActionValueType::Axis2D;
	Position->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
	auto* Context = NewObject<UInputMappingContext>();
	Context->MapKey(Button, Contact);
	Context->MapKey(Position, X);
	auto* Swizzle = NewObject<UInputModifierSwizzleAxis>(Context);
	Swizzle->Order = EInputAxisSwizzle::YXZ;
	Context->MapKey(Position, Y).Modifiers.Add(Swizzle);

	int32 Starts = 0;
	Component->BindActionValueLambda(Button, ETriggerEvent::Started, [&Starts](const FInputActionValue&) { ++Starts; });
	Component->BindActionValue(Position);
	FValues Previous;
	FState State;
	auto Tick = [&](int32 Count, FVector2D Point)
	{
		FSample Sample;
		Sample.Type = ESample::Touch;
		Sample.Count = Count;
		Sample.Contacts[0] = {11, Point};
		State.Dispatch(MakeArrayView(&Sample, 1), 1., *Host.Player, Host, FPlatformUserId::CreateFromInternalId(0),
			FInputDeviceId::CreateFromInternalId(0), Previous);
		Host.Player->ProcessInputStack({Component}, 1.f / 60.f, false);
	};

	Tick(1, {.1, .2});
	TestEqual(TEXT("No context, no transport events"), Host.Events, 0);
	Tick(0, {});
	FModifyContextOptions Options;
	Options.bForceImmediately = true;
	Host.AddMappingContext(Context, 37, Options);
	Tick(1, {0, 0});
	TestEqual(TEXT("Touch at origin fires the digital action"), Starts, 1);
	Tick(1, {.25, .75});
	TestEqual(TEXT("No repeated held press"), Host.Down, 1);
	TestTrue(TEXT("Enhanced Input assembles both axes"),
		Component->GetBoundActionValue(Position).Get<FVector2D>().Equals(FVector2D{.25, .75}, .0001));
	Host.RemoveMappingContext(Context, Options);
	Tick(1, {.9, .8});
	TestEqual(TEXT("Context removal releases the held key"), Host.Up, 1);
	const int32 AfterRemoval = Host.Events;
	Tick(0, {});
	TestEqual(TEXT("Unmapped channels remain neutral"), Host.Events, AfterRemoval);
	Host.AddMappingContext(Context, 2, Options);
	Tick(1, {.4, .6});
	Tick(0, {});
	TestEqual(TEXT("Context re-add does not duplicate actions"), Starts, 2);
	TestEqual(TEXT("Every press balanced"), Host.Up, 2);
	FSample ShortContact[2];
	ShortContact[0].Type = ShortContact[1].Type = ESample::Touch;
	ShortContact[0].Count = 1;
	State.Dispatch(ShortContact, 1., *Host.Player, Host, FPlatformUserId::CreateFromInternalId(0),
		FInputDeviceId::CreateFromInternalId(0), Previous);
	TestTrue(TEXT("Short touch edges in one frame"), Host.Down == 3 && Host.Up == 3);
	Host.RemoveMappingContext(Context, Options);
	World->DestroyWorld(false);
	return true;
}
}
#endif
