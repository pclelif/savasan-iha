#include "STalonKamikazeHud.h"
#include "TalonHudStyle.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"

// ============================================================================
// STalonKamikazeReticleOverlay (IMX477 Nose Cam AV + QR Quad + Server Clock)
// ============================================================================

void STalonKamikazeReticleOverlay::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

FVector2D STalonKamikazeReticleOverlay::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(640.0, 480.0);
}

int32 STalonKamikazeReticleOverlay::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	const ATalonKamikazeMissionManager* Mgr = Manager.Get();
	if (!Mgr || !Mgr->bShowReticleOverlay || Mgr->GetCameraMode() != ETalonKamikazeCameraMode::NoseIMX477)
	{
		return LayerId;
	}

	const FVector2D ViewSize = AllottedGeometry.GetLocalSize();
	if (ViewSize.X < 120.0 || ViewSize.Y < 120.0) return LayerId;

	const float VW = static_cast<float>(ViewSize.X);
	const float VH = static_cast<float>(ViewSize.Y);
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FTalonKamikazeSnapshot Snap = Mgr->GetLatestSnapshot();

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

	// 1. AV Hit Zone ([25%..75%] x [10%..90%]) per TEKNOFEST 2026 Sartname Sekil 4
	const float AvL = VW * 0.25f, AvT = VH * 0.10f, AvW = VW * 0.50f, AvH = VH * 0.80f;
	const bool bDiving = Snap.FsmState.Contains(TEXT("DIV")) || Snap.FsmState.Contains(TEXT("QR"));
	const FLinearColor BaseCol = Snap.bDetDecoded ? TalonOsdStyle::Green : TalonOsdStyle::Accent;
	const FLinearColor AvRimCol(BaseCol.R, BaseCol.G, BaseCol.B, (Snap.bDetDecoded || bDiving) ? 0.65f : 0.34f);
	const FLinearColor AvCornerCol(BaseCol.R, BaseCol.G, BaseCol.B, (Snap.bDetDecoded || bDiving) ? 0.94f : 0.72f);
	DrawOutline(AvL, AvT, AvW, AvH, 1.2f, AvRimCol, LayerId);
	DrawCorners(AvL, AvT, AvL + AvW, AvT + AvH, 16.0f, 2.0f, AvCornerCol, LayerId);

	// Minimal center crosshair
	const float MidX = VW * 0.5f, MidY = VH * 0.5f;
	const FLinearColor TickCol(1.0f, 1.0f, 1.0f, 0.34f);
	DrawRect(MidX - 7.0f, MidY - 0.5f, 14.0f, 1.0f, TickCol, LayerId);
	DrawRect(MidX - 0.5f, MidY - 7.0f, 1.0f, 14.0f, TickCol, LayerId);

	// 2. Top-Right Server Clock (HH:MM:SS.mmm, Sartname 6.2)
	{
		const FString ClockText = Snap.ServerClockStr.IsEmpty() ? TEXT("00:00:00.000") : Snap.ServerClockStr;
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

	// 3. Minimal Broadcast QR Tag at Bottom-Center ONLY when main HUD is hidden via [H]
	if (!Mgr->bShowHud)
	{
		const bool bHasDecode = Snap.bDetDecoded || !Snap.ConfirmedQrText.IsEmpty();
		const FString DecTxt = !Snap.DetQrText.IsEmpty() ? Snap.DetQrText : Snap.ConfirmedQrText;
		const FString StatusStr = bHasDecode
			? FString::Printf(TEXT("KAMIKAZE \u00B7 QR %s \u00B7 READS %d"), *DecTxt, Snap.ValidReads)
			: (Snap.bDetDetected ? TEXT("KAMIKAZE \u00B7 QR TRACK") : TEXT("KAMIKAZE \u00B7 QR SEARCH"));
		const FSlateFontInfo FontS = FCoreStyle::GetDefaultFontStyle("Bold", 9);
		const FVector2D Sz = FontMeasure->Measure(StatusStr, FontS);
		const float PadX = 12.0f, PadY = 5.0f;
		const float BW = static_cast<float>(Sz.X) + PadX * 2.0f;
		const float BH = static_cast<float>(Sz.Y) + PadY * 2.0f;
		const float BX = (VW - BW) * 0.5f;
		const float BY = VH - BH - 12.0f;
		DrawOutline(BX - 1.0f, BY - 1.0f, BW + 2.0f, BH + 2.0f, 1.0f, TalonOsdStyle::Hairline, LayerId + 1);
		DrawRect(BX, BY, BW, BH, TalonOsdStyle::BarBg, LayerId + 2);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(Sz.X + 4.0f, Sz.Y + 2.0f), FSlateLayoutTransform(FVector2f(BX + PadX, BY + PadY))),
			StatusStr, FontS, ESlateDrawEffect::None,
			bHasDecode ? TalonOsdStyle::Green : (Snap.bDetDetected ? TalonOsdStyle::Cyan : TalonOsdStyle::TextPrimary));
	}

	// 4. Detected QR Bounding Box (#FF0000 red when decoded inside AV per Sartname Sekil 4; cyan corners while tracking)
	if (Snap.bDetDetected && Snap.DetBboxUv.Z > Snap.DetBboxUv.X && Snap.DetBboxUv.W > Snap.DetBboxUv.Y)
	{
		const float L = Snap.DetBboxUv.X * VW;
		const float T = Snap.DetBboxUv.Y * VH;
		const float R = Snap.DetBboxUv.Z * VW;
		const float B = Snap.DetBboxUv.W * VH;
		const float W = FMath::Max(8.0f, R - L);
		const float H = FMath::Max(8.0f, B - T);

		const FLinearColor BoxCol = (Snap.bDetDecoded && Snap.bDetFullAv)
			? TalonOsdStyle::LockRed
			: (Snap.bDetDecoded ? TalonOsdStyle::Green : TalonOsdStyle::Cyan);

		if (Snap.bDetDecoded)
		{
			DrawOutline(L, T, W, H, 2.0f, BoxCol, LayerId + 3);
		}
		else
		{
			DrawCorners(L, T, L + W, T + H, FMath::Clamp(FMath::Min(W, H) * 0.30f, 6.0f, 16.0f), 1.8f, BoxCol, LayerId + 3);
		}

		const FString LabelTag = Snap.bDetDecoded
			? FString::Printf(TEXT("QR \u00B7 %s"), *Snap.DetQrText)
			: TEXT("QR TRACK");
		const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
		const FVector2D TagSz = FontMeasure->Measure(LabelTag, TagFont);
		const float Ty = FMath::Max(4.0f, T - static_cast<float>(TagSz.Y) - 6.0f);
		DrawRect(L, Ty, static_cast<float>(TagSz.X) + 8.0f, static_cast<float>(TagSz.Y) + 4.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.68f), LayerId + 3);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 4,
			AllottedGeometry.ToPaintGeometry(FVector2f(TagSz.X + 4.0f, TagSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(L + 4.0f, Ty + 2.0f))),
			LabelTag, TagFont, ESlateDrawEffect::None, BoxCol);
	}

	// 5. Optional Ground-Truth QR corner brackets (G key, OFF by default)
	if (Mgr->bShowGroundTruthCompare && Snap.bGtInFrame && Snap.GtBboxUv.Z > Snap.GtBboxUv.X && Snap.GtBboxUv.W > Snap.GtBboxUv.Y)
	{
		const float L = Snap.GtBboxUv.X * VW;
		const float T = Snap.GtBboxUv.Y * VH;
		const float R = Snap.GtBboxUv.Z * VW;
		const float B = Snap.GtBboxUv.W * VH;
		const FLinearColor GtCol = Snap.bGtClear
			? FLinearColor(0.25f, 0.95f, 0.55f, 0.85f)
			: FLinearColor(1.0f, 0.65f, 0.20f, 0.55f);
		DrawCorners(L - 3.0f, T - 3.0f, R + 3.0f, B + 3.0f, 12.0f, 1.6f, GtCol, LayerId + 2);
	}

	return LayerId + 5;
}

// ============================================================================
// STalonKamikazeDiveProfile (Compact 2D Elevation Profile inside Tools Drawer)
// ============================================================================

void STalonKamikazeDiveProfile::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

FVector2D STalonKamikazeDiveProfile::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(210.0, 80.0);
}

int32 STalonKamikazeDiveProfile::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	const ATalonKamikazeMissionManager* Mgr = Manager.Get();
	if (!Mgr) return LayerId;

	const FVector2D Sz = AllottedGeometry.GetLocalSize();
	const float W = static_cast<float>(Sz.X);
	const float H = static_cast<float>(Sz.Y);
	if (W < 60.0f || H < 36.0f) return LayerId;

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FTalonKamikazeSnapshot Snap = Mgr->GetLatestSnapshot();

	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform()),
		WhiteBrush, ESlateDrawEffect::None, TalonOsdStyle::WellBg);

	auto MapPt = [&](float NorthM, float AltM) -> FVector2f
	{
		const float U = FMath::Clamp((NorthM + 180.0f) / 700.0f, 0.0f, 1.0f);
		const float V = FMath::Clamp(AltM / 140.0f, 0.0f, 1.0f);
		return FVector2f(6.0f + U * (W - 12.0f), (H - 6.0f) - V * (H - 12.0f));
	};

	auto DrawHLine = [&](float AltM, const FLinearColor& Col)
	{
		TArray<FVector2f> L = { MapPt(-180.0f, AltM), MapPt(520.0f, AltM) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), L, ESlateDrawEffect::None, Col, true, 1.0f);
	};

	DrawHLine(100.0f, FLinearColor(1.0f, 0.84f, 0.25f, 0.45f));
	DrawHLine(30.0f,  FLinearColor(1.0f, 0.62f, 0.15f, 0.40f));
	DrawHLine(20.0f,  FLinearColor(1.0f, 0.30f, 0.30f, 0.48f));

	const FVector2f QrPt = MapPt(Snap.QrNorthM, 0.0f);
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId + 2,
		AllottedGeometry.ToPaintGeometry(FVector2f(6.0f, 4.0f), FSlateLayoutTransform(FVector2f(QrPt.X - 3.0f, QrPt.Y - 3.0f))),
		WhiteBrush, ESlateDrawEffect::None, FLinearColor::White);

	if (Snap.bWallsEnabled)
	{
		TArray<FVector2f> ConeL = { QrPt, MapPt(Snap.QrNorthM - 105.0f, 105.0f) };
		TArray<FVector2f> ConeR = { QrPt, MapPt(Snap.QrNorthM + 105.0f, 105.0f) };
		const FLinearColor ConeCol(1.0f, 0.65f, 0.20f, 0.24f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), ConeL, ESlateDrawEffect::None, ConeCol, true, 1.0f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), ConeR, ESlateDrawEffect::None, ConeCol, true, 1.0f);
	}

	const TArray<FVector>& Trail = Mgr->GetTrailNedPtsM();
	if (Trail.Num() >= 2)
	{
		TArray<FVector2f> Pts;
		Pts.Reserve(Trail.Num());
		for (const FVector& P : Trail)
		{
			Pts.Add(MapPt(static_cast<float>(P.X), static_cast<float>(P.Z)));
		}
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, TalonOsdStyle::Cyan, true, 1.6f);
	}

	const FVector2f AcPt = MapPt(static_cast<float>(Snap.OwnPosNedM.X), static_cast<float>(Snap.OwnPosNedM.Z));
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId + 3,
		AllottedGeometry.ToPaintGeometry(FVector2f(5.0f, 5.0f), FSlateLayoutTransform(FVector2f(AcPt.X - 2.5f, AcPt.Y - 2.5f))),
		WhiteBrush, ESlateDrawEffect::None, TalonOsdStyle::Accent);

	return LayerId + 4;
}

// ============================================================================
// STalonKamikazeHudPanel (Broadcast Aviation OSD + Collapsible TAB Tools Drawer)
// ============================================================================

void STalonKamikazeHudPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::SelfHitTestInvisible);
	TalonOsdStyle::InitFlatButtonStyles(FlatBtnStyle, FlatPillStyle);

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);
	const FSlateFontInfo FontSec  = FCoreStyle::GetDefaultFontStyle("Bold", 7);

	auto MakePresetBtn = [&](const FString& Txt, ETalonKamikazeScenarioPreset Preset) -> TSharedRef<SWidget>
	{
		return TalonOsdStyle::MakeDrawerButton(
			&FlatBtnStyle,
			FText::FromString(Txt),
			FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnSelectPresetClicked, Preset),
			TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetPresetBtnColor, Preset));
	};

	// Top-Left Status Pill
	TSharedRef<SWidget> StatusPill = TalonOsdStyle::MakeOsdPill(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonKamikazeHudPanel::GetStatusPillText)
			.Font(FontPill)
			.ColorAndOpacity(this, &STalonKamikazeHudPanel::GetStatusPillColor)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 8, 0)
		[
			TalonOsdStyle::MakeVertSep()
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonKamikazeHudPanel::GetSourceTagText)
			.Font(FontSec)
			.ColorAndOpacity(this, &STalonKamikazeHudPanel::GetSourceTagColor)
		],
		TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetStatusPillColor));

	// Top-Center Camera + Tools + Hide
	TSharedRef<SWidget> TopCenterBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(
				&FlatPillStyle,
				TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetCameraPillText),
				TalonOsdStyle::TextPrimary,
				FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnCycleCameraClicked),
				TalonOsdStyle::Accent, true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(
				&FlatPillStyle,
				FText::FromString(TEXT("TAB \u00B7 TOOLS")),
				TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetToolsPillTextColor),
				FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleToolsClicked),
				FSlateColor(FLinearColor::Transparent), false,
				TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetToolsPillBgColor))
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			TalonOsdStyle::MakeOsdPillButton(
				&FlatPillStyle,
				FText::FromString(TEXT("H")),
				TalonOsdStyle::TextMuted,
				FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleHudClicked))
		];

	// Top-Right Clock (external cameras only)
	TSharedRef<SWidget> ExternalClock = SNew(SBox)
		.Visibility(this, &STalonKamikazeHudPanel::GetExternalClockVisibility)
		[
			TalonOsdStyle::MakeOsdPill(
				SNew(STextBlock)
				.Text(this, &STalonKamikazeHudPanel::GetServerClockText)
				.Font(FontPill)
				.ColorAndOpacity(TalonOsdStyle::TextPrimary),
				TalonOsdStyle::Hairline)
		];

	// Bottom-Center: Ultra-Slim Single-Line Broadcast Telemetry Strip
	TSharedRef<SWidget> BottomStrip = TalonOsdStyle::WrapBottomStrip(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("IAS"), TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetIasText))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("ALT"), TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetAltText))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("PITCH"), TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetPitchText))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("NZ"),
				TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetNzText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetNzColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("RNG"), TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetRangeText), TalonOsdStyle::Cyan)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("QR"),
				TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetQrStatusText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetQrStatusColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("DIVE"),
				TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetScoreOrGateText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetScoreOrGateColor))
		]);

	// Collapsible Right Tools Drawer (Hidden by default; opened with TAB or TOOLS pill)
	TSharedRef<SWidget> ToolsDrawer = SNew(SBox)
		.Visibility(this, &STalonKamikazeHudPanel::GetToolsDrawerVisibility)
		[
			TalonOsdStyle::WrapToolsDrawer(TEXT("KAMIKAZE TOOLS"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("DIVE PROFILE (100m / 30m / 20m)"))).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonOsdStyle::Hairline).Padding(FMargin(1.0f))
					[
						SNew(SBox).HeightOverride(78.0f)
						[
							SNew(STalonKamikazeDiveProfile).Manager(Manager)
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("SCENARIOS (1-5)"))).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePresetBtn(TEXT("1 \u00B7 Standard Dive (45\u00B0 Walls)"), ETalonKamikazeScenarioPreset::StandardDive) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePresetBtn(TEXT("2 \u00B7 Open Runway QR"), ETalonKamikazeScenarioPreset::OpenRunway) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePresetBtn(TEXT("3 \u00B7 Crosswind 4 m/s"), ETalonKamikazeScenarioPreset::Crosswind4) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePresetBtn(TEXT("4 \u00B7 HSS + Kamikaze"), ETalonKamikazeScenarioPreset::HssApproach) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)[ MakePresetBtn(TEXT("5 \u00B7 Low-Alt Abort"), ETalonKamikazeScenarioPreset::LowAltAbort) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.3f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetJsbsimBtnText),
							FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleJsbsimClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetJsbsimBtnColor))
					]
					+ SHorizontalBox::Slot().FillWidth(0.7f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							FText::FromString(TEXT("Reset (R)")),
							FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnResetClicked),
							TalonOsdStyle::BtnIdle)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetDetectorModeBtnText),
						FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleDetectorModeClicked),
						TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetDetectorModeBtnColor))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetWallsBtnText),
							FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleWallsClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShow45DegWalls); }))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetReticleBtnText),
							FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleReticleClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShowReticleOverlay); }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetGtBtnText),
							FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleGtClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShowGroundTruthCompare); }))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetTrailsBtnText),
							FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleTrailsClicked),
							TAttribute<FSlateColor>::CreateLambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShowFlightTrails); }))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						FText::FromString(TEXT("Capture 4K + QR Label")),
						FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnCapture4KClicked),
						TalonOsdStyle::BtnIdle)
				],
				238.0f, &FlatBtnStyle, FOnClicked::CreateSP(this, &STalonKamikazeHudPanel::OnToggleToolsClicked))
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

FText STalonKamikazeHudPanel::GetStatusPillText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("KAMIKAZE"));
	return FText::FromString(FString::Printf(TEXT("KAMIKAZE \u00B7 %s"), *Manager->GetLatestSnapshot().FsmState));
}

FSlateColor STalonKamikazeHudPanel::GetStatusPillColor() const
{
	if (!Manager.IsValid()) return TalonOsdStyle::TextMuted;
	const FString S = Manager->GetLatestSnapshot().FsmState;
	if (S.Contains(TEXT("QR")) || S == TEXT("COMPLETE")) return TalonOsdStyle::Green;
	if (S.Contains(TEXT("ABORT"))) return TalonOsdStyle::AlertRed;
	if (S.Contains(TEXT("DIV"))) return TalonOsdStyle::Accent;
	if (S.Contains(TEXT("PULL"))) return TalonOsdStyle::Amber;
	return TalonOsdStyle::Cyan;
}

FText STalonKamikazeHudPanel::GetSourceTagText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	return FText::FromString(Manager->GetLatestSnapshot().bJsbsimConnected ? TEXT("6-DoF") : TEXT("PREVIEW"));
}

FSlateColor STalonKamikazeHudPanel::GetSourceTagColor() const
{
	if (!Manager.IsValid()) return TalonOsdStyle::TextDim;
	return Manager->GetLatestSnapshot().bJsbsimConnected ? TalonOsdStyle::Green : TalonOsdStyle::TextMuted;
}

FText STalonKamikazeHudPanel::GetCameraPillText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("C \u00B7 CAM"));
	switch (Manager->GetCameraMode())
	{
	case ETalonKamikazeCameraMode::NoseIMX477:   return FText::FromString(TEXT("C \u00B7 IMX477"));
	case ETalonKamikazeCameraMode::ChaseCam:     return FText::FromString(TEXT("C \u00B7 CHASE"));
	case ETalonKamikazeCameraMode::DiveTactical: return FText::FromString(TEXT("C \u00B7 TACTICAL"));
	default:                                     return FText::FromString(TEXT("C \u00B7 GROUND"));
	}
}

FSlateColor STalonKamikazeHudPanel::GetToolsPillBgColor() const
{
	return (Manager.IsValid() && Manager->IsToolsDrawerVisible()) ? TalonOsdStyle::BtnActive : TalonOsdStyle::BarBg;
}

FSlateColor STalonKamikazeHudPanel::GetToolsPillTextColor() const
{
	return (Manager.IsValid() && Manager->IsToolsDrawerVisible()) ? TalonOsdStyle::TextPrimary : TalonOsdStyle::TextMuted;
}

EVisibility STalonKamikazeHudPanel::GetExternalClockVisibility() const
{
	if (!Manager.IsValid()) return EVisibility::Collapsed;
	const bool bReticleShowsClock = Manager->bShowReticleOverlay && (Manager->GetCameraMode() == ETalonKamikazeCameraMode::NoseIMX477);
	return bReticleShowsClock ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
}

FText STalonKamikazeHudPanel::GetServerClockText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("00:00:00.000"));
	const FString& C = Manager->GetLatestSnapshot().ServerClockStr;
	return FText::FromString(C.IsEmpty() ? TEXT("00:00:00.000") : C);
}

EVisibility STalonKamikazeHudPanel::GetToolsDrawerVisibility() const
{
	return (Manager.IsValid() && Manager->IsToolsDrawerVisible()) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

FText STalonKamikazeHudPanel::GetIasText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.0f km/h"), Manager->GetLatestSnapshot().OwnSpeedMps * 3.6f));
}

FText STalonKamikazeHudPanel::GetAltText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.0f m"), Manager->GetLatestSnapshot().OwnPosNedM.Z));
}

FText STalonKamikazeHudPanel::GetPitchText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%+.0f\u00B0"), Manager->GetLatestSnapshot().OwnRotDeg.Pitch));
}

FText STalonKamikazeHudPanel::GetNzText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.2fg"), Manager->GetLatestSnapshot().NzG));
}

FSlateColor STalonKamikazeHudPanel::GetNzColor() const
{
	if (!Manager.IsValid()) return TalonOsdStyle::TextPrimary;
	const float Nz = Manager->GetLatestSnapshot().NzG;
	if (Nz >= 2.6f) return TalonOsdStyle::AlertRed;
	if (Nz >= 2.0f) return TalonOsdStyle::Amber;
	return TalonOsdStyle::TextPrimary;
}

FText STalonKamikazeHudPanel::GetRangeText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("%.0fm \u00B7 %.0f\u00B0"), S.SlantRangeM, S.ElevationDeg));
}

FText STalonKamikazeHudPanel::GetQrStatusText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (!S.ConfirmedQrText.IsEmpty()) return FText::FromString(FString::Printf(TEXT("%s (%d)"), *S.ConfirmedQrText, S.ValidReads));
	if (S.bDetDecoded) return FText::FromString(FString::Printf(TEXT("%s (%d)"), *S.DetQrText, S.ValidReads));
	return FText::FromString(S.bDetDetected ? TEXT("TRACK") : TEXT("SEARCH"));
}

FSlateColor STalonKamikazeHudPanel::GetQrStatusColor() const
{
	if (!Manager.IsValid()) return TalonOsdStyle::TextMuted;
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (!S.ConfirmedQrText.IsEmpty() || S.bDetDecoded) return TalonOsdStyle::Green;
	if (S.bDetDetected) return TalonOsdStyle::Cyan;
	return TalonOsdStyle::Amber;
}

FText STalonKamikazeHudPanel::GetScoreOrGateText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("--"));
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (S.bJudgeValid) return FText::FromString(FString::Printf(TEXT("+%.0f PTS"), S.JudgeScore));
	if (S.DiveStartAltM > 1.0f) return FText::FromString(FString::Printf(TEXT("START %.0fm"), S.DiveStartAltM));
	return FText::FromString(TEXT("ARMED >=100m"));
}

FSlateColor STalonKamikazeHudPanel::GetScoreOrGateColor() const
{
	if (!Manager.IsValid()) return TalonOsdStyle::TextMuted;
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (S.bJudgeValid) return TalonOsdStyle::Green;
	if (S.DiveStartAltM > 1.0f) return (S.DiveStartAltM >= 100.0f) ? TalonOsdStyle::Green : TalonOsdStyle::AlertRed;
	return TalonOsdStyle::TextMuted;
}

FText STalonKamikazeHudPanel::GetJsbsimBtnText() const
{
	return (Manager.IsValid() && Manager->IsLiveJsbsimProcessRunning())
		? FText::FromString(TEXT("Stop JSBSim 6-DoF"))
		: FText::FromString(TEXT("Start JSBSim 6-DoF"));
}

FSlateColor STalonKamikazeHudPanel::GetJsbsimBtnColor() const
{
	return (Manager.IsValid() && Manager->IsLiveJsbsimProcessRunning())
		? TalonOsdStyle::BtnGreen : TalonOsdStyle::BtnActive;
}

FText STalonKamikazeHudPanel::GetDetectorModeBtnText() const
{
	if (Manager.IsValid() && Manager->IsExternalQrDetectorMode())
	{
		return FText::FromString(FString::Printf(TEXT("Detector: EXT AI (UDP %d)"), Manager->GetExternalQrDetPort()));
	}
	return FText::FromString(TEXT("Detector: Built-in QR"));
}

FSlateColor STalonKamikazeHudPanel::GetDetectorModeBtnColor() const
{
	return (Manager.IsValid() && Manager->IsExternalQrDetectorMode())
		? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FSlateColor STalonKamikazeHudPanel::GetPresetBtnColor(ETalonKamikazeScenarioPreset Preset) const
{
	return (Manager.IsValid() && Manager->GetScenarioPreset() == Preset)
		? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FSlateColor STalonKamikazeHudPanel::GetToggleColor(bool bOn) const
{
	return bOn ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonKamikazeHudPanel::GetWallsBtnText() const   { return FText::FromString((Manager.IsValid() && Manager->bShow45DegWalls) ? TEXT("45\u00B0 Walls: ON") : TEXT("45\u00B0 Walls: OFF")); }
FText STalonKamikazeHudPanel::GetReticleBtnText() const { return FText::FromString((Manager.IsValid() && Manager->bShowReticleOverlay) ? TEXT("Reticle: ON") : TEXT("Reticle: OFF")); }
FText STalonKamikazeHudPanel::GetGtBtnText() const      { return FText::FromString((Manager.IsValid() && Manager->bShowGroundTruthCompare) ? TEXT("GT Box: ON") : TEXT("GT Box: OFF")); }
FText STalonKamikazeHudPanel::GetTrailsBtnText() const  { return FText::FromString((Manager.IsValid() && Manager->bShowFlightTrails) ? TEXT("Trails: ON") : TEXT("Trails: OFF")); }

FReply STalonKamikazeHudPanel::OnCycleCameraClicked() { if (Manager.IsValid()) Manager->ToggleCameraView(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleToolsClicked() { if (Manager.IsValid()) Manager->ToggleToolsDrawer(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleHudClicked()   { if (Manager.IsValid()) Manager->ToggleHudVisibility(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleJsbsimClicked(){ if (Manager.IsValid()) Manager->ToggleLiveJsbsimProcess(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleDetectorModeClicked(){ if (Manager.IsValid()) Manager->ToggleDetectorSourceMode(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnSelectPresetClicked(ETalonKamikazeScenarioPreset Preset) { if (Manager.IsValid()) Manager->SelectScenarioPreset(Preset); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleWallsClicked()  { if (Manager.IsValid()) Manager->Toggle45DegWalls(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleReticleClicked(){ if (Manager.IsValid()) Manager->ToggleReticleOverlay(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleGtClicked()     { if (Manager.IsValid()) Manager->ToggleGroundTruthCompare(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleTrailsClicked() { if (Manager.IsValid()) Manager->ToggleFlightTrails(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnCapture4KClicked()    { if (Manager.IsValid()) Manager->Capture4KRawAndQrLabel(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnResetClicked()        { if (Manager.IsValid()) Manager->ResetMission(); return FReply::Handled(); }
