#include "STalonHssFailsafeHud.h"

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

namespace TalonHssColors
{
	static const FLinearColor PanelBg(0.05f, 0.06f, 0.09f, 0.56f);
	static const FLinearColor PillBg(0.06f, 0.08f, 0.11f, 0.58f);
	static const FLinearColor WellBg(0.02f, 0.03f, 0.05f, 0.48f);
	static const FLinearColor Hairline(1.0f, 1.0f, 1.0f, 0.16f);
	static const FLinearColor TextPrimary(0.96f, 0.98f, 1.00f, 0.99f);
	static const FLinearColor TextMuted(0.76f, 0.82f, 0.88f, 0.94f);
	static const FLinearColor TextSubtle(0.62f, 0.69f, 0.77f, 0.90f);

	static const FLinearColor Orange    = FLinearColor::FromSRGBColor(FColor(0xF2, 0x6A, 0x1B, 0xFF));
	static const FLinearColor Amber     = FLinearColor::FromSRGBColor(FColor(0xFF, 0xB3, 0x2C, 0xFF));
	static const FLinearColor Cyan      = FLinearColor::FromSRGBColor(FColor(0x52, 0xC4, 0xFF, 0xFF));
	static const FLinearColor Green     = FLinearColor::FromSRGBColor(FColor(0x2E, 0xCC, 0x71, 0xFF));
	static const FLinearColor Red       = FLinearColor::FromSRGBColor(FColor(0xFF, 0x3B, 0x3F, 0xFF));
	static const FLinearColor Purple    = FLinearColor::FromSRGBColor(FColor(0xB3, 0x88, 0xFF, 0xFF));

	static const FLinearColor BtnGlass(0.11f, 0.14f, 0.20f, 0.70f);
	static const FLinearColor BtnActive(0.95f, 0.42f, 0.11f, 0.88f);
	static const FLinearColor BtnGreen(0.14f, 0.56f, 0.34f, 0.84f);
	static const FLinearColor BtnSelect(0.20f, 0.34f, 0.52f, 0.84f);
}

// ============================================================================
// STalonHssMiniMap (2D YKI Tactical Map — Arena, HSS Circles, Home RTL, Trail)
// ============================================================================

void STalonHssMiniMap::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
}

FVector2D STalonHssMiniMap::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(264.0, 188.0);
}

int32 STalonHssMiniMap::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	const FVector2D Sz = AllottedGeometry.GetLocalSize();
	const float W = static_cast<float>(Sz.X);
	const float H = static_cast<float>(Sz.Y);
	if (W < 40.0f || H < 40.0f) return LayerId;

	const ATalonHssFailsafeManager* Mgr = Manager.Get();
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	// Dark tactical map background
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(0.0f, 0.0f))),
		WhiteBrush, ESlateDrawEffect::None, FLinearColor(0.02f, 0.03f, 0.05f, 0.78f));

	if (!Mgr) return LayerId + 1;
	const FTalonHssSnapshot Snap = Mgr->GetLatestSnapshot();

	// Map NED meters -> Mini-map pixels (East -> +X, North -> -Y, preserving square aspect!)
	const float NMin = static_cast<float>(Mgr->ArenaNorthBoundsM.X) - 40.0f;
	const float NMax = static_cast<float>(Mgr->ArenaNorthBoundsM.Y) + 40.0f;
	const float EMin = static_cast<float>(Mgr->ArenaEastBoundsM.X) - 40.0f;
	const float EMax = static_cast<float>(Mgr->ArenaEastBoundsM.Y) + 40.0f;
	const float Scale = FMath::Min((W - 14.0f) / FMath::Max(1.0f, EMax - EMin), (H - 14.0f) / FMath::Max(1.0f, NMax - NMin));
	const float MidE = (EMin + EMax) * 0.5f;
	const float MidN = (NMin + NMax) * 0.5f;

	auto ToPx = [&](float N, float E) -> FVector2f
	{
		return FVector2f(
			W * 0.5f + (E - MidE) * Scale,
			H * 0.5f - (N - MidN) * Scale);
	};

	auto DrawCirclePx = [&](float CN, float CE, float Rm, const FLinearColor& Col, float Thick, int32 Lyr)
	{
		TArray<FVector2f> Pts;
		constexpr int32 Segs = 32;
		Pts.Reserve(Segs + 1);
		for (int32 i = 0; i <= Segs; ++i)
		{
			const float A = (2.0f * PI * i) / Segs;
			Pts.Add(ToPx(CN + Rm * FMath::Cos(A), CE + Rm * FMath::Sin(A)));
		}
		FSlateDrawElement::MakeLines(OutDrawElements, Lyr, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Col, true, Thick);
	};

	// 1. Arena Bounds Box
	{
		const float AN0 = static_cast<float>(Mgr->ArenaNorthBoundsM.X);
		const float AN1 = static_cast<float>(Mgr->ArenaNorthBoundsM.Y);
		const float AE0 = static_cast<float>(Mgr->ArenaEastBoundsM.X);
		const float AE1 = static_cast<float>(Mgr->ArenaEastBoundsM.Y);
		TArray<FVector2f> ArenaPoly = { ToPx(AN0, AE0), ToPx(AN1, AE0), ToPx(AN1, AE1), ToPx(AN0, AE1), ToPx(AN0, AE0) };
		const FLinearColor Col = Snap.bInArena ? FLinearColor(TalonHssColors::Orange.R, TalonHssColors::Orange.G, TalonHssColors::Orange.B, 0.72f) : TalonHssColors::Red;
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), ArenaPoly, ESlateDrawEffect::None, Col, true, 1.4f);
	}

	// 2. Home RTL Orbit Circle + Cross
	{
		const float HN = static_cast<float>(Snap.HomeNorthEastM.X);
		const float HE = static_cast<float>(Snap.HomeNorthEastM.Y);
		DrawCirclePx(HN, HE, Snap.HomeOrbitRadiusM, FLinearColor(TalonHssColors::Green.R, TalonHssColors::Green.G, TalonHssColors::Green.B, 0.55f), 1.1f, LayerId + 1);
		const FVector2f HP = ToPx(HN, HE);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(FVector2f(4.0f, 4.0f), FSlateLayoutTransform(HP - FVector2f(2.0f, 2.0f))), WhiteBrush, ESlateDrawEffect::None, TalonHssColors::Green);
	}

	// 3. HSS Dynamic Zones (Aviation palette: muted red = active, restrained amber = pre-warn, subtle gray = inactive)
	const FSlateFontInfo ZFont = FCoreStyle::GetDefaultFontStyle("Bold", 7);
	const TSharedRef<FSlateFontMeasure> FM = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	for (const FTalonHssZoneRuntime& Z : Snap.Zones)
	{
		const bool bAct = (Z.Status == TEXT("ACTIVE"));
		const bool bPre = (Z.Status == TEXT("PRE_WARNING"));
		const FLinearColor ZCol = bAct
			? FLinearColor::FromSRGBColor(FColor(0xC6, 0x3C, 0x38, 0xEE)) // Muted aviation red
			: (bPre ? FLinearColor::FromSRGBColor(FColor(0xC8, 0x94, 0x36, 0xDD))
			        : FLinearColor::FromSRGBColor(FColor(0x82, 0x8E, 0x9B, 0x99))); // Subtle gray for inactive
		DrawCirclePx(Z.CenterNorthM, Z.CenterEastM, Z.RadiusM, ZCol, bAct ? 1.6f : 1.1f, LayerId + 2);

		// Small center '+' marker on mini-map
		const FVector2f ZP = ToPx(Z.CenterNorthM, Z.CenterEastM);
		TArray<FVector2f> CrossH = { ZP - FVector2f(3.0f, 0.0f), ZP + FVector2f(3.0f, 0.0f) };
		TArray<FVector2f> CrossV = { ZP - FVector2f(0.0f, 3.0f), ZP + FVector2f(0.0f, 3.0f) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), CrossH, ESlateDrawEffect::None, ZCol, true, 1.0f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), CrossV, ESlateDrawEffect::None, ZCol, true, 1.0f);

		const FVector2D TSz = FM->Measure(Z.ZoneId, ZFont);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(TSz.X + 2.0f, TSz.Y + 2.0f), FSlateLayoutTransform(ZP + FVector2f(-static_cast<float>(TSz.X) * 0.5f, 4.0f))),
			Z.ZoneId, ZFont, ESlateDrawEffect::None, ZCol);
	}

	// 4. Flight Trail
	const TArray<FVector2D>& Trail = Mgr->GetMiniMapTrailNedM();
	if (Trail.Num() > 1)
	{
		TArray<FVector2f> TrailPx;
		TrailPx.Reserve(Trail.Num());
		for (const FVector2D& P : Trail) TrailPx.Add(ToPx(static_cast<float>(P.X), static_cast<float>(P.Y)));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(), TrailPx, ESlateDrawEffect::None, FLinearColor(TalonHssColors::Cyan.R, TalonHssColors::Cyan.G, TalonHssColors::Cyan.B, 0.78f), true, 1.5f);
	}

	// 5. Ownship Oriented Triangle
	{
		const FVector2f Op = ToPx(static_cast<float>(Snap.OwnPosNedM.X), static_cast<float>(Snap.OwnPosNedM.Y));
		const float HdgRad = FMath::DegreesToRadians(Snap.OwnRotDeg.Yaw);
		// In mini-map screen space: North = (0, -1), East = (+1, 0)
		const FVector2f Fwd(FMath::Sin(HdgRad), -FMath::Cos(HdgRad));
		const FVector2f Right(FMath::Cos(HdgRad), FMath::Sin(HdgRad));
		TArray<FVector2f> Tri = {
			Op + Fwd * 6.5f,
			Op - Fwd * 4.5f + Right * 4.5f,
			Op - Fwd * 4.5f - Right * 4.5f,
			Op + Fwd * 6.5f
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 4, AllottedGeometry.ToPaintGeometry(), Tri, ESlateDrawEffect::None, FLinearColor::White, true, 2.0f);
	}

	// Tiny "N" indicator in top-right corner of mini-map
	FSlateDrawElement::MakeText(
		OutDrawElements, LayerId + 4,
		AllottedGeometry.ToPaintGeometry(FVector2f(14.0f, 12.0f), FSlateLayoutTransform(FVector2f(W - 14.0f, 4.0f))),
		TEXT("N"), ZFont, ESlateDrawEffect::None, TalonHssColors::TextSubtle);

	return LayerId + 5;
}

// ============================================================================
// STalonHssWorldTagsOverlay (Synthetic-Vision Projected Zone Callout Pills)
// ============================================================================

void STalonHssWorldTagsOverlay::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

FVector2D STalonHssWorldTagsOverlay::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(640.0, 480.0);
}

int32 STalonHssWorldTagsOverlay::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	const ATalonHssFailsafeManager* Mgr = Manager.Get();
	if (!Mgr || Mgr->GetCameraMode() == ETalonHssCameraMode::NoseIMX477) return LayerId;

	const FVector2D ViewSize = AllottedGeometry.GetLocalSize();
	const float VW = static_cast<float>(ViewSize.X);
	const float VH = static_cast<float>(ViewSize.Y);
	if (VW < 200.0f || VH < 150.0f) return LayerId;

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<FSlateFontMeasure> FM = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FTalonHssSnapshot Snap = Mgr->GetLatestSnapshot();

	auto DrawPillAtWorld = [&](const FVector& WorldPtCm, const FString& Label, const FLinearColor& AccentCol)
	{
		FVector2D Uv;
		if (!Mgr->ProjectWorldToViewportUv(WorldPtCm, Uv)) return;
		const float Px = static_cast<float>(Uv.X) * VW;
		const float Py = static_cast<float>(Uv.Y) * VH;

		// Skip drawing over the left/right HUD cards if HUD is open
		if (Mgr->bShowHud && (Px < 312.0f || Px > VW - 250.0f || Py < 52.0f)) return;

		const FVector2D TSz = FM->Measure(Label, TagFont);
		const float PadX = 7.0f, PadY = 3.0f;
		const float BW = static_cast<float>(TSz.X) + PadX * 2.0f + 3.0f;
		const float BH = static_cast<float>(TSz.Y) + PadY * 2.0f;
		const float BX = FMath::Clamp(Px - BW * 0.5f, 6.0f, VW - BW - 6.0f);
		const float BY = FMath::Clamp(Py - BH * 0.5f, 6.0f, VH - BH - 6.0f);

		// Clean translucent Talon glass pill with subtle colored left rail
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(BW, BH), FSlateLayoutTransform(FVector2f(BX, BY))),
			WhiteBrush, ESlateDrawEffect::None, FLinearColor(0.05f, 0.06f, 0.09f, 0.68f));
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(FVector2f(2.5f, BH), FSlateLayoutTransform(FVector2f(BX, BY))),
			WhiteBrush, ESlateDrawEffect::None, AccentCol);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2f(TSz.X + 4.0f, TSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(BX + PadX + 2.5f, BY + PadY))),
			Label, TagFont, ESlateDrawEffect::None, AccentCol);
	};

	// Project each HSS zone callout right at flight altitude (100 m AGL) over its center
	for (const FTalonHssZoneRuntime& Z : Snap.Zones)
	{
		const bool bAct = (Z.Status == TEXT("ACTIVE"));
		const bool bPre = (Z.Status == TEXT("PRE_WARNING"));
		const FLinearColor Col = bAct
			? FLinearColor::FromSRGBColor(FColor(0xE0, 0x52, 0x4E, 0xFF))
			: (bPre ? FLinearColor::FromSRGBColor(FColor(0xE0, 0xA8, 0x3E, 0xFF))
			        : FLinearColor::FromSRGBColor(FColor(0x98, 0xA4, 0xB2, 0xD8)));
		const FString Lbl = bAct
			? FString::Printf(TEXT("%s  \u00B7  R%.0fm  \u00B7  ACTIVE"), *Z.ZoneId, Z.RadiusM)
			: (bPre ? FString::Printf(TEXT("%s  \u00B7  R%.0fm  \u00B7  T-%.0fs"), *Z.ZoneId, Z.RadiusM, Z.SecToActive)
			        : FString::Printf(TEXT("%s  \u00B7  INACTIVE"), *Z.ZoneId));
		const double ZHeightCm = (bAct || bPre) ? 9500.0 : 800.0;
		const FVector Anchor = Mgr->OriginWorldCm + FVector(Z.CenterNorthM * 100.0, Z.CenterEastM * 100.0, ZHeightCm);
		DrawPillAtWorld(Anchor, Lbl, Col);
	}

	// Project subtle HOME RTL callout
	{
		const FVector HomeAnchor = Mgr->OriginWorldCm + FVector(Snap.HomeNorthEastM.X * 100.0, Snap.HomeNorthEastM.Y * 100.0, 1200.0);
		DrawPillAtWorld(HomeAnchor, TEXT("HOME  \u00B7  RTL"), TalonHssColors::Green);
	}

	return LayerId + 3;
}

// ============================================================================
// STalonHssFailsafeHudPanel (Minimalist Glass HUD)
// ============================================================================

void STalonHssFailsafeHudPanel::Construct(const FArguments& InArgs)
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
	const FSlateFontInfo FontBig  = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	const FSlateFontInfo FontBtn  = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);

	auto MakeDivider = [&]() -> TSharedRef<SWidget>
	{
		return SNew(SBox).HeightOverride(1.0f)[ SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline) ];
	};

	auto MakeMetricWell = [&](const FString& Title, TAttribute<FText> Big, TAttribute<FText> Sub, TAttribute<FSlateColor> Col) -> TSharedRef<SWidget>
	{
		return SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::WellBg).Padding(FMargin(8.0f, 5.0f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(FText::FromString(Title)).Font(FontSec).ColorAndOpacity(TalonHssColors::TextSubtle) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 1)[ SNew(STextBlock).Text(Big).Font(FontBig).ColorAndOpacity(Col) ]
			+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(Sub).Font(FontSec).ColorAndOpacity(TalonHssColors::TextMuted) ]
		];
	};

	auto MakeBtn = [&](TAttribute<FText> Lbl, FOnClicked Cb, TAttribute<FSlateColor> Bg) -> TSharedRef<SWidget>
	{
		return SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline).Padding(FMargin(1.0f))
		[
			SNew(SButton).ButtonStyle(&FlatBtnStyle).ButtonColorAndOpacity(Bg).OnClicked(Cb)
			[
				SNew(STextBlock).Text(Lbl).Font(FontBtn).ColorAndOpacity(TalonHssColors::TextPrimary).Justification(ETextJustify::Center)
			]
		];
	};

	auto WrapCard = [&](TSharedRef<SWidget> Content, float Width) -> TSharedRef<SWidget>
	{
		return SNew(SBox).WidthOverride(Width)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[ SNew(SBox).WidthOverride(2.5f)[ SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Orange) ] ]
				+ SHorizontalBox::Slot().FillWidth(1.0f)[ SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::PanelBg).Padding(FMargin(10.0f, 8.0f))[ Content ] ]
			]
		];
	};

	// LEFT CARD: Telemetry + 2x2 Metrics + Live 2D YKI Tactical Mini-Map
	TSharedRef<SWidget> LeftCard = WrapCard(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[ SNew(STextBlock).Text(FText::FromString(TEXT("FAILSAFE & HSS"))).Font(FontHdr).ColorAndOpacity(TalonHssColors::Orange) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ SNew(STextBlock).Text(this, &STalonHssFailsafeHudPanel::GetHeaderBadgeText).Font(FontSec).ColorAndOpacity(this, &STalonHssFailsafeHudPanel::GetHeaderBadgeColor) ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::WellBg).Padding(FMargin(8.0f, 5.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(this, &STalonHssFailsafeHudPanel::GetOwnshipBigText).Font(FontBig).ColorAndOpacity(TalonHssColors::Cyan) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)[ SNew(STextBlock).Text(this, &STalonHssFailsafeHudPanel::GetOwnshipSubText).Font(FontSec).ColorAndOpacity(TalonHssColors::TextMuted) ]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 5, 0)
			[
				MakeMetricWell(TEXT("HSS CLEARANCE"),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetClearanceBigText),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetClearanceSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetClearanceColor))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeMetricWell(TEXT("HSS VIOLATION"),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetViolationBigText),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetViolationSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetViolationColor))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 5, 0)
			[
				MakeMetricWell(TEXT("SAFETY MODE"),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetSafetyBigText),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetSafetySubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetSafetyColor))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeMetricWell(TEXT("PENALTY"),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPenaltyBigText),
					TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPenaltySubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPenaltyColor))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("YKI TACTICAL MAP (MOCK HSS)"))).Font(FontSec).ColorAndOpacity(TalonHssColors::TextSubtle)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SBox).HeightOverride(182.0f)
				[
					SNew(STalonHssMiniMap).Manager(Manager)
				]
			]
		],
		286.0f);

	// RIGHT CARD: Compact Controls & Scenario Buttons Only
	TSharedRef<SWidget> RightCard = WrapCard(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[ SNew(STextBlock).Text(FText::FromString(TEXT("SCENARIOS"))).Font(FontHdr).ColorAndOpacity(TalonHssColors::Orange) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ SNew(STextBlock).Text(FText::FromString(TEXT("[H] HUD"))).Font(FontSec).ColorAndOpacity(TalonHssColors::TextSubtle) ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 5, 0)
			[
				MakeBtn(TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPauseBtnText),
					FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnTogglePauseClicked),
					TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPauseBtnColor))
			]
			+ SHorizontalBox::Slot().FillWidth(0.9f)
			[
				MakeBtn(FText::FromString(TEXT("[R] Reset")),
					FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnResetClicked),
					TalonHssColors::BtnGlass)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
		[
			MakeBtn(TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetJsbsimBtnText),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleJsbsimClicked),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetJsbsimBtnColor))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			MakeBtn(FText::FromString(TEXT("[1] Dynamic HSS")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, ETalonHssScenarioPreset::DynamicHss),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, ETalonHssScenarioPreset::DynamicHss))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			MakeBtn(FText::FromString(TEXT("[2] HSS Corridor")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, ETalonHssScenarioPreset::HssCorridor),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, ETalonHssScenarioPreset::HssCorridor))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			MakeBtn(FText::FromString(TEXT("[3] Control Link -> RTL")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, ETalonHssScenarioPreset::TelemetryRtl),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, ETalonHssScenarioPreset::TelemetryRtl))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			MakeBtn(FText::FromString(TEXT("[4] RC -> Terminate")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, ETalonHssScenarioPreset::RcTerminate),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, ETalonHssScenarioPreset::RcTerminate))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			MakeBtn(FText::FromString(TEXT("[5] Geofence Test")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, ETalonHssScenarioPreset::GeofenceTest),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, ETalonHssScenarioPreset::GeofenceTest))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			MakeBtn(FText::FromString(TEXT("[6] Det / Watchdog")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, ETalonHssScenarioPreset::DetWatchdog),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, ETalonHssScenarioPreset::DetWatchdog))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeBtn(FText::FromString(TEXT("[F] 3D Flight Trails")),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleTrailsClicked),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetTrailsBtnColor))
		],
		224.0f);

	// TOP CENTER PILL BAR (3 Sleek Pills)
	TSharedRef<SWidget> TopBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[ SNew(SBox).WidthOverride(2.5f)[ SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Orange) ] ]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).ButtonStyle(&FlatPillStyle).ButtonColorAndOpacity(TalonHssColors::PillBg)
					.OnClicked(FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnCycleCameraClicked))
					[
						SNew(STextBlock).Text(this, &STalonHssFailsafeHudPanel::GetCameraPillText).Font(FontPill).ColorAndOpacity(TalonHssColors::TextPrimary)
					]
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::PillBg).Padding(FMargin(11.0f, 5.0f))
				[
					SNew(STextBlock).Text(this, &STalonHssFailsafeHudPanel::GetModePillText).Font(FontPill).ColorAndOpacity(this, &STalonHssFailsafeHudPanel::GetModePillColor)
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonHssColors::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SButton).ButtonStyle(&FlatPillStyle).ButtonColorAndOpacity(TalonHssColors::PillBg)
				.OnClicked(FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleHudClicked))
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("H \u00B7 HUD"))).Font(FontPill).ColorAndOpacity(TalonHssColors::TextMuted)
				]
			]
		];

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0, 12, 0, 0)[ TopBar ]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(14, 14, 0, 0)[ LeftCard ]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 14, 14, 0)[ RightCard ]
	];
}

// --- Bindings ---

FText STalonHssFailsafeHudPanel::GetCameraPillText() const
{
	if (const ATalonHssFailsafeManager* M = Manager.Get())
	{
		switch (M->GetCameraMode())
		{
		case ETalonHssCameraMode::ChaseCam:    return FText::FromString(TEXT("C \u00B7 CHASE CAM"));
		case ETalonHssCameraMode::OverviewCam: return FText::FromString(TEXT("C \u00B7 OVERVIEW"));
		case ETalonHssCameraMode::NoseIMX477:  return FText::FromString(TEXT("C \u00B7 IMX477 NOSE"));
		}
	}
	return FText::FromString(TEXT("C \u00B7 CAMERA"));
}

FText STalonHssFailsafeHudPanel::GetModePillText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("IDLE"));
	const FString Mode = M->GetLatestSnapshot().FailsafeMode;
	if (Mode.Contains(TEXT("TERMINATE"))) return FText::FromString(TEXT("FLIGHT TERMINATE"));
	if (Mode.Contains(TEXT("RTL")))       return FText::FromString(TEXT("RTL FAILSAFE"));
	if (Mode.Contains(TEXT("GEOFENCE")))  return FText::FromString(TEXT("GEOFENCE GUARD"));
	if (Mode.Contains(TEXT("HSS")))       return FText::FromString(TEXT("HSS AVOID"));
	if (Mode.Contains(TEXT("WATCHDOG")))  return FText::FromString(TEXT("SIM WATCHDOG"));
	return FText::FromString(TEXT("PATROL"));
}

FSlateColor STalonHssFailsafeHudPanel::GetModePillColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonHssColors::TextMuted;
	const FString Mode = M->GetLatestSnapshot().FailsafeMode;
	if (Mode.Contains(TEXT("TERMINATE")) || Mode.Contains(TEXT("WATCHDOG"))) return TalonHssColors::Red;
	if (Mode.Contains(TEXT("RTL"))) return TalonHssColors::Green;
	if (Mode.Contains(TEXT("HSS")) || Mode.Contains(TEXT("GEOFENCE"))) return TalonHssColors::Amber;
	return TalonHssColors::Cyan;
}

FText STalonHssFailsafeHudPanel::GetHeaderBadgeText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	return M->GetLatestSnapshot().bJsbsimConnected ? FText::FromString(TEXT("JSBSIM 6-DoF")) : FText::FromString(TEXT("KINEMATIC PREVIEW"));
}

FSlateColor STalonHssFailsafeHudPanel::GetHeaderBadgeColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetLatestSnapshot().bJsbsimConnected) ? TalonHssColors::Green : TalonHssColors::Amber;
}

FText STalonHssFailsafeHudPanel::GetOwnshipBigText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("%.1f km/h  \u00B7  %.0f m"), S.OwnSpeedMps * 3.6f, S.OwnPosNedM.Z));
}

FText STalonHssFailsafeHudPanel::GetOwnshipSubText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Roll %+.0f\u00B0  \u00B7  Pitch %+.0f\u00B0  \u00B7  HDG %03.0f\u00B0"),
		S.OwnRotDeg.Roll, S.OwnRotDeg.Pitch, FRotator::ClampAxis(S.OwnRotDeg.Yaw)));
}

FText STalonHssFailsafeHudPanel::GetClearanceBigText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const float Clr = M->GetLatestSnapshot().NearestClearanceM;
	if (Clr > 900.0f) return FText::FromString(TEXT("CLEAR"));
	return FText::FromString(FString::Printf(TEXT("%.1f m"), Clr));
}

FText STalonHssFailsafeHudPanel::GetClearanceSubText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return S.NearestHssId.IsEmpty() ? FText::FromString(TEXT("No active zone")) : FText::FromString(FString::Printf(TEXT("Zone: %s"), *S.NearestHssId));
}

FSlateColor STalonHssFailsafeHudPanel::GetClearanceColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonHssColors::TextPrimary;
	const float Clr = M->GetLatestSnapshot().NearestClearanceM;
	if (Clr <= 0.0f) return TalonHssColors::Red;
	if (Clr < 65.0f) return TalonHssColors::Amber;
	return TalonHssColors::Green;
}

FText STalonHssFailsafeHudPanel::GetViolationBigText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("0.0 s"));
	return FText::FromString(FString::Printf(TEXT("%.1f / 30 s"), M->GetLatestSnapshot().HssViolationSec));
}

FText STalonHssFailsafeHudPanel::GetViolationSubText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	return FText::FromString(FString::Printf(TEXT("HSS: %.0f pts"), M->GetLatestSnapshot().HssPenaltyPts));
}

FSlateColor STalonHssFailsafeHudPanel::GetViolationColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonHssColors::Green;
	return (M->GetLatestSnapshot().HssViolationSec > 0.01f) ? TalonHssColors::Red : TalonHssColors::Green;
}

FText STalonHssFailsafeHudPanel::GetSafetyBigText() const
{
	return GetModePillText();
}

FText STalonHssFailsafeHudPanel::GetSafetySubText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Link: %s  \u00B7  RC: %s"),
		S.bTelemetryOk ? TEXT("OK") : TEXT("LOST"), S.bRcOk ? TEXT("OK") : TEXT("LOST")));
}

FSlateColor STalonHssFailsafeHudPanel::GetSafetyColor() const { return GetModePillColor(); }

FText STalonHssFailsafeHudPanel::GetPenaltyBigText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("0 pts"));
	return FText::FromString(FString::Printf(TEXT("%.0f pts"), M->GetLatestSnapshot().TotalPenaltyPts));
}

FText STalonHssFailsafeHudPanel::GetPenaltySubText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("Arena: %s (%d)"), S.bInArena ? TEXT("OK") : TEXT("OUT"), S.GeofenceBreachCount));
}

FSlateColor STalonHssFailsafeHudPanel::GetPenaltyColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonHssColors::Green;
	return (M->GetLatestSnapshot().TotalPenaltyPts < -0.1f) ? TalonHssColors::Red : TalonHssColors::Green;
}

FText STalonHssFailsafeHudPanel::GetPauseBtnText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return FText::FromString((M && M->IsFlightMoving()) ? TEXT("Pause") : TEXT("Resume"));
}

FSlateColor STalonHssFailsafeHudPanel::GetPauseBtnColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsFlightMoving()) ? TalonHssColors::BtnGlass : TalonHssColors::BtnGreen;
}

FText STalonHssFailsafeHudPanel::GetJsbsimBtnText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && (M->GetLatestSnapshot().bJsbsimConnected || M->IsLiveJsbsimProcessRunning()))
		? FText::FromString(TEXT("Stop JSBSim 6-DoF"))
		: FText::FromString(TEXT("Start JSBSim 6-DoF"));
}

FSlateColor STalonHssFailsafeHudPanel::GetJsbsimBtnColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && (M->GetLatestSnapshot().bJsbsimConnected || M->IsLiveJsbsimProcessRunning()))
		? TalonHssColors::BtnGreen : TalonHssColors::BtnActive;
}

FSlateColor STalonHssFailsafeHudPanel::GetPresetBtnColor(ETalonHssScenarioPreset Preset) const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetScenarioPreset() == Preset) ? TalonHssColors::BtnSelect : TalonHssColors::BtnGlass;
}

FSlateColor STalonHssFailsafeHudPanel::GetTrailsBtnColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsFlightTrailsVisible()) ? TalonHssColors::BtnSelect : TalonHssColors::BtnGlass;
}

FReply STalonHssFailsafeHudPanel::OnCycleCameraClicked() { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleCameraView(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleHudClicked()   { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleHudVisibility(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnTogglePauseClicked() { if (ATalonHssFailsafeManager* M = Manager.Get()) M->TogglePauseFlight(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnResetClicked()       { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ResetMission(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleJsbsimClicked(){ if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleLiveJsbsimProcess(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnSelectPresetClicked(ETalonHssScenarioPreset Preset) { if (ATalonHssFailsafeManager* M = Manager.Get()) M->SelectScenarioPreset(Preset); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleTrailsClicked(){ if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleFlightTrails(); return FReply::Handled(); }
