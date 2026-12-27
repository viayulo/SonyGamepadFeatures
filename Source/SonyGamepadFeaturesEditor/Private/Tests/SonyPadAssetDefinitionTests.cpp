#if WITH_DEV_AUTOMATION_TESTS

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "AssetTypeCategories.h"
#include "ClassIconFinder.h"
#include "Containers/Array.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/DataAsset.h"
#include "Factories/Factory.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "IAssetTools.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AssetCategoryPath.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SonyGamepadTester.h"
#include "SonyPadAssetDefinitions.h"
#include "SonyPadFeedback.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadTriggerEffect.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateIconFinder.h"
#include "ToolMenu.h"
#include "ToolMenuContext.h"
#include "ToolMenus.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SAssetMenuIcon.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace SonyPad::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetDefinitionsTest, "SonyGamepadFeatures.Editor.AssetDefinitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetDefinitionsTest::RunTest(const FString&)
{
	auto& Tools = IAssetTools::Get();
	const auto Factories = Tools.GetNewAssetFactories();
	const FName Input = EAssetCategoryPaths::Input.GetCategory();
	const bool bMenu = FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureAssetMenu"));
	const bool bCapture = (bMenu || FParse::Param(FCommandLine::Get(), TEXT("SonyPadCaptureAssets"))) &&
		FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));
	TSharedPtr<SWidget> AssetMenu;
	const auto Icons = SNew(SHorizontalBox);
	struct FAssetCase
	{
		UClass* Type;
		const TCHAR* DefaultName;
	};
	const FAssetCase Assets[]{
		{USonyPadHapticEffect::StaticClass(), TEXT("SHE_New")},
		{USonyPadHapticMix::StaticClass(), TEXT("SHM_New")},
		{USonyPadTriggerEffectAsset::StaticClass(), TEXT("STE_New")},
		{USonyPadFeedback::StaticClass(), TEXT("SF_New")}
	};
	for (const auto& [Type, DefaultName] : Assets)
	{
		AddInfo(Type->GetName());
		const UAssetDefinition* Definition = UAssetDefinitionRegistry::Get()->GetAssetDefinitionForClass(Type);
		if (!TestTrue(TEXT("Exact definition registered"), Definition && Definition->IsA<UAssetDefinition_SonyPad>() &&
			Definition->GetAssetClass().Get() == Type)) { continue; }
		const auto Categories = Definition->GetAssetCategories();
		TestTrue(TEXT("Only registered under Input"), Categories.Num() == 1 && Categories[0].GetCategory() == Input);

		const auto Matches = Factories.FilterByPredicate([Type](const UFactory* Factory)
			{ return Factory->GetSupportedClass() == Type; });
		if (!TestEqual(TEXT("One creation menu entry"), Matches.Num(), 1) ||
			!TestTrue(TEXT("Dedicated factory"), Matches[0]->IsA<USonyPadAssetFactory>())) { continue; }
		auto* Factory = NewObject<UFactory>(GetTransientPackage(), Matches[0]->GetClass());
		const uint32 Menu = Factory->GetMenuCategories();
		const auto InputBit = Tools.FindAdvancedAssetCategory(Input);
		TestTrue(TEXT("Content Browser resolves the Input menu"), InputBit != EAssetTypeCategories::Misc && Menu == InputBit);
		const auto Paths = Factory->GetAssetMenuPathsForCategory(Input);
		if (TestEqual(TEXT("One creation path under Input"), Paths.Num(), 1))
		{
			TArray<FCategoryPath> SubCategories;
			Paths[0].GetSubCategoriesInfo(SubCategories);
			TestTrue(TEXT("Sony Gamepad section directly under Input"), SubCategories.Num() == 1 &&
				Paths[0].GetSubCategory() == TEXT("Sony Gamepad") && SubCategories[0].GetCategoryMenuType() == ECategoryMenuType::Section);
		}
		TestTrue(TEXT("Designer label and tooltip"), Factory->GetDisplayName().EqualTo(Type->GetDisplayNameText()) &&
			!Factory->GetToolTip().IsEmpty());
		TestEqual(TEXT("Default new asset name"), *Factory->GetDefaultNewAssetName(), DefaultName);
		if (!TestTrue(TEXT("Create directly"), Factory->ConfigureProperties())) { continue; }
		const auto* Example = Factory->FactoryCreateNew(Type, GetTransientPackage(), NAME_None, RF_Transient, nullptr, nullptr);
		if (!TestTrue(TEXT("Typed and undoable"), Example && Example->GetClass() == Type &&
			Example->HasAllFlags(RF_Transient | RF_Transactional))) { continue; }
		const FAssetData Data{Example};
		auto* Context = NewObject<UContentBrowserAssetContextMenuContext>();
		Context->SelectedAssets.Add(Data);
		Context->CommonClass = Type;
		Context->CommonAssetDefinition = Definition;
		Context->bCanBeModified = true;
		Context->bContainsUnsupportedAssets = false;
		const FName MenuName{*(TEXT("ContentBrowser.AssetContextMenu.") + Type->GetName())};
		const auto Generate = [MenuName, Context]() { return UToolMenus::Get()->GenerateMenu(MenuName, FToolMenuContext{Context}); };
		const auto* Single = Generate();
		TestTrue(TEXT("Single-asset menu offers preview and the standard editor"),
			Single && Single->GetSectionName(TEXT("SonyPadPreview")) == TEXT("GetAssetActions") &&
			Single->GetSectionName(TEXT("SonyPadDetails")) == TEXT("GetAssetActions"));
		if (bCapture && bMenu && Type == USonyPadFeedback::StaticClass())
		{
			AssetMenu = UToolMenus::Get()->GenerateWidget(MenuName, FToolMenuContext{Context});
		}
		Context->SelectedAssets.Add(Data);
		const auto* Multiple = Generate();
		TestTrue(TEXT("Multi-select cannot play an arbitrary asset"), Multiple && Multiple->GetSectionName(TEXT("SonyPadPreview")).IsNone());
		TestTrue(TEXT("Asset view matches the menu"), Definition->GetAssetDisplayName(Data).EqualTo(Factory->GetDisplayName()) &&
			!Definition->GetAssetDescription(Data).IsEmpty());

		const auto CheckBrush = [Type](const FSlateBrush* Brush, const TCHAR* Suffix, float Size)
		{
			if (!Brush || Brush->GetImageType() != ESlateBrushImageType::Vector || Brush->GetImageSize().X != Size) { return false; }
			const FString Path = Brush->GetResourceName().ToString();
			return Path.EndsWith(TEXT("/") + Type->GetName() + Suffix) && FPaths::FileExists(Path);
		};
		const FSlateBrush* Thumbnail = FClassIconFinder::FindThumbnailForClass(Type);
		TestTrue(TEXT("Small icon"), CheckBrush(FSlateIconFinder::FindIconBrushForClass(Type), TEXT(".svg"), 16.f));
		TestTrue(TEXT("Large thumbnail"), CheckBrush(Thumbnail, TEXT("_64.svg"), 64.f));
		if (bCapture && !bMenu)
		{
			Icons->AddSlot().AutoWidth().Padding(14, 8)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 12)[SNew(SImage).Image(Thumbnail)]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()[SNew(SAssetMenuIcon, Type)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0)
					[SNew(STextBlock).Text(Factory->GetDisplayName())]
				]
			];
		}
	}
	if (bCapture)
	{
		if (bMenu && !TestTrue(TEXT("Content Browser menu generated"), AssetMenu.IsValid())) { return false; }
		const auto Panel = SNew(SBorder).Padding(12)[bMenu ? AssetMenu.ToSharedRef() : StaticCastSharedRef<SWidget>(Icons)];
		const auto Window = SNew(SWindow).SizingRule(ESizingRule::Autosized).CreateTitleBar(false)[Panel];
		FSlateApplication::Get().AddWindow(Window);
		ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Window, Panel, bMenu]()
		{
			TArray<FColor> Pixels;
			FIntVector Size{};
			if (TestTrue(TEXT("Render asset icons"), FSlateApplication::Get().TakeScreenshot(Panel, Pixels, Size)))
			{
				for (auto& Pixel : Pixels) { Pixel.A = 255; }
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
				const FString Path = FPaths::ProjectLogDir() / (bMenu ? TEXT("SonyGamepadAssetMenu.png") : TEXT("SonyGamepadAssets.png"));
				TestTrue(TEXT("Write icon preview"), FFileHelper::SaveArrayToFile(Png, *Path));
			}
			Window->RequestDestroyWindow();
		}, .5f));
	}
	return true;
}
}

namespace SonyPad
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetWorkspaceTest, "SonyGamepadFeatures.Editor.AssetWorkspaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetWorkspaceTest::RunTest(const FString&)
{
	using EWorkspace = SSonyGamepadTester::EWorkspace;
	const FName Id{TEXT("SonyGamepadFeatures.Tester")};
	const auto Manager = FGlobalTabmanager::Get();
	if (!FApp::CanEverRender() || Manager->FindExistingLiveTab(Id))
	{
		AddInfo(TEXT("Run with rendering and no existing tester tab to exercise the workspace handoff."));
		return true;
	}
	const auto Open = [this](UDataAsset* Asset)
	{
		const auto* Definition = UAssetDefinitionRegistry::Get()->GetAssetDefinitionForClass(Asset->GetClass());
		const FAssetData Data{Asset};
		FAssetOpenArgs Args;
		Args.OpenMethod = EAssetOpenMethod::Edit;
		Args.Assets = MakeArrayView(&Data, 1);
		return TestTrue(TEXT("Single asset opens in the tester"), Definition && !Definition->ShouldFindEditorForAsset() &&
			Definition->OpenAssets(Args) == EAssetCommandResult::Handled);
	};
	auto* Grip = NewObject<USonyPadHapticEffect>();
	auto* Mix = NewObject<USonyPadHapticMix>();
	auto* Trigger = NewObject<USonyPadTriggerEffectAsset>();
	auto* Feedback = NewObject<USonyPadFeedback>();
	Grip->Settings.Pan = .25f;
	Trigger->Settings.Target = ESonyPadTriggerTarget::Right;
	Feedback->Settings.TriggerEffect = Trigger;
	Feedback->Settings.HapticEffect = Grip;
	if (!Open(Grip)) { return false; }
	const auto Tab = Manager->FindExistingLiveTab(Id);
	if (!TestTrue(TEXT("Tab was created"), Tab.IsValid())) { return false; }
	const auto Panel = StaticCastSharedRef<SSonyGamepadTester>(Tab->GetContent());
	TestTrue(TEXT("Grip Haptics uses the selected source"), Panel->Workspace == EWorkspace::Grips &&
		Panel->Grip.GetAsset() == Grip && Panel->Grip.Settings == Grip->Settings);
	Panel->Grip.Settings.Pan = -.5f;
	TestTrue(TEXT("New empty mix opens for authoring"), Open(Mix) && Panel->Workspace == EWorkspace::Mixer &&
		Panel->Mix.GetAsset() == Mix && Panel->Mix.Layers.IsEmpty());
	TestTrue(TEXT("Triggers open in Triggers & Effects"), Open(Trigger) && Panel->Workspace == EWorkspace::Outputs &&
		Panel->Trigger.GetAsset() == Trigger && Panel->Trigger.Settings == Trigger->Settings);
	TestTrue(TEXT("Feedback opens at the selected asset"), Open(Feedback) && Panel->Workspace == EWorkspace::Feedback &&
		Panel->Feedback.GetAsset() == Feedback && Panel->Feedback.bTimelineValid);
	Panel->Feedback.SetCursor(.05f);
	TestTrue(TEXT("Reopening preserves unsaved edits and the timeline cursor"),
		Panel->Feedback.SetTriggerScale(.5f) && Open(Feedback) && Panel->Feedback.Cursor == .05f &&
		Panel->Feedback.Settings().TriggerScale == .5f && Panel->Feedback.Undo());
	TestTrue(TEXT("A working copy survives a return from another asset"), Open(Grip) &&
		Panel->Grip.Settings.Pan == -.5f && Grip->Settings.Pan == .25f);
	Panel->Grip.Load(Grip);
	Grip->Settings.Pan = .8f;
	TestTrue(TEXT("A clean copy refreshes from Details"), Open(Grip) && Panel->Grip.Settings.Pan == .8f);
	TestTrue(TEXT("All opens reuse one tab without playing"), Manager->FindExistingLiveTab(Id) == Tab &&
		!Panel->HasPreviewSession());
	Panel->Feedback.Load(nullptr);
	Panel->Grip.Load(nullptr);
	Tab->RequestCloseTab();
	return true;
}
}
#endif
