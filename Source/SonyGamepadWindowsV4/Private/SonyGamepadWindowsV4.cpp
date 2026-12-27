#include "SonyGameInputBridge.h"

#include "Modules/ModuleManager.h"

#if WITH_SONY_GAMEINPUT_V4
#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <windef.h>
#include "Microsoft/COMPointer.h"
#include <GameInput.h>
#include <DualSenseHelper.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

static_assert(GAMEINPUT_API_VERSION == 4);
#include "SonyNativeInput.inl"
#endif

namespace SonyPad
{
TUniquePtr<INativeInput> TryGameInputV4(IUnknown* Shared, EV4Result& Result, int32& Error)
{
#if WITH_SONY_GAMEINPUT_V4
	TComPtr<GameInput::v4::IGameInput> Interface;
	Error = Interface.FromQueryInterface(__uuidof(GameInput::v4::IGameInput), Shared);
	if (FAILED(Error))
	{
		Result = Error == E_NOINTERFACE ? EV4Result::OlderRuntime : EV4Result::Error;
		return nullptr;
	}
	auto Provider = MakeUnique<V4::FNativeInput>(Interface.Get());
	Error = Provider->Start();
	if (FAILED(Error))
	{
		Result = EV4Result::Error;
		return nullptr;
	}
	Result = EV4Result::Ready;
	return Provider;
#else
	Error = 0;
	Result = EV4Result::NotBuilt;
	return nullptr;
#endif
}
}

IMPLEMENT_MODULE(FDefaultModuleImpl, SonyGamepadWindowsV4)

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace SonyPad::Tests
{
#if WITH_SONY_GAMEINPUT_V4
class FV3Only final : public IUnknown
{
public:
	virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** Out) override
	{
		*Out = nullptr;
		return E_NOINTERFACE;
	}
	virtual ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
	virtual ULONG STDMETHODCALLTYPE Release() override { return 1; }
};
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersionTest, "SonyGamepadFeatures.Windows.VersionFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FVersionTest::RunTest(const FString&)
{
	EV4Result Result{};
	int32 Error = 0;
#if WITH_SONY_GAMEINPUT_V4
	FV3Only OlderRuntime;
	const auto Provider = TryGameInputV4(&OlderRuntime, Result, Error);
	TestTrue(TEXT("Older runtime distinguished from missing build support"),
		!Provider && Result == EV4Result::OlderRuntime && Error == E_NOINTERFACE);
#else
	const auto Provider = TryGameInputV4(nullptr, Result, Error);
	TestTrue(TEXT("Compatibility build requires no v4 API"), !Provider && Result == EV4Result::NotBuilt);
#endif
	FHapticRoute Route{TEXT("Fixture"), 4, 2, 2};
	TestFalse(TEXT("Overlapping channels rejected"), Route.Valid());
	Route.Right = 4;
	TestFalse(TEXT("Out-of-range channel rejected"), Route.Valid());
	Route.Right = 3;
	TestTrue(TEXT("Distinct channels"), Route.Valid());
	return true;
}
}
#endif
