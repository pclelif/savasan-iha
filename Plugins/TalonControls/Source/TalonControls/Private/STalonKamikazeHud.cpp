#include "STalonKamikazeHud.h"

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

namespace TalonKmkColors
{
	static const FLinearColor PanelBg(0.05f, 0.06f, 0.09f, 0.56f);
	static const FLinearColor PillBg(0.06f, 0.08f, 0.11f, 0.62f);
	static const FLinearColor WellBg(0.02f, 0.03f, 0.05f, 0.48f);
	static const FLinearColor Hairline(1.0f, 1.0f, 1.0f, 0.16f);
	static const FLinearColor TextPrimary(0.96f, 0.98f, 1.00f, 0.99f);
	static const FLinearColor TextMuted(0.76f, 0.82f, 0.88f, 0.94f);
	static const FLinearColor TextSubtle(0.62f, 0.69f, 0.77f, 0.90f);

	static const FLinearColor Orange   = FLinearColor::FromSRGBColor(FColor(0xF2, 0x6A, 0x1B, 0xFF));
	static const FLinearColor Amber    = FLinearColor::FromSRGBColor(FColor(0xFF, 0xC8, 0x3D, 0xFF));
	static const FLinearColor Cyan     = FLinearColor::FromSRGBColor(FColor(0x52, 0xC4, 0xFF, 0xFF));
	static const FLinearColor Green    = FLinearColor::FromSRGBColor(FColor(0x2E, 0xCC, 0x71, 0xFF));
	static const FLinearColor LockRed  = FLinearColor::FromSRGBColor(FColor(0xFF, 0x00, 0x00, 0xFF)); // Exact Sartname #FF0000
	static const FLinearColor AlertRed = FLinearColor::FromSRGBColor(FColor(0xFF, 0x4D, 0x4F, 0xFF));

	static const FLinearColor BtnGlass(0.11f, 0.14f, 0.20f, 0.70f);
	static const FLinearColor BtnActive(0.95f, 0.42f, 0.11f, 0.88f);
	static const FLinearColor BtnGreen(0.14f, 0.56f, 0.34f, 0.84f);
}

// ============================================================================
// STalonKamikazeReticleOverlay (IMX477 Nose Cam AV + QR Quad + Status Banner)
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

	auto DrawCorners = [&](float L, float T, float R, float B, float Thick, const FLinearColor& Col, int32 Lyr)
	{
		const float Arm = FMath::Clamp(FMath::Min(R - L, B - T) * 0.30f, 6.0f, 16.0f);
		DrawRect(L, T, Arm, Thick, Col, Lyr);             DrawRect(L, T, Thick, Arm, Col, Lyr);
		DrawRect(R - Arm, T, Arm, Thick, Col, Lyr);       DrawRect(R - Thick, T, Thick, Arm, Col, Lyr);
		DrawRect(L, B - Thick, Arm, Thick, Col, Lyr);     DrawRect(L, B - Arm, Thick, Arm, Col, Lyr);
		DrawRect(R - Arm, B - Thick, Arm, Thick, Col, Lyr); DrawRect(R - Thick, B - Arm, Thick, Arm, Col, Lyr);
	};

	// 1. AV Hit Zone ([25%..75%] x [10%..90%]) per TEKNOFEST 2026 Sartname Sekil 4
	const float AvL = VW * 0.25f, AvT = VH * 0.10f, AvW = VW * 0.50f, AvH = VH * 0.80f;
	const bool bDiving = Snap.FsmState.Contains(TEXT("DIV")) || Snap.FsmState.Contains(TEXT("QR"));
	const FLinearColor AvCol = Snap.bDetDecoded
		? FLinearColor(TalonKmkColors::Green.R, TalonKmkColors::Green.G, TalonKmkColors::Green.B, 0.90f)
		: (bDiving
			? FLinearColor(TalonKmkColors::Orange.R, TalonKmkColors::Orange.G, TalonKmkColors::Orange.B, 0.88f)
			: FLinearColor(TalonKmkColors::Orange.R, TalonKmkColors::Orange.G, TalonKmkColors::Orange.B, 0.52f));
	DrawOutline(AvL, AvT, AvW, AvH, 2.0f, AvCol, LayerId);

	// Center crosshair
	const float MidX = VW * 0.5f, MidY = VH * 0.5f;
	const FLinearColor TickCol(1.0f, 1.0f, 1.0f, 0.34f);
	DrawRect(MidX - 7.0f, MidY - 0.5f, 14.0f, 1.0f, TickCol, LayerId);
	DrawRect(MidX - 0.5f, MidY - 7.0f, 1.0f, 14.0f, TickCol, LayerId);

	// 2. Top-Right Server Clock (HH:MM:SS.mmm, Sartname 6.1.1 & 6.2)
	{
		const FString ClockText = Snap.ServerClockStr.IsEmpty() ? TEXT("14:30:00.000") : Snap.ServerClockStr;
		const FSlateFontInfo ClockFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);
		const FVector2D ClockSz = FontMeasure->Measure(ClockText, ClockFont);
		const float PadX = 9.0f, PadY = 4.5f;
		const float BoxW = static_cast<float>(ClockSz.X) + PadX * 2.0f;
		const float BoxH = static_cast<float>(ClockSz.Y) + PadY * 2.0f;
		const float BoxX = VW - BoxW - 14.0f;
		const float BoxY = 14.0f;
		DrawRect(BoxX, BoxY, BoxW, BoxH, TalonKmkColors::PillBg, LayerId + 1);
		DrawOutline(BoxX, BoxY, BoxW, BoxH, 1.0f, TalonKmkColors::Hairline, LayerId + 1);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2f(ClockSz), FSlateLayoutTransform(FVector2f(BoxX + PadX, BoxY + PadY))),
			ClockText, ClockFont, ESlateDrawEffect::None, TalonKmkColors::TextPrimary);
	}

	// 3. Bottom-Center Compact Turkish Mission Status Pill (cleanly below AV zone, proper UTF-8 Turkish)
	{
		const bool bHasDecode = Snap.bDetDecoded || !Snap.ConfirmedQrText.IsEmpty();
		const FString DecTxt = !Snap.DetQrText.IsEmpty() ? Snap.DetQrText : Snap.ConfirmedQrText;

		const FString PartMode = TEXT("G\u00F6rev Modu: Kamikaze");
		const FString PartSep = TEXT("   \u2022   ");
		const FString PartStatus = bHasDecode
			? FString::Printf(TEXT("QR Tespit Edildi: %s"), *DecTxt)
			: (Snap.bDetDetected ? TEXT("QR G\u00F6rsel Takip") : TEXT("QR Hedef Aran\u0131yor"));
		const FString PartCount = FString::Printf(TEXT("Ba\u015Far\u0131l\u0131 Tespit: %d"), Snap.ValidReads);

		const FSlateFontInfo FontS = FCoreStyle::GetDefaultFontStyle("Bold", 10);
		const FVector2D SMode = FontMeasure->Measure(PartMode, FontS);
		const FVector2D SSep  = FontMeasure->Measure(PartSep, FontS);
		const FVector2D SStat = FontMeasure->Measure(PartStatus, FontS);
		const FVector2D SCnt  = FontMeasure->Measure(PartCount, FontS);

		const float PadX = 14.0f, PadY = 6.0f;
		const float TotalTextW = static_cast<float>(SMode.X + SSep.X + SStat.X + SSep.X + SCnt.X);
		const float TextH = static_cast<float>(FMath::Max(FMath::Max(SMode.Y, SStat.Y), SCnt.Y));
		const float BoxW = TotalTextW + PadX * 2.0f;
		const float BoxH = TextH + PadY * 2.0f;
		const float BoxX = (VW - BoxW) * 0.5f;
		const float BoxY = VH - BoxH - 12.0f;  // Cleanly inside bottom margin below AV (0.90*VH)

		const FLinearColor NeutralPillBg(0.05f, 0.05f, 0.06f, 0.68f);
		const FLinearColor NeutralLabel(0.82f, 0.82f, 0.82f, 0.94f);
		const FLinearColor BorderCol = bHasDecode
			? FLinearColor(TalonKmkColors::Green.R, TalonKmkColors::Green.G, TalonKmkColors::Green.B, 0.78f)
			: (Snap.bDetDetected
				? FLinearColor(TalonKmkColors::Amber.R, TalonKmkColors::Amber.G, TalonKmkColors::Amber.B, 0.65f)
				: TalonKmkColors::Hairline);

		DrawRect(BoxX, BoxY, BoxW, BoxH, NeutralPillBg, LayerId + 1);
		DrawOutline(BoxX, BoxY, BoxW, BoxH, 1.0f, BorderCol, LayerId + 1);

		float CurX = BoxX + PadX;
		const float Ty = BoxY + PadY;
		auto DrawSeg = [&](const FString& Str, const FVector2D& Sz, const FLinearColor& Col)
		{
			FSlateDrawElement::MakeText(
				OutDrawElements, LayerId + 2,
				AllottedGeometry.ToPaintGeometry(FVector2f(Sz), FSlateLayoutTransform(FVector2f(CurX, Ty))),
				Str, FontS, ESlateDrawEffect::None, Col);
			CurX += static_cast<float>(Sz.X);
		};

		DrawSeg(PartMode, SMode, NeutralLabel);
		DrawSeg(PartSep, SSep, FLinearColor(1.0f, 1.0f, 1.0f, 0.28f));
		DrawSeg(PartStatus, SStat, bHasDecode ? TalonKmkColors::Green : (Snap.bDetDetected ? TalonKmkColors::Amber : FLinearColor::White));
		DrawSeg(PartSep, SSep, FLinearColor(1.0f, 1.0f, 1.0f, 0.28f));
		DrawSeg(PartCount, SCnt, bHasDecode ? TalonKmkColors::Green : TalonKmkColors::Amber);
	}

	// 4. Detected QR Bounding Box (#FF0000 red when decoded inside AV per Sartname Sekil 4; cyan while tracking)
	if (Snap.bDetDetected && Snap.DetBboxUv.Z > Snap.DetBboxUv.X && Snap.DetBboxUv.W > Snap.DetBboxUv.Y)
	{
		const float L = Snap.DetBboxUv.X * VW;
		const float T = Snap.DetBboxUv.Y * VH;
		const float R = Snap.DetBboxUv.Z * VW;
		const float B = Snap.DetBboxUv.W * VH;
		const FLinearColor BoxCol = (Snap.bDetDecoded && Snap.bDetFullAv)
			? TalonKmkColors::LockRed
			: (Snap.bDetDecoded ? TalonKmkColors::Green : TalonKmkColors::Cyan);
		DrawOutline(L, T, FMath::Max(6.0f, R - L), FMath::Max(6.0f, B - T), 2.5f, BoxCol, LayerId + 3);

		const FString LabelTag = Snap.bDetDecoded
			? FString::Printf(TEXT("QR: %s"), *Snap.DetQrText)
			: TEXT("QR TRACK");
		const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 9);
		const FVector2D TagSz = FontMeasure->Measure(LabelTag, TagFont);
		const float Ty = FMath::Max(4.0f, T - static_cast<float>(TagSz.Y) - 6.0f);
		DrawRect(L, Ty, static_cast<float>(TagSz.X) + 8.0f, static_cast<float>(TagSz.Y) + 4.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.72f), LayerId + 3);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 4,
			AllottedGeometry.ToPaintGeometry(FVector2f(TagSz), FSlateLayoutTransform(FVector2f(L + 4.0f, Ty + 2.0f))),
			LabelTag, TagFont, ESlateDrawEffect::None, BoxCol);
	}

	// 5. Optional Ground-Truth QR corner brackets (G key) for honest vision vs GT verification
	if (Mgr->bShowGroundTruthCompare && Snap.bGtInFrame && Snap.GtBboxUv.Z > Snap.GtBboxUv.X && Snap.GtBboxUv.W > Snap.GtBboxUv.Y)
	{
		const float L = Snap.GtBboxUv.X * VW;
		const float T = Snap.GtBboxUv.Y * VH;
		const float R = Snap.GtBboxUv.Z * VW;
		const float B = Snap.GtBboxUv.W * VH;
		const FLinearColor GtCol = Snap.bGtClear
			? FLinearColor(0.25f, 0.95f, 0.55f, 0.85f)
			: FLinearColor(1.0f, 0.65f, 0.20f, 0.55f);
		DrawCorners(L - 3.0f, T - 3.0f, R + 3.0f, B + 3.0f, 1.8f, GtCol, LayerId + 2);
	}

	return LayerId + 5;
}

// ============================================================================
// STalonKamikazeDiveProfile (Compact 2D Elevation Profile inside Left Card)
// ============================================================================

void STalonKamikazeDiveProfile::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

FVector2D STalonKamikazeDiveProfile::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(268.0, 96.0);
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
	if (W < 60.0f || H < 40.0f) return LayerId;

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FTalonKamikazeSnapshot Snap = Mgr->GetLatestSnapshot();

	// Background well
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform()),
		WhiteBrush, ESlateDrawEffect::None, TalonKmkColors::WellBg);

	// Coordinate mapping: North [-180 .. 520] m -> X [8 .. W-8], Alt [0 .. 140] m -> Y [H-8 .. 8]
	auto MapPt = [&](float NorthM, float AltM) -> FVector2f
	{
		const float U = FMath::Clamp((NorthM + 180.0f) / 700.0f, 0.0f, 1.0f);
		const float V = FMath::Clamp(AltM / 140.0f, 0.0f, 1.0f);
		return FVector2f(8.0f + U * (W - 16.0f), (H - 8.0f) - V * (H - 16.0f));
	};

	auto DrawHLine = [&](float AltM, const FLinearColor& Col)
	{
		const FVector2f A = MapPt(-180.0f, AltM);
		const FVector2f B = MapPt(520.0f, AltM);
		TArray<FVector2f> L = { A, B };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), L, ESlateDrawEffect::None, Col, true, 1.0f);
	};

	// 100 m min dive start line (gold), 30 m pull-up (amber), 20 m floor (red)
	DrawHLine(100.0f, FLinearColor(1.0f, 0.84f, 0.25f, 0.48f));
	DrawHLine(30.0f,  FLinearColor(1.0f, 0.62f, 0.15f, 0.42f));
	DrawHLine(20.0f,  FLinearColor(1.0f, 0.30f, 0.30f, 0.48f));

	// QR target marker on ground
	const FVector2f QrPt = MapPt(Snap.QrNorthM, 0.0f);
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId + 2,
		AllottedGeometry.ToPaintGeometry(FVector2f(8.0f, 5.0f), FSlateLayoutTransform(FVector2f(QrPt.X - 4.0f, QrPt.Y - 4.0f))),
		WhiteBrush, ESlateDrawEffect::None, FLinearColor::White);

	// 45° dive cone hint from QR target
	if (Snap.bWallsEnabled)
	{
		TArray<FVector2f> ConeL = { QrPt, MapPt(Snap.QrNorthM - 105.0f, 105.0f) };
		TArray<FVector2f> ConeR = { QrPt, MapPt(Snap.QrNorthM + 105.0f, 105.0f) };
		const FLinearColor ConeCol(1.0f, 0.65f, 0.20f, 0.26f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), ConeL, ESlateDrawEffect::None, ConeCol, true, 1.0f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), ConeR, ESlateDrawEffect::None, ConeCol, true, 1.0f);
	}

	// Flight elevation trail
	const TArray<FVector>& Trail = Mgr->GetTrailNedPtsM();
	if (Trail.Num() >= 2)
	{
		TArray<FVector2f> Pts;
		Pts.Reserve(Trail.Num());
		for (const FVector& P : Trail)
		{
			Pts.Add(MapPt(static_cast<float>(P.X), static_cast<float>(P.Z)));
		}
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, TalonKmkColors::Cyan, true, 1.8f);
	}

	// Current aircraft dot
	const FVector2f AcPt = MapPt(static_cast<float>(Snap.OwnPosNedM.X), static_cast<float>(Snap.OwnPosNedM.Z));
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId + 3,
		AllottedGeometry.ToPaintGeometry(FVector2f(6.0f, 6.0f), FSlateLayoutTransform(FVector2f(AcPt.X - 3.0f, AcPt.Y - 3.0f))),
		WhiteBrush, ESlateDrawEffect::None, TalonKmkColors::Orange);

	return LayerId + 4;
}

// ============================================================================
// STalonKamikazeHudPanel (Sleek Dark-Glass Mission HUD)
// ============================================================================

void STalonKamikazeHudPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::SelfHitTestInvisible);

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	FlatBtnStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
	FlatBtnStyle.SetNormal(*WhiteBrush);
	FlatBtnStyle.SetHovered(*WhiteBrush);
	FlatBtnStyle.SetPressed(*WhiteBrush);
	FlatBtnStyle.Normal.TintColor = TalonKmkColors::BtnGlass;
	FlatBtnStyle.Hovered.TintColor = FLinearColor(0.20f, 0.25f, 0.34f, 0.86f);
	FlatBtnStyle.Pressed.TintColor = FLinearColor(0.08f, 0.10f, 0.14f, 0.90f);
	FlatBtnStyle.NormalPadding = FMargin(8.0f, 4.5f);
	FlatBtnStyle.PressedPadding = FMargin(8.0f, 5.5f, 8.0f, 3.5f);

	FlatPillStyle = FlatBtnStyle;
	FlatPillStyle.Normal.TintColor = TalonKmkColors::PillBg;
	FlatPillStyle.NormalPadding = FMargin(10.0f, 4.5f);

	const FSlateFontInfo FontLabel = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FSlateFontInfo FontVal   = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo FontSub   = FCoreStyle::GetDefaultFontStyle("Regular", 8);
	const FSlateFontInfo FontBtn   = FCoreStyle::GetDefaultFontStyle("Bold", 9);

	auto MakeMetricCell = [&](const FString& Label,
	                          TAttribute<FText> BigTxt,
	                          TAttribute<FText> SubTxt,
	                          TAttribute<FSlateColor> BigCol) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(TalonKmkColors::WellBg)
			.Padding(FMargin(8.0f, 6.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(FText::FromString(Label)).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextSubtle)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
				[
					SNew(STextBlock).Text(BigTxt).Font(FontVal).ColorAndOpacity(BigCol)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)
				[
					SNew(STextBlock).Text(SubTxt).Font(FontSub).ColorAndOpacity(TalonKmkColors::TextMuted)
				]
			];
	};

	auto MakePresetBtn = [&](const FString& Txt, ETalonKamikazeScenarioPreset Preset) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(&FlatBtnStyle)
			.ButtonColorAndOpacity_Lambda([this, Preset]() { return GetPresetBtnColor(Preset); })
			.OnClicked_Lambda([this, Preset]() { return OnSelectPresetClicked(Preset); })
			[
				SNew(STextBlock).Text(FText::FromString(Txt)).Font(FontBtn).ColorAndOpacity(TalonKmkColors::TextPrimary)
			];
	};

	ChildSlot
	[
		SNew(SOverlay)

		// Top Bar: Camera Pill + FSM Pill + Hide HUD
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0, 12, 0, 0))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton).ButtonStyle(&FlatPillStyle).OnClicked(this, &STalonKamikazeHudPanel::OnCycleCameraClicked)
				[
					SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetCameraPillText).Font(FontBtn).ColorAndOpacity(TalonKmkColors::TextPrimary)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonKmkColors::PillBg).Padding(FMargin(10.0f, 4.5f))
				[
					SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetFsmPillText).Font(FontBtn).ColorAndOpacity(this, &STalonKamikazeHudPanel::GetFsmPillColor)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).ButtonStyle(&FlatPillStyle).OnClicked(this, &STalonKamikazeHudPanel::OnToggleHudClicked)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("HUD (H)"))).Font(FontBtn).ColorAndOpacity(TalonKmkColors::TextMuted)
				]
			]
		]

		// Left Glass Card: Ownship + 2x2 Kamikaze Metrics + Live 2D Dive Profile
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(14, 14, 0, 0))
		[
			SNew(SBox).WidthOverride(290.0f)
			[
				SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonKmkColors::PanelBg).Padding(FMargin(11.0f, 9.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("KAMIKAZE QR MISSION"))).Font(FontBtn).ColorAndOpacity(TalonKmkColors::TextPrimary)
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetHeaderBadgeText).Font(FontLabel).ColorAndOpacity(this, &STalonKamikazeHudPanel::GetHeaderBadgeColor)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 6)
					[
						SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonKmkColors::WellBg).Padding(FMargin(8.0f, 6.0f))
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetOwnshipBigText).Font(FontVal).ColorAndOpacity(TalonKmkColors::TextPrimary)
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
							[
								SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetOwnshipSubText).Font(FontSub).ColorAndOpacity(TalonKmkColors::TextMuted)
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
						[
							MakeMetricCell(
								TEXT("DIVE START (>=100m)"),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetDiveGateBigText),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetDiveGateSubText),
								TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetDiveGateColor))
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							MakeMetricCell(
								TEXT("QR PIXEL DECODE"),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetQrBigText),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetQrSubText),
								TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetQrColor))
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
						[
							MakeMetricCell(
								TEXT("RANGE & ELEVATION"),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetGeometryBigText),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetGeometrySubText),
								FSlateColor(TalonKmkColors::Cyan))
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							MakeMetricCell(
								TEXT("JUDGE & G-LOAD"),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetJudgeBigText),
								TAttribute<FText>::CreateSP(this, &STalonKamikazeHudPanel::GetJudgeSubText),
								TAttribute<FSlateColor>::CreateSP(this, &STalonKamikazeHudPanel::GetJudgeColor))
						]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("DIVE ELEVATION PROFILE (100m / 30m / 20m)"))).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextSubtle)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
					[
						SNew(STalonKamikazeDiveProfile).Manager(Manager)
					]
				]
			]
		]

		// Right Glass Card: Scenarios & Controls
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, 56, 14, 0))
		[
			SNew(SBox).WidthOverride(228.0f)
			[
				SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonKmkColors::PanelBg).Padding(FMargin(10.0f, 9.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("SCENARIO PRESETS (1-5)"))).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextSubtle)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3) [ MakePresetBtn(TEXT("1 · Standard Dive (45° Walls)"), ETalonKamikazeScenarioPreset::StandardDive) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3) [ MakePresetBtn(TEXT("2 · Open Runway QR"), ETalonKamikazeScenarioPreset::OpenRunway) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3) [ MakePresetBtn(TEXT("3 · Crosswind 4 m/s"), ETalonKamikazeScenarioPreset::Crosswind4) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3) [ MakePresetBtn(TEXT("4 · HSS + Kamikaze"), ETalonKamikazeScenarioPreset::HssApproach) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8) [ MakePresetBtn(TEXT("5 · Low-Alt Abort Safety"), ETalonKamikazeScenarioPreset::LowAltAbort) ]

					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
					[
						SNew(SButton)
						.ButtonStyle(&FlatBtnStyle)
						.ButtonColorAndOpacity(this, &STalonKamikazeHudPanel::GetJsbsimBtnColor)
						.OnClicked(this, &STalonKamikazeHudPanel::OnToggleJsbsimClicked)
						[
							SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetJsbsimBtnText).Font(FontBtn).ColorAndOpacity(TalonKmkColors::TextPrimary)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
						[
							SNew(SButton)
							.ButtonStyle(&FlatBtnStyle)
							.ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShow45DegWalls); })
							.OnClicked(this, &STalonKamikazeHudPanel::OnToggleWallsClicked)
							[
								SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetWallsBtnText).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextPrimary)
							]
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							SNew(SButton)
							.ButtonStyle(&FlatBtnStyle)
							.ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShowReticleOverlay); })
							.OnClicked(this, &STalonKamikazeHudPanel::OnToggleReticleClicked)
							[
								SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetReticleBtnText).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextPrimary)
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
						[
							SNew(SButton)
							.ButtonStyle(&FlatBtnStyle)
							.ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShowGroundTruthCompare); })
							.OnClicked(this, &STalonKamikazeHudPanel::OnToggleGtClicked)
							[
								SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetGtBtnText).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextPrimary)
							]
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f)
						[
							SNew(SButton)
							.ButtonStyle(&FlatBtnStyle)
							.ButtonColorAndOpacity_Lambda([this]() { return GetToggleColor(Manager.IsValid() && Manager->bShowFlightTrails); })
							.OnClicked(this, &STalonKamikazeHudPanel::OnToggleTrailsClicked)
							[
								SNew(STextBlock).Text(this, &STalonKamikazeHudPanel::GetTrailsBtnText).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextPrimary)
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
					[
						SNew(SButton).ButtonStyle(&FlatBtnStyle).OnClicked(this, &STalonKamikazeHudPanel::OnCapture4KClicked)
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Capture 4K Raw + QR Label"))).Font(FontLabel).ColorAndOpacity(TalonKmkColors::Cyan)
						]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SButton).ButtonStyle(&FlatBtnStyle).OnClicked(this, &STalonKamikazeHudPanel::OnResetClicked)
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Reset Mission (R)"))).Font(FontLabel).ColorAndOpacity(TalonKmkColors::TextMuted)
						]
					]
				]
			]
		]
	];
}

FText STalonKamikazeHudPanel::GetCameraPillText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("CAM (C)"));
	switch (Manager->GetCameraMode())
	{
	case ETalonKamikazeCameraMode::NoseIMX477:   return FText::FromString(TEXT("CAM: IMX477 Nose (C)"));
	case ETalonKamikazeCameraMode::ChaseCam:     return FText::FromString(TEXT("CAM: Ownship Chase (C)"));
	case ETalonKamikazeCameraMode::DiveTactical: return FText::FromString(TEXT("CAM: Dive Tactical (C)"));
	default:                                     return FText::FromString(TEXT("CAM: Target Ground (C)"));
	}
}

FText STalonKamikazeHudPanel::GetFsmPillText() const
{
	if (!Manager.IsValid()) return FText::FromString(TEXT("APPROACH"));
	return FText::FromString(FString::Printf(TEXT("FSM: %s"), *Manager->GetLatestSnapshot().FsmState));
}

FSlateColor STalonKamikazeHudPanel::GetFsmPillColor() const
{
	if (!Manager.IsValid()) return FSlateColor(TalonKmkColors::TextPrimary);
	const FString S = Manager->GetLatestSnapshot().FsmState;
	if (S.Contains(TEXT("QR")) || S == TEXT("COMPLETE")) return FSlateColor(TalonKmkColors::Green);
	if (S.Contains(TEXT("ABORT"))) return FSlateColor(TalonKmkColors::AlertRed);
	if (S.Contains(TEXT("DIV"))) return FSlateColor(TalonKmkColors::Orange);
	if (S.Contains(TEXT("PULL"))) return FSlateColor(TalonKmkColors::Amber);
	return FSlateColor(TalonKmkColors::Cyan);
}

FText STalonKamikazeHudPanel::GetHeaderBadgeText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(S.bJsbsimConnected ? TEXT("JSBSIM 6-DoF") : TEXT("KINEMATIC PREVIEW"));
}

FSlateColor STalonKamikazeHudPanel::GetHeaderBadgeColor() const
{
	if (!Manager.IsValid()) return FSlateColor(TalonKmkColors::TextMuted);
	return FSlateColor(Manager->GetLatestSnapshot().bJsbsimConnected ? TalonKmkColors::Green : TalonKmkColors::Amber);
}

FText STalonKamikazeHudPanel::GetOwnshipBigText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("ALT %.1fm  |  %.1f m/s"), S.OwnPosNedM.Z, S.OwnSpeedMps));
}

FText STalonKamikazeHudPanel::GetOwnshipSubText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Pitch %+.1f°  Roll %+.1f°  Nz %.2fg"), S.OwnRotDeg.Pitch, S.OwnRotDeg.Roll, S.NzG));
}

FText STalonKamikazeHudPanel::GetDiveGateBigText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return S.DiveStartAltM > 1.0f
		? FText::FromString(FString::Printf(TEXT("%.1f m"), S.DiveStartAltM))
		: FText::FromString(TEXT("ARMED"));
}

FText STalonKamikazeHudPanel::GetDiveGateSubText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Min %.1fm | %s"), S.MinAltM, S.bWallsEnabled ? TEXT("45° Walls") : TEXT("Open")));
}

FSlateColor STalonKamikazeHudPanel::GetDiveGateColor() const
{
	if (!Manager.IsValid()) return FSlateColor(TalonKmkColors::TextPrimary);
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (S.DiveStartAltM <= 1.0f) return FSlateColor(TalonKmkColors::Cyan);
	return FSlateColor(S.DiveStartAltM >= 100.0f ? TalonKmkColors::Green : TalonKmkColors::AlertRed);
}

FText STalonKamikazeHudPanel::GetQrBigText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (!S.ConfirmedQrText.IsEmpty()) return FText::FromString(S.ConfirmedQrText);
	if (S.bDetDecoded) return FText::FromString(S.DetQrText);
	return FText::FromString(S.bDetDetected ? TEXT("TRACKING") : TEXT("SEARCHING"));
}

FText STalonKamikazeHudPanel::GetQrSubText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("%d reads · %s"), S.ValidReads, *S.DetSource));
}

FSlateColor STalonKamikazeHudPanel::GetQrColor() const
{
	if (!Manager.IsValid()) return FSlateColor(TalonKmkColors::TextMuted);
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (!S.ConfirmedQrText.IsEmpty() || S.bDetDecoded) return FSlateColor(TalonKmkColors::Green);
	if (S.bDetDetected) return FSlateColor(TalonKmkColors::Amber);
	return FSlateColor(TalonKmkColors::TextMuted);
}

FText STalonKamikazeHudPanel::GetGeometryBigText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("%.0fm  ·  %.0f°"), S.SlantRangeM, S.ElevationDeg));
}

FText STalonKamikazeHudPanel::GetGeometrySubText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("AV:%s · 45°:%s"),
		S.bGtFullAv ? TEXT("FULL") : TEXT("OUT"),
		S.bGtClear ? TEXT("CLEAR") : TEXT("OCCL")));
}

FText STalonKamikazeHudPanel::GetJudgeBigText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (S.bJudgeValid) return FText::FromString(FString::Printf(TEXT("+%.0f PTS"), S.JudgeScore));
	if (S.bPacketSent) return FText::FromString(TEXT("PKT SENT"));
	return FText::FromString(FString::Printf(TEXT("Max %.2fg"), S.MaxNzG));
}

FText STalonKamikazeHudPanel::GetJudgeSubText() const
{
	if (!Manager.IsValid()) return FText::GetEmpty();
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Peak %.2fg · HSS %.1fs"), S.MaxNzG, S.HssViolationSec));
}

FSlateColor STalonKamikazeHudPanel::GetJudgeColor() const
{
	if (!Manager.IsValid()) return FSlateColor(TalonKmkColors::TextPrimary);
	const FTalonKamikazeSnapshot S = Manager->GetLatestSnapshot();
	if (S.bJudgeValid) return FSlateColor(TalonKmkColors::Green);
	if (S.MaxNzG >= 2.8f || S.HssViolationSec > 0.01f) return FSlateColor(TalonKmkColors::AlertRed);
	return FSlateColor(TalonKmkColors::Amber);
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
		? FSlateColor(TalonKmkColors::BtnGreen)
		: FSlateColor(TalonKmkColors::BtnActive);
}

FSlateColor STalonKamikazeHudPanel::GetPresetBtnColor(ETalonKamikazeScenarioPreset Preset) const
{
	if (Manager.IsValid() && Manager->GetScenarioPreset() == Preset)
	{
		return FSlateColor(TalonKmkColors::BtnActive);
	}
	return FSlateColor(TalonKmkColors::BtnGlass);
}

FSlateColor STalonKamikazeHudPanel::GetToggleColor(bool bOn) const
{
	return FSlateColor(bOn ? FLinearColor(0.16f, 0.42f, 0.56f, 0.84f) : TalonKmkColors::BtnGlass);
}

FText STalonKamikazeHudPanel::GetWallsBtnText() const   { return FText::FromString((Manager.IsValid() && Manager->bShow45DegWalls) ? TEXT("45° Walls: ON (W)") : TEXT("45° Walls: OFF (W)")); }
FText STalonKamikazeHudPanel::GetReticleBtnText() const { return FText::FromString((Manager.IsValid() && Manager->bShowReticleOverlay) ? TEXT("Reticle: ON (T)") : TEXT("Reticle: OFF (T)")); }
FText STalonKamikazeHudPanel::GetGtBtnText() const      { return FText::FromString((Manager.IsValid() && Manager->bShowGroundTruthCompare) ? TEXT("GT Box: ON (G)") : TEXT("GT Box: OFF (G)")); }
FText STalonKamikazeHudPanel::GetTrailsBtnText() const  { return FText::FromString((Manager.IsValid() && Manager->bShowFlightTrails) ? TEXT("Trails: ON (F)") : TEXT("Trails: OFF (F)")); }

FReply STalonKamikazeHudPanel::OnCycleCameraClicked() { if (Manager.IsValid()) Manager->ToggleCameraView(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleHudClicked()   { if (Manager.IsValid()) Manager->ToggleHudVisibility(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleJsbsimClicked(){ if (Manager.IsValid()) Manager->ToggleLiveJsbsimProcess(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnSelectPresetClicked(ETalonKamikazeScenarioPreset Preset) { if (Manager.IsValid()) Manager->SelectScenarioPreset(Preset); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleWallsClicked()  { if (Manager.IsValid()) Manager->Toggle45DegWalls(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleReticleClicked(){ if (Manager.IsValid()) Manager->ToggleReticleOverlay(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleGtClicked()     { if (Manager.IsValid()) Manager->ToggleGroundTruthCompare(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnToggleTrailsClicked() { if (Manager.IsValid()) Manager->ToggleFlightTrails(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnCapture4KClicked()    { if (Manager.IsValid()) Manager->Capture4KRawAndQrLabel(); return FReply::Handled(); }
FReply STalonKamikazeHudPanel::OnResetClicked()        { if (Manager.IsValid()) Manager->ResetMission(); return FReply::Handled(); }
