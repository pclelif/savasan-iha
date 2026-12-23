#include "STalonLockOnHud.h"
#include "TalonHudStyle.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"

// ============================================================================
// STalonLockOnReticleOverlay (Clean Broadcast AV + Adaptive Tile Scan + AH Box)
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

	auto DrawCorners = [&](float L, float T, float R, float B, float Arm, float Thick, const FLinearColor& Col, int32 Lyr)
	{
		const float A = FMath::Clamp(Arm, 5.0f, FMath::Min(R - L, B - T) * 0.45f);
		DrawRect(L, T, A, Thick, Col, Lyr);             DrawRect(L, T, Thick, A, Col, Lyr);
		DrawRect(R - A, T, A, Thick, Col, Lyr);         DrawRect(R - Thick, T, Thick, A, Col, Lyr);
		DrawRect(L, B - Thick, A, Thick, Col, Lyr);     DrawRect(L, B - A, Thick, A, Col, Lyr);
		DrawRect(R - A, B - Thick, A, Thick, Col, Lyr); DrawRect(R - Thick, B - A, Thick, A, Col, Lyr);
	};

	const ATalonLockOnMissionManager* Mgr = Manager.Get();
	const FTalonDetectorState& Det = Snap.Detector;
	const bool bIsLocking = Det.FsmState.Contains(TEXT("LOCK")) || Det.FsmState.Contains(TEXT("PACKET"));
	const bool bHasTarget = Det.bDetected && (Det.bConnected || Det.DetectorSource == TEXT("BUILTIN_GT_PREVIEW"));

	// 1. Adaptive Tiled Search Grid Overlay (2x2 / 3x3 / 4x3) during SEARCH, or dynamic ROI_ZOOM during TRACK/LOCK
	const bool bIsRoiZoom = Det.ScanMode.Contains(TEXT("ROI_ZOOM"));
	if (!bHasTarget && Mgr && Mgr->IsScanGridVisible() && (Det.ScanGridCols > 1 || Det.ScanGridRows > 1))
	{
		const int32 Cols = FMath::Clamp(Det.ScanGridCols, 1, 6);
		const int32 Rows = FMath::Clamp(Det.ScanGridRows, 1, 6);
		const FLinearColor GridLineCol(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.14f);

		for (int32 c = 1; c < Cols; ++c)
		{
			const float X = VW * (static_cast<float>(c) / static_cast<float>(Cols));
			DrawRect(X, 0.0f, 1.0f, VH, GridLineCol, LayerId);
		}
		for (int32 r = 1; r < Rows; ++r)
		{
			const float Y = VH * (static_cast<float>(r) / static_cast<float>(Rows));
			DrawRect(0.0f, Y, VW, 1.0f, GridLineCol, LayerId);
		}

		// Highlight currently scanned overlapping ROI tile (skip on FULL step when ScanTileIdx < 0)
		if (Det.ScanTileIdx >= 0 && Det.ScanTileMaxUv.X > Det.ScanTileMinUv.X && Det.ScanTileMaxUv.Y > Det.ScanTileMinUv.Y)
		{
			FVector2D TileMinVp = Det.ScanTileMinUv;
			FVector2D TileMaxVp = Det.ScanTileMaxUv;
			Mgr->MapSensorBoxToViewportUv(Det.ScanTileMinUv, Det.ScanTileMaxUv, TileMinVp, TileMaxVp);

			const float TL = FMath::Clamp(static_cast<float>(TileMinVp.X) * VW, 2.0f, VW - 12.0f);
			const float TT = FMath::Clamp(static_cast<float>(TileMinVp.Y) * VH, 2.0f, VH - 12.0f);
			const float TR = FMath::Clamp(static_cast<float>(TileMaxVp.X) * VW, TL + 10.0f, VW - 2.0f);
			const float TB = FMath::Clamp(static_cast<float>(TileMaxVp.Y) * VH, TT + 10.0f, VH - 2.0f);

			const FLinearColor WashCol(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.06f);
			const FLinearColor EdgeCol(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.56f);
			DrawRect(TL, TT, TR - TL, TB - TT, WashCol, LayerId);
			DrawCorners(TL, TT, TR, TB, 14.0f, 1.6f, EdgeCol, LayerId + 1);

			const FSlateFontInfo ScanFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
			const FString ScanLbl = FString::Printf(TEXT("SCAN %dx%d \u00B7 T%d/%d"), Cols, Rows, Det.ScanTileIdx + 1, FMath::Max(1, Det.ScanTileCount));
			const FVector2D LSz = FontMeasure->Measure(ScanLbl, ScanFont);
			const float Lx = FMath::Clamp(TL + 6.0f, 6.0f, VW - static_cast<float>(LSz.X) - 10.0f);
			const float Ly = FMath::Clamp(TT + 6.0f, 44.0f, VH - static_cast<float>(LSz.Y) - 44.0f);
			DrawRect(Lx - 3.0f, Ly - 1.5f, static_cast<float>(LSz.X) + 6.0f, static_cast<float>(LSz.Y) + 3.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.58f), LayerId + 1);
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 2,
				AllottedGeometry.ToPaintGeometry(FVector2f(LSz.X + 4.0f, LSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(Lx, Ly))),
				ScanLbl, ScanFont, ESlateDrawEffect::None, TalonOsdStyle::Cyan);
		}
	}
	else if (bIsRoiZoom && Mgr && Mgr->IsScanGridVisible() && Det.ScanTileMaxUv.X > Det.ScanTileMinUv.X && Det.ScanTileMaxUv.Y > Det.ScanTileMinUv.Y)
	{
		FVector2D RoiMinVp = Det.ScanTileMinUv;
		FVector2D RoiMaxVp = Det.ScanTileMaxUv;
		Mgr->MapSensorBoxToViewportUv(Det.ScanTileMinUv, Det.ScanTileMaxUv, RoiMinVp, RoiMaxVp);

		const float RL = FMath::Clamp(static_cast<float>(RoiMinVp.X) * VW, 2.0f, VW - 12.0f);
		const float RT = FMath::Clamp(static_cast<float>(RoiMinVp.Y) * VH, 2.0f, VH - 12.0f);
		const float RR = FMath::Clamp(static_cast<float>(RoiMaxVp.X) * VW, RL + 12.0f, VW - 2.0f);
		const float RB = FMath::Clamp(static_cast<float>(RoiMaxVp.Y) * VH, RT + 12.0f, VH - 2.0f);

		const FLinearColor RoiWash(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.04f);
		const FLinearColor RoiEdge(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.52f);
		DrawRect(RL, RT, RR - RL, RB - RT, RoiWash, LayerId);
		DrawCorners(RL, RT, RR, RB, 14.0f, 1.5f, RoiEdge, LayerId + 1);

		const FSlateFontInfo RoiFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
		const FString RoiLbl = TEXT("ROI ZOOM");
		const FVector2D LSz = FontMeasure->Measure(RoiLbl, RoiFont);
		const float Lx = FMath::Clamp(RL + 6.0f, 6.0f, VW - static_cast<float>(LSz.X) - 10.0f);
		const float Ly = FMath::Clamp(RT + 6.0f, 44.0f, VH - static_cast<float>(LSz.Y) - 44.0f);
		DrawRect(Lx - 3.0f, Ly - 1.5f, static_cast<float>(LSz.X) + 6.0f, static_cast<float>(LSz.Y) + 3.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.58f), LayerId + 1);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2f(LSz.X + 4.0f, LSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(Lx, Ly))),
			RoiLbl, RoiFont, ESlateDrawEffect::None, TalonOsdStyle::Cyan);
	}

	// 2. AV Hit Zone ([25%..75%] x [10%..90%]) — clean broadcast outline + crisp corners
	const float AvL = VW * 0.25f, AvT = VH * 0.10f, AvW = VW * 0.50f, AvH = VH * 0.80f;
	const FLinearColor AvRimCol = bIsLocking
		? FLinearColor(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, 0.82f)
		: FLinearColor(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, 0.34f);
	const FLinearColor AvCornerCol = bIsLocking
		? FLinearColor(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, 0.96f)
		: FLinearColor(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, 0.72f);
	DrawOutline(AvL, AvT, AvW, AvH, 1.2f, AvRimCol, LayerId + 1);
	DrawCorners(AvL, AvT, AvL + AvW, AvT + AvH, 16.0f, 2.0f, AvCornerCol, LayerId + 1);

	// Minimal center crosshair
	const float MidX = VW * 0.5f, MidY = VH * 0.5f;
	const FLinearColor TickCol(1.0f, 1.0f, 1.0f, 0.34f);
	DrawRect(MidX - 7.0f, MidY - 0.5f, 14.0f, 1.0f, TickCol, LayerId + 1);
	DrawRect(MidX - 0.5f, MidY - 7.0f, 1.0f, 14.0f, TickCol, LayerId + 1);

	// 3. Top-Right Server Clock Pill (HH:MM:SS.mmm, TEKNOFEST 2026 Sartname 6.1.1 — always visible on Nose Cam)
	{
		const FString ClockText = Det.ServerClockStr.IsEmpty() ? TEXT("00:00:00.000") : Det.ServerClockStr;
		const FSlateFontInfo ClockFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);
		const FVector2D ClockSz = FontMeasure->Measure(ClockText, ClockFont);
		const float PadX = 9.0f, PadY = 4.5f;
		const float BoxW = static_cast<float>(ClockSz.X) + PadX * 2.0f;
		const float BoxH = static_cast<float>(ClockSz.Y) + PadY * 2.0f;
		const float BoxX = VW - BoxW - 14.0f;
		const float BoxY = 12.0f;
		DrawOutline(BoxX - 1.0f, BoxY - 1.0f, BoxW + 2.0f, BoxH + 2.0f, 1.0f, TalonOsdStyle::Hairline, LayerId + 1);
		DrawRect(BoxX, BoxY, BoxW, BoxH, TalonOsdStyle::BarBg, LayerId + 2);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(ClockSz.X + 4.0f, ClockSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(BoxX + PadX, BoxY + PadY))),
			ClockText, ClockFont, ESlateDrawEffect::None, TalonOsdStyle::TextPrimary);
	}

	// 4. Optional Ground-Truth HH Verification Brackets (G key, OFF by default)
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

			DrawCorners(L, T, R, B, FMath::Min(R - L, B - T) * 0.28f, 1.5f, Col, LayerId + 1);

			const FSlateFontInfo GtFont = FCoreStyle::GetDefaultFontStyle("Regular", 8);
			const FString ShortName = Id.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? TEXT("GT R2") : TEXT("GT R1");
			const FString GtTag = FString::Printf(TEXT("%s \u00B7 %.0fm"), *ShortName, GT.Distance3DM);
			const FVector2D Sz = FontMeasure->Measure(GtTag, GtFont);
			const float Tx = FMath::Clamp(L, 4.0f, VW - static_cast<float>(Sz.X) - 8.0f);
			const float Ty = FMath::Min(VH - static_cast<float>(Sz.Y) - 4.0f, B + 3.0f);
			DrawRect(Tx - 3.0f, Ty - 1.0f, static_cast<float>(Sz.X) + 6.0f, static_cast<float>(Sz.Y) + 2.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.62f), LayerId + 1);
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 2,
				AllottedGeometry.ToPaintGeometry(FVector2f(Sz.X + 4.0f, Sz.Y + 2.0f), FSlateLayoutTransform(FVector2f(Tx, Ty))),
				GtTag, GtFont, ESlateDrawEffect::None, Col);
		};

		DrawGtActor(TEXT("rival_1"), Snap.Rival1, TalonOsdStyle::Amber);
		DrawGtActor(TEXT("rival_2"), Snap.Rival2, TalonOsdStyle::Rival2Blue);
	}

	// 5. Target AH Lock Box + Subtle Center-to-Target Error Line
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

			const float DistPx = FMath::Sqrt((Cx - MidX) * (Cx - MidX) + (Cy - MidY) * (Cy - MidY));
			if (DistPx > 12.0f)
			{
				TArray<FVector2f> VecLine = { FVector2f(MidX, MidY), FVector2f(Cx, Cy) };
				const FLinearColor VecCol = bIsLocking
					? FLinearColor(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, 0.52f)
					: FLinearColor(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.44f);
				FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), VecLine, ESlateDrawEffect::None, VecCol, true, 1.2f);
			}

			// Exact Sartname #FF0000 2px solid box during lock-on; sleek green corners while tracking
			const FLinearColor AhCol = bIsLocking ? TalonOsdStyle::LockRed : TalonOsdStyle::Green;
			if (bIsLocking)
			{
				DrawOutline(L, T, W, H, 2.0f, AhCol, LayerId + 3);
			}
			else
			{
				DrawCorners(L, T, R, B, FMath::Clamp(FMath::Min(W, H) * 0.28f, 6.0f, 16.0f), 1.8f, AhCol, LayerId + 3);
			}
			DrawRect(Cx - 4.5f, Cy - 0.5f, 9.0f, 1.0f, AhCol, LayerId + 3);
			DrawRect(Cx - 0.5f, Cy - 4.5f, 1.0f, 9.0f, AhCol, LayerId + 3);

			// Short-term velocity prediction dot when live CV provides it
			if (Det.bConnected && Det.bHasPredictedUv && Det.PredictedUv.X >= 0.0 && Det.PredictedUv.X <= 1.0 && Det.PredictedUv.Y >= 0.0 && Det.PredictedUv.Y <= 1.0)
			{
				const FVector2D PredVp = Mgr ? Mgr->MapSensorUvToViewportUv(Det.PredictedUv) : Det.PredictedUv;
				DrawRect(static_cast<float>(PredVp.X) * VW - 2.0f, static_cast<float>(PredVp.Y) * VH - 2.0f, 4.0f, 4.0f, TalonOsdStyle::Cyan, LayerId + 3);
			}

			// Minimalist aviation target tag
			const FTalonRivalGroundTruth& ActiveGT = Det.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? Snap.Rival2 : Snap.Rival1;
			const TCHAR* TargetLbl = Det.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? TEXT("R2") : TEXT("R1");
			const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
			const FString LabelTag = bIsLocking
				? FString::Printf(TEXT("%s \u00B7 %.1f/%.0fs \u00B7 %.0fm"), TargetLbl, Det.LockSec, Det.RequiredLockSec, ActiveGT.Distance3DM)
				: FString::Printf(TEXT("%s \u00B7 %.0fm"), TargetLbl, ActiveGT.Distance3DM);

			const FVector2D TagSz = FontMeasure->Measure(LabelTag, TagFont);
			const float Tx = FMath::Clamp(L, 4.0f, VW - static_cast<float>(TagSz.X) - 10.0f);
			const float Ty = FMath::Max(4.0f, T - static_cast<float>(TagSz.Y) - 6.0f);
			DrawRect(Tx - 4.0f, Ty - 2.0f, static_cast<float>(TagSz.X) + 8.0f, static_cast<float>(TagSz.Y) + 4.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.68f), LayerId + 3);
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 4,
				AllottedGeometry.ToPaintGeometry(FVector2f(TagSz.X + 4.0f, TagSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(Tx, Ty))),
				LabelTag, TagFont, ESlateDrawEffect::None, AhCol);

			// Thin 3px lock progress bar underneath AH box
			if (Det.LockSec > 0.01f)
			{
				const float BarW = FMath::Max(W, 54.0f);
				const float BarX = FMath::Clamp(Cx - BarW * 0.5f, 4.0f, VW - BarW - 4.0f);
				const float BarY = FMath::Min(VH - 42.0f, B + 5.0f);
				const float Frac = FMath::Clamp(Det.LockSec / FMath::Max(0.1f, Det.RequiredLockSec), 0.0f, 1.0f);
				DrawRect(BarX, BarY, BarW, 3.0f, FLinearColor(0.04f, 0.05f, 0.08f, 0.70f), LayerId + 3);
				DrawRect(BarX, BarY, BarW * Frac, 3.0f, (Frac >= 1.0f) ? TalonOsdStyle::Green : TalonOsdStyle::LockRed, LayerId + 4);
			}
		}
	}

	return LayerId + 5;
}

// ============================================================================
// STalonLockOnHudPanel (Broadcast Aviation OSD + Collapsible TAB Tools Drawer)
// ============================================================================

void STalonLockOnHudPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	TalonOsdStyle::InitFlatButtonStyles(FlatBtnStyle, FlatPillStyle);

	const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);
	const FSlateFontInfo FontSec  = FCoreStyle::GetDefaultFontStyle("Bold", 7);

	// Top-Left: Compact Mission Status Pill
	TSharedRef<SWidget> StatusPill = TalonOsdStyle::MakeOsdPill(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonLockOnHudPanel::GetStatusPillText)
			.Font(FontPill)
			.ColorAndOpacity(this, &STalonLockOnHudPanel::GetStatusPillColor)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 8, 0)
		[
			TalonOsdStyle::MakeVertSep()
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonLockOnHudPanel::GetSourceTagText)
			.Font(FontSec)
			.ColorAndOpacity(this, &STalonLockOnHudPanel::GetSourceTagColor)
		],
		TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetStatusPillColor));

	// Top-Center: Minimal Camera + Tools + Hide pills
	TSharedRef<SWidget> TopCenterBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(
				&FlatPillStyle,
				TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetCameraPillText),
				TalonOsdStyle::TextPrimary,
				FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnCycleCameraClicked),
				TalonOsdStyle::Accent, true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(
				&FlatPillStyle,
				FText::FromString(TEXT("TAB \u00B7 TOOLS")),
				TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetToolsPillTextColor),
				FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleToolsClicked),
				FSlateColor(FLinearColor::Transparent), false,
				TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetToolsPillBgColor))
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			TalonOsdStyle::MakeOsdPillButton(
				&FlatPillStyle,
				FText::FromString(TEXT("H")),
				TalonOsdStyle::TextMuted,
				FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleHudClicked))
		];

	// Top-Right Clock (only when Reticle overlay isn't active on external cameras)
	TSharedRef<SWidget> ExternalClock = SNew(SBox)
		.Visibility(this, &STalonLockOnHudPanel::GetExternalClockVisibility)
		[
			TalonOsdStyle::MakeOsdPill(
				SNew(STextBlock)
				.Text(this, &STalonLockOnHudPanel::GetServerClockText)
				.Font(FontPill)
				.ColorAndOpacity(TalonOsdStyle::TextPrimary),
				TalonOsdStyle::Hairline)
		];

	// Bottom-Center: Ultra-Slim Single-Line Broadcast Telemetry Strip (below 90% AV zone)
	TSharedRef<SWidget> BottomStrip = TalonOsdStyle::WrapBottomStrip(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("IAS"), TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetIasText))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("ALT"), TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetAltText))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("HDG"), TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetHdgText))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("TGT"),
				TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetTargetRangeText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetTargetRangeColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("LOCK"),
				TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetLockText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetLockColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("COUNT"), TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetLocksCountText), TalonOsdStyle::Green)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("VIS"),
				TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetVisionTagText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetVisionTagColor))
		]);

	// Collapsible Right Tools Drawer (Hidden by default; opened with TAB or TOOLS pill)
	TSharedRef<SWidget> ToolsDrawer = SNew(SBox)
		.Visibility(this, &STalonLockOnHudPanel::GetToolsDrawerVisibility)
		[
			TalonOsdStyle::WrapToolsDrawer(TEXT("LOCK-ON TOOLS"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetJsbsimBtnText),
						FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleJsbsimClicked),
						TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetJsbsimBtnColor))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetDetectorModeBtnText),
						FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleDetectorModeClicked),
						TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetDetectorModeBtnColor))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetPauseBtnText),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnTogglePauseClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetPauseBtnColor))
					]
					+ SHorizontalBox::Slot().FillWidth(0.9f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							FText::FromString(TEXT("Reset (R)")),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnResetFlightClicked),
							TalonOsdStyle::BtnIdle)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("TILED SEARCH (SAHI)"))).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("OFF")),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnSelectTileModeClicked, ETalonTileScanMode::Off),
							TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetTileModeColor, ETalonTileScanMode::Off))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("2x2")),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnSelectTileModeClicked, ETalonTileScanMode::Grid2x2),
							TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetTileModeColor, ETalonTileScanMode::Grid2x2))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("3x3")),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnSelectTileModeClicked, ETalonTileScanMode::Grid3x3),
							TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetTileModeColor, ETalonTileScanMode::Grid3x3))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("4x3")),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnSelectTileModeClicked, ETalonTileScanMode::Grid4x3),
							TAttribute<FSlateColor>::CreateSP(this, &STalonLockOnHudPanel::GetTileModeColor, ETalonTileScanMode::Grid4x3))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetRival2ToggleText),
						FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleRival2Clicked),
						TAttribute<FSlateColor>::CreateLambda([this]()
						{
							const ATalonLockOnMissionManager* M = Manager.Get();
							if (!M) return FSlateColor(TalonOsdStyle::BtnIdle);
							return M->GetLatestSnapshot().Rival2.bActive
								? FSlateColor(TalonOsdStyle::Rival2Blue)
								: FSlateColor(TalonOsdStyle::BtnIdle);
						}),
						TAttribute<bool>::CreateLambda([this]()
						{
							const ATalonLockOnMissionManager* M = Manager.Get();
							return M && !M->GetLatestSnapshot().bRivalsConnected;
						}))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("OVERLAYS"))).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetReticleBtnText),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleReticleClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsReticleVisible()); }))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetScanGridBtnText),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleScanGridClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsScanGridVisible()); }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetGtCompareBtnText),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleGtCompareClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsGroundTruthCompareVisible()); }))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonLockOnHudPanel::GetTrailsBtnText),
							FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleTrailsClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { const ATalonLockOnMissionManager* M = Manager.Get(); return GetToggleChipColor(M && M->IsFlightTrailsVisible()); }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						FText::FromString(TEXT("Capture 4K + YOLO")),
						FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnCapture4KClicked),
						TalonOsdStyle::BtnIdle)
				],
				232.0f, &FlatBtnStyle, FOnClicked::CreateSP(this, &STalonLockOnHudPanel::OnToggleToolsClicked))
		];

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(14, 12, 0, 0)[ StatusPill ]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0, 12, 0, 0)[ TopCenterBar ]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 12, 14, 0)[ ExternalClock ]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 48, 14, 0)[ ToolsDrawer ]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0, 0, 0, 12)[ BottomStrip ]
	];
}

// ============================================================================
// Bindings
// ============================================================================

FText STalonLockOnHudPanel::GetStatusPillText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("LOCK-ON"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	const TCHAR* StateLbl = D.FsmState.Contains(TEXT("CONFIRMED")) || D.FsmState.Contains(TEXT("PACKET"))
		? TEXT("LOCKED")
		: (D.FsmState.Contains(TEXT("LOCK")) ? TEXT("LOCKING") : (D.FsmState.Contains(TEXT("TRACK")) ? TEXT("TRACK") : TEXT("SEARCH")));
	const TCHAR* Tgt = D.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? TEXT("R2") : TEXT("R1");
	return FText::FromString(FString::Printf(TEXT("LOCK-ON \u00B7 %s \u00B7 %s"), StateLbl, Tgt));
}

FSlateColor STalonLockOnHudPanel::GetStatusPillColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextMuted;
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (!S.bOwnshipInArena) return TalonOsdStyle::AlertRed;
	const FString& Fsm = S.Detector.FsmState;
	if (Fsm.Contains(TEXT("CONFIRMED")) || Fsm.Contains(TEXT("PACKET"))) return TalonOsdStyle::Green;
	if (Fsm.Contains(TEXT("LOCK"))) return TalonOsdStyle::LockRed;
	if (Fsm.Contains(TEXT("TRACK"))) return TalonOsdStyle::Cyan;
	return TalonOsdStyle::Amber;
}

FText STalonLockOnHudPanel::GetSourceTagText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (!S.bOwnshipInArena) return FText::FromString(TEXT("OOB"));
	return S.bOwnshipConnected ? FText::FromString(TEXT("6-DoF")) : FText::FromString(TEXT("PREVIEW"));
}

FSlateColor STalonLockOnHudPanel::GetSourceTagColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextDim;
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (!S.bOwnshipInArena) return TalonOsdStyle::AlertRed;
	return S.bOwnshipConnected ? TalonOsdStyle::Green : TalonOsdStyle::TextMuted;
}

FText STalonLockOnHudPanel::GetCameraPillText() const
{
	if (const ATalonLockOnMissionManager* M = Manager.Get())
	{
		switch (M->GetCameraMode())
		{
		case ETalonLockOnCameraMode::NoseIMX477:   return FText::FromString(TEXT("C \u00B7 IMX477"));
		case ETalonLockOnCameraMode::ChaseCam:     return FText::FromString(TEXT("C \u00B7 CHASE"));
		case ETalonLockOnCameraMode::AirToAirCam:  return FText::FromString(TEXT("C \u00B7 AIR-TO-AIR"));
		case ETalonLockOnCameraMode::RivalViewCam: return FText::FromString(TEXT("C \u00B7 RIVAL"));
		}
	}
	return FText::FromString(TEXT("C \u00B7 CAM"));
}

FSlateColor STalonLockOnHudPanel::GetToolsPillBgColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? TalonOsdStyle::BtnActive : TalonOsdStyle::BarBg;
}

FSlateColor STalonLockOnHudPanel::GetToolsPillTextColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? TalonOsdStyle::TextPrimary : TalonOsdStyle::TextMuted;
}

EVisibility STalonLockOnHudPanel::GetExternalClockVisibility() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return EVisibility::Collapsed;
	const bool bReticleShowsClock = M->IsReticleVisible() && M->IsNoseCameraActive();
	return bReticleShowsClock ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
}

FText STalonLockOnHudPanel::GetServerClockText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("00:00:00.000"));
	const FString& C = M->GetLatestSnapshot().Detector.ServerClockStr;
	return FText::FromString(C.IsEmpty() ? TEXT("00:00:00.000") : C);
}

EVisibility STalonLockOnHudPanel::GetToolsDrawerVisibility() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

FText STalonLockOnHudPanel::GetIasText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f km/h"), M->GetLatestSnapshot().OwnSpeedMps * 3.6f)) : FText::FromString(TEXT("--"));
}

FText STalonLockOnHudPanel::GetAltText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f m"), M->GetLatestSnapshot().OwnPosNedM.Z)) : FText::FromString(TEXT("--"));
}

FText STalonLockOnHudPanel::GetHdgText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%03.0f\u00B0"), FRotator::ClampAxis(M->GetLatestSnapshot().OwnRotDeg.Yaw))) : FText::FromString(TEXT("---"));
}

FText STalonLockOnHudPanel::GetTargetRangeText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	const FTalonRivalGroundTruth& R = S.Detector.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? S.Rival2 : S.Rival1;
	if (!R.bActive) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.1fm (%.1f%%)"), R.Distance3DM, R.BBoxMaxPct));
}

FSlateColor STalonLockOnHudPanel::GetTargetRangeColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextPrimary;
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	const FTalonRivalGroundTruth& R = S.Detector.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? S.Rival2 : S.Rival1;
	if (!R.bActive) return TalonOsdStyle::TextMuted;
	return R.bInHitZoneAV ? TalonOsdStyle::Green : (R.bInFov ? TalonOsdStyle::Cyan : TalonOsdStyle::Amber);
}

FText STalonLockOnHudPanel::GetLockText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("0.0/4s"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	return FText::FromString(FString::Printf(TEXT("%.1f/%.0fs"), D.LockSec, D.RequiredLockSec));
}

FSlateColor STalonLockOnHudPanel::GetLockColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextPrimary;
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (D.LockSec >= D.RequiredLockSec) return TalonOsdStyle::Green;
	if (D.LockSec > 0.01f) return TalonOsdStyle::LockRed;
	return TalonOsdStyle::TextPrimary;
}

FText STalonLockOnHudPanel::GetLocksCountText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("0"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	const int32 N = D.bConnected ? FMath::Max(D.LocksConfirmed, D.JudgeValidLocks) : D.LocksConfirmed;
	return FText::FromString(FString::Printf(TEXT("%d"), N));
}

FText STalonLockOnHudPanel::GetVisionTagText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bDetected && (D.ScanGridCols > 1 || D.ScanGridRows > 1))
	{
		return FText::FromString(D.ScanTileIdx < 0
			? TEXT("SCAN FULL")
			: FString::Printf(TEXT("SCAN %dx%d"), D.ScanGridCols, D.ScanGridRows));
	}
	const bool bRoi = D.ScanMode.Contains(TEXT("ROI_ZOOM"));
	if (!D.bConnected)
	{
		return FText::FromString(bRoi ? TEXT("GT \u00B7 ROI") : TEXT("GT"));
	}
	const bool bIsOracle = D.DetectorSource.Contains(TEXT("oracle"));
	const bool bIsBuiltinCv = D.DetectorSource.Contains(TEXT("ktr_cv"));
	const TCHAR* Src = bIsOracle ? TEXT("ORC") : (bIsBuiltinCv ? TEXT("CV") : TEXT("AI"));
	return FText::FromString(bRoi
		? FString::Printf(TEXT("%s %.0fms \u00B7 ROI"), Src, D.LatencyMs)
		: FString::Printf(TEXT("%s %.0fms"), Src, D.LatencyMs));
}

FSlateColor STalonLockOnHudPanel::GetVisionTagColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextMuted;
	const FTalonDetectorState D = M->GetLatestSnapshot().Detector;
	if (!D.bDetected && (D.ScanGridCols > 1 || D.ScanGridRows > 1)) return TalonOsdStyle::Cyan;
	if (!D.bConnected) return D.ScanMode.Contains(TEXT("ROI_ZOOM")) ? TalonOsdStyle::Cyan : TalonOsdStyle::TextMuted;
	return D.bDetected ? TalonOsdStyle::Green : TalonOsdStyle::Amber;
}

FText STalonLockOnHudPanel::GetRival2ToggleText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("Rival 2 (2)"));
	const FTalonLockOnSnapshot S = M->GetLatestSnapshot();
	if (S.bRivalsConnected)
	{
		return S.Rival2.bActive ? FText::FromString(TEXT("Rival 2: Active")) : FText::FromString(TEXT("Rival 2: Off (1v1)"));
	}
	return S.Rival2.bActive ? FText::FromString(TEXT("Rival 2: ON (2)")) : FText::FromString(TEXT("Rival 2: OFF (2)"));
}

FText STalonLockOnHudPanel::GetJsbsimBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && (M->GetLatestSnapshot().bOwnshipConnected || M->IsLiveJsbsimProcessRunning()))
		? FText::FromString(TEXT("Stop JSBSim 6-DoF"))
		: FText::FromString(TEXT("Start JSBSim 6-DoF"));
}

FSlateColor STalonLockOnHudPanel::GetJsbsimBtnColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && (M->GetLatestSnapshot().bOwnshipConnected || M->IsLiveJsbsimProcessRunning()))
		? TalonOsdStyle::BtnGreen : TalonOsdStyle::BtnActive;
}

FText STalonLockOnHudPanel::GetDetectorModeBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	if (M && M->IsExternalAiDetectorMode())
	{
		return FText::FromString(FString::Printf(TEXT("Detector: EXT AI (UDP %d)"), M->GetExternalAiDetPort()));
	}
	return FText::FromString(TEXT("Detector: KTR CV (Internal)"));
}

FSlateColor STalonLockOnHudPanel::GetDetectorModeBtnColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->IsExternalAiDetectorMode()) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonLockOnHudPanel::GetPauseBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsStandbyPreviewMoving()) ? TEXT("Pause") : TEXT("Resume"));
}

FSlateColor STalonLockOnHudPanel::GetPauseBtnColor() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->IsStandbyPreviewMoving()) ? TalonOsdStyle::BtnIdle : TalonOsdStyle::BtnGreen;
}

FText STalonLockOnHudPanel::GetReticleBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsReticleVisible()) ? TEXT("Reticle: ON") : TEXT("Reticle: OFF"));
}

FText STalonLockOnHudPanel::GetScanGridBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsScanGridVisible()) ? TEXT("Scan Grid: ON") : TEXT("Scan Grid: OFF"));
}

FText STalonLockOnHudPanel::GetGtCompareBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsGroundTruthCompareVisible()) ? TEXT("GT Box: ON") : TEXT("GT Box: OFF"));
}

FText STalonLockOnHudPanel::GetTrailsBtnText() const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return FText::FromString((M && M->IsFlightTrailsVisible()) ? TEXT("Trails: ON") : TEXT("Trails: OFF"));
}

FSlateColor STalonLockOnHudPanel::GetTileModeColor(ETalonTileScanMode Mode) const
{
	const ATalonLockOnMissionManager* M = Manager.Get();
	return (M && M->GetTileScanMode() == Mode) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FSlateColor STalonLockOnHudPanel::GetToggleChipColor(bool bOn) const
{
	return bOn ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FReply STalonLockOnHudPanel::OnCycleCameraClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleCameraView(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleToolsClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleToolsDrawer(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleHudClicked()   { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleHudVisibility(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnSelectTileModeClicked(ETalonTileScanMode Mode) { if (ATalonLockOnMissionManager* M = Manager.Get()) M->SetTileScanMode(Mode); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleScanGridClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleScanGridOverlay(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleReticleClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleReticleOverlay(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleGtCompareClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleGroundTruthCompare(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleTrailsClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleFlightTrails(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleRival2Clicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->TogglePreviewRival2(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleJsbsimClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleLiveJsbsimProcess(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnToggleDetectorModeClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleDetectorSourceMode(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnTogglePauseClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ToggleStandbyPreviewMotion(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnResetFlightClicked() { if (ATalonLockOnMissionManager* M = Manager.Get()) M->ResetBuiltinFlight(); return FReply::Handled(); }
FReply STalonLockOnHudPanel::OnCapture4KClicked()   { if (ATalonLockOnMissionManager* M = Manager.Get()) M->CaptureFullResRawSnapshot(); return FReply::Handled(); }
