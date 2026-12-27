#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadGripMixer.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "SonyGamepadLocalPlayerSubsystem.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadMixSpeaker.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"
#include <limits>

namespace SonyPad::Tests
{
constexpr auto MixFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripMixTest, "SonyGamepadFeatures.Haptics.LayerPlayback", MixFlags)
bool FGripMixTest::RunTest(const FString&)
{
	FGripMixer Mix;
	auto* A = NewObject<USonyPadHapticEffect>();
	auto* B = NewObject<USonyPadHapticEffect>();
	FSonyPadGripLayerHandle Wind, Hit;
	FGripLayerParams Params;
	Params.bLoop = true;
	Params.BasePan = -.5f;
	Params.Strength = .5f;
	TestTrue(TEXT("Start a three-frame loop"), Mix.Add(A, {.2f, .4f, .4f, .8f, .6f, .4f}, Params, Wind)
		== ESonyPadResult::Pending && Wind.Id.IsValid());
	float Block[8]{};
	TestTrue(TEXT("Exactly wraps a stereo pair across a non-aligned buffer"), Mix.Render(Block) == 4 &&
		Block[0] == .1f && Block[1] == .1f && Block[4] == .3f && Block[6] == .1f && Block[7] == .1f);
	TestTrue(TEXT("Overlay a one-shot from a different owner"), Mix.Add(B, {-.1f, .3f}, {}, Hit)
		== ESonyPadResult::Pending && Wind != Hit);
	TestTrue(TEXT("Signed sum and independent cursor"), Mix.Render(Block) == 4 && Block[0] == .1f && Block[1] == .5f &&
		Block[2] == .3f && Block[3] == .1f && Mix.IsPlaying(A, Wind) && !Mix.IsPlaying(B, Hit));
	TestTrue(TEXT("No cross-owner control or stale reuse"), !Mix.IsPlaying(B, Wind) &&
		Mix.Update(B, Wind, .8f, 0.f, 0.f) == ESonyPadResult::StaleHandle &&
		Mix.Stop(B, Wind, 0.f) == ESonyPadResult::StaleHandle && Mix.Stop(B, Hit, 0.f) == ESonyPadResult::StaleHandle);
	TestTrue(TEXT("Scale and pan change from authored balance without restarting"), Mix.Update(A, Wind, 1.f, 1.f, 0.f)
		== ESonyPadResult::Success && Mix.Render(Block) == 4 && Block[0] == .3f && Block[1] == .4f);
	TestTrue(TEXT("Stop only this layer"), Mix.Stop(A, Wind, 0.f) == ESonyPadResult::Success && !Mix.HasLayers());
	Params.BasePan = 0.f;
	Params.Strength = 1.f;
	Params.FadeInSeconds = 4.f / 48000;
	TestTrue(TEXT("Sample-clock fade in"), Mix.Add(A, {1.f, 1.f}, Params, Wind) == ESonyPadResult::Pending &&
		Mix.Render(Block) == 4 && Block[0] == .25f && Block[3] == .5f && Block[4] == .75f && Block[7] == 1.f);
	TestTrue(TEXT("Live pan ramp"), Mix.Update(A, Wind, 1.f, 1.f, 4.f / 48000) == ESonyPadResult::Success &&
		Mix.Render(Block) == 4 && Block[0] == .75f && Block[6] == 0.f && Block[7] == 1.f);
	TestTrue(TEXT("Release cannot be revived or delayed by a repeated stop"),
		Mix.Stop(A, Wind, 4.f / 48000) == ESonyPadResult::Success && Mix.IsPlaying(A, Wind) &&
		Mix.Update(A, Wind, 1.f, 0.f, 0.f) == ESonyPadResult::StaleHandle &&
		Mix.Stop(A, Wind, 2.f) == ESonyPadResult::Success && Mix.Render(Block) == 4 &&
		Block[1] == .75f && Block[5] == .25f && Block[7] == 0.f && !Mix.HasLayers());
	TArray<float> Tail;
	Tail.Init(1.f, 5000);
	TestTrue(TEXT("Finite silent tail and worker shutdown"), Mix.Render(Tail) == 2400 && Mix.Render(Block) == 0 &&
		!Tail.ContainsByPredicate([](float V) { return V != 0.f; }));
	TArray<float> Replacement{.4f, .2f};
	TestTrue(TEXT("Closed stream returns ownership to caller"), Mix.Add(A, MoveTemp(Replacement), {}, Hit) ==
		ESonyPadResult::StaleHandle && Replacement.Num() == 2 && !Hit.Id.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaveLoopTest, "SonyGamepadFeatures.Haptics.WaveLoop", MixFlags)
bool FWaveLoopTest::RunTest(const FString&)
{
	auto* Owner = NewObject<USonyPadHapticEffect>();
	const float Cue[]{.1f, .2f, .3f, .4f, .5f};
	FGripMixer Mix;
	FGripLayerParams Params;
	Params.bLoop = true;
	Params.WaveLoop.StartFrame = 1;
	Params.WaveLoop.EndFrame = 4;
	Params.Timing.StartDelaySeconds = 1.f / 48000.f;
	FSonyPadGripLayerHandle Handle;
	const auto Speaker = FMixSpeaker::Create(Cue, 1.f, true, 1.f, 0.f, Params.Timing, Params.WaveLoop);
	if (!TestTrue(TEXT("Create both marked voices"), Speaker && Mix.Add(Owner,
		{.1f, -.1f, .2f, -.2f, .3f, -.3f, .4f, -.4f, .5f, -.5f}, Params, Handle) == ESonyPadResult::Pending))
	{
		return false;
	}
	float Mono[10]{}, Stereo[20]{};
	const float Expected[]{0.f, .1f, .2f, .3f, .4f, .2f, .3f, .4f, .2f, .3f};
	TestTrue(TEXT("Unaligned worker pulls"), Mix.Render({Stereo, 8}) == 4 && Mix.Render({Stereo + 8, 12}) == 6 &&
		Speaker->Render({Mono, 6}) == 6 && Speaker->Render({Mono + 6, 4}) == 4);
	for (int32 I = 0; I < UE_ARRAY_COUNT(Expected); ++I)
	{
		TestTrue(TEXT("One intro then repeat only the marked frames"), Mono[I] == Expected[I] &&
			Stereo[I * 2] == Mono[I] && Stereo[I * 2 + 1] == -Mono[I]);
	}
#if WITH_EDITOR
	Mix.SeekPreview(6);
	Speaker->SeekPreview(6);
	TestTrue(TEXT("Seek reproduces the same loop phase"), Mix.Render({Stereo, 2}) == 1 &&
		Speaker->Render({Mono, 1}) == 1 && Mono[0] == .3f && Stereo[0] == Mono[0]);
	Mix.EnablePreview({4, 6});
	Speaker->EnablePreview({4, 6});
	TestTrue(TEXT("Timeline region crosses the embedded boundary"), Mix.Render({Stereo, 8}) == 4 &&
		Speaker->Render({Mono, 4}) == 4 && Mono[0] == .4f && Mono[1] == .2f && Mono[2] == .4f && Mono[3] == .2f &&
		Stereo[0] == .4f && Stereo[2] == .2f && Stereo[4] == .4f && Stereo[6] == .2f);
#endif
	const auto Once = FMixSpeaker::Create(Cue, 1.f, false, 1.f, 0.f, {}, Params.WaveLoop);
	TestTrue(TEXT("One-shot includes the tail"), Once && Once->Render(Mono) == 5 && Mono[4] == .5f && !Once->Playing());
	Params.WaveLoop.EndFrame = 6;
	TestTrue(TEXT("Invalid stored loops cannot enter either worker"),
		!FMixSpeaker::Create(Cue, 1.f, true, 1.f, 0.f, {}, Params.WaveLoop) &&
		Mix.Add(Owner, {.1f, .2f}, Params, Handle) == ESonyPadResult::InvalidArgument);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixTimingTest, "SonyGamepadFeatures.Haptics.MixTiming", MixFlags)
bool FMixTimingTest::RunTest(const FString&)
{
	constexpr float Frame = 1.f / 48000.f;
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FGripMixer Mix;
	FSonyPadGripLayerHandle Layer;
	FGripLayerParams Params;
	Params.bLoop = true;
	Params.Timing.StartDelaySeconds = 3 * Frame;
	Params.Timing.DurationSeconds = 8 * Frame;
	Params.Timing.FadeInSeconds = 2 * Frame;
	Params.Timing.FadeOutSeconds = 3 * Frame;
	const float Cue[]{.75f, .75f, .75f};
	const auto Speaker = FMixSpeaker::Create(Cue, 1.f, true, 1.f, 0.f, Params.Timing);
	if (!TestTrue(TEXT("Both tracks accept the same timing"), Speaker &&
		Mix.Add(Owner, {.75f, -.75f, .75f, -.75f, .75f, -.75f}, Params, Layer) == ESonyPadResult::Pending)) { return false; }
	float Mono[13]{};
	float Stereo[26]{};
	TestTrue(TEXT("Delayed voices stay live without consuming their samples"),
		Mix.Render({Stereo, 4}) == 2 && Speaker->Render({Mono, 2}) == 2 && Mix.IsPlaying(Owner, Layer) && Speaker->Playing());
	TestTrue(TEXT("Pulls straddle the delay, wraps and end independently"),
		Mix.Render({Stereo + 4, 12}) == 6 && Speaker->Render({Mono + 2, 3}) == 3 &&
		Mix.Render({Stereo + 16, 10}) == 5 && Speaker->Render({Mono + 5, 8}) == 6 &&
		!Speaker->Playing() && !Mix.IsPlaying(Owner, Layer));
	const float Expected[]{0.f, 0.f, 0.f, .375f, .75f, .75f, .75f, .75f, .5f, .25f, 0.f, 0.f, 0.f};
	for (int32 I = 0; I < UE_ARRAY_COUNT(Expected); ++I)
	{
		TestTrue(FString::Printf(TEXT("Envelope at frame %d"), I), FMath::IsNearlyEqual(Mono[I], Expected[I]) &&
			Stereo[2 * I] == Mono[I] && Stereo[2 * I + 1] == -Mono[I]);
	}
	Params.bLoop = false;
	Params.Timing.StartDelaySeconds = 0.f;
	Params.Timing.FadeInSeconds = Params.Timing.FadeOutSeconds = 4 * Frame;
	TestTrue(TEXT("Overlapping fades use the lower gain and a one-shot never stretches to fill a longer duration"),
		Mix.Add(Owner, {1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f}, Params, Layer) == ESonyPadResult::Pending &&
		Mix.Render({Stereo, 8}) == 4 && Stereo[0] == .25f && Stereo[2] == .5f && Stereo[4] == .25f &&
		!Stereo[6] && !Mix.HasLayers());
	Params.Timing = {};
	Params.Timing.StartDelaySeconds = 2 * Frame;
	Params.Timing.FadeInSeconds = 2 * Frame;
	Params.FadeInSeconds = 2 * Frame;
	TestTrue(TEXT("Blueprint level ramp and authored fade start at the attack, after silence"),
		Mix.Add(Owner, {1.f, 1.f, 1.f, 1.f}, Params, Layer) == ESonyPadResult::Pending &&
		Mix.Render({Stereo, 8}) == 4 && !Stereo[0] && !Stereo[2] && Stereo[4] == .25f && Stereo[6] == 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixDelayTest, "SonyGamepadFeatures.Haptics.MixDelay", MixFlags)
bool FMixDelayTest::RunTest(const FString&)
{
	FGripMixer Mix;
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FGripLayerParams Params;
	Params.bLoop = true;
	FSonyPadGripLayerHandle Back, Hit;
	TestTrue(TEXT("Start the bed"), Mix.Add(Owner, {.5f, 0.f}, Params, Back) == ESonyPadResult::Pending);
	Params.Priority = 2;
	Params.Timing.StartDelaySeconds = .125f;
	const float Cue[]{.5f};
	const auto Speaker = FMixSpeaker::Create(Cue, 1.f, true, 1.f, 0.f, Params.Timing);
	TArray<float> Out;
	Out.SetNumUninitialized(12000);
	if (!TestTrue(TEXT("A queued hit does not duck the bed"), Speaker &&
		Mix.Add(Owner, {0.f, 1.f}, Params, Hit) == ESonyPadResult::Pending && Mix.Render(Out) == 6000 &&
		Out[11998] == .5f && Out[11999] == 0.f && Mix.IsPlaying(Owner, Hit))) { return false; }
	TestTrue(TEXT("Stop with a fade cancels pending tracks even at the exact onset boundary"),
		Mix.Stop(Owner, Hit, .5f) == ESonyPadResult::Success && !Mix.IsPlaying(Owner, Hit) &&
		Speaker->Stop(.5f) && !Speaker->Playing() && !Speaker->Render(Out) &&
		Mix.Render(Out) == 6000 && Out[0] == .5f && !Out[1] && !Out.Last());
	TestTrue(TEXT("Silence longer than the mix tail does not end playback"),
		Mix.Stop(Owner, Back, 0.f) == ESonyPadResult::Success &&
		Mix.Add(Owner, {0.f, 1.f}, Params, Hit) == ESonyPadResult::Pending &&
		Mix.Update(Owner, Hit, .25f, 0.f, .025f) == ESonyPadResult::Success && Mix.Render(Out) == 6000 &&
		!Out.ContainsByPredicate([](float Value) { return Value != 0.f; }) &&
		Mix.Render(Out) == 6000 && Out[1] == .25f && Out.Last() == .25f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripMixPriorityTest, "SonyGamepadFeatures.Haptics.LayerPriority", MixFlags)
bool FGripMixPriorityTest::RunTest(const FString&)
{
	auto* Owner = NewObject<USonyPadHapticEffect>();
	FGripMixer Mix;
	FGripLayerParams Params;
	Params.bLoop = true;
	FSonyPadGripLayerHandle Layers[FGripMixer::MaxLayers];
	for (auto& Layer : Layers)
	{
		TestTrue(TEXT("Multiple layers for one owner"), Mix.Add(Owner, {.5f, .25f}, Params, Layer) == ESonyPadResult::Pending);
	}
	float Pair[2]{};
	TestTrue(TEXT("Linked limiter preserves relative levels"), Mix.Render(Pair) == 1 && Pair[0] == 1.f && Pair[1] == .5f);
	FSonyPadGripLayerHandle Extra;
	TestTrue(TEXT("Equal priority at capacity cannot evict"), Mix.Add(Owner, {.5f, .5f}, Params, Extra)
		== ESonyPadResult::Busy && !Extra.Id.IsValid());
	Params.Priority = 1;
	TestTrue(TEXT("Higher priority takes oldest lowest layer"), Mix.Add(Owner, {.5f, .5f}, Params, Extra)
		== ESonyPadResult::Pending && !Mix.IsPlaying(Owner, Layers[0]) && Mix.IsPlaying(Owner, Layers[1]));
	Mix.RemoveOwner(Owner);
	TestFalse(TEXT("Cancel owner group"), Mix.HasLayers());

	FGripMixer Duck;
	Params.Priority = 0;
	TestTrue(TEXT("Background"), Duck.Add(Owner, {.5f, 0.f}, Params, Layers[0]) == ESonyPadResult::Pending);
	Params.Priority = 8;
	TestTrue(TEXT("Foreground"), Duck.Add(Owner, {0.f, .8f}, Params, Extra) == ESonyPadResult::Pending);
	TArray<float> Block;
	Block.SetNumUninitialized(2 * 1441);
	TestTrue(TEXT("Foreground retains level while background ducks"), Duck.Render(Block) == 1441 &&
		FMath::IsNearlyEqual(Block[2880], .175f, .001f) && Block.Last() == .8f);
	TestTrue(TEXT("Muted foreground releases ducking"), Duck.Update(Owner, Extra, 0.f, 0.f, 0.f) ==
		ESonyPadResult::Success && Duck.Render(Block) == 1441 && FMath::IsNearlyEqual(Block[2880], .5f, .001f) &&
		Block.Last() == 0.f);
	TestTrue(TEXT("A silent high-priority track does not duck active layers"),
		Duck.Add(Owner, {0.f, 0.f}, Params, Extra) == ESonyPadResult::Pending && Duck.Render(Block) == 1441 &&
		FMath::IsNearlyEqual(Block[2880], .5f, .001f));
	Owner->MarkAsGarbage();
	TestTrue(TEXT("Destroyed owners cannot leave orphan loops"), Duck.PruneOwners() && !Duck.HasLayers());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHapticMixNodeTest, "SonyGamepadFeatures.Haptics.MixBlueprint", MixFlags)
bool FHapticMixNodeTest::RunTest(const FString&)
{
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	auto* Asset = NewObject<USonyPadHapticMix>();
	FSonyPadHapticMixHandle Playback;
	Playback.Layers.AddDefaulted_GetRef().Id = FGuid::NewGuid();
	constexpr auto Invalid = ESonyPadResult::InvalidArgument;
	constexpr float Bad = std::numeric_limits<float>::quiet_NaN();
	TestTrue(TEXT("Missing and empty assets reject before routing and clear output"),
		Player->PlayHapticMix(Player, nullptr, Playback) == Invalid && Playback.Layers.IsEmpty() &&
		Player->PlayHapticMix(Player, Asset, Playback) == Invalid);
	Asset->Layers.SetNum(FGripMixer::MaxLayers + 1);
	TestTrue(TEXT("Reject oversized assets"), Player->PlayHapticMix(Player, Asset, Playback) == Invalid);
	Asset->Layers.SetNum(2);
	TestTrue(TEXT("Validate global controls"), Player->PlayHapticMix(nullptr, Asset, Playback) == Invalid &&
		Player->PlayHapticMix(Player, Asset, Playback, Bad) == Invalid &&
		Player->PlayHapticMix(Player, Asset, Playback, 1.f, -1.1f) == Invalid &&
		Player->PlayHapticMix(Player, Asset, Playback, 1.f, 0.f, 5.1f) == Invalid &&
		Player->UpdateHapticMix(Player, Playback, 1.f, Bad) == Invalid &&
		Player->StopHapticMix(Player, Playback, Bad) == Invalid);
	Asset->Layers[1].bSolo = Asset->Layers[1].bMute = true;
	auto& Timing = Asset->Layers[1].Timing;
	Timing.StartDelaySeconds = Bad;
	TestTrue(TEXT("Even muted layers reject non-finite starts before pad lookup"),
		Player->PlayHapticMix(Player, Asset, Playback) == Invalid && !Asset->IsMixValid());
	Timing.StartDelaySeconds = 60.f;
	Timing.DurationSeconds = 60.f;
	Timing.FadeInSeconds = Timing.FadeOutSeconds = 5.f;
	TestTrue(TEXT("Upper bounds accepted"), Asset->IsMixValid());
	Timing.DurationSeconds = -1.f;
	TestFalse(TEXT("Reject negative duration"), Asset->IsMixValid());
	Timing = {};
	Timing.FadeInSeconds = 5.01f;
	TestFalse(TEXT("Reject oversize fade"), Asset->IsMixValid());
	Timing = {};
	Asset->Layers[1].Grip.Pan = Bad;
	TestTrue(TEXT("Validate disabled rows too"), Player->PlayHapticMix(Player, Asset, Playback) == Invalid);
	Asset->Layers[1].Grip.Pan = 0.f;
	TestTrue(TEXT("A silent mix never takes a controller slot"), Player->PlayHapticMix(Player, Asset, Playback) ==
		ESonyPadResult::Success && Playback.Layers.IsEmpty());
	Asset->Layers[1].bSolo = false;
	TestTrue(TEXT("Zero scale skips all layers"), Player->PlayHapticMix(Player, Asset, Playback, 0.f) ==
		ESonyPadResult::Success && Playback.Layers.IsEmpty() && !Player->IsHapticMixPlaying(Player, Playback) &&
		Player->StopHapticMix(Player, Playback) == ESonyPadResult::StaleHandle &&
		Player->UpdateHapticMix(Player, Playback) == ESonyPadResult::StaleHandle);
	Playback.SpeakerId = FGuid::NewGuid();
	TestTrue(TEXT("Synchronized mixes require a speaker clip and clear failed handles"),
		Player->PlaySynchronizedMix(Player, Asset, Playback) == Invalid && !Playback.SpeakerId.IsValid());
	Asset->Speaker.Samples = {Bad};
	TestTrue(TEXT("Invalid mono does not break the grip-only node"), !Asset->IsMixValid() &&
		Player->PlaySynchronizedMix(Player, Asset, Playback) == Invalid &&
		Player->PlayHapticMix(Player, Asset, Playback, 0.f) == ESonyPadResult::Success);
	Asset->Speaker.Samples = {.5f};
	Asset->Speaker.Timing.FadeOutSeconds = Bad;
	TestTrue(TEXT("Invalid cue timing is rejected before routing"), !Asset->IsMixValid() &&
		Player->PlaySynchronizedMix(Player, Asset, Playback) == Invalid);
	Asset->Speaker.Timing = {};
	TestTrue(TEXT("Validate speaker inputs before selecting a controller"), Asset->IsMixValid() &&
		Player->PlaySynchronizedMix(Player, Asset, Playback, 1.f, Bad) == Invalid &&
		Player->PlaySynchronizedMix(Player, Asset, Playback, 1.f, 1.1f) == Invalid &&
		Player->SetHapticMixSpeakerScale(Player, Playback, Bad) == Invalid &&
		Player->SetHapticMixSpeakerScale(Player, Playback, .5f, 5.1f) == Invalid &&
		Player->SetHapticMixSpeakerScale(Player, Playback) == ESonyPadResult::StaleHandle);
	TestTrue(TEXT("Zero levels do not claim either route"),
		Player->PlaySynchronizedMix(Player, Asset, Playback, 0.f, 0.f) == ESonyPadResult::Success &&
		Playback.Layers.IsEmpty() && !Playback.SpeakerId.IsValid());
	Asset->Speaker.bMute = true;
	TestTrue(TEXT("Muted cue and silent grips skip device lookup"),
		Player->PlaySynchronizedMix(Player, Asset, Playback, 0.f) == ESonyPadResult::Success);
	for (const TCHAR* Name : {TEXT("PlayHapticMix"), TEXT("UpdateHapticMix"), TEXT("StopHapticMix"),
		TEXT("IsHapticMixPlaying"), TEXT("PlaySynchronizedMix"), TEXT("SetHapticMixSpeakerScale")})
	{
		const UFunction* Function = Player->GetClass()->FindFunctionByName(Name);
		TestTrue(Name, Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) &&
			Function->FindPropertyByName(TEXT("Playback")) && Function->FindPropertyByName(TEXT("Owner")));
#if WITH_METADATA
		TestTrue(TEXT("Owner defaults to Self"), Function && Function->GetMetaData(TEXT("DefaultToSelf")) == TEXT("Owner"));
#endif
	}
	TestTrue(TEXT("Expose per-row handles"), FSonyPadHapticMixHandle::StaticStruct()->FindPropertyByName(TEXT("Layers")) != nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGripLayerNodeTest, "SonyGamepadFeatures.Haptics.LayerBlueprint", MixFlags)
bool FGripLayerNodeTest::RunTest(const FString&)
{
	auto* Player = GetMutableDefault<USonyGamepadLocalPlayerSubsystem>();
	auto* Asset = NewObject<USonyPadHapticEffect>();
	constexpr auto Invalid = ESonyPadResult::InvalidArgument;
	constexpr float Bad = std::numeric_limits<float>::quiet_NaN();
	FSonyPadGripLayerHandle Layer;
	Layer.Id = FGuid::NewGuid();
	TestTrue(TEXT("Reject invalid inputs before pad lookup and reset the out handle"),
		Player->PlayGripLayer(Player, nullptr, Layer) == Invalid && !Layer.Id.IsValid() &&
		Player->PlayGripLayer(nullptr, Asset, Layer) == Invalid &&
		Player->PlayGripLayer(Player, Asset, Layer, true, 1.f, Bad) == Invalid &&
		Player->PlayGripPresetLayer(Player, ESonyPadGripPreset::Rain, Layer, true, 1.f, 0.f, 5.1f) == Invalid &&
		Player->PlayGripWaveformLayer(Player, {0.f, Bad}, Layer) == Invalid &&
		Player->PlayGripWaveformLayer(Player, {.1f}, Layer) == Invalid &&
		Player->UpdateGripLayer(Player, Layer, 1.5f) == Invalid &&
		Player->StopGripLayer(Player, Layer, Bad) == Invalid &&
		Player->StopGripLayer(Player, Layer) == ESonyPadResult::StaleHandle && !Player->IsGripLayerPlaying(Player, Layer));
	for (const TCHAR* Name : {TEXT("PlayGripLayer"), TEXT("PlayGripPresetLayer"), TEXT("PlayGripWaveformLayer"), TEXT("UpdateGripLayer"),
		TEXT("StopGripLayer"), TEXT("IsGripLayerPlaying")})
	{
		const UFunction* Function = Player->GetClass()->FindFunctionByName(Name);
		TestTrue(Name, Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) &&
			Function->FindPropertyByName(TEXT("Layer")));
#if WITH_METADATA
		TestTrue(TEXT("Owner defaults to Self"), Function && Function->GetMetaData(TEXT("DefaultToSelf")) == TEXT("Owner"));
#endif
	}
	FGripMixer Mix;
	TestTrue(TEXT("Malformed clips rejected"), Mix.Add(Player, {Bad, 0.f}, {}, Layer) == Invalid &&
		Mix.Add(Player, {.2f}, {}, Layer) == Invalid && Mix.Add(Player, {}, {}, Layer) == Invalid);
	return true;
}
}
#endif
