#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonTargetTrackingManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * Clean PIE-only IMX477 camera reticle overlay for L_TargetTrackingTest.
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
 * Competition-Broadcast Aviation OSD + Collapsible TAB Tools Drawer for L_TargetTrackingTest.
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
	FButtonStyle FlatBtnStyle;
	FButtonStyle FlatPillStyle;

	// Top bar
	FText GetStatusPillText() const;
	FSlateColor GetStatusPillColor() const;
	FText GetScenarioNameTag() const;
	FText GetTopCameraPillText() const;
	FText GetTopPlayPillText() const;
	FSlateColor GetToolsPillBgColor() const;
	FSlateColor GetToolsPillTextColor() const;
	EVisibility GetToolsDrawerVisibility() const;

	// Bottom broadcast OSD strip
	FText GetIasText() const;
	FText GetAltText() const;
	FText GetDistText() const;
	FSlateColor GetDistColor() const;
	FText GetSizeText() const;
	FSlateColor GetSizeColor() const;
	FText GetLockText() const;
	FSlateColor GetLockColor() const;
	FText GetSimTimeText() const;

	// Drawer controls
	FText GetScenarioToggleLabel() const;
	FSlateColor GetScenarioButtonColor() const;
	FText GetRivalToggleLabel() const;
	FSlateColor GetRouteButtonColor(ETalonTargetRoutePreset Preset) const;
	FText GetSpeedLabelText() const;
	FSlateColor GetSpeedPresetButtonColor(float TargetSpeedMps) const;
	FText GetAltOffsetLabelText() const;
	FSlateColor GetAltPresetButtonColor(float TargetOffsetM) const;
	FText GetReticleLabel() const;
	FSlateColor GetReticleBtnColor() const;
	FText GetTrailsLabel() const;
	FSlateColor GetTrailsBtnColor() const;
	FText GetAutoReengageLabel() const;
	FSlateColor GetAutoReengageBtnColor() const;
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
	FReply OnToggleToolsClicked();
	FReply OnToggleHudClicked();
};
