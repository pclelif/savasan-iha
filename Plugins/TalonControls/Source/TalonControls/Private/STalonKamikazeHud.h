#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonKamikazeMissionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * PIE-only IMX477 Kamikaze Competition Reticle Overlay (TEKNOFEST 2026 Sartname 6.2 Sekil 4):
 * - AV Hit Zone ([25%..75%] x [10%..90%]) with crisp corners
 * - Top-right millisecond Server Clock (HH:MM:SS.mmm)
 * - QR Detection Box (#FF0000 when decoded inside AV, green decoded, cyan tracking)
 * - Optional Ground-Truth QR brackets (G key, OFF by default)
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
 * Compact 2D Side-Elevation Dive Profile Widget (inside collapsible Tools drawer):
 * Shows 100 m min dive start line, 30 m pull-up line, 20 m floor, QR target & flight trail.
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
 * Competition-Broadcast Aviation OSD + Collapsible Tools Drawer for L_KamikazeTest.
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

	// Top bar & external clock
	FText GetStatusPillText() const;
	FSlateColor GetStatusPillColor() const;
	FText GetSourceTagText() const;
	FSlateColor GetSourceTagColor() const;
	FText GetCameraPillText() const;
	FSlateColor GetToolsPillBgColor() const;
	FSlateColor GetToolsPillTextColor() const;
	EVisibility GetExternalClockVisibility() const;
	FText GetServerClockText() const;
	EVisibility GetToolsDrawerVisibility() const;

	// Bottom broadcast OSD strip
	FText GetIasText() const;
	FText GetAltText() const;
	FText GetPitchText() const;
	FText GetNzText() const;
	FSlateColor GetNzColor() const;
	FText GetRangeText() const;
	FText GetQrStatusText() const;
	FSlateColor GetQrStatusColor() const;
	FText GetScoreOrGateText() const;
	FSlateColor GetScoreOrGateColor() const;

	// Drawer buttons
	FText GetJsbsimBtnText() const;
	FSlateColor GetJsbsimBtnColor() const;
	FText GetDetectorModeBtnText() const;
	FSlateColor GetDetectorModeBtnColor() const;
	FSlateColor GetPresetBtnColor(ETalonKamikazeScenarioPreset Preset) const;
	FSlateColor GetToggleColor(bool bOn) const;
	FText GetWallsBtnText() const;
	FText GetReticleBtnText() const;
	FText GetGtBtnText() const;
	FText GetTrailsBtnText() const;

	// Click handlers
	FReply OnCycleCameraClicked();
	FReply OnToggleToolsClicked();
	FReply OnToggleHudClicked();
	FReply OnToggleJsbsimClicked();
	FReply OnToggleDetectorModeClicked();
	FReply OnSelectPresetClicked(ETalonKamikazeScenarioPreset Preset);
	FReply OnToggleWallsClicked();
	FReply OnToggleReticleClicked();
	FReply OnToggleGtClicked();
	FReply OnToggleTrailsClicked();
	FReply OnCapture4KClicked();
	FReply OnResetClicked();
};
