#include "STalonTargetTrackingPanel.h"
#include "TalonHudStyle.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"

// ============================================================================
// STalonTargetReticleOverlay (Clean Broadcast AV + Rival Target Box)
// ============================================================================

void STalonTargetReticleOverlay::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	SetVisibility(EVisibility::HitTestInvisible);
}

void STalonTargetReticleOverlay::SetSample(const FTalonTargetGroundTruthSample& InSample)
{
	Sample = InSample;
}

FVector2D STalonTargetReticleOverlay::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(640.0, 480.0);
}

int32 STalonTargetReticleOverlay::OnPaint(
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

	auto DrawRect = [&](float X, float Y, float W, float H, const FLinearColor& Col, int32 Layer)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))),
			WhiteBrush, ESlateDrawEffect::None, Col);
	};

	auto DrawOutline = [&](float X, float Y, float W, float H, float Thick, const FLinearColor& Col, int32 Layer)
	{
		DrawRect(X, Y, W, Thick, Col, Layer);
		DrawRect(X, Y + H - Thick, W, Thick, Col, Layer);
		DrawRect(X, Y, Thick, H, Col, Layer);
		DrawRect(X + W - Thick, Y, Thick, H, Col, Layer);
	};

	auto DrawCorners = [&](float L, float T, float R, float B, float Arm, float Thick, const FLinearColor& Col, int32 Layer)
	{
		const float A = FMath::Clamp(Arm, 5.0f, FMath::Min(R - L, B - T) * 0.45f);
		DrawRect(L, T, A, Thick, Col, Layer);             DrawRect(L, T, Thick, A, Col, Layer);
		DrawRect(R - A, T, A, Thick, Col, Layer);         DrawRect(R - Thick, T, Thick, A, Col, Layer);
		DrawRect(L, B - Thick, A, Thick, Col, Layer);     DrawRect(L, B - A, Thick, A, Col, Layer);
		DrawRect(R - A, B - Thick, A, Thick, Col, Layer); DrawRect(R - Thick, B - A, Thick, A, Col, Layer);
	};

	// 1. AV Hit Zone ([25%..75%] x [10%..90%])
	const float AvL = VW * 0.25f, AvT = VH * 0.10f, AvW = VW * 0.50f, AvH = VH * 0.80f;
	const FLinearColor AvRimCol(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, Sample.bLockConditionMet ? 0.82f : 0.34f);
	const FLinearColor AvCornerCol(TalonOsdStyle::Accent.R, TalonOsdStyle::Accent.G, TalonOsdStyle::Accent.B, Sample.bLockConditionMet ? 0.96f : 0.72f);
	DrawOutline(AvL, AvT, AvW, AvH, 1.2f, AvRimCol, LayerId);
	DrawCorners(AvL, AvT, AvL + AvW, AvT + AvH, 16.0f, 2.0f, AvCornerCol, LayerId);

	const float MidX = VW * 0.5f, MidY = VH * 0.5f;
	const FLinearColor CenterTick(1.0f, 1.0f, 1.0f, 0.30f);
	DrawRect(MidX - 7.0f, MidY - 0.5f, 14.0f, 1.0f, CenterTick, LayerId);
	DrawRect(MidX - 0.5f, MidY - 7.0f, 1.0f, 14.0f, CenterTick, LayerId);

	// 2. Concise Out-of-Frame / Safety Separation cue
	if (Sample.bSafetySeparationActive || !Sample.bInFov)
	{
		FString WarnText;
		FLinearColor WarnCol = TalonOsdStyle::Amber;
		if (Sample.bSafetySeparationActive)
		{
			WarnText = FString::Printf(TEXT("SAFETY SEP \u00B7 %.1fm"), Sample.Distance3DM);
			WarnCol = TalonOsdStyle::AlertRed;
		}
		else if (!Sample.bInFrontOfCamera)
		{
			WarnText = FString::Printf(TEXT("TARGET BEHIND \u00B7 %.0fm"), Sample.Distance3DM);
			WarnCol = TalonOsdStyle::AlertRed;
		}
		else
		{
			const TCHAR* DirHint = (Sample.AzimuthDeg < -5.0f)
				? TEXT("\u25C0 LEFT")
				: ((Sample.AzimuthDeg > 5.0f) ? TEXT("RIGHT \u25B6") : TEXT("OUT"));
			WarnText = FString::Printf(TEXT("TARGET %s %.0f\u00B0 \u00B7 %.0fm"), DirHint, FMath::Abs(Sample.AzimuthDeg), Sample.Distance3DM);
		}

		const FSlateFontInfo WarnFont = FCoreStyle::GetDefaultFontStyle("Bold", 9);
		const FVector2D WarnSz = FontMeasure->Measure(WarnText, WarnFont);
		const float PadX = 10.0f, PadY = 4.0f;
		const float BoxW = static_cast<float>(WarnSz.X) + PadX * 2.0f;
		const float BoxH = static_cast<float>(WarnSz.Y) + PadY * 2.0f;
		const float BoxX = (VW - BoxW) * 0.5f;
		const float BoxY = 52.0f;
		DrawRect(BoxX, BoxY, BoxW, BoxH, TalonOsdStyle::BarBg, LayerId + 2);
		DrawOutline(BoxX, BoxY, BoxW, BoxH, 1.0f, WarnCol, LayerId + 2);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(WarnSz.X + 4.0, WarnSz.Y + 2.0), FSlateLayoutTransform(FVector2f(BoxX + PadX, BoxY + PadY))),
			WarnText, WarnFont, ESlateDrawEffect::None, WarnCol);
	}

	// 3. Zero-lag Live Target Bounding Box
	FVector2D LiveCenterUv, LiveMinUv, LiveMaxUv;
	bool bLiveOk = false;
	if (const ATalonTargetTrackingManager* Mgr = Manager.Get())
	{
		bLiveOk = Mgr->ProjectLiveRivalToViewportUv(LiveCenterUv, LiveMinUv, LiveMaxUv);
	}

	if (!bLiveOk && (!Sample.bInFrontOfCamera || !Sample.bPartiallyInFov))
	{
		return LayerId + 4;
	}

	const bool bUseSampleVp = Sample.bViewportProjected;
	const float Cx = static_cast<float>((bLiveOk ? LiveCenterUv.X : (bUseSampleVp ? Sample.ViewportDistortedUv.X : Sample.DistortedUv.X)) * VW);
	const float Cy = static_cast<float>((bLiveOk ? LiveCenterUv.Y : (bUseSampleVp ? Sample.ViewportDistortedUv.Y : Sample.DistortedUv.Y)) * VH);
	const float MinX = static_cast<float>((bLiveOk ? LiveMinUv.X : Sample.ViewportBBoxMinUv.X) * VW);
	const float MinY = static_cast<float>((bLiveOk ? LiveMinUv.Y : Sample.ViewportBBoxMinUv.Y) * VH);
	const float MaxX = static_cast<float>((bLiveOk ? LiveMaxUv.X : Sample.ViewportBBoxMaxUv.X) * VW);
	const float MaxY = static_cast<float>((bLiveOk ? LiveMaxUv.Y : Sample.ViewportBBoxMaxUv.Y) * VH);

	const float Pad = 4.0f;
	const float BoxL = FMath::Clamp(MinX - Pad, 2.0f, VW - 18.0f);
	const float BoxT = FMath::Clamp(MinY - Pad, 2.0f, VH - 18.0f);
	const float BoxR = FMath::Clamp(MaxX + Pad, BoxL + 14.0f, VW - 2.0f);
	const float BoxB = FMath::Clamp(MaxY + Pad, BoxT + 14.0f, VH - 2.0f);
	const float BoxW = BoxR - BoxL, BoxH = BoxB - BoxT;

	const FLinearColor BoxCol = Sample.bLockConditionMet
		? TalonOsdStyle::LockRed
		: (Sample.bInFov ? TalonOsdStyle::Green : TalonOsdStyle::Amber);

	if (Sample.bLockConditionMet)
	{
		DrawOutline(BoxL, BoxT, BoxW, BoxH, 2.0f, BoxCol, LayerId + 2);
	}
	else
	{
		DrawCorners(BoxL, BoxT, BoxR, BoxB, FMath::Clamp(FMath::Min(BoxW, BoxH) * 0.30f, 6.0f, 16.0f), 1.8f, BoxCol, LayerId + 2);
	}

	if (Cx >= 0.0f && Cx <= VW && Cy >= 0.0f && Cy <= VH)
	{
		DrawRect(Cx - 4.5f, Cy - 0.5f, 9.0f, 1.0f, BoxCol, LayerId + 2);
		DrawRect(Cx - 0.5f, Cy - 4.5f, 1.0f, 9.0f, BoxCol, LayerId + 2);
	}

	const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FString LabelTag = Sample.bLockAchieved
		? FString::Printf(TEXT("RIVAL \u00B7 LOCKED %.1fs \u00B7 %.0fm"), Sample.ContinuousLockSec, Sample.Distance3DM)
		: (Sample.bLockConditionMet
			? FString::Printf(TEXT("RIVAL \u00B7 %.1f/%.0fs \u00B7 %.0fm"), Sample.ContinuousLockSec, Sample.RequiredLockSec, Sample.Distance3DM)
			: FString::Printf(TEXT("RIVAL \u00B7 %.0fm"), Sample.Distance3DM));
	const FVector2D TagSz = FontMeasure->Measure(LabelTag, TagFont);
	const float TagX = FMath::Clamp(BoxL, 4.0f, VW - static_cast<float>(TagSz.X) - 10.0f);
	const float TagY = FMath::Max(4.0f, BoxT - static_cast<float>(TagSz.Y) - 6.0f);

	DrawRect(TagX - 4.0f, TagY - 2.0f, static_cast<float>(TagSz.X) + 8.0f, static_cast<float>(TagSz.Y) + 4.0f, FLinearColor(0.03f, 0.04f, 0.06f, 0.68f), LayerId + 2);
	FSlateDrawElement::MakeText(
		OutDrawElements, LayerId + 3,
		AllottedGeometry.ToPaintGeometry(FVector2f(TagSz.X + 4.0, TagSz.Y + 2.0), FSlateLayoutTransform(FVector2f(TagX, TagY))),
		LabelTag, TagFont, ESlateDrawEffect::None, BoxCol);

	if (Sample.bLockConditionMet && Sample.ContinuousLockSec > 0.0f)
	{
		const float BarW = FMath::Max(BoxW, 54.0f);
		const float BarX = FMath::Clamp(Cx - BarW * 0.5f, 4.0f, VW - BarW - 4.0f);
		const float BarY = FMath::Min(VH - 42.0f, BoxB + 5.0f);
		const float Frac = FMath::Clamp(Sample.ContinuousLockSec / FMath::Max(0.1f, Sample.RequiredLockSec), 0.0f, 1.0f);
		DrawRect(BarX, BarY, BarW, 3.0f, FLinearColor(0.04f, 0.05f, 0.08f, 0.70f), LayerId + 2);
		DrawRect(BarX, BarY, BarW * Frac, 3.0f, Sample.bLockAchieved ? TalonOsdStyle::Green : TalonOsdStyle::LockRed, LayerId + 3);
	}

	return LayerId + 4;
}

// ============================================================================
// STalonTargetTrackingPanel (Broadcast OSD + Collapsible TAB Tools Drawer)
// ============================================================================

void STalonTargetTrackingPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;
	TalonOsdStyle::InitFlatButtonStyles(FlatBtnStyle, FlatPillStyle);

	const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);
	const FSlateFontInfo FontSec  = FCoreStyle::GetDefaultFontStyle("Bold", 7);

	// Top-Left Status Pill
	TSharedRef<SWidget> StatusPill = TalonOsdStyle::MakeOsdPill(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonTargetTrackingPanel::GetStatusPillText)
			.Font(FontPill)
			.ColorAndOpacity(this, &STalonTargetTrackingPanel::GetStatusPillColor)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(this, &STalonTargetTrackingPanel::GetScenarioNameTag)
			.Font(FontSec)
			.ColorAndOpacity(TalonOsdStyle::TextMuted)
		],
		TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetStatusPillColor));

	// Top-Center Camera + Play + Tools + Hide
	TSharedRef<SWidget> TopCenterBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTopCameraPillText),
				TalonOsdStyle::TextPrimary,
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleCameraClicked),
				TalonOsdStyle::Accent, true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTopPlayPillText),
				TalonOsdStyle::TextPrimary,
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleScenarioClicked))
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				FText::FromString(TEXT("TAB \u00B7 TOOLS")),
				TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetToolsPillTextColor),
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleToolsClicked),
				FSlateColor(FLinearColor::Transparent), false,
				TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetToolsPillBgColor))
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			TalonOsdStyle::MakeOsdPillButton(&FlatPillStyle,
				FText::FromString(TEXT("H")),
				TalonOsdStyle::TextMuted,
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleHudClicked))
		];

	// Bottom-Center Broadcast Telemetry Strip
	TSharedRef<SWidget> BottomStrip = TalonOsdStyle::WrapBottomStrip(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ TalonOsdStyle::MakeOsdDatum(TEXT("IAS"), TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetIasText)) ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ TalonOsdStyle::MakeOsdDatum(TEXT("ALT"), TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetAltText)) ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("DIST"),
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetDistText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetDistColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("SIZE"),
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetSizeText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSizeColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			TalonOsdStyle::MakeOsdDatum(TEXT("LOCK"),
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetLockText),
				TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetLockColor))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)[ TalonOsdStyle::MakeVertSep() ]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ TalonOsdStyle::MakeOsdDatum(TEXT("TIME"), TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetSimTimeText), TalonOsdStyle::TextMuted) ]);

	// Collapsible Right Tools Drawer (Hidden by default; TAB)
	auto MakeRouteBtn = [&](const FString& Txt, ETalonTargetRoutePreset P) -> TSharedRef<SWidget>
	{
		return TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(Txt),
			FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectRouteClicked, P),
			TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetRouteButtonColor, P));
	};

	TSharedRef<SWidget> ToolsDrawer = SNew(SBox)
		.Visibility(this, &STalonTargetTrackingPanel::GetToolsDrawerVisibility)
		[
			TalonOsdStyle::WrapToolsDrawer(TEXT("TRACKING TOOLS"),
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.2f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetScenarioToggleLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleScenarioClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetScenarioButtonColor))
					]
					+ SHorizontalBox::Slot().FillWidth(0.8f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("Reset")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnResetScenarioClicked),
							TalonOsdStyle::BtnIdle)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetRivalToggleLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleRivalClicked),
							TalonOsdStyle::BtnIdle)
					]
					+ SHorizontalBox::Slot().FillWidth(0.9f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("Reset Rival")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnResetRivalClicked),
							TalonOsdStyle::BtnIdle)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("PRESETS"))).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ MakeRouteBtn(TEXT("Close Follow"), ETalonTargetRoutePreset::CloseFollow) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f)[ MakeRouteBtn(TEXT("Approach"), ETalonTargetRoutePreset::Approach) ]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ MakeRouteBtn(TEXT("Lateral Pass"), ETalonTargetRoutePreset::LateralPass) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f)[ MakeRouteBtn(TEXT("Distant"), ETalonTargetRoutePreset::DistantTarget) ]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					MakeRouteBtn(TEXT("Exit & Re-enter"), ETalonTargetRoutePreset::ExitAndReenter)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(STextBlock).Text(this, &STalonTargetTrackingPanel::GetSpeedLabelText).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("6")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 6.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 6.0f)) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("9")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 9.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 9.0f)) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("12")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 12.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 12.0f)) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("16")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 16.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 16.0f)) ]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(STextBlock).Text(this, &STalonTargetTrackingPanel::GetAltOffsetLabelText).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("-5m")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, -5.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, -5.0f)) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("0m")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, 0.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, 0.0f)) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("+10m")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, 10.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, 10.0f)) ]
					+ SHorizontalBox::Slot().FillWidth(1.0f)[ TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle, FText::FromString(TEXT("+20m")), FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, 20.0f), TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, 20.0f)) ]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTrailsLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleTrailsClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetTrailsBtnColor))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetAutoReengageLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleAutoReengageClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAutoReengageBtnColor))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 4, 0)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							FText::FromString(TEXT("4K Raw + YOLO")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnCapture4KRawClicked),
							TalonOsdStyle::BtnIdle)
					]
					+ SHorizontalBox::Slot().FillWidth(0.9f)
					[
						TalonOsdStyle::MakeDrawerButton(&FlatBtnStyle,
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetReticleLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleReticleClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetReticleBtnColor))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(this, &STalonTargetTrackingPanel::GetFooterStatusText).Font(FontSec).ColorAndOpacity(TalonOsdStyle::TextDim).AutoWrapText(true)
				],
				244.0f, &FlatBtnStyle, FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleToolsClicked))
		];

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(14, 12, 0, 0)[ StatusPill ]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0, 12, 0, 0)[ TopCenterBar ]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 48, 14, 0)[ ToolsDrawer ]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0, 0, 0, 12)[ BottomStrip ]
	];
}

// ============================================================================
// Bindings
// ============================================================================

FText STalonTargetTrackingPanel::GetStatusPillText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("TRACKING"));
	const FTalonTargetGroundTruthSample S = M->GetLatestSample();
	if (S.bLockAchieved) return FText::FromString(TEXT("TRACKING \u00B7 LOCKED"));
	if (S.bLockConditionMet) return FText::FromString(TEXT("TRACKING \u00B7 LOCKING"));
	return M->IsScenarioRunning() ? FText::FromString(TEXT("TRACKING \u00B7 LIVE")) : FText::FromString(TEXT("TRACKING \u00B7 STANDBY"));
}

FSlateColor STalonTargetTrackingPanel::GetStatusPillColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextMuted;
	const FTalonTargetGroundTruthSample S = M->GetLatestSample();
	if (S.bLockAchieved) return TalonOsdStyle::Green;
	if (S.bLockConditionMet) return TalonOsdStyle::LockRed;
	return M->IsScenarioRunning() ? TalonOsdStyle::Cyan : TalonOsdStyle::Amber;
}

FText STalonTargetTrackingPanel::GetScenarioNameTag() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	const FString& Name = M->GetLatestSample().RoutePresetName;
	return FText::FromString(Name.IsEmpty() ? TEXT("BENCH") : Name.ToUpper());
}

FText STalonTargetTrackingPanel::GetTopCameraPillText() const
{
	if (const ATalonTargetTrackingManager* M = Manager.Get())
	{
		switch (M->GetCameraMode())
		{
		case ETalonTrackingCameraMode::NoseIMX477:  return FText::FromString(TEXT("C \u00B7 IMX477"));
		case ETalonTrackingCameraMode::ChaseCam:    return FText::FromString(TEXT("C \u00B7 CHASE"));
		case ETalonTrackingCameraMode::AirToAirCam: return FText::FromString(TEXT("C \u00B7 AIR-TO-AIR"));
		}
	}
	return FText::FromString(TEXT("C \u00B7 CAM"));
}

FText STalonTargetTrackingPanel::GetTopPlayPillText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return FText::FromString((M && M->IsScenarioRunning()) ? TEXT("SPACE \u00B7 PAUSE") : TEXT("SPACE \u00B7 PLAY"));
}

FSlateColor STalonTargetTrackingPanel::GetToolsPillBgColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? TalonOsdStyle::BtnActive : TalonOsdStyle::BarBg;
}

FSlateColor STalonTargetTrackingPanel::GetToolsPillTextColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? TalonOsdStyle::TextPrimary : TalonOsdStyle::TextMuted;
}

EVisibility STalonTargetTrackingPanel::GetToolsDrawerVisibility() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->IsToolsDrawerVisible()) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

FText STalonTargetTrackingPanel::GetIasText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f km/h"), M->GetLatestSample().MainSpeedMps * 3.6f)) : FText::FromString(TEXT("--"));
}

FText STalonTargetTrackingPanel::GetAltText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.0f m"), M->GetLatestSample().MainPosNedM.Z)) : FText::FromString(TEXT("--"));
}

FText STalonTargetTrackingPanel::GetDistText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.1f m"), M->GetLatestSample().Distance3DM)) : FText::FromString(TEXT("--"));
}

FSlateColor STalonTargetTrackingPanel::GetDistColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextPrimary;
	const FTalonTargetGroundTruthSample S = M->GetLatestSample();
	if (S.bSafetySeparationActive) return TalonOsdStyle::AlertRed;
	return S.bInHitZoneAV ? TalonOsdStyle::Green : (S.bInFov ? TalonOsdStyle::Cyan : TalonOsdStyle::Amber);
}

FText STalonTargetTrackingPanel::GetSizeText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("%.1f%%"), M->GetLatestSample().BBoxMaxPct)) : FText::FromString(TEXT("--"));
}

FSlateColor STalonTargetTrackingPanel::GetSizeColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextPrimary;
	const FTalonTargetGroundTruthSample S = M->GetLatestSample();
	return S.bMeetsSize6Pct ? TalonOsdStyle::Green : (S.bMeetsSize5Pct ? TalonOsdStyle::Amber : TalonOsdStyle::TextMuted);
}

FText STalonTargetTrackingPanel::GetLockText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return FText::FromString(TEXT("0.0/4s"));
	const FTalonTargetGroundTruthSample S = M->GetLatestSample();
	return FText::FromString(FString::Printf(TEXT("%.1f/%.0fs (%d)"), S.ContinuousLockSec, S.RequiredLockSec, M->GetCompletedLockCount()));
}

FSlateColor STalonTargetTrackingPanel::GetLockColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return TalonOsdStyle::TextPrimary;
	const FTalonTargetGroundTruthSample S = M->GetLatestSample();
	if (S.bLockAchieved) return TalonOsdStyle::Green;
	if (S.bLockConditionMet) return TalonOsdStyle::LockRed;
	return TalonOsdStyle::TextPrimary;
}

FText STalonTargetTrackingPanel::GetSimTimeText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("T+%.1fs"), M->GetScenarioSimTimeSec())) : FText::FromString(TEXT("T+0.0s"));
}

FText STalonTargetTrackingPanel::GetScenarioToggleLabel() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return FText::FromString((M && M->IsScenarioRunning()) ? TEXT("Pause Sim") : TEXT("Start Sim"));
}

FSlateColor STalonTargetTrackingPanel::GetScenarioButtonColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->IsScenarioRunning()) ? TalonOsdStyle::BtnIdle : TalonOsdStyle::BtnGreen;
}

FText STalonTargetTrackingPanel::GetRivalToggleLabel() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return FText::FromString((M && M->IsRivalMoving()) ? TEXT("Pause Rival") : TEXT("Resume Rival"));
}

FSlateColor STalonTargetTrackingPanel::GetRouteButtonColor(ETalonTargetRoutePreset Preset) const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->GetRivalRoutePreset() == Preset) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonTargetTrackingPanel::GetSpeedLabelText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("RIVAL SPEED (%.0f m/s)"), M->GetRivalSpeedMps())) : FText::FromString(TEXT("RIVAL SPEED"));
}

FSlateColor STalonTargetTrackingPanel::GetSpeedPresetButtonColor(float TargetSpeedMps) const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && FMath::IsNearlyEqual(M->GetRivalSpeedMps(), TargetSpeedMps, 0.5f)) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonTargetTrackingPanel::GetAltOffsetLabelText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return M ? FText::FromString(FString::Printf(TEXT("ALT OFFSET (%+.0fm)"), M->GetRivalAltitudeOffsetM())) : FText::FromString(TEXT("ALT OFFSET"));
}

FSlateColor STalonTargetTrackingPanel::GetAltPresetButtonColor(float TargetOffsetM) const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && FMath::IsNearlyEqual(M->GetRivalAltitudeOffsetM(), TargetOffsetM, 0.5f)) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonTargetTrackingPanel::GetReticleLabel() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return FText::FromString((M && M->bShowViewportReticle) ? TEXT("Reticle: ON") : TEXT("Reticle: OFF"));
}

FSlateColor STalonTargetTrackingPanel::GetReticleBtnColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->bShowViewportReticle) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonTargetTrackingPanel::GetTrailsLabel() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return FText::FromString((M && M->IsFlightTrailsEnabled()) ? TEXT("Trails: ON") : TEXT("Trails: OFF"));
}

FSlateColor STalonTargetTrackingPanel::GetTrailsBtnColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->IsFlightTrailsEnabled()) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonTargetTrackingPanel::GetAutoReengageLabel() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return FText::FromString((M && M->IsAutoReengageEnabled()) ? TEXT("Re-align: ON") : TEXT("Re-align: OFF"));
}

FSlateColor STalonTargetTrackingPanel::GetAutoReengageBtnColor() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	return (M && M->IsAutoReengageEnabled()) ? TalonOsdStyle::BtnSelected : TalonOsdStyle::BtnIdle;
}

FText STalonTargetTrackingPanel::GetFooterStatusText() const
{
	const ATalonTargetTrackingManager* M = Manager.Get();
	if (!M) return FText::GetEmpty();
	return FText::FromString(FString::Printf(TEXT("Samples: %d \u00B7 %s"), M->GetLoggedSampleCount(), *M->GetLastStatusMessage()));
}

FReply STalonTargetTrackingPanel::OnToggleScenarioClicked() { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleScenarioRunning(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnResetScenarioClicked()  { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ResetScenario(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleRivalClicked()    { if (ATalonTargetTrackingManager* M = Manager.Get()) { if (M->IsRivalMoving()) M->StopRival(); else M->StartRival(); } return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnResetRivalClicked()     { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ResetRivalToStart(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnSelectRouteClicked(ETalonTargetRoutePreset Preset) { if (ATalonTargetTrackingManager* M = Manager.Get()) M->SetRivalRoutePreset(Preset); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnSelectSpeedPresetClicked(float TargetSpeedMps) { if (ATalonTargetTrackingManager* M = Manager.Get()) M->SetRivalSpeedMps(TargetSpeedMps); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnSelectAltPresetClicked(float TargetOffsetM) { if (ATalonTargetTrackingManager* M = Manager.Get()) M->SetRivalAltitudeOffsetM(TargetOffsetM); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnCapture4KRawClicked()   { if (ATalonTargetTrackingManager* M = Manager.Get()) M->CaptureFullResRawSnapshot(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleReticleClicked()  { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleViewportReticle(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleTrailsClicked()   { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleFlightTrails(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleAutoReengageClicked() { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleAutoReengage(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleCameraClicked()   { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleCameraView(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleToolsClicked()    { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleToolsDrawer(); return FReply::Handled(); }
FReply STalonTargetTrackingPanel::OnToggleHudClicked()      { if (ATalonTargetTrackingManager* M = Manager.Get()) M->ToggleHudVisibility(); return FReply::Handled(); }
