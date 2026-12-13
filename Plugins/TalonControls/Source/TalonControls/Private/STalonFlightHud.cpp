#include "STalonFlightHud.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace
{
	float SnapZero(float V)
	{
		return FMath::Abs(V) < 0.05f ? 0.0f : V;
	}

	FString FormatDegCompact(float Deg)
	{
		const float V = SnapZero(Deg);
		if (V > 0.0f) return FString::Printf(TEXT("+%.0f\u00B0"), V);
		return FString::Printf(TEXT("%.0f\u00B0"), V);
	}

	FLinearColor SurfaceColorForDeflection(float Deg, float MaxDeg)
	{
		const float Norm = FMath::Clamp(FMath::Abs(Deg) / FMath::Max(1.0f, MaxDeg), 0.0f, 1.0f);
		const FLinearColor Neutral(0.70f, 0.76f, 0.83f, 0.48f);
		if (Norm < 0.02f)
		{
			return Neutral;
		}
		// Cohesive Talon orange palette: deep Talon orange for TE down (+deg), warm bright amber for TE up (-deg)
		const FLinearColor DownCol(0.98f, 0.48f, 0.13f, 0.98f);
		const FLinearColor UpCol(1.00f, 0.77f, 0.42f, 0.96f);
		return FMath::Lerp(Neutral, Deg > 0.0f ? DownCol : UpCol, 0.40f + 0.60f * Norm);
	}
}

void STalonFlightHud::Construct(const FArguments& InArgs)
{
	SetVisibility(EVisibility::HitTestInvisible);
}

void STalonFlightHud::SetTelemetry(const FTalonHudTelemetry& InTelemetry)
{
	Telemetry = InTelemetry;
}

FVector2D STalonFlightHud::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(640.0, 480.0);
}

int32 STalonFlightHud::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	const FVector2D ViewSize = AllottedGeometry.GetLocalSize();
	if (ViewSize.X < 320.0 || ViewSize.Y < 260.0)
	{
		return LayerId;
	}

	const float VW = static_cast<float>(ViewSize.X);
	const float VH = static_cast<float>(ViewSize.Y);

	// Clamp HUD layout strictly inside the rendered camera frame (excluding black letterbox/pillarbox bars)
	float SafeX = 0.0f;
	float SafeY = 0.0f;
	float SafeW = VW;
	float SafeH = VH;
	if (Telemetry.CameraAspectRatio > 0.01f)
	{
		const float ViewAspect = VW / FMath::Max(1.0f, VH);
		if (ViewAspect < Telemetry.CameraAspectRatio)
		{
			SafeH = VW / Telemetry.CameraAspectRatio;
			SafeY = (VH - SafeH) * 0.5f;
		}
		else if (ViewAspect > Telemetry.CameraAspectRatio)
		{
			SafeW = VH * Telemetry.CameraAspectRatio;
			SafeX = (VW - SafeW) * 0.5f;
		}
	}

	const float S = FMath::Clamp(FMath::Min(SafeW / 900.0f, SafeH / 500.0f), 0.76f, 1.16f);
	auto PS = [&](float Dim) -> float { return Dim * S; };

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	const FSlateFontInfo FontHeader = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(8, FMath::RoundToInt(10.5f * S)));
	const FSlateFontInfo FontSection = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(7, FMath::RoundToInt(7.5f * S)));
	const FSlateFontInfo FontMicroBold = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(7, FMath::RoundToInt(8.5f * S)));
	const FSlateFontInfo FontRpmBig = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(12, FMath::RoundToInt(18.0f * S)));
	const FSlateFontInfo FontRpmUnit = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(7, FMath::RoundToInt(7.5f * S)));

	// Light translucent engineering glass (~0.46 opacity) with crisp borders and Talon orange accents
	const FLinearColor PanelBg(0.05f, 0.06f, 0.09f, 0.46f);
	const FLinearColor WellBg(0.02f, 0.03f, 0.05f, 0.36f);
	const FLinearColor Hairline(1.0f, 1.0f, 1.0f, 0.18f);
	const FLinearColor BracketCol(1.0f, 1.0f, 1.0f, 0.54f);
	const FLinearColor TextPrimary(0.96f, 0.98f, 1.00f, 0.98f);
	const FLinearColor TextMuted(0.78f, 0.83f, 0.89f, 0.92f);
	const FLinearColor TextSubtle(0.66f, 0.72f, 0.80f, 0.90f);
	const FLinearColor AccentOrange = FLinearColor::FromSRGBColor(FColor(0xF2, 0x6A, 0x1B, 0xFF));
	const FLinearColor AccentOrangeSoft = FLinearColor::FromSRGBColor(FColor(0xFF, 0xA8, 0x4C, 0xFF));
	const FLinearColor AccentOrangeGlow(AccentOrange.R, AccentOrange.G, AccentOrange.B, 0.34f);

	auto DrawBox = [&](float X, float Y, float W, float H, const FLinearColor& Col, int32 Layer)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))),
			WhiteBrush, ESlateDrawEffect::None, Col);
	};

	auto DrawLines = [&](const TArray<FVector2D>& Pts, const FLinearColor& Col, float Thickness, int32 Layer)
	{
		if (Pts.Num() >= 2)
		{
			FSlateDrawElement::MakeLines(
				OutDrawElements, Layer,
				AllottedGeometry.ToPaintGeometry(),
				Pts, ESlateDrawEffect::None, Col, true, Thickness);
		}
	};

	auto DrawSeg = [&](float X0, float Y0, float X1, float Y1, const FLinearColor& Col, float Thickness, int32 Layer)
	{
		TArray<FVector2D> Pts;
		Pts.Add(FVector2D(X0, Y0));
		Pts.Add(FVector2D(X1, Y1));
		DrawLines(Pts, Col, Thickness, Layer);
	};

	auto DrawTextAt = [&](const FString& Str, float X, float Y, const FSlateFontInfo& Font, const FLinearColor& Col, int32 Layer)
	{
		const FVector2D Sz = FontMeasure->Measure(Str, Font);
		FSlateDrawElement::MakeText(
			OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(FVector2f(Sz.X + 4.0, Sz.Y + 2.0), FSlateLayoutTransform(FVector2f(X, Y))),
			Str, Font, ESlateDrawEffect::None, Col);
		return Sz;
	};

	auto DrawTextCentered = [&](const FString& Str, float CenterX, float Y, const FSlateFontInfo& Font, const FLinearColor& Col, int32 Layer)
	{
		const FVector2D Sz = FontMeasure->Measure(Str, Font);
		DrawTextAt(Str, CenterX - static_cast<float>(Sz.X) * 0.5f, Y, Font, Col, Layer);
	};

	auto DrawTextRight = [&](const FString& Str, float RightX, float Y, const FSlateFontInfo& Font, const FLinearColor& Col, int32 Layer)
	{
		const FVector2D Sz = FontMeasure->Measure(Str, Font);
		DrawTextAt(Str, RightX - static_cast<float>(Sz.X), Y, Font, Col, Layer);
	};

	auto DrawCornerBrackets = [&](float X, float Y, float W, float H, float Arm, const FLinearColor& Col, int32 Layer)
	{
		DrawLines({ FVector2D(X, Y + Arm), FVector2D(X, Y), FVector2D(X + Arm, Y) }, Col, 1.3f, Layer);
		DrawLines({ FVector2D(X + W - Arm, Y), FVector2D(X + W, Y), FVector2D(X + W, Y + Arm) }, Col, 1.3f, Layer);
		DrawLines({ FVector2D(X, Y + H - Arm), FVector2D(X, Y + H), FVector2D(X + Arm, Y + H) }, Col, 1.3f, Layer);
		DrawLines({ FVector2D(X + W - Arm, Y + H), FVector2D(X + W, Y + H), FVector2D(X + W, Y + H - Arm) }, Col, 1.3f, Layer);
	};

	auto DrawTechPanel = [&](float X, float Y, float W, float H, float BracketArm)
	{
		DrawBox(X, Y, W, H, PanelBg, LayerId);
		DrawSeg(X, Y, X + W, Y, Hairline, 1.0f, LayerId + 1);
		DrawSeg(X, Y + H, X + W, Y + H, Hairline, 1.0f, LayerId + 1);
		DrawSeg(X, Y, X, Y + H, Hairline, 1.0f, LayerId + 1);
		DrawSeg(X + W, Y, X + W, Y + H, Hairline, 1.0f, LayerId + 1);
		DrawCornerBrackets(X, Y, W, H, BracketArm, BracketCol, LayerId + 2);
	};

	const float Margin = PS(18.0f);
	const int32 ContentLayer = LayerId + 3;
	const bool bPropSpinning = Telemetry.PropRPM > 0.5f;

	// =========================================================================
	// CAMERA TEST MODE (L_CameraTest): Hide all flight HUD panels, show ONLY
	// a clean, understated top-center C camera indicator (no brackets/clutter).
	// =========================================================================
	if (Telemetry.bCameraTestMode)
	{
		const FSlateFontInfo FontPillKey = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(10, FMath::RoundToInt(11.0f * S)));
		const FSlateFontInfo FontPillLbl = FCoreStyle::GetDefaultFontStyle("Regular", FMath::Max(9, FMath::RoundToInt(10.0f * S)));

		const FString KeyStr = TEXT("C");
		const FString SepStr = TEXT("\u00B7");
		const FString ModeStr = Telemetry.bIsNoseCameraActive ? TEXT("NOSE CAM") : TEXT("CHASE CAM");

		const FVector2D KeySz = FontMeasure->Measure(KeyStr, FontPillKey);
		const FVector2D SepSz = FontMeasure->Measure(SepStr, FontPillLbl);
		const FVector2D ModeSz = FontMeasure->Measure(ModeStr, FontPillLbl);

		const float PadX = PS(16.0f);
		const float Gap = PS(9.0f);
		const float PillW = PadX + static_cast<float>(KeySz.X) + Gap + static_cast<float>(SepSz.X) + Gap + static_cast<float>(ModeSz.X) + PadX;
		const float PillH = PS(30.0f);
		const float PillX = SafeX + (SafeW - PillW) * 0.5f;
		const float PillY = SafeY + PS(16.0f);
		const float CenterY = PillY + PillH * 0.5f;

		// Soft, clean translucent glass pill with a single subtle accent line (no corner brackets, no inner boxes)
		const FLinearColor CleanBg(0.06f, 0.08f, 0.11f, 0.44f);
		const FLinearColor SoftRim(1.0f, 1.0f, 1.0f, 0.12f);
		DrawBox(PillX, PillY, PillW, PillH, CleanBg, LayerId);
		DrawSeg(PillX, PillY, PillX + PillW, PillY, SoftRim, 1.0f, LayerId + 1);
		DrawSeg(PillX, PillY + PillH, PillX + PillW, PillY + PillH, SoftRim, 1.0f, LayerId + 1);
		DrawSeg(PillX, PillY, PillX, PillY + PillH, SoftRim, 1.0f, LayerId + 1);
		DrawSeg(PillX + PillW, PillY, PillX + PillW, PillY + PillH, SoftRim, 1.0f, LayerId + 1);
		// Thin Talon-orange left accent bar
		DrawBox(PillX, PillY, PS(2.5f), PillH, AccentOrange, LayerId + 2);

		float CurX = PillX + PadX;
		DrawTextAt(KeyStr, CurX, CenterY - static_cast<float>(KeySz.Y) * 0.5f, FontPillKey, AccentOrange, ContentLayer);
		CurX += static_cast<float>(KeySz.X) + Gap;
		DrawTextAt(SepStr, CurX, CenterY - static_cast<float>(SepSz.Y) * 0.5f, FontPillLbl, FLinearColor(1.0f, 1.0f, 1.0f, 0.38f), ContentLayer);
		CurX += static_cast<float>(SepSz.X) + Gap;
		DrawTextAt(ModeStr, CurX, CenterY - static_cast<float>(ModeSz.Y) * 0.5f, FontPillLbl, TextPrimary, ContentLayer);

		return ContentLayer + 2;
	}

	// =========================================================================
	// FLIGHT SIMULATION MODE (L_FlightTest): Live JSBSim 6-DoF telemetry HUD
	// =========================================================================
	if (Telemetry.bFlightSimMode)
	{
		// 1. Top-center sleek camera mode pill (identical Talon-orange aesthetic to L_CameraTest)
		{
			const FSlateFontInfo FontPillKey = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(10, FMath::RoundToInt(11.0f * S)));
			const FSlateFontInfo FontPillLbl = FCoreStyle::GetDefaultFontStyle("Regular", FMath::Max(9, FMath::RoundToInt(10.0f * S)));
			const FString KeyStr = TEXT("C");
			const FString SepStr = TEXT("\u00B7");
			const FString ModeStr = Telemetry.bIsNoseCameraActive ? TEXT("NOSE CAM (IMX477)") : TEXT("CHASE CAM");
			const FVector2D KeySz = FontMeasure->Measure(KeyStr, FontPillKey);
			const FVector2D SepSz = FontMeasure->Measure(SepStr, FontPillLbl);
			const FVector2D ModeSz = FontMeasure->Measure(ModeStr, FontPillLbl);
			const float PadX = PS(15.0f);
			const float Gap = PS(8.0f);
			const float PillW = PadX + static_cast<float>(KeySz.X) + Gap + static_cast<float>(SepSz.X) + Gap + static_cast<float>(ModeSz.X) + PadX;
			const float PillH = PS(28.0f);
			const float PillX = SafeX + (SafeW - PillW) * 0.5f;
			const float PillY = SafeY + PS(16.0f);
			const float CenterY = PillY + PillH * 0.5f;

			const FLinearColor CleanBg(0.06f, 0.08f, 0.11f, 0.48f);
			const FLinearColor SoftRim(1.0f, 1.0f, 1.0f, 0.14f);
			DrawBox(PillX, PillY, PillW, PillH, CleanBg, LayerId);
			DrawSeg(PillX, PillY, PillX + PillW, PillY, SoftRim, 1.0f, LayerId + 1);
			DrawSeg(PillX, PillY + PillH, PillX + PillW, PillY + PillH, SoftRim, 1.0f, LayerId + 1);
			DrawSeg(PillX, PillY, PillX, PillY + PillH, SoftRim, 1.0f, LayerId + 1);
			DrawSeg(PillX + PillW, PillY, PillX + PillW, PillY + PillH, SoftRim, 1.0f, LayerId + 1);
			DrawBox(PillX, PillY, PS(2.5f), PillH, AccentOrange, LayerId + 2);

			float CurX = PillX + PadX;
			DrawTextAt(KeyStr, CurX, CenterY - static_cast<float>(KeySz.Y) * 0.5f, FontPillKey, AccentOrange, ContentLayer);
			CurX += static_cast<float>(KeySz.X) + Gap;
			DrawTextAt(SepStr, CurX, CenterY - static_cast<float>(SepSz.Y) * 0.5f, FontPillLbl, FLinearColor(1.0f, 1.0f, 1.0f, 0.38f), ContentLayer);
			CurX += static_cast<float>(SepSz.X) + Gap;
			DrawTextAt(ModeStr, CurX, CenterY - static_cast<float>(ModeSz.Y) * 0.5f, FontPillLbl, TextPrimary, ContentLayer);
		}

		// 2. Top-left: JSBSim 6-DoF Live Telemetry Panel (IAS, ALT, G-FORCE, AOA, Attitude, Pos/Vel, Angular Rates)
		const FSlateFontInfo FontValBig = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(11, FMath::RoundToInt(14.0f * S)));
		const float TL_W = PS(286.0f);
		const float TL_H = PS(258.0f);
		const float TL_X = SafeX + Margin;
		const float TL_Y = SafeY + Margin;
		DrawTechPanel(TL_X, TL_Y, TL_W, TL_H, PS(8.0f));

		DrawTextAt(TEXT("TALON-1400  \u00B7  JSBSIM"), TL_X + PS(13.0f), TL_Y + PS(9.5f), FontHeader, AccentOrange, ContentLayer);
		const FString ConnStr = Telemetry.bBridgeConnected
			? FString::Printf(TEXT("LIVE :%d"), Telemetry.BridgeListenPort)
			: FString::Printf(TEXT("UDP :%d"), Telemetry.BridgeListenPort);
		DrawTextRight(ConnStr, TL_X + TL_W - PS(13.0f), TL_Y + PS(11.0f), FontSection,
			Telemetry.bBridgeConnected ? AccentOrangeSoft : TextSubtle, ContentLayer);
		DrawSeg(TL_X + PS(12.0f), TL_Y + PS(32.0f), TL_X + TL_W - PS(12.0f), TL_Y + PS(32.0f), Hairline, 1.0f, LayerId + 1);

		// Phase + Sim Time bar
		DrawTextAt(Telemetry.PhaseText, TL_X + PS(13.0f), TL_Y + PS(39.0f), FontMicroBold,
			Telemetry.bBridgeConnected ? TextPrimary : TextMuted, ContentLayer);
		DrawTextRight(FString::Printf(TEXT("T+%.1fs"), Telemetry.SimTimeSec), TL_X + TL_W - PS(13.0f), TL_Y + PS(40.0f), FontSection, TextSubtle, ContentLayer);

		// 2x2 Primary Flight Metric Cards
		const float CardW = (TL_W - PS(34.0f)) * 0.5f;
		const float CardH = PS(52.0f);
		const float Col0X = TL_X + PS(13.0f);
		const float Col1X = Col0X + CardW + PS(8.0f);
		const float Row0Y = TL_Y + PS(60.0f);
		const float Row1Y = Row0Y + CardH + PS(8.0f);

		auto DrawMetricCard = [&](float CX, float CY, const FString& Label, const FString& BigVal, const FString& SubVal, const FLinearColor& ValCol)
		{
			DrawBox(CX, CY, CardW, CardH, WellBg, ContentLayer);
			DrawSeg(CX, CY, CX + CardW, CY, Hairline, 1.0f, ContentLayer + 1);
			DrawTextAt(Label, CX + PS(8.0f), CY + PS(5.0f), FontSection, TextSubtle, ContentLayer + 1);
			DrawTextAt(BigVal, CX + PS(8.0f), CY + PS(18.0f), FontValBig, ValCol, ContentLayer + 1);
			if (!SubVal.IsEmpty())
			{
				DrawTextRight(SubVal, CX + CardW - PS(7.0f), CY + PS(35.0f), FontSection, TextMuted, ContentLayer + 1);
			}
		};

		const bool bHighG = FMath::Abs(Telemetry.LoadFactorG) >= 1.80f || Telemetry.LoadFactorG <= 0.40f;
		const bool bHighAlpha = FMath::Abs(Telemetry.AlphaDeg) >= 10.0f;
		const bool bInCruiseBand = Telemetry.AirspeedKmh >= 55.0f && Telemetry.AirspeedKmh <= 65.0f;

		DrawMetricCard(Col0X, Row0Y, TEXT("AIRSPEED"),
			FString::Printf(TEXT("%.1f km/h"), Telemetry.AirspeedKmh),
			FString::Printf(TEXT("%.1f m/s"), Telemetry.AirspeedMps),
			bInCruiseBand ? AccentOrangeSoft : TextPrimary);

		DrawMetricCard(Col1X, Row0Y, TEXT("ALTITUDE AGL"),
			FString::Printf(TEXT("%.1f m"), Telemetry.AltitudeAglM),
			TEXT("MSL+"),
			TextPrimary);

		DrawMetricCard(Col0X, Row1Y, TEXT("G-FORCE (Nz)"),
			FString::Printf(TEXT("%.2f G"), Telemetry.LoadFactorG),
			TEXT("REF 1.93G"),
			bHighG ? AccentOrange : TextPrimary);

		DrawMetricCard(Col1X, Row1Y, TEXT("AOA (ALPHA)"),
			FString::Printf(TEXT("%+.1f\u00B0"), SnapZero(Telemetry.AlphaDeg)),
			TEXT("STALL 15\u00B0"),
			bHighAlpha ? AccentOrange : TextPrimary);

		// Attitude footer line (PITCH / ROLL / HDG)
		const float AttY = TL_Y + PS(182.0f);
		DrawSeg(TL_X + PS(12.0f), AttY - PS(5.0f), TL_X + TL_W - PS(12.0f), AttY - PS(5.0f), Hairline, 1.0f, LayerId + 1);
		const float HdgNorm = FMath::Fmod(FMath::Fmod(Telemetry.HeadingDeg, 360.0f) + 360.0f, 360.0f);
		DrawTextAt(FString::Printf(TEXT("PITCH %+.1f\u00B0"), SnapZero(Telemetry.PitchDeg)), TL_X + PS(13.0f), AttY + PS(3.0f), FontMicroBold, TextMuted, ContentLayer);
		DrawTextCentered(FString::Printf(TEXT("ROLL %+.1f\u00B0"), SnapZero(Telemetry.RollDeg)), TL_X + TL_W * 0.52f, AttY + PS(3.0f), FontMicroBold, TextMuted, ContentLayer);
		DrawTextRight(FString::Printf(TEXT("HDG %03.0f\u00B0"), HdgNorm), TL_X + TL_W - PS(13.0f), AttY + PS(3.0f), FontMicroBold, TextPrimary, ContentLayer);

		// Local NED position & climb velocity line
		const float PosY = TL_Y + PS(205.0f);
		DrawSeg(TL_X + PS(12.0f), PosY - PS(4.0f), TL_X + TL_W - PS(12.0f), PosY - PS(4.0f), Hairline, 1.0f, LayerId + 1);
		DrawTextAt(FString::Printf(TEXT("N %+.0fm  E %+.0fm"), SnapZero(Telemetry.NorthM), SnapZero(Telemetry.EastM)), TL_X + PS(13.0f), PosY + PS(2.0f), FontSection, TextMuted, ContentLayer);
		DrawTextRight(FString::Printf(TEXT("CLIMB %+.1f m/s"), SnapZero(Telemetry.VelUpMps)), TL_X + TL_W - PS(13.0f), PosY + PS(2.0f), FontSection, TextSubtle, ContentLayer);

		// Body angular rates (P / Q / R deg/s)
		const float RateY = TL_Y + PS(228.0f);
		DrawTextAt(FString::Printf(TEXT("P %+.1f"), SnapZero(Telemetry.RollRateDps)), TL_X + PS(13.0f), RateY + PS(1.0f), FontSection, TextSubtle, ContentLayer);
		DrawTextCentered(FString::Printf(TEXT("Q %+.1f"), SnapZero(Telemetry.PitchRateDps)), TL_X + TL_W * 0.44f, RateY + PS(1.0f), FontSection, TextSubtle, ContentLayer);
		DrawTextRight(FString::Printf(TEXT("R %+.1f \u00B0/s"), SnapZero(Telemetry.YawRateDps)), TL_X + TL_W - PS(13.0f), RateY + PS(1.0f), FontSection, TextSubtle, ContentLayer);

		// 3. Bottom-left: Compact Airframe Surface Deflection Panel
		const float BottomH = PS(148.0f);
		const float BL_W = PS(212.0f);
		const float BL_X = SafeX + Margin;
		const float BL_Y = SafeY + SafeH - Margin - BottomH;
		DrawTechPanel(BL_X, BL_Y, BL_W, BottomH, PS(8.0f));
		DrawTextAt(TEXT("CONTROL SURFACES"), BL_X + PS(13.0f), BL_Y + PS(9.0f), FontSection, TextSubtle, ContentLayer);

		auto SurfCol = [&](float Deg) -> FLinearColor
		{
			if (FMath::Abs(Deg) < 0.2f) return TextMuted;
			return Deg > 0.0f ? AccentOrange : AccentOrangeSoft;
		};
		const float BarW = PS(104.0f);
		const float BarH = PS(7.0f);
		const float BarX = BL_X + PS(52.0f);
		struct FSurfRow { const TCHAR* Name; float Deg; };
		const FSurfRow Rows[4] = {
			{ TEXT("AIL L"), Telemetry.AilLeftDeg },
			{ TEXT("AIL R"), Telemetry.AilRightDeg },
			{ TEXT("VT L"),  Telemetry.VTailLeftDeg },
			{ TEXT("VT R"),  Telemetry.VTailRightDeg },
		};
		for (int32 r = 0; r < 4; ++r)
		{
			const float RY = BL_Y + PS(34.0f + r * 26.0f);
			DrawTextAt(Rows[r].Name, BL_X + PS(13.0f), RY - PS(2.0f), FontSection, TextSubtle, ContentLayer);
			DrawBox(BarX, RY, BarW, BarH, WellBg, ContentLayer);
			DrawSeg(BarX + BarW * 0.5f, RY - PS(2.0f), BarX + BarW * 0.5f, RY + BarH + PS(2.0f), BracketCol, 1.0f, ContentLayer + 1);
			const float Norm = FMath::Clamp(Rows[r].Deg / FMath::Max(1.0f, Telemetry.MaxSurfaceDeg), -1.0f, 1.0f);
			if (FMath::Abs(Norm) > 0.02f)
			{
				const float FW = FMath::Abs(Norm) * (BarW * 0.5f);
				const float FX = Norm > 0.0f ? (BarX + BarW * 0.5f) : (BarX + BarW * 0.5f - FW);
				DrawBox(FX, RY + PS(1.0f), FW, BarH - PS(2.0f), SurfCol(Rows[r].Deg), ContentLayer + 2);
			}
			DrawTextRight(FormatDegCompact(Rows[r].Deg), BL_X + BL_W - PS(13.0f), RY - PS(2.5f), FontMicroBold, SurfCol(Rows[r].Deg), ContentLayer);
		}

		// 4. Bottom-right: Real 4S Propulsion Radial Gauge (0..9500 RPM)
		const float BR_W = PS(200.0f);
		const float BR_X = SafeX + SafeW - Margin - BR_W;
		const float BR_Y = SafeY + SafeH - Margin - BottomH;
		DrawTechPanel(BR_X, BR_Y, BR_W, BottomH, PS(8.0f));
		DrawTextAt(TEXT("PROPULSION  \u00B7  4S"), BR_X + PS(13.0f), BR_Y + PS(9.0f), FontSection, TextSubtle, ContentLayer);

		const float GaugeCx = BR_X + BR_W * 0.5f;
		const float GaugeCy = BR_Y + PS(76.0f);
		const float GaugeR = PS(40.0f);
		const float StartDeg = 150.0f;
		const float SweepDeg = 240.0f;
		const int32 ArcSteps = 40;
		TArray<FVector2D> TrackPts;
		TrackPts.Reserve(ArcSteps + 1);
		for (int32 i = 0; i <= ArcSteps; ++i)
		{
			const float Rad = FMath::DegreesToRadians(StartDeg + SweepDeg * (static_cast<float>(i) / static_cast<float>(ArcSteps)));
			TrackPts.Add(FVector2D(GaugeCx + GaugeR * FMath::Cos(Rad), GaugeCy + GaugeR * FMath::Sin(Rad)));
		}
		DrawLines(TrackPts, FLinearColor(1.0f, 1.0f, 1.0f, 0.18f), 3.6f * S, ContentLayer);

		const float RealRpmFrac = FMath::Clamp(Telemetry.RealPropRPM / 9500.0f, 0.0f, 1.0f);
		const bool bRealSpin = Telemetry.RealPropRPM > 100.0f;
		if (RealRpmFrac > 0.005f)
		{
			const int32 ActiveSteps = FMath::Max(2, FMath::RoundToInt(ArcSteps * RealRpmFrac));
			TArray<FVector2D> ActivePts;
			ActivePts.Reserve(ActiveSteps + 1);
			for (int32 i = 0; i <= ActiveSteps; ++i)
			{
				const float T = (static_cast<float>(i) / static_cast<float>(ActiveSteps)) * RealRpmFrac;
				const float Rad = FMath::DegreesToRadians(StartDeg + SweepDeg * T);
				ActivePts.Add(FVector2D(GaugeCx + GaugeR * FMath::Cos(Rad), GaugeCy + GaugeR * FMath::Sin(Rad)));
			}
			DrawLines(ActivePts, AccentOrange, 4.0f * S, ContentLayer + 2);
		}
		DrawTextCentered(FString::Printf(TEXT("%.0f"), Telemetry.RealPropRPM), GaugeCx, GaugeCy - PS(15.0f), FontRpmBig, bRealSpin ? TextPrimary : TextMuted, ContentLayer + 2);
		DrawTextCentered(TEXT("RPM"), GaugeCx, GaugeCy + PS(9.5f), FontRpmUnit, TextSubtle, ContentLayer + 2);
		const FString ThrStr = FString::Printf(TEXT("THR %.0f%%  \u00B7  13x6.5"), Telemetry.ThrottleNorm * 100.0f);
		DrawTextCentered(ThrStr, GaugeCx, BR_Y + PS(121.0f), FontSection, bRealSpin ? AccentOrange : TextSubtle, ContentLayer + 2);

		// 5. Bottom-center: Slim Utility Bar
		const FString UtilStr = TEXT("C  CAM     \u00B7     H  HUD     \u00B7     R  RESET");
		const FVector2D UtilSz = FontMeasure->Measure(UtilStr, FontSection);
		const float BC_W = static_cast<float>(UtilSz.X) + PS(32.0f);
		const float BC_H = PS(26.0f);
		const float BC_X = SafeX + (SafeW - BC_W) * 0.5f;
		const float BC_Y = SafeY + SafeH - Margin - BC_H;
		DrawTechPanel(BC_X, BC_Y, BC_W, BC_H, PS(5.0f));
		DrawTextCentered(UtilStr, BC_X + BC_W * 0.5f, BC_Y + (BC_H - static_cast<float>(UtilSz.Y)) * 0.5f, FontSection, TextMuted, ContentLayer);

		return ContentLayer + 4;
	}

	// =========================================================================
	// 1. TOP-LEFT: TALON-1400 (Orange Title) + AIRFRAME + ANGLES
	// =========================================================================
	const float TL_W = PS(232.0f);
	const float TL_H = PS(190.0f);
	const float TL_X = SafeX + Margin;
	const float TL_Y = SafeY + Margin;
	DrawTechPanel(TL_X, TL_Y, TL_W, TL_H, PS(8.0f));

	// Clean orange header title
	DrawTextAt(TEXT("TALON-1400"), TL_X + PS(13.0f), TL_Y + PS(9.5f), FontHeader, AccentOrange, ContentLayer);
	DrawSeg(TL_X + PS(12.0f), TL_Y + PS(33.0f), TL_X + TL_W - PS(12.0f), TL_Y + PS(33.0f), Hairline, 1.0f, LayerId + 1);

	DrawTextAt(TEXT("AIRFRAME"), TL_X + PS(13.0f), TL_Y + PS(40.0f), FontSection, TextSubtle, ContentLayer);

	const float ACX = TL_X + TL_W * 0.5f;
	const float ACY = TL_Y + PS(110.0f);
	const FLinearColor AirframeOutline(0.86f, 0.90f, 0.95f, 0.84f);
	const FLinearColor AirframeDetail(0.68f, 0.75f, 0.84f, 0.44f);

	// Fuselage silhouette (nose UP)
	TArray<FVector2D> Fuselage = {
		FVector2D(ACX,             ACY - PS(41.0f)),
		FVector2D(ACX + PS(5.5f),  ACY - PS(34.0f)),
		FVector2D(ACX + PS(7.5f),  ACY - PS(16.0f)),
		FVector2D(ACX + PS(6.5f),  ACY + PS(8.0f)),
		FVector2D(ACX + PS(4.0f),  ACY + PS(32.0f)),
		FVector2D(ACX + PS(2.2f),  ACY + PS(38.0f)),
		FVector2D(ACX - PS(2.2f),  ACY + PS(38.0f)),
		FVector2D(ACX - PS(4.0f),  ACY + PS(32.0f)),
		FVector2D(ACX - PS(6.5f),  ACY + PS(8.0f)),
		FVector2D(ACX - PS(7.5f),  ACY - PS(16.0f)),
		FVector2D(ACX - PS(5.5f),  ACY - PS(34.0f)),
		FVector2D(ACX,             ACY - PS(41.0f))
	};
	DrawLines(Fuselage, AirframeOutline, 1.35f, ContentLayer);

	// Canopy hairline detail
	DrawLines({
		FVector2D(ACX - PS(3.5f), ACY - PS(22.0f)),
		FVector2D(ACX,            ACY - PS(28.0f)),
		FVector2D(ACX + PS(3.5f), ACY - PS(22.0f))
	}, AirframeDetail, 1.0f, ContentLayer);

	// Left & Right Wings with swept winglets
	TArray<FVector2D> LeftWing = {
		FVector2D(ACX - PS(7.0f),  ACY - PS(12.0f)),
		FVector2D(ACX - PS(63.0f), ACY - PS(10.5f)),
		FVector2D(ACX - PS(69.0f), ACY - PS(6.0f)),
		FVector2D(ACX - PS(68.0f), ACY + PS(4.5f)),
		FVector2D(ACX - PS(62.0f), ACY + PS(7.0f)),
		FVector2D(ACX - PS(6.5f),  ACY + PS(6.0f))
	};
	TArray<FVector2D> RightWing = {
		FVector2D(ACX + PS(7.0f),  ACY - PS(12.0f)),
		FVector2D(ACX + PS(63.0f), ACY - PS(10.5f)),
		FVector2D(ACX + PS(69.0f), ACY - PS(6.0f)),
		FVector2D(ACX + PS(68.0f), ACY + PS(4.5f)),
		FVector2D(ACX + PS(62.0f), ACY + PS(7.0f)),
		FVector2D(ACX + PS(6.5f),  ACY + PS(6.0f))
	};
	DrawLines(LeftWing, AirframeOutline, 1.35f, ContentLayer);
	DrawLines(RightWing, AirframeOutline, 1.35f, ContentLayer);

	// V-Tail stabilizers
	TArray<FVector2D> LeftTail = {
		FVector2D(ACX - PS(4.0f),  ACY + PS(19.0f)),
		FVector2D(ACX - PS(24.0f), ACY + PS(30.0f)),
		FVector2D(ACX - PS(21.5f), ACY + PS(38.0f)),
		FVector2D(ACX - PS(3.5f),  ACY + PS(31.0f))
	};
	TArray<FVector2D> RightTail = {
		FVector2D(ACX + PS(4.0f),  ACY + PS(19.0f)),
		FVector2D(ACX + PS(24.0f), ACY + PS(30.0f)),
		FVector2D(ACX + PS(21.5f), ACY + PS(38.0f)),
		FVector2D(ACX + PS(3.5f),  ACY + PS(31.0f))
	};
	DrawLines(LeftTail, AirframeOutline, 1.3f, ContentLayer);
	DrawLines(RightTail, AirframeOutline, 1.3f, ContentLayer);

	// Live control surface strips
	const FLinearColor AilLCol = SurfaceColorForDeflection(Telemetry.AilLeftDeg, Telemetry.MaxSurfaceDeg);
	const FLinearColor AilRCol = SurfaceColorForDeflection(Telemetry.AilRightDeg, Telemetry.MaxSurfaceDeg);
	const FLinearColor VtLCol = SurfaceColorForDeflection(Telemetry.VTailLeftDeg, Telemetry.MaxSurfaceDeg);
	const FLinearColor VtRCol = SurfaceColorForDeflection(Telemetry.VTailRightDeg, Telemetry.MaxSurfaceDeg);

	DrawBox(ACX - PS(54.0f), ACY + PS(2.0f), PS(32.0f), PS(4.5f), AilLCol, ContentLayer + 1);
	DrawBox(ACX + PS(22.0f), ACY + PS(2.0f), PS(32.0f), PS(4.5f), AilRCol, ContentLayer + 1);
	DrawSeg(ACX - PS(21.5f), ACY + PS(37.0f), ACX - PS(4.0f), ACY + PS(30.0f), VtLCol, 3.6f * S, ContentLayer + 1);
	DrawSeg(ACX + PS(21.5f), ACY + PS(37.0f), ACX + PS(4.0f), ACY + PS(30.0f), VtRCol, 3.6f * S, ContentLayer + 1);

	// Spinning rear pusher propeller on schematic
	const float PropY = ACY + PS(43.5f);
	const float PropMaxHalf = PS(13.0f);
	const float PropSpan = PropMaxHalf * FMath::Abs(FMath::Cos(Telemetry.PropPhaseRad));
	if (bPropSpinning)
	{
		DrawSeg(ACX - PropMaxHalf, PropY, ACX + PropMaxHalf, PropY, AccentOrangeGlow, 2.8f * S, ContentLayer);
	}
	DrawSeg(ACX - FMath::Max(PS(3.0f), PropSpan), PropY, ACX + FMath::Max(PS(3.0f), PropSpan), PropY,
		bPropSpinning ? AccentOrange : TextMuted, 2.4f * S, ContentLayer + 1);
	DrawBox(ACX - PS(1.8f), PropY - PS(1.8f), PS(3.6f), PS(3.6f), TextPrimary, ContentLayer + 2);

	// Surface angle readouts (AL, AR, VL, VR)
	auto SurfaceReadoutCol = [&](float Deg) -> FLinearColor
	{
		if (FMath::Abs(Deg) < 0.2f) return TextMuted;
		return Deg > 0.0f ? AccentOrange : AccentOrangeSoft;
	};
	DrawTextAt(TEXT("AL"), TL_X + PS(13.0f), TL_Y + PS(132.0f), FontSection, TextSubtle, ContentLayer);
	DrawTextAt(FormatDegCompact(Telemetry.AilLeftDeg), TL_X + PS(31.0f), TL_Y + PS(131.0f), FontMicroBold, SurfaceReadoutCol(Telemetry.AilLeftDeg), ContentLayer);

	DrawTextRight(FormatDegCompact(Telemetry.AilRightDeg), TL_X + TL_W - PS(31.0f), TL_Y + PS(131.0f), FontMicroBold, SurfaceReadoutCol(Telemetry.AilRightDeg), ContentLayer);
	DrawTextRight(TEXT("AR"), TL_X + TL_W - PS(13.0f), TL_Y + PS(132.0f), FontSection, TextSubtle, ContentLayer);

	DrawTextAt(TEXT("VL"), TL_X + PS(13.0f), TL_Y + PS(158.0f), FontSection, TextSubtle, ContentLayer);
	DrawTextAt(FormatDegCompact(Telemetry.VTailLeftDeg), TL_X + PS(31.0f), TL_Y + PS(157.0f), FontMicroBold, SurfaceReadoutCol(Telemetry.VTailLeftDeg), ContentLayer);

	DrawTextRight(FormatDegCompact(Telemetry.VTailRightDeg), TL_X + TL_W - PS(31.0f), TL_Y + PS(157.0f), FontMicroBold, SurfaceReadoutCol(Telemetry.VTailRightDeg), ContentLayer);
	DrawTextRight(TEXT("VR"), TL_X + TL_W - PS(13.0f), TL_Y + PS(158.0f), FontSection, TextSubtle, ContentLayer);

	// =========================================================================
	// 2. BOTTOM-LEFT: CONTROL INPUT (2-AXIS STICK RETICLE + RUDDER BAR)
	// =========================================================================
	const float BottomH = PS(148.0f);
	const float BL_W = PS(212.0f);
	const float BL_X = SafeX + Margin;
	const float BL_Y = SafeY + SafeH - Margin - BottomH;
	DrawTechPanel(BL_X, BL_Y, BL_W, BottomH, PS(8.0f));

	DrawTextAt(TEXT("CONTROL INPUT"), BL_X + PS(13.0f), BL_Y + PS(9.0f), FontSection, TextSubtle, ContentLayer);

	const float StickCx = BL_X + BL_W * 0.5f;
	const float StickSize = PS(78.0f);
	const float StickX = StickCx - StickSize * 0.5f;
	const float StickY = BL_Y + PS(27.0f);
	const float StickCy = StickY + StickSize * 0.5f;

	DrawBox(StickX, StickY, StickSize, StickSize, WellBg, ContentLayer);
	DrawSeg(StickX, StickY, StickX + StickSize, StickY, Hairline, 1.0f, ContentLayer + 1);
	DrawSeg(StickX, StickY + StickSize, StickX + StickSize, StickY + StickSize, Hairline, 1.0f, ContentLayer + 1);
	DrawSeg(StickX, StickY, StickX, StickY + StickSize, Hairline, 1.0f, ContentLayer + 1);
	DrawSeg(StickX + StickSize, StickY, StickX + StickSize, StickY + StickSize, Hairline, 1.0f, ContentLayer + 1);

	const FLinearColor GridCol(1.0f, 1.0f, 1.0f, 0.18f);
	DrawSeg(StickX + PS(5.0f), StickCy, StickX + StickSize - PS(5.0f), StickCy, GridCol, 1.0f, ContentLayer + 1);
	DrawSeg(StickCx, StickY + PS(5.0f), StickCx, StickY + StickSize - PS(5.0f), GridCol, 1.0f, ContentLayer + 1);
	const float HalfR = StickSize * 0.25f;
	const float TickHalf = PS(3.0f);
	DrawSeg(StickCx - HalfR, StickCy - TickHalf, StickCx - HalfR, StickCy + TickHalf, GridCol, 1.0f, ContentLayer + 1);
	DrawSeg(StickCx + HalfR, StickCy - TickHalf, StickCx + HalfR, StickCy + TickHalf, GridCol, 1.0f, ContentLayer + 1);
	DrawSeg(StickCx - TickHalf, StickCy - HalfR, StickCx + TickHalf, StickCy - HalfR, GridCol, 1.0f, ContentLayer + 1);
	DrawSeg(StickCx - TickHalf, StickCy + HalfR, StickCx + TickHalf, StickCy + HalfR, GridCol, 1.0f, ContentLayer + 1);

	const bool bElevActive = FMath::Abs(Telemetry.ElevatorCmd) > 0.05f;
	const bool bAilActive = FMath::Abs(Telemetry.AileronCmd) > 0.05f;
	DrawTextCentered(TEXT("I"), StickCx, StickY + PS(2.5f), FontSection, Telemetry.ElevatorCmd > 0.05f ? AccentOrange : TextSubtle, ContentLayer + 1);
	DrawTextCentered(TEXT("K"), StickCx, StickY + StickSize - PS(13.0f), FontSection, Telemetry.ElevatorCmd < -0.05f ? AccentOrange : TextSubtle, ContentLayer + 1);
	DrawTextRight(TEXT("J"), StickX - PS(8.0f), StickCy - PS(5.5f), FontSection, Telemetry.AileronCmd < -0.05f ? AccentOrange : TextSubtle, ContentLayer + 1);
	DrawTextAt(TEXT("L"), StickX + StickSize + PS(8.0f), StickCy - PS(5.5f), FontSection, Telemetry.AileronCmd > 0.05f ? AccentOrange : TextSubtle, ContentLayer + 1);

	const float MaxTravel = StickSize * 0.40f;
	const float PipX = StickCx + FMath::Clamp(Telemetry.AileronCmd, -1.0f, 1.0f) * MaxTravel;
	const float PipY = StickCy - FMath::Clamp(Telemetry.ElevatorCmd, -1.0f, 1.0f) * MaxTravel;
	const bool bStickActive = bElevActive || bAilActive;
	const FLinearColor PipCol = bStickActive ? AccentOrange : TextPrimary;
	if (bStickActive)
	{
		DrawSeg(StickCx, StickCy, PipX, PipY, FLinearColor(0.98f, 0.49f, 0.14f, 0.72f), 1.6f * S, ContentLayer + 2);
	}
	const float Pr = PS(bStickActive ? 5.2f : 4.0f);
	DrawLines({
		FVector2D(PipX,      PipY - Pr),
		FVector2D(PipX + Pr, PipY),
		FVector2D(PipX,      PipY + Pr),
		FVector2D(PipX - Pr, PipY),
		FVector2D(PipX,      PipY - Pr)
	}, PipCol, 1.8f, ContentLayer + 3);
	DrawBox(PipX - PS(1.3f), PipY - PS(1.3f), PS(2.6f), PS(2.6f), TextPrimary, ContentLayer + 3);

	// Horizontal Rudder scale below stick (U ... O)
	const float RudW = PS(126.0f);
	const float RudH = PS(7.0f);
	const float RudX = StickCx - RudW * 0.5f;
	const float RudY = BL_Y + PS(122.0f);
	DrawBox(RudX, RudY, RudW, RudH, WellBg, ContentLayer);
	DrawSeg(RudX, RudY, RudX + RudW, RudY, Hairline, 1.0f, ContentLayer + 1);
	DrawSeg(RudX, RudY + RudH, RudX + RudW, RudY + RudH, Hairline, 1.0f, ContentLayer + 1);
	DrawSeg(StickCx, RudY - PS(2.5f), StickCx, RudY + RudH + PS(2.5f), BracketCol, 1.0f, ContentLayer + 1);

	const float RudNorm = FMath::Clamp(Telemetry.RudderCmd, -1.0f, 1.0f);
	if (FMath::Abs(RudNorm) > 0.02f)
	{
		const float FillW = FMath::Abs(RudNorm) * (RudW * 0.5f);
		const float FillX = RudNorm > 0.0f ? StickCx : (StickCx - FillW);
		DrawBox(FillX, RudY + PS(1.0f), FillW, RudH - PS(2.0f), AccentOrange, ContentLayer + 2);
	}
	const float RudNeedleX = StickCx + RudNorm * (RudW * 0.5f - PS(1.0f));
	DrawSeg(RudNeedleX, RudY - PS(2.5f), RudNeedleX, RudY + RudH + PS(2.5f), FMath::Abs(RudNorm) > 0.05f ? TextPrimary : TextMuted, 1.9f, ContentLayer + 3);

	DrawTextRight(TEXT("U"), RudX - PS(8.0f), RudY - PS(3.0f), FontSection, RudNorm < -0.05f ? AccentOrange : TextSubtle, ContentLayer + 1);
	DrawTextAt(TEXT("O"), RudX + RudW + PS(8.0f), RudY - PS(3.0f), FontSection, RudNorm > 0.05f ? AccentOrange : TextSubtle, ContentLayer + 1);

	// =========================================================================
	// 3. BOTTOM-RIGHT: PROPULSION (RADIAL RPM GAUGE + STANDBY/ACTIVE)
	// =========================================================================
	const float BR_W = PS(200.0f);
	const float BR_X = SafeX + SafeW - Margin - BR_W;
	const float BR_Y = SafeY + SafeH - Margin - BottomH;
	DrawTechPanel(BR_X, BR_Y, BR_W, BottomH, PS(8.0f));

	DrawTextAt(TEXT("PROPULSION"), BR_X + PS(13.0f), BR_Y + PS(9.0f), FontSection, TextSubtle, ContentLayer);

	const float GaugeCx = BR_X + BR_W * 0.5f;
	const float GaugeCy = BR_Y + PS(76.0f);
	const float GaugeR = PS(40.0f);
	const float StartDeg = 150.0f;
	const float SweepDeg = 240.0f;
	const int32 ArcSteps = 40;

	TArray<FVector2D> TrackPts;
	TrackPts.Reserve(ArcSteps + 1);
	for (int32 i = 0; i <= ArcSteps; ++i)
	{
		const float Rad = FMath::DegreesToRadians(StartDeg + SweepDeg * (static_cast<float>(i) / static_cast<float>(ArcSteps)));
		TrackPts.Add(FVector2D(GaugeCx + GaugeR * FMath::Cos(Rad), GaugeCy + GaugeR * FMath::Sin(Rad)));
	}
	DrawLines(TrackPts, FLinearColor(1.0f, 1.0f, 1.0f, 0.18f), 3.6f * S, ContentLayer);

	for (int32 t = 0; t <= 8; ++t)
	{
		const float Rad = FMath::DegreesToRadians(StartDeg + SweepDeg * (static_cast<float>(t) / 8.0f));
		const bool bMajor = (t % 2 == 0);
		const float R0 = GaugeR + PS(3.5f);
		const float R1 = GaugeR + PS(bMajor ? 8.0f : 5.5f);
		DrawSeg(
			GaugeCx + R0 * FMath::Cos(Rad), GaugeCy + R0 * FMath::Sin(Rad),
			GaugeCx + R1 * FMath::Cos(Rad), GaugeCy + R1 * FMath::Sin(Rad),
			bMajor ? FLinearColor(1.0f, 1.0f, 1.0f, 0.44f) : FLinearColor(1.0f, 1.0f, 1.0f, 0.22f),
			bMajor ? 1.25f : 0.9f, ContentLayer + 1);
	}

	const float RpmFrac = FMath::Clamp(Telemetry.PropRPM / FMath::Max(1.0f, Telemetry.MaxPropRPM), 0.0f, 1.0f);
	if (RpmFrac > 0.005f)
	{
		const int32 ActiveSteps = FMath::Max(2, FMath::RoundToInt(ArcSteps * RpmFrac));
		TArray<FVector2D> ActivePts;
		ActivePts.Reserve(ActiveSteps + 1);
		for (int32 i = 0; i <= ActiveSteps; ++i)
		{
			const float T = (static_cast<float>(i) / static_cast<float>(ActiveSteps)) * RpmFrac;
			const float Rad = FMath::DegreesToRadians(StartDeg + SweepDeg * T);
			ActivePts.Add(FVector2D(GaugeCx + GaugeR * FMath::Cos(Rad), GaugeCy + GaugeR * FMath::Sin(Rad)));
		}
		DrawLines(ActivePts, AccentOrange, 4.0f * S, ContentLayer + 2);

		const FVector2D& Tip = ActivePts.Last();
		DrawBox(static_cast<float>(Tip.X) - PS(2.2f), static_cast<float>(Tip.Y) - PS(2.2f), PS(4.4f), PS(4.4f), TextPrimary, ContentLayer + 3);
	}

	const FString RpmStr = FString::Printf(TEXT("%.0f"), SnapZero(Telemetry.PropRPM));
	DrawTextCentered(RpmStr, GaugeCx, GaugeCy - PS(15.0f), FontRpmBig, bPropSpinning ? TextPrimary : TextMuted, ContentLayer + 2);
	DrawTextCentered(TEXT("RPM"), GaugeCx, GaugeCy + PS(9.5f), FontRpmUnit, TextSubtle, ContentLayer + 2);

	const FString PropStateStr = bPropSpinning ? TEXT("P  \u00B7  ACTIVE") : TEXT("P  \u00B7  STANDBY");
	DrawTextCentered(PropStateStr, GaugeCx, BR_Y + PS(121.0f), FontSection, bPropSpinning ? AccentOrange : TextSubtle, ContentLayer + 2);

	// =========================================================================
	// 4. BOTTOM-CENTER: SLIM SINGLE-LINE UTILITY BAR (R RESET · H HUD)
	// =========================================================================
	const FString UtilStr = TEXT("R  RESET     \u00B7     H  HUD");
	const FVector2D UtilSz = FontMeasure->Measure(UtilStr, FontSection);
	const float BC_W = static_cast<float>(UtilSz.X) + PS(32.0f);
	const float BC_H = PS(26.0f);
	const float BC_X = SafeX + (SafeW - BC_W) * 0.5f;
	const float BC_Y = SafeY + SafeH - Margin - BC_H;
	DrawTechPanel(BC_X, BC_Y, BC_W, BC_H, PS(5.0f));
	DrawTextCentered(UtilStr, BC_X + BC_W * 0.5f, BC_Y + (BC_H - static_cast<float>(UtilSz.Y)) * 0.5f, FontSection, TextMuted, ContentLayer);

	// Top-right corner intentionally left empty

	return ContentLayer + 4;
}
