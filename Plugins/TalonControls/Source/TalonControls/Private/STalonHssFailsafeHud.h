#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonHssFailsafeManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * Compact 2D YKI Tactical Radar Mini-Map (toggleable via M or Tools drawer):
 * Renders arena bounds, Home RTL orbit, live HSS zones, flight trail, and ownship arrow.
 */
class STalonHssMiniMap : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonHssMiniMap) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonHssFailsafeManager>, Manager)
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
	TWeakObjectPtr<ATalonHssFailsafeManager> Manager;
};

/**
 * Synthetic-Vision 3D->2D Airspace Callout Overlay (external cameras only; never on IMX477 Nose Cam).
 */
class STalonHssWorldTagsOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonHssWorldTagsOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonHssFailsafeManager>, Manager)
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
	TWeakObjectPtr<ATalonHssFailsafeManager> Manager;
};

/**
 * Competition-Broadcast Aviation OSD + Collapsible Tools Drawer for L_FailsafeTest.
 */
class STalonHssFailsafeHudPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STalonHssFailsafeHudPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ATalonHssFailsafeManager>, Manager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<ATalonHssFailsafeManager> Manager;
	FButtonStyle FlatBtnStyle;
	FButtonStyle FlatPillStyle;

	// Top bar
	FText GetStatusPillText() const;
	FSlateColor GetStatusPillColor() const;
	FText GetSourceTagText() const;
	FSlateColor GetSourceTagColor() const;
	FText GetCameraPillText() const;
	FSlateColor GetToolsPillBgColor() const;
	FSlateColor GetToolsPillTextColor() const;
	FSlateColor GetMapPillBgColor() const;
	FSlateColor GetMapPillTextColor() const;
	EVisibility GetToolsDrawerVisibility() const;
	EVisibility GetMiniMapVisibility() const;

	// Bottom broadcast OSD strip
	FText GetIasText() const;
	FText GetAltText() const;
	FText GetHdgText() const;
	FText GetClearanceText() const;
	FSlateColor GetClearanceColor() const;
	FText GetViolationText() const;
	FSlateColor GetViolationColor() const;
	FText GetLinksText() const;
	FSlateColor GetLinksColor() const;
	FText GetPenaltyText() const;
	FSlateColor GetPenaltyColor() const;

	// Drawer buttons
	FText GetPauseBtnText() const;
	FSlateColor GetPauseBtnColor() const;
	FText GetJsbsimBtnText() const;
	FSlateColor GetJsbsimBtnColor() const;
	FSlateColor GetPresetBtnColor(ETalonHssScenarioPreset Preset) const;
	FText GetTrailsBtnText() const;
	FSlateColor GetTrailsBtnColor() const;
	FText GetMiniMapBtnText() const;
	FSlateColor GetMiniMapBtnColor() const;

	// Click handlers
	FReply OnCycleCameraClicked();
	FReply OnToggleToolsClicked();
	FReply OnToggleMiniMapClicked();
	FReply OnToggleHudClicked();
	FReply OnTogglePauseClicked();
	FReply OnResetClicked();
	FReply OnToggleJsbsimClicked();
	FReply OnSelectPresetClicked(ETalonHssScenarioPreset Preset);
	FReply OnToggleTrailsClicked();
};
