#include "STalonHssFailsafeHud.h"
#include "TalonHudStyle.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"

// ============================================================================
// STalonHssMiniMap (Sleek Floating 2D Tactical Radar)
// ============================================================================

void STalonHssMiniMap::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

FVector2D STalonHssMiniMap::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(188.0, 134.0);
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

	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(0.0f, 0.0f))),
		WhiteBrush, ESlateDrawEffect::None, FLinearColor(0.02f, 0.03f, 0.05f, 0.56f));

	if (!Mgr) return LayerId + 1;
	const FTalonHssSnapshot Snap = Mgr->GetLatestSnapshot();

	const float NMin = static_cast<float>(Mgr->ArenaNorthBoundsM.X) - 40.0f;
	const float NMax = static_cast<float>(Mgr->ArenaNorthBoundsM.Y) + 40.0f;
	const float EMin = static_cast<float>(Mgr->ArenaEastBoundsM.X) - 40.0f;
	const float EMax = static_cast<float>(Mgr->ArenaEastBoundsM.Y) + 40.0f;
	const float Scale = FMath::Min((W - 14.0f) / FMath::Max(1.0f, EMax - EMin), (H - 14.0f) / FMath::Max(1.0f, NMax - NMin));
	const float MidE = (EMin + EMax) * 0.5f;
	const float MidN = (NMin + NMax) * 0.5f;

	auto ToPx = [&](float N, float E) -> FVector2f
	{
		return FVector2f(W * 0.5f + (E - MidE) * Scale, H * 0.5f - (N - MidN) * Scale);
	};

	auto DrawCirclePx = [&](float CN, float CE, float Rm, const FLinearColor& Col, float Thick, int32 Lyr)
	{
		TArray<FVector2f> Pts;
		constexpr int32 Segs = 28;
		Pts.Reserve(Segs + 1);
		for (int32 i = 0; i <= Segs; ++i)
		{
			const float A = (2.0f * PI * i) / Segs;
			Pts.Add(ToPx(CN + Rm * FMath::Cos(A), CE + Rm * FMath::Sin(A)));
		}
		FSlateDrawElement::MakeLines(OutDrawElements, Lyr, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Col, true, Thick);
	};

	// 1. Arena Bounds
	{
		const float AN0 = static_cast<float>(Mgr->ArenaNorthBoundsM.X);
		const float AN1 = static_cast<float>(Mgr->ArenaNorthBoundsM.Y);
		const float AE0 = static_cast<float>(Mgr->ArenaEastBoundsM.X);
		const float AE1 = static_cast<float>(Mgr->ArenaEastBoundsM.Y);
		TArray<FVector2f> ArenaPoly = { ToPx(AN0, AE0), ToPx(AN1, AE0), ToPx(AN1, AE1), ToPx(AN0, AE1), ToPx(AN0, AE0) };
		const FLinearColor Col = Snap.bInArena
			? FLinearColor(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, 0.58f)
			: TalonOsdStyle::AlertRed;
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), ArenaPoly, ESlateDrawEffect::None, Col, true, 1.2f);
	}

	// 2. Home RTL Orbit
	{
		const float HN = static_cast<float>(Snap.HomeNorthEastM.X);
		const float HE = static_cast<float>(Snap.HomeNorthEastM.Y);
		DrawCirclePx(HN, HE, Snap.HomeOrbitRadiusM, FLinearColor(TalonOsdStyle::Green.R, TalonOsdStyle::Green.G, TalonOsdStyle::Green.B, 0.50f), 1.0f, LayerId + 1);
		const FVector2f HP = ToPx(HN, HE);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(FVector2f(3.5f, 3.5f), FSlateLayoutTransform(HP - FVector2f(1.75f, 1.75f))), WhiteBrush, ESlateDrawEffect::None, TalonOsdStyle::Green);
	}

	// 3. HSS Zones
	const FSlateFontInfo ZFont = FCoreStyle::GetDefaultFontStyle("Bold", 7);
	const TSharedRef<FSlateFontMeasure> FM = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	for (const FTalonHssZoneRuntime& Z : Snap.Zones)
	{
		const bool bAct = (Z.Status == TEXT("ACTIVE"));
		const bool bPre = (Z.Status == TEXT("PRE_WARNING"));
		const FLinearColor ZCol = bAct
			? FLinearColor::FromSRGBColor(FColor(0xD8, 0x44, 0x40, 0xEE))
			: (bPre ? FLinearColor::FromSRGBColor(FColor(0xD8, 0x9C, 0x38, 0xDD))
			        : FLinearColor::FromSRGBColor(FColor(0x82, 0x8E, 0x9B, 0x88)));
		DrawCirclePx(Z.CenterNorthM, Z.CenterEastM, Z.RadiusM, ZCol, bAct ? 1.5f : 1.0f, LayerId + 2);

		const FVector2f ZP = ToPx(Z.CenterNorthM, Z.CenterEastM);
		const FVector2D TSz = FM->Measure(Z.ZoneId, ZFont);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(TSz.X + 2.0f, TSz.Y + 2.0f), FSlateLayoutTransform(ZP + FVector2f(-static_cast<float>(TSz.X) * 0.5f, 2.0f))),
			Z.ZoneId, ZFont, ESlateDrawEffect::None, ZCol);
	}

	// 4. Flight Trail
	const TArray<FVector2D>& Trail = Mgr->GetMiniMapTrailNedM();
	if (Trail.Num() > 1)
	{
		TArray<FVector2f> TrailPx;
		TrailPx.Reserve(Trail.Num());
		for (const FVector2D& P : Trail) TrailPx.Add(ToPx(static_cast<float>(P.X), static_cast<float>(P.Y)));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(), TrailPx, ESlateDrawEffect::None, FLinearColor(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.72f), true, 1.3f);
	}

	// 5. Ownship Arrow
	{
		const FVector2f Op = ToPx(static_cast<float>(Snap.OwnPosNedM.X), static_cast<float>(Snap.OwnPosNedM.Y));
		const float HdgRad = FMath::DegreesToRadians(Snap.OwnRotDeg.Yaw);
		const FVector2f Fwd(FMath::Sin(HdgRad), -FMath::Cos(HdgRad));
		const FVector2f Right(FMath::Cos(HdgRad), FMath::Sin(HdgRad));
		TArray<FVector2f> Tri = {
			Op + Fwd * 5.5f,
			Op - Fwd * 4.0f + Right * 3.8f,
			Op - Fwd * 4.0f - Right * 3.8f,
			Op + Fwd * 5.5f
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 4, AllottedGeometry.ToPaintGeometry(), Tri, ESlateDrawEffect::None, FLinearColor::White, true, 1.8f);
	}

	FSlateDrawElement::MakeText(
		OutDrawElements, LayerId + 4,
		AllottedGeometry.ToPaintGeometry(FVector2f(14.0f, 12.0f), FSlateLayoutTransform(FVector2f(W - 13.0f, 4.0f))),
		TEXT("N"), ZFont, ESlateDrawEffect::None, TalonOsdStyle::TextDim);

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

		// Keep clear of slim top/bottom OSD strips and open Tools drawer
		if (Mgr->bShowHud && (Py < 46.0f || Py > VH - 48.0f)) return;
		if (Mgr->bShowHud && Mgr->IsToolsDrawerVisible() && Px > VW - 252.0f) return;

		const FVector2D TSz = FM->Measure(Label, TagFont);
		const float PadX = 6.5f, PadY = 2.8f;
		const float BW = static_cast<float>(TSz.X) + PadX * 2.0f + 2.5f;
		const float BH = static_cast<float>(TSz.Y) + PadY * 2.0f;
		const float BX = FMath::Clamp(Px - BW * 0.5f, 6.0f, VW - BW - 6.0f);
		const float BY = FMath::Clamp(Py - BH * 0.5f, 48.0f, VH - BH - 50.0f);

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(BW, BH), FSlateLayoutTransform(FVector2f(BX, BY))),
			WhiteBrush, ESlateDrawEffect::None, FLinearColor(0.03f, 0.04f, 0.06f, 0.62f));
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(FVector2f(2.0f, BH), FSlateLayoutTransform(FVector2f(BX, BY))),
			WhiteBrush, ESlateDrawEffect::None, AccentCol);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2f(TSz.X + 4.0f, TSz.Y + 2.0f), FSlateLayoutTransform(FVector2f(BX + PadX + 2.0f, BY + PadY))),
			Label, TagFont, ESlateDrawEffect::None, AccentCol);
	};

	for (const FTalonHssZoneRuntime& Z : Snap.Zones)
	{
		const bool bAct = (Z.Status == TEXT("ACTIVE"));
		const bool bPre = (Z.Status == TEXT("PRE_WARNING"));
		const FLinearColor Col = bAct
			? FLinearColor::FromSRGBColor(FColor(0xE0, 0x52, 0x4E, 0xFF))
			: (bPre ? FLinearColor::FromSRGBColor(FColor(0xE0, 0xA8, 0x3E, 0xFF))
			        : FLinearColor::FromSRGBColor(FColor(0x98, 0xA4, 0xB2, 0xD8)));
		const FString Lbl = bAct
			? FString::Printf(TEXT("%s \u00B7 R%.0fm \u00B7 ACTIVE"), *Z.ZoneId, Z.RadiusM)
			: (bPre ? FString::Printf(TEXT("%s \u00B7 R%.0fm \u00B7 T-%.0fs"), *Z.ZoneId, Z.RadiusM, Z.SecToActive)
			        : FString::Printf(TEXT("%s \u00B7 INACTIVE"), *Z.ZoneId));
		const double ZHeightCm = (bAct || bPre) ? 9500.0 : 800.0;
		const FVector Anchor = Mgr->OriginWorldCm + FVector(Z.CenterNorthM * 100.0, Z.CenterEastM * 100.0, ZHeightCm);
		DrawPillAtWorld(Anchor, Lbl, Col);
	}

	{
		const FVector HomeAnchor = Mgr->OriginWorldCm + FVector(Snap.HomeNorthEastM.X * 100.0, Snap.HomeNorthEastM.Y * 100.0, 1200.0);
		DrawPillAtWorld(HomeAnchor, TEXT("HOME \u00B7 RTL"), TalonOsdStyle::Green);
	}

	return LayerId + 3;
}

// ============================================================================
// STalonHssFailsafeHudPanel (Broadcast OSD + Floating Mini-Map + TAB Drawer)
// ============================================================================

void STalonHssFailsafeHudPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	TalonOsdStyle::InitFlatButtonStyles(FlatBtnStyle, FlatPillStyle);

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);
	const FSlateFontInfo FontSec  = FCoreStyle::GetDefaultFontStyle("Bold", 7);

	// Top-Left Status Pill
	TSharedRef<SWidget> StatusPill = TalonOsdStyle::MakeOsdPill(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonHssFailsafeHudPanel::GetStatusPillText)
			.Font(FontPill)
			.ColorAndOpacity(this, &STalonHssFailsafeHudPanel::GetStatusPillColor)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonHssFailsafeHudPanel::GetSourceTagText)
			.Font(FontSec)
			.ColorAndOpacity(this, &STalonHssFailsafeHudPanel::GetSourceTagColor)
		],
		TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetStatusPillColor));

	// Top-Center Camera + Tools + Map + Hide
	TSharedRef<SWidget> TopCenterBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetCameraPillText),
				TalonOsdStyle::TextPrimary,
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnCycleCameraClicked),
				TalonOsdStyle::Accent, true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				FText::FromString(TEXT("M \u00B7 MAP")),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetMapPillTextColor),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleMiniMapClicked),
				FSlateColor(FLinearColor::Transparent), false,
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetMapPillBgColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				FText::FromString(TEXT("TAB \u00B7 TOOLS")),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetToolsPillTextColor),
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleToolsClicked),
				FSlateColor(FLinearColor::Transparent), false,
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetToolsPillBgColor))
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				FText::FromString(TEXT("H")),
				TalonOsdStyle::TextMuted,
				FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleHudClicked))
		];

	// Floating Compact Tactical Mini-Map in Bottom-Left (toggleable via M)
	TSharedRef<SWidget> FloatingMiniMap = SNew(SBox)
		.Visibility(this, &STalonHssFailsafeHudPanel::GetMiniMapVisibility)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonOsdStyle::Hairline).Padding(FMargin(1.0f))
			[
				SNew(SBox).WidthOverride(188.0f).HeightOverride(134.0f)
				[
					SNew(STalonHssMiniMap).Manager(Manager)
				]
			]
		];

	// Bottom-Center Broadcast Telemetry Strip
	TSharedRef<SWidget> BottomStrip = TalonOsdStyle::WrapBottomStrip(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ TalonOsdStyle::MakeOsdDatum(TEXT("IAS"), TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetIasText)) ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ TalonOsdStyle::MakeOsdDatum(TEXT("ALT"), TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetAltText)) ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ TalonOsdStyle::MakeOsdDatum(TEXT("HDG"), TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetHdgText)) ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("HSS CLR"),
				TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetClearanceText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetClearanceColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("VIOL"),
				TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetViolationText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetViolationColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("LINK"),
				TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetLinksText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetLinksColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("PEN"),
				TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPenaltyText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPenaltyColor))
		]);

	// Collapsible Right Tools Drawer (Hidden by default; TAB)
	auto MakePreset = [&](const FString& Txt, ETalonHssScenarioPreset P) -> TSharedRef<SWidget>
	{
		return TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(Txt),
			FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnSelectPresetClicked, P),
			TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPresetBtnColor, P));
	};

	TSharedRef<SWidget> ToolsDrawer = SNew(SBox)
		.Visibility(this, &STalonHssFailsafeHudPanel::GetToolsDrawerVisibility)
		[
			TalonOsdStyle::WrapToolsDrawer(TEXT("HSS & FAILSAFE TOOLS"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
						TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetJsbsimBtnText),
						FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleJsbsimClicked),
						TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetJsbsimBtnColor))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPauseBtnText),
							FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnTogglePauseClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetPauseBtnColor))
					]
					+ SHorizontalBox::Slot().FillWidth(0.9f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							FText::FromString(TEXT("Reset (R)")),
							FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnResetClicked),
							TalonOsdStyle::BtnIdle)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("SCENARIOS (1-6)"))).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePreset(TEXT("1 \u00B7 Dynamic HSS"), ETalonHssScenarioPreset::DynamicHss) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePreset(TEXT("2 \u00B7 HSS Corridor"), ETalonHssScenarioPreset::HssCorridor) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePreset(TEXT("3 \u00B7 Link Loss -> RTL"), ETalonHssScenarioPreset::TelemetryRtl) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePreset(TEXT("4 \u00B7 RC Loss -> Term"), ETalonHssScenarioPreset::RcTerminate) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)[ MakePreset(TEXT("5 \u00B7 Geofence Guard"), ETalonHssScenarioPreset::GeofenceTest) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)[ MakePreset(TEXT("6 \u00B7 Det / Watchdog"), ETalonHssScenarioPreset::DetWatchdog) ]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetMiniMapBtnText),
							FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleMiniMapClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetMiniMapBtnColor))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonHssFailsafeHudPanel::GetTrailsBtnText),
							FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleTrailsClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonHssFailsafeHudPanel::GetTrailsBtnColor))
					]
				],
				232.0f, &FlatBtnStyle, FOnClicked::CreateSP(this, &STalonHssFailsafeHudPanel::OnToggleToolsClicked))
		];

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(14, 12, 0, 0)[ StatusPill ]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0, 12, 0, 0)[ TopCenterBar ]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 48, 14, 0)[ ToolsDrawer ]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(14, 0, 0, 50)[ FloatingMiniMap ]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0, 0, 0, 12)[ BottomStrip ]
	];
}

// ============================================================================
// Bindings
// ============================================================================

FText STalonHssFailsafeHudPanel::GetStatusPillText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("HSS"));
	const FString Mode = M->GetLatestSnapshot().FailsafeMode;
	if (Mode.Contains(TEXT("TERMINATE"))) return FText::FromString(TEXT("HSS \u00B7 TERMINATE"));
	if (Mode.Contains(TEXT("RTL")))       return FText::FromString(TEXT("HSS \u00B7 RTL"));
	if (Mode.Contains(TEXT("GEOFENCE")))  return FText::FromString(TEXT("HSS \u00B7 GEOFENCE"));
	if (Mode.Contains(TEXT("HSS")))       return FText::FromString(TEXT("HSS \u00B7 AVOID"));
	if (Mode.Contains(TEXT("WATCHDOG")))  return FText::FromString(TEXT("HSS \u00B7 WATCHDOG"));
	return FText::FromString(TEXT("HSS \u00B7 PATROL"));
}

FSlateColor STalonHssFailsafeHudPanel::GetStatusPillColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextMuted;
	const FString Mode = M->GetLatestSnapshot().FailsafeMode;
	if (Mode.Contains(TEXT("TERMINATE")) || Mode.Contains(TEXT("WATCHDOG"))) return TalonOsdStyle::AlertRed;
	if (Mode.Contains(TEXT("RTL"))) return TalonOsdStyle::Green;
	if (Mode.Contains(TEXT("HSS")) || Mode.Contains(TEXT("GEOFENCE"))) return TalonOsdStyle::Amber;
	return TalonOsdStyle::Cyan;
}

FText STalonHssFailsafeHudPanel::GetSourceTagText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetLatestSnapshot().bJsbsimConnected) ? FText::FromString(TEXT("6-DoF")) : FText::FromString(TEXT("PREVIEW"));
}

FSlateColor STalonHssFailsafeHudPanel::GetSourceTagColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetLatestSnapshot().bJsbsimConnected) ? TalonOsdStyle::Green : TalonOsdStyle::TextMuted;
}

FText STalonHssFailsafeHudPanel::GetCameraPillText() const
{
	if (const ATalonHssFailsafeManager* M = Manager.Get())
	{
		switch (M->GetCameraMode())
		{
		case ETalonHssCameraMode::ChaseCam:    return FText::FromString(TEXT("C \u00B7 CHASE"));
		case ETalonHssCameraMode::OverviewCam: return FText::FromString(TEXT("C \u00B7 OVERVIEW"));
		case ETalonHssCameraMode::NoseIMX477:  return FText::FromString(TEXT("C \u00B7 IMX477"));
		}
	}
	return FText::FromString(TEXT("C \u00B7 CAM"));
}

FSlateColor STalonHssFailsafeHudPanel::GetToolsPillBgColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? TalonOsdStyle::BtnActive : TalonOsdStyle::BarBg;
}

FSlateColor STalonHssFailsafeHudPanel::GetToolsPillTextColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? TalonOsdStyle::TextPrimary : TalonOsdStyle::TextMuted;
}

FSlateColor STalonHssFailsafeHudPanel::GetMapPillBgColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsMiniMapVisible()) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BarBg;
}

FSlateColor STalonHssFailsafeHudPanel::GetMapPillTextColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsMiniMapVisible()) ? TalonOsdStyle::TextPrimary : TalonOsdStyle::TextMuted;
}

EVisibility STalonHssFailsafeHudPanel::GetToolsDrawerVisibility() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

EVisibility STalonHssFailsafeHudPanel::GetMiniMapVisibility() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsMiniMapVisible()) ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
}

FText STalonHssFailsafeHudPanel::GetIasText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f km/h"), M->GetLatestSnapshot().OwnSpeedMps * 3.6f)) : FText::FromString(TEXT("--"));
}

FText STalonHssFailsafeHudPanel::GetAltText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f m"), M->GetLatestSnapshot().OwnPosNedM.Z)) : FText::FromString(TEXT("--"));
}

FText STalonHssFailsafeHudPanel::GetHdgText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%03.0f\u00B0"), FRotator::ClampAxis(M->GetLatestSnapshot().OwnRotDeg.Yaw))) : FText::FromString(TEXT("---"));
}

FText STalonHssFailsafeHudPanel::GetClearanceText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const float Clr = M->GetLatestSnapshot().NearestClearanceM;
	return (Clr > 900.0f) ? FText::FromString(TEXT("CLEAR")) : FText::FromString(FString::Printf(TEXT("%.0fm"), Clr));
}

FSlateColor STalonHssFailsafeHudPanel::GetClearanceColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextPrimary;
	const float Clr = M->GetLatestSnapshot().NearestClearanceM;
	if (Clr <= 0.0f) return TalonOsdStyle::AlertRed;
	if (Clr < 65.0f) return TalonOsdStyle::Amber;
	return TalonOsdStyle::Green;
}

FText STalonHssFailsafeHudPanel::GetViolationText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.1f/30s"), M->GetLatestSnapshot().HssViolationSec)) : FText::FromString(TEXT("0.0s"));
}

FSlateColor STalonHssFailsafeHudPanel::GetViolationColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetLatestSnapshot().HssViolationSec > 0.01f) ? TalonOsdStyle::AlertRed : TalonOsdStyle::Green;
}

FText STalonHssFailsafeHudPanel::GetLinksText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("--"));
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return FText::FromString(FString::Printf(TEXT("TL:%s RC:%s"), S.bTelemetryOk ? TEXT("OK") : TEXT("LOST"), S.bRcOk ? TEXT("OK") : TEXT("LOST")));
}

FSlateColor STalonHssFailsafeHudPanel::GetLinksColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextMuted;
	const FTalonHssSnapshot S = M->GetLatestSnapshot();
	return (S.bTelemetryOk && S.bRcOk) ? TalonOsdStyle::Green : TalonOsdStyle::AlertRed;
}

FText STalonHssFailsafeHudPanel::GetPenaltyText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f"), M->GetLatestSnapshot().TotalPenaltyPts)) : FText::FromString(TEXT("0"));
}

FSlateColor STalonHssFailsafeHudPanel::GetPenaltyColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetLatestSnapshot().TotalPenaltyPts < -0.1f) ? TalonOsdStyle::AlertRed : TalonOsdStyle::Green;
}

FText STalonHssFailsafeHudPanel::GetPauseBtnText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return FText::FromString((M && M->IsFlightMoving()) ? TEXT("Pause") : TEXT("Resume"));
}

FSlateColor STalonHssFailsafeHudPanel::GetPauseBtnColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsFlightMoving()) ? TalonOsdStyle::BtnIdle : TalonOsdStyle::BtnGreen;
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
		? TalonOsdStyle::BtnGreen : TalonOsdStyle::BtnActive;
}

FSlateColor STalonHssFailsafeHudPanel::GetPresetBtnColor(ETalonHssScenarioPreset Preset) const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->GetScenarioPreset() == Preset) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonHssFailsafeHudPanel::GetTrailsBtnText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return FText::FromString((M && M->IsFlightTrailsVisible()) ? TEXT("Trails: ON") : TEXT("Trails: OFF"));
}

FSlateColor STalonHssFailsafeHudPanel::GetTrailsBtnColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsFlightTrailsVisible()) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonHssFailsafeHudPanel::GetMiniMapBtnText() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return FText::FromString((M && M->IsMiniMapVisible()) ? TEXT("Map: ON") : TEXT("Map: OFF"));
}

FSlateColor STalonHssFailsafeHudPanel::GetMiniMapBtnColor() const
{
	const ATalonHssFailsafeManager* M = Manager.Get();
	return (M && M->IsMiniMapVisible()) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FReply STalonHssFailsafeHudPanel::OnCycleCameraClicked() { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleCameraView(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleToolsClicked() { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleToolsDrawer(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleMiniMapClicked() { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleMiniMap(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleHudClicked()   { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleHudVisibility(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnTogglePauseClicked() { if (ATalonHssFailsafeManager* M = Manager.Get()) M->TogglePauseFlight(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnResetClicked()       { if (ATalonHssFailsafeManager* M = Manager.Get()) M->ResetMission(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleJsbsimClicked(){ if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleLiveJsbsimProcess(); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnSelectPresetClicked(ETalonHssScenarioPreset Preset) { if (ATalonHssFailsafeManager* M = Manager.Get()) M->SelectScenarioPreset(Preset); return FReply::Handled(); }
FReply STalonHssFailsafeHudPanel::OnToggleTrailsClicked(){ if (ATalonHssFailsafeManager* M = Manager.Get()) M->ToggleFlightTrails(); return FReply::Handled(); }
