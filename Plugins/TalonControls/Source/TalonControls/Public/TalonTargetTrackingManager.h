#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonTargetMovementComponent.h"
#include "TalonTargetTrackingManager.generated.h"

class ATalonFlightBridgeActor;
class ACameraActor;
class FSocket;
class FInternetAddr;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UMaterialInstance;
class UTalonControlsComponent;
class SWidget;
class STalonTargetTrackingPanel;
class STalonTargetReticleOverlay;

UENUM(BlueprintType)
enum class ETalonTrackingCameraMode : uint8
{
	NoseIMX477  UMETA(DisplayName = "IMX477 Nose"),
	ChaseCam    UMETA(DisplayName = "Chase Cam"),
	AirToAirCam UMETA(DisplayName = "Air-to-Air Cam")
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonScenarioEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") double SimTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") double WorldTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") int32 FrameId = 0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FString EventType;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FString Detail;
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonTargetGroundTruthSample
{
	GENERATED_BODY()

	// Canonical simulation timestamp (shared by HUD, overlay, CSV, JSON samples, and events)
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") int32 FrameId = 0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") double SimTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") double WorldTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") double WallTimeUnix = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bScenarioRunning = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bJsbsimConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bAirborneCorridorMode = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bSafetySeparationActive = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FString RoutePresetName;

	// Main UAV world state (UE cm + Local [North_m, East_m, AltAGL_m])
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector MainPosUeCm = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector MainPosNedM = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FRotator MainRotDeg = FRotator::ZeroRotator;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector MainVelMps = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float MainSpeedMps = 0.0f;

	// Rival UAV world state (UE cm + Local [North_m, East_m, AltAGL_m])
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector TargetPosUeCm = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector TargetPosNedM = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FRotator TargetRotDeg = FRotator::ZeroRotator;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector TargetVelMps = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float TargetSpeedMps = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") int32 TargetWaypointIndex = 0;

	// Relative geometry (World Local [dN, dE, dAlt] m & Camera Optical [Fwd, Right, Up] m)
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector RelativePosNedM = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector CameraRelPosM = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float Distance3DM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float HorizontalDistanceM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float VerticalDistanceM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float AzimuthDeg = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float ElevationDeg = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float OffAxisAngleDeg = 0.0f;

	// IMX477 camera projection (4056x3040 native + 1280x960 stream)
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FString VisibilityStatus = TEXT("OUT_OF_FRAME");
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bInFrontOfCamera = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bInFov = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bPartiallyInFov = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D UndistortedUv = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D DistortedUv = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D PixelUndistorted4K = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D PixelDistorted4K = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D PixelDistortedStream = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D BBoxMin4K = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D BBoxMax4K = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D BBoxSizePx4K = FVector2D::ZeroVector;

	// TEKNOFEST 2026 Savasan IHA Lock-On Metrics (Sartname 6.1.1 / Sekil 2)
	// AV Hit Zone: horizontal [0.25..0.75] (middle 50%), vertical [0.10..0.90] (middle 80%)
	// Size criteria: >= 5% of frame width or height (>= 6% recommended); 4.0s continuous lock-on
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bInHitZoneAV = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float BBoxWidthPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float BBoxHeightPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float BBoxMaxPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float BBoxAreaPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bMeetsSize5Pct = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bMeetsSize6Pct = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bLockBoxCenterInHitZone = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bTargetCenterInsideLockBox = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bLockBoxCenterAlignedWithTarget = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bTargetGeometryFullyVisible = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float LockBoxTargetCoveragePct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float CenteringErrorU = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float CenteringErrorV = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bLockConditionMet = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float ContinuousLockSec = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") float RequiredLockSec = 4.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bLockAchieved = false;

	// Exact live PIE viewport projected UV (for pixel-accurate reticle overlay)
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") bool bViewportProjected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D ViewportDistortedUv = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D ViewportBBoxMinUv = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FVector2D ViewportBBoxMaxUv = FVector2D::ZeroVector;

	// Matched raw camera frame filename (relative to session directory, empty unless captured)
	UPROPERTY(BlueprintReadOnly, Category="Talon|TargetTracking") FString ImageFileName;
};

/**
 * Orchestrates the L_TargetTrackingTest air-to-air camera tracking environment:
 * - Coordinates main Talon 1400 (JSBSim + IMX477) and independent rival BP_TargetAircraft
 * - Anchors five repeatable scenario presets relative to the main aircraft's pose & heading
 * - Computes unified, single-timestamp ground truth (world, relative, and IMX477 camera coords)
 * - Automatically logs per-run ground truth (CSV + JSON with timestamped scenario events)
 *   without spamming unnecessary high-res images (manual 4056x3040 raw capture on demand)
 * - Hosts the redesigned Talon translucent dark-glass HUD and camera overlay
 */
UCLASS(Blueprintable, ClassGroup=(Talon))
class TALONCONTROLS_API ATalonTargetTrackingManager : public AActor
{
	GENERATED_BODY()

public:
	ATalonTargetTrackingManager();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	FVector OriginWorldCm = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<AActor> MainAircraft = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<AActor> RivalAircraft = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<AActor> NoseCameraRigActor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<AActor> NosePlayerCameraActor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<ATalonFlightBridgeActor> FlightBridge = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<UTextureRenderTarget2D> StreamRenderTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<UTextureRenderTarget2D> FullResRenderTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking")
	TObjectPtr<UMaterialInstance> LensDistortionMI = nullptr;

	// IMX477 optical baseline (Sony IMX477 12.3 MP, 1.55 um, f/2.2, 118 deg effective HFOV)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477")
	int32 NativeImageWidth = 4056;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477")
	int32 NativeImageHeight = 3040;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477")
	float PixelPitchUm = 1.55f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477")
	float ApertureFStop = 2.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477")
	float EffectiveHFovDeg = 118.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477")
	float PrewarpHFovDeg = 123.80f;

	// Conservative simulated lock threshold: the 2026 rules require >=5%; >=6% is recommended.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking", meta=(ClampMin="5.0", ClampMax="30.0"))
	float LockMinimumSizePct = 6.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|TargetTracking", meta=(ClampMin="1.0", ClampMax="10.0"))
	float RequiredLockDurationSec = 4.0f;

	// Automatic per-run logging configuration
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Logging", meta=(ClampMin="1.0", ClampMax="60.0"))
	float LogRateHz = 10.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Logging")
	bool bAutoRecordPerRun = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Logging")
	bool bSaveSynchronizedFrames = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Logging", meta=(ClampMin="1", ClampMax="20"))
	int32 FrameSaveEveryNSamples = 5;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Logging")
	bool bAutoStartScenarioOnBeginPlay = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Logging")
	FString OutputBaseDirRelative = TEXT("Saved/TargetTrackingLogs");

	// UI configuration (clean broadcast OSD ON by default; Tools drawer collapsed until TAB)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI")
	bool bShowHud = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI")
	bool bShowToolsDrawer = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI")
	bool bShowDebugPanel = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI")
	bool bShowViewportReticle = true;

	/** Draw crisp 3D flight trails for both UAVs in external cameras (Chase & Air-to-Air; never pollutes IMX477 nose cam). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI")
	bool bShowFlightTrails = true;

	/** Automatically re-align rival ahead of main UAV during airborne turns (e.g. orbit/catapult) if separation grows too large. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Interaction")
	bool bAutoReengageAirborne = true;

	/** Broadcast live rival kinematic & tracking state over UDP for closed-loop JSBSim pursuit testing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Interaction")
	bool bEnableTargetStateUdpOut = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Interaction")
	FString TargetStateUdpIp = TEXT("127.0.0.1");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Interaction")
	int32 TargetStateUdpPort = 5507;

	// Scenario controls
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void StartScenario();
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void StopScenario();
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void ToggleScenarioRunning();
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void ResetScenario();

	// Rival controls (anchored relative to main aircraft state)
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void StartRival();
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void StopRival();
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void ResetRivalToStart();
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void SetRivalSpeedMps(float NewSpeedMps);
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void SetRivalAltitudeOffsetM(float NewOffsetM);
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking") void SetRivalRoutePreset(ETalonTargetRoutePreset NewPreset);

	/** Explicitly anchor rival trajectory to main aircraft's current (Pos, Heading, Speed). Pass OverrideMainSpeedMps >= 0 for test harnesses. */
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking")
	void RealignRivalToMainAircraft(bool bResetPose = true, float OverrideMainSpeedMps = -1.0f);

	// Logging & manual raw image export
	UFUNCTION(BlueprintCallable, Category="Talon|Logging") bool StartLogging(const FString& CustomSessionName = TEXT(""));
	UFUNCTION(BlueprintCallable, Category="Talon|Logging") bool StopLogging();
	UFUNCTION(BlueprintCallable, Category="Talon|Logging") FString CaptureFullResRawSnapshot();
	UFUNCTION(BlueprintCallable, Category="Talon|Logging") void SetSaveSynchronizedFrames(bool bEnable);

	// Camera & UI controls (C: 3-cam cycle, SPACE: play/pause, T: independent target overlay, H: HUD)
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void ToggleCameraView();
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void SetCameraMode(ETalonTrackingCameraMode NewMode);
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void ToggleDebugPanel();
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void ToggleHudVisibility();
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void ToggleToolsDrawer();
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void ToggleViewportReticle();
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void SetShowViewportReticle(bool bShow);
	UFUNCTION(BlueprintCallable, Category="Talon|UI") void ToggleFlightTrails();
	UFUNCTION(BlueprintCallable, Category="Talon|Interaction") void ToggleAutoReengage();

	// Deterministic API for automated editor/Python testing
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking")
	FTalonTargetGroundTruthSample ComputeGroundTruthSampleNow();

	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking")
	FTalonTargetGroundTruthSample StepScenarioDeterministic(float DeltaSeconds, bool bRecordIfLogging, bool bCaptureFrame);

	/** Flushes pending editor shader compilation so automated captures render with final materials. */
	UFUNCTION(BlueprintCallable, Category="Talon|TargetTracking")
	void FinishPendingShaderCompilation();

	// Status getters
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsScenarioRunning() const { return bScenarioRunning; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsRivalMoving() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsLoggingActive() const { return bLoggingActive; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsJsbsimConnected() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsNoseCameraActive() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") ETalonTrackingCameraMode GetCameraMode() const { return ActiveCameraMode; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsFlightTrailsEnabled() const { return bShowFlightTrails; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsAutoReengageEnabled() const { return bAutoReengageAirborne; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsHudVisible() const { return bShowHud; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsToolsDrawerVisible() const { return bShowToolsDrawer; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") bool IsControlsDrawerOpen() const { return bShowToolsDrawer; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") double GetScenarioSimTimeSec() const { return ScenarioSimTimeSec; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") int32 GetLoggedSampleCount() const { return LoggedSamples.Num(); }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") int32 GetLoggedEventCount() const { return LoggedEvents.Num(); }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") int32 GetSavedFrameCount() const { return SavedFrameCount; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") int32 GetCompletedLockCount() const { return CompletedLockCount; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") FString GetCurrentSessionId() const { return CurrentSessionId; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") FString GetCurrentSessionDir() const { return CurrentSessionDir; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") FString GetLastStatusMessage() const { return LastStatusMessage; }
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") float GetRivalSpeedMps() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") float GetRivalAltitudeOffsetM() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") ETalonTargetRoutePreset GetRivalRoutePreset() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") int32 GetRivalWaypointIndex() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") int32 GetRivalWaypointCount() const;
	UFUNCTION(BlueprintPure, Category="Talon|TargetTracking") FTalonTargetGroundTruthSample GetLatestSample() const { return LatestSample; }

	/**
	 * Projects the rival's current-frame 3D center & 8 airframe corners through UE's active PlayerCameraManager
	 * using PC->ProjectWorldLocationToScreen + exact IMX477 inverse lens distortion.
	 * Called from Slate OnPaint (after UpdateCamera() has finalized this frame's camera matrix) -> 0-frame lag!
	 */
	bool ProjectLiveRivalToViewportUv(FVector2D& OutCenterUv, FVector2D& OutMinUv, FVector2D& OutMaxUv) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	TWeakObjectPtr<UTalonTargetMovementComponent> RivalMovementComp;
	TWeakObjectPtr<UTalonControlsComponent> MainControlsComp;
	TWeakObjectPtr<USceneCaptureComponent2D> NoseSceneCapture;

	bool bScenarioRunning = false;
	bool bLoggingActive = false;
	bool bInputBound = false;
	bool bAnchoredForAirborneFlight = false;
	double ScenarioSimTimeSec = 0.0;
	double LogAccumSec = 0.0;
	int32 NextFrameId = 0;
	int32 SavedFrameCount = 0;

	// Finite-difference fallback for main aircraft speed when bridge is disconnected
	bool bHasPrevMainPos = false;
	FVector PrevMainPosUeCm = FVector::ZeroVector;
	FVector EstimatedMainVelMps = FVector::ZeroVector;

	// TEKNOFEST 4.0s continuous lock-on tracking state
	double ActiveLockTimerSec = 0.0;
	bool bCurrentLockCounted = false;
	int32 CompletedLockCount = 0;

	// Edge-transition state for scenario events
	bool bEventStateInitialized = false;
	bool bPrevInFov = false;
	bool bPrevInHitZoneAV = false;
	bool bPrevLockConditionMet = false;
	bool bPrevSafetySeparation = false;
	int32 SafetySeparationCount = 0;
	int32 AutoReengageCount = 0;
	double OutOfFrameAirborneSec = 0.0;

	// 3-camera cycle & Air-to-Air observation camera
	ETalonTrackingCameraMode ActiveCameraMode = ETalonTrackingCameraMode::NoseIMX477;
	TWeakObjectPtr<AActor> ChaseCameraActor;
	TWeakObjectPtr<ACameraActor> AirToAirCameraActor;
	bool bAirToAirCamInitialized = false;
	FVector SmoothedAirToAirLoc = FVector::ZeroVector;
	FQuat SmoothedAirToAirRot = FQuat::Identity;

	// 3D Flight trails (external cameras only)
	TArray<FVector> MainTrailPtsCm;
	TArray<FVector> RivalTrailPtsCm;
	double TrailSampleAccumSec = 0.0;

	// Outbound UDP socket for closed-loop pursuit testing (port 5507)
	FSocket* TargetUdpSocket = nullptr;
	TSharedPtr<FInternetAddr> TargetUdpAddr;
	double TargetUdpAccumSec = 0.0;

	// Distortion parameters cached from MI_IMX477_LensDistortion
	double DistEnable = 1.0;
	double DistScale = 0.690413;
	double DistK1 = 0.1982295;
	double DistK2 = 0.0;
	double SensorAspectRatio = 1.3342105;

	FTalonTargetGroundTruthSample LatestSample;
	TArray<FTalonTargetGroundTruthSample> LoggedSamples;
	TArray<FTalonScenarioEvent> LoggedEvents;
	TArray<FString> CsvLines;
	FString CurrentSessionId;
	FString CurrentSessionDir;
	FString CurrentCsvPath;
	FString CurrentJsonPath;
	FString LastStatusMessage = TEXT("Ready");

	TSharedPtr<SWidget> UiOverlayRoot;
	TSharedPtr<STalonTargetTrackingPanel> DebugPanelWidget;
	TSharedPtr<STalonTargetReticleOverlay> ReticleOverlayWidget;

	// Saved render CVars restored cleanly on EndPlay (high-clarity TSR + 150% supersampling for 1.45x lens warp)
	bool bRenderQualityOverridden = false;
	int32 SavedAAMethod = 2;
	float SavedScreenPercentage = 100.0f;
	float SavedSharpen = 0.0f;
	float SavedLodScale = 1.0f;
	int32 SavedMotionBlur = 0;

	void ApplyTrackingRenderQuality();
	void RestoreTrackingRenderQuality();
	void ResolveDependencies();
	void EnsureAirToAirCamera();
	void UpdateAirToAirCamera(float DeltaSeconds, bool bSnapImmediate);
	void UpdateAndDrawFlightTrails(float DeltaSeconds);
	void ClearFlightTrails();
	void EnsureTargetUdpSocket();
	void CloseTargetUdpSocket();
	void SendTargetStateUdp(const FTalonTargetGroundTruthSample& Sample);
	void RefreshDistortionParameters();
	void EnsureInputBound();
	void CreateUiOverlay();
	void DestroyUiOverlay();
	void UpdateReticleAndPanel();
	void GetMainAircraftKinematicState(FVector& OutPosM, float& OutHeadingDeg, float& OutSpeedMps, FVector& OutVelMps) const;
	void UpdateLockOnState(float DeltaSeconds, FTalonTargetGroundTruthSample& Sample);
	void EvaluateScenarioEvents(const FTalonTargetGroundTruthSample& Sample);
	void LogScenarioEvent(const FString& EventType, const FString& Detail);

	bool GetCameraOpticalTransform(FTransform& OutTransform, double& OutPrewarpHFovDeg) const;
	static FVector2D InvertShaderDistortionUv(
		const FVector2D& UndistUv,
		double DistortionAspect,
		double InDistEnable,
		double InDistScale,
		double InDistK1,
		double InDistK2);

	static void ProjectWorldPoint(
		const FVector& WorldPointCm,
		const FTransform& CamWorldTransform,
		double InPrewarpHFovDeg,
		double RenderAspect,
		double DistortionAspect,
		double InDistEnable,
		double InDistScale,
		double InDistK1,
		double InDistK2,
		FVector& OutCamRelM,
		FVector2D& OutUndistUv,
		FVector2D& OutDistUv,
		bool& bOutInFront);

	void RecordSampleInternal(FTalonTargetGroundTruthSample& Sample, bool bCaptureFrame);
	bool CaptureSceneTargetToPng(UTextureRenderTarget2D* TargetRT, const FString& OutputPath);
	bool FlushCsvAndJson();
	static FString MakePresetSlug(ETalonTargetRoutePreset Preset);
	static FString GetCsvHeader();
	static FString FormatSampleCsvRow(const FTalonTargetGroundTruthSample& S);
	FString BuildSessionJson() const;
	FString FormatSampleJsonObject(const FTalonTargetGroundTruthSample& S) const;
	static FString FormatEventJsonObject(const FTalonScenarioEvent& E);
};
