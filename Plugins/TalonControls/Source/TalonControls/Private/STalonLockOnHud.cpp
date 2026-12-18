#include "STalonLockOnHud.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace TalonLockColors
{
	// Identical translucent dark engineering glass palette to L_TargetTrackingTest & L_FlightTest
	static const FLinearColor PanelBg(0.05f, 0.06f, 0.09f, 0.56f);
	static const FLinearColor PillBg(0.06f, 0.08f, 0.11f, 0.58f);
	static const FLinearColor WellBg(0.02f, 0.03f, 0.05f, 0.46f);
	static const FLinearColor Hairline(1.0f, 1.0f, 1.0f, 0.16f);
	static const FLinearColor TextPrimary(0.96f, 0.98f, 1.00f, 0.99f);
	static const FLinearColor TextMuted(0.76f, 0.82f, 0.88f, 0.94f);
	static const FLinearColor TextSubtle(0.62f, 0.69f, 0.77f, 0.90f);

	static const FLinearColor Orange       = FLinearColor::FromSRGBColor(FColor(0xF2, 0x6A, 0x1B, 0xFF));
	static const FLinearColor Amber        = FLinearColor::FromSRGBColor(FColor(0xFF, 0xA8, 0x4C, 0xFF));
	static const FLinearColor Cyan         = FLinearColor::FromSRGBColor(FColor(0x52, 0xC4, 0xFF, 0xFF));
	static const FLinearColor Rival1Red    = FLinearColor::FromSRGBColor(FColor(0xFF, 0x5A, 0x5F, 0xFF));
	static const FLinearColor Rival2Blue   = FLinearColor::FromSRGBColor(FColor(0x4A, 0x9B, 0xFF, 0xFF));
	static const FLinearColor Green        = FLinearColor::FromSRGBColor(FColor(0x2E, 0xCC, 0x71, 0xFF));
	static const FLinearColor LockRed      = FLinearColor::FromSRGBColor(FColor(0xFF, 0x00, 0x00, 0xFF)); // Exact Sartname #FF0000

	static const FLinearColor BtnGlass(0.11f, 0.14f, 0.20f, 0.70f);
	static const FLinearColor BtnActive(0.95f, 0.42f, 0.11f, 0.88f);
	static const FLinearColor BtnGreen(0.14f, 0.56f, 0.34f, 0.84f);
}

// ============================================================================
// STalonLockOnReticleOverlay (Clean IMX477 AV Zone + Tight Target Box)
// ============================================================================

void STalonLockOnReticleOverlay::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

void STalonLockOnReticleOverlay::SetSnapshot(const FTalonLockOnSnapshot& InSnap)
{
	Snap = InSnap;
}

FVector2D STalonLockOnReticleOverlay::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(640.0, 480.0);
}

int32 STalonLockOnReticleOverlay::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	const FVector2D ViewSize = AllottedGeometry.GetLocalSize();
	if (ViewSize.X < 120.0 || ViewSize.Y < 120.0) return LayerId;

	const float VW = static_cast<float>(ViewSize.X);
	const float VH = static_cast<float>(ViewSize.Y);
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	auto DrawRect = [&](float X, float Y, float W, float H, const FLinearColor& Col, int32 Lyr)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements, Lyr,
			AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))),
			WhiteBrush, ESlateDrawEffect::None, Col);
	};

	auto DrawOutline = [&](float X, float Y, float W, float H, float Thick, const FLinearColor& Col, int32 Lyr)
	{
		DrawRect(X, Y, W, Thick, Col, Lyr);
		DrawRect(X, Y + H - Thick, W, Thick, Col, Lyr);
		DrawRect(X, Y, Thick, H, Col, Lyr);
		DrawRect(X + W - Thick, Y, Thick, H, Col, Lyr);
	};

	auto DrawCorners = [&](float L, float T, float R, float B, float Thick, const FLinearColor& Col, int32 Lyr)
	{
		const float Arm = FMath::Clamp(FMath::Min(R - L, B - T) * 0.28f, 6.0f, 16.0f);
		DrawRect(L, T, Arm, Thick, Col, Lyr);           DrawRect(L, T, Thick, Arm, Col, Lyr);
		DrawRect(R - Arm, T, Arm, Thick, Col, Lyr);     DrawRect(R - Thick, T, Thick, Arm, Col, Lyr);
		DrawRect(L, B - Thick, Arm, Thick, Col, Lyr);   DrawRect(L, B - Arm, Thick, Arm, Col, Lyr);
		DrawRect(R - Arm, B - Thick, Arm, Thick, Col, Lyr); DrawRect(R - Thick, B - Arm, Thick, Arm, Col, Lyr);
	};

	auto DrawCircle = [&](float Cx, float Cy, float R, int32 Segs, float Thick, const FLinearColor& Col, int32 Lyr)
	{
		TArray<FVector2f> Pts;
		Pts.Reserve(Segs + 1);
		for (int32 i = 0; i <= Segs; ++i)
		{
			const float A = (2.0f * PI * i) / Segs;
			Pts.Add(FVector2f(Cx + R * FMath::Cos(A), Cy + R * FMath::Sin(A)));
		}
		FSlateDrawElement::MakeLines(OutDrawElements, Lyr, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Col, true, Thick);
	};

	const ATalonLockOnMissionManager* Mgr = Manager.Get();
	const FTalonDetectorState& Det = Snap.Detector;
	const bool bIsLocking = Det.FsmState.Contains(TEXT("LOCK")) || Det.FsmState.Contains(TEXT("PACKET"));
	const bool bHasTarget = Det.bDetected && (Det.bConnected || Det.DetectorSource == TEXT("BUILTIN_GT_PREVIEW"));

	// 1. AV Hit Zone ([25%..75%] x [10%..90%]) — signature Talon Orange (#F26A1B), crisp 2px outline
	const float AvL = VW * 0.25f, AvT = VH * 0.10f, AvW = VW * 0.50f, AvH = VH * 0.80f;
	const FLinearColor AvCol = bIsLocking
		? FLinearColor(TalonLockColors::Orange.R, TalonLockColors::Orange.G, TalonLockColors::Orange.B, 0.92f)
		: FLinearColor(TalonLockColors::Orange.R, TalonLockColors::Orange.G, TalonLockColors::Orange.B, 0.60f);
	DrawOutline(AvL, AvT, AvW, AvH, 2.0f, AvCol, LayerId);

	// Minimal center crosshair + subtle center ring
	const float MidX = VW * 0.5f, MidY = VH * 0.5f;
	const FLinearColor TickCol(1.0f, 1.0f, 1.0f, 0.34f);
	DrawRect(MidX - 7.0f, MidY - 0.5f, 14.0f, 1.0f, TickCol, LayerId);
	DrawRect(MidX - 0.5f, MidY - 7.0f, 1.0f, 14.0f, TickCol, LayerId);
	if (bHasTarget)
	{
		DrawCircle(MidX, MidY, 4.5f, 18, 1.2f, FLinearColor(TalonLockColors::Orange.R, TalonLockColors::Orange.G, TalonLockColors::Orange.B, 0.75f), LayerId + 1);
	}

	// 2. Top-Right Server Clock Pill (HH:MM:SS.mmm, TEKNOFEST 2026 Sartname 6.1.1 — Talon dark glass)
	{
		const FString ClockText = Det.ServerClockStr.IsEmpty() ? TEXT("00:00:00.000") : Det.ServerClockStr;
		const FSlateFontInfo ClockFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);
		const FVector2D ClockSz = FontMeasure->Measure(ClockText, ClockFont);
		const float PadX = 9.0f, PadY = 4.5f;
		const float BoxW = static_cast<float>(ClockSz.X) + PadX * 2.0f;
		const float BoxH = static_cast<float>(ClockSz.Y) + PadY * 2.0f;
		const float BoxX = VW - BoxW - 14.0f;
		const float BoxY = 12.0f;
		DrawOutline(BoxX - 1.0f, BoxY - 1.0f, BoxW + 2.0f, BoxH + 2.0f, 1.0f, TalonLockColors::Hairline, LayerId + 1);
		DrawRect(BoxX, BoxY, BoxW, BoxH, TalonLockColors::PillBg, LayerId + 2);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(ClockSz.X + 4.0f, ClockSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(BoxX + PadX, BoxY + PadY))),
			ClockText, ClockFont, ESlateDrawEffect::None, TalonLockColors::TextPrimary);
	}

	// 3. Optional Ground-Truth HH Verification Brackets (G key)
	if (Mgr && Mgr->IsGroundTruthCompareVisible())
	{
		auto DrawGtActor = [&](const FString& Id, const FTalonRivalGroundTruth& GT, const FLinearColor& Col)
		{
			if (!GT.bActive) return;
			if (!Det.bConnected && Det.bDetected && Det.TargetId.Equals(Id, ESearchCase::IgnoreCase)) return;
			FVector2D C, MinUv, MaxUv;
			const AActor* Actor = Mgr->GetRivalActorById(Id);
			if (!Mgr->ProjectLiveActorToViewportUv(Actor, C, MinUv, MaxUv)) return;

			const float L = FMath::Clamp(static_cast<float>(MinUv.X) * VW - 3.0f, 2.0f, VW - 16.0f);
			const float T = FMath::Clamp(static_cast<float>(MinUv.Y) * VH - 3.0f, 2.0f, VH - 16.0f);
			const float R = FMath::Clamp(static_cast<float>(MaxUv.X) * VW + 3.0f, L + 12.0f, VW - 2.0f);
			const float B = FMath::Clamp(static_cast<float>(MaxUv.Y) * VH + 3.0f, T + 12.0f, VH - 2.0f);

			DrawCorners(L, T, R, B, 1.5f, Col, LayerId + 1);

			const FSlateFontInfo GtFont = FCoreStyle::GetDefaultFontStyle("Regular", 8);
			const FString ShortName = Id.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? TEXT("RIVAL 2") : TEXT("RIVAL 1");
			const FString GtTag = FString::Printf(TEXT("%s  \u00B7  %.1f m"), *ShortName, GT.Distance3DM);
			const FVector2D Sz = FontMeasure->Measure(GtTag, GtFont);
			const float Tx = FMath::Clamp(L, 4.0f, VW - static_cast<float>(Sz.X) - 8.0f);
			const float Ty = FMath::Min(VH - static_cast<float>(Sz.Y) - 4.0f, B + 3.0f);
			DrawRect(Tx - 3.0f, Ty - 1.0f, static_cast<float>(Sz.X) + 6.0f, static_cast<float>(Sz.Y) + 2.0f, FLinearColor(0.03f, 0.04f, 0.07f, 0.64f), LayerId + 1);
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 2,
				AllottedGeometry.ToPaintGeometry(FVector2f(Sz.X + 4.0f, Sz.Y + 2.0f), FSlateLayoutTransform(FVector2f(Tx, Ty))),
				GtTag, GtFont, ESlateDrawEffect::None, Col);
		};

		DrawGtActor(TEXT("rival_1"), Snap.Rival1, TalonLockColors::Amber);
		DrawGtActor(TEXT("rival_2"), Snap.Rival2, TalonLockColors::Rival2Blue);
	}

	// 4. Target AH Lock Box + Sleek Center-to-Target Error Vector Line (Talon Aesthetic)
	if (bHasTarget)
	{
		FVector2D VpMinUv = Det.AhMinUv;
		FVector2D VpMaxUv = Det.AhMaxUv;
		FVector2D VpCenterUv((Det.AhMinUv.X + Det.AhMaxUv.X) * 0.5, (Det.AhMinUv.Y + Det.AhMaxUv.Y) * 0.5);
		bool bDrawAh = true;

		if (Mgr)
		{
			if (!Det.bConnected && Det.DetectorSource == TEXT("BUILTIN_GT_PREVIEW"))
			{
				const AActor* TargetActor = Mgr->GetRivalActorById(Det.TargetId);
				bDrawAh = Mgr->ProjectLiveActorToViewportUv(TargetActor, VpCenterUv, VpMinUv, VpMaxUv);
			}
			else
			{
				Mgr->MapSensorBoxToViewportUv(Det.AhMinUv, Det.AhMaxUv, VpMinUv, VpMaxUv);
				VpCenterUv = FVector2D((VpMinUv.X + VpMaxUv.X) * 0.5, (VpMinUv.Y + VpMaxUv.Y) * 0.5);
			}
		}

		if (bDrawAh)
		{
			const float Pad = 3.0f;
			const float L = FMath::Clamp(static_cast<float>(VpMinUv.X) * VW - Pad, 2.0f, VW - 14.0f);
			const float T = FMath::Clamp(static_cast<float>(VpMinUv.Y) * VH - Pad, 2.0f, VH - 14.0f);
			const float R = FMath::Clamp(static_cast<float>(VpMaxUv.X) * VW + Pad, L + 10.0f, VW - 2.0f);
			const float B = FMath::Clamp(static_cast<float>(VpMaxUv.Y) * VH + Pad, T + 10.0f, VH - 2.0f);
			const float W = R - L, H = B - T;
			const float Cx = static_cast<float>(VpCenterUv.X) * VW;
			const float Cy = static_cast<float>(VpCenterUv.Y) * VH;

			// Sleek modern HUD center-to-target tracking vector line (visualizes ex/ey centering error cleanly)
			const float DistPx = FMath::Sqrt((Cx - MidX) * (Cx - MidX) + (Cy - MidY) * (Cy - MidY));
			if (DistPx > 8.0f)
			{
				TArray<FVector2f> VecLine = { FVector2f(MidX, MidY), FVector2f(Cx, Cy) };
				const FLinearColor VecCol = bIsLocking
					? FLinearColor(TalonLockColors::Orange.R, TalonLockColors::Orange.G, TalonLockColors::Orange.B, 0.72f)
					: FLinearColor(TalonLockColors::Cyan.R, TalonLockColors::Cyan.G, TalonLockColors::Cyan.B, 0.65f);
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), VecLine, ESlateDrawEffect::None, VecCol, true, 1.4f);
			}

			// Solid red #FF0000 (2px) during lock-on; clean green corner brackets while tracking
			const FLinearColor AhCol = bIsLocking ? TalonLockColors::LockRed : TalonLockColors::Green;
			if (bIsLocking)
			{
				DrawOutline(L, T, W, H, 2.0f, AhCol, LayerId + 3);
			}
			else
			{
				DrawCorners(L, T, R, B, 1.8f, AhCol, LayerId + 3);
			}
			DrawRect(Cx - 5.0f, Cy - 0.6f, 10.0f, 1.2f, AhCol, LayerId + 3);
			DrawRect(Cx - 0.6f, Cy - 5.0f, 1.2f, 10.0f, AhCol, LayerId + 3);

			// Velocity prediction dot p_tahmin when live CV provides it
			if (Det.bConnected && Det.bHasPredictedUv && Det.PredictedUv.X >= 0.0 && Det.PredictedUv.X <= 1.0 && Det.PredictedUv.Y >= 0.0 && Det.PredictedUv.Y <= 1.0)
			{
				const FVector2D PredVp = Mgr ? Mgr->MapSensorUvToViewportUv(Det.PredictedUv) : Det.PredictedUv;
				DrawRect(static_cast<float>(PredVp.X) * VW - 2.5f, static_cast<float>(PredVp.Y) * VH - 2.5f, 5.0f, 5.0f, TalonLockColors::Cyan, LayerId + 3);
			}

			// Clean short Talon target tag
			const FTalonRivalGroundTruth& ActiveGT = Det.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? Snap.Rival2 : Snap.Rival1;
			const FString TargetLbl = Det.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? TEXT("RIVAL 2") : TEXT("RIVAL 1");
			const FString SrcShort = Det.bConnected
				? (Det.DetectorSource.Contains(TEXT("oracle")) ? TEXT("ORACLE") : (Det.DetectorSource.Contains(TEXT("external")) ? TEXT("AI") : TEXT("CV")))
				: TEXT("PREVIEW");

			const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
			const FString LabelTag = bIsLocking
				? FString::Printf(TEXT("%s (%s)  \u00B7  %.1f/%.1fs  \u00B7  %.1f m"), *TargetLbl, *SrcShort, Det.LockSec, Det.RequiredLockSec, ActiveGT.Distance3DM)
				: FString::Printf(TEXT("%s  \u00B7  %.1f m"), *TargetLbl, ActiveGT.Distance3DM);

			const FVector2D TagSz = FontMeasure->Measure(LabelTag, TagFont);
			const float Tx = FMath::Clamp(L, 4.0f, VW - static_cast<float>(TagSz.X) - 10.0f);
			const float Ty = FMath::Max(4.0f, T - static_cast<float>(TagSz.Y) - 6.0f);
			DrawRect(Tx - 4.0f, Ty - 2.0f, static_cast<float>(TagSz.X) + 8.0f, static_cast<float>(TagSz.Y) + 4.0f, FLinearColor(0.03f, 0.04f, 0.07f, 0.72f), LayerId + 3);
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 4,
				AllottedGeometry.ToPaintGeometry(FVector2f(TagSz.X + 4.0f, TagSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(Tx, Ty))),
				LabelTag, TagFont, ESlateDrawEffect::None, AhCol);

			// Sleek 3px lock progress bar right beneath AH box
			if (Det.LockSec > 0.01f)
			{
				const float BarW = FMath::Max(W, 56.0f);
				const float BarX = FMath::Clamp(Cx - BarW * 0.5f, 4.0f, VW - BarW - 4.0f);
				const float BarY = FMath::Min(VH - 8.0f, B + 5.0f);
				const float Frac = FMath::Clamp(Det.LockSec / FMath::Max(0.1f, Det.RequiredLockSec), 0.0f, 1.0f);
				DrawRect(BarX, BarY, BarW, 3.0f, FLinearColor(0.05f, 0.06f, 0.09f, 0.72f), LayerId + 3);
				DrawRect(BarX, BarY, BarW * Frac, 3.0f, (Frac >= 1.0f) ? TalonLockColors::Green : TalonLockColors::LockRed, LayerId + 4);
			}
		}
	}

	// 5. Compact Talon Dark-Glass Virtual Stick Dials in Bottom-Right (only when HUD is visible)
	if (Mgr && Mgr->IsHudVisible())
	{
		const float DialR = 28.0f;
		const float DialY = VH - 50.0f;
		const float RightX = VW - 46.0f;
		const float LeftX  = RightX - DialR * 2.0f - 12.0f;
		const FSlateFontInfo LblFont = FCoreStyle::GetDefaultFontStyle("Bold", 7);

		// Subtle glass backing card around both mini dials
		const float CardL = LeftX - DialR - 10.0f;
		const float CardT = DialY - DialR - 8.0f;
		const float CardW = (RightX + DialR + 10.0f) - CardL;
		const float CardH = DialR * 2.0f + 26.0f;
		DrawOutline(CardL - 1.0f, CardT - 1.0f, CardW + 2.0f, CardH + 2.0f, 1.0f, TalonLockColors::Hairline, LayerId + 1);
		DrawRect(CardL, CardT, CardW, CardH, TalonLockColors::PanelBg, LayerId + 1);

		// Left dial: THR / YAW
		DrawCircle(LeftX, DialY, DialR, 28, 1.2f, TalonLockColors::Hairline, LayerId + 2);
		const float GazDx = FMath::Clamp(Snap.OwnRudderCmd, -1.0f, 1.0f) * (DialR * 0.72f);
		const float GazDy = (0.5f - FMath::Clamp(Snap.OwnThrottleNorm, 0.0f, 1.0f)) * (DialR * 1.40f);
		DrawRect(LeftX + GazDx - 2.5f, DialY + GazDy - 2.5f, 5.0f, 5.0f, TalonLockColors::Cyan, LayerId + 3);
		const FVector2D L1Sz = FontMeasure->Measure(TEXT("THR / YAW"), LblFont);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(L1Sz.X + 4.0f, L1Sz.Y + 2.0f), FSlateLayoutTransform(FVector2f(LeftX - static_cast<float>(L1Sz.X) * 0.5f, DialY + DialR + 4.0f))),
			TEXT("THR / YAW"), LblFont, ESlateDrawEffect::None, TalonLockColors::TextSubtle);

		// Right dial: ROLL / PITCH
		DrawCircle(RightX, DialY, DialR, 28, 1.2f, TalonLockColors::Hairline, LayerId + 2);
		const float StkDx = FMath::Clamp(Snap.OwnAileronCmd, -1.0f, 1.0f) * (DialR * 0.76f);
		const float StkDy = FMath::Clamp(-Snap.OwnElevatorCmd, -1.0f, 1.0f) * (DialR * 0.76f);
		TArray<FVector2f> StkVec = { FVector2f(RightX, DialY), FVector2f(RightX + StkDx, DialY + StkDy) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), StkVec, ESlateDrawEffect::None, TalonLockColors::Orange, true, 1.5f);
		DrawRect(RightX + StkDx - 2.5f, DialY + StkDy - 2.5f, 5.0f, 5.0f, TalonLockColors::Orange, LayerId + 3);
		const FVector2D L2Sz = FontMeasure->Measure(TEXT("ROLL / PITCH"), LblFont);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(L2Sz.X + 4.0f, L2Sz.Y + 2.0f), FSlateLayoutTransform(FVector2f(RightX - static_cast<float>(L2Sz.X) * 0.5f, DialY + DialR + 4.0f))),
			TEXT("ROLL / PITCH"), LblFont, ESlateDrawEffect::None, TalonLockColors::TextSubtle);
	}

	return LayerId + 5;
}

// ============================================================================
// STalonLockOnHudPanel (Minimalist — Matching L_TargetTrackingTest)
// ============================================================================

void STalonLockOnHudPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	FSlateBrush NormBrush; NormBrush.DrawAs = ESlateBrushDrawType::Box; NormBrush.TintColor = FLinearColor::White;
	FSlateBrush HovBrush = NormBrush; HovBrush.TintColor = FLinearColor(1.20f, 1.20f, 1.20f, 1.0f);
	FSlateBrush PrsBrush = NormBrush; PrsBrush.TintColor = FLinearColor(0.86f, 0.86f, 0.86f, 1.0f);

	FlatBtnStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
	FlatBtnStyle.SetNormal(NormBrush);
	FlatBtnStyle.SetHovered(HovBrush);
	FlatBtnStyle.SetPressed(PrsBrush);
	FlatBtnStyle.SetNormalPadding(FMargin(8.0f, 5.0f));
	FlatBtnStyle.SetPressedPadding(FMargin(8.0f, 5.5f, 8.0f, 4.5f));

	FlatPillStyle = FlatBtnStyle;
	FlatPillStyle.SetNormalPadding(FMargin(11.0f, 5.0f));
	FlatPillStyle.SetPressedPadding(FMargin(11.0f, 5.5f, 11.0f, 4.5f));

	const FSlateFontInfo FontHdr  = FCoreStyle::GetDefaultFontStyle("Bold", 10);
	const FSlateFontInfo FontSec  = FCoreStyle::GetDefaultFontStyle("Bold", 7);
	const FSlateFontInfo FontBig  = FCoreStyle::GetDefaultFontStyle("Bold", 12);
	const FSlateFontInfo FontBtn  = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);

	auto MakeDivider = [&]() -> TSharedRef<SWidget>
	{
		return SNew(SBox).HeightOverride(1.0f)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Hairline)
		];
	};

	auto MakeMetricWell = [&](const FString& Title, TAttribute<FText> Big, TAttribute<FText> Sub, TAttribute<FSlateColor> Col) -> TSharedRef<SWidget>
	{
		return SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::WellBg).Padding(FMargin(8.0f, 5.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(FText::FromString(Title)).Font(FontSec).ColorAndOpacity(TalonLockColors::TextSubtle) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 1)[ SNew(STextBlock).Text(Big).Font(FontBig).ColorAndOpacity(Col) ]
			+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(Sub).Font(FontSec).ColorAndOpacity(TalonLockColors::TextMuted) ]
		];
	};

	auto MakeBtn = [&](TAttribute<FText> Lbl, FOnClicked Cb, TAttribute<FSlateColor> Bg, TAttribute<bool> Enabled = true) -> TSharedRef<SWidget>
	{
		return SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Hairline).Padding(FMargin(1.0f))
		[
			SNew(SButton).ButtonStyle(&FlatBtnStyle).ButtonColorAndOpacity(Bg).IsEnabled(Enabled).OnClicked(Cb)
			[
				SNew(STextBlock).Text(Lbl).Font(FontBtn).ColorAndOpacity(TalonLockColors::TextPrimary).Justification(ETextJustify::Center)
			]
		];
	};

	auto WrapCard = [&](TSharedRef<SWidget> Content, float Width) -> TSharedRef<SWidget>
	{
		return SNew(SBox).WidthOverride(Width)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(2.5f)
					[
						SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Orange)
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::PanelBg).Padding(FMargin(11.0f, 9.0f))
					[
						Content
					]
				]
			]
		];
	};

	// =========================================================================
	// LEFT CARD — CLEAN TELEMETRY (Same 1-Banner + 2x2 Grid as TargetTracking)
	// =========================================================================
	TSharedRef<SWidget> LeftCard = WrapCard(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("LOCK-ON MISSION"))).Font(FontHdr).ColorAndOpacity(TalonLockColors::Orange)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(this, &STalonLockOnHudPanel::GetModeHeaderBadgeText).Font(FontSec).ColorAndOpacity(this, &STalonLockOnHudPanel::GetModeHeaderBadgeColor)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]

		// MAIN UAV
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("MAIN UAV  \u00B7  TALON-1400"))).Font(FontSec).ColorAndOpacity(TalonLockColors::Cyan)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::WellBg).Padding(FMargin(8.0f, 5.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(this, &STalonLockOnHudPanel::GetOwnshipBigText).Font(FontBig).ColorAndOpacity(TalonLockColors::Cyan) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)[ SNew(STextBlock).Text(this, &STalonLockOnHudPanel::GetOwnshipSubText).Font(FontSec).ColorAndOpacity(TalonLockColors::TextMuted) ]
			]
		]

		// RIVAL & LOCK 2x2 GRID
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("RIVAL TARGET  \u00B7  IMX477 LOCK-ON"))).Font(FontSec).ColorAndOpacity(TalonLockColors::Rival1Red)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 6, 0)
			[
				MakeMetricWell(TEXT("DISTANCE"),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetTargetDistText),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetTargetDistSubText),
					TalonLockColors::TextPrimary)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeMetricWell(TEXT("LOCK TIMER"),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetLockTimerText),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetLockTimerSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetLockTimerColor))
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 6, 0)
			[
				MakeMetricWell(TEXT("DETECTOR"),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetDetectorBigText),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetDetectorSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetDetectorColor))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeMetricWell(TEXT("JUDGE (6.1.1)"),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetJudgeBigText),
					TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetJudgeSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetJudgeColor))
			]
		],
		292.0f);

	// =========================================================================
	// RIGHT CARD — COMPACT CONTROLS ONLY (Zero redundant text cards!)
	// =========================================================================
	TSharedRef<SWidget> RightCard = WrapCard(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("CONTROLS"))).Font(FontHdr).ColorAndOpacity(TalonLockColors::Orange)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("[H] HUD"))).Font(FontSec).ColorAndOpacity(TalonLockColors::TextSubtle)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
		[
			MakeBtn(TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetRival2ToggleText),
				FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleRival2Clicked),
				TAttribute<FSlateColor>::CreateLambda([this]()
				{
					const ATalonLockOnMissionManager* M = Manager.Get();
					if (!M) return FSlateColor(TalonLockColors::TextMuted);
					if (M->GetLatestSnapshot().bRivalsConnected)
						return M->GetLatestSnapshot().Rival2.bActive
							? FSlateColor(TalonLockColors::Rival2Blue)
							: FSlateColor(TalonLockColors::BtnGlass);
					return M->GetLatestSnapshot().Rival2.bActive
						? FSlateColor(TalonLockColors::Rival2Blue)
						: FSlateColor(TalonLockColors::BtnActive);
				}),
				TAttribute<bool>::CreateLambda([this]()
				{
					const ATalonLockOnMissionManager* M = Manager.Get();
					return M && !M->GetLatestSnapshot().bRivalsConnected;
				}))
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.15f).Padding(0, 0, 5, 0)
			[
				MakeBtn(TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetPauseBtnText),
					FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnTogglePauseClicked),
					TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetPauseBtnColor))
			]
			+ SHorizontalBox::Slot().FillWidth(0.85f)
			[
				MakeBtn(FText::FromString(TEXT("[R] Reset")),
					FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnResetFlightClicked),
					TalonLockColors::BtnGlass)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			MakeBtn(TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetJsbsimBtnText),
				FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleJsbsimClicked),
				TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetJsbsimBtnColor))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeBtn(TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetTrailsBtnText),
					FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleTrailsClicked),
					TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsFlightTrailsVisible()); }))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 5, 0)
			[
				MakeBtn(TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetReticleBtnText),
					FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleReticleClicked),
					TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsReticleVisible()); }))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeBtn(TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetGtCompareBtnText),
					FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleGtCompareClicked),
					TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsGroundTruthCompareVisible()); }))
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeBtn(FText::FromString(TEXT("4K Raw + YOLO")),
				FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnCapture4KClicked),
				TalonLockColors::BtnGlass)
		],
		224.0f);

	// =========================================================================
	// TOP CENTER PILL BAR (3 Sleek Pills — Identical to TargetTracking)
	// =========================================================================
	TSharedRef<SWidget> TopBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(2.5f)[ SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Orange) ]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).ButtonStyle(&FlatPillStyle).ButtonColorAndOpacity(TalonLockColors::PillBg)
					.OnClicked(FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnCycleCameraClicked))
					[
						SNew(STextBlock).Text(this, &STalonLockOnHudPanel::GetCameraPillText).Font(FontPill).ColorAndOpacity(TalonLockColors::TextPrimary)
					]
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::PillBg).Padding(FMargin(11.0f, 5.0f))
				[
					SNew(STextBlock).Text(this, &STalonLockOnHudPanel::GetFsmBadgeText).Font(FontPill).ColorAndOpacity(this, &STalonLockOnHudPanel::GetFsmBadgeColor)
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonLockColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SButton).ButtonStyle(&FlatPillStyle).ButtonColorAndOpacity(TalonLockColors::PillBg)
				.OnClicked(FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleHudClicked))
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("H \u00B7 HUD"))).Font(FontPill).ColorAndOpacity(TalonLockColors::TextMuted)
				]
			]
		];

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0, 12, 0, 0)[ TopBar ]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(14, 14, 0, 0)[ LeftCard ]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 46, 14, 0)[ RightCard ]
	];
}

// ============================================================================
// Compact Text & Color Bindings
// ============================================================================

FText STalonLockOnHudPanel::GetCameraPillText() const
{
	if (const ATalonLockOnMissionManager* M = Manager.Get())
	{
		switch (M->GetCameraMode())
		{
		case ETalonLockOnCameraMode::NoseIMX477:   return FText::FromString(TEXT("C \u00B7 IMX477 NOSE"));
		case ETalonLockOnCameraMode::ChaseCam:     return FText::FromString(TEXT("C \u00B7 CHASE CAM"));
		case ETalonLockOnCameraMode::AirToAirCam:  return FText::FromString(TEXT("C \u00B7 AIR-TO-AIR"));
		case ETalonLockOnCameraMode::RivalViewCam: return FText::FromString(TEXT("C \u00B7 RIVAL CAM"));
		}
	}
	return FText::FromString(TEXT("C \u00B7 CAMERA"));
}

FText STalonLockOnHudPanel::GetFsmBadgeText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("IDLE"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	const TCHAR* StateLbl = D.FsmState.Contains(TEXT("CONFIRMED")) || D.FsmState.Contains(TEXT("PACKET"))
		? TEXT("LOCKED")
		: (D.FsmState.Contains(TEXT("LOCK")) ? TEXT("LOCKING") : (D.FsmState.Contains(TEXT("TRACK")) ? TEXT("TRACKING") : TEXT("SEARCH")));
	const TCHAR* TargetLbl = D.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? TEXT("R2") : TEXT("R1");
	return FText::FromString(FString::Printf(TEXT("%s \u00B7 %s"), StateLbl, TargetLbl));
}

FSlateColor STalonLockOnHudPanel::GetFsmBadgeColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonLockColors::TextMuted;
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (D.FsmState.Contains(TEXT("CONFIRMED")) || D.FsmState.Contains(TEXT("PACKET"))) return TalonLockColors::Green;
	if (D.FsmState.Contains(TEXT("LOCK"))) return TalonLockColors::LockRed;
	if (D.FsmState.Contains(TEXT("TRACK"))) return TalonLockColors::Cyan;
	return TalonLockColors::Amber;
}

FText STalonLockOnHudPanel::GetModeHeaderBadgeText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (!S.bOwnshipInArena) return FText::FromString(TEXT("OUT OF BOUNDS"));
	return S.bOwnshipConnected ? FText::FromString(TEXT("JSBSIM 6-DoF")) : FText::FromString(TEXT("PREVIEW"));
}

FSlateColor STalonLockOnHudPanel::GetModeHeaderBadgeColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonLockColors::TextMuted;
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (!S.bOwnshipInArena) return TalonLockColors::LockRed;
	return S.bOwnshipConnected ? TalonLockColors::Green : TalonLockColors::Amber;
}

FText STalonLockOnHudPanel::GetOwnshipBigText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("%.1f km/h  \u00B7  %.0f m"), S.OwnSpeedMps * 3.6f, S.OwnPosNedM.Z));
}

FText STalonLockOnHudPanel::GetOwnshipSubText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Roll %+.0f\u00B0  \u00B7  Pitch %+.0f\u00B0  \u00B7  HDG %03.0f\u00B0"),
		S.OwnRotDeg.Roll, S.OwnRotDeg.Pitch, FRotator::ClampAxis(S.OwnRotDeg.Yaw)));
}

FText STalonLockOnHudPanel::GetTargetDistText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	const FTalonRivalGroundTruth& R = S.Detector.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? S.Rival2 : S.Rival1;
	if (!R.bActive) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.1f m"), R.Distance3DM));
}

FText STalonLockOnHudPanel::GetTargetDistSubText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	const FTalonRivalGroundTruth& R = S.Detector.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? S.Rival2 : S.Rival1;
	if (!R.bActive) return FText::FromString(TEXT("Inactive"));
	const TCHAR* Zone = R.bInHitZoneAV ? TEXT("IN AV") : (R.bInFov ? TEXT("IN FOV") : TEXT("OUT"));
	return FText::FromString(FString::Printf(TEXT("Size %.1f%%  \u00B7  %s"), R.BBoxMaxPct, Zone));
}

FText STalonLockOnHudPanel::GetLockTimerText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("0.0 / 4.0 s"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	return FText::FromString(FString::Printf(TEXT("%.1f / %.0f s"), D.LockSec, D.RequiredLockSec));
}

FText STalonLockOnHudPanel::GetLockTimerSubText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Locks: %d  \u00B7  %s"),
		S.Detector.LocksConfirmed, S.Rival2.bActive ? TEXT("2 Rivals") : TEXT("1 Rival")));
}

FSlateColor STalonLockOnHudPanel::GetLockTimerColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonLockColors::TextPrimary;
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (D.LockSec >= D.RequiredLockSec) return TalonLockColors::Green;
	if (D.LockSec > 0.01f) return TalonLockColors::LockRed;
	return TalonLockColors::TextPrimary;
}

FText STalonLockOnHudPanel::GetDetectorBigText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bConnected) return FText::FromString(TEXT("GT PREVIEW"));
	if (D.DetectorSource.Contains(TEXT("oracle"))) return FText::FromString(TEXT("ORACLE"));
	if (D.DetectorSource.Contains(TEXT("external"))) return FText::FromString(TEXT("AI MODEL"));
	return FText::FromString(TEXT("KTR CV"));
}

FText STalonLockOnHudPanel::GetDetectorSubText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bConnected) return FText::FromString(TEXT("Built-in flight"));
	return FText::FromString(FString::Printf(TEXT("%.0f%%  \u00B7  %.0f ms"), D.Confidence * 100.0f, D.LatencyMs));
}

FSlateColor STalonLockOnHudPanel::GetDetectorColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M || !M->GetLatestSnapshot().Detector.bConnected) return TalonLockColors::Amber;
	return M->GetLatestSnapshot().Detector.bDetected ? TalonLockColors::Green : TalonLockColors::Amber;
}

FText STalonLockOnHudPanel::GetJudgeBigText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bConnected) return FText::FromString(TEXT("PREVIEW"));
	if (D.JudgeVerdict.Contains(TEXT("VALID"))) return FText::FromString(FString::Printf(TEXT("VALID (%d)"), D.JudgeValidLocks));
	if (D.bJudgeFrameValid) return FText::FromString(TEXT("LOCKING"));
	return FText::FromString(TEXT("TRACKING"));
}

FText STalonLockOnHudPanel::GetJudgeSubText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bConnected) return FText::FromString(TEXT("Not live CV"));
	return FText::FromString(FString::Printf(TEXT("Cov %.0f%%  \u00B7  IoU %.2f"), D.JudgeCoveragePct, D.JudgeIoU));
}

FSlateColor STalonLockOnHudPanel::GetJudgeColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonLockColors::TextMuted;
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bConnected) return TalonLockColors::TextMuted;
	if (D.JudgeVerdict.Contains(TEXT("VALID"))) return TalonLockColors::Green;
	if (D.bJudgeFrameValid) return TalonLockColors::Cyan;
	return TalonLockColors::Amber;
}

FText STalonLockOnHudPanel::GetReticleBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsReticleVisible()) ? TEXT("[T] Reticle") : TEXT("[T] Reticle"));
}

FText STalonLockOnHudPanel::GetGtCompareBtnText() const
{
	return FText::FromString(TEXT("[G] GT Box"));
}

FText STalonLockOnHudPanel::GetTrailsBtnText() const
{
	return FText::FromString(TEXT("[F] Trails"));
}

FText STalonLockOnHudPanel::GetRival2ToggleText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("RIVAL 2  ·  [2] SHOW"));
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (S.bRivalsConnected)
	{
		return S.Rival2.bActive
			? FText::FromString(TEXT("RIVAL 2  ·  LIVE"))
			: FText::FromString(TEXT("RIVAL 2  ·  OFF"));
	}
	return S.Rival2.bActive
		? FText::FromString(TEXT("RIVAL 2  ·  ON  [2]"))
		: FText::FromString(TEXT("RIVAL 2  ·  OFF  [2]"));
}

FText STalonLockOnHudPanel::GetJsbsimBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (M && (M->GetLatestSnapshot().bOwnshipConnected || M->IsLiveJsbsimProcessRunning()))
	{
		return FText::FromString(TEXT("Stop JSBSim + CV"));
	}
	return FText::FromString(TEXT("Start JSBSim + CV"));
}

FText STalonLockOnHudPanel::GetPauseBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsStandbyPreviewMoving()) ? TEXT("Pause") : TEXT("Resume"));
}

FSlateColor STalonLockOnHudPanel::GetJsbsimBtnColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (M && (M->GetLatestSnapshot().bOwnshipConnected || M->IsLiveJsbsimProcessRunning()))
	{
		return TalonLockColors::BtnGreen;
	}
	return TalonLockColors::BtnActive;
}

FSlateColor STalonLockOnHudPanel::GetPauseBtnColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->IsStandbyPreviewMoving()) ? TalonLockColors::BtnGlass : TalonLockColors::BtnGreen;
}

FSlateColor STalonLockOnHudPanel::GetToggleChipColor(bool bOn) const
{
	return bOn ? FLinearColor(0.20f, 0.34f, 0.52f, 0.82f) : TalonLockColors::BtnGlass;
}

// --- Button Callbacks ---

FReply STalonLockOnHudPanel::OnCycleCameraClicked()     { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleCameraView(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleReticleClicked()   { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleReticleOverlay(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleGtCompareClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleGroundTruthCompare(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleTrailsClicked()    { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleFlightTrails(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleRival2Clicked()    { if (ATalonLockOnMissionManager* M = Manager.Get()) M->TogglePreviewRival2(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleJsbsimClicked()    { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleLiveJsbsimProcess(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnTogglePauseClicked()     { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleStandbyPreviewMotion(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnResetFlightClicked()     { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ResetBuiltinFlight(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnCapture4KClicked()       { if (ATalonLockOnMissionManager* M = Manager.Get()) M->CaptureFullResRawSnapshot(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleHudClicked()       { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleHudVisibility(); return FReply::Handled(); }
