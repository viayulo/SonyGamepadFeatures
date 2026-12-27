#pragma once

#include "Misc/Optional.h"
#include "SonyPadGripMixer.h"
#include "Templates/SharedPointer.h"

class USonyPadHapticMix;
struct FSonyPadHapticSettings;

namespace SonyPad
{
// Finish synthesis and voice allocation before touching any device output.
struct FPreparedMix
{
	TSharedRef<FGripMixer> Grips = MakeShared<FGripMixer>();
	FSonyPadHapticMixHandle Handle;

	[[nodiscard]] ESonyPadResult AddSource(UObject* Owner, const FSonyPadHapticSettings& Source,
		FGripLayerParams Params, int32 Index);
	[[nodiscard]] ESonyPadResult AddRows(UObject* Owner, const USonyPadHapticMix& Mix, FGripLayerParams Params,
		TOptional<int32> BlockedPriority = {});
};
}
