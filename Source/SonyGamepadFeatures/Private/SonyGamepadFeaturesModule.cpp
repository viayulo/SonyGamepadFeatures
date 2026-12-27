#include "SonyPadInput.h"

#include "CoreGlobals.h"
#include "Features/IModularFeatures.h"
#include "IInputDeviceModule.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"

class FSonyGamepadFeaturesModule final : public IInputDeviceModule
{
public:
	virtual void StartupModule() override
	{
		SonyPad::RegisterKeys();
#if PLATFORM_WINDOWS && !UE_SERVER
		if (!IsRunningCommandlet() && FApp::CanEverRender() && (!FApp::IsUnattended() || FApp::AllowUnattendedInput()))
		{
			IInputDeviceModule::StartupModule();
			bRegistered = true;
		}
#endif
	}

	virtual void ShutdownModule() override
	{
		if (bRegistered)
		{
			SonyPad::SetBackend(nullptr);
			IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
		}
	}

	[[nodiscard]] virtual TSharedPtr<IInputDevice> CreateInputDevice(const TSharedRef<FGenericApplicationMessageHandler>& Handler) override
	{
		if (SonyPad::Input.IsValid())
		{
			return nullptr;
		}
		const auto Device = MakeShared<SonyPad::FInput>(Handler);
		SonyPad::Input = Device;
		return Device;
	}

protected:
	[[nodiscard]] virtual const TCHAR* GetPreferredDeviceAPIString() const override { return TEXT("GameInput"); }

private:
	bool bRegistered = false;
};

IMPLEMENT_MODULE(FSonyGamepadFeaturesModule, SonyGamepadFeatures)
