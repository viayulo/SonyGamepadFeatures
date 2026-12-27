#include "SonyPadHapticDraft.h"

#include "Internationalization/Text.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "SonyPadHapticAssetIO.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
USonyPadHapticEffect* FHapticDraft::GetAsset() const
{
	return IsValid(Asset.Get()) ? Asset.Get() : nullptr;
}

bool FHapticDraft::HasConflict() const
{
	return GetAsset() && Asset->Settings != Original;
}

void FHapticDraft::Load(USonyPadHapticEffect* Effect)
{
	Asset.Reset(Effect);
	Original = Effect ? Effect->Settings : FSonyPadHapticSettings{};
	Settings = Original;
	Rebuild();
}

bool FHapticDraft::ImportPair(const FString& Path, WaveImport::FRange Range)
{
	if (!WaveImport::LoadPair(Path, Settings, Message, Range)) { return false; }
	FString Notes = MoveTemp(Message);
	Rebuild();
	if (Message.IsEmpty()) { Message = MoveTemp(Notes); }
	return true;
}

bool FHapticDraft::ImportWave(EWaveTarget Target, TConstArrayView<uint8> File, const FString& FileName, WaveImport::FRange Range)
{
	const bool bGrips = Target == EWaveTarget::Grips;
	if (!WaveImport::Decode(File, Target, bGrips ? Settings.GripSamples : Settings.SpeakerSamples,
		bGrips ? Settings.GripLoop : Settings.SpeakerLoop, Message, Range))
	{
		return false;
	}
	(bGrips ? Settings.GripFileName : Settings.SpeakerFileName) = FPaths::GetCleanFilename(FileName);
	if (bGrips)
	{
		Settings.Source = ESonyPadHapticSource::Wave;
	}
	FString Notes = MoveTemp(Message);
	Rebuild();
	if (Message.IsEmpty()) { Message = MoveTemp(Notes); }
	return true;
}

void FHapticDraft::ClearWave(EWaveTarget Target)
{
	if (Target == EWaveTarget::Grips)
	{
		Settings.GripSamples.Reset();
		Settings.GripFileName.Reset();
		Settings.GripLoop = {};
		if (Settings.Source == ESonyPadHapticSource::Wave) { Settings.Source = ESonyPadHapticSource::Preset; }
	}
	else
	{
		Settings.SpeakerSamples.Reset();
		Settings.SpeakerFileName.Reset();
		Settings.SpeakerLoop = {};
	}
	Rebuild();
}

void FHapticDraft::Rebuild()
{
	Message.Reset();
	if (Settings.Generate(Samples) != ESonyPadResult::Success)
	{
		Message = Settings.Source == ESonyPadHapticSource::Wave && Settings.GripSamples.IsEmpty()
			? LOCTEXT("ImportAGripWAVOrChoose", "Import a grip WAV or choose a different source.").ToString()
			: LOCTEXT("InvalidSettingsCheckTheSourceStrength", "Invalid settings. Check the source, strength, pan and pulse ranges.").ToString();
	}
	Mono.Reset();
	if (!Settings.SpeakerSamples.IsEmpty() && Settings.GenerateSpeaker(Mono) != ESonyPadResult::Success)
	{
		Message = LOCTEXT("InvalidSpeakerTrackReplaceItOr", "Invalid speaker track. Replace it or check its volume.").ToString();
	}
	Plot.Update(Samples, Mono);
	Plot.GripLoop = Settings.ActiveGripLoop();
	Plot.SpeakerLoop = Settings.SpeakerLoop;
}

bool FHapticDraft::ApplyChanges()
{
	USonyPadHapticEffect* Target = GetAsset();
	if (!Target || HasConflict() || !Settings.IsValid())
	{
		return false;
	}
	if (HasEdits())
	{
		const FScopedTransaction Transaction{NSLOCTEXT("SonyGamepad", "EditGrip", "Edit Haptic Effect"),
			!Target->HasAnyFlags(RF_Transient)};
		Target->Modify();
		Target->PreEditChange(nullptr);
		Target->Settings = Settings;
		Target->PostEditChange();
		Original = Settings;
	}
	return true;
}

void FHapticDraft::Save(bool bSaveAs)
{
	if (!Settings.IsValid())
	{
		Message = LOCTEXT("CorrectTheInvalidSettingsBeforeSaving", "Correct the invalid settings before saving.").ToString();
		return;
	}
	USonyPadHapticEffect* Target = GetAsset();
	if (bSaveAs)
	{
		Target = Cast<USonyPadHapticEffect>(HapticAssets::Create(USonyPadHapticEffect::StaticClass(), Target,
			NSLOCTEXT("SonyGamepad", "SaveGripAs", "Save Haptic Effect As"), HapticAssets::DefaultHapticEffectName, Message));
		if (!Target) { return; }
		Asset.Reset(Target);
		Original = Target->Settings;
	}
	if (!ApplyChanges())
	{
		Message = LOCTEXT("TheAssetChangedReloadItOr", "The asset changed. Reload it or use Save As to keep this version.").ToString();
		return;
	}

	HapticAssets::Save(*Target, Message);
}
}

#undef LOCTEXT_NAMESPACE
