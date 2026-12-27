#pragma once

#include "SonyPadBackend.h"
#include "Templates/UniquePtr.h"

struct IUnknown;

namespace SonyPad
{
struct FHapticRoute
{
	FString Endpoint;
	int32 Channels = 0;
	int32 Left = INDEX_NONE;
	int32 Right = INDEX_NONE;

	[[nodiscard]] bool Valid() const
	{
		return !Endpoint.IsEmpty() && Channels >= 2 && Channels <= 8 &&
			Left >= 0 && Left < Channels && Right >= 0 && Right < Channels && Left != Right;
	}
};

struct IEndpoint
{
	virtual ~IEndpoint() = default;
	uint16 Product = 0;
	bool bGamepad = false;
	bool bGyro = false;
	bool bAccel = false;
	bool bLight = false;
	bool bTriggerReport = false;
	int32 ClickIndex = INDEX_NONE;
	int32 Contacts = 0;
	int32 SurfaceWidth = 0;
	int32 SurfaceHeight = 0;
	uint32 Kinds = 0;
	uint32 LightingGroups = 0;
	FString Reports;
	FString DeviceId;
	FString Root;
	FString Container;
	FString Path;
	FHapticRoute Haptic;
	uint32 Discontinuities = 0;
#if WITH_EDITOR
	bool bRumble = false;
	[[nodiscard]] virtual FStandardControls PreviewControls() const = 0;
	virtual void PreviewRumble(float Low, float High) = 0;
#endif

	[[nodiscard]] virtual IUnknown* Identity() const = 0;
	virtual void Flush() = 0;
	virtual void Read(TArray<FSample>& Samples, bool bPairing, bool bMotion, bool bTouch, bool bClick) = 0;
	[[nodiscard]] virtual bool Light(const FColor* Color) = 0;
	[[nodiscard]] virtual bool Trigger(bool bLeft, const FSonyPadTriggerEffect& Effect) = 0;
	[[nodiscard]] virtual bool TriggerPair(const FSonyPadTriggerEffect& Left, const FSonyPadTriggerEffect& Right) = 0;
};

struct INativeInput
{
	virtual ~INativeInput() = default;
	TArray<TSharedPtr<IEndpoint>> Endpoints;
	[[nodiscard]] virtual bool PollChanges() = 0;
	[[nodiscard]] virtual int32 Version() const = 0;
};

enum class EV4Result : uint8 { Ready, NotBuilt, OlderRuntime, Error };
[[nodiscard]] SONYGAMEPADWINDOWSV4_API TUniquePtr<INativeInput> TryGameInputV4(IUnknown* Shared, EV4Result& Result, int32& Error);
}
