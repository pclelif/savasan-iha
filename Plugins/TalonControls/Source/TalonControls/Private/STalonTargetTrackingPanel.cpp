#include "STalonTargetTrackingPanel.h"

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

namespace TalonTrackColors
{
	// Talon translucent dark engineering glass palette (consistent with L_FlightTest)
	static const FLinearColor PanelBg(0.05f, 0.06f, 0.09f, 0.56f);
	static const FLinearColor PillBg(0.06f, 0.08f, 0.11f, 0.58f);
	static const FLinearColor WellBg(0.02f, 0.03f, 0.05f, 0.46f);
	static const FLinearColor Hairline(1.0f, 1.0f, 1.0f, 0.16f);
	static const FLinearColor TextPrimary(0.96f, 0.98f, 1.00f, 0.99f);
	static const FLinearColor TextMuted(0.76f, 0.82f, 0.88f, 0.94f);
	static const FLinearColor TextSubtle(0.62f, 0.69f, 0.77f, 0.90f);

	static const FLinearColor AccentOrange     = FLinearColor::FromSRGBColor(FColor(0xF2, 0x6A, 0x1B, 0xFF));
	static const FLinearColor AccentOrangeSoft = FLinearColor::FromSRGBColor(FColor(0xFF, 0xA8, 0x4C, 0xFF));
	static const FLinearColor AccentCyanMain   = FLinearColor::FromSRGBColor(FColor(0x52, 0xC4, 0xFF, 0xFF));
	static const FLinearColor AccentRivalRed   = FLinearColor::FromSRGBColor(FColor(0xFF, 0x5A, 0x5F, 0xFF));
	static const FLinearColor AccentGreen      = FLinearColor::FromSRGBColor(FColor(0x2E, 0xCC, 0x71, 0xFF));
	static const FLinearColor AccentRedLock    = FLinearColor::FromSRGBColor(FColor(0xFF, 0x00, 0x00, 0xFF)); // Sartname #FF0000

	static const FLinearColor BtnGlass(0.11f, 0.14f, 0.20f, 0.70f);
	static const FLinearColor BtnActive(0.95f, 0.42f, 0.11f, 0.88f);
	static const FLinearColor BtnGreen(0.14f, 0.56f, 0.34f, 0.84f);
}

// ============================================================================
// STalonTargetReticleOverlay (Center IMX477 Camera Overlay)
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
	if (ViewSize.X < 120.0 || ViewSize.Y < 120.0)
	{
		return LayerId;
	}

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

	// 1. AV Hit Zone ([25%..75%] x [10%..90%]) in signature Talon Orange (#F26A1B), crisp 2.0px outline
	const float AvL = VW * 0.25f;
	const float AvT = VH * 0.10f;
	const float AvW = VW * 0.50f;
	const float AvH = VH * 0.80f;
	const FLinearColor AvCol = Sample.bLockConditionMet
		? FLinearColor(TalonTrackColors::AccentOrange.R, TalonTrackColors::AccentOrange.G, TalonTrackColors::AccentOrange.B, 0.94f)
		: FLinearColor(TalonTrackColors::AccentOrange.R, TalonTrackColors::AccentOrange.G, TalonTrackColors::AccentOrange.B, 0.62f);
	DrawOutline(AvL, AvT, AvW, AvH, 2.0f, AvCol, LayerId);

	const float MidX = VW * 0.5f;
	const float MidY = VH * 0.5f;
	const FLinearColor CenterTick(1.0f, 1.0f, 1.0f, 0.26f);
	DrawRect(MidX - 7.0f, MidY - 0.5f, 14.0f, 1.0f, CenterTick, LayerId);
	DrawRect(MidX - 0.5f, MidY - 7.0f, 1.0f, 14.0f, CenterTick, LayerId);

	// 2. Safety Separation warning (highest priority) or Out-of-Frame / Target Lost indicator
	if (Sample.bSafetySeparationActive || !Sample.bInFov)
	{
		FString WarnText;
		FLinearColor WarnCol = TalonTrackColors::AccentOrangeSoft;
		if (Sample.bSafetySeparationActive)
		{
			WarnText = FString::Printf(TEXT("SAFETY SEPARATION ACTIVE  \u00B7  %.1f m"), Sample.Distance3DM);
			WarnCol = TalonTrackColors::AccentRedLock;
		}
		else if (!Sample.bInFrontOfCamera)
		{
			WarnText = FString::Printf(TEXT("TARGET LOST (BEHIND CAMERA)  \u00B7  %.1f m"), Sample.Distance3DM);
			WarnCol = TalonTrackColors::AccentRivalRed;
		}
		else
		{
			const TCHAR* DirHint = (Sample.AzimuthDeg < -5.0f)
				? TEXT("\u25C0 LEFT")
				: ((Sample.AzimuthDeg > 5.0f) ? TEXT("RIGHT \u25B6") : TEXT("OUTSIDE"));
			WarnText = FString::Printf(TEXT("TARGET OUT OF FRAME  \u00B7  %s %.0f\u00B0  \u00B7  %.1f m"),
				DirHint, FMath::Abs(Sample.AzimuthDeg), Sample.Distance3DM);
		}

		const FSlateFontInfo WarnFont = FCoreStyle::GetDefaultFontStyle("Bold", 9);
		const FVector2D WarnSz = FontMeasure->Measure(WarnText, WarnFont);
		const float PadX = 12.0f;
		const float PadY = 5.0f;
		const float BoxW = static_cast<float>(WarnSz.X) + PadX * 2.0f;
		const float BoxH = static_cast<float>(WarnSz.Y) + PadY * 2.0f;
		const float BoxX = (VW - BoxW) * 0.5f;
		const float BoxY = 56.0f;

		DrawRect(BoxX, BoxY, BoxW, BoxH, FLinearColor(0.05f, 0.06f, 0.09f, 0.78f), LayerId + 2);
		DrawOutline(BoxX, BoxY, BoxW, BoxH, 1.2f, WarnCol, LayerId + 2);
		FSlateDrawElement::MakeText(
			OutDrawElements, LayerId + 3,
			AllottedGeometry.ToPaintGeometry(FVector2f(WarnSz.X + 4.0, WarnSz.Y + 2.0), FSlateLayoutTransform(FVector2f(BoxX + PadX, BoxY + PadY))),
			WarnText, WarnFont, ESlateDrawEffect::None, WarnCol);
	}

	// 3. Target Bounding Box (AH), Center '+' Marker, Name & Distance
	// Re-project directly at Slate OnPaint time (AFTER PlayerCameraManager::UpdateCamera has finalized this frame's
	// camera matrix) using UE's exact PC->ProjectWorldLocationToScreen -> identical accuracy when stationary AND 0-frame lag when flying!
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
	const float BoxW = BoxR - BoxL;
	const float BoxH = BoxB - BoxT;

	const FLinearColor BoxCol = Sample.bLockConditionMet
		? TalonTrackColors::AccentRedLock
		: (Sample.bInFov ? TalonTrackColors::AccentGreen : TalonTrackColors::AccentOrangeSoft);

	if (Sample.bLockConditionMet)
	{
		DrawOutline(BoxL, BoxT, BoxW, BoxH, 2.0f, BoxCol, LayerId + 2);
	}
	else
	{
		const float Arm = FMath::Clamp(FMath::Min(BoxW, BoxH) * 0.30f, 6.0f, 16.0f);
		const float Thick = 1.8f;
		DrawRect(BoxL, BoxT, Arm, Thick, BoxCol, LayerId + 2);
		DrawRect(BoxL, BoxT, Thick, Arm, BoxCol, LayerId + 2);
		DrawRect(BoxR - Arm, BoxT, Arm, Thick, BoxCol, LayerId + 2);
		DrawRect(BoxR - Thick, BoxT, Thick, Arm, BoxCol, LayerId + 2);
		DrawRect(BoxL, BoxB - Thick, Arm, Thick, BoxCol, LayerId + 2);
		DrawRect(BoxL, BoxB - Arm, Thick, Arm, BoxCol, LayerId + 2);
		DrawRect(BoxR - Arm, BoxB - Thick, Arm, Thick, BoxCol, LayerId + 2);
		DrawRect(BoxR - Thick, BoxB - Arm, Thick, Arm, BoxCol, LayerId + 2);
	}

	// Center '+' marker on rival target
	if (Cx >= 0.0f && Cx <= VW && Cy >= 0.0f && Cy <= VH)
	{
		DrawRect(Cx - 5.0f, Cy - 0.6f, 10.0f, 1.2f, BoxCol, LayerId + 2);
		DrawRect(Cx - 0.6f, Cy - 5.0f, 1.2f, 10.0f, BoxCol, LayerId + 2);
	}

	// Compact label: Target name & distance (+ lock progress when locking)
	const FSlateFontInfo TagFont = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FString LabelTag = Sample.bLockAchieved
		? FString::Printf(TEXT("RIVAL (GT ORACLE LOCKED %.1fs)  \u00B7  %.1f m"), Sample.ContinuousLockSec, Sample.Distance3DM)
		: (Sample.bLockConditionMet
			? FString::Printf(TEXT("RIVAL (GT ORACLE %.1f/%.1fs)  \u00B7  %.1f m"), Sample.ContinuousLockSec, Sample.RequiredLockSec, Sample.Distance3DM)
			: FString::Printf(TEXT("RIVAL  \u00B7  %.1f m"), Sample.Distance3DM));
	const FVector2D TagSz = FontMeasure->Measure(LabelTag, TagFont);
	const float TagX = FMath::Clamp(BoxL, 4.0f, VW - static_cast<float>(TagSz.X) - 10.0f);
	const float TagY = FMath::Max(4.0f, BoxT - static_cast<float>(TagSz.Y) - 6.0f);

	DrawRect(TagX - 4.0f, TagY - 2.0f, static_cast<float>(TagSz.X) + 8.0f, static_cast<float>(TagSz.Y) + 4.0f, FLinearColor(0.03f, 0.04f, 0.07f, 0.72f), LayerId + 2);
	FSlateDrawElement::MakeText(
		OutDrawElements, LayerId + 3,
		AllottedGeometry.ToPaintGeometry(FVector2f(TagSz.X + 4.0, TagSz.Y + 2.0), FSlateLayoutTransform(FVector2f(TagX, TagY))),
		LabelTag, TagFont, ESlateDrawEffect::None, BoxCol);

	// Compact lock progress bar beneath AH box only when actively locking
	if (Sample.bLockConditionMet && Sample.ContinuousLockSec > 0.0f)
	{
		const float BarW = FMath::Max(BoxW, 56.0f);
		const float BarH = 3.0f;
		const float BarX = FMath::Clamp(Cx - BarW * 0.5f, 4.0f, VW - BarW - 4.0f);
		const float BarY = FMath::Min(VH - 8.0f, BoxB + 5.0f);
		const float Frac = FMath::Clamp(Sample.ContinuousLockSec / FMath::Max(0.1f, Sample.RequiredLockSec), 0.0f, 1.0f);
		DrawRect(BarX, BarY, BarW, BarH, FLinearColor(0.05f, 0.06f, 0.09f, 0.72f), LayerId + 2);
		DrawRect(BarX, BarY, BarW * Frac, BarH, Sample.bLockAchieved ? TalonTrackColors::AccentGreen : TalonTrackColors::AccentRedLock, LayerId + 3);
	}

	return LayerId + 4;
}

// ============================================================================
// STalonTargetTrackingPanel (Redesigned Telemetry + Top Shortcuts + Controls)
// ============================================================================

void STalonTargetTrackingPanel::Construct(const FArguments& InArgs)
{
	Manager = InArgs._Manager;

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	FSlateBrush NormalBrush;
	NormalBrush.DrawAs = ESlateBrushDrawType::Box;
	NormalBrush.TintColor = FSlateColor(FLinearColor(1.0f, 1.0f, 1.0f, 1.0f));

	FSlateBrush HoverBrush = NormalBrush;
	HoverBrush.TintColor = FSlateColor(FLinearColor(1.20f, 1.20f, 1.20f, 1.0f));

	FSlateBrush PressBrush = NormalBrush;
	PressBrush.TintColor = FSlateColor(FLinearColor(0.86f, 0.86f, 0.86f, 1.0f));

	FlatGlassButtonStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
	FlatGlassButtonStyle.SetNormal(NormalBrush);
	FlatGlassButtonStyle.SetHovered(HoverBrush);
	FlatGlassButtonStyle.SetPressed(PressBrush);
	FlatGlassButtonStyle.SetNormalPadding(FMargin(8.0f, 5.0f));
	FlatGlassButtonStyle.SetPressedPadding(FMargin(8.0f, 5.5f, 8.0f, 4.5f));

	FlatPillButtonStyle = FlatGlassButtonStyle;
	FlatPillButtonStyle.SetNormalPadding(FMargin(11.0f, 5.0f));
	FlatPillButtonStyle.SetPressedPadding(FMargin(11.0f, 5.5f, 11.0f, 4.5f));

	const FSlateFontInfo FontHeader  = FCoreStyle::GetDefaultFontStyle("Bold", 10);
	const FSlateFontInfo FontSection = FCoreStyle::GetDefaultFontStyle("Bold", 7);
	const FSlateFontInfo FontValBig  = FCoreStyle::GetDefaultFontStyle("Bold", 12);
	const FSlateFontInfo FontSmall   = FCoreStyle::GetDefaultFontStyle("Regular", 8);
	const FSlateFontInfo FontBtn     = FCoreStyle::GetDefaultFontStyle("Bold", 8);
	const FSlateFontInfo FontPill    = FCoreStyle::GetDefaultFontStyle("Bold", 9);

	auto MakeDivider = [&]() -> TSharedRef<SWidget>
	{
		return SNew(SBox).HeightOverride(1.0f)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(TalonTrackColors::Hairline)
		];
	};

	auto MakeGlassButton = [&](TAttribute<FText> Label, FOnClicked OnClicked, TAttribute<FSlateColor> BgColor) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(TalonTrackColors::Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SButton)
				.ButtonStyle(&FlatGlassButtonStyle)
				.ButtonColorAndOpacity(BgColor)
				.OnClicked(OnClicked)
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(FontBtn)
					.ColorAndOpacity(TalonTrackColors::TextPrimary)
					.Justification(ETextJustify::Center)
				]
			];
	};

	auto MakeTopPillBtn = [&](TAttribute<FText> Label, FOnClicked OnClicked, bool bAccentBar) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(TalonTrackColors::Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(bAccentBar ? 2.5f : 0.0f)
					[
						SNew(SBorder)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(TalonTrackColors::AccentOrange)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(&FlatPillButtonStyle)
					.ButtonColorAndOpacity(TalonTrackColors::PillBg)
					.OnClicked(OnClicked)
					[
						SNew(STextBlock)
						.Text(Label)
						.Font(FontPill)
						.ColorAndOpacity(TalonTrackColors::TextPrimary)
					]
				]
			];
	};

	auto MakeMetricWell = [&](
		const FString& Title,
		TAttribute<FText> BigVal,
		TAttribute<FText> SubVal,
		TAttribute<FSlateColor> ValColor) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(TalonTrackColors::WellBg)
			.Padding(FMargin(8.0f, 5.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(Title))
					.Font(FontSection)
					.ColorAndOpacity(TalonTrackColors::TextSubtle)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 1)
				[
					SNew(STextBlock)
					.Text(BigVal)
					.Font(FontValBig)
					.ColorAndOpacity(ValColor)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(SubVal)
					.Font(FontSection)
					.ColorAndOpacity(TalonTrackColors::TextMuted)
				]
			];
	};

	auto WrapGlassCard = [&](TSharedRef<SWidget> Content, float Width) -> TSharedRef<SWidget>
	{
		return SNew(SBox)
			.WidthOverride(Width)
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(TalonTrackColors::Hairline)
				.Padding(FMargin(1.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox)
						.WidthOverride(2.5f)
						[
							SNew(SBorder)
							.BorderImage(WhiteBrush)
							.BorderBackgroundColor(TalonTrackColors::AccentOrange)
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						SNew(SBorder)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(TalonTrackColors::PanelBg)
						.Padding(FMargin(11.0f, 9.0f))
						[
							Content
						]
					]
				]
			];
	};

	// =========================================================================
	// LEFT PANEL — TELEMETRY (Main UAV clearly separated from Rival Target)
	// =========================================================================
	TSharedRef<SWidget> LeftTelemetryCard = WrapGlassCard(
		SNew(SVerticalBox)
		// Header: Scenario name + Simulation Time + LIVE/PAUSED badge
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STalonTargetTrackingPanel::GetScenarioHeaderText)
				.Font(FontHeader)
				.ColorAndOpacity(TalonTrackColors::AccentOrange)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STalonTargetTrackingPanel::GetScenarioStateText)
				.Font(FontSection)
				.ColorAndOpacity(this, &STalonTargetTrackingPanel::GetScenarioStateColor)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]

		// SECTION 1: MAIN AIRCRAFT (clearly distinguished in cyan)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("MAIN UAV  \u00B7  TALON-1400")))
			.Font(FontSection)
			.ColorAndOpacity(TalonTrackColors::AccentCyanMain)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
		[
			SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(TalonTrackColors::WellBg)
			.Padding(FMargin(8.0f, 5.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &STalonTargetTrackingPanel::GetMainSpeedText)
					.Font(FontValBig)
					.ColorAndOpacity(TalonTrackColors::AccentCyanMain)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)
				[
					SNew(STextBlock)
					.Text(this, &STalonTargetTrackingPanel::GetMainStateSubText)
					.Font(FontSection)
					.ColorAndOpacity(TalonTrackColors::TextMuted)
				]
			]
		]

		// SECTION 2: RIVAL TARGET (clearly distinguished in crimson/red)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("RIVAL TARGET  \u00B7  IMX477 TRACKING")))
				.Font(FontSection)
				.ColorAndOpacity(TalonTrackColors::AccentRivalRed)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STalonTargetTrackingPanel::GetVisibilityBadgeText)
				.Font(FontSection)
				.ColorAndOpacity(this, &STalonTargetTrackingPanel::GetVisibilityBadgeColor)
			]
		]
		// Row A: Target Distance (3D / Horiz / Vert) + Target Pixel Size & Occupancy %
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 6, 0)
			[
				MakeMetricWell(
					TEXT("DISTANCE (3D)"),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetDistance3DText),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetDistanceHVText),
					TalonTrackColors::TextPrimary)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeMetricWell(
					TEXT("TARGET SIZE / OCC"),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTargetSizeText),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTargetSizeSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetTargetSizeColor))
			]
		]
		// Row B: Lock Duration (X.X / 4.0 s) + Camera 4K Pixel Coords
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 6, 0)
			[
				MakeMetricWell(
					TEXT("GT ORACLE LOCK DURATION"),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetLockDurationText),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetLockSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetLockColor))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakeMetricWell(
					TEXT("IMX477 4K PIXEL"),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetPixelCoordsText),
					TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetPixelCoordsSubText),
					TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetPixelCoordsColor))
			]
		],
		304.0f);

	// =========================================================================
	// RIGHT PANEL — SIMPLIFIED SCENARIO CONTROLS (Toggled with HUD via H)
	// =========================================================================
	TSharedRef<SWidget> RightControlsDrawer =
		WrapGlassCard(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("SCENARIO CONTROLS")))
					.Font(FontHeader)
					.ColorAndOpacity(TalonTrackColors::AccentOrange)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("[H] HUD")))
					.Font(FontSection)
					.ColorAndOpacity(TalonTrackColors::TextSubtle)
				]
			]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]

				// Simulation Start/Pause + Reset
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.25f).Padding(0, 0, 5, 0)
					[
						MakeGlassButton(
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetScenarioToggleLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleScenarioClicked),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetScenarioButtonColor))
					]
					+ SHorizontalBox::Slot().FillWidth(0.85f)
					[
						MakeGlassButton(
							FText::FromString(TEXT("Reset Sim")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnResetScenarioClicked),
							TalonTrackColors::BtnGlass)
					]
				]
				// Rival Pause/Resume + Reset Rival
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 5, 0)
					[
						MakeGlassButton(
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetRivalToggleLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleRivalClicked),
							TalonTrackColors::BtnGlass)
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						MakeGlassButton(
							FText::FromString(TEXT("Reset Rival")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnResetRivalClicked),
							TalonTrackColors::BtnGlass)
					]
				]

				// 5 Repeatable Scenario Presets
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("SCENARIO PRESETS")))
					.Font(FontSection)
					.ColorAndOpacity(TalonTrackColors::TextSubtle)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("Close Follow")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectRouteClicked, ETalonTargetRoutePreset::CloseFollow),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetRouteButtonColor, ETalonTargetRoutePreset::CloseFollow))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						MakeGlassButton(
							FText::FromString(TEXT("Approach")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectRouteClicked, ETalonTargetRoutePreset::Approach),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetRouteButtonColor, ETalonTargetRoutePreset::Approach))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("Lateral Pass")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectRouteClicked, ETalonTargetRoutePreset::LateralPass),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetRouteButtonColor, ETalonTargetRoutePreset::LateralPass))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						MakeGlassButton(
							FText::FromString(TEXT("Distant Target")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectRouteClicked, ETalonTargetRoutePreset::DistantTarget),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetRouteButtonColor, ETalonTargetRoutePreset::DistantTarget))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					MakeGlassButton(
						FText::FromString(TEXT("Exit & Re-enter")),
						FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectRouteClicked, ETalonTargetRoutePreset::ExitAndReenter),
						TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetRouteButtonColor, ETalonTargetRoutePreset::ExitAndReenter))
				]

				// Discrete one-click Rival Speed & Altitude preset chips (repeatable, zero slider fiddling)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(STextBlock)
					.Text(this, &STalonTargetTrackingPanel::GetSpeedLabelText)
					.Font(FontSmall)
					.ColorAndOpacity(TalonTrackColors::TextPrimary)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("6")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 6.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 6.0f))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("9")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 9.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 9.0f))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("12")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 12.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 12.0f))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						MakeGlassButton(
							FText::FromString(TEXT("16")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectSpeedPresetClicked, 16.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetSpeedPresetButtonColor, 16.0f))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
				[
					SNew(STextBlock)
					.Text(this, &STalonTargetTrackingPanel::GetAltOffsetLabelText)
					.Font(FontSmall)
					.ColorAndOpacity(TalonTrackColors::TextMuted)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("-5m")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, -5.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, -5.0f))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("0m")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, 0.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, 0.0f))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 3, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("+10m")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, 10.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, 10.0f))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						MakeGlassButton(
							FText::FromString(TEXT("+20m")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnSelectAltPresetClicked, 20.0f),
							TAttribute<FSlateColor>::CreateSP(this, &STalonTargetTrackingPanel::GetAltPresetButtonColor, 20.0f))
					]
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[ MakeDivider() ]

				// Scenario Time, Automatic Recording Status & Optional Manual 4K Raw Frame
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(STextBlock)
					.Text(this, &STalonTargetTrackingPanel::GetRightTimeAndLogText)
					.Font(FontBtn)
					.ColorAndOpacity(this, &STalonTargetTrackingPanel::GetRightLogColor)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 4, 0)
					[
						MakeGlassButton(
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTrailsLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleTrailsClicked),
							TalonTrackColors::BtnGlass)
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						MakeGlassButton(
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetAutoReengageLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleAutoReengageClicked),
							TalonTrackColors::BtnGlass)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.1f).Padding(0, 0, 4, 0)
					[
						MakeGlassButton(
							FText::FromString(TEXT("4K Raw + YOLO")),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnCapture4KRawClicked),
							TalonTrackColors::BtnGlass)
					]
					+ SHorizontalBox::Slot().FillWidth(0.9f)
					[
						MakeGlassButton(
							TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetReticleLabel),
							FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleReticleClicked),
							TalonTrackColors::BtnGlass)
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &STalonTargetTrackingPanel::GetFooterStatusText)
					.Font(FontSection)
					.ColorAndOpacity(TalonTrackColors::TextSubtle)
					.AutoWrapText(true)
				],
				264.0f);

	// =========================================================================
	// TOP — SHORTCUTS (C Camera, SPACE Pause, T Target Overlay, H HUD)
	// =========================================================================
	TSharedRef<SWidget> TopCenterBar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			MakeTopPillBtn(
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTopCameraPillText),
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleCameraClicked),
				true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			MakeTopPillBtn(
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTopPlayPillText),
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleScenarioClicked),
				false)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
		[
			MakeTopPillBtn(
				TAttribute<FText>::CreateSP(this, &STalonTargetTrackingPanel::GetTopTargetOverlayPillText),
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleReticleClicked),
				false)
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			MakeTopPillBtn(
				FText::FromString(TEXT("H \u00B7 HUD")),
				FOnClicked::CreateSP(this, &STalonTargetTrackingPanel::OnToggleHudClicked),
				false)
		];

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.0f, 16.0f, 0.0f, 0.0f))
		[
			TopCenterBar
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(FMargin(18.0f, 18.0f, 0.0f, 0.0f))
		[
			LeftTelemetryCard
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.0f, 18.0f, 18.0f, 0.0f))
		[
			RightControlsDrawer
		]
	];
}

FText STalonTargetTrackingPanel::GetTopCameraPillText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("C \u00B7 IMX477 NOSE"));
	switch (Mgr->GetCameraMode())
	{
	case ETalonTrackingCameraMode::ChaseCam:    return FText::FromString(TEXT("C \u00B7 CHASE CAM"));
	case ETalonTrackingCameraMode::AirToAirCam: return FText::FromString(TEXT("C \u00B7 AIR-TO-AIR"));
	default:                                    return FText::FromString(TEXT("C \u00B7 IMX477 NOSE"));
	}
}

FText STalonTargetTrackingPanel::GetTopPlayPillText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsScenarioRunning())
		? FText::FromString(TEXT("SPACE \u00B7 PAUSE"))
		: FText::FromString(TEXT("SPACE \u00B7 START"));
}

FText STalonTargetTrackingPanel::GetTopTargetOverlayPillText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->bShowViewportReticle)
		? FText::FromString(TEXT("T \u00B7 TARGET BOX: ON"))
		: FText::FromString(TEXT("T \u00B7 TARGET BOX: OFF"));
}

FText STalonTargetTrackingPanel::GetScenarioHeaderText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("TARGET TRACKING"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	return FText::FromString(FString::Printf(TEXT("%s  \u00B7  T+%.1fs"),
		*S.RoutePresetName.ToUpper(), S.SimTimeSec));
}

FText STalonTargetTrackingPanel::GetScenarioStateText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("OFFLINE"));
	return Mgr->IsScenarioRunning() ? FText::FromString(TEXT("LIVE")) : FText::FromString(TEXT("PAUSED"));
}

FSlateColor STalonTargetTrackingPanel::GetScenarioStateColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsScenarioRunning())
		? FSlateColor(TalonTrackColors::AccentGreen)
		: FSlateColor(TalonTrackColors::TextSubtle);
}

FText STalonTargetTrackingPanel::GetMainSpeedText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	return FText::FromString(FString::Printf(TEXT("%.1f m/s  (%.0f km/h)"), S.MainSpeedMps, S.MainSpeedMps * 3.6f));
}

FText STalonTargetTrackingPanel::GetMainStateSubText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	const TCHAR* LinkStr = S.bJsbsimConnected ? TEXT("JSBSim LIVE") : TEXT("Standby Rail");
	return FText::FromString(FString::Printf(TEXT("Alt: %.1f m  |  Hdg: %.0f\u00B0  |  %s"),
		S.MainPosNedM.Z, FMath::Fmod(S.MainRotDeg.Yaw + 360.0, 360.0), LinkStr));
}

FText STalonTargetTrackingPanel::GetVisibilityBadgeText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (S.bLockAchieved) return FText::FromString(TEXT("ORACLE LOCKED"));
	if (S.bLockConditionMet) return FText::FromString(TEXT("ORACLE LOCKING"));
	if (S.bInHitZoneAV) return FText::FromString(TEXT("IN AV"));
	if (S.bInFov) return FText::FromString(TEXT("IN FOV"));
	if (S.bPartiallyInFov) return FText::FromString(TEXT("PARTIAL"));
	if (!S.bInFrontOfCamera) return FText::FromString(TEXT("LOST (BEHIND)"));
	return FText::FromString(TEXT("OUT OF FRAME"));
}

FSlateColor STalonTargetTrackingPanel::GetVisibilityBadgeColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FSlateColor(TalonTrackColors::TextSubtle);
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (S.bLockAchieved || S.bInHitZoneAV) return FSlateColor(TalonTrackColors::AccentGreen);
	if (S.bLockConditionMet) return FSlateColor(TalonTrackColors::AccentRedLock);
	if (S.bInFov) return FSlateColor(TalonTrackColors::AccentCyanMain);
	if (S.bPartiallyInFov) return FSlateColor(TalonTrackColors::AccentOrangeSoft);
	return FSlateColor(TalonTrackColors::AccentRivalRed);
}

FText STalonTargetTrackingPanel::GetDistance3DText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.1f m"), Mgr->GetLatestSample().Distance3DM));
}

FText STalonTargetTrackingPanel::GetDistanceHVText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	return FText::FromString(FString::Printf(TEXT("H: %.1fm | V: %+.1fm"), S.HorizontalDistanceM, S.VerticalDistanceM));
}

FText STalonTargetTrackingPanel::GetTargetSizeText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (!S.bPartiallyInFov) return FText::FromString(TEXT("--"));
	return FText::FromString(FString::Printf(TEXT("%.0fx%.0f px"), S.BBoxSizePx4K.X, S.BBoxSizePx4K.Y));
}

FText STalonTargetTrackingPanel::GetTargetSizeSubText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (!S.bPartiallyInFov) return FText::FromString(TEXT("Occ: 0.0%"));
	return FText::FromString(FString::Printf(TEXT("GT span %.1f%% | area %.2f%%"), S.BBoxMaxPct, S.BBoxAreaPct));
}

FSlateColor STalonTargetTrackingPanel::GetTargetSizeColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FSlateColor(TalonTrackColors::TextSubtle);
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (S.bMeetsSize6Pct) return FSlateColor(TalonTrackColors::AccentGreen);
	if (S.bMeetsSize5Pct) return FSlateColor(TalonTrackColors::AccentOrangeSoft);
	return FSlateColor(TalonTrackColors::TextPrimary);
}

FText STalonTargetTrackingPanel::GetLockDurationText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("0.0 / 4.0 s"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	return FText::FromString(FString::Printf(TEXT("%.1f / %.1f s"), S.ContinuousLockSec, S.RequiredLockSec));
}

FText STalonTargetTrackingPanel::GetLockSubText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	return FText::FromString(FString::Printf(TEXT("Locks: %d | Spd %.0fm/s"),
		Mgr->GetCompletedLockCount(), S.TargetSpeedMps));
}

FSlateColor STalonTargetTrackingPanel::GetLockColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FSlateColor(TalonTrackColors::TextSubtle);
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (S.bLockAchieved) return FSlateColor(TalonTrackColors::AccentGreen);
	if (S.bLockConditionMet) return FSlateColor(TalonTrackColors::AccentOrangeSoft);
	return FSlateColor(TalonTrackColors::TextPrimary);
}

FText STalonTargetTrackingPanel::GetPixelCoordsText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (!S.bInFrontOfCamera || !S.bPartiallyInFov)
	{
		return FText::FromString(TEXT("--, --"));
	}
	return FText::FromString(FString::Printf(TEXT("%.0f, %.0f"), S.PixelDistorted4K.X, S.PixelDistorted4K.Y));
}

FText STalonTargetTrackingPanel::GetPixelCoordsSubText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (!S.bInFrontOfCamera)
	{
		return FText::FromString(TEXT("Behind sensor"));
	}
	return FText::FromString(FString::Printf(TEXT("UV (%.2f, %.2f) | Az %+.0f\u00B0"),
		S.DistortedUv.X, S.DistortedUv.Y, S.AzimuthDeg));
}

FSlateColor STalonTargetTrackingPanel::GetPixelCoordsColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FSlateColor(TalonTrackColors::TextSubtle);
	const FTalonTargetGroundTruthSample S = Mgr->GetLatestSample();
	if (S.bInFov) return FSlateColor(TalonTrackColors::AccentGreen);
	if (S.bPartiallyInFov) return FSlateColor(TalonTrackColors::AccentOrangeSoft);
	return FSlateColor(TalonTrackColors::TextSubtle);
}

FText STalonTargetTrackingPanel::GetScenarioToggleLabel() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsScenarioRunning())
		? FText::FromString(TEXT("Pause Sim"))
		: FText::FromString(TEXT("Start Sim"));
}

FSlateColor STalonTargetTrackingPanel::GetScenarioButtonColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsScenarioRunning())
		? FSlateColor(TalonTrackColors::BtnActive)
		: FSlateColor(TalonTrackColors::BtnGreen);
}

FText STalonTargetTrackingPanel::GetRivalToggleLabel() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsRivalMoving())
		? FText::FromString(TEXT("Pause Rival"))
		: FText::FromString(TEXT("Resume Rival"));
}

FSlateColor STalonTargetTrackingPanel::GetRouteButtonColor(ETalonTargetRoutePreset Preset) const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->GetRivalRoutePreset() == Preset)
		? FSlateColor(TalonTrackColors::BtnActive)
		: FSlateColor(TalonTrackColors::BtnGlass);
}

FText STalonTargetTrackingPanel::GetSpeedLabelText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	const float Spd = Mgr ? Mgr->GetRivalSpeedMps() : 16.0f;
	return FText::FromString(FString::Printf(TEXT("Rival Speed (m/s): %.0f m/s (%.0f km/h)"), Spd, Spd * 3.6f));
}

FSlateColor STalonTargetTrackingPanel::GetSpeedPresetButtonColor(float TargetSpeedMps) const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	const float Spd = Mgr ? Mgr->GetRivalSpeedMps() : 9.0f;
	return (FMath::Abs(Spd - TargetSpeedMps) < 1.3f)
		? FSlateColor(TalonTrackColors::BtnActive)
		: FSlateColor(TalonTrackColors::BtnGlass);
}

FText STalonTargetTrackingPanel::GetAltOffsetLabelText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	const float Off = Mgr ? Mgr->GetRivalAltitudeOffsetM() : 0.0f;
	return FText::FromString(FString::Printf(TEXT("Rival Altitude Offset: %+.0f m"), Off));
}

FSlateColor STalonTargetTrackingPanel::GetAltPresetButtonColor(float TargetOffsetM) const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	const float Off = Mgr ? Mgr->GetRivalAltitudeOffsetM() : 0.0f;
	return (FMath::Abs(Off - TargetOffsetM) < 1.0f)
		? FSlateColor(TalonTrackColors::BtnActive)
		: FSlateColor(TalonTrackColors::BtnGlass);
}

FText STalonTargetTrackingPanel::GetReticleLabel() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->bShowViewportReticle)
		? FText::FromString(TEXT("Box [T]: ON"))
		: FText::FromString(TEXT("Box [T]: OFF"));
}

FText STalonTargetTrackingPanel::GetTrailsLabel() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsFlightTrailsEnabled())
		? FText::FromString(TEXT("Trails: ON"))
		: FText::FromString(TEXT("Trails: OFF"));
}

FText STalonTargetTrackingPanel::GetAutoReengageLabel() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return (Mgr && Mgr->IsAutoReengageEnabled())
		? FText::FromString(TEXT("Re-engage: ON"))
		: FText::FromString(TEXT("Re-engage: OFF"));
}

FText STalonTargetTrackingPanel::GetRightTimeAndLogText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (!Mgr) return FText::FromString(TEXT("--"));
	if (Mgr->IsLoggingActive())
	{
		return FText::FromString(FString::Printf(TEXT("T+%.1fs  \u00B7  AUTO-REC (%d rows, %d ev)"),
			Mgr->GetScenarioSimTimeSec(), Mgr->GetLoggedSampleCount(), Mgr->GetLoggedEventCount()));
	}
	if (Mgr->GetLoggedSampleCount() > 0)
	{
		return FText::FromString(FString::Printf(TEXT("T+%.1fs  \u00B7  SAVED (%d rows)"),
			Mgr->GetScenarioSimTimeSec(), Mgr->GetLoggedSampleCount()));
	}
	return FText::FromString(FString::Printf(TEXT("T+%.1fs  \u00B7  AUTO-LOG READY"), Mgr->GetScenarioSimTimeSec()));
}

FSlateColor STalonTargetTrackingPanel::GetRightLogColor() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	if (Mgr && Mgr->IsLoggingActive())
	{
		return FSlateColor(TalonTrackColors::AccentGreen);
	}
	return FSlateColor(TalonTrackColors::TextMuted);
}

FText STalonTargetTrackingPanel::GetFooterStatusText() const
{
	const ATalonTargetTrackingManager* Mgr = Manager.Get();
	return Mgr ? FText::FromString(Mgr->GetLastStatusMessage()) : FText::FromString(TEXT("Ready"));
}

FReply STalonTargetTrackingPanel::OnToggleScenarioClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ToggleScenarioRunning();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnResetScenarioClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ResetScenario();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnToggleRivalClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get())
	{
		if (Mgr->IsRivalMoving()) Mgr->StopRival();
		else Mgr->StartRival();
	}
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnResetRivalClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ResetRivalToStart();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnSelectRouteClicked(ETalonTargetRoutePreset Preset)
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->SetRivalRoutePreset(Preset);
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnSelectSpeedPresetClicked(float TargetSpeedMps)
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get())
	{
		Mgr->SetRivalSpeedMps(TargetSpeedMps);
	}
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnSelectAltPresetClicked(float TargetOffsetM)
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get())
	{
		Mgr->SetRivalAltitudeOffsetM(TargetOffsetM);
	}
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnCapture4KRawClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->CaptureFullResRawSnapshot();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnToggleReticleClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ToggleViewportReticle();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnToggleTrailsClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ToggleFlightTrails();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnToggleAutoReengageClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ToggleAutoReengage();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnToggleCameraClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ToggleCameraView();
	return FReply::Handled();
}

FReply STalonTargetTrackingPanel::OnToggleHudClicked()
{
	if (ATalonTargetTrackingManager* Mgr = Manager.Get()) Mgr->ToggleHudVisibility();
	return FReply::Handled();
}
