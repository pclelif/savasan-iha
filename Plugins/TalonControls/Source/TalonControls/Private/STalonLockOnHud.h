#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonLockOnMissionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * PIE-only IMX477 Competition Broadcast Reticle Overlay:
 * - AV Hit Zone ([25%..75%] x [10%..90%]) per TEKNOFEST 2026 Sartname Sekil 2
 * - Top-right millisecond Server Clock (HH:MM:SS.mmm) per Sartname 6.1.1
 * - Subtle Adaptive Tiled Search Grid (2x2 / 3x3 / 4x3) when in SEARCH mode
 * - Detector AH Lock Box (#FF0000 2px solid during lock-on, green corners while tracking)
 * - Optional Ground-Truth HH brackets (G key, OFF by default)
 * Never rendered into SceneCapture2D raw TCP 5510 / 4K PNG frames.
 */
class STalonLockOnReticleOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonLockOnReticleOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonLockOnMissionManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetSnapshot(const FTalonLockOnSnapshot& InSnap);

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
	TWeakObjectPtr<ATalonLockOnMissionManager> Manager;
	FTalonLockOnSnapshot Snap;
};

/**
 * Competition-Broadcast Aviation OSD + Collapsible Tools Drawer for L_LockOnTest:
 * - Top-Left: Slim Mission Status Pill (LOCK-ON · STATE · TARGET)
 * - Top-Center: Minimal Camera (C), Tools Drawer (TAB), Hide HUD (H) pills
 * - Bottom-Center: Single-line Aviation Telemetry Strip (IAS, ALT, HDG, RNG, LOCK, SCAN)
 * - Collapsible Right Drawer (TAB, hidden by default): Scenarios, JSBSim, Tile Grid (OFF/2x2/3x3/4x3), Toggles, 4K Capture
 */
class STalonLockOnHudPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STalonLockOnHudPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonLockOnMissionManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<ATalonLockOnMissionManager> Manager;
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

	// Bottom broadcast OSD telemetry strip
	FText GetIasText() const;
	FText GetAltText() const;
	FText GetHdgText() const;
	FText GetTargetRangeText() const;
	FSlateColor GetTargetRangeColor() const;
	FText GetLockText() const;
	FSlateColor GetLockColor() const;
	FText GetLocksCountText() const;
	FText GetVisionTagText() const;
	FSlateColor GetVisionTagColor() const;

	// Drawer button labels & colors
	FText GetRival2ToggleText() const;
	FText GetJsbsimBtnText() const;
	FSlateColor GetJsbsimBtnColor() const;
	FText GetDetectorModeBtnText() const;
	FSlateColor GetDetectorModeBtnColor() const;
	FText GetPauseBtnText() const;
	FSlateColor GetPauseBtnColor() const;
	FText GetReticleBtnText() const;
	FText GetScanGridBtnText() const;
	FText GetGtCompareBtnText() const;
	FText GetTrailsBtnText() const;
	FSlateColor GetTileModeColor(ETalonTileScanMode Mode) const;
	FSlateColor GetToggleChipColor(bool bOn) const;

	// Click handlers
	FReply OnCycleCameraClicked();
	FReply OnToggleToolsClicked();
	FReply OnToggleHudClicked();
	FReply OnSelectTileModeClicked(ETalonTileScanMode Mode);
	FReply OnToggleScanGridClicked();
	FReply OnToggleReticleClicked();
	FReply OnToggleGtCompareClicked();
	FReply OnToggleTrailsClicked();
	FReply OnToggleRival2Clicked();
	FReply OnToggleJsbsimClicked();
	FReply OnToggleDetectorModeClicked();
	FReply OnTogglePauseClicked();
	FReply OnResetFlightClicked();
	FReply OnCapture4KClicked();
};
