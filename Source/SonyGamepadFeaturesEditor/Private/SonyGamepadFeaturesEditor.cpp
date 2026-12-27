#include "SonyGamepadTester.h"

#include "AssetRegistry/AssetData.h"
#include "Brushes/SlateImageBrush.h"
#include "Containers/ArrayView.h"
#include "Containers/Ticker.h"
#include "ContentBrowserMenuContexts.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/DataAsset.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "SonyPadAssetActions.h"
#include "SonyPadDiagnostics.h"
#include "SonyPadThumbnailRefresh.h"
#include "SonyPadThumbnailRenderer.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Templates/UniquePtr.h"
#include "Textures/SlateIcon.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Toolkits/SimpleAssetEditor.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectBase.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "SonyGamepadFeaturesEditor"

namespace SonyPad
{
static const FName TabId{TEXT("SonyGamepadFeatures.Tester")};
static const FName ToolsMenu{TEXT("LevelEditor.MainMenu.Tools")};

class FEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		RegisterAssetIcons();
		for (UClass* Type : AssetTypes())
		{
			UThumbnailManager::Get().RegisterCustomRenderer(Type, USonyPadThumbnailRenderer::StaticClass());
		}
		bRegisteredThumbnails = true;
		if (FApp::CanEverRender())
		{
			ThumbnailRefresh = MakeShared<Thumbnails::FRefresh>();
			ThumbnailRefresh->Start();
		}
		FTabManager::RegisterDefaultTabWindowSize(TabId, FVector2D{980, 720});
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateRaw(this, &FEditorModule::Spawn))
			.SetDisplayName(Title())
			.SetIcon(Icon())
			.SetMenuType(ETabSpawnerMenuType::Hidden);
		MenuHandle = UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FEditorModule::RegisterMenu));
		FEditorDelegates::PreBeginPIE.AddRaw(this, &FEditorModule::BeforePlay);
	}

	virtual void ShutdownModule() override
	{
		FEditorDelegates::PreBeginPIE.RemoveAll(this);
		UToolMenus::UnRegisterStartupCallback(MenuHandle);
		UToolMenus::UnregisterOwner(this);
		StopPreview();
		if (ThumbnailRefresh)
		{
			ThumbnailRefresh->Stop();
			ThumbnailRefresh.Reset();
		}
		// TryGet() can still return the destroyed singleton after the editor purges UObjects.
		if (bRegisteredThumbnails && UObjectInitialized() && !GExitPurge)
		{
			if (auto* Manager = UThumbnailManager::TryGet())
			{
				for (UClass* Type : AssetTypes()) { Manager->UnregisterCustomRenderer(Type); }
			}
		}
		if (FSlateApplication::IsInitialized())
		{
			if (const auto Tab = LiveTab.Pin())
			{
				Tab->SetOnTabClosed({});
				Tab->SetCanCloseTab({});
				Tab->SetContent(SNullWidget::NullWidget);
				Tab->RequestCloseTab();
			}
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
			FTabManager::UnregisterDefaultTabWindowSize(TabId);
		}
		if (AssetIcons)
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*AssetIcons);
			AssetIcons.Reset();
		}
	}

	[[nodiscard]] bool OpenAsset(UDataAsset* Asset)
	{
		if (!FSlateApplication::IsInitialized()) { return false; }
		const TStrongObjectPtr<UDataAsset> KeepAlive{Asset};
		BrowserPreview.Reset();
		if (!FGlobalTabmanager::Get()->TryInvokeTab(TabId)) { return false; }
		const auto Panel = Tester.Pin();
		if (!Panel) { return false; }
		Panel->SetBrowserPreview(false);
		Panel->OpenAsset(KeepAlive.Get());
		return true;
	}

	[[nodiscard]] bool IsPreviewing(const FSoftObjectPath& Path) const
	{
		return BrowserPreview && BrowserPreview->IsPlayingAsset(Path);
	}

	void TogglePreview(const FAssetData& Data)
	{
		if (IsPreviewing(Data.GetSoftObjectPath())) { BrowserPreview->Stop(); }
		else { PreviewAsset(Data); }
	}

private:
	void RegisterAssetIcons()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("SonyGamepadFeatures"));
		if (!ensure(Plugin)) { return; }
		AssetIcons = MakeUnique<FSlateStyleSet>(TEXT("SonyGamepadFeatures.AssetIcons"));
		AssetIcons->SetContentRoot(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources/Icons")));
		for (const UClass* Type : AssetTypes())
		{
			const FString Name = Type->GetName();
			AssetIcons->Set(*(TEXT("ClassIcon.") + Name),
				new FSlateVectorImageBrush{AssetIcons->RootToContentDir(Name, TEXT(".svg")), FVector2f{16, 16}});
			AssetIcons->Set(*(TEXT("ClassThumbnail.") + Name),
				new FSlateVectorImageBrush{AssetIcons->RootToContentDir(Name, TEXT("_64.svg")), FVector2f{64, 64}});
		}
		FSlateStyleRegistry::RegisterSlateStyle(*AssetIcons);
	}

	[[nodiscard]] static FText Title() { return LOCTEXT("Tester", "Sony Gamepad Tester"); }
	[[nodiscard]] static FSlateIcon Icon() { return {FAppStyle::GetAppStyleSetName(), TEXT("GraphEditor.PadEvent_16x")}; }

	void RegisterMenu()
	{
		FToolMenuOwnerScoped Scope{this};
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(ToolsMenu);
		Menu->FindOrAddSection(TEXT("SonyGamepad"), LOCTEXT("Section", "Input Devices")).AddMenuEntry(
			TabId, Title(), LOCTEXT("Open", "Test a DUALSHOCK®4 wireless controller, DualSense™ wireless controller or DualSense Edge® wireless controller."), Icon(),
			FUIAction{FExecuteAction::CreateLambda([]() { FGlobalTabmanager::Get()->TryInvokeTab(TabId); })});
		UToolMenus::Get()->ExtendMenu(TEXT("ContentBrowser.AssetContextMenu"))->FindOrAddSection(TEXT("GetAssetActions"))
			.AddDynamicEntry(TEXT("SonyPadThumbnailActions"), FNewToolMenuSectionDelegate::CreateStatic(&Thumbnails::AddRegenerateEntry));
		for (UClass* Type : AssetTypes())
		{
			UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(Type)->FindOrAddSection(TEXT("GetAssetActions"))
				.AddDynamicEntry(TEXT("SonyPadAssetActions"), FNewToolMenuSectionDelegate::CreateRaw(this, &FEditorModule::AssetMenu));
		}
	}

	void AssetMenu(FToolMenuSection& Section)
	{
		const auto* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(Section);
		if (!Context || Context->SelectedAssets.Num() != 1) { return; }
		// Building a menu must not load the asset or the WAVs and effects it references.
		const auto& Data = Context->SelectedAssets[0];
		if (!IsSonyAsset(Data)) { return; }
		Section.AddMenuEntry(TEXT("SonyPadPreview"), LOCTEXT("Preview", "Preview on Controller"),
			LOCTEXT("PreviewTip", "Play the asset from the beginning on the controller selected in Sony Gamepad Tester. Unsaved tester edits stay separate."),
			FSlateIcon{FAppStyle::GetAppStyleSetName(), TEXT("Icons.Play")},
			FUIAction{FExecuteAction::CreateRaw(this, &FEditorModule::PreviewAsset, Data),
				FCanExecuteAction::CreateLambda([]() { return GEditor && !GEditor->IsPlaySessionInProgress(); })});
		if (BrowserPreview && BrowserPreview->Playing())
		{
			Section.AddMenuEntry(TEXT("SonyPadStopPreview"), LOCTEXT("Stop", "Stop Controller Preview"),
				LOCTEXT("StopTip", "End the current Content Browser preview."),
				FSlateIcon{FAppStyle::GetAppStyleSetName(), TEXT("PlayWorld.StopPlaySession.Small")},
				FUIAction{FExecuteAction::CreateSP(BrowserPreview.ToSharedRef(), &FBrowserPreview::Stop)});
		}
		if (Context->bCanBeModified)
		{
			Section.AddMenuEntry(TEXT("SonyPadDetails"), LOCTEXT("Details", "Open in Details"),
				LOCTEXT("DetailsTip", "Edit the Data Asset properties in Unreal’s standard editor."),
				FSlateIcon{FAppStyle::GetAppStyleSetName(), TEXT("Icons.Edit")},
				FUIAction{FExecuteAction::CreateLambda([Data]()
				{
					auto* Asset = Cast<UDataAsset>(Data.GetAsset());
					if (!Asset || !GEditor || GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(Asset, true)) { return; }
					FSimpleAssetEditor::CreateEditor(EToolkitMode::Standalone, nullptr, Asset);
				})});
		}
	}

	void PreviewAsset(FAssetData Data)
	{
		const auto Notify = [](const FText& Reason)
		{
			FNotificationInfo Info{Reason};
			Info.ExpireDuration = 5.f;
			FSlateNotificationManager::Get().AddNotification(Info);
		};
		const auto* Asset = Cast<UDataAsset>(Data.GetAsset());
		if (!Asset) { Notify(LOCTEXT("Missing", "Unable to load the selected Sony asset.")); return; }
		if (!GEditor || GEditor->IsPlaySessionInProgress() || !FSlateApplication::Get().IsActive())
		{
			Notify(LOCTEXT("Paused", "Bring Unreal Editor to the foreground and stop Play or Simulate."));
			return;
		}
		BrowserPreview.Reset();
		if (const auto Panel = Tester.Pin(); Panel && Panel->HasPreviewSession())
		{
			Notify(LOCTEXT("Busy", "Stop the current test in Sony Gamepad Tester before previewing from the Content Browser."));
			return;
		}
		Diagnostics().Poll();
		auto Preview = MakeShared<FBrowserPreview>(Diagnostics());
		const FText Problem = Preview->Play(*Asset);
		if (!Problem.IsEmpty())
		{
			if (!Tester.IsValid()) { Diagnostics().Suspend(); }
			Notify(Problem);
			return;
		}
		BrowserPreview = Preview;
		if (const auto Panel = Tester.Pin()) { Panel->SetBrowserPreview(true); }
		Preview->ShowStopButton(FText::FromName(Data.AssetName));
		EnsureTicker();
	}

	[[nodiscard]] TSharedRef<SDockTab> Spawn(const FSpawnTabArgs&)
	{
		StopPreview();
		const auto Panel = SNew(SSonyGamepadTester);
		const auto Tab = SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			.OnCanCloseTab(SDockTab::FCanCloseTab::CreateSP(Panel, &SSonyGamepadTester::CanCloseTester))
			.OnTabClosed(SDockTab::FOnTabClosedCallback::CreateRaw(this, &FEditorModule::OnClosed))
			[Panel];
		LiveTab = Tab;
		Tester = Panel;
		EnsureTicker();
		return Tab;
	}

	void EnsureTicker()
	{
		if (!TickHandle.IsValid())
		{
			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FEditorModule::Tick));
		}
	}

	void BeforePlay(bool)
	{
		BrowserPreview.Reset();
		Diagnostics().Suspend();
	}

	void StopPreview()
	{
		BrowserPreview.Reset();
		if (TickHandle.IsValid())
		{
			FTSTicker::RemoveTicker(TickHandle);
			TickHandle.Reset();
		}
		Diagnostics().Suspend();
		Tester.Reset();
	}

	void OnClosed(TSharedRef<SDockTab>)
	{
		StopPreview();
		LiveTab.Reset();
	}

	[[nodiscard]] bool Tick(float)
	{
		const auto Tab = LiveTab.Pin();
		const auto Panel = Tester.Pin();
		const bool bPlaying = !GEditor || GEditor->IsPlaySessionInProgress();
		const bool bActive = FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive();
		const auto Window = Tab && bActive
			? FSlateApplication::Get().FindWidgetWindow(Tab.ToSharedRef()) : nullptr;
		const bool bVisible = Window && Panel && Tab->IsForeground() && !Window->IsWindowMinimized() && Window->IsVisible();
		if (!bPlaying && bActive && (bVisible || BrowserPreview))
		{
			Diagnostics().Poll();
			if (BrowserPreview && !BrowserPreview->Playing()) { BrowserPreview.Reset(); }
		}
		if (bPlaying || !bActive) { BrowserPreview.Reset(); }
		if (bPlaying || (!bVisible && !BrowserPreview))
		{
			Diagnostics().Suspend();
		}
		if (Panel)
		{
			Panel->SetBrowserPreview(BrowserPreview.IsValid());
			Panel->Refresh(bPlaying, bVisible);
		}
		if ((Tab && Panel) || BrowserPreview) { return true; }
		TickHandle.Reset();
		return false;
	}

	TSharedPtr<FBrowserPreview> BrowserPreview;
	TSharedPtr<Thumbnails::FRefresh> ThumbnailRefresh;
	bool bRegisteredThumbnails = false;
	TUniquePtr<FSlateStyleSet> AssetIcons;
	FDelegateHandle MenuHandle;
	FTSTicker::FDelegateHandle TickHandle;
	TWeakPtr<SDockTab> LiveTab;
	TWeakPtr<SSonyGamepadTester> Tester;
};

bool OpenTesterAsset(UDataAsset* Asset)
{
	auto* Module = FModuleManager::GetModulePtr<FEditorModule>(TEXT("SonyGamepadFeaturesEditor"));
	return Module && Module->OpenAsset(Asset);
}

bool IsPreviewingAsset(const FSoftObjectPath& Path)
{
	const auto* Module = FModuleManager::GetModulePtr<FEditorModule>(TEXT("SonyGamepadFeaturesEditor"));
	return Module && Module->IsPreviewing(Path);
}

void ToggleAssetPreview(const FAssetData& Data)
{
	if (auto* Module = FModuleManager::GetModulePtr<FEditorModule>(TEXT("SonyGamepadFeaturesEditor")))
	{
		Module->TogglePreview(Data);
	}
}
}

IMPLEMENT_MODULE(SonyPad::FEditorModule, SonyGamepadFeaturesEditor)

#undef LOCTEXT_NAMESPACE
