#include "SonyPadWaveImport.h"

#include "AudioResampler.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadMixTimeline.h"
#include "Templates/UniquePtr.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad::WaveImport
{
namespace
{
// The tester runs on Win64. Read unaligned little-endian words without aliasing the file buffer.
template <typename T>
[[nodiscard]] T Read(const uint8* Data)
{
	T Value;
	FMemory::Memcpy(&Value, Data, sizeof(T));
	return Value;
}

// Bound every chunk before reading it. An incomplete file must not silently shorten one side of a cue.
[[nodiscard]] bool Chunks(TConstArrayView<uint8> File, TConstArrayView<uint8>& Format, TConstArrayView<uint8>& Data,
	TConstArrayView<uint8>& Sampler, FString& Notes)
{
	const uint8* Bytes = File.GetData();
	if (File.Num() < 12 || File.Num() > MaxBytes || FMemory::Memcmp(Bytes, "RIFF", 4) ||
		FMemory::Memcmp(Bytes + 8, "WAVE", 4))
	{
		return false;
	}
	const uint32 Expected = static_cast<uint32>(File.Num() - 8);
	const uint32 Declared = Read<uint32>(Bytes + 4);
	if (Declared != Expected && Declared != Expected + 4) { return false; }
	bool bSampler = false;
	for (int32 Pos = 12; Pos < File.Num();)
	{
		if (File.Num() - Pos < 8) { return false; }
		const uint8* Header = Bytes + Pos;
		const uint32 Length = Read<uint32>(Header + 4);
		Pos += 8;
		if (Length > static_cast<uint32>(File.Num() - Pos)) { return false; }
		const int32 Size = static_cast<int32>(Length);
		if (!FMemory::Memcmp(Header, "fmt ", 4))
		{
			if (!Format.IsEmpty() || Size < 16) { return false; }
			Format = File.Slice(Pos, Size);
		}
		else if (!FMemory::Memcmp(Header, "data", 4))
		{
			if (!Data.IsEmpty() || Size == 0) { return false; }
			Data = File.Slice(Pos, Size);
		}
		else if (!FMemory::Memcmp(Header, "smpl", 4))
		{
			if (bSampler) { return false; }
			bSampler = true;
			if (Size) { Sampler = File.Slice(Pos, Size); }
			else { Notes += LOCTEXT("IgnoredEmptySmplChunk", "Ignored empty smpl chunk.").ToString() + TEXT(" "); }
		}
		Pos += Size + (Size & 1);
	}
	if (Format.IsEmpty() || Data.IsEmpty()) { return false; }
	if (Declared != Expected)
	{
		// Known stereo vibration exports count four extra bytes in RIFF alone. Never infer a
		// missing sample or skip a chunk. Require the exact two-chunk layout and complete data.
		const uint8* Fmt = Format.GetData();
		if (Format.Num() != 16 || Fmt != Bytes + 20 || Data.GetData() != Bytes + 44 ||
			Data.Num() != File.Num() - 44 || Read<uint16>(Fmt) != 1 || Read<uint16>(Fmt + 2) != 2 ||
			Read<uint32>(Fmt + 4) != 48000 || Read<uint16>(Fmt + 14) != 16) { return false; }
		Notes += LOCTEXT("RecoveredRiffSize", "RIFF size was 4 bytes too large. Verified complete PCM.").ToString() + TEXT(" ");
	}
	return true;
}

// A smpl loop ends on an inclusive source frame. Convert both boundaries relative to the
// chosen window, rounding only once. A partial loop would change its period, so ignore it.
[[nodiscard]] FSonyPadWaveLoop ReadLoop(TConstArrayView<uint8> Sampler, int32 First, int32 Frames,
	int32 Rate, int32 OutputFrames, FString& Notes)
{
	if (Sampler.IsEmpty()) { return {}; }
	const uint8* Header = Sampler.GetData();
	if (Sampler.Num() < 36 || Read<uint32>(Header + 28) > static_cast<uint32>((Sampler.Num() - 36) / 24))
	{
		Notes += LOCTEXT("IgnoredIncompleteSmplMetadata", "Ignored incomplete smpl metadata.").ToString() + TEXT(" ");
		return {};
	}
	const uint32 Count = Read<uint32>(Header + 28);
	const auto Converted = [=](int32 Frame)
	{
		if (Frame == First + Frames) { return OutputFrames; }
		return FMath::Min(OutputFrames, static_cast<int32>((int64{Frame - First} * Grips::SampleRate + Rate / 2) / Rate));
	};
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const uint8* Entry = Header + 36 + Index * 24;
		const uint32 Start = Read<uint32>(Entry + 8);
		const uint32 Last = Read<uint32>(Entry + 12);
		if (Read<uint32>(Entry + 4) != 0 || Start > Last || Start < static_cast<uint32>(First) ||
			Last >= static_cast<uint32>(First + Frames)) { continue; }
		FSonyPadWaveLoop Loop;
		Loop.StartFrame = Converted(static_cast<int32>(Start));
		Loop.EndFrame = Converted(static_cast<int32>(Last) + 1);
		if (!Loop.IsSet()) { continue; }
		if (Count > 1) { Notes += LOCTEXT("FirstForwardLoop", "Using the first complete forward loop.").ToString() + TEXT(" "); }
		if (Read<uint32>(Entry + 20)) { Notes += LOCTEXT("OverrideWaveRepeat", "Mixer Loop overrides the WAV repeat count.").ToString() + TEXT(" "); }
		return Loop;
	}
	if (Count) { Notes += LOCTEXT("MissingForwardLoop", "No complete forward loop in the imported range.").ToString() + TEXT(" "); }
	return {};
}

[[nodiscard]] float Sample(const uint8* Data, int32 Bits, bool bFloat)
{
	if (bFloat) { return Read<float>(Data); }
	switch (Bits)
	{
	case 8: return (Data[0] - 128) / 128.f;
	case 16: return Read<int16>(Data) / 32768.f;
	case 24:
	{
		const int32 Raw = Data[0] | (Data[1] << 8) | (Data[2] << 16);
		return ((Raw ^ 0x800000) - 0x800000) / 8388608.f;
	}
	default: return Read<int32>(Data) / 2147483648.f;
	}
}
}

bool Decode(TConstArrayView<uint8> File, EWaveTarget Target, TArray<float>& Track,
	FSonyPadWaveLoop& Loop, FString& Error, FRange Range)
{
	TConstArrayView<uint8> Format, Data, Sampler;
	FString Notes;
	if (Target == EWaveTarget::Pair || !Chunks(File, Format, Data, Sampler, Notes))
	{
		Error = LOCTEXT("ChooseACompleteRIFFWAVWith", "Choose a complete RIFF WAV with one audio track (64 MiB maximum).").ToString();
		return false;
	}
	const uint8* Fmt = Format.GetData();
	uint32 Tag = Read<uint16>(Fmt);
	const int32 Channels = Read<uint16>(Fmt + 2);
	const uint32 Rate = Read<uint32>(Fmt + 4);
	const int32 Align = Read<uint16>(Fmt + 12);
	const int32 Bits = Read<uint16>(Fmt + 14);
	uint32 Mask = 0;
	if (Tag == 0xfffe)
	{
		constexpr uint8 Tail[]{0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
		if (Format.Num() < 40 || Read<uint16>(Fmt + 16) < 22 || Read<uint16>(Fmt + 18) > Bits ||
			FMemory::Memcmp(Fmt + 28, Tail, sizeof(Tail)))
		{
			Error = LOCTEXT("InvalidExtensibleWAVFormatExportAs", "Invalid extensible WAV format. Export as PCM or IEEE float.").ToString();
			return false;
		}
		Tag = Read<uint32>(Fmt + 24);
		Mask = Read<uint32>(Fmt + 20);
	}
	const bool bFloat = Tag == 3 && Bits == 32;
	if ((!bFloat && (Tag != 1 || (Bits != 8 && Bits != 16 && Bits != 24 && Bits != 32))) ||
		(Channels != 1 && Channels != 2 && Channels != 4 && Channels != 6) || Rate < 3000 || Rate > 192000)
	{
		Error = LOCTEXT("UseMonoStereoQuadOr5", "Use mono, stereo, quad or 5.1 WAV, 3–192 kHz, 8/16/24/32-bit PCM or 32-bit float.").ToString();
		return false;
	}
	// A declared surround layout must place the rear or side pair last, with front L/R first.
	if (Mask && ((Channels == 4 && Mask != 0x33 && Mask != 0x603) ||
		(Channels == 6 && Mask != 0x3f && Mask != 0x60f)))
	{
		Error = LOCTEXT("UseAStandardQuadOr5", "Use a standard quad or 5.1 layout with front L/R first and surround L/R last.").ToString();
		return false;
	}
	if (Align != Channels * (Bits / 8) || Data.Num() % Align || Read<uint32>(Fmt + 8) != Rate * Align)
	{
		Error = LOCTEXT("TheWAVHasAnInvalidFrame", "The WAV has an invalid frame size or incomplete sample.").ToString();
		return false;
	}
	const int32 Total = Data.Num() / Align;
	if (!FMath::IsFinite(Range.StartSeconds) || !FMath::IsFinite(Range.LengthSeconds) ||
		Range.StartSeconds < 0.f || Range.StartSeconds * Rate >= Total ||
		Range.LengthSeconds < 0.f || Range.LengthSeconds > Grips::MaxClipSeconds)
	{
		Error = LOCTEXT("ChooseAStartInsideTheWAV", "Choose a start inside the WAV and a length between 0 and 60 seconds.").ToString();
		return false;
	}
	const int32 FirstFrame = FMath::RoundToInt(Range.StartSeconds * Rate);
	const int32 Frames = Range.LengthSeconds > 0.f
		? FMath::Min(Total - FirstFrame, FMath::RoundToInt(Range.LengthSeconds * Rate)) : Total - FirstFrame;
	if (Frames <= 0 || Frames > static_cast<int32>(Rate) * Grips::MaxClipSeconds)
	{
		Error = LOCTEXT("ChooseANonemptyRangeUpTo", "Choose a nonempty range up to 60 seconds in the WAV import options.").ToString();
		return false;
	}
	if (Frames != Total)
	{
		Notes += FText::Format(LOCTEXT("ImportedRange", "Imported {0}–{1} s."),
			FText::FromString(FString::Printf(TEXT("%.3f"), static_cast<double>(FirstFrame) / Rate)),
			FText::FromString(FString::Printf(TEXT("%.3f"), static_cast<double>(FirstFrame + Frames) / Rate))).ToString() + TEXT(" ");
	}

	const bool bGrips = Target == EWaveTarget::Grips;
	const int32 UsedChannels = FMath::Min(Channels, 2);
	const int32 First = bGrips ? Channels - UsedChannels : 0;
	Audio::VectorOps::FAlignedFloatBuffer Input, Converted;
	Input.SetNumUninitialized(Frames * UsedChannels);
	for (int32 I = 0; I < Input.Num(); ++I)
	{
		const int32 Index = (FirstFrame + I / UsedChannels) * Channels + First + I % UsedChannels;
		const float Value = Sample(Data.GetData() + Index * (Bits / 8), Bits, bFloat);
		if (!FMath::IsFinite(Value) || FMath::Abs(Value) > 1.f)
		{
			Error = LOCTEXT("TheWAVContainsNonFiniteOr", "The WAV contains non-finite or out-of-range samples. Export within −1 to +1.").ToString();
			return false;
		}
		Input[I] = Value;
	}

	const auto* Source = &Input;
	int32 OutputFrames = Frames;
	if (Rate != 48000)
	{
		const Audio::FResamplingParameters Params{Audio::EResamplingMethod::BestSinc, UsedChannels,
			static_cast<float>(Rate), 48000.f, Input};
		Audio::FResamplerResults Result;
		Converted.SetNumUninitialized(Audio::GetOutputBufferSize(Params));
		Result.OutBuffer = &Converted;
		if (!Audio::Resample(Params, Result) || Result.InputFramesUsed != Frames || Result.OutputFramesGenerated <= 0)
		{
			Error = LOCTEXT("CouldNotResampleTheClipExport", "Could not resample the clip. Export at 48 kHz and retry.").ToString();
			return false;
		}
		OutputFrames = FMath::Min(Result.OutputFramesGenerated, Grips::MaxClipFrames);
		Source = &Converted;
	}

	TArray<float> Output;
	Output.Reserve(OutputFrames * (bGrips ? 2 : 1));
	for (int32 Frame = 0; Frame < OutputFrames; ++Frame)
	{
		const float Left = (*Source)[Frame * UsedChannels];
		const float Right = (*Source)[Frame * UsedChannels + UsedChannels - 1];
		if (bGrips)
		{
			Output.Add(FMath::Clamp(Left, -1.f, 1.f));
			Output.Add(FMath::Clamp(Right, -1.f, 1.f));
		}
		else
		{
			Output.Add(FMath::Clamp((Left + Right) * .5f, -1.f, 1.f));
		}
	}
	Track = MoveTemp(Output);
	Loop = ReadLoop(Sampler, FirstFrame, Frames, static_cast<int32>(Rate), OutputFrames, Notes);
	Error = Notes.TrimEnd();
	return true;
}

FString LoopDescription(FSonyPadWaveLoop Loop)
{
	return Loop.IsSet() ? TEXT("  ") + FText::Format(LOCTEXT("WaveLoopRange", "·  Loop {0}–{1} s"),
		FText::FromString(FString::Printf(TEXT("%.3f"), static_cast<double>(Loop.StartFrame) / Grips::SampleRate)),
		FText::FromString(FString::Printf(TEXT("%.3f"), static_cast<double>(Loop.EndFrame) / Grips::SampleRate))).ToString()
		: FString{};
}

bool ReadWave(const FString& Path, TArray<uint8>& File, FString& Message)
{
	TUniquePtr<FArchive> Reader{IFileManager::Get().CreateFileReader(*Path)};
	const int64 Size = Reader ? Reader->TotalSize() : 0;
	if (Size <= 0 || Size > MaxBytes)
	{
		Message = FText::Format(LOCTEXT("CannotRead0CheckTheFilename", "Cannot read {0}. Check the filename and 64 MiB limit."),
			FText::FromString(FPaths::GetCleanFilename(Path))).ToString();
		return false;
	}
	File.SetNumUninitialized(static_cast<int32>(Size));
	Reader->Serialize(File.GetData(), Size);
	if (Reader->IsError())
	{
		Message = FText::Format(LOCTEXT("CouldNotFinishReading0", "Could not finish reading {0}."),
			FText::FromString(FPaths::GetCleanFilename(Path))).ToString();
		return false;
	}
	return true;
}

bool LoadPair(const FString& Path, FSonyPadHapticSettings& Settings, FString& Message, FRange Range)
{
	FString Stem = FPaths::GetBaseFilename(Path, false);
	const bool bGrip = Stem.RemoveFromEnd(TEXT("_Vibration"));
	if (!FPaths::GetExtension(Path).Equals(TEXT("wav"), ESearchCase::IgnoreCase) ||
		(!bGrip && !Stem.RemoveFromEnd(TEXT("_SE"))) || FPaths::GetCleanFilename(Stem).IsEmpty())
	{
		Message = LOCTEXT("SelectEitherNameSEWavOr", "Select either Name_SE.wav or Name_Vibration.wav in the same folder.").ToString();
		return false;
	}
	const FString GripPath = bGrip ? Path : Stem + TEXT("_Vibration.wav");
	const FString SpeakerPath = bGrip ? Stem + TEXT("_SE.wav") : Path;
	FSonyPadHapticSettings Next;
	FString Notes;
	const auto ReadTrack = [&](const FString& Source, EWaveTarget Target, TArray<float>& Samples, FSonyPadWaveLoop& Loop)
	{
		TArray<uint8> File;
		if (!ReadWave(Source, File, Message)) { return false; }
		if (!Decode(File, Target, Samples, Loop, Message, Range))
		{
			Message = FPaths::GetCleanFilename(Source) + TEXT(" — ") + Message;
			return false;
		}
		if (!Message.IsEmpty())
		{
			Notes += Target == EWaveTarget::Grips ? LOCTEXT("Grips", "Grips").ToString() : LOCTEXT("Speaker", "Speaker").ToString();
			Notes += TEXT(" — ") + Message + TEXT(" ");
		}
		return true;
	};
	if (!ReadTrack(GripPath, EWaveTarget::Grips, Next.GripSamples, Next.GripLoop) ||
		!ReadTrack(SpeakerPath, EWaveTarget::Speaker, Next.SpeakerSamples, Next.SpeakerLoop)) { return false; }

	const int32 GripsFrames = Next.GripSamples.Num() / 2;
	const int32 SpeakerFrames = Next.SpeakerSamples.Num();
	const int32 Difference = GripsFrames - SpeakerFrames;
	if (Difference)
	{
		Notes += FText::Format(LOCTEXT("TrackLengthDifference", "{0} longer by {1} ms."),
			Difference > 0 ? LOCTEXT("Grips", "Grips") : LOCTEXT("Speaker", "Speaker"),
			FText::FromString(FString::Printf(TEXT("%.2f"), FMath::Abs(Difference) * 1000. / Grips::SampleRate))).ToString() + TEXT(" ");
	}
	const auto Bounds = [](FSonyPadWaveLoop Loop, int32 Frames)
	{
		if (!Loop.IsSet()) { Loop.EndFrame = Frames; }
		return Loop;
	};
	if (Bounds(Next.GripLoop, GripsFrames) != Bounds(Next.SpeakerLoop, SpeakerFrames))
	{
		Notes += LOCTEXT("IndependentTrackLoops", "Loop points differ. Each track repeats independently.").ToString() + TEXT(" ");
	}
	Settings.GripSamples = MoveTemp(Next.GripSamples);
	Settings.SpeakerSamples = MoveTemp(Next.SpeakerSamples);
	Settings.GripLoop = Next.GripLoop;
	Settings.SpeakerLoop = Next.SpeakerLoop;
	Settings.GripFileName = FPaths::GetCleanFilename(GripPath);
	Settings.SpeakerFileName = FPaths::GetCleanFilename(SpeakerPath);
	Settings.Source = ESonyPadHapticSource::Wave;
	Message = FText::Format(LOCTEXT("Imported0Pair1", "Imported {0} pair. {1}"),
		FText::FromString(FPaths::GetCleanFilename(Stem)), FText::FromString(Notes)).ToString();
	Message.TrimEndInline();
	return true;
}
}

#undef LOCTEXT_NAMESPACE
