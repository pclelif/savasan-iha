#pragma once

#include "CoreMinimal.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/**
 * Shared Competition-Broadcast / Aviation OSD Design System for all Talon 1400 scenes.
 *
 * Design principles:
 *  - Minimalist, ultra-clean default OSD (slim top status bar + slim bottom telemetry strip)
 *    modeled after real TEKNOFEST Savasan IHA competition video feeds.
 *  - Zero permanent walls of buttons: all developer/scenario tools live inside a single
 *    collapsible glass drawer toggled via [TAB] or the top [TOOLS] pill (closed by default).
 *  - Consistent typography, dark-slate translucent glass, hairline borders, and short English
 *    aviation terminology (IAS, ALT, HDG, RNG, LOCK, SEARCH, DIVE, QR, NZ, HSS).
 */
namespace TalonOsdStyle
{
	// Translucent aviation glass surfaces
	static const FLinearColor BarBg(0.03f, 0.04f, 0.06f, 0.50f);
	static const FLinearColor DrawerBg(0.04f, 0.05f, 0.08f, 0.78f);
	static const FLinearColor WellBg(0.02f, 0.03f, 0.05f, 0.52f);
	static const FLinearColor Hairline(1.0f, 1.0f, 1.0f, 0.14f);
	static const FLinearColor SepLine(1.0f, 1.0f, 1.0f, 0.22f);

	// Crisp high-legibility text hierarchy
	static const FLinearColor TextPrimary(0.96f, 0.98f, 1.00f, 0.98f);
	static const FLinearColor TextMuted(0.76f, 0.82f, 0.88f, 0.90f);
	static const FLinearColor TextDim(0.58f, 0.65f, 0.74f, 0.84f);

	// Semantic aviation & competition colors
	static const FLinearColor Accent      = FLinearColor::FromSRGBColor(FColor(0xF2, 0x6A, 0x1B, 0xFF)); // SAS Talon Orange
	static const FLinearColor Amber       = FLinearColor::FromSRGBColor(FColor(0xFF, 0xB8, 0x4D, 0xFF)); // Search / Caution
	static const FLinearColor Cyan        = FLinearColor::FromSRGBColor(FColor(0x56, 0xC8, 0xFF, 0xFF)); // Track / Scan / Telemetry
	static const FLinearColor Green       = FLinearColor::FromSRGBColor(FColor(0x2E, 0xCC, 0x71, 0xFF)); // Locked / Valid / OK
	static const FLinearColor LockRed     = FLinearColor::FromSRGBColor(FColor(0xFF, 0x00, 0x00, 0xFF)); // Exact Sartname #FF0000
	static const FLinearColor AlertRed    = FLinearColor::FromSRGBColor(FColor(0xFF, 0x4D, 0x4F, 0xFF)); // Abort / Violation
	static const FLinearColor Rival2Blue  = FLinearColor::FromSRGBColor(FColor(0x4A, 0x9B, 0xFF, 0xFF));

	// Drawer & pill interactive states
	static const FLinearColor BtnIdle(0.10f, 0.13f, 0.19f, 0.72f);
	static const FLinearColor BtnActive(0.95f, 0.42f, 0.11f, 0.88f);
	static const FLinearColor BtnSelected(0.16f, 0.42f, 0.58f, 0.86f);
	static const FLinearColor BtnGreen(0.14f, 0.56f, 0.34f, 0.86f);

	inline void InitFlatButtonStyles(FButtonStyle& OutBtnStyle, FButtonStyle& OutPillStyle)
	{
		FSlateBrush NormBrush;
		NormBrush.DrawAs = ESlateBrushDrawType::Box;
		NormBrush.TintColor = FSlateColor(FLinearColor::White);

		FSlateBrush HovBrush = NormBrush;
		HovBrush.TintColor = FSlateColor(FLinearColor(1.22f, 1.22f, 1.22f, 1.0f));

		FSlateBrush PrsBrush = NormBrush;
		PrsBrush.TintColor = FSlateColor(FLinearColor(0.84f, 0.84f, 0.84f, 1.0f));

		OutBtnStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
		OutBtnStyle.SetNormal(NormBrush);
		OutBtnStyle.SetHovered(HovBrush);
		OutBtnStyle.SetPressed(PrsBrush);
		OutBtnStyle.SetNormalPadding(FMargin(8.0f, 5.0f));
		OutBtnStyle.SetPressedPadding(FMargin(8.0f, 5.5f, 8.0f, 4.5f));

		OutPillStyle = OutBtnStyle;
		OutPillStyle.SetNormalPadding(FMargin(10.0f, 4.5f));
		OutPillStyle.SetPressedPadding(FMargin(10.0f, 5.0f, 10.0f, 4.0f));
	}

	inline TSharedRef<SWidget> MakeDivider()
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		return SNew(SBox).HeightOverride(1.0f)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(Hairline)
		];
	}

	inline TSharedRef<SWidget> MakeVertSep()
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		return SNew(SBox).WidthOverride(1.0f).HeightOverride(13.0f)
		[
			SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(SepLine)
		];
	}

	inline TSharedRef<SWidget> MakeOsdPill(TSharedRef<SWidget> Inner, TAttribute<FSlateColor> RailColor)
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(2.5f)
					[
						SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(RailColor)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(BarBg)
					.Padding(FMargin(10.0f, 4.5f))
					[
						Inner
					]
				]
			];
	}

	inline TSharedRef<SWidget> MakeOsdPillButton(
		const FButtonStyle* PillStyle,
		TAttribute<FText> Label,
		TAttribute<FSlateColor> TextColor,
		FOnClicked OnClicked,
		TAttribute<FSlateColor> RailColor = FSlateColor(FLinearColor::Transparent),
		bool bShowRail = false,
		TAttribute<FSlateColor> BgColor = FSlateColor(BarBg))
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FSlateFontInfo FontPill = FCoreStyle::GetDefaultFontStyle("Bold", 9);

		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(bShowRail ? 2.5f : 0.0f)
					[
						SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(RailColor)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.IsFocusable(false)
					.ButtonStyle(PillStyle)
					.ButtonColorAndOpacity(BgColor)
					.OnClicked(OnClicked)
					[
						SNew(STextBlock)
						.Text(Label)
						.Font(FontPill)
						.ColorAndOpacity(TextColor)
					]
				]
			];
	}

	inline TSharedRef<SWidget> MakeDrawerButton(
		const FButtonStyle* BtnStyle,
		TAttribute<FText> Label,
		FOnClicked OnClicked,
		TAttribute<FSlateColor> BgColor,
		TAttribute<bool> bEnabled = true)
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FSlateFontInfo FontBtn = FCoreStyle::GetDefaultFontStyle("Bold", 8);

		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SButton)
				.IsFocusable(false)
				.ButtonStyle(BtnStyle)
				.ButtonColorAndOpacity(BgColor)
				.IsEnabled(bEnabled)
				.OnClicked(OnClicked)
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(FontBtn)
					.ColorAndOpacity(TextPrimary)
					.Justification(ETextJustify::Center)
				]
			];
	}

	inline TSharedRef<SWidget> MakeOsdDatum(
		const FString& KeyLabel,
		TAttribute<FText> ValueText,
		TAttribute<FSlateColor> ValueColor = FSlateColor(TextPrimary))
	{
		const FSlateFontInfo FontKey = FCoreStyle::GetDefaultFontStyle("Bold", 7);
		const FSlateFontInfo FontVal = FCoreStyle::GetDefaultFontStyle("Bold", 9);

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
			[
				SNew(STextBlock)
				.Text(FText::FromString(KeyLabel))
				.Font(FontKey)
				.ColorAndOpacity(TextDim)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(ValueText)
				.Font(FontVal)
				.ColorAndOpacity(ValueColor)
			];
	}

	inline TSharedRef<SWidget> WrapBottomStrip(TSharedRef<SWidget> Content)
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		return SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SBorder)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(BarBg)
				.Padding(FMargin(12.0f, 5.5f))
				[
					Content
				]
			];
	}

	inline TSharedRef<SWidget> WrapToolsDrawer(
		const FString& Title,
		TSharedRef<SWidget> Content,
		float Width = 232.0f,
		const FButtonStyle* /*CloseBtnStyle*/ = nullptr,
		FOnClicked /*OnCloseClicked*/ = FOnClicked())
	{
		const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FSlateFontInfo FontHdr = FCoreStyle::GetDefaultFontStyle("Bold", 9);
		const FSlateFontInfo FontKey = FCoreStyle::GetDefaultFontStyle("Bold", 7);

		return SNew(SBox).WidthOverride(Width)
		[
			SNew(SBorder)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(Hairline)
			.Padding(FMargin(1.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(2.5f)
					[
						SNew(SBorder).BorderImage(WhiteBrush).BorderBackgroundColor(Accent)
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SBorder)
					.BorderImage(WhiteBrush)
					.BorderBackgroundColor(DrawerBg)
					.Padding(FMargin(10.0f, 8.0f))
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
							[
								SNew(STextBlock).Text(FText::FromString(Title)).Font(FontHdr).ColorAndOpacity(Accent)
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(STextBlock).Text(FText::FromString(TEXT("TAB"))).Font(FontKey).ColorAndOpacity(TextDim)
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)[ MakeDivider() ]
						+ SVerticalBox::Slot().AutoHeight()[ Content ]
					]
				]
			]
		];
	}
}
