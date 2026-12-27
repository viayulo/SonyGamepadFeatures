#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/DataAsset.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Color.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadThumbnailRefresh.h"
#include "SonyPadThumbnailRenderer.h"
#include "SonyPadTriggerEffect.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "ToolMenu.h"
#include "ToolMenuContext.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SWindow.h"

namespace SonyPad::Tests
{
namespace
{
// Separate in-memory packages exercise asset identity and dirty state without saving project content.
struct FThumbnailFixtures
{
	TArray<TStrongObjectPtr<UDataAsset>> Assets;
	USonyPadTriggerEffectAsset* Primary = Add<USonyPadTriggerEffectAsset>();
	USonyPadTriggerEffectAsset* Additional = Add<USonyPadTriggerEffectAsset>();
	USonyPadHapticEffect* Grip = Add<USonyPadHapticEffect>();
	USonyPadHapticMix* Mix = Add<USonyPadHapticMix>();
	USonyPadFeedback* Sequence = Add<USonyPadFeedback>();
	USonyPadFeedback* Other = Add<USonyPadFeedback>();
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Tile;
	TArray<FColor> Before;

	template <class T>
	[[nodiscard]] T* Add()
	{
		const FString Name = TEXT("SonyPadThumbnail_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		auto* Package = CreatePackage(*(TEXT("/Temp/") + Name));
		Package->SetPackageFlags(PKG_NewlyCreated);
		auto* Asset = NewObject<T>(Package, FName{*Name}, RF_Public);
		Assets.Emplace(Asset);
		return Asset;
	}

	FThumbnailFixtures()
	{
		Primary->Settings.Duration = .25f;
		Additional->Settings.Duration = .125f;
		auto& Layer = Mix->Layers.AddDefaulted_GetRef();
		Layer.bLoop = true;
		Layer.Timing.DurationSeconds = 1.5f;
		Sequence->Settings.TriggerEffect = Primary;
		Sequence->Settings.HapticMix = Mix;
		auto& Cue = Sequence->Settings.TriggerCues.AddDefaulted_GetRef();
		Cue.StartSeconds = .5f;
		Cue.TriggerEffect = Additional;
		Other->Settings.TriggerEffect = Primary;
		Other->Settings.HapticEffect = Grip;
	}

	~FThumbnailFixtures()
	{
		if (Window) { Window->RequestDestroyWindow(); }
		for (const auto& Asset : Assets)
		{
			Asset->GetOutermost()->SetDirtyFlag(false);
			Thumbnails::Release(Asset->GetOutermost());
			Asset->ClearFlags(RF_Public);
			Asset->SetFlags(RF_Transient);
		}
	}

	[[nodiscard]] static bool IsStale(UObject* Asset)
	{
		const auto* Image = ThumbnailTools::GetThumbnailForObject(Asset);
		return Image && Image->IsDirty();
	}

	[[nodiscard]] static bool Cache(UObject* Asset)
	{
		const auto* Image = ThumbnailTools::GenerateThumbnailForObjectToSaveToDisk(Asset);
		return Image && !Image->IsEmpty() && !Image->IsDirty();
	}

	void ShowTile()
	{
		const auto Thumb = MakeShared<FAssetThumbnail>(Sequence, 192, 192, UThumbnailManager::Get().GetSharedThumbnailPool());
		FAssetThumbnailConfig Config;
		Config.ThumbnailLabel = EThumbnailLabel::NoLabel;
		Config.bAllowRealTimeOnHovered = false;
		Tile = SNew(SBox).WidthOverride(192).HeightOverride(192)[Thumb->MakeThumbnailWidget(Config)];
		Window = SNew(SWindow).SizingRule(ESizingRule::Autosized).CreateTitleBar(false)[Tile.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}

	[[nodiscard]] bool Capture(TArray<FColor>& Pixels) const
	{
		FIntVector Size{};
		return FSlateApplication::Get().TakeScreenshot(Tile.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty();
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRegenerationTest, "SonyGamepadFeatures.Editor.ThumbnailRegeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRegenerationTest::RunTest(const FString&)
{
	auto* Context = NewObject<UContentBrowserAssetContextMenuContext>();
	Context->bCanBeModified = true;
	Context->CommonClass = UDataAsset::StaticClass();
	// Invoke the registered extension in isolation. Other root menu extensions need a real file view.
	const auto* Menu = UToolMenus::Get()->FindMenu(TEXT("ContentBrowser.AssetContextMenu"));
	TestTrue(TEXT("Registered batch action on the common asset menu"),
		Menu && Menu->GetSectionName(TEXT("SonyPadThumbnailActions")) == TEXT("GetAssetActions"));
	const auto HasEntry = [Context]()
	{
		FToolMenuSection Section;
		Section.Context.AddObject(Context);
		Thumbnails::AddRegenerateEntry(Section);
		return Section.FindEntry(TEXT("SonyPadRegenerateThumbnails")) != nullptr;
	};
	Context->SelectedAssets.Emplace(TEXT("/Temp/Unrelated"), TEXT("/Temp"), TEXT("Unrelated"), UDataAsset::StaticClass()->GetClassPathName());
	TestFalse(TEXT("No action for unrelated assets"), HasEntry());
	Context->SelectedAssets.Emplace(TEXT("/Temp/Unloaded"), TEXT("/Temp"), TEXT("Unloaded"), USonyPadFeedback::StaticClass()->GetClassPathName());
	TestTrue(TEXT("Building a mixed menu does not load packages"), HasEntry() && !Context->SelectedAssets.Last().IsAssetLoaded());
	Context->bCanBeModified = false;
	TestFalse(TEXT("Read-only selections have no modifying action"), HasEntry());
	Context->bCanBeModified = true;
	Context->SelectedAssets.Pop();
	FThumbnailFixtures Data;
	auto& Selection = Context->SelectedAssets;
	const FAssetData Unrelated = Selection.Pop();
	Context->CommonClass = USonyPadFeedback::StaticClass();
	Selection.Emplace(Data.Sequence);
	TestTrue(TEXT("Single Sony asset offers regeneration"), HasEntry());
	Selection.Emplace(Data.Other);
	TestTrue(TEXT("Same-type selection offers regeneration"), HasEntry());
	Selection.Reset();
	Context->CommonClass = UObject::StaticClass();
	Selection.Add(Unrelated);
	for (UDataAsset* Asset : TArray<UDataAsset*>{Data.Sequence, Data.Grip, Data.Mix, Data.Primary, Data.Sequence})
	{
		Selection.Emplace(Asset);
	}
	TestTrue(TEXT("Mixed Sony selection offers regeneration"), HasEntry());
	const auto Result = Thumbnails::Regenerate(Selection);
	TestEqual(TEXT("Only distinct supported assets count"), Result.Requested, 4);
	if (!FApp::CanEverRender())
	{
		TestTrue(TEXT("Headless regeneration leaves packages alone"), !Result.Regenerated && !Data.Sequence->GetOutermost()->IsDirty());
		return true;
	}
	TestTrue(TEXT("Rebuilt all four types"), !Result.bCancelled && Result.Regenerated == 4);
	for (const auto& Asset : Data.Assets)
	{
		const bool bSelected = Asset.Get() != Data.Other && Asset.Get() != Data.Additional;
		TestEqual(TEXT("Only selected packages await saving"), Asset->GetOutermost()->IsDirty(), bSelected);
		const auto* Image = ThumbnailTools::GetThumbnailForObject(Asset.Get());
		TestEqual(TEXT("Only selected assets have fresh cached pixels"), Image && !Image->IsDirty() && !Image->IsEmpty(), bSelected);
	}
	TestTrue(TEXT("Original references are intact"), Data.Sequence->Settings.HapticMix == Data.Mix &&
		Data.Sequence->Settings.TriggerCues[0].TriggerEffect == Data.Additional);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReferenceRefreshTest, "SonyGamepadFeatures.Editor.ThumbnailReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FReferenceRefreshTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Reference invalidation and tile comparison need rendering."));
		return true;
	}
	const auto Data = MakeShared<FThumbnailFixtures>();
	if (!TestTrue(TEXT("Cache both initial timelines"), Data->Cache(Data->Sequence) && Data->Cache(Data->Other))) { return false; }
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))) { Data->ShowTile(); }

	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		if (Data->Tile) { TestTrue(TEXT("Capture the initial tile"), Data->Capture(Data->Before)); }
		Data->Additional->Settings.Duration = .875f;
		FPropertyChangedEvent Drag{nullptr, EPropertyChangeType::Interactive};
		Data->Additional->PostEditChangeProperty(Drag);
	}, .5f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		TestFalse(TEXT("Slider movement waits for commit"), Data->IsStale(Data->Sequence));
		Data->Additional->PostEditChange();
	}, .1f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		TestTrue(TEXT("Additional cue invalidates its own sequence"), Data->IsStale(Data->Sequence) && !Data->IsStale(Data->Other));
		TestFalse(TEXT("Automatic invalidation leaves the package clean"), Data->Sequence->GetOutermost()->IsDirty());
		if (Data->Tile)
		{
			TArray<FColor> After;
			TestTrue(TEXT("Visible tile changes without reopening"), Data->Capture(After) &&
				Data->Before.Num() == After.Num() && Data->Before != After);
			Data->Window->RequestDestroyWindow();
			Data->Window.Reset();
			Data->Tile.Reset();
		}
		TestTrue(TEXT("Rebuild after cue change"), Data->Cache(Data->Sequence));
		Data->Grip->Settings.Preset = ESonyPadGripPreset::Wind;
		Data->Grip->PostEditChange();
	}, .5f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		TestTrue(TEXT("Individual effect invalidates just its user"), !Data->IsStale(Data->Sequence) && Data->IsStale(Data->Other));
		TestTrue(TEXT("Rebuild after grip change"), Data->Cache(Data->Other));
		Data->Mix->Layers[0].Timing.StartDelaySeconds = .25f;
		Data->Mix->PostEditChange();
	}, .1f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		TestTrue(TEXT("Mix edit follows the live link"), Data->IsStale(Data->Sequence) && !Data->IsStale(Data->Other));
		Data->Sequence->Settings.TriggerCues.Reset();
		Data->Sequence->PostEditChange();
		TestTrue(TEXT("Cache the edited sequence"), Data->Cache(Data->Sequence));
		Data->Additional->PostEditChange();
	}, .1f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		TestFalse(TEXT("Removed cues no longer invalidate the sequence"), Data->IsStale(Data->Sequence));
		Data->Primary->Settings.Duration = .3f;
		Data->Primary->PostEditChange();
	}, .1f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Data]()
	{
		TestTrue(TEXT("Shared primary trigger refreshes both users"), Data->IsStale(Data->Sequence) && Data->IsStale(Data->Other));
	}, .1f));
	return true;
}

// Exercise the real Asset Registry and async loader only in an isolated, opted-in editor run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnloadedThumbnailTest, "SonyGamepadFeatures.Editor.ThumbnailUnloaded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnloadedThumbnailTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender() || !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) ||
		!FParse::Param(FCommandLine::Get(), TEXT("SonyPadTestThumbnailPackages")))
	{
		AddInfo(TEXT("Use -RenderOffscreen -SonyPadTestThumbnailPackages for the disposable package test."));
		return true;
	}
	struct FPackages
	{
		const FString Id = TEXT("SonyPadThumb_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Root = TEXT("/") + Id + TEXT("/");
		const FString Directory = FPaths::AutomationTransientDir() / Id + TEXT("/");
		TArray<FString> Names, Files;
		FAssetData Sequence;
		bool bMounted = false;

		[[nodiscard]] static bool Unload(const TArray<UPackage*>& Packages)
		{
			UPackageTools::FUnloadPackageParams Params{Packages};
			Params.bResetTransBuffer = false;
			return UPackageTools::UnloadPackages(Params);
		}

		~FPackages()
		{
			if (!bMounted) { return; }
			TArray<UPackage*> Loaded;
			for (const FString& Name : Names)
			{
				if (auto* Package = FindPackage(nullptr, *Name))
				{
					Package->SetDirtyFlag(false);
					Loaded.Add(Package);
				}
			}
			if (!Loaded.IsEmpty()) { (void)Unload(Loaded); }
			FPackageName::UnRegisterMountPoint(Root, Directory);
			for (const FString& File : Files) { IFileManager::Get().Delete(*File); }
			IFileManager::Get().DeleteDirectory(*Directory);
		}
	};
	const auto Scratch = MakeShared<FPackages>();
	AddInfo(FString::Printf(TEXT("Scratch packages only, Grip, Trigger and Feedback under %s"), *Scratch->Directory));
	auto& Files = IFileManager::Get();
	if (Files.DirectoryExists(*Scratch->Directory) || !Files.MakeDirectory(*Scratch->Directory, true)) { return false; }
	Scratch->bMounted = FPackageName::RegisterMountPoint(Scratch->Root, Scratch->Directory).IsValid();
	if (!TestTrue(TEXT("Scratch content mount"), Scratch->bMounted)) { return false; }
	const auto Make = [&Scratch]<class T>(const TCHAR* Name)
	{
		const FString& Path = Scratch->Names.Add_GetRef(Scratch->Root + Name);
		auto* Package = CreatePackage(*Path);
		Package->SetPackageFlags(PKG_NewlyCreated);
		return NewObject<T>(Package, FName{Name}, RF_Public | RF_Standalone);
	};
	auto* Grip = Make.operator()<USonyPadHapticEffect>(TEXT("Grip"));
	auto* Trigger = Make.operator()<USonyPadTriggerEffectAsset>(TEXT("Trigger"));
	auto* Feedback = Make.operator()<USonyPadFeedback>(TEXT("Feedback"));
	Feedback->Settings.HapticEffect = Grip;
	Feedback->Settings.TriggerEffect = Trigger;
	Scratch->Sequence = FAssetData{Feedback};
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public;
	for (UDataAsset* Asset : TArray<UDataAsset*>{Grip, Trigger, Feedback})
	{
		const FString& Filename = Scratch->Files.Add_GetRef(Scratch->Directory + Asset->GetName() + FPackageName::GetAssetPackageExtension());
		if (!TestTrue(TEXT("Save only the test package"), FThumbnailFixtures::Cache(Asset) &&
			UPackage::SavePackage(Asset->GetOutermost(), Asset, *Filename, Args))) { return false; }
	}
	IAssetRegistry::GetChecked().ScanFilesSynchronous(Scratch->Files, true);
	if (!TestTrue(TEXT("Unload the saved sequence"), FPackages::Unload({Feedback->GetOutermost()}) && !Scratch->Sequence.IsAssetLoaded()))
	{
		return false;
	}
	Trigger->Settings.Duration = 1.5f;
	Trigger->PostEditChange();
	const double Start = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Scratch, Start, Args]()
	{
		auto* Loaded = Scratch->Sequence.FastGetAsset();
		const auto* Info = Loaded ? UThumbnailManager::Get().GetRenderingInfo(Loaded) : nullptr;
		const bool bRefreshed = Info && Info->Renderer &&
			Info->Renderer->GetThumbnailRenderFrequency(Loaded) == EThumbnailRenderFrequency::Realtime;
		if (!bRefreshed && FPlatformTime::Seconds() - Start < 5.) { return false; }
		TestTrue(TEXT("Registry locates the unloaded Feedback and queues a fresh tile"), bRefreshed);
		TestTrue(TEXT("Async refresh keeps the package clean"), Loaded && !Loaded->GetOutermost()->IsDirty());
		if (bRefreshed)
		{
			FObjectThumbnail Previous;
			TestTrue(TEXT("Saved thumbnail still present"), ThumbnailTools::LoadThumbnailFromPackage(Scratch->Sequence, Previous));
			const auto Result = Thumbnails::Regenerate(MakeArrayView(&Scratch->Sequence, 1));
			TestTrue(TEXT("Batch stages the selected package"), Result.Regenerated == 1 && Loaded->GetOutermost()->IsDirty());
			FObjectThumbnail BeforeSave;
			TestTrue(TEXT("Regeneration did not save the package"), ThumbnailTools::LoadThumbnailFromPackage(Scratch->Sequence, BeforeSave) &&
				Previous.GetUncompressedImageData() == BeforeSave.GetUncompressedImageData());
			FObjectThumbnail Saved;
			TestTrue(TEXT("Manual save persists the new timeline"), UPackage::SavePackage(Loaded->GetOutermost(), Loaded, *Scratch->Files.Last(), Args) &&
				ThumbnailTools::LoadThumbnailFromPackage(Scratch->Sequence, Saved) && !Saved.IsEmpty() &&
				Saved.GetUncompressedImageData() != Previous.GetUncompressedImageData());
			TestTrue(TEXT("Successful save restores normal thumbnail caching"),
				Info->Renderer->GetThumbnailRenderFrequency(Loaded) == EThumbnailRenderFrequency::OnPropertyChange);
		}
		return true;
	}));
	return true;
}
}
#endif
