#pragma once

#include "SonyPadHapticEffect.h"
#include "SonyPadPlots.h"
#include "SonyPadWaveImport.h"
#include "UObject/StrongObjectPtr.h"

namespace SonyPad
{
// All editing happens here until an explicit Save. Keep the chosen asset alive across editor GC.
struct FHapticDraft
{
	FSonyPadHapticSettings Settings;
	TArray<float> Samples;
	TArray<float> Mono;
	FGripPlot Plot;
	FString Message;

	[[nodiscard]] USonyPadHapticEffect* GetAsset() const;
	[[nodiscard]] bool HasEdits() const { return Settings != Original; }
	[[nodiscard]] bool HasConflict() const;
	void Load(USonyPadHapticEffect* Effect);
	[[nodiscard]] bool ImportWave(EWaveTarget Target, TConstArrayView<uint8> File, const FString& FileName,
		WaveImport::FRange Range = {});
	[[nodiscard]] bool ImportPair(const FString& Path, WaveImport::FRange Range = {});
	void ClearWave(EWaveTarget Target);
	void Rebuild();
	[[nodiscard]] bool ApplyChanges();
	void Save(bool bSaveAs);

private:
	TStrongObjectPtr<USonyPadHapticEffect> Asset;
	FSonyPadHapticSettings Original;
};
}
