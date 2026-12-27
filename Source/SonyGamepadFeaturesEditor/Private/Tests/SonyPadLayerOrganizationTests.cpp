#if WITH_DEV_AUTOMATION_TESTS

#include "SonyPadMixerPreview.h"

#include "Containers/Set.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/DragAndDrop.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Math/Vector2D.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rendering/SlateLayoutTransform.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "SonyPadPlots.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

namespace SonyPad::Tests
{
namespace
{
constexpr auto OrganizationFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

[[nodiscard]] USonyPadHapticMix* MakeOrganizationMix()
{
	auto* Asset = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	for (int32 I = 0; I < 4; ++I)
	{
		auto& Layer = Asset->Layers.AddDefaulted_GetRef();
		Layer.Name = FString::Printf(TEXT("Grip %d"), I + 1);
		Layer.Grip.Source = ESonyPadHapticSource::Wave;
		Layer.Grip.GripSamples.Init((I + 1) / 8.f, 12000);
		Layer.Timing.StartDelaySeconds = I / 4.f;
		Layer.bLoop = true;
	}
	Asset->Speaker.Samples.Init(.25f, 48000);
	Asset->Speaker.FileName = TEXT("Speaker.wav");
	return Asset;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixRowStyleTest, "SonyGamepadFeatures.Editor.MixRowStyle", OrganizationFlags)
bool FMixRowStyleTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = MakeOrganizationMix();
	if (!TestTrue(TEXT("Load old defaults"), Mix.Load(Asset))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2];
	TestTrue(TEXT("Blank names, newlines and unchanged names do not create edits"), !A->bLocked &&
		A->LayerColor == ESonyPadLayerColor::Automatic && !Mix.Rename(*A, TEXT("   ")) &&
		!Mix.Rename(*A, TEXT("Two\nLines")) && !Mix.Rename(*A, TEXT(" Grip 1  ")) && !Mix.CanUndo());
	TestTrue(TEXT("Capitalization is significant"), Mix.Rename(*A, TEXT("  GRIP 1  ")) && A->Name.Equals(TEXT("GRIP 1")) &&
		Mix.HasEdits() && Mix.Undo() && A->Name.Equals(TEXT("Grip 1")) && !Mix.HasEdits() && Mix.Redo());
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(C, true, false);
	Mix.SetLayerColor(*C, ESonyPadLayerColor::Pink);
	TestTrue(TEXT("One color edit applies to the selected grips"), A->LayerColor == ESonyPadLayerColor::Pink &&
		C->LayerColor == A->LayerColor && B->LayerColor == ESonyPadLayerColor::Automatic && Mix.HistorySize() == 2 &&
		Mix.Undo() && C->LayerColor == ESonyPadLayerColor::Automatic && Mix.Redo());
	TestTrue(TEXT("Move named grips as a block"), Mix.Reorder(*A, *B, true) && Mix.Layers[1] == A);
	Mix.SetLocked(*A, true);
	if (!TestTrue(TEXT("Working copy is independent until applied"),
		Asset->Layers[0].Name.Equals(TEXT("Grip 1")) && !Asset->Layers[0].bLocked && Mix.ApplyChanges() && !Mix.HasEdits())) { return false; }
	TArray<uint8> Bytes;
	FObjectWriter Writer{Asset, Bytes};
	auto* Copy = NewObject<USonyPadHapticMix>(GetTransientPackage(), NAME_None, RF_Transient);
	FObjectReader Reader{Copy, Bytes};
	if (!TestTrue(TEXT("Asset round trip keeps order, appearance and lock"), Mix.Load(Copy) && Mix.Layers.Num() == 4 &&
		Mix.Layers[1]->Name.Equals(TEXT("GRIP 1")) && Mix.Layers[1]->LayerColor == ESonyPadLayerColor::Pink &&
		Mix.Layers[1]->bLocked && Mix.Layers[1]->Timing.StartDelaySeconds == 0.f && !Mix.HasEdits())) { return false; }
	Copy->Layers[1].Name = TEXT("Grip 1");
	TestTrue(TEXT("External case change prevents overwrite"), Mix.HasConflict() && !Mix.ApplyChanges());
	Copy->Layers[1].Name = TEXT("GRIP 1");
	Copy->Layers[1].bLocked = false;
	TestTrue(TEXT("External unlock prevents overwrite"), Mix.HasConflict() && !Mix.ApplyChanges());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixLayerLockTest, "SonyGamepadFeatures.Editor.MixLayerLock", OrganizationFlags)
bool FMixLayerLockTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = MakeOrganizationMix();
	Asset->Layers[1].bLocked = true;
	Asset->Layers[1].LayerColor = ESonyPadLayerColor::Yellow;
	if (!TestTrue(TEXT("Load a lock"), Mix.Load(Asset))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2], D = Mix.Layers[3];
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(B, true, false);
	Mix.SetLayerColor(*A, ESonyPadLayerColor::Orange);
	Mix.NudgeSelection(1);
	Mix.SetTiming(&*A, &FSonyPadMixTiming::FadeInSeconds, 1.f);
	Mix.SetLoop(&*B, false);
	Mix.SetSelectedFlag(&FSonyPadHapticMixLayer::bMute, true);
	Mix.SetStart(&*B, 4.f);
	Mix.Remove(B);
	Mix.RemoveSelected();
	Mix.Clear();
	TestTrue(TEXT("Lock blocks the entire affected group and destructive operations"),
		!Mix.Rename(*B, TEXT("Changed")) && !Mix.Arrange(true) && !Mix.Arrange(false) &&
		!Mix.HasEdits() && !Mix.CanUndo() && Mix.Layers.Num() == 4 && Mix.SelectionCount() == 2);
	Mix.SelectAll(false);
	const auto Geometry = FGeometry::MakeRoot(FVector2f{200.f, 30.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const FVector2f At{5.f, 15.f};
	const FPointerEvent Event{0u, At, At, Buttons, EKeys::LeftMouseButton, 0.f, FModifierKeysState{}};
	const auto Lane = SNew(SSonyPadTimeline).Mixer(&Mix).Row(B).Number(2).Ruler(false);
	const auto Reply = Lane->OnMouseButtonDown(Geometry, Event);
	TestTrue(TEXT("Locked clip selects without capturing or moving"), Reply.IsEventHandled() && !Reply.GetMouseCaptor() &&
		B->bSelected && !Mix.InGesture() && !Mix.HasEdits());
	TestTrue(TEXT("Cannot drag a locked grip or shift it indirectly"), !Mix.Reorder(*B, *C, true) &&
		!Mix.Reorder(*A, *D, true) && !Mix.Reorder(*C, *B, false) && !Mix.HasEdits() && Mix.Reorder(*C, *D, true));
	Mix.SetStart(nullptr, .5f);
	TestTrue(TEXT("Speaker stays independent"), Mix.Speaker.Timing.StartDelaySeconds == .5f);
	TestTrue(TEXT("Copies reuse the name and color and start unlocked"), Mix.CopySelection() && Mix.PasteSelection(true) &&
		Mix.Layers.Last()->LayerColor == ESonyPadLayerColor::Yellow && !Mix.Layers.Last()->bLocked &&
		Mix.Layers.Last()->Name == B->Name && B->bLocked && Mix.PasteSelection(false) && !Mix.Layers.Last()->bLocked);
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(B, true, false);
	Mix.ToggleSelectionLock();
	TestTrue(TEXT("Mixed selection locks first"), A->bLocked && B->bLocked && !C->bLocked);
	Mix.ToggleSelectionLock();
	TestTrue(TEXT("Undo and redo group unlocking"), !A->bLocked && !B->bLocked && Mix.Undo() &&
		A->bLocked && B->bLocked && Mix.Redo() && !A->bLocked && !B->bLocked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixLayerOrderTest, "SonyGamepadFeatures.Editor.MixLayerOrder", OrganizationFlags)
bool FMixLayerOrderTest::RunTest(const FString&)
{
	FMixerPreview Mix;
	auto* Asset = MakeOrganizationMix();
	if (!TestTrue(TEXT("Load playable layers"), Mix.Load(Asset) && Mix.Play() == ESonyPadResult::Pending)) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2], D = Mix.Layers[3];
	const auto Handle = A->Live.Handle;
	const auto* Samples = A->Samples().GetData();
	Mix.SelectLayer(A, false, false);
	Mix.SelectLayer(C, true, false);
	Mix.Tick(.0625);
	TestTrue(TEXT("Drop a discontiguous group after the last grip"), Mix.CanReorder(*C, *D, true) &&
		Mix.Reorder(*C, *D, true) && Mix.Layers[0] == B && Mix.Layers[1] == D && Mix.Layers[2] == A &&
		Mix.Layers[3] == C && Mix.SelectionCount() == 2 && A->bSelected && C->bSelected);
	Mix.Tick(.0625);
	TestTrue(TEXT("Live voices, samples and starts stay attached to the same rows"), Mix.Running() &&
		Mix.SpeakerPlaying() && A->Live.Handle == Handle && A->Samples().GetData() == Samples &&
		A->Timing == Asset->Layers[0].Timing && C->Timing == Asset->Layers[2].Timing && Mix.Speaker == Asset->Speaker);
	Mix.Pause();
	TestTrue(TEXT("Self, adjacent and stale drops are inert"), !Mix.Reorder(*A, *C, false) && !Mix.Reorder(*A, *D, true) &&
		!Mix.Reorder(FPreviewLayer{}, *D, true) && Mix.HistorySize() == 1);
	TestTrue(TEXT("Move before first while paused"), Mix.Reorder(*A, *B, false) && Mix.Paused() &&
		Mix.Layers[0] == A && Mix.Layers[1] == C && Mix.HistorySize() == 2);
	TestTrue(TEXT("Undo restores the exact order"), Mix.Undo() && Mix.Layers[0] == B && Mix.Undo() &&
		!Mix.HasEdits() && Mix.Layers[1] == B && Mix.Redo() && Mix.Layers[2] == A && !Mix.HasSession());
	Mix.SelectAll(false);
	TestTrue(TEXT("Sequence follows the new row order"), Mix.Arrange(true) && B->Timing.StartDelaySeconds == 0.f &&
		D->Timing.StartDelaySeconds == .125f && A->Timing.StartDelaySeconds == .25f && C->Timing.StartDelaySeconds == .375f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixLayerDropTest, "SonyGamepadFeatures.Editor.MixLayerDrop", OrganizationFlags)
bool FMixLayerDropTest::RunTest(const FString&)
{
	// Construct a drag decorator only in the temporary offscreen Editor.
	if (FApp::CanEverRender() && !(FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"))))
	{
		AddInfo(TEXT("Use NullRHI or unattended offscreen rendering for the Slate drag test."));
		return true;
	}
	FMixerPreview Mix;
	if (!TestTrue(TEXT("Initial mix"), Mix.Load(MakeOrganizationMix()))) { return false; }
	const auto A = Mix.Layers[0], B = Mix.Layers[1], C = Mix.Layers[2];
	const auto Geometry = FGeometry::MakeRoot(FVector2f{400.f, 34.f}, FSlateLayoutTransform{});
	const TSet<FKey> Buttons{EKeys::LeftMouseButton};
	const auto Mouse = [&](float Y)
	{
		const FVector2f At{15.f, Y};
		return FPointerEvent{0u, At, At, Buttons, EKeys::LeftMouseButton, 0.f, FModifierKeysState{}};
	};
	int32 Rebuilds = 0;
	const auto First = SNew(SSonyPadLayerRow).Mixer(&Mix).Row(A).Number(1);
	const auto Third = SNew(SSonyPadLayerRow).Mixer(&Mix).Row(C).Number(3).OnReordered_Lambda([&Rebuilds]() { ++Rebuilds; });
	const auto Drop = [&](float Y)
	{
		const auto Drag = First->OnDragDetected(Geometry, Mouse(12.f));
		const auto Op = Drag.GetDragDropContent();
		if (!Op) { return false; }
		const FDragDropEvent Event{Mouse(Y), Op};
		const bool bHandled = Third->OnDragOver(Geometry, Event).IsEventHandled() && Third->OnDrop(Geometry, Event).IsEventHandled();
		Op->OnDrop(bHandled, Event);
		return bHandled;
	};
	TestTrue(TEXT("Lower half inserts after target"), Drop(28.f) && Rebuilds == 1 && Mix.Layers[2] == A && Mix.Layers[0] == B);
	TestTrue(TEXT("Upper half inserts before target"), Drop(3.f) && Rebuilds == 2 && Mix.Layers[1] == A && Mix.Layers[2] == C);
	Mix.SetLocked(*A, true);
	TestTrue(TEXT("Locked source starts no drag"), !Drop(20.f) && Rebuilds == 2);
	return true;
}
}
#endif
