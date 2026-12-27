#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "SonyGamepadTypes.h"

struct FSonyPadHapticSettings;

namespace SonyPad
{
enum class EWaveTarget : uint8 { Grips, Speaker, Pair };

namespace WaveImport
{
inline constexpr int32 MaxBytes = 64 * 1024 * 1024;

struct FRange
{
	float StartSeconds = 0.f;
	float LengthSeconds = 0.f; // Zero keeps everything after StartSeconds.
};

[[nodiscard]] bool ReadWave(const FString& Path, TArray<uint8>& File, FString& Message);

// Either member selects the pair. Publish both tracks together only after both files pass validation.
[[nodiscard]] bool LoadPair(const FString& Path, FSonyPadHapticSettings& Settings, FString& Message, FRange Range = {});

// 48 kHz stereo for grips, mono for the speaker. Leave the existing track untouched on any error.
[[nodiscard]] bool Decode(TConstArrayView<uint8> File, EWaveTarget Target, TArray<float>& Track,
	FSonyPadWaveLoop& Loop, FString& Message, FRange Range = {});

[[nodiscard]] FString LoopDescription(FSonyPadWaveLoop Loop);
}
}
