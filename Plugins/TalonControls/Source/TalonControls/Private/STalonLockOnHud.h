#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "TalonLockOnMissionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

/**
 * PIE-only IMX477 Lock-On Reticle & Competition Overlay:
 * - AV Hit Zone ([25%..75%] x [10%..90%]) per TEKNOFEST 2026 Sartname Sekil 2
 * - Top-right millisecond Server Clock (HH:MM:SS.mmm) per Sartname 6.1.1
 * - Detector AH Lock Rectangle (#FF0000 solid red 2px during lock-on, cyan/green during tracking)
 * - Short-term velocity prediction marker p_tahmin (KTR 4.1)
 * - Toggleable Ground-Truth HH verification brackets (G key) for AI detector comparison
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
 * Minimalist dark-glass Mission HUD for L_LockOnTest (matching L_TargetTrackingTest aesthetic):
 * - Top bar: Camera cycle (C), concise FSM badge, Hide HUD (H)
 * - Left card: Ownship telemetry + clean 2x2 target/lock/detector/judge metric grid
 * - Right card: Compact mission controls only (no redundant text walls)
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

	FText GetCameraPillText() const;
	FText GetFsmBadgeText() const;
	FSlateColor GetFsmBadgeColor() const;

	FText GetModeHeaderBadgeText() const;
	FSlateColor GetModeHeaderBadgeColor() const;
	FText GetOwnshipBigText() const;
	FText GetOwnshipSubText() const;

	FText GetTargetDistText() const;
	FText GetTargetDistSubText() const;
	FText GetLockTimerText() const;
	FText GetLockTimerSubText() const;
	FSlateColor GetLockTimerColor() const;

	FText GetDetectorBigText() const;
	FText GetDetectorSubText() const;
	FSlateColor GetDetectorColor() const;

	FText GetJudgeBigText() const;
	FText GetJudgeSubText() const;
	FSlateColor GetJudgeColor() const;

	FText GetReticleBtnText() const;
	FText GetGtCompareBtnText() const;
	FText GetTrailsBtnText() const;
	FText GetRival2ToggleText() const;
	FText GetJsbsimBtnText() const;
	FText GetPauseBtnText() const;
	FSlateColor GetJsbsimBtnColor() const;
	FSlateColor GetPauseBtnColor() const;
	FSlateColor GetToggleChipColor(bool bOn) const;

	FReply OnCycleCameraClicked();
	FReply OnToggleReticleClicked();
	FReply OnToggleGtCompareClicked();
	FReply OnToggleTrailsClicked();
	FReply OnToggleRival2Clicked();
	FReply OnToggleJsbsimClicked();
	FReply OnTogglePauseClicked();
	FReply OnResetFlightClicked();
	FReply OnCapture4KClicked();
	FReply OnToggleHudClicked();
};
