#include "SonyPadPlots.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Internationalization/Text.h"
#include "Layout/Geometry.h"
#include "Math/UnrealMathUtility.h"
#include "Rendering/DrawElementTypes.h"
#include "Rendering/SlateRenderer.h"
#include "SonyPadFeedbackDraft.h"
#include "SonyPadFeedbackTimeline.h"
#include "SonyPadHapticMix.h"
#include "SonyPadLayerRow.h"
#include "SonyPadMixerPreview.h"
#include "SonyPadMixTimeline.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"

#define LOCTEXT_NAMESPACE "SonyPadTester"

namespace SonyPad
{
FTriggerCurve::FTriggerCurve(const FSonyPadTriggerEffect& Effect)
{
	bWeapon = Effect.Mode == ESonyPadTriggerMode::Weapon;
	bVib = Effect.Mode == ESonyPadTriggerMode::Vibration;
	Strength = FMath::Clamp(Effect.Strength, 0, 8);
	Start = bWeapon ? FMath::Clamp(Effect.Position, 2, 7) : FMath::Clamp(Effect.Position, 0, 9);
	End = bWeapon ? FMath::Clamp(Effect.EndPosition, Start + 1, 8) : 9;
	Cycles = FMath::Clamp(Effect.Frequency * .14f, 1.5f, 14.f);
	bActive = Effect.Mode != ESonyPadTriggerMode::Off && Strength > 0 && (!bVib || Effect.Frequency > 0);
}

float FTriggerCurve::Force(float Zone) const
{
	if (!bActive || Zone < Start) { return 0.f; }
	const float Level = Strength / 8.f;
	if (bWeapon) { return Zone > End ? 0.f : Level * (.35f + .65f * (Zone - Start) / (End - Start)); }
	if (bVib) { return Level * (.58f + .34f * FMath::Sin((Zone - Start) * Cycles)); }
	return Level;
}

void FGripPlot::Update(TConstArrayView<float> Stereo, TConstArrayView<float> Mono)
{
	const int32 Frames = FMath::Max(Stereo.Num() / 2, Mono.Num());
	DurationMs = Frames / 48.f;
	const int32 Bins = FMath::Min(Frames, 512);
	for (int32 Side = 0; Side < 3; ++Side)
	{
		Peak[Side] = 0.f;
		Trace[Side].Reset(2 * Bins);
		if (Side == 2 && Mono.IsEmpty()) { continue; }
		const auto Value = [&](int32 Frame)
		{
			if (Side == 2) { return Mono.IsValidIndex(Frame) ? Mono[Frame] : 0.f; }
			const int32 Index = 2 * Frame + Side;
			return Stereo.IsValidIndex(Index) ? Stereo[Index] : 0.f;
		};
		for (int32 Bin = 0; Bin < Bins; ++Bin)
		{
			// Preserve brief peaks and their order even in a long clip.
			const int32 First = Bin * Frames / Bins;
			const int32 End = (Bin + 1) * Frames / Bins;
			int32 Low = First;
			int32 High = Low;
			for (int32 I = First + 1; I < End; ++I)
			{
				if (Value(I) < Value(Low)) { Low = I; }
				if (Value(I) > Value(High)) { High = I; }
			}
			Trace[Side].Add(Value(FMath::Min(Low, High)));
			Trace[Side].Add(Value(FMath::Max(Low, High)));
			Peak[Side] = FMath::Max(Peak[Side], FMath::Max(-Value(Low), Value(High)));
		}
	}
}

void FPlotHistory::Reset()
{
	ResetMotion();
	TrailCount[0] = TrailCount[1] = 0;
}

void FPlotHistory::ResetMotion()
{
	GyroHead = 0;
	GyroCount = 0;
}

void FPlotHistory::Push(const FDebugView& View)
{
	if (View.bGyroLive)
	{
		Gyro[GyroHead] = View.Gyro;
		GyroHead = (GyroHead + 1) % GyroSamples;
		GyroCount = FMath::Min(GyroCount + 1, GyroSamples);
	}
	else if (GyroCount > 0)
	{
		ResetMotion();
	}

	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		if (!View.bDown[Slot])
		{
			TrailCount[Slot] = 0;
			continue;
		}
		const FVector2D& Point = View.Position[Slot];
		if (TrailCount[Slot] == 0 || (Trails[Slot][TrailCount[Slot] - 1] - Point).SizeSquared() > 0.000016)
		{
			if (TrailCount[Slot] < TrailPoints)
			{
				Trails[Slot][TrailCount[Slot]++] = Point;
			}
			else
			{
				for (int32 I = 1; I < TrailPoints; ++I)
				{
					Trails[Slot][I - 1] = Trails[Slot][I];
				}
				Trails[Slot][TrailPoints - 1] = Point;
			}
		}
	}
}

namespace
{
struct FPalette
{
	FLinearColor Recessed;
	FLinearColor Panel;
	FLinearColor Header;
	FLinearColor Border;
	FLinearColor Grid;
	FLinearColor Text;
	FLinearColor Muted;
	FLinearColor White;
	FLinearColor Primary;
	FLinearColor Red;
	FLinearColor Green;
	FLinearColor Blue;
	FLinearColor Orange;
	FLinearColor Purple;

	explicit FPalette(const FWidgetStyle& Style)
		: Recessed{FStyleColors::Recessed.GetColor(Style)}
		, Panel{FStyleColors::Panel.GetColor(Style)}
		, Header{FStyleColors::Header.GetColor(Style)}
		, Border{FStyleColors::InputOutline.GetColor(Style)}
		, Grid{FStyleColors::Panel.GetColor(Style).CopyWithNewOpacity(0.5f)}
		, Text{FStyleColors::ForegroundHover.GetColor(Style)}
		, Muted{FStyleColors::Foreground.GetColor(Style).CopyWithNewOpacity(0.75f)}
		, White{FStyleColors::White.GetColor(Style)}
		, Primary{FStyleColors::Primary.GetColor(Style)}
		, Red{FStyleColors::AccentRed.GetColor(Style)}
		, Green{FStyleColors::AccentGreen.GetColor(Style)}
		, Blue{FStyleColors::AccentBlue.GetColor(Style)}
		, Orange{FStyleColors::AccentOrange.GetColor(Style)}
		, Purple{FStyleColors::AccentPurple.GetColor(Style)}
	{
	}
};

struct FPlot
{
	const FGeometry& Geo;
	FSlateWindowElementList& List;
	int32 Layer;
	float Width;
	float Height;
	const FDebugView& Data;
	const FPlotHistory* History;
	FSonyPadTriggerEffect Trigger;
	FPalette Theme;

	[[nodiscard]] static const FSlateBrush* RoundedBrush()
	{
		static const FSlateRoundedBoxBrush Brush{FLinearColor::White, 4.f};
		return &Brush;
	}

	[[nodiscard]] static const FSlateBrush* PillBrush()
	{
		static const FSlateRoundedBoxBrush Brush{FLinearColor::White};
		return &Brush;
	}

	[[nodiscard]] static FSlateFontInfo Font(int32 Size, bool bBold = false, bool bMono = false)
	{
		return FCoreStyle::GetDefaultFontStyle(bMono ? TEXT("Mono") : (bBold ? TEXT("Bold") : TEXT("Regular")), Size);
	}

	[[nodiscard]] static FVector2f Measure(const FString& Value, const FSlateFontInfo& Info)
	{
		if (FSlateApplication::IsInitialized())
		{
			if (const FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
			{
				return FVector2f{Renderer->GetFontMeasureService()->Measure(Value, Info)};
			}
		}
		return FVector2f{static_cast<float>(Value.Len() * Info.Size) * 0.6f, static_cast<float>(Info.Size) * 1.3f};
	}

	void Rect(float X, float Y, float W, float H, FLinearColor Tint, int32 Depth = 0) const
	{
		if (W <= 0.f || H <= 0.f)
		{
			return;
		}
		FSlateDrawElement::MakeBox(List, Layer + Depth,
			Geo.ToPaintGeometry(FVector2f{W, H}, FSlateLayoutTransform{FVector2f{X, Y}}),
			FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, Tint);
	}

	void RoundedBox(float X, float Y, float W, float H, FLinearColor Fill, FLinearColor Outline, int32 Depth = 1) const
	{
		if (W <= 0.f || H <= 0.f)
		{
			return;
		}
		FSlateDrawElement::MakeBox(List, Layer + Depth,
			Geo.ToPaintGeometry(FVector2f{W, H}, FSlateLayoutTransform{FVector2f{X, Y}}),
			RoundedBrush(), ESlateDrawEffect::None, Outline);
		if (W > 2.f && H > 2.f)
		{
			FSlateDrawElement::MakeBox(List, Layer + Depth + 1,
				Geo.ToPaintGeometry(FVector2f{W - 2.f, H - 2.f}, FSlateLayoutTransform{FVector2f{X + 1.f, Y + 1.f}}),
				RoundedBrush(), ESlateDrawEffect::None, Fill);
		}
	}

	void Disc(float CX, float CY, float Radius, FLinearColor Tint, int32 Depth = 3) const
	{
		const float Diameter = Radius * 2.f;
		FSlateDrawElement::MakeBox(List, Layer + Depth,
			Geo.ToPaintGeometry(FVector2f{Diameter, Diameter}, FSlateLayoutTransform{FVector2f{CX - Radius, CY - Radius}}),
			PillBrush(), ESlateDrawEffect::None, Tint);
	}

	void Ring(float CX, float CY, float Radius, FLinearColor Tint, float Thickness, int32 Depth = 3, int32 Segments = 32) const
	{
		TArray<FVector2f> Path;
		Path.Reserve(Segments + 1);
		for (int32 I = 0; I <= Segments; ++I)
		{
			const float Angle = I * UE_TWO_PI / Segments;
			Path.Emplace(CX + Radius * FMath::Cos(Angle), CY + Radius * FMath::Sin(Angle));
		}
		FSlateDrawElement::MakeLines(List, Layer + Depth, Geo.ToPaintGeometry(), MoveTemp(Path), ESlateDrawEffect::None, Tint, true, Thickness);
	}

	void Line(FVector2f A, FVector2f B, FLinearColor Tint, float Thickness = 1.f, int32 Depth = 3) const
	{
		TArray<FVector2f> Pts{A, B};
		FSlateDrawElement::MakeLines(List, Layer + Depth, Geo.ToPaintGeometry(), MoveTemp(Pts), ESlateDrawEffect::None, Tint, true, Thickness);
	}

	void Label(float X, float Y, const FString& Value, FLinearColor Tint, int32 Size = 9, bool bBold = false, bool bMono = false) const
	{
		FSlateDrawElement::MakeText(List, Layer + 7, Geo.ToPaintGeometry(FSlateLayoutTransform{FVector2f{X, Y}}),
			Value, Font(Size, bBold, bMono), ESlateDrawEffect::None, Tint);
	}

	void CenteredLabel(float CX, float CY, const FString& Value, FLinearColor Tint, int32 Size = 9, bool bBold = true, bool bMono = false) const
	{
		const FSlateFontInfo Info = Font(Size, bBold, bMono);
		const FVector2f Extent = Measure(Value, Info);
		FSlateDrawElement::MakeText(List, Layer + 7,
			Geo.ToPaintGeometry(FSlateLayoutTransform{FVector2f{CX - Extent.X * 0.5f, CY - Extent.Y * 0.5f}}),
			Value, Info, ESlateDrawEffect::None, Tint);
	}

	void RightLabel(float RightX, float Y, const FString& Value, FLinearColor Tint, int32 Size = 9, bool bBold = false, bool bMono = false) const
	{
		const FSlateFontInfo Info = Font(Size, bBold, bMono);
		const FVector2f Extent = Measure(Value, Info);
		FSlateDrawElement::MakeText(List, Layer + 7,
			Geo.ToPaintGeometry(FSlateLayoutTransform{FVector2f{RightX - Extent.X, Y}}),
			Value, Info, ESlateDrawEffect::None, Tint);
	}

	void DrawViewportGrid(float Step = 24.f) const
	{
		Rect(0.f, 0.f, Width, Height, Theme.Recessed, 0);
		for (float X = Step; X < Width; X += Step)
		{
			Rect(X, 0.f, 1.f, Height, Theme.Grid, 0);
		}
		for (float Y = Step; Y < Height; Y += Step)
		{
			Rect(0.f, Y, Width, 1.f, Theme.Grid, 0);
		}
	}

	// Small silhouettes in the browser use the same bounded trace and resolved trigger as the full plots.
	void PresetShape(const FGripPlot* Grip) const
	{
		constexpr int32 Bars = 18;
		const float Step = Width / Bars;
		if (Grip)
		{
			const int32 Count = Grip->Trace[0].Num();
			const float Peak = FMath::Max(.001f, FMath::Max(Grip->Peak[0], Grip->Peak[1]));
			for (int32 I = 0; I < Bars; ++I)
			{
				float Value = 0.f;
				for (int32 J = I * Count / Bars; J < (I + 1) * Count / Bars; ++J)
				{
					Value = FMath::Max3(Value, FMath::Abs(Grip->Trace[0][J]), FMath::Abs(Grip->Trace[1][J]));
				}
				const float H = FMath::Max(2.f, Height * Value / Peak);
				Rect(I * Step, (Height - H) * .5f, Step - 1.f, H, Theme.Blue);
			}
			return;
		}
		const bool bPulse = Trigger.Mode == ESonyPadTriggerMode::Vibration;
		const bool bBreak = Trigger.Mode == ESonyPadTriggerMode::Weapon;
		for (int32 I = 0; I < Bars; ++I)
		{
			const float Zone = I * 9.f / (Bars - 1);
			const bool bActive = Zone >= Trigger.Position && (!bBreak || Zone <= Trigger.EndPosition);
			const float Shape = bBreak ? .35f + .65f * (Zone - Trigger.Position) / FMath::Max(1, Trigger.EndPosition - Trigger.Position)
				: bPulse && I % 2 ? .3f : 1.f;
			const float H = bActive ? FMath::Max(2.f, Height * Shape * Trigger.Strength / 8.f) : 2.f;
			Rect(I * Step, Height - H, Step - 1.f, H, bPulse ? Theme.Green : bBreak ? Theme.Orange : Theme.Blue);
		}
	}

	void GripWaveforms(const FGripPlot& Plot) const
	{
		Rect(0.f, 0.f, Width, Height, Theme.Recessed);
		if (Plot.Trace[0].IsEmpty() || Width < 120.f || Height < 90.f)
		{
			CenteredLabel(Width * .5f, Height * .5f, LOCTEXT("NoWaveform", "No waveform").ToString(), Theme.Muted);
			return;
		}
		const float Left = 12.f;
		const float Span = Width - 2.f * Left;
		if (Plot.CursorMs >= 0.f && Plot.CursorMs <= Plot.DurationMs && Plot.DurationMs > 0.f)
		{
			Rect(Left + Span * Plot.CursorMs / Plot.DurationMs, 0.f, 1.f, Height - 22.f, Theme.White.CopyWithNewOpacity(.75f), 6);
		}
		const int32 Tracks = Plot.Trace[2].IsEmpty() ? 2 : 3;
		const float Track = (Height - 24.f) / Tracks;
		for (int32 Mark = 0; Mark <= 4; ++Mark)
		{
			const float X = Left + Span * Mark / 4.f;
			Rect(X, 24.f, 1.f, Height - 48.f, Theme.Grid);
			if (Width < 300.f && Mark % 2) { continue; }
			const bool bSeconds = Plot.DurationMs >= 1000.f;
			const FString Tick = bSeconds ? FString::Printf(TEXT("%.2f"), Plot.DurationMs * Mark / 4000.f)
				: FString::Printf(TEXT("%.1f"), Plot.DurationMs * Mark / 4.f);
			if (Mark == 0) { Label(Left, Height - 18.f, TEXT("0"), Theme.Muted, 8); }
			else if (Mark == 4) { RightLabel(X, Height - 18.f, Tick + (bSeconds ? TEXT(" s") : TEXT(" ms")), Theme.Muted, 8); }
			else { CenteredLabel(X, Height - 12.f, Tick, Theme.Muted, 8, false); }
		}
		for (int32 Side = 0; Side < Tracks; ++Side)
		{
			const float Top = Side * Track;
			const float Mid = Top + Track * .5f + 11.f;
			const FLinearColor Color = Side == 0 ? Theme.Blue : Side == 1 ? Theme.Orange : Theme.Green;
			const auto& Loop = Side == 2 ? Plot.SpeakerLoop : Plot.GripLoop;
			if (Plot.DurationMs > 0.f && Track > 30.f && Loop.IsSet())
			{
				const float Pixels = Span / (Plot.DurationMs * 48.f);
				const float Start = Left + Pixels * Loop.StartFrame;
				const float End = Left + Pixels * Loop.EndFrame;
				Rect(Start, Top + 24.f, End - Start, Track - 26.f, Color.CopyWithNewOpacity(.12f));
				Rect(Start, Top + 24.f, 1.f, Track - 26.f, Color.CopyWithNewOpacity(.8f), 1);
				Rect(End, Top + 24.f, 1.f, Track - 26.f, Color.CopyWithNewOpacity(.8f), 1);
			}
			Label(Left, Top + 5.f, Side == 0 ? LOCTEXT("LeftGrip", "Left grip").ToString() : Side == 1 ? LOCTEXT("RightGrip", "Right grip").ToString() : LOCTEXT("Speaker", "Speaker").ToString(), Color, 9, true);
			RightLabel(Width - Left, Top + 5.f, FText::Format(LOCTEXT("Peak0", "Peak {0}%"),
				FText::FromString(FString::Printf(TEXT("%.0f"), Plot.Peak[Side] * 100.f))).ToString(),
				Theme.Muted, 8, false, true);
			Rect(Left, Mid, Span, 1.f, Theme.Header);
			const TArray<float>& Trace = Plot.Trace[Side];
			TArray<FVector2f> Points;
			Points.Reserve(Trace.Num());
			for (int32 I = 0; I < Trace.Num(); ++I)
			{
				Points.Emplace(Left + Span * I / (Trace.Num() - 1), Mid - (Track * .5f - 16.f) * Trace[I]);
			}
			FSlateDrawElement::MakeLines(List, Layer + 3, Geo.ToPaintGeometry(), MoveTemp(Points),
				ESlateDrawEffect::None, Color, true, 1.5f);
		}
	}

	void DrawDpadKey(float CX, float CY, float Size, uint32 Bit, FVector2f Dir) const
	{
		const bool bPressed = (Data.Controls.Buttons & Bit) != 0;
		RoundedBox(CX - Size * 0.5f, CY - Size * 0.5f, Size, Size, bPressed ? Theme.Primary : Theme.Panel,
			bPressed ? Theme.Blue : Theme.Border, 2);
		const FVector2f Perp{-Dir.Y, Dir.X};
		const FVector2f Tip{CX + Dir.X * 4.5f, CY + Dir.Y * 4.5f};
		const FVector2f Base{CX - Dir.X * 3.5f, CY - Dir.Y * 3.5f};
		TArray<FVector2f> Arrow{
			Base + Perp * 4.5f,
			Tip,
			Base - Perp * 4.5f,
			Base + Perp * 4.5f
		};
		FSlateDrawElement::MakeLines(List, Layer + 5, Geo.ToPaintGeometry(), MoveTemp(Arrow), ESlateDrawEffect::None,
			bPressed ? Theme.White : Theme.Muted, true, 1.6f);
	}

	void DrawFaceButton(float CX, float CY, float Radius, uint32 Bit, int32 Symbol) const
	{
		const bool bPressed = (Data.Controls.Buttons & Bit) != 0;
		const FLinearColor Accent = Symbol == 0 ? Theme.Green : Symbol == 1 ? Theme.Red :
			Symbol == 2 ? Theme.Blue : Theme.Purple;
		Disc(CX, CY, Radius, bPressed ? Theme.Primary : Theme.Panel, 2);
		Ring(CX, CY, Radius, bPressed ? Theme.Blue : Theme.Border, 1.3f, 4, 28);
		const FLinearColor Glyph = bPressed ? Theme.White : Accent;
		const float S = Radius * 0.45f;
		if (Symbol == 0) // Triangle
		{
			TArray<FVector2f> Tri{{CX, CY - S}, {CX - S, CY + S * 0.85f}, {CX + S, CY + S * 0.85f}, {CX, CY - S}};
			FSlateDrawElement::MakeLines(List, Layer + 5, Geo.ToPaintGeometry(), MoveTemp(Tri), ESlateDrawEffect::None, Glyph, true, 1.8f);
		}
		else if (Symbol == 1) // Circle
		{
			Ring(CX, CY, S * 0.9f, Glyph, 1.8f, 5, 24);
		}
		else if (Symbol == 2) // Cross
		{
			Line({CX - S * 0.85f, CY - S * 0.85f}, {CX + S * 0.85f, CY + S * 0.85f}, Glyph, 1.9f, 5);
			Line({CX + S * 0.85f, CY - S * 0.85f}, {CX - S * 0.85f, CY + S * 0.85f}, Glyph, 1.9f, 5);
		}
		else // Square
		{
			TArray<FVector2f> Box{{CX - S * 0.8f, CY - S * 0.8f}, {CX + S * 0.8f, CY - S * 0.8f},
				{CX + S * 0.8f, CY + S * 0.8f}, {CX - S * 0.8f, CY + S * 0.8f}, {CX - S * 0.8f, CY - S * 0.8f}};
			FSlateDrawElement::MakeLines(List, Layer + 5, Geo.ToPaintGeometry(), MoveTemp(Box), ESlateDrawEffect::None, Glyph, true, 1.8f);
		}
	}

	// Neutral UE5 hardware schematic (intentionally avoids controller shell / trade-dress contours).
	void Controls() const
	{
		DrawViewportGrid(24.f);
		const auto& Pad = Data.Controls;
		const float Margin = 14.f;
		const float HalfW = (Width - Margin * 3.f) * 0.5f;

		// Row 1: L2 / R2 analog trigger travel bars.
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const bool bLeft = Side == 0;
			const float X = bLeft ? Margin : Margin * 2.f + HalfW;
			const float Value = FMath::Clamp(bLeft ? Pad.L2 : Pad.R2, 0.f, 1.f);
			Label(X, 9.f, bLeft ? TEXT("L2") : TEXT("R2"), Theme.Text, 9, true);
			const float BarX = X + 24.f;
			const float BarW = FMath::Max(40.f, HalfW - 64.f);
			RoundedBox(BarX, 11.f, BarW, 10.f, Theme.Header, Theme.Border, 1);
			if (Value > 0.005f)
			{
				Rect(BarX + 1.f, 12.f, (BarW - 2.f) * Value, 8.f, Theme.Primary, 3);
			}
			RightLabel(X + HalfW, 9.f, FString::Printf(TEXT("%.2f"), Value), Theme.Muted, 9, false, true);

			// Row 2: L1 / R1 bumper indicators.
			const bool bBumper = (Pad.Buttons & (bLeft ? 0x400u : 0x800u)) != 0;
			const float BumperW = FMath::Clamp(HalfW * 0.52f, 64.f, 120.f);
			const float BumperX = bLeft ? X : X + HalfW - BumperW;
			RoundedBox(BumperX, 30.f, BumperW, 20.f, bBumper ? Theme.Primary : Theme.Panel,
				bBumper ? Theme.Blue : Theme.Border, 2);
			CenteredLabel(BumperX + BumperW * 0.5f, 40.f, bLeft ? TEXT("L1") : TEXT("R1"),
				bBumper ? Theme.White : Theme.Text, 9, true);
		}

		// Row 3: D-Pad (left), Touch surface + Light Bar + System buttons (center), Face buttons (right).
		const float MidY = 104.f;
		const float LeftCX = FMath::Max(54.f, Width * 0.16f);
		const float RightCX = FMath::Min(Width - 54.f, Width * 0.84f);
		const float Step = 24.f;
		DrawDpadKey(LeftCX, MidY - Step, 22.f, 0x40u, {0.f, -1.f});
		DrawDpadKey(LeftCX, MidY + Step, 22.f, 0x80u, {0.f, 1.f});
		DrawDpadKey(LeftCX - Step, MidY, 22.f, 0x100u, {-1.f, 0.f});
		DrawDpadKey(LeftCX + Step, MidY, 22.f, 0x200u, {1.f, 0.f});
		Disc(LeftCX, MidY, 4.f, Theme.Header, 2);

		const float FaceOffset = 25.f;
		const float FaceR = 13.f;
		DrawFaceButton(RightCX, MidY - FaceOffset, FaceR, 0x20u, 0); // Triangle
		DrawFaceButton(RightCX + FaceOffset, MidY, FaceR, 0x08u, 1); // Circle
		DrawFaceButton(RightCX, MidY + FaceOffset, FaceR, 0x04u, 2); // Cross
		DrawFaceButton(RightCX - FaceOffset, MidY, FaceR, 0x10u, 3); // Square

		// Center neutral touch surface schematic + labeled light bar indicator + system buttons.
		const float PadW = FMath::Clamp(Width * 0.32f, 110.f, 180.f);
		const float PadH = 48.f;
		const float PadX = (Width - PadW) * 0.5f;
		const float PadY = 58.f;
		RoundedBox(PadX, PadY, PadW, PadH, Theme.Recessed, Data.bClick ? Theme.Primary : Theme.Border, 2);
		for (int32 I = 1; I < 4; ++I)
		{
			Rect(PadX + PadW * I / 4.f, PadY + 1.f, 1.f, PadH - 2.f, Theme.Grid, 3);
			Rect(PadX + 1.f, PadY + PadH * I / 4.f, PadW - 2.f, 1.f, Theme.Grid, 3);
		}
		for (int32 Slot = 0; Slot < 2; ++Slot)
		{
			if (Data.bDown[Slot])
			{
				const float PX = PadX + 6.f + (PadW - 12.f) * static_cast<float>(Data.Position[Slot].X);
				const float PY = PadY + 6.f + (PadH - 12.f) * static_cast<float>(Data.Position[Slot].Y);
				Disc(PX, PY, 5.f, Slot ? Theme.Orange : Theme.Blue, 5);
			}
		}

		const double Now = FPlatformTime::Seconds();
		const bool bLightOn = Data.ActiveUntil[static_cast<int32>(ESlot::Light)] > Now;
		const FLinearColor LightTint = bLightOn ? FLinearColor{Data.ActiveLightColor} : Theme.Header;
		const float LightY = PadY + PadH + 7.f;
		Label(PadX, LightY - 2.f, LOCTEXT("Light", "Light").ToString(), bLightOn ? Theme.Text : Theme.Muted, 8, false);
		const float BarOffset = 32.f;
		RoundedBox(PadX + BarOffset, LightY + 1.f, FMath::Max(24.f, PadW - BarOffset), 8.f,
			LightTint, bLightOn ? Theme.White : Theme.Border, 2);

		const float SysY = LightY + 18.f;
		const float SysW = (PadW - 8.f) * 0.5f;
		const bool bView = (Pad.Buttons & 2u) != 0;
		const bool bMenu = (Pad.Buttons & 1u) != 0;
		RoundedBox(PadX, SysY, SysW, 20.f, bView ? Theme.Primary : Theme.Panel, bView ? Theme.Blue : Theme.Border, 2);
		CenteredLabel(PadX + SysW * 0.5f, SysY + 10.f,
			Data.Caps.Model == ESonyPadModel::DualShock4 ? TEXT("SHARE") : LOCTEXT("Create", "Create").ToString(),
			bView ? Theme.White : Theme.Muted, 8, true);
		RoundedBox(PadX + SysW + 8.f, SysY, SysW, 20.f, bMenu ? Theme.Primary : Theme.Panel, bMenu ? Theme.Blue : Theme.Border, 2);
		CenteredLabel(PadX + SysW + 8.f + SysW * 0.5f, SysY + 10.f,
			Data.Caps.Model == ESonyPadModel::DualShock4 ? TEXT("OPTIONS") : LOCTEXT("Options", "Options").ToString(),
			bMenu ? Theme.White : Theme.Muted, 8, true);

		// Row 4: Left & Right Stick polar plots.
		const float StickY = 192.f;
		const float StickR = 25.f;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const bool bLeft = Side == 0;
			const float CX = Width * (bLeft ? 0.27f : 0.73f);
			const bool bClicked = (Pad.Buttons & (bLeft ? 0x1000u : 0x2000u)) != 0;
			const FVector2D Stick = bLeft ? Pad.LeftStick : Pad.RightStick;
			const FLinearColor Accent = bLeft ? Theme.Blue : Theme.Orange;
			Disc(CX, StickY, StickR, Theme.Header, 2);
			Ring(CX, StickY, StickR, bClicked ? Accent : Theme.Border, bClicked ? 2.4f : 1.3f, 4, 32);
			Ring(CX, StickY, StickR * 0.55f, Theme.Grid, 1.f, 3, 24);
			Rect(CX - StickR + 2.f, StickY, (StickR - 2.f) * 2.f, 1.f, Theme.Grid, 3);
			Rect(CX, StickY - StickR + 2.f, 1.f, (StickR - 2.f) * 2.f, Theme.Grid, 3);
			const float DotX = CX + static_cast<float>(Stick.X) * (StickR - 5.f);
			const float DotY = StickY - static_cast<float>(Stick.Y) * (StickR - 5.f);
			Disc(DotX, DotY, 5.f, Accent, 5);
			CenteredLabel(CX, StickY + StickR + 11.f,
				FString::Printf(TEXT("%s %+.2f,%+.2f"), bLeft ? TEXT("L3") : TEXT("R3"), Stick.X, Stick.Y),
				bClicked ? Theme.White : Theme.Muted, 8, bClicked, true);
		}

		// Footer strip: Touch contacts & physical click summary.
		const float FootY = Height - 22.f;
		Rect(Margin, FootY - 4.f, Width - Margin * 2.f, 1.f, Theme.Border, 1);
		for (int32 Slot = 0; Slot < 2; ++Slot)
		{
			const float SX = Margin + (Slot ? Width * 0.32f : 0.f);
			Disc(SX + 4.f, FootY + 7.f, 3.5f, Slot ? Theme.Orange : Theme.Blue, 3);
			const FString Value = Data.bDown[Slot]
				? FString::Printf(TEXT("T%d %.2f,%.2f"), Slot, Data.Position[Slot].X, Data.Position[Slot].Y)
				: (Data.Caps.TouchContacts > Slot ? FText::Format(LOCTEXT("T0Up", "T{0} Up"), Slot).ToString() : FString::Printf(TEXT("T%d N/A"), Slot));
			Label(SX + 12.f, FootY + 1.f, Value, Theme.Muted, 8, false, true);
		}
		const FString ClickText = Data.bPhysicalClick
			? FText::Format(LOCTEXT("Click01", "Click: {0} ({1})"), Data.bClick ? LOCTEXT("Pressed", "DOWN") : LOCTEXT("Released", "Up"),
				Data.Clicks).ToString()
			: LOCTEXT("ClickNA", "Click: N/A").ToString();
		RightLabel(Width - Margin, FootY + 1.f, ClickText, Data.bClick ? Theme.Blue : Theme.Muted, 8, Data.bClick, true);
	}

	void GyroCurve() const
	{
		DrawViewportGrid(24.f);
		const float Margin = 12.f;
		const FLinearColor AxisColors[]{Theme.Red, Theme.Green, Theme.Blue};
		const TCHAR* AxisNames[]{TEXT("X"), TEXT("Y"), TEXT("Z")};

		// Top: Rolling Gyroscope curve trace (rad/s).
		Label(Margin, 7.f, LOCTEXT("GyroscopeRadS", "Gyroscope (rad/s)").ToString(), Theme.Text, 9, true);
		const FString GyroStatus = Data.bGyroLive ? LOCTEXT("LIVE", "LIVE").ToString() : (Data.Caps.bGyroscope ? LOCTEXT("Waiting", "Waiting").ToString() : LOCTEXT("NotApplicable", "N/A").ToString());
		RightLabel(Width - Margin, 7.f, GyroStatus, Data.bGyroLive ? Theme.Green : Theme.Muted, 8, true, true);

		const float GraphX = Margin;
		const float GraphY = 25.f;
		const float GraphW = FMath::Max(80.f, Width - Margin * 2.f);
		const float GraphH = 74.f;
		const float MidY = GraphY + GraphH * 0.5f;
		RoundedBox(GraphX, GraphY, GraphW, GraphH, Theme.Recessed, Theme.Border, 1);
		Rect(GraphX + 1.f, MidY, GraphW - 2.f, 1.f, Theme.Border, 2);
		Rect(GraphX + 1.f, GraphY + GraphH * 0.25f, GraphW - 2.f, 1.f, Theme.Grid, 2);
		Rect(GraphX + 1.f, GraphY + GraphH * 0.75f, GraphW - 2.f, 1.f, Theme.Grid, 2);

		if (History && History->GyroCount > 1)
		{
			const int32 Count = History->GyroCount;
			const int32 StartIdx = (History->GyroHead - Count + FPlotHistory::GyroSamples) % FPlotHistory::GyroSamples;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				TArray<FVector2f> Curve;
				Curve.Reserve(Count);
				for (int32 I = 0; I < Count; ++I)
				{
					const FVector& Sample = History->Gyro[(StartIdx + I) % FPlotHistory::GyroSamples];
					const float T = static_cast<float>(I) / static_cast<float>(FPlotHistory::GyroSamples - 1);
					const float Norm = FMath::Clamp(static_cast<float>(Sample[Axis]) / 4.f, -1.f, 1.f);
					Curve.Emplace(GraphX + 2.f + T * (GraphW - 4.f), MidY - Norm * (GraphH * 0.44f));
				}
				FSlateDrawElement::MakeLines(List, Layer + 4, Geo.ToPaintGeometry(), MoveTemp(Curve),
					ESlateDrawEffect::None, AxisColors[Axis], true, 1.6f);
			}
		}

		// Axis live readouts directly beneath curve.
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float RX = Margin + Axis * (GraphW / 3.f);
			Label(RX, GraphY + GraphH + 4.f,
				Data.bGyroLive ? FString::Printf(TEXT("%s %+.2f"), AxisNames[Axis], Data.Gyro[Axis])
					: FString::Printf(TEXT("%s --"), AxisNames[Axis]),
				AxisColors[Axis], 8, true, true);
		}

		// Bottom: 3-axis Acceleration bipolar bars (m/s^2) + gravity magnitude.
		const float AccelTop = 122.f;
		Rect(Margin, AccelTop - 4.f, GraphW, 1.f, Theme.Border, 1);
		const double Mag = Data.Accel.Size();
		const FString AccelTitle = Data.bAccelLive
			? FText::Format(LOCTEXT("AccelMSA01", "Accel (m/s²) · |a| {0} ({1}g)"),
				FText::FromString(FString::Printf(TEXT("%.2f"), Mag)),
				FText::FromString(FString::Printf(TEXT("%.2f"), Mag / 9.80665))).ToString()
			: LOCTEXT("AccelerationMS", "Acceleration (m/s²)").ToString();
		Label(Margin, AccelTop + 1.f, AccelTitle, Theme.Text, 8, true);
		const FString AccelStatus = Data.bAccelLive ? LOCTEXT("LIVE", "LIVE").ToString() : (Data.Caps.bAccelerometer ? LOCTEXT("Waiting", "Waiting").ToString() : LOCTEXT("NotApplicable", "N/A").ToString());
		RightLabel(Width - Margin, AccelTop + 1.f, AccelStatus, Data.bAccelLive ? Theme.Green : Theme.Muted, 8, true, true);

		const float TrackX = Margin + 20.f;
		const float TrackW = FMath::Max(60.f, Width - Margin * 2.f - 84.f);
		const float TrackCenter = TrackX + TrackW * 0.5f;
		const float HalfTrack = TrackW * 0.5f;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float Y = AccelTop + 24.f + Axis * 17.f;
			const double Val = Data.Accel[Axis];
			const float Offset = HalfTrack * FMath::Clamp(static_cast<float>(Val) / 19.6133f, -1.f, 1.f);
			Label(Margin, Y - 6.f, AxisNames[Axis], AxisColors[Axis], 8, true);
			Rect(TrackX, Y - 2.f, TrackW, 5.f, Theme.Header, 1);
			if (Data.bAccelLive && FMath::Abs(Offset) > 0.5f)
			{
				Rect(TrackCenter + FMath::Min(Offset, 0.f), Y - 2.f, FMath::Abs(Offset), 5.f, AxisColors[Axis], 2);
			}
			Rect(TrackCenter, Y - 5.f, 1.f, 11.f, Theme.Border, 3);
			RightLabel(Width - Margin, Y - 6.f, Data.bAccelLive ? FString::Printf(TEXT("%+.2f"), Val) : TEXT("--"),
				Theme.Muted, 8, false, true);
		}
	}

	void Touch() const
	{
		DrawViewportGrid(24.f);
		const float Margin = 10.f;
		const float PadW = FMath::Clamp(Width * 0.48f, 110.f, 220.f);
		const float PadH = FMath::Max(80.f, Height - Margin * 2.f);
		RoundedBox(Margin, Margin, PadW, PadH, Theme.Recessed, Data.bClick ? Theme.Primary : Theme.Border, 1);
		for (int32 I = 1; I < 4; ++I)
		{
			Rect(Margin + PadW * I / 4.f, Margin + 1.f, 1.f, PadH - 2.f, Theme.Grid, 2);
			Rect(Margin + 1.f, Margin + PadH * I / 4.f, PadW - 2.f, 1.f, Theme.Grid, 2);
		}

		for (int32 Slot = 0; Slot < 2; ++Slot)
		{
			const FLinearColor Tint = Slot ? Theme.Orange : Theme.Blue;
			if (History && History->TrailCount[Slot] > 1)
			{
				TArray<FVector2f> Trail;
				Trail.Reserve(History->TrailCount[Slot]);
				for (int32 I = 0; I < History->TrailCount[Slot]; ++I)
				{
					const FVector2D& Pt = History->Trails[Slot][I];
					Trail.Emplace(Margin + 8.f + (PadW - 16.f) * static_cast<float>(Pt.X),
						Margin + 8.f + (PadH - 16.f) * static_cast<float>(Pt.Y));
				}
				FSlateDrawElement::MakeLines(List, Layer + 3, Geo.ToPaintGeometry(), MoveTemp(Trail),
					ESlateDrawEffect::None, Tint.CopyWithNewOpacity(0.45f), true, 2.f);
			}
			if (Data.bDown[Slot])
			{
				const float CX = Margin + 8.f + (PadW - 16.f) * static_cast<float>(Data.Position[Slot].X);
				const float CY = Margin + 8.f + (PadH - 16.f) * static_cast<float>(Data.Position[Slot].Y);
				Rect(CX, Margin + 1.f, 1.f, PadH - 2.f, Tint.CopyWithNewOpacity(0.28f), 3);
				Rect(Margin + 1.f, CY, PadW - 2.f, 1.f, Tint.CopyWithNewOpacity(0.28f), 3);
				Disc(CX, CY, 9.f, Tint.CopyWithNewOpacity(0.24f), 4);
				Ring(CX, CY, 9.f, Tint, 1.8f, 5, 24);
				CenteredLabel(CX, CY, FString::FromInt(Slot), Theme.White, 8, true);
			}
		}

		const float InfoX = Margin + PadW + 12.f;
		for (int32 Slot = 0; Slot < 2; ++Slot)
		{
			const FLinearColor Tint = Slot ? Theme.Orange : Theme.Blue;
			const float RowY = Margin + 4.f + Slot * 38.f;
			Disc(InfoX + 4.f, RowY + 6.f, 3.5f, Tint, 3);
			Label(InfoX + 12.f, RowY, FText::Format(LOCTEXT("Touch0", "Touch {0}"), Slot).ToString(), Theme.Text, 8, true);
			const FString Value = Data.bDown[Slot]
				? FString::Printf(TEXT("%.3f, %.3f"), Data.Position[Slot].X, Data.Position[Slot].Y)
				: (Data.Caps.TouchContacts > Slot ? LOCTEXT("Released", "Up").ToString() : LOCTEXT("NotApplicable", "N/A").ToString());
			Label(InfoX + 12.f, RowY + 15.f, Value, Data.bDown[Slot] ? Theme.Text : Theme.Muted, 8, false, true);
		}

		const float ClickY = Margin + 84.f;
		Label(InfoX, ClickY, LOCTEXT("PadClick", "Pad Click").ToString(), Theme.Text, 8, true);
		Label(InfoX, ClickY + 15.f, Data.bPhysicalClick
			? FString::Printf(TEXT("%s (%d)"), Data.bClick ? *LOCTEXT("Pressed", "DOWN").ToString() : *LOCTEXT("Released", "Up").ToString(), Data.Clicks)
			: LOCTEXT("Unavailable", "Unavailable").ToString(),
			Data.bClick ? Theme.Blue : Theme.Muted, 8, Data.bClick, true);
		if (Data.bPhysicalClick && !Data.Caps.bTouchClick)
		{
			Label(InfoX, ClickY + 31.f, LOCTEXT("UEMapped", "UE mapped").ToString(), Theme.Orange, 8, false);
		}
	}

	void TriggerCurve() const
	{
		DrawViewportGrid(24.f);
		const float Margin = 12.f;
		const FTriggerCurve Profile{Trigger};

		Label(Margin, 6.f, Profile.bVib ? LOCTEXT("VibrationProfileZones09", "Vibration Profile (Zones 0–9)").ToString() : LOCTEXT("ResistanceProfileZones09", "Resistance Profile (Zones 0–9)").ToString(),
			Theme.Text, 8, true);
		if (Width >= 300.f)
		{
			RightLabel(Width - Margin, 6.f,
				FString::Printf(TEXT("L2 %.0f%%  ·  R2 %.0f%%"), Data.Controls.L2 * 100.f, Data.Controls.R2 * 100.f),
				Theme.Muted, 8, false, true);
		}

		const float GX = Margin;
		const float GY = 24.f;
		const float GW = FMath::Max(100.f, Width - Margin * 2.f);
		const float GH = FMath::Max(44.f, Height - 44.f);
		const float BaseY = GY + GH;
		RoundedBox(GX, GY, GW, GH, Theme.Recessed, Theme.Border, 1);

		const float ZoneW = (GW - 2.f) / 10.f;
		const FLinearColor ModeColor = Profile.bWeapon ? Theme.Orange : (Profile.bVib ? Theme.Green : Theme.Blue);

		for (int32 Z = 0; Z < 10; ++Z)
		{
			const float ZX = GX + 1.f + Z * ZoneW;
			if (Z > 0)
			{
				Rect(ZX, GY + 1.f, 1.f, GH - 2.f, Theme.Grid, 2);
			}
			CenteredLabel(ZX + ZoneW * 0.5f, BaseY + 9.f, FString::FromInt(Z), Theme.Muted, 8, false, true);
			if (Profile.bActive)
			{
				const bool bInRange = Profile.bWeapon ? (Z >= Profile.Start && Z <= Profile.End) : (Z >= Profile.Start);
				if (bInRange)
				{
					const float BarH = (GH - 8.f) * (static_cast<float>(Profile.Strength) / 8.f);
					Rect(ZX + 1.f, BaseY - 1.f - BarH, ZoneW - 2.f, BarH, ModeColor.CopyWithNewOpacity(0.18f), 2);
				}
			}
		}

		// Resistance curve polyline across zones 0..9.
		constexpr int32 Steps = 60;
		TArray<FVector2f> Curve;
		Curve.Reserve(Steps + 1);
		for (int32 I = 0; I <= Steps; ++I)
		{
			const float T = static_cast<float>(I) / Steps;
			const float Force = Profile.Force(T * 9.f);
			Curve.Emplace(GX + 2.f + T * (GW - 4.f), BaseY - 3.f - Force * (GH - 10.f));
		}
		FSlateDrawElement::MakeLines(List, Layer + 4, Geo.ToPaintGeometry(), MoveTemp(Curve),
			ESlateDrawEffect::None, Profile.bActive ? ModeColor : Theme.Muted, true, 2.f);

		// Live L2 (Green) and R2 (Orange) trigger travel scrub lines.
		if (!Data.Controls.bReady) { return; }
		const float L2X = GX + 2.f + FMath::Clamp(Data.Controls.L2, 0.f, 1.f) * (GW - 4.f);
		const float R2X = GX + 2.f + FMath::Clamp(Data.Controls.R2, 0.f, 1.f) * (GW - 4.f);
		Line({L2X, GY + 2.f}, {L2X, BaseY - 2.f}, Theme.Green, 1.8f, 5);
		Line({R2X, GY + 2.f}, {R2X, BaseY - 2.f}, Theme.Orange, 1.8f, 5);
	}
};
}

namespace
{
constexpr float FeedbackLeft = 62.f;
constexpr float FeedbackRight = 10.f;
constexpr float FeedbackTop = 21.f;
constexpr float FeedbackRow = 23.f;
constexpr float EdgePixels = 5.f;

[[nodiscard]] float AtPointer(const FGeometry& Geometry, const FPointerEvent& Event, float Origin, float Range)
{
	const FVector2f Local{Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())};
	const float Width = FMath::Max(1.f, Geometry.GetLocalSize().X - FeedbackLeft - FeedbackRight);
	return Origin + Range * FMath::Clamp((Local.X - FeedbackLeft) / Width, 0.f, 1.f);
}
}

void SSonyPadFeedbackTimeline::Construct(const FArguments& Args)
{
	Draft = Args._Draft;
	PreviewSeconds = Args._PreviewSeconds;
	FocusTarget = Args._FocusTarget;
	OnSeek = Args._OnSeek;
	OnRegion = Args._OnRegion;
	OnCueChanged = Args._OnCueChanged;
	SetClipping(EWidgetClipping::ClipToBounds);
}

int32 SSonyPadFeedbackTimeline::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
	FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool) const
{
	const FVector2f Size = Geometry.GetLocalSize();
	if (Size.X < 130.f) { return Layer; }
	const FPlot P{Geometry, Elements, Layer, Size.X, Size.Y, Diagnostics().View, nullptr, {}, FPalette{Style}};
	const auto& T = Draft->Timeline;
	const bool bOverview = PreviewSeconds.IsSet();
	const float Playhead = bOverview ? PreviewSeconds.Get() :
		Draft->PreviewingCue() ? Draft->CueStart(Draft->PreviewCue()) + Draft->CueElapsed() : Draft->Cursor;
	const float Full = FFeedbackTimeline::Seconds(FMath::Max(T.PreviewEnd, T.MutedEnd));
	const float Range = bOverview ? FMath::Max(Full, T.End == MAX_int64 ? FMath::Max(2.f, FMath::CeilToFloat(Playhead)) : .001f)
		: Draft->bScrubbing ? DragRange : Draft->VisibleSeconds();
	const float Origin = bOverview ? 0.f : Draft->bScrubbing ? DragOrigin : Draft->ViewStart();
	const float Right = Size.X - FeedbackRight;
	const float Width = Right - FeedbackLeft;
	const float Scale = Width / Range;
	const auto Pixel = [&](float Seconds) { return FeedbackLeft + (Seconds - Origin) * Scale; };
	const auto Visible = [Right](float X) { return X >= FeedbackLeft && X <= Right; };
	const FLinearColor Colors[]{P.Theme.Blue, P.Theme.Orange, P.Theme.Purple, P.Theme.Green};
	const FString Names[]{TEXT("L2"), TEXT("R2"), LOCTEXT("Grips", "Grips").ToString(), LOCTEXT("Speaker", "Speaker").ToString()};
	P.Rect(0.f, 0.f, Size.X, Size.Y, P.Theme.Recessed);
	for (int32 Lane = 0; Lane < 4; ++Lane)
	{
		const float Y = FeedbackTop + Lane * FeedbackRow;
		P.Label(6.f, Y + 2.f, Names[Lane], Colors[Lane], 8, true);
		P.Rect(FeedbackLeft, Y, Width, 19.f, P.Theme.Panel);
	}
	if (!Draft->bTimelineValid || (!T.End && !T.MutedEnd))
	{
		P.CenteredLabel(Size.X * .5f + 24.f, 62.f, LOCTEXT("SetUpTheTriggerAndAudio", "Set up the trigger and audio tracks").ToString(), P.Theme.Muted, 8);
		return Layer + 8;
	}

	const bool bMoving = Drag == EDrag::Cue && Proposal.Index != INDEX_NONE;
	if (!bOverview && Draft->SnapMilliseconds > 0)
	{
		float Step = Draft->SnapMilliseconds * .001f;
		while (Step * Scale < 7.f) { Step *= 2.f; }
		const float First = FMath::CeilToFloat(Origin / Step) * Step;
		for (int32 I = 0; I <= FMath::CeilToInt(Range / Step); ++I)
		{
			const float X = Pixel(First + I * Step);
			if (Visible(X)) { P.Rect(X, 18.f, 1.f, Size.Y - 20.f, P.Theme.Muted.CopyWithNewOpacity(.17f), 1); }
		}
	}
	const int32 Divisions = Width < 300.f ? 2 : 4;
	for (int32 Mark = 0; Mark <= Divisions; ++Mark)
	{
		const float Fraction = static_cast<float>(Mark) / Divisions;
		const float At = FeedbackLeft + Width * Fraction;
		if (!bMoving && Drag != EDrag::Region)
		{
			const FString Time = FString::Printf(TEXT("%.*f s"), Range < 1.f ? 3 : Range < 8.f ? 2 : 1, Origin + Range * Fraction);
			if (Mark == Divisions) { P.RightLabel(At, 2.f, Time, P.Theme.Muted, 8); }
			else if (!Mark) { P.Label(At, 2.f, Time, P.Theme.Muted, 8); }
			else { P.CenteredLabel(At, 9.f, Time, P.Theme.Muted, 8, false); }
		}
		P.Rect(At, 17.f, 1.f, Size.Y - 19.f, P.Theme.Border, 1);
	}

	const float First = Drag == EDrag::Region ? FMath::Min(Anchor, Endpoint) : Draft->LoopStart();
	const float Last = Drag == EDrag::Region ? FMath::Max(Anchor, Endpoint) : Draft->LoopEnd();
	if (!bOverview && First < Last && Last > Origin && First < Origin + Range)
	{
		const float A = Pixel(First), B = Pixel(Last);
		const float In = FMath::Max(FeedbackLeft, A), Out = FMath::Min(Right, B);
		P.Rect(In, 18.f, Out - In, Size.Y - 20.f, P.Theme.Blue.CopyWithNewOpacity(.15f), 1);
		P.Rect(In, 17.f, Out - In, 2.f, P.Theme.Blue, 5);
		for (const float X : {A, B})
		{
			if (!Visible(X)) { continue; }
			P.Rect(X - 1.f, 15.f, 2.f, Size.Y - 16.f, P.Theme.Blue, 6);
			P.Rect(X - 3.f, 14.f, 7.f, 7.f, P.Theme.Blue, 6);
		}
	}
	if (Drag == EDrag::Region)
	{
		P.Label(FeedbackLeft, 1.f, FText::Format(LOCTEXT("Loop01S", "Loop   {0} – {1} s"),
			FText::FromString(FString::Printf(TEXT("%.3f"), First)),
			FText::FromString(FString::Printf(TEXT("%.3f"), Last))).ToString(), P.Theme.Blue, 8, true);
	}
	if (bMoving)
	{
		const auto Message = Proposal.bAllowed ? FText::Format(LOCTEXT("CueDragTiming", "Cue {0}    {1} – {2} s    ·    {3} s"), Proposal.Index + 1,
			FText::FromString(FString::Printf(TEXT("%.3f"), FFeedbackTimeline::Seconds(Proposal.Span.Start))),
			FText::FromString(FString::Printf(TEXT("%.3f"), FFeedbackTimeline::Seconds(Proposal.Span.End))),
			FText::FromString(FString::Printf(TEXT("%.3f"), FFeedbackTimeline::Seconds(Proposal.Span.End - Proposal.Span.Start)))).ToString() :
			FString{Draft->HasLockedSelection() ? LOCTEXT("UnlockTheSelectionToEditTiming", "Unlock the selection to edit timing").ToString() : LOCTEXT("CueOverlapOnL2OrR2", "Cue overlap on L2 or R2").ToString()};
		P.Label(FeedbackLeft, 1.f, Message, Proposal.bAllowed ? P.Theme.White : P.Theme.Red, 8, true);
	}
	const float Marker = Pixel(Playhead);
	const auto Block = [&](int32 Lane, FFeedbackSpan Span, int32 Cue, bool bFiltered = false)
	{
		const bool bSelected = !bOverview && Cue >= 0 && Draft->IsSelected(Cue);
		const bool bProposed = bMoving && bSelected;
		if (bProposed) { Span = Proposal.Transform(Span); }
		const float A = Pixel(FFeedbackTimeline::Seconds(Span.Start));
		const float B = Span.End == MAX_int64 ? Right : Pixel(FFeedbackTimeline::Seconds(Span.End));
		if (A >= Right || B <= FeedbackLeft) { return; }
		const float Left = FMath::Max(FeedbackLeft, A);
		const float W = FMath::Min(Right - Left, FMath::Max(2.f, FMath::Min(Right, B) - Left - 1.f));
		const float Y = FeedbackTop + 1.f + Lane * FeedbackRow;
		const auto& CueStyle = Draft->Style(Cue);
		const auto Tint = CueStyle.Color == ESonyPadLayerColor::Automatic ? Colors[Lane] : LayerTint(CueStyle.Color, Cue + 1).GetColor(Style);
		const bool bPreview = Cue >= 0 && Draft->PreviewCue() == Cue;
		const bool bDim = Draft->PreviewingCue() ? !bPreview : bFiltered;
		const auto Color = bProposed && !Proposal.bAllowed ? P.Theme.Red : bDim ? P.Theme.Muted : Tint;
		const bool bPrimary = bSelected && Cue == Draft->SelectedCue;
		const bool bPlaying = bOverview && !bDim && Playhead >= 0.f && Span.Contains(FFeedbackTimeline::Frames(Playhead));
		P.RoundedBox(Left, Y, W, 17.f, (Color * (bPlaying ? .55f : bPrimary ? .34f : bSelected ? .23f : .11f)).CopyWithNewOpacity(1.f),
			bPreview ? P.Theme.Green : bSelected && (!bProposed || Proposal.bAllowed) ? P.Theme.White : Color, bProposed ? 4 : 2);
		// Only label the foreground block where a muted alternative overlaps a playing cue.
		if (Cue >= 0 && !bPreview && (bFiltered || Draft->PreviewingCue()))
		{
			const auto& Other = bFiltered ? T.Side[Lane] : T.MutedSide[Lane];
			if (Other.ContainsByPredicate([&](const FTriggerSpan& Active)
				{ return (bFiltered || Active.Cue == Draft->PreviewCue()) && Active.Start < Span.End && Span.Start < Active.End; })) { return; }
		}
		if (Cue >= 0 && W > 20.f)
		{
			const bool bLockIcon = !bOverview && CueStyle.bLocked;
			const float Space = W - (bLockIcon ? 22.f : 14.f);
			FString Label = FString::FromInt(Cue + 1);
			const auto& Mix = Draft->CueMix(Cue);
			const FString State = bPreview ? LOCTEXT("Play", "Play").ToString() : Mix.bMute ? TEXT("M") : Mix.bSolo ? TEXT("S") :
				bFiltered ? LOCTEXT("Off", "Off").ToString() : TEXT("");
			if (*State && FPlot::Measure(Label + TEXT(" ") + State, FPlot::Font(8, true)).X <= Space)
			{
				Label += TEXT(" ");
				Label += State;
			}
			if (!CueStyle.Name.IsEmpty())
			{
				const FString Full = Label + TEXT("  ") + CueStyle.Name;
				if (FPlot::Measure(Full, FPlot::Font(8, true)).X <= Space) { Label = Full; }
			}
			const float TextWidth = FPlot::Measure(Label, FPlot::Font(8, true)).X;
			if (TextWidth <= Space)
			{
				const float Center = Space > 2.f * TextWidth && !CueStyle.Name.IsEmpty()
					? Left + (bLockIcon ? 20.f : 10.f) + TextWidth * .5f
					: Left + W * .5f + (bLockIcon ? 7.f : 0.f);
				P.CenteredLabel(Center, Y + 8.f, Label, P.Theme.White, 8);
			}
			if (bLockIcon)
			{
				FSlateDrawElement::MakeBox(Elements, Layer + 6,
					Geometry.ToPaintGeometry(FVector2f{12.f, 12.f}, FSlateLayoutTransform{FVector2f{Left + 4.f, Y + 2.f}}),
					FAppStyle::GetBrush(TEXT("Icons.Lock")), ESlateDrawEffect::None, P.Theme.White);
			}
			else if (!bOverview)
			{
				if (Visible(A)) { P.Rect(Left + 3.f, Y + 4.f, 2.f, 9.f, P.Theme.White.CopyWithNewOpacity(.7f), 6); }
				if (Visible(B)) { P.Rect(Left + W - 5.f, Y + 4.f, 2.f, 9.f, P.Theme.White.CopyWithNewOpacity(.7f), 6); }
			}
		}
		if (Span.End == MAX_int64 && W > 45.f) { P.RightLabel(Right - 5.f, Y + 1.f, LOCTEXT("Loop", "Loop").ToString(), P.Theme.White, 8); }
	};
	for (int32 Lane = 0; Lane < 2; ++Lane)
	{
		const FTriggerSpan* Preview = nullptr;
		for (const auto& Span : T.MutedSide[Lane])
		{
			if (Span.Cue == Draft->PreviewCue()) { Preview = &Span; }
			else { Block(Lane, Span, Span.Cue, true); }
		}
		for (const auto& Span : T.Side[Lane]) { Block(Lane, Span, Span.Cue); }
		if (Preview) { Block(Lane, *Preview, Preview->Cue, true); }
	}
	for (const auto& Span : T.Grips) { Block(2, Span, INDEX_NONE); }
	if (T.Speaker.End) { Block(3, T.Speaker, INDEX_NONE); }
	if (Visible(Marker))
	{
		P.Rect(Marker - 1.f, 18.f, 2.f, Size.Y - 19.f, P.Theme.White, 8);
		P.Disc(Marker, 18.f, 3.f, P.Theme.White, 8);
	}
	return Layer + 8;
}

FReply SSonyPadFeedbackTimeline::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (!IsEnabled() || Event.GetEffectingButton() != EKeys::LeftMouseButton || HasMouseCapture() ||
		!Draft->bTimelineValid || (!Draft->Timeline.End && !Draft->Timeline.MutedEnd)) { return FReply::Unhandled(); }
	const FVector2f Local{Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())};
	const float Width = Geometry.GetLocalSize().X - FeedbackLeft - FeedbackRight;
	if (Width <= 0.f || Local.X < FeedbackLeft - EdgePixels || Local.X > FeedbackLeft + Width + EdgePixels)
	{
		return FReply::Unhandled();
	}
	DragOrigin = Draft->ViewStart();
	DragRange = Draft->VisibleSeconds();
	PressX = static_cast<float>(Event.GetScreenSpacePosition().X);
	const float At = AtPointer(Geometry, Event, DragOrigin, DragRange);
	const float Tolerance = EdgePixels * DragRange / Width;
	const float ToIn = FMath::Abs(At - Draft->LoopStart()), ToOut = FMath::Abs(At - Draft->LoopEnd());
	OriginalTime = Draft->Cursor;
	Proposal = {};
	Draft->bScrubbing = true;
	const int32 Lane = FMath::FloorToInt((Local.Y - FeedbackTop) / FeedbackRow);
	const auto* Span = Lane >= 0 && Lane < 2 ? Draft->Timeline.EditableAt(Lane, FFeedbackTimeline::Frames(At)) : nullptr;
	PressedCue = Span ? Span->Cue : INDEX_NONE;
	bRange = Event.IsShiftDown();
	bToggle = Event.IsControlDown();
	const float Time = Event.IsAltDown() ? At : Draft->Snap(At);
	if (Span && (bToggle || bRange))
	{
		// A Shift click extends the selection. Wait for a drag before replacing the loop.
		Drag = EDrag::Select;
		Anchor = Endpoint = Time;
	}
	else if (bRange || (Local.Y < FeedbackTop && Draft->LoopRegion().IsSet() && FMath::Min(ToIn, ToOut) <= Tolerance))
	{
		Drag = EDrag::Region;
		Anchor = bRange ? Time : ToIn < ToOut ? Draft->LoopEnd() : Draft->LoopStart();
		Endpoint = Time;
	}
	else if (Span)
	{
		// Preserve the selection from before the grab for a subsequent undo.
		Draft->BeginGesture();
		if (Draft->IsSelected(PressedCue)) { Draft->SelectedCue = PressedCue; }
		else { Draft->SelectCue(PressedCue); }
		Drag = EDrag::Cue;
		const float Left = FFeedbackTimeline::Seconds(Span->Start), Right = FFeedbackTimeline::Seconds(Span->End);
		Kind = EFeedbackCueEdit::Move;
		if ((Right - Left) * Width / DragRange > 20.f)
		{
			if (At - Left <= Tolerance) { Kind = EFeedbackCueEdit::TrimStart; }
			else if (Right - At <= Tolerance) { Kind = EFeedbackCueEdit::TrimEnd; }
		}
		DragOffset = At - (Kind == EFeedbackCueEdit::TrimEnd ? Right : Left);
	}
	else
	{
		Drag = EDrag::Scrub;
		Draft->SetCursor(Time);
	}
	FReply Reply = FReply::Handled();
	if (const auto Target = FocusTarget.Pin()) { Reply.SetUserFocus(Target.ToSharedRef(), EFocusCause::Mouse); }
	return Reply.CaptureMouse(SharedThis(this));
}

void SSonyPadFeedbackTimeline::DragTo(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const float At = AtPointer(Geometry, Event, DragOrigin, DragRange);
	const float Time = Event.IsAltDown() ? At : Draft->Snap(At);
	const float Distance = FMath::Abs(static_cast<float>(Event.GetScreenSpacePosition().X) - PressX);
	if (Drag == EDrag::Select && bRange && Distance >= FSlateApplication::Get().GetDragTriggerDistance())
	{
		Drag = EDrag::Region;
	}
	if (Drag == EDrag::Region) { Endpoint = FMath::Clamp(Time, 0.f, Draft->TimelineSeconds()); }
	else if (Drag == EDrag::Scrub) { Draft->SetCursor(Time); }
	else if (Drag == EDrag::Cue)
	{
		if (Proposal.Index == INDEX_NONE && Distance < FSlateApplication::Get().GetDragTriggerDistance()) { return; }
		Proposal = Draft->ProposeCue(Kind, At - DragOffset, Event.IsAltDown());
	}
}

FReply SSonyPadFeedbackTimeline::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Drag == EDrag::None || !Draft->bScrubbing) { return FReply::Unhandled(); }
	DragTo(Geometry, Event);
	return FReply::Handled();
}

FReply SSonyPadFeedbackTimeline::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Drag == EDrag::None || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
	if (Draft->bScrubbing)
	{
		DragTo(Geometry, Event);
		Draft->bScrubbing = false;
		if (Drag == EDrag::Select)
		{
			Draft->SelectCue(PressedCue, bToggle, bRange);
		}
		else if (Drag == EDrag::Region)
		{
			OnRegion.ExecuteIfBound(FMath::Min(Anchor, Endpoint), FMath::Max(Anchor, Endpoint));
		}
		else if (Drag == EDrag::Cue && Proposal.Index != INDEX_NONE)
		{
			const FVector2f Local{Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())};
			if (Local.Y >= 0.f && Local.Y <= Geometry.GetLocalSize().Y && Draft->CommitCue(Proposal)) { OnCueChanged.ExecuteIfBound(); }
		}
		else
		{
			if (Drag == EDrag::Cue)
			{
				Draft->SelectCue(PressedCue);
				const float At = AtPointer(Geometry, Event, DragOrigin, DragRange);
				Draft->SetCursor(Event.IsAltDown() ? At : Draft->Snap(At));
			}
			OnSeek.ExecuteIfBound();
		}
	}
	if (Drag == EDrag::Cue) { Draft->EndGesture(); }
	Drag = EDrag::None;
	return FReply::Handled().ReleaseMouseCapture();
}

FReply SSonyPadFeedbackTimeline::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Draft->bScrubbing || !Event.GetWheelDelta()) { return FReply::Unhandled(); }
	if (Event.IsControlDown())
	{
		const float AnchorTime = AtPointer(Geometry, Event, Draft->ViewStart(), Draft->VisibleSeconds());
		Draft->SetZoom(Draft->Zoom() * (Event.GetWheelDelta() > 0.f ? 2.f : .5f), AnchorTime);
		return FReply::Handled();
	}
	if (Event.IsShiftDown() && Draft->Zoom() > 1.f)
	{
		Draft->PanTo(Draft->ViewStart() - Event.GetWheelDelta() * Draft->VisibleSeconds() * .2f);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SSonyPadFeedbackTimeline::OnMouseCaptureLost(const FCaptureLostEvent& Event)
{
	if (Draft->bScrubbing && Drag == EDrag::Scrub) { Draft->SetCursor(OriginalTime); }
	Draft->bScrubbing = false;
	if (Drag == EDrag::Cue) { Draft->EndGesture(); }
	Drag = EDrag::None;
	SLeafWidget::OnMouseCaptureLost(Event);
}

void SSonyPadTimeline::Construct(const FArguments& Args)
{
	Mixer = Args._Mixer;
	FocusTarget = Args._FocusTarget;
	Row = Args._Row;
	Number = Args._Number;
	bRuler = Args._Ruler;
	SetClipping(EWidgetClipping::ClipToBounds);
}

int32 SSonyPadTimeline::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
	FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool) const
{
	const FVector2f Size = Geometry.GetLocalSize();
	const float W = Size.X, H = Size.Y;
	if (W < 2.f || H < 8.f) { return Layer; }
	const FPlot P{Geometry, Elements, Layer, W, H, Diagnostics().View, nullptr, {}, FPalette{Style}};
	const float Span = Mixer->VisibleSeconds();
	const float Origin = Mixer->ViewStart();
	const float Scale = W / Span;
	const auto Pixel = [Origin, Scale](float Seconds) { return (Seconds - Origin) * Scale; };
	const float Marker = Pixel(Mixer->SelectedSeconds());
	if (!bRuler) { P.Rect(0.f, 0.f, W, H, P.Theme.Recessed); }
	if (Mixer->LoopRegion().IsSet())
	{
		const float A = Pixel(Mixer->LoopStart()), B = Pixel(Mixer->LoopEnd());
		const float Left = FMath::Max(0.f, A), Right = FMath::Min(W, B);
		const auto& Highlight = P.Theme.Blue;
		P.Rect(Left, 0.f, Right - Left, H, Highlight.CopyWithNewOpacity(bRuler ? .19f : .09f));
		P.Rect(A, bRuler ? H - 6.f : 0.f, 1.f, bRuler ? 6.f : H, Highlight, 4);
		P.Rect(B - 1.f, bRuler ? H - 6.f : 0.f, 1.f, bRuler ? 6.f : H, Highlight, 4);
		if (bRuler)
		{
			P.Rect(Left, 0.f, Right - Left, 2.f, Highlight, 4);
			P.Rect(A, 0.f, 5.f, 6.f, Highlight, 4);
			P.Rect(B - 5.f, 0.f, 5.f, 6.f, Highlight, 4);
		}
	}
	if (Mixer->SnapMilliseconds > 0)
	{
		// Subsample dense grids without changing the snap interval or its absolute origin.
		float Step = Mixer->SnapMilliseconds * .001f;
		while (Step * Scale < 7.f) { Step *= 2.f; }
		const int32 First = FMath::CeilToInt(Origin / Step);
		const int32 Last = FMath::FloorToInt((Origin + Span) / Step);
		for (int32 I = First; I <= Last; ++I)
		{
			P.Rect(Pixel(I * Step), bRuler ? H - 4.f : 0.f, 1.f, bRuler ? 4.f : H,
				P.Theme.Text.CopyWithNewOpacity(bRuler ? .35f : .1f));
		}
	}
	if (bRuler)
	{
		const int32 Marks = W < 290.f ? 2 : 4;
		for (int32 I = 0; I <= Marks; ++I)
		{
			const float X = W * I / Marks;
			const float At = Origin + Span * I / Marks;
			const FString Label = Mixer->Zoom() > 1.f ? FString::Printf(TEXT("%.3f s"), At) : FString::Printf(TEXT("%.2f s"), At);
			if (!I) { P.Label(0, 6.f, Label, P.Theme.Muted, 8); }
			else if (I == Marks) { P.RightLabel(W, 6.f, Label, P.Theme.Muted, 8); }
			else { P.CenteredLabel(X, 13.f, Label, P.Theme.Muted, 8, false); }
			P.Rect(X, H - 6.f, 1.f, 6.f, P.Theme.Muted);
		}
		P.Rect(Marker - 4.f, H - 8.f, 8.f, 4.f, P.Theme.Orange, 4);
		P.Rect(Marker - 1.f, H - 4.f, 2.f, 4.f, P.Theme.Orange, 4);
		if (Mixer->HasSession())
		{
			P.Rect(Pixel(Mixer->PositionSeconds()) - 1.f, H - 8.f, 2.f, 8.f, P.Theme.White, 5);
		}
		return Layer + 7;
	}

	for (int32 I = 1; !Mixer->SnapMilliseconds && I < 16; ++I)
	{
		P.Rect(W * I / 16.f, 0.f, 1.f, H, I % 4 ? P.Theme.Grid : P.Theme.Border);
	}
	const auto& Timing = Row ? Row->Timing : Mixer->Speaker.Timing;
	const bool bLoop = Row ? Row->bLoop : Mixer->Speaker.bLoop;
	const bool bOpen = bLoop && !Timing.DurationSeconds;
	const bool bMuted = Row ? Mixer->Muted(*Row) || !Row->Grip.Strength : !Mixer->Speaker.Enabled();
	const FLinearColor Color = bMuted ? P.Theme.Muted : Row ? LayerTint(Row->LayerColor, Number).GetColor(Style) : P.Theme.Green;
	const float X = Pixel(Timing.StartDelaySeconds);
	const float Length = bOpen ? FMath::Max(0.f, Pixel(Mixer->TimelineSeconds()) - X) :
		Scale * Mixer->SpanFrames(Row.Get()) / Grips::SampleRate;
	const float End = X + Length;
	const bool bSelected = Row && Row->bSelected;
	P.RoundedBox(X, 2.f, FMath::Max(Length, 3.f), H - 4.f,
		Color.CopyWithNewOpacity(bSelected ? .82f : IsHovered() ? .36f : .21f),
		bSelected ? P.Theme.White : Color.CopyWithNewOpacity(.55f));

	// The line traces the authored envelope. For crossing fades use the actual intersection.
	const float In = Scale * Timing.FadeInSeconds;
	const float Out = bOpen ? 0.f : Scale * Timing.FadeOutSeconds;
	const float Peak = In + Out > Length ? Length / (In + Out) : 1.f;
	const float Top = H - 5.f - (H - 10.f) * Peak;
	TArray<FVector2f> Line{{X, H - 5.f}, {X + In * Peak, Top}, {End - Out * Peak, Top}};
	if (!bOpen) { Line.Add({End, H - 5.f}); }
	FSlateDrawElement::MakeLines(Elements, Layer + 4, Geometry.ToPaintGeometry(), MoveTemp(Line),
		ESlateDrawEffect::None, Color, true, 1.8f);
	if (bLoop)
	{
		const auto Loop = Row ? Row->Grip.ActiveGripLoop() : Mixer->Speaker.WaveLoop;
		const int32 Frames = Row ? Row->Samples().Num() / 2 : Mixer->Speaker.Samples.Num();
		const float Intro = Loop.IsSet() ? Scale * Loop.StartFrame / Grips::SampleRate : 0.f;
		const float Period = Scale * (Loop.IsSet() ? Loop.EndFrame - Loop.StartFrame : Frames) / Grips::SampleRate;
		if (Intro > 0.f && Intro < Length) { P.Rect(X + Intro, 4.f, 1.f, H - 8.f, Color, 4); }
		if (Period >= 6.f)
		{
			const float First = X + Intro + Period * FMath::Max(1.f, FMath::CeilToFloat((-X - Intro) / Period));
			for (float At = First; At < FMath::Min(W, End) - 1.f; At += Period)
			{
				P.Rect(At, H - 11.f, 1.f, 8.f, Color, 4);
			}
		}
		if (bOpen && X < W) { P.RightLabel(W - 4.f, H - 19.f, TEXT("∞"), Color, 10, true); }
	}
	P.Rect(Marker - 1.f, 0.f, 2.f, H, P.Theme.Orange, 5);
	if (Row ? Row->Playing() : Mixer->SpeakerPlaying())
	{
		const auto& Head = Row ? Row->Live.Timeline : Mixer->SpeakerPosition;
		const float Time = static_cast<float>(Head.Frame) / Grips::SampleRate;
		float At = Pixel(Time);
		// An untimed loop can outlive the visible range. Follow its local playhead from then on.
		if (bOpen && Time >= Mixer->TimelineSeconds() && !Head.Waiting())
		{
			const float Progress = Row ? Row->Live.Progress : Mixer->SpeakerProgress;
			const int32 Frames = Row ? Row->Samples().Num() / 2 : Mixer->Speaker.Samples.Num();
			At = X + Scale * Progress * Frames / Grips::SampleRate;
		}
		P.Rect(At - 1.f, 0.f, 2.f, H, P.Theme.White, 5);
	}
	return Layer + 7;
}

float SSonyPadTimeline::SecondsAt(const FGeometry& Geometry, const FPointerEvent& Event) const
{
	const FVector2f Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
	return Mixer->ViewStart() + Mixer->VisibleSeconds() * Local.X / FMath::Max(1.f, static_cast<float>(Geometry.GetLocalSize().X));
}

FReply SSonyPadTimeline::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
	FReply Reply = FReply::Handled();
	if (const auto Target = FocusTarget.Pin()) { Reply.SetUserFocus(Target.ToSharedRef(), EFocusCause::Mouse); }
	if (Row)
	{
		// Modifier clicks only select. A plain drag on a member retains its whole group.
		if (Event.IsControlDown() || Event.IsShiftDown())
		{
			Mixer->SelectLayer(Row.ToSharedRef(), Event.IsControlDown(), Event.IsShiftDown());
			return Reply;
		}
		if (!Row->bSelected) { Mixer->SelectLayer(Row.ToSharedRef(), false, false); }
		if (Mixer->EditLocked(Row.Get())) { return Reply; }
	}
	Mixer->DragSpan = Mixer->TimelineSeconds();
	Mixer->BeginGesture();
	const float At = SecondsAt(Geometry, Event);
	if (bRuler)
	{
		const float Tolerance = 5.f * Mixer->VisibleSeconds() / FMath::Max(1.f, static_cast<float>(Geometry.GetLocalSize().X));
		const float Left = FMath::Abs(At - Mixer->LoopStart()), Right = FMath::Abs(At - Mixer->LoopEnd());
		if (Event.IsShiftDown())
		{
			Mixer->Stop();
			bSelectingRegion = true;
			RegionAnchor = Event.IsAltDown() ? At : Mixer->Snap(At);
			Mixer->SetLoopRegion(0.f, 0.f);
		}
		else if (Mixer->LoopRegion().IsSet() && FMath::Min(Left, Right) <= Tolerance)
		{
			bSelectingRegion = true;
			RegionAnchor = Left <= Right ? Mixer->LoopEnd() : Mixer->LoopStart();
		}
		else { DragRuler(Geometry, Event); }
		return Reply.CaptureMouse(SharedThis(this));
	}
	const auto& Timing = Row ? Row->Timing : Mixer->Speaker.Timing;
	const bool bOpen = (Row ? Row->bLoop : Mixer->Speaker.bLoop) && Timing.DurationSeconds == 0.f;
	const float Offset = At - Timing.StartDelaySeconds;
	const float Length = static_cast<float>(Mixer->SpanFrames(Row.Get())) / Grips::SampleRate;
	const bool bInClip = Offset >= 0.f && (bOpen || Offset <= Length);
	PressX = static_cast<float>(Event.GetScreenSpacePosition().X);
	bDraggingClip = !bInClip;
	DragOffset = bInClip ? Offset : 0.f;
	if (!bInClip) { Mixer->SetStart(Row.Get(), Event.IsAltDown() ? At : Mixer->Snap(At)); }
	return Reply.CaptureMouse(SharedThis(this));
}

void SSonyPadTimeline::DragRuler(const FGeometry& Geometry, const FPointerEvent& Event)
{
	const float At = SecondsAt(Geometry, Event);
	const float Time = Event.IsAltDown() ? At : Mixer->Snap(At);
	if (bSelectingRegion)
	{
		Mixer->SetLoopRegion(FMath::Min(RegionAnchor, Time), FMath::Max(RegionAnchor, Time));
	}
	else { Mixer->Scrub(Time); }
}

FReply SSonyPadTimeline::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (Mixer->DragSpan || !Event.GetWheelDelta()) { return FReply::Unhandled(); }
	if (Event.IsControlDown())
	{
		Mixer->SetZoom(Mixer->Zoom() * (Event.GetWheelDelta() > 0.f ? 2.f : .5f), SecondsAt(Geometry, Event));
		return FReply::Handled();
	}
	if (Event.IsShiftDown() && Mixer->Zoom() > 1.f)
	{
		Mixer->PanTo(Mixer->ViewStart() - Event.GetWheelDelta() * Mixer->VisibleSeconds() * .2f);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SSonyPadTimeline::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (!HasMouseCapture()) { return FReply::Unhandled(); }
	if (bRuler)
	{
		DragRuler(Geometry, Event);
		return FReply::Handled();
	}
	// Selecting a clip off the grid must not snap it on a synthesized mouse move.
	if (!bDraggingClip)
	{
		const float Distance = FMath::Abs(static_cast<float>(Event.GetScreenSpacePosition().X) - PressX);
		if (Distance < FSlateApplication::Get().GetDragTriggerDistance()) { return FReply::Handled(); }
		bDraggingClip = true;
	}
	const float Start = SecondsAt(Geometry, Event) - DragOffset;
	Mixer->SetStart(Row.Get(), Mixer->SnapMilliseconds && !Event.IsAltDown()
		? Mixer->Snap(Start) : FMath::RoundToFloat(Start * 1000.f) / 1000.f);
	return FReply::Handled();
}

FReply SSonyPadTimeline::OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event)
{
	if (!HasMouseCapture() || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
	return FReply::Handled().ReleaseMouseCapture();
}

void SSonyPadTimeline::OnMouseCaptureLost(const FCaptureLostEvent& Event)
{
	bSelectingRegion = false;
	Mixer->DragSpan = 0.f;
	if (bRuler) { Mixer->EndScrub(); }
	else if (bDraggingClip) { Mixer->EndClipDrag(); }
	Mixer->EndGesture();
	bDraggingClip = false;
	SLeafWidget::OnMouseCaptureLost(Event);
}

void SSonyPadPlot::Construct(const FArguments& Args)
{
	Plot = Args._Plot;
	History = Args._History;
	Grips = Args._Grips;
	TriggerEffect = Args._TriggerEffect;
	SetClipping(EWidgetClipping::ClipToBounds);
}

FVector2D SSonyPadPlot::ComputeDesiredSize(float) const
{
	switch (Plot)
	{
	case EPlot::Controls: return {440., 264.};
	case EPlot::GyroCurve: return {380., 188.};
	case EPlot::Touch: return {380., 144.};
	case EPlot::TriggerCurve: return {360., 112.};
	case EPlot::Grips: return {400., 236.};
	case EPlot::PresetShape: return {54., 24.};
	}
	return {400., 160.};
}

int32 SSonyPadPlot::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
	FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool) const
{
	const FVector2f Size = Geometry.GetLocalSize();
	const FPlot Painter{Geometry, Elements, Layer, Size.X, Size.Y, Diagnostics().View, History,
		TriggerEffect.Get(FSonyPadTriggerEffect{}), FPalette{Style}};
	switch (Plot)
	{
	case EPlot::Controls: Painter.Controls(); break;
	case EPlot::GyroCurve: Painter.GyroCurve(); break;
	case EPlot::Touch: Painter.Touch(); break;
	case EPlot::TriggerCurve: Painter.TriggerCurve(); break;
	case EPlot::Grips: if (Grips) { Painter.GripWaveforms(*Grips); } break;
	case EPlot::PresetShape: Painter.PresetShape(Grips); break;
	}
	return Layer + 7;
}
}

#undef LOCTEXT_NAMESPACE
