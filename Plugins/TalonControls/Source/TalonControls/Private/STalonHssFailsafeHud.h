#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonHssFailsafeManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * Clean 2D YKI Tactical Mini-Map Widget (per TEKNOFEST 2026 Sartname 6.4.2 & 7.2.2):
 * Renders competition arena bounds, Home RTL orbit, live Amber/Red HSS zones,
 * flight trail, and oriented ownship arrow inside the left glass card.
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
 * Synthetic-Vision 3D->2D Airspace Callout Overlay (Garmin/ForeFlight style):
 * Projects tiny translucent Talon pills ("HSS-1 · R55m · ACTIVE", "HOME RTL") above
 * each restricted zone in external views so boundaries are immediately legible without
 * arcade forcefields. Never draws in IMX477 Nose Cam.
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
 * Minimalist dark-glass HUD for /Game/Talon1400/L_FailsafeTest
 * (identical calm aesthetic to L_TargetTrackingTest & L_LockOnTest).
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

	FText GetCameraPillText() const;
	FText GetModePillText() const;
	FSlateColor GetModePillColor() const;

	FText GetHeaderBadgeText() const;
	FSlateColor GetHeaderBadgeColor() const;
	FText GetOwnshipBigText() const;
	FText GetOwnshipSubText() const;

	FText GetClearanceBigText() const;
	FText GetClearanceSubText() const;
	FSlateColor GetClearanceColor() const;

	FText GetViolationBigText() const;
	FText GetViolationSubText() const;
	FSlateColor GetViolationColor() const;

	FText GetSafetyBigText() const;
	FText GetSafetySubText() const;
	FSlateColor GetSafetyColor() const;

	FText GetPenaltyBigText() const;
	FText GetPenaltySubText() const;
	FSlateColor GetPenaltyColor() const;

	FText GetPauseBtnText() const;
	FSlateColor GetPauseBtnColor() const;
	FText GetJsbsimBtnText() const;
	FSlateColor GetJsbsimBtnColor() const;
	FSlateColor GetPresetBtnColor(ETalonHssScenarioPreset Preset) const;
	FSlateColor GetTrailsBtnColor() const;

	FReply OnCycleCameraClicked();
	FReply OnToggleHudClicked();
	FReply OnTogglePauseClicked();
	FReply OnResetClicked();
	FReply OnToggleJsbsimClicked();
	FReply OnSelectPresetClicked(ETalonHssScenarioPreset Preset);
	FReply OnToggleTrailsClicked();
};
