#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonTargetTrackingManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * Clean PIE-only camera overlay for IMX477 nose feed:
 * - Subtle AV hit zone ([25%..75%] x [10%..90%])
 * - Target bounding box (AH) & center '+' marker with target name and distance
 * - Clear directional banner when the target is outside the frame or lost
 * Never rendered into SceneCapture2D raw camera exports.
 */
class STalonTargetReticleOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonTargetReticleOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonTargetTrackingManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetSample(const FTalonTargetGroundTruthSample& InSample);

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
	TWeakObjectPtr<ATalonTargetTrackingManager> Manager;
	FTalonTargetGroundTruthSample Sample;
};

/**
 * Redesigned Talon translucent dark-glass HUD for L_TargetTrackingTest:
 * - Top-center shortcuts pill: C (Camera) | SPACE (Pause/Play) | T (Panel) | H (HUD)
 * - Left panel: Telemetry clearly distinguishing MAIN UAV vs RIVAL TARGET
 * - Right panel (collapsible via T): Simplified Scenario & Rival Controls with 5 presets
 */
class STalonTargetTrackingPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STalonTargetTrackingPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonTargetTrackingManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<ATalonTargetTrackingManager> Manager;
	FButtonStyle FlatGlassButtonStyle;
	FButtonStyle FlatPillButtonStyle;

	// Visibility & Top Shortcuts
	FText GetTopCameraPillText() const;
	FText GetTopPlayPillText() const;
	FText GetTopTargetOverlayPillText() const;

	// Left Panel — Header & Main UAV Telemetry
	FText GetScenarioHeaderText() const;
	FText GetScenarioStateText() const;
	FSlateColor GetScenarioStateColor() const;
	FText GetMainSpeedText() const;
	FText GetMainStateSubText() const;

	// Left Panel — Rival Target Telemetry
	FText GetVisibilityBadgeText() const;
	FSlateColor GetVisibilityBadgeColor() const;
	FText GetDistance3DText() const;
	FText GetDistanceHVText() const;
	FText GetTargetSizeText() const;
	FText GetTargetSizeSubText() const;
	FSlateColor GetTargetSizeColor() const;
	FText GetLockDurationText() const;
	FText GetLockSubText() const;
	FSlateColor GetLockColor() const;
	FText GetPixelCoordsText() const;
	FText GetPixelCoordsSubText() const;
	FSlateColor GetPixelCoordsColor() const;

	// Right Panel — Simplified Controls
	FText GetScenarioToggleLabel() const;
	FSlateColor GetScenarioButtonColor() const;
	FText GetRivalToggleLabel() const;
	FSlateColor GetRouteButtonColor(ETalonTargetRoutePreset Preset) const;
	FText GetSpeedLabelText() const;
	FSlateColor GetSpeedPresetButtonColor(float TargetSpeedMps) const;
	FText GetAltOffsetLabelText() const;
	FSlateColor GetAltPresetButtonColor(float TargetOffsetM) const;
	FText GetReticleLabel() const;
	FText GetTrailsLabel() const;
	FText GetAutoReengageLabel() const;
	FText GetRightTimeAndLogText() const;
	FSlateColor GetRightLogColor() const;
	FText GetFooterStatusText() const;

	// Handlers
	FReply OnToggleScenarioClicked();
	FReply OnResetScenarioClicked();
	FReply OnToggleRivalClicked();
	FReply OnResetRivalClicked();
	FReply OnSelectRouteClicked(ETalonTargetRoutePreset Preset);
	FReply OnSelectSpeedPresetClicked(float TargetSpeedMps);
	FReply OnSelectAltPresetClicked(float TargetOffsetM);
	FReply OnCapture4KRawClicked();
	FReply OnToggleReticleClicked();
	FReply OnToggleTrailsClicked();
	FReply OnToggleAutoReengageClicked();
	FReply OnToggleCameraClicked();
	FReply OnToggleHudClicked();
};
