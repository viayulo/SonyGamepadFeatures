#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class FText;
class UClass;
class UDataAsset;

namespace SonyPad::HapticAssets
{
inline constexpr TCHAR DefaultHapticEffectName[]{TEXT("SHE_New")};
inline constexpr TCHAR DefaultHapticMixName[]{TEXT("SHM_New")};
inline constexpr TCHAR DefaultTriggerEffectName[]{TEXT("STE_New")};
inline constexpr TCHAR DefaultFeedbackName[]{TEXT("SF_New")};

[[nodiscard]] UDataAsset* Create(UClass* Type, const UDataAsset* Current, const FText& Title,
	const TCHAR* DefaultName, FString& Message);
void Save(UDataAsset& Asset, FString& Message);
}
