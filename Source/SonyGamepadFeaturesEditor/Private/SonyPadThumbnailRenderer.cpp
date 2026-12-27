#include "SonyPadThumbnailRenderer.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EngineFontServices.h"
#include "Fonts/FontCache.h"
#include "Fonts/SlateFontInfo.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "SonyGamepadTypes.h"
#include "SonyPadFeedback.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadGripMixer.h"
#include "SonyPadHapticEffect.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "SonyPadMixTimeline.h"
#include "SonyPadPlots.h"
#include "SonyPadTriggerEffect.h"
#include "Styling/CoreStyle.h"
#include "Styling/WidgetStyle.h"
#include "Templates/UniquePtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SonyPadThumbnailRenderer)

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad::Thumbnails
{
const FLinearColor Background{FColor{16, 22, 32}};
const FLinearColor Track{FColor{26, 35, 49}};
const FLinearColor Grid{FColor{44, 57, 74}};
const FLinearColor Muted{FColor{91, 105, 125}};
const FLinearColor Left{FColor{72, 193, 255}};
const FLinearColor Right{FColor{255, 174, 74}};
const FLinearColor Speaker{FColor{68, 226, 181}};
const FLinearColor Purple{FColor{192, 153, 255}};

// UE 5.8's thumbnail pool can fall back to the previous on-disk image for an already
// displayed OnPropertyChange tile. Until saved, let the pool request fresh draws at
// every size. Cache the expensive PCM scan and timeline build across hover frames.
struct FPrepared
{
	TOptional<bool> Valid;
	FGripPlot Plot;
	FFeedbackTimeline Timeline;
};

static TMap<TWeakObjectPtr<UObject>, TUniquePtr<FPrepared>> Changed;

void Invalidate(UObject* Asset)
{
	Changed.FindOrAdd(Asset).Reset();
}

void Release(UPackage* Package)
{
	for (auto It = Changed.CreateIterator(); It; ++It)
	{
		const auto* Asset = It.Key().Get();
		if (!Asset || Asset->GetOutermost() == Package) { It.RemoveCurrent(); }
	}
}

void Reset()
{
	Changed.Reset();
}

struct FGraph
{
	FCanvas& Canvas;
	FPrepared& Prepared;
	int32 X, Y, W, H;
	int32 Start = 0, Width = 0, Step = 0, Stroke = 0;

	void Box(int32 InX, int32 InY, int32 InW, int32 InH, FLinearColor Color) const
	{
		if (InW > 0 && InH > 0) { Canvas.DrawTile(X + InX, Y + InY, InW, InH, 0, 0, 1, 1, Color, nullptr, false); }
	}

	void Label(int32 CenterX, int32 CenterY, int32 Size, const FString& Text, FLinearColor Color) const
	{
		if (W < 96 || Size < 6 || !FEngineFontServices::IsInitialized()) { return; }
		const auto Cache = FEngineFontServices::Get().GetFontCache();
		if (!Cache) { return; }
		// The editor's composite typeface has no UFont for FCanvasTextItem.
		const auto Glyphs = Cache->ShapeUnidirectionalText(Text, FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), Size),
			1.f, TextBiDi::ETextDirection::LeftToRight, ETextShapingMethod::Auto);
		FCanvasShapedTextItem Item{{double(X + CenterX), double(Y + CenterY)}, Glyphs, Color};
		Item.bCentreX = true;
		Item.bCentreY = true;
		Canvas.DrawItem(Item);
	}

	void Begin(const FString& Title, FLinearColor Accent, int32 Rows, int32 Divisions = 4)
	{
		Box(0, 0, W, H, Background);
		// Leave space either side of the title for the browser's action and status icons.
		Label(W / 2, H / 9, FMath::Max(7, W / 14), Title, Accent);
		Step = H * 2 / (3 * Rows);
		Start = W >= 96 && Step >= 10 ? W * 17 / 100 : W / 20;
		Width = W - Start - W / 20;
		Stroke = FMath::Max(1, W / 65);
		for (int32 I = 0; I < Rows; ++I)
		{
			const int32 Top = Center(I) - Step * 45 / 100;
			const int32 Height = Step * 9 / 10;
			Box(Start, Top, Width, Height, Track);
			for (int32 D = 1; D < Divisions; ++D)
			{
				Box(Start + D * Width / Divisions, Top, 1, Height, Grid);
			}
		}
	}

	[[nodiscard]] int32 Center(int32 Row) const { return H / 5 + Row * Step + Step / 2; }

	void RowLabel(int32 Row, const FString& Name, FLinearColor Tint) const
	{
		Label(Start / 2, Center(Row), FMath::Min(FMath::Max(7, W / 16), Step * 3 / 5), Name, Tint);
	}

	void Footer(float Seconds, bool bLoop = false) const
	{
		const FString Text = Seconds < 1.f ? FString::Printf(TEXT("%.0f ms"), Seconds * 1000.f)
			: FString::Printf(TEXT("%.2f s"), Seconds);
		Label(W / 2, H * 92 / 100, FMath::Max(7, W / 16), bLoop ? LOCTEXT("LoopBadge", "LOOP").ToString() + TEXT("   ") + Text : Text, FLinearColor{FColor{193, 204, 219}});
	}

	void Empty(const FString& Title, FLinearColor Accent, const FString& Hint)
	{
		Begin(Title, Accent, 3);
		Box(0, Center(1) - Step / 2, W, Step, Background);
		if (W >= 96) { Label(W / 2, Center(1), W / 16, Hint, FLinearColor::White); }
		else { Box(W * 3 / 8, Center(1), W / 4, FMath::Max(1, H / 24), Accent); }
	}

	// Fold the tester's ordered peak pairs into pixel columns. Include the preceding sample
	// so even very short clips produce a continuous trace at large thumbnail sizes.
	void Wave(int32 Row, const FGripPlot& Plot, float Gain, FLinearColor Tint) const
	{
		const int32 Mid = Center(Row);
		Box(Start, Mid, Width, 1, Muted);
		if (Plot.Peak[Row] <= 0.f || Gain <= 0.f) { return; }
		const auto& Trace = Plot.Trace[Row];
		const float Scale = Step * .42f * Gain;
		for (int32 I = 0; I < Width; ++I)
		{
			const int32 First = I * Trace.Num() / Width;
			const int32 End = (I + 1) * Trace.Num() / Width;
			float Low = Trace[FMath::Max(0, First - 1)], High = Low;
			for (int32 J = First; J < End; ++J)
			{
				Low = FMath::Min(Low, Trace[J]);
				High = FMath::Max(High, Trace[J]);
			}
			const int32 Top = Mid - FMath::RoundToInt(High * Scale);
			const int32 Bottom = Mid - FMath::RoundToInt(Low * Scale);
			Box(Start + I, Top - Stroke / 2, 1, Bottom - Top + Stroke, Tint);
		}
	}

	void Grip(const FSonyPadHapticSettings& Settings)
	{
		const bool bWave = Settings.Source == ESonyPadHapticSource::Wave;
		auto& Plot = Prepared.Plot;
		if (!Prepared.Valid.IsSet())
		{
			TArray<float> Generated;
			Prepared.Valid = Settings.IsValid() && (bWave || Settings.Generate(Generated) == ESonyPadResult::Success);
			// Apply WAV gains after binning, without a second PCM buffer.
			if (*Prepared.Valid) { Plot.Update(bWave ? Settings.GripSamples : Generated, Settings.SpeakerSamples); }
		}
		if (!*Prepared.Valid)
		{
			Empty(LOCTEXT("GRIP", "GRIP").ToString(), Left, LOCTEXT("CheckSource", "Check source").ToString());
			return;
		}
		const bool bSpeaker = !Plot.Trace[2].IsEmpty();
		Begin(LOCTEXT("GRIP", "GRIP").ToString(), Left, bSpeaker ? 3 : 2);
		RowLabel(0, TEXT("L"), Left);
		RowLabel(1, TEXT("R"), Right);
		Wave(0, Plot, bWave ? Settings.Strength * FMath::Min(1.f, 1.f - Settings.Pan) : 1.f, Left);
		Wave(1, Plot, bWave ? Settings.Strength * FMath::Min(1.f, 1.f + Settings.Pan) : 1.f, Right);
		if (bSpeaker)
		{
			RowLabel(2, TEXT("SP"), Speaker);
			Wave(2, Plot, Settings.SpeakerVolume, Speaker);
		}
		Footer(Plot.DurationMs / 1000.f);
	}

	void Trigger(const FSonyPadTriggerSettings& Settings)
	{
		FSonyPadTriggerEffect Effects[2];
		if (!Settings.Resolve(Effects[0], Effects[1]))
		{
			Empty(LOCTEXT("TRIGGER", "TRIGGER").ToString(), Right, LOCTEXT("CheckSettings", "Check settings").ToString());
			return;
		}
		Begin(LOCTEXT("TRIGGER", "TRIGGER").ToString(), Right, 2, 9);
		for (int32 Row = 0; Row < 2; ++Row)
		{
			const FTriggerCurve Curve{Effects[Row]};
			const auto Tint = Curve.bActive ? (Row ? Right : Left) : Muted;
			RowLabel(Row, Row ? TEXT("R2") : TEXT("L2"), Tint);
			const int32 Base = Center(Row) + Step * 38 / 100;
			int32 Last = Base;
			for (int32 I = 0; I < Width; ++I)
			{
				const float Level = Curve.Force(9.f * I / (Width - 1));
				const int32 Top = Base - FMath::RoundToInt(Level * Step * .75f);
				Box(Start + I, Top, 1, Base - Top, FMath::Lerp(Track, Tint, .23f));
				if (I == 0) { Last = Top; }
				Box(Start + I, FMath::Min(Top, Last) - Stroke / 2, 1, FMath::Abs(Top - Last) + Stroke, Tint);
				Last = Top;
			}
		}
		Footer(Settings.Duration);
	}

	void Clip(int32 Row, FFeedbackSpan Span, int64 End, FLinearColor Tint,
		int32 Attack = 0, int32 Release = 0) const
	{
		if (Span.Start >= Span.End || Span.Start >= End) { return; }
		const int32 First = Start + static_cast<int32>(Width * Span.Start / End);
		const int64 Length = FMath::Min(Span.End, End) - Span.Start;
		const int32 Pixels = FMath::Max(1, static_cast<int32>(Width * Length / End) - 1);
		const int32 Height = FMath::Max(2, Step * 3 / 5);
		const int32 Top = Center(Row) - Height / 2;
		Box(First, Top, Pixels, Height, FMath::Lerp(Track, Tint, .22f));
		if (Attack || Release)
		{
			for (int32 I = 0; I < Pixels; ++I)
			{
				const float Age = float(Length) * (I + .5f) / Pixels;
				const float Gain = FMath::Min3(1.f, Attack ? Age / Attack : 1.f, Release ? (Length - Age) / Release : 1.f);
				const int32 Level = FMath::RoundToInt(Gain * Height);
				Box(First + I, Top + Height - Level, 1, Level, Tint);
			}
		}
		else { Box(First, Top, Pixels, Height, Tint); }
		Box(First, Top, FMath::Min(Pixels, Stroke), Height, FMath::Lerp(Tint, FLinearColor::White, .45f));
	}

	void Mix(const USonyPadHapticMix& Asset)
	{
		if (!Prepared.Valid.IsSet()) { Prepared.Valid = Asset.IsMixValid(); }
		if (!*Prepared.Valid || Asset.Layers.IsEmpty())
		{
			Empty(LOCTEXT("MIX", "MIX").ToString(), Speaker, Asset.Layers.IsEmpty() ? LOCTEXT("AddLayers", "Add layers").ToString() : LOCTEXT("CheckLayers", "Check layers").ToString());
			return;
		}
		struct FRow
		{
			FFeedbackSpan Span;
			FLinearColor Tint;
			int32 Attack, Release;
		};
		TArray<FRow, TInlineAllocator<FGripMixer::MaxLayers + 1>> Rows;
		int64 End = 0;
		bool bRepeats = false;
		const auto Add = [&](int32 Frames, const FSonyPadMixTiming& Timing, bool bLoop, FSonyPadWaveLoop Loop,
			FLinearColor Tint, bool bEnabled)
		{
			FMixTimeline Time;
			Time.Configure(Timing);
			Time.WaveLoop = Loop;
			const bool bEndless = bLoop && !Time.Limit;
			bRepeats |= bEndless && bEnabled;
			const int32 Last = Time.Start + Time.PreviewFrames(Frames, bLoop);
			End = FMath::Max<int64>(End, Last);
			Rows.Add(FRow{{Time.Start, Last}, bEnabled ? Tint : Muted, Time.Attack, bEndless ? 0 : Time.Release});
		};
		const bool bSolo = Asset.HasSolo();
		for (const auto& Layer : Asset.Layers)
		{
			Add(Layer.Grip.GripFrameCount(), Layer.Timing, Layer.bLoop, Layer.Grip.ActiveGripLoop(),
				LayerTint(Layer.LayerColor, Rows.Num() + 1).GetColor(FWidgetStyle{}), Layer.Enabled(bSolo));
		}
		const auto& Audio = Asset.Speaker;
		if (!Audio.Samples.IsEmpty())
		{
			Add(Audio.Samples.Num(), Audio.Timing, Audio.bLoop, Audio.WaveLoop, Speaker, Audio.Enabled());
		}
		Begin(LOCTEXT("MIX", "MIX").ToString(), Speaker, Rows.Num());
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const auto& Row = Rows[I];
			RowLabel(I, I == Asset.Layers.Num() ? TEXT("SP") : FString::FromInt(I + 1), Row.Tint);
			Clip(I, Row.Span, End, Row.Tint, Row.Attack, Row.Release);
		}
		Footer(FFeedbackTimeline::Seconds(End), bRepeats);
	}

	void Feedback(const FSonyPadFeedbackSettings& Settings)
	{
		auto& Timeline = Prepared.Timeline;
		if (!Prepared.Valid.IsSet()) { Prepared.Valid = Settings.IsValid() && Timeline.Build(Settings); }
		if (!*Prepared.Valid)
		{
			const bool bMissing = !Settings.TriggerEffect || (!Settings.HapticMix && !Settings.HapticEffect);
			Empty(LOCTEXT("FEEDBACK", "FEEDBACK").ToString(), Purple, bMissing ? LOCTEXT("AssignSources", "Assign sources").ToString() : LOCTEXT("CheckCues", "Check cues").ToString());
			return;
		}
		// Keep every output on the same finite ruler, even when sound or grips loop forever.
		const int64 End = FMath::Max(Timeline.PreviewEnd, Timeline.MutedEnd);
		Begin(LOCTEXT("FEEDBACK", "FEEDBACK").ToString(), Purple, 4);
		for (int32 I = 0; I < 2; ++I)
		{
			const auto Tint = I ? Right : Left;
			RowLabel(I, I ? TEXT("R2") : TEXT("L2"), Tint);
			for (const auto& Span : Timeline.MutedSide[I]) { Clip(I, Span, End, Muted); }
			for (const auto& Span : Timeline.Side[I])
			{
				const auto Color = Settings.TriggerCues.IsValidIndex(Span.Cue - 1)
					? Settings.TriggerCues[Span.Cue - 1].Style.Color : Settings.FirstCueStyle.Color;
				Clip(I, Span, End, Color == ESonyPadLayerColor::Automatic ? Tint : LayerTint(Color, Span.Cue + 1).GetColor(FWidgetStyle{}));
			}
		}
		RowLabel(2, TEXT("G"), Purple);
		RowLabel(3, TEXT("SP"), Speaker);
		for (const auto& Span : Timeline.Grips) { Clip(2, Span, End, Purple); }
		Clip(3, Timeline.Speaker, End, Speaker);
		Footer(FFeedbackTimeline::Seconds(End), Timeline.End == MAX_int64);
	}
};
}

void USonyPadThumbnailRenderer::GetThumbnailSize(UObject*, float Zoom, uint32& OutWidth, uint32& OutHeight) const
{
	OutWidth = OutHeight = FMath::Max(1, FMath::RoundToInt(256.f * Zoom));
}

EThumbnailRenderFrequency USonyPadThumbnailRenderer::GetThumbnailRenderFrequency(UObject* Object) const
{
	return SonyPad::Thumbnails::Changed.Contains(Object)
		? EThumbnailRenderFrequency::Realtime : EThumbnailRenderFrequency::OnPropertyChange;
}

void USonyPadThumbnailRenderer::Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height,
	FRenderTarget*, FCanvas* Canvas, bool)
{
	if (!Canvas || Width < 16 || Height < 16) { return; }
	using namespace SonyPad::Thumbnails;
	FPrepared Local;
	auto* Saved = Changed.Find(Object);
	if (Saved && !*Saved) { *Saved = MakeUnique<FPrepared>(); }
	FGraph Graph{*Canvas, Saved ? **Saved : Local, X, Y, static_cast<int32>(Width), static_cast<int32>(Height)};
	if (const auto* Grip = Cast<USonyPadHapticEffect>(Object)) { Graph.Grip(Grip->Settings); }
	else if (const auto* Trigger = Cast<USonyPadTriggerEffectAsset>(Object)) { Graph.Trigger(Trigger->Settings); }
	else if (const auto* Mix = Cast<USonyPadHapticMix>(Object)) { Graph.Mix(*Mix); }
	else if (const auto* Feedback = Cast<USonyPadFeedback>(Object)) { Graph.Feedback(Feedback->Settings); }
}

#undef LOCTEXT_NAMESPACE
