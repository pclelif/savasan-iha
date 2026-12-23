#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonHssFailsafeManager.h"
#include "TalonKamikazeMissionManager.generated.h"

class ATalonCameraStreamActor;
class ATalonFlightBridgeActor;
class ACameraActor;
class AStaticMeshActor;
class FSocket;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UTalonControlsComponent;
class SWidget;
class STalonKamikazeHudPanel;
class STalonKamikazeReticleOverlay;

UENUM(BlueprintType)
enum class ETalonKamikazeCameraMode : uint8
{
	NoseIMX477    UMETA(DisplayName = "IMX477 Nose"),
	ChaseCam      UMETA(DisplayName = "Ownship Chase"),
	DiveTactical  UMETA(DisplayName = "Dive Side Tactical"),
	GroundUpCam   UMETA(DisplayName = "Target Ground Cam")
};

UENUM(BlueprintType)
enum class ETalonKamikazeScenarioPreset : uint8
{
	StandardDive  UMETA(DisplayName = "Standard Dive (45° Walls)"),
	OpenRunway    UMETA(DisplayName = "Open Runway QR"),
	Crosswind4    UMETA(DisplayName = "Crosswind 4 m/s"),
	HssApproach   UMETA(DisplayName = "HSS + Kamikaze"),
	LowAltAbort   UMETA(DisplayName = "Low-Alt Abort Safety")
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonKamikazeSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") double SimTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString ServerClockStr = TEXT("14:30:00.000");
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString ScenarioName = TEXT("kamikaze_standard_dive");
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString FsmState = TEXT("APPROACH");
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString ControlMode = TEXT("AUTONOMOUS");
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bJsbsimConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bKamikazeNetConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bWallsEnabled = true;

	// Ownship 6-DoF telemetry
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FVector OwnPosNedM = FVector(-80.0, 0.0, 118.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FRotator OwnRotDeg = FRotator(1.5, 0.0, 0.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float OwnSpeedMps = 17.2f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float NzG = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float MaxNzG = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float MinAltM = 118.0f;

	// QR Ground Target Geometry & Dive Gates
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float QrNorthM = 280.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float QrEastM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString ExpectedQrText = TEXT("milliTeknoloji");
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float HorizDistM = 360.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float SlantRangeM = 378.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float ElevationDeg = 18.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float DiveStartAltM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float DiveEndAltM = 0.0f;

	// Real-pixel QR Detector & Decoder Output
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString DetSource = TEXT("PREVIEW");
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bDetDetected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bDetDecoded = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString DetQrText;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString ConfirmedQrText;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") int32 ValidReads = 0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bDetFullAv = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FVector4f DetBboxUv = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float DetErrEx = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float DetErrEy = 0.0f;

	// Independent Ground-Truth QR Projection (Judge Audit & G-key comparison only)
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bGtInFrame = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bGtClear = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bGtFullAv = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FVector4f GtBboxUv = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);

	// Judge & Optional HSS
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bPacketSent = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") bool bJudgeValid = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float JudgeScore = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") FString AbortReason;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") float HssViolationSec = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|Kamikaze") TArray<FTalonHssZoneRuntime> Zones;
};

/**
 * Dedicated Kamikaze (QR Ground-Target Dive) Mission Manager for /Game/Talon1400/L_KamikazeTest.
 *
 * - Auto-starts real 200 Hz JSBSim 6-DoF runner (`Sim/kamikaze_mission_runner.py`) on Play (PIE)
 * - Keeps raw IMX477 TCP 5510 JPEG stream clean (zero HUD/overlay pollution) for live QR decoding
 * - Receives live Kamikaze FSM, QR quad/decoded text, load factor & judge state on UDP 5513
 * - Manages toggleable 45-degree 3 m shield plates around the 2 m x 2 m QR ground target
 * - Provides 4 tactical cameras (IMX477 Nose, Chase, Dive Side Tactical, Ground Up) + 4K raw capture
 */
UCLASS(Blueprintable, ClassGroup=(Talon))
class TALONCONTROLS_API ATalonKamikazeMissionManager : public AActor
{
	GENERATED_BODY()

public:
	ATalonKamikazeMissionManager();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") FVector OriginWorldCm = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<AActor> MainAircraft = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<AActor> NoseCameraRigActor = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<AActor> NosePlayerCameraActor = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<ATalonFlightBridgeActor> FlightBridge = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<ATalonCameraStreamActor> CameraStreamActor = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<AActor> QrTargetActor = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TArray<TObjectPtr<AActor>> ShieldWallActors;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<UTextureRenderTarget2D> StreamRenderTarget = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") TObjectPtr<UTextureRenderTarget2D> FullResRenderTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<UMaterialInterface> ActiveZoneMaterial = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<UMaterialInterface> PreWarnZoneMaterial = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<UMaterialInterface> InactiveZoneMaterial = nullptr;

	// QR Ground Target location (NED meters)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") float QrNorthM = 280.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") float QrEastM = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Kamikaze") FString ExpectedQrText = TEXT("milliTeknoloji");

	// Network & Runtime
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 KamikazeStateRxPort = 5513;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") bool bUseExternalQrDetector = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 ExternalQrDetPort = 5514;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Simulation") bool bAutoStartJsbsimOnPlay = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") float ConnectionTimeoutSec = 1.8f;

	// UI & Visual Toggles
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowHud = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowToolsDrawer = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowReticleOverlay = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowGroundTruthCompare = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowFlightTrails = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShow45DegWalls = true;

	// Interactive API
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleCameraView();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void SetCameraMode(ETalonKamikazeCameraMode NewMode);
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleHudVisibility();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleToolsDrawer();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleReticleOverlay();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleGroundTruthCompare();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleFlightTrails();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void Toggle45DegWalls();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void TogglePausePreview();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ResetMission();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void SelectScenarioPreset(ETalonKamikazeScenarioPreset NewPreset);
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleLiveJsbsimProcess();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") void ToggleDetectorSourceMode();
	UFUNCTION(BlueprintCallable, Category="Talon|Kamikaze") bool Capture4KRawAndQrLabel();

	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") ETalonKamikazeCameraMode GetCameraMode() const { return ActiveCameraMode; }
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") ETalonKamikazeScenarioPreset GetScenarioPreset() const { return ActivePreset; }
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") bool IsPreviewMoving() const { return bPreviewMoving; }
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") bool IsToolsDrawerVisible() const { return bShowToolsDrawer; }
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") bool IsLiveJsbsimProcessRunning() const;
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") bool IsExternalQrDetectorMode() const { return bUseExternalQrDetector; }
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") int32 GetExternalQrDetPort() const { return ExternalQrDetPort; }
	UFUNCTION(BlueprintPure, Category="Talon|Kamikaze") FTalonKamikazeSnapshot GetLatestSnapshot() const { return LatestSnapshot; }
	const TArray<FVector>& GetTrailNedPtsM() const { return TrailNedPtsM; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	TWeakObjectPtr<UTalonControlsComponent> MainControlsComp;
	TWeakObjectPtr<USceneCaptureComponent2D> NoseSceneCapture;
	TWeakObjectPtr<AActor> ChaseCameraActor;
	TWeakObjectPtr<ACameraActor> DiveTacticalCameraActor;
	TWeakObjectPtr<ACameraActor> GroundUpCameraActor;
	ETalonKamikazeCameraMode ActiveCameraMode = ETalonKamikazeCameraMode::NoseIMX477;
	ETalonKamikazeScenarioPreset ActivePreset = ETalonKamikazeScenarioPreset::StandardDive;
	bool bInputBound = false;

	// Optional HSS Cylinder Pool (for HssApproach scenario)
	TArray<TWeakObjectPtr<AStaticMeshActor>> ZoneCylinders;
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> ZoneDynamicMaterials;
	TArray<FString> ZoneVisualStatuses;
	TObjectPtr<UStaticMesh> CachedCylinderMesh = nullptr;

	// UDP 5513 Socket
	FSocket* KamikazeRxSocket = nullptr;
	bool bKamikazeNetConnected = false;
	double LastNetRxWorldTime = -100.0;
	FTalonKamikazeSnapshot NetSnapshot;
	FTalonKamikazeSnapshot LatestSnapshot;

	// Lightweight kinematic dive preview fallback (clearly tagged KINEMATIC PREVIEW when JSBSim isn't active)
	bool bPreviewMoving = true;
	double PreviewTimeSec = 0.0;
	FVector PreviewPosM = FVector(-80.0, 0.0, 118.0);
	FRotator PreviewRotDeg = FRotator(1.5, 0.0, 0.0);

	// 3D Flight trail (external cams only; never drawn in IMX477 Nose Cam!)
	TArray<FVector> TrailPtsCm;
	TArray<FVector> TrailNedPtsM;
	double TrailSampleAccumSec = 0.0;

	// Auto-managed live JSBSim subprocess
	FProcHandle LiveRunnerProc;
	int32 CaptureCounter = 0;

	// Render quality & SceneCapture throttle state (restored on EndPlay, matching L_LockOnTest)
	bool bCaptureThrottleApplied = false;
	bool bSavedCaptureEveryFrame = true;
	bool bSavedCaptureOnMovement = true;
	bool bRenderQualityOverridden = false;
	float SavedScreenPercentage = 100.0f;
	int32 SavedMotionBlur = 0;

	// Slate UI
	TSharedPtr<SWidget> UiOverlayRoot;
	TSharedPtr<STalonKamikazeReticleOverlay> ReticleOverlayWidget;
	TSharedPtr<STalonKamikazeHudPanel> HudPanelWidget;

	void ResolveDependencies();
	void EnsureInputBound();
	void OpenSocket();
	void CloseSocket();
	void PollKamikazePackets();
	void StopLiveJsbsimProcess();
	void StepPreviewFlight(float DeltaSeconds);
	void SyncShieldWallsVisibility(bool bVisible);
	void SyncZoneCylinderVisuals(const FTalonKamikazeSnapshot& Snap);
	void DrawExternalOverlays(const FTalonKamikazeSnapshot& Snap, float DeltaSeconds);
	void EnsureAuxCameras();
	void UpdateAuxCameras(float DeltaSeconds, bool bSnap);
	void CreateUiOverlay();
	void DestroyUiOverlay();
	void UpdateUiWidgets();
};
