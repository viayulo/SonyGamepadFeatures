#if WITH_DEV_AUTOMATION_TESTS

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "AssetThumbnail.h"
#include "Engine/DataAsset.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Input/Events.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "SonyGamepadTypes.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadPlots.h"
#include "SonyPadThumbnailRenderer.h"
#include "SonyPadTriggerEffect.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FThumbnailTest, "SonyGamepadFeatures.Editor.Thumbnails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FThumbnailTest::RunTest(const FString&)
{
	auto* Grip = NewObject<USonyPadHapticEffect>();
	auto* Trigger = NewObject<USonyPadTriggerEffectAsset>();
	auto* Mix = NewObject<USonyPadHapticMix>();
	auto* Feedback = NewObject<USonyPadFeedback>();
	UDataAsset* Assets[]{Grip, Trigger, Mix, Feedback};
	for (const auto* Asset : Assets)
	{
		const auto* Definition = UAssetDefinitionRegistry::Get()->GetAssetDefinitionForClass(Asset->GetClass());
		FAssetActionThumbnailOverlayInfo Overlay;
		if (!TestTrue(TEXT("Thumbnail has an action"), Definition && Definition->GetThumbnailActionOverlay(FAssetData{Asset}, Overlay)))
		{
			return false;
		}
		TestTrue(TEXT("Idle thumbnail offers one-click preview"), Overlay.ActionButtonArgs._OnClicked.IsBound() &&
			!Overlay.ActionButtonArgs._ToolTipText.Get().IsEmpty() && Overlay.IsActionPlayingDelegate.IsBound() &&
			!Overlay.IsActionPlayingDelegate.Execute());
		const FAssetData Unloaded{TEXT("/Temp/SonyPadUnloaded"), TEXT("/Temp"), TEXT("SonyPadUnloaded"), Asset->GetClass()->GetClassPathName()};
		FAssetActionThumbnailOverlayInfo UnloadedOverlay;
		TestTrue(TEXT("Unloaded asset offers Play without loading a package"), Definition->GetThumbnailActionOverlay(Unloaded, UnloadedOverlay) &&
			UnloadedOverlay.IsActionPlayingDelegate.IsBound() && !UnloadedOverlay.IsActionPlayingDelegate.Execute() && !Unloaded.IsAssetLoaded());
	}

	Grip->Settings.Preset = ESonyPadGripPreset::Rain;
	Grip->Settings.Strength = .95f;
	Trigger->Settings.bSeparateRight = true;
	Trigger->Settings.Effect.Preset = ESonyPadTriggerPreset::Rifle;
	Trigger->Settings.RightEffect.Preset = ESonyPadTriggerPreset::Pulse;
	Trigger->Settings.Duration = .35f;
	FSonyPadTriggerEffect L, R;
	if (!TestTrue(TEXT("Split trigger resolves"), Trigger->Settings.Resolve(L, R))) { return false; }
	const FTriggerCurve Weapon{L}, Vibration{R};
	TestTrue(TEXT("Resistance breaks after the weapon zone"), Weapon.bWeapon && Weapon.Force(0) == 0.f &&
		Weapon.Force(Weapon.Start) < Weapon.Force(Weapon.End) && Weapon.Force(9) == 0.f);
	TestTrue(TEXT("Vibration starts at the authored zone"), Vibration.bVib && Vibration.Force(Vibration.Start) > 0.f);

	for (int32 I = 0; I < 4; ++I)
	{
		auto& Layer = Mix->Layers.AddDefaulted_GetRef();
		Layer.bLoop = true;
		Layer.Timing.StartDelaySeconds = I * .32f;
		Layer.Timing.DurationSeconds = I % 2 ? .46f : .84f;
		Layer.Timing.FadeInSeconds = .08f;
		Layer.Timing.FadeOutSeconds = .15f;
	}
	Mix->Speaker.Samples.SetNumZeroed(24000);
	Mix->Speaker.Timing.StartDelaySeconds = .28f;
	auto& Settings = Feedback->Settings;
	Settings.HapticMix = Mix;
	Settings.TriggerEffect = Trigger;
	Settings.AudioDelaySeconds = .15f;
	for (int32 I = 1; I <= 2; ++I)
	{
		auto& Cue = Settings.TriggerCues.AddDefaulted_GetRef();
		Cue.TriggerEffect = Trigger;
		Cue.StartSeconds = I * .61f;
		Cue.DurationSeconds = .2f * I;
		if (I == 1) { Cue.Style.Color = ESonyPadLayerColor::Pink; }
	}
	TestTrue(TEXT("Sample timeline is valid"), Settings.IsValid());
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Run with rendering for pixel comparisons and the optional thumbnail capture."));
		return true;
	}

	const auto Render = [this](UDataAsset* Asset, int32 Size = 128)
	{
		FObjectThumbnail Image;
		ThumbnailTools::RenderThumbnail(Asset, Size, Size, ThumbnailTools::EThumbnailTextureFlushMode::NeverFlush, nullptr, &Image);
		TestEqual(TEXT("Requested BGRA thumbnail size"), Image.GetUncompressedImageData().Num(), Size * Size * 4);
		return Image.GetUncompressedImageData();
	};
	for (auto* Asset : Assets)
	{
		const auto* Info = UThumbnailManager::Get().GetRenderingInfo(Asset);
		if (!TestTrue(TEXT("Registered, non-realtime renderer"), Info && Info->Renderer &&
			Info->Renderer->IsA<USonyPadThumbnailRenderer>() &&
			Info->Renderer->GetThumbnailRenderFrequency(Asset) == EThumbnailRenderFrequency::OnPropertyChange)) { return false; }
	}
	const auto Wave = Render(Grip);
	Grip->Settings.Pan = 1.f;
	TestTrue(TEXT("Waveform reflects pan"), Render(Grip) != Wave);
	Grip->Settings.Pan = 0.f;
	auto* Pair = NewObject<USonyPadHapticEffect>();
	Pair->Settings.Source = ESonyPadHapticSource::Wave;
	Pair->Settings.GripSamples.SetNumZeroed(9600);
	Pair->Settings.SpeakerSamples.SetNumZeroed(4800);
	Pair->Settings.SpeakerVolume = 1.f;
	Pair->Settings.GripSamples[4801] = 1.f;
	Pair->Settings.SpeakerSamples[2400] = -1.f;
	const auto Baseline = Render(Pair, 64);
	Pair->Settings.SpeakerSamples.Last() = 1.f;
	const auto SpeakerPeak = Render(Pair, 64);
	TestTrue(TEXT("Compact speaker trace preserves the final transient"), SpeakerPeak != Baseline);
	Pair->Settings.GripSamples[1] = -1.f;
	TestTrue(TEXT("Compact grip trace preserves the first transient"), Render(Pair, 64) != SpeakerPeak);
	const auto Curves = Render(Trigger);
	Trigger->Settings.Duration = 3.f;
	TestTrue(TEXT("Duration label changes independently of the curves"), Render(Trigger) != Curves);
	Trigger->Settings.Duration = .35f;
	Trigger->Settings.bSeparateRight = false;
	TestTrue(TEXT("Independent R2 curve is visible"), Render(Trigger) != Curves);
	Trigger->Settings.bSeparateRight = true;
	const auto Layers = Render(Mix);
	Mix->Layers[1].bMute = true;
	TestTrue(TEXT("Muted row changes color"), Render(Mix) != Layers);
	Mix->Layers[1].bMute = false;
	const auto Cues = Render(Feedback);
	Settings.TriggerCues[0].StartSeconds += .12f;
	TestTrue(TEXT("Cue timing moves the clip"), Render(Feedback) != Cues);
	Settings.TriggerCues[0].StartSeconds -= .12f;
	TestTrue(TEXT("Unassigned sources have a distinct fallback"), Render(NewObject<USonyPadFeedback>()) != Cues);
	TestTrue(TEXT("Empty mix has a distinct fallback"), Render(NewObject<USonyPadHapticMix>()) != Layers);

	if (FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureThumbnails")) && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
	{
		const auto Panel = SNew(SHorizontalBox);
		int32 TileSize = 224;
		FParse::Value(FCommandLine::Get(), TEXT("SonyPadThumbnailSize="), TileSize);
		TileSize = FMath::Clamp(TileSize, 48, 320);
		FAssetThumbnailConfig Config;
		Config.ThumbnailLabel = EThumbnailLabel::NoLabel;
		Config.AllowAssetSpecificThumbnailOverlay = true;
		Config.bAllowRealTimeOnHovered = false;
		TArray<TStrongObjectPtr<UDataAsset>> KeepAlive;
		for (auto* Asset : Assets)
		{
			KeepAlive.Emplace(Asset);
			const auto Thumb = MakeShared<FAssetThumbnail>(Asset, TileSize, TileSize, UThumbnailManager::Get().GetSharedThumbnailPool());
			const auto Tile = Thumb->MakeThumbnailWidget(Config);
			if (Asset == Mix) { Tile->OnMouseEnter(Tile->GetCachedGeometry(), FPointerEvent{}); }
			Panel->AddSlot().AutoWidth().Padding(5)[SNew(SBox).WidthOverride(TileSize).HeightOverride(TileSize)[Tile]];
		}
		const auto Window = SNew(SWindow).SizingRule(ESizingRule::Autosized).CreateTitleBar(false)[SNew(SBorder).Padding(5)[Panel]];
		FSlateApplication::Get().AddWindow(Window);
		ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Panel, Window, KeepAlive]()
		{
			TArray<FColor> Pixels;
			FIntVector Size{};
			if (TestTrue(TEXT("Capture native thumbnail widgets"), FSlateApplication::Get().TakeScreenshot(Panel, Pixels, Size)))
			{
				for (auto& Pixel : Pixels) { Pixel.A = 255; }
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
				const FString Path = FPaths::ProjectLogDir() / TEXT("SonyGamepadThumbnails.png");
				TestTrue(TEXT("Save thumbnail capture"), FFileHelper::SaveArrayToFile(Png, *Path));
			}
			Window->RequestDestroyWindow();
		}, .8f));
	}
	return true;
}
}
#endif
