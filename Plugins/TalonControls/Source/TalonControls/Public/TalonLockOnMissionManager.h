#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonLockOnMissionManager.generated.h"

class ATalonFlightBridgeActor;
class ACameraActor;
class FSocket;
class FInternetAddr;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UMaterialInstance;
class UTalonControlsComponent;
class SWidget;
class STalonLockOnReticleOverlay;
class STalonLockOnHudPanel;

UENUM(BlueprintType)
enum class ETalonTileScanMode : uint8
{
	Off     UMETA(DisplayName = "OFF (Full Frame)"),
	Grid2x2 UMETA(DisplayName = "2x2 (4 Tiles)"),
	Grid3x3 UMETA(DisplayName = "3x3 (9 Tiles)"),
	Grid4x3 UMETA(DisplayName = "4x3 (12 Tiles)")
};

UENUM(BlueprintType)
enum class ETalonLockOnCameraMode : uint8
{
	NoseIMX477   UMETA(DisplayName = "IMX477 Nose"),
	ChaseCam     UMETA(DisplayName = "Ownship Chase"),
	AirToAirCam  UMETA(DisplayName = "Air-to-Air Tactical"),
	RivalViewCam UMETA(DisplayName = "Rival Wingman")
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonRivalGroundTruth
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString RivalId = TEXT("rival_1");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bActive = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString Maneuver = TEXT("STANDBY");

	// World state (UE cm & Local [North_m, East_m, AltAGL_m])
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector PosUeCm = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector PosNedM = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FRotator RotDeg = FRotator::ZeroRotator;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector VelMps = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float SpeedMps = 0.0f;

	// Relative geometry to Ownship / IMX477 camera
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector CameraRelPosM = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float Distance3DM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float AzimuthDeg = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float ElevationDeg = 0.0f;

	// Exact IMX477 Ground-Truth HH projection (normalized UV [0..1] and 4K px)
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bInFront = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bInFov = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bPartiallyInFov = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bFullyVisible = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bInHitZoneAV = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D CenterUv = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D BBoxMinUv = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D BBoxMaxUv = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float BBoxWidthPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float BBoxHeightPct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float BBoxMaxPct = 0.0f;
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonDetectorState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") double LastRxWorldTime = -100.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") double SimTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 FrameSeq = 0;

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString DetectorSource = TEXT("NONE");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString ControlMode = TEXT("AUTONOMOUS");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString FsmState = TEXT("SEARCH");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString TargetId = TEXT("rival_1");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString LastLockedId;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString ServerClockStr = TEXT("00:00:00.000");

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bDetected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float Confidence = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float LatencyMs = 0.0f;

	// Detector AH rectangle in normalized IMX477 image UV [0..1]
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D AhMinUv = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D AhMaxUv = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D PredictedUv = FVector2D(-1.0, -1.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bHasPredictedUv = false;

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float ErrEx = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float ErrEy = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float LockSec = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float RequiredLockSec = 4.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 LocksConfirmed = 0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 PacketSentCount = 0;

	// Independent Judge Audit (computed by Unreal comparing Detector AH vs GT HH under 2026 Sartname 6.1.1)
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bJudgeFrameValid = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float JudgeCoveragePct = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float JudgeIoU = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bJudgeCenterAligned = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bJudgeSize5Pct = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bJudgeSize6Pct = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float JudgeContinuousLockSec = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 JudgeValidLocks = 0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString JudgeVerdict = TEXT("WAITING");

	// Adaptive SAHI Tiled Search telemetry (when target is lost/distant)
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString ScanMode = TEXT("FULL");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 ScanGridCols = 1;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 ScanGridRows = 1;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 ScanTileIdx = -1;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 ScanTileCount = 1;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D ScanTileMinUv = FVector2D::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector2D ScanTileMaxUv = FVector2D(1.0, 1.0);
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonLockOnSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") double SimTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FString ScenarioName = TEXT("STANDBY");
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") int32 RandomSeed = 42;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bOwnshipConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bRivalsConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") bool bOwnshipInArena = true;

	// Ownship state & live control outputs (for onboard OSD PWM & virtual stick dials)
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector OwnPosNedM = FVector(0.0, 0.0, 100.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FRotator OwnRotDeg = FRotator(1.5, 0.0, 0.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FVector OwnVelMps = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float OwnSpeedMps = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float OwnLoadFactorG = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float OwnAileronCmd = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float OwnElevatorCmd = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float OwnRudderCmd = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float OwnThrottleNorm = 0.45f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") float MeasuredFps = 60.0f;

	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FTalonRivalGroundTruth Rival1;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FTalonRivalGroundTruth Rival2;
	UPROPERTY(BlueprintReadOnly, Category="Talon|LockOn") FTalonDetectorState Detector;
};

/**
 * Dedicated Air-to-Air Autonomous Lock-On Mission Manager for /Game/Talon1400/L_LockOnTest.
 *
 * Completely independent from ATalonTargetTrackingManager so L_TargetTrackingTest remains untouched.
 * - Receives live 6-DoF rival kinematics for Rival 1 (Red) & optional Rival 2 (Blue) on UDP 5509
 * - Receives live AI / CV detector AH bounding boxes & FSM telemetry on UDP 5508
 * - Streams synchronized multi-rival Ground-Truth HH state (with explicit oracle label) on UDP 5507
 * - Runs real-time TEKNOFEST 2026 Sartname 6.1.1 judge validation comparing Detector AH vs GT HH
 * - Provides 4 tactical cameras (IMX477 Nose, Ownship Chase, Air-to-Air Tactical, Rival Wingman)
 *   and clean translucent HUD + server clock + competition red AH lock box
 */
UCLASS(Blueprintable, ClassGroup=(Talon))
class TALONCONTROLS_API ATalonLockOnMissionManager : public AActor
{
	GENERATED_BODY()

public:
	ATalonLockOnMissionManager();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	FVector OriginWorldCm = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<AActor> MainAircraft = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<AActor> Rival1Aircraft = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<AActor> Rival2Aircraft = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<AActor> NoseCameraRigActor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<AActor> NosePlayerCameraActor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<ATalonFlightBridgeActor> FlightBridge = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<UTextureRenderTarget2D> StreamRenderTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<UTextureRenderTarget2D> FullResRenderTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|LockOn")
	TObjectPtr<UMaterialInstance> LensDistortionMI = nullptr;

	// Competition Airspace Bounds (meters in local [N, E, AltAGL])
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Arena") FVector2D ArenaNorthBoundsM = FVector2D(-200.0, 650.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Arena") FVector2D ArenaEastBoundsM = FVector2D(-400.0, 400.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Arena") FVector2D ArenaAltBoundsM = FVector2D(35.0, 165.0);

	// Network ports (clean separation from UDP 5505 ownship in / UDP 5506 ROS out / TCP 5510 JPEG)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 RivalStateRxPort = 5509;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 DetectorRxPort = 5508;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") FString GroundTruthTxIp = TEXT("127.0.0.1");
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 GroundTruthTxPort = 5507;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") bool bEnableGroundTruthUdpOut = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") float ConnectionTimeoutSec = 1.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") bool bUseExternalAiDetector = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 ExternalAiDetPort = 5512;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Simulation") bool bAutoStartJsbsimOnPlay = true;

	// IMX477 Optical parameters (matching BP_IMX477CameraRig)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477") int32 NativeImageWidth = 4056;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477") int32 NativeImageHeight = 3040;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|IMX477") float PrewarpHFovDeg = 123.80f;

	// UI Toggles (SAS Aerospace competition-broadcast OSD + collapsible Tools drawer)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowHud = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowToolsDrawer = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowReticleOverlay = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowScanGridOverlay = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowGroundTruthCompare = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowFlightTrails = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowArenaBounds = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bPreviewRival2Visible = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Vision") ETalonTileScanMode TileScanMode = ETalonTileScanMode::Grid3x3;

	// Interactive & Automation API
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleCameraView();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void SetCameraMode(ETalonLockOnCameraMode NewMode);
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleHudVisibility();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleToolsDrawer();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleReticleOverlay();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleScanGridOverlay();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void SetTileScanMode(ETalonTileScanMode NewMode);
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void CycleTileScanMode();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleGroundTruthCompare();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleFlightTrails();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void TogglePreviewRival2();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleStandbyPreviewMotion();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ResetBuiltinFlight();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleLiveJsbsimProcess();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void ToggleDetectorSourceMode();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") FString CaptureFullResRawSnapshot();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") void FinishPendingShaderCompilation();
	UFUNCTION(BlueprintCallable, Category="Talon|LockOn") FTalonLockOnSnapshot ComputeSnapshotNow();

	// Live viewport projection for 0-frame-lag framing & exact 4:3 sensor -> live viewport remap in Slate OnPaint
	bool ProjectLiveActorToViewportUv(const AActor* Actor, FVector2D& OutCenterUv, FVector2D& OutMinUv, FVector2D& OutMaxUv) const;
	FVector2D MapSensorUvToViewportUv(const FVector2D& SensorUv) const;
	void MapSensorBoxToViewportUv(const FVector2D& SensorMinUv, const FVector2D& SensorMaxUv, FVector2D& OutVpMinUv, FVector2D& OutVpMaxUv) const;

	// Getters for Slate HUD
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") ETalonLockOnCameraMode GetCameraMode() const { return ActiveCameraMode; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsNoseCameraActive() const { return ActiveCameraMode == ETalonLockOnCameraMode::NoseIMX477; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsHudVisible() const { return bShowHud; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsToolsDrawerVisible() const { return bShowToolsDrawer; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsReticleVisible() const { return bShowReticleOverlay; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsScanGridVisible() const { return bShowScanGridOverlay; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") ETalonTileScanMode GetTileScanMode() const { return TileScanMode; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsGroundTruthCompareVisible() const { return bShowGroundTruthCompare; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsFlightTrailsVisible() const { return bShowFlightTrails; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsStandbyPreviewMoving() const { return bStandbyPreviewMoving; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsLiveJsbsimProcessRunning() const;
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") bool IsExternalAiDetectorMode() const { return bUseExternalAiDetector; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") int32 GetExternalAiDetPort() const { return ExternalAiDetPort; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") FTalonLockOnSnapshot GetLatestSnapshot() const { return LatestSnapshot; }
	UFUNCTION(BlueprintPure, Category="Talon|LockOn") FString GetLastStatusMessage() const { return LastStatusMessage; }
	AActor* GetRivalActorById(const FString& RivalId) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	struct FRivalNetState
	{
		FString Id;
		bool bActive = false;
		bool bPoseInitialized = false;
		FString Maneuver = TEXT("STANDBY");
		FVector AnchorLocCm = FVector(1200.0, 0.0, 9850.0);
		FVector VelCmPerSec = FVector::ZeroVector;
		FQuat TargetQuat = FQuat::Identity;
		FVector RenderLocCm = FVector(1200.0, 0.0, 9850.0);
		FQuat RenderQuat = FQuat::Identity;
		float SpeedMps = 0.0f;
		float AilCmd = 0.0f;
		float ElevCmd = 0.0f;
		float RudCmd = 0.0f;
		float PropRpm = 6000.0f;
		float TimeSincePacketSec = 0.0f;

		// Cached visual components for surface/prop animation & tight real-mesh bounding hull
		bool bCompsResolved = false;
		USceneComponent* HingeAilL = nullptr;
		USceneComponent* HingeAilR = nullptr;
		USceneComponent* HingeVtL = nullptr;
		USceneComponent* HingeVtR = nullptr;
		USceneComponent* PropPivot = nullptr;
		TMap<FName, FQuat> BaseRots;
		TArray<FVector> LocalHullPtsCm;
	};

	FRivalNetState Rival1State;
	FRivalNetState Rival2State;
	bool bRivalsConnected = false;
	double LastRivalRxWorldTime = -100.0;
	double RivalPacketSimTimeSec = 0.0;
	FString ActiveScenarioName = TEXT("AIRBORNE STANDBY");
	int32 ActiveRandomSeed = 42;

	// Built-in continuous dual-aircraft airborne kinematic flight (runs immediately on Play until JSBSim connects)
	bool bStandbyPreviewMoving = true;
	double StandbyPreviewTimeSec = 0.0;
	FVector BuiltinOwnPosM = FVector(0.0, 0.0, 100.0);
	FVector BuiltinOwnVelMps = FVector(16.6, 0.0, 0.0);
	float BuiltinOwnHeadingDeg = 0.0f;
	float BuiltinOwnPitchDeg = 1.5f;
	float BuiltinOwnRollDeg = 0.0f;
	float BuiltinOwnSpeedMps = 16.6f;
	FString BuiltinTargetId = TEXT("rival_1");
	FString BuiltinLastLockedId;
	float BuiltinLockTimerSec = 0.0f;
	int32 BuiltinLocksConfirmed = 0;
	int32 BuiltinR1WpIdx = 0;
	int32 BuiltinR2WpIdx = 0;
	FVector BuiltinR1PosM = FVector(16.0, 1.5, 98.5);
	float BuiltinR1HdgDeg = 0.0f;
	float BuiltinR1PitchDeg = 1.5f;
	float BuiltinR1RollDeg = 0.0f;
	FVector BuiltinR2PosM = FVector(30.0, 6.0, 100.5);
	float BuiltinR2HdgDeg = 0.0f;
	float BuiltinR2PitchDeg = 1.5f;
	float BuiltinR2RollDeg = 0.0f;
	bool bBuiltinChaseInit = false;
	float BuiltinChaseYawDeg = 0.0f;
	float SmoothedFps = 60.0f;
	double PreviewScanAccumSec = 0.0;
	int32 PreviewScanTileIdx = 0;

	// Optional child Python process handle (launched on demand from HUD button)
	FProcHandle LiveRunnerProc;

	void StepBuiltinRivalKinematic(
		FVector& PosM, float& HdgDeg, float& PitchDeg, float& RollDeg, int32& WpIdx,
		const TArray<FVector2D>& Wps, float BaseAltM, float SpeedMps, float WeaveAmpDeg, float WeaveFreq,
		float DeltaSeconds, FRivalNetState& OutState, AActor* RivalActor);
	void UpdateBuiltinChaseCamera(float DeltaSeconds, bool bSnap);
	void StopLiveJsbsimProcess();

	// Incoming detector state (UDP 5508)
	FTalonDetectorState DetectorState;
	bool bJudgeAutonomousAtEntry = true;
	bool bJudgeWasInAv = false;
	bool bJudgeCurrentLockCounted = false;
	FString JudgeLastLockedTargetId;

	// Sockets
	FSocket* RivalRxSocket = nullptr;
	FSocket* DetectorRxSocket = nullptr;
	FSocket* GtTxSocket = nullptr;
	TSharedPtr<FInternetAddr> GtTxAddr;
	double GtTxAccumSec = 0.0;

	// Scene dependencies
	TWeakObjectPtr<UTalonControlsComponent> MainControlsComp;
	TWeakObjectPtr<USceneCaptureComponent2D> NoseSceneCapture;
	TWeakObjectPtr<AActor> ChaseCameraActor;
	TWeakObjectPtr<ACameraActor> AirToAirCameraActor;
	TWeakObjectPtr<ACameraActor> RivalViewCameraActor;
	ETalonLockOnCameraMode ActiveCameraMode = ETalonLockOnCameraMode::NoseIMX477;
	bool bInputBound = false;

	bool bA2ACamInit = false;
	FVector SmoothedA2ALoc = FVector::ZeroVector;
	FQuat SmoothedA2ARot = FQuat::Identity;

	bool bRivalCamInit = false;
	FVector SmoothedRivalCamLoc = FVector::ZeroVector;
	FQuat SmoothedRivalCamRot = FQuat::Identity;

	// 3D Flight trails (external cameras only; never pollutes IMX477 nose feed)
	TArray<FVector> OwnTrailPtsCm;
	TArray<FVector> Rival1TrailPtsCm;
	TArray<FVector> Rival2TrailPtsCm;
	double TrailSampleAccumSec = 0.0;

	// Cached IMX477 distortion parameters
	double DistEnable = 1.0;
	double DistScale = 0.690413;
	double DistK1 = 0.1982295;
	double DistK2 = 0.0;
	double SensorAspectRatio = 1.3342105;

	// Render CVars & idle SceneCapture state saved/restored cleanly
	bool bRenderQualityOverridden = false;
	int32 SavedAAMethod = 2;
	float SavedScreenPercentage = 100.0f;
	float SavedSharpen = 0.0f;
	float SavedLodScale = 1.0f;
	int32 SavedMotionBlur = 0;
	bool bSavedCaptureEveryFrame = false;
	bool bSavedCaptureOnMovement = false;
	bool bCaptureThrottleApplied = false;

	FTalonLockOnSnapshot LatestSnapshot;
	FString LastStatusMessage = TEXT("Airborne Ready — start ./Sim/run_lockon_mission.sh");

	TSharedPtr<SWidget> UiOverlayRoot;
	TSharedPtr<STalonLockOnReticleOverlay> ReticleWidget;
	TSharedPtr<STalonLockOnHudPanel> HudPanelWidget;

	void ResolveDependencies();
	void RefreshDistortionParameters();
	void ApplyMissionRenderQuality();
	void RestoreMissionRenderQuality();
	void EnsureInputBound();
	void OpenSockets();
	void CloseSockets();
	void CreateUiOverlay();
	void DestroyUiOverlay();
	void UpdateUiWidgets();

	void PollRivalPackets();
	void PollDetectorPackets();
	void ApplyRivalPacketJson(const FString& JsonPayload);
	void ApplyDetectorPacketJson(const FString& JsonPayload);
	void UpdateRivalActorPose(AActor* Actor, FRivalNetState& State, float DeltaSeconds, bool bSnap);
	void ResolveRivalVisualComps(AActor* Actor, FRivalNetState& State);
	void AnimateRivalVisuals(FRivalNetState& State, float DeltaSeconds);
	void StepStandbyAirbornePreview(float DeltaSeconds);

	void EnsureTacticalCameras();
	void UpdateAirToAirCamera(float DeltaSeconds, bool bSnap);
	void UpdateRivalViewCamera(float DeltaSeconds, bool bSnap);
	void UpdateAndDrawFlightTrails(float DeltaSeconds);
	void DrawArenaBoundsDebug();

	bool GetCameraOpticalTransform(FTransform& OutTransform, double& OutPrewarpHFovDeg) const;
	FTalonRivalGroundTruth ComputeRivalGroundTruth(const AActor* RivalActor, const FRivalNetState& State, const FTransform& CamTx, double PrewarpHFov) const;
	void RunJudgeAudit(float DeltaSeconds, FTalonLockOnSnapshot& Snap);
	void SendGroundTruthUdp(const FTalonLockOnSnapshot& Snap);

	const TArray<FVector>& GetRivalLocalHullPts(const AActor* Actor) const;
	static FVector2D ApplyForwardShaderDistortionUv(const FVector2D& DistUv, double DistortionAspect, double InDistEnable, double InDistScale, double InDistK1, double InDistK2);
	static FVector2D InvertShaderDistortionUv(const FVector2D& UndistUv, double DistortionAspect, double InDistEnable, double InDistScale, double InDistK1, double InDistK2);
	static void ProjectWorldPoint(const FVector& WorldPointCm, const FTransform& CamTx, double InPrewarpHFovDeg, double RenderAspect, double DistortionAspect, double InDistEnable, double InDistScale, double InDistK1, double InDistK2, FVector& OutCamRelM, FVector2D& OutUndistUv, FVector2D& OutDistUv, bool& bOutInFront);
	bool CaptureSceneTargetToPng(UTextureRenderTarget2D* TargetRT, const FString& OutputPath);
};
