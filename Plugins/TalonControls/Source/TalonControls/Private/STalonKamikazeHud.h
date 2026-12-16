#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonKamikazeMissionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * PIE-only IMX477 Kamikaze Reticle & Competition Overlay (TEKNOFEST 2026 Sartname 6.2 Sekil 4):
 * - AV Hit Zone ([25%..75%] x [10%..90%])
 * - Top-right millisecond Server Clock (HH:MM:SS.mmm)
 * - Clean top-center Kamikaze status banner (Gorev Modu: Kamikaze / QR Hedef Tespit / Sayisi / Metin)
 * - Live QR Detection Box (#FF0000 red when decoded & fully inside AV, cyan while tracking)
 * - Toggleable Ground-Truth QR corner brackets (G key)
 * Never rendered into SceneCapture2D raw TCP 5510 / 4K PNG frames.
 */
class STalonKamikazeReticleOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonKamikazeReticleOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonKamikazeMissionManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	TWeakObjectPtr<ATalonKamikazeMissionManager> Manager;
};

/**
 * Compact 2D Side-Elevation Dive Profile Widget (Alt AGL vs North distance to QR target):
 * Shows 100 m min dive start line, 30 m KTR pull-up line, 20 m safety floor, 2x2 m QR target,
 * and live flight trajectory arc.
 */
class STalonKamikazeDiveProfile : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonKamikazeDiveProfile) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonKamikazeMissionManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	TWeakObjectPtr<ATalonKamikazeMissionManager> Manager;
};

/**
 * Minimalist dark-glass Mission HUD for /Game/Talon1400/L_KamikazeTest
 * (consistent aesthetic with L_LockOnTest & L_FailsafeTest).
 */
class STalonKamikazeHudPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STalonKamikazeHudPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonKamikazeMissionManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<ATalonKamikazeMissionManager> Manager;
	FButtonStyle FlatBtnStyle;
	FButtonStyle FlatPillStyle;

	FText GetCameraPillText() const;
	FText GetFsmPillText() const;
	FSlateColor GetFsmPillColor() const;

	FText GetHeaderBadgeText() const;
	FSlateColor GetHeaderBadgeColor() const;
	FText GetOwnshipBigText() const;
	FText GetOwnshipSubText() const;

	FText GetDiveGateBigText() const;
	FText GetDiveGateSubText() const;
	FSlateColor GetDiveGateColor() const;

	FText GetQrBigText() const;
	FText GetQrSubText() const;
	FSlateColor GetQrColor() const;

	FText GetGeometryBigText() const;
	FText GetGeometrySubText() const;

	FText GetJudgeBigText() const;
	FText GetJudgeSubText() const;
	FSlateColor GetJudgeColor() const;

	FText GetJsbsimBtnText() const;
	FSlateColor GetJsbsimBtnColor() const;
	FSlateColor GetPresetBtnColor(ETalonKamikazeScenarioPreset Preset) const;
	FSlateColor GetToggleColor(bool bOn) const;
	FText GetWallsBtnText() const;
	FText GetReticleBtnText() const;
	FText GetGtBtnText() const;
	FText GetTrailsBtnText() const;

	FReply OnCycleCameraClicked();
	FReply OnToggleHudClicked();
	FReply OnToggleJsbsimClicked();
	FReply OnSelectPresetClicked(ETalonKamikazeScenarioPreset Preset);
	FReply OnToggleWallsClicked();
	FReply OnToggleReticleClicked();
	FReply OnToggleGtClicked();
	FReply OnToggleTrailsClicked();
	FReply OnCapture4KClicked();
	FReply OnResetClicked();
};
