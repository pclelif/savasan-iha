#include "STalonFlightHud.h"
#include "TalonHudStyle.h"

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
		const FLinearColor Neutral(0.70f, 0.76f, 0.83f, 0.44f);
		if (Norm < 0.02f) return Neutral;
		return FMath::Lerp(Neutral, Deg > 0.0f ? TalonOsdStyle::Accent : TalonOsdStyle::Amber, 0.45f + 0.55f * Norm);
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
	if (ViewSize.X < 320.0 || ViewSize.Y < 240.0) return LayerId;

	const float VW = static_cast<float>(ViewSize.X);
	const float VH = static_cast<float>(ViewSize.Y);

	// Clamp HUD layout inside active camera aspect area
	float SafeX = 0.0f, SafeY = 0.0f, SafeW = VW, SafeH = VH;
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

	const float S = FMath::Clamp(FMath::Min(SafeW / 960.0f, SafeH / 540.0f), 0.78f, 1.12f);
	auto PS = [&](float Dim) -> float { return Dim * S; };

	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	const FSlateFontInfo FontPill   = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(8, FMath::RoundToInt(9.0f * S)));
	const FSlateFontInfo FontKey    = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(7, FMath::RoundToInt(7.2f * S)));
	const FSlateFontInfo FontVal    = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(8, FMath::RoundToInt(9.5f * S)));
	const FSlateFontInfo FontBigRpm = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(12, FMath::RoundToInt(15.0f * S)));

	auto DrawBox = [&](float X, float Y, float W, float H, const FLinearColor& Col, int32 Layer)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))),
			WhiteBrush, ESlateDrawEffect::None, Col);
	};

	auto DrawOutline = [&](float X, float Y, float W, float H, float Thick, const FLinearColor& Col, int32 Layer)
	{
		DrawBox(X, Y, W, Thick, Col, Layer);
		DrawBox(X, Y + H - Thick, W, Thick, Col, Layer);
		DrawBox(X, Y, Thick, H, Col, Layer);
		DrawBox(X + W - Thick, Y, Thick, H, Col, Layer);
	};

	auto DrawLines = [&](const TArray<FVector2D>& Pts, const FLinearColor& Col, float Thick, int32 Layer)
	{
		if (Pts.Num() >= 2)
		{
			FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Col, true, Thick);
		}
	};

	auto DrawSeg = [&](float X0, float Y0, float X1, float Y1, const FLinearColor& Col, float Thick, int32 Layer)
	{
		DrawLines({ FVector2D(X0, Y0), FVector2D(X1, Y1) }, Col, Thick, Layer);
	};

	auto DrawTextAt = [&](const FString& Str, float X, float Y, const FSlateFontInfo& Font, const FLinearColor& Col, int32 Layer) -> FVector2D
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

	auto DrawGlassPill = [&](float X, float Y, float W, float H, const FLinearColor& RailCol, bool bRail)
	{
		DrawBox(X, Y, W, H, TalonOsdStyle::BarBg, LayerId);
		DrawOutline(X, Y, W, H, 1.0f, TalonOsdStyle::Hairline, LayerId + 1);
		if (bRail)
		{
			DrawBox(X, Y, PS(2.5f), H, RailCol, LayerId + 2);
		}
	};

	const float Margin = PS(14.0f);
	const int32 ContentLayer = LayerId + 3;

	// =========================================================================
	// 1. CAMERA TEST MODE (L_CameraTest): Single minimalist camera pill
	// =========================================================================
	if (Telemetry.bCameraTestMode)
	{
		const FString Str = Telemetry.bIsNoseCameraActive ? TEXT("C  \u00B7  IMX477") : TEXT("C  \u00B7  CHASE");
		const FVector2D Sz = FontMeasure->Measure(Str, FontPill);
		const float PillW = static_cast<float>(Sz.X) + PS(24.0f);
		const float PillH = PS(26.0f);
		const float PillX = SafeX + (SafeW - PillW) * 0.5f;
		const float PillY = SafeY + Margin;
		DrawGlassPill(PillX, PillY, PillW, PillH, TalonOsdStyle::Accent, true);
		DrawTextCentered(Str, PillX + PillW * 0.5f + PS(1.0f), PillY + (PillH - static_cast<float>(Sz.Y)) * 0.5f, FontPill, TalonOsdStyle::TextPrimary, ContentLayer);
		return ContentLayer + 2;
	}

	// =========================================================================
	// 2. FLIGHT SIMULATION MODE (L_FlightTest): Clean Aviation Broadcast OSD
	// =========================================================================
	if (Telemetry.bFlightSimMode)
	{
		// Top-Left Status Pill: FLIGHT · PHASE | 6-DoF
		{
			const FString LeftTxt = FString::Printf(TEXT("FLIGHT \u00B7 %s"), *Telemetry.PhaseText.ToUpper());
			const FString TagTxt = Telemetry.bBridgeConnected
				? FString::Printf(TEXT("6-DoF T+%.0fs"), Telemetry.SimTimeSec)
				: FString::Printf(TEXT("UDP :%d"), Telemetry.BridgeListenPort);
			const FVector2D LSz = FontMeasure->Measure(LeftTxt, FontPill);
			const FVector2D TSz = FontMeasure->Measure(TagTxt, FontKey);
			const float PillH = PS(26.0f);
			const float PillW = PS(14.0f) + static_cast<float>(LSz.X) + PS(14.0f) + static_cast<float>(TSz.X) + PS(12.0f);
			const float PillX = SafeX + Margin;
			const float PillY = SafeY + Margin;
			const FLinearColor RailCol = Telemetry.bBridgeConnected ? TalonOsdStyle::Green : TalonOsdStyle::Amber;
			DrawGlassPill(PillX, PillY, PillW, PillH, RailCol, true);

			float CurX = PillX + PS(11.0f);
			DrawTextAt(LeftTxt, CurX, PillY + (PillH - static_cast<float>(LSz.Y)) * 0.5f, FontPill, TalonOsdStyle::TextPrimary, ContentLayer);
			CurX += static_cast<float>(LSz.X) + PS(7.0f);
			DrawBox(CurX, PillY + PS(6.5f), 1.0f, PillH - PS(13.0f), TalonOsdStyle::SepLine, ContentLayer);
			CurX += PS(7.0f);
			DrawTextAt(TagTxt, CurX, PillY + (PillH - static_cast<float>(TSz.Y)) * 0.5f, FontKey, RailCol, ContentLayer);
		}

		// Top-Center Camera Pill
		{
			const FString Str = Telemetry.bIsNoseCameraActive ? TEXT("C  \u00B7  IMX477") : TEXT("C  \u00B7  CHASE");
			const FVector2D Sz = FontMeasure->Measure(Str, FontPill);
			const float PillW = static_cast<float>(Sz.X) + PS(24.0f);
			const float PillH = PS(26.0f);
			const float PillX = SafeX + (SafeW - PillW) * 0.5f;
			const float PillY = SafeY + Margin;
			DrawGlassPill(PillX, PillY, PillW, PillH, TalonOsdStyle::Accent, true);
			DrawTextCentered(Str, PillX + PillW * 0.5f + PS(1.0f), PillY + (PillH - static_cast<float>(Sz.Y)) * 0.5f, FontPill, TalonOsdStyle::TextPrimary, ContentLayer);
		}

		// Subtle Center Boresight + Artificial Horizon Roll/Pitch Cue on Nose Cam
		if (Telemetry.bIsNoseCameraActive)
		{
			const float Cx = SafeX + SafeW * 0.5f;
			const float Cy = SafeY + SafeH * 0.5f;
			const FLinearColor HudCol(1.0f, 1.0f, 1.0f, 0.34f);
			const FLinearColor HorCol(TalonOsdStyle::Cyan.R, TalonOsdStyle::Cyan.G, TalonOsdStyle::Cyan.B, 0.42f);

			// Center boresight reticle
			DrawSeg(Cx - PS(14.0f), Cy, Cx - PS(5.0f), Cy, HudCol, 1.2f, ContentLayer);
			DrawSeg(Cx + PS(5.0f), Cy, Cx + PS(14.0f), Cy, HudCol, 1.2f, ContentLayer);
			DrawBox(Cx - 1.0f, Cy - 1.0f, 2.0f, 2.0f, TalonOsdStyle::Accent, ContentLayer);

			// Rotating artificial horizon bars driven by live Roll & Pitch
			const float RollRad = FMath::DegreesToRadians(-Telemetry.RollDeg);
			const float PitchPx = FMath::Clamp(Telemetry.PitchDeg * PS(2.6f), -SafeH * 0.22f, SafeH * 0.22f);
			const float CosR = FMath::Cos(RollRad);
			const float SinR = FMath::Sin(RollRad);
			const float InnerR = PS(34.0f);
			const float OuterR = PS(78.0f);
			const float Hy = Cy + PitchPx;
			DrawSeg(Cx - CosR * OuterR, Hy - SinR * OuterR, Cx - CosR * InnerR, Hy - SinR * InnerR, HorCol, 1.2f, ContentLayer);
			DrawSeg(Cx + CosR * InnerR, Hy + SinR * InnerR, Cx + CosR * OuterR, Hy + SinR * OuterR, HorCol, 1.2f, ContentLayer);
		}

		// Bottom-Center Single-Line Broadcast Telemetry Strip
		{
			struct FDatum { FString K; FString V; FLinearColor Col; };
			const float HdgNorm = FMath::Fmod(FMath::Fmod(Telemetry.HeadingDeg, 360.0f) + 360.0f, 360.0f);
			const bool bHighG = FMath::Abs(Telemetry.LoadFactorG) >= 1.85f || Telemetry.LoadFactorG <= 0.35f;
			const bool bHighAoa = FMath::Abs(Telemetry.AlphaDeg) >= 10.0f;

			const TArray<FDatum> Items = {
				{ TEXT("IAS"),  FString::Printf(TEXT("%.0f km/h"), Telemetry.AirspeedKmh), TalonOsdStyle::TextPrimary },
				{ TEXT("ALT"),  FString::Printf(TEXT("%.0f m"), Telemetry.AltitudeAglM),   TalonOsdStyle::TextPrimary },
				{ TEXT("HDG"),  FString::Printf(TEXT("%03.0f\u00B0"), HdgNorm),             TalonOsdStyle::TextPrimary },
				{ TEXT("ATT"),  FString::Printf(TEXT("%+.0f\u00B0 / %+.0f\u00B0"), SnapZero(Telemetry.PitchDeg), SnapZero(Telemetry.RollDeg)), TalonOsdStyle::Cyan },
				{ TEXT("NZ"),   FString::Printf(TEXT("%.2fg"), Telemetry.LoadFactorG),     bHighG ? TalonOsdStyle::Amber : TalonOsdStyle::TextPrimary },
				{ TEXT("AOA"),  FString::Printf(TEXT("%+.1f\u00B0"), SnapZero(Telemetry.AlphaDeg)), bHighAoa ? TalonOsdStyle::Amber : TalonOsdStyle::TextMuted },
				{ TEXT("THR"),  FString::Printf(TEXT("%.0f%% \u00B7 %.0f"), Telemetry.ThrottleNorm * 100.0f, Telemetry.RealPropRPM), TalonOsdStyle::Accent },
			};

			const float GapKV = PS(4.0f);
			const float SepPad = PS(9.0f);
			float TotalW = PS(24.0f);
			TArray<FVector2D> KeySzs, ValSzs;
			KeySzs.Reserve(Items.Num());
			ValSzs.Reserve(Items.Num());
			for (int32 i = 0; i < Items.Num(); ++i)
			{
				const FVector2D KS = FontMeasure->Measure(Items[i].K, FontKey);
				const FVector2D VS = FontMeasure->Measure(Items[i].V, FontVal);
				KeySzs.Add(KS);
				ValSzs.Add(VS);
				TotalW += static_cast<float>(KS.X) + GapKV + static_cast<float>(VS.X);
				if (i + 1 < Items.Num()) TotalW += SepPad * 2.0f + 1.0f;
			}

			const float BarH = PS(28.0f);
			const float BarX = SafeX + (SafeW - TotalW) * 0.5f;
			const float BarY = SafeY + SafeH - Margin - BarH;
			DrawGlassPill(BarX, BarY, TotalW, BarH, TalonOsdStyle::Hairline, false);

			float CurX = BarX + PS(12.0f);
			for (int32 i = 0; i < Items.Num(); ++i)
			{
				DrawTextAt(Items[i].K, CurX, BarY + (BarH - static_cast<float>(KeySzs[i].Y)) * 0.5f, FontKey, TalonOsdStyle::TextDim, ContentLayer);
				CurX += static_cast<float>(KeySzs[i].X) + GapKV;
				DrawTextAt(Items[i].V, CurX, BarY + (BarH - static_cast<float>(ValSzs[i].Y)) * 0.5f, FontVal, Items[i].Col, ContentLayer);
				CurX += static_cast<float>(ValSzs[i].X);
				if (i + 1 < Items.Num())
				{
					CurX += SepPad;
					DrawBox(CurX, BarY + PS(7.5f), 1.0f, BarH - PS(15.0f), TalonOsdStyle::SepLine, ContentLayer);
					CurX += 1.0f + SepPad;
				}
			}
		}

		return ContentLayer + 2;
	}

	// =========================================================================
	// 3. GROUND BENCH TEST MODE (L_TalonTest): Sleek Minimal Bench HUD
	// =========================================================================
	const bool bPropSpinning = Telemetry.PropRPM > 0.5f;

	// Top-Left minimal bench badge
	{
		const FString Title = TEXT("TALON-1400  \u00B7  BENCH");
		const FVector2D Sz = FontMeasure->Measure(Title, FontPill);
		const float PW = static_cast<float>(Sz.X) + PS(22.0f);
		const float PH = PS(26.0f);
		DrawGlassPill(SafeX + Margin, SafeY + Margin, PW, PH, TalonOsdStyle::Accent, true);
		DrawTextAt(Title, SafeX + Margin + PS(11.0f), SafeY + Margin + (PH - static_cast<float>(Sz.Y)) * 0.5f, FontPill, TalonOsdStyle::TextPrimary, ContentLayer);
	}

	// Compact Bottom-Left Airframe Control Surface Card (clean glass, zero corner brackets)
	{
		const float W = PS(182.0f);
		const float H = PS(134.0f);
		const float X = SafeX + Margin;
		const float Y = SafeY + SafeH - Margin - H;
		DrawGlassPill(X, Y, W, H, TalonOsdStyle::Accent, true);

		const float ACX = X + W * 0.5f;
		const float ACY = Y + PS(64.0f);
		const FLinearColor OutlineCol(0.86f, 0.90f, 0.95f, 0.78f);

		TArray<FVector2D> Fuselage = {
			FVector2D(ACX, ACY - PS(32.0f)), FVector2D(ACX + PS(5.5f), ACY - PS(12.0f)),
			FVector2D(ACX + PS(4.5f), ACY + PS(10.0f)), FVector2D(ACX + PS(2.0f), ACY + PS(30.0f)),
			FVector2D(ACX - PS(2.0f), ACY + PS(30.0f)), FVector2D(ACX - PS(4.5f), ACY + PS(10.0f)),
			FVector2D(ACX - PS(5.5f), ACY - PS(12.0f)), FVector2D(ACX, ACY - PS(32.0f))
		};
		DrawLines(Fuselage, OutlineCol, 1.2f, ContentLayer);

		DrawLines({ FVector2D(ACX - PS(5.5f), ACY - PS(9.0f)), FVector2D(ACX - PS(52.0f), ACY - PS(7.0f)), FVector2D(ACX - PS(54.0f), ACY + PS(5.0f)), FVector2D(ACX - PS(5.0f), ACY + PS(5.0f)) }, OutlineCol, 1.2f, ContentLayer);
		DrawLines({ FVector2D(ACX + PS(5.5f), ACY - PS(9.0f)), FVector2D(ACX + PS(52.0f), ACY - PS(7.0f)), FVector2D(ACX + PS(54.0f), ACY + PS(5.0f)), FVector2D(ACX + PS(5.0f), ACY + PS(5.0f)) }, OutlineCol, 1.2f, ContentLayer);
		DrawLines({ FVector2D(ACX - PS(3.5f), ACY + PS(15.0f)), FVector2D(ACX - PS(20.0f), ACY + PS(24.0f)), FVector2D(ACX - PS(18.0f), ACY + PS(30.0f)), FVector2D(ACX - PS(3.0f), ACY + PS(25.0f)) }, OutlineCol, 1.1f, ContentLayer);
		DrawLines({ FVector2D(ACX + PS(3.5f), ACY + PS(15.0f)), FVector2D(ACX + PS(20.0f), ACY + PS(24.0f)), FVector2D(ACX + PS(18.0f), ACY + PS(30.0f)), FVector2D(ACX + PS(3.0f), ACY + PS(25.0f)) }, OutlineCol, 1.1f, ContentLayer);

		DrawBox(ACX - PS(44.0f), ACY + PS(1.5f), PS(26.0f), PS(3.5f), SurfaceColorForDeflection(Telemetry.AilLeftDeg, Telemetry.MaxSurfaceDeg), ContentLayer + 1);
		DrawBox(ACX + PS(18.0f), ACY + PS(1.5f), PS(26.0f), PS(3.5f), SurfaceColorForDeflection(Telemetry.AilRightDeg, Telemetry.MaxSurfaceDeg), ContentLayer + 1);
		DrawSeg(ACX - PS(18.0f), ACY + PS(29.0f), ACX - PS(3.5f), ACY + PS(24.0f), SurfaceColorForDeflection(Telemetry.VTailLeftDeg, Telemetry.MaxSurfaceDeg), 3.0f * S, ContentLayer + 1);
		DrawSeg(ACX + PS(18.0f), ACY + PS(29.0f), ACX + PS(3.5f), ACY + PS(24.0f), SurfaceColorForDeflection(Telemetry.VTailRightDeg, Telemetry.MaxSurfaceDeg), 3.0f * S, ContentLayer + 1);

		const FString SurfTxt = FString::Printf(TEXT("AL %s  AR %s  \u00B7  VL %s  VR %s"),
			*FormatDegCompact(Telemetry.AilLeftDeg), *FormatDegCompact(Telemetry.AilRightDeg),
			*FormatDegCompact(Telemetry.VTailLeftDeg), *FormatDegCompact(Telemetry.VTailRightDeg));
		DrawTextCentered(SurfTxt, ACX, Y + H - PS(20.0f), FontKey, TalonOsdStyle::TextMuted, ContentLayer);
	}

	// Compact Bottom-Right Propulsion Readout
	{
		const float W = PS(146.0f);
		const float H = PS(68.0f);
		const float X = SafeX + SafeW - Margin - W;
		const float Y = SafeY + SafeH - Margin - H;
		DrawGlassPill(X, Y, W, H, bPropSpinning ? TalonOsdStyle::Accent : TalonOsdStyle::Hairline, true);
		DrawTextAt(TEXT("PROPULSION"), X + PS(11.0f), Y + PS(8.0f), FontKey, TalonOsdStyle::TextDim, ContentLayer);
		DrawTextAt(FString::Printf(TEXT("%.0f RPM"), SnapZero(Telemetry.PropRPM)), X + PS(11.0f), Y + PS(23.0f), FontBigRpm, bPropSpinning ? TalonOsdStyle::TextPrimary : TalonOsdStyle::TextMuted, ContentLayer);
		DrawTextAt(bPropSpinning ? TEXT("P \u00B7 ACTIVE") : TEXT("P \u00B7 STANDBY"), X + PS(11.0f), Y + PS(47.0f), FontKey, bPropSpinning ? TalonOsdStyle::Accent : TalonOsdStyle::TextDim, ContentLayer);
	}

	// Bottom-Center Slim Key Hint Strip
	{
		const FString Hint = TEXT("I/K ELEV  \u00B7  J/L AIL  \u00B7  U/O RUD  \u00B7  P PROP  \u00B7  R RESET  \u00B7  H HUD");
		const FVector2D Sz = FontMeasure->Measure(Hint, FontKey);
		const float BW = static_cast<float>(Sz.X) + PS(24.0f);
		const float BH = PS(24.0f);
		const float BX = SafeX + (SafeW - BW) * 0.5f;
		const float BY = SafeY + SafeH - Margin - BH;
		DrawGlassPill(BX, BY, BW, BH, TalonOsdStyle::Hairline, false);
		DrawTextCentered(Hint, BX + BW * 0.5f, BY + (BH - static_cast<float>(Sz.Y)) * 0.5f, FontKey, TalonOsdStyle::TextMuted, ContentLayer);
	}

	return ContentLayer + 2;
}
