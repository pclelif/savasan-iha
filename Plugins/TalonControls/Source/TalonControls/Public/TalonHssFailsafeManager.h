#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonHssFailsafeManager.generated.h"

class ATalonFlightBridgeActor;
class ACameraActor;
class AStaticMeshActor;
class FSocket;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class USceneCaptureComponent2D;
class UTalonControlsComponent;
class SWidget;
class STalonHssFailsafeHudPanel;

UENUM(BlueprintType)
enum class ETalonHssCameraMode : uint8
{
	ChaseCam      UMETA(DisplayName = "Ownship Chase"),
	OverviewCam   UMETA(DisplayName = "Tactical Overview"),
	NoseIMX477    UMETA(DisplayName = "IMX477 Nose")
};

UENUM(BlueprintType)
enum class ETalonHssScenarioPreset : uint8
{
	DynamicHss      UMETA(DisplayName = "Dynamic HSS"),
	HssCorridor     UMETA(DisplayName = "HSS Corridor"),
	TelemetryRtl    UMETA(DisplayName = "Control Link Loss -> RTL"),
	RcTerminate     UMETA(DisplayName = "RC Loss -> Terminate"),
	GeofenceTest    UMETA(DisplayName = "Geofence Recovery"),
	DetWatchdog     UMETA(DisplayName = "False Det & Watchdog")
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonHssZoneRuntime
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString ZoneId = TEXT("hss_1");
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString ZoneType = TEXT("HSS");
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString Status = TEXT("INACTIVE"); // INACTIVE, PRE_WARNING, ACTIVE
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float CenterNorthM = 200.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float CenterEastM = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float RadiusM = 55.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float PreWarnSec = 2.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float ActivateSec = 6.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float DeactivateSec = 120.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float SecToActive = 0.0f;
};

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonHssSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") double SimTimeSec = 0.0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString ScenarioName = TEXT("DYNAMIC HSS");
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") bool bJsbsimConnected = false;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") bool bHssNetConnected = false;

	// Ownship state (NED meters + Alt AGL)
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FVector OwnPosNedM = FVector(10.0, 0.0, 100.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FRotator OwnRotDeg = FRotator(1.5, 0.0, 0.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float OwnSpeedMps = 16.8f;

	// HSS & Safety Judge state (TEKNOFEST 2026 Sartname 6.3, 7.2.2 & Section 9)
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString FailsafeMode = TEXT("AUTONOMOUS_PATROL");
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString FailsafeReason = TEXT("NOMINAL");
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString ControlMode = TEXT("AUTONOMOUS");
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") bool bTelemetryOk = true;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") bool bRcOk = true;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") bool bInArena = true;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FString NearestHssId;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float NearestClearanceM = 999.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float HssViolationSec = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float HssPenaltyPts = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") int32 GeofenceBreachCount = 0;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float TotalPenaltyPts = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") FVector2D HomeNorthEastM = FVector2D(0.0, 0.0);
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") float HomeOrbitRadiusM = 65.0f;
	UPROPERTY(BlueprintReadOnly, Category="Talon|HSS") TArray<FTalonHssZoneRuntime> Zones;
};

/**
 * Dedicated HSS (Dynamic No-Fly Zones) & Emniyet/Failsafe Manager for /Game/Talon1400/L_FailsafeTest.
 *
 * - Runs immediate built-in airborne KTR 5 HSS avoidance & interactive Failsafe demos on Play (PIE)
 * - Seamlessly accepts live 200 Hz JSBSim 6-DoF ownship (UDP 5505) + mock HSS server / failsafe state (UDP 5511)
 * - Renders translucent vertical red/amber 3D cylinders (no physical collision) + ground rings + 3D flight trail
 * - Displays minimalist dark-glass HUD with live 2D YKI Tactical Mini-Map (per Sartname 6.4.2 & 7.2.2)
 */
UCLASS(Blueprintable, ClassGroup=(Talon))
class TALONCONTROLS_API ATalonHssFailsafeManager : public AActor
{
	GENERATED_BODY()

public:
	ATalonHssFailsafeManager();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") FVector OriginWorldCm = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<AActor> MainAircraft = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<AActor> NosePlayerCameraActor = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<ATalonFlightBridgeActor> FlightBridge = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<UMaterialInterface> ActiveZoneMaterial = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<UMaterialInterface> PreWarnZoneMaterial = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|HSS") TObjectPtr<UMaterialInterface> InactiveZoneMaterial = nullptr;

	// Competition Arena Bounds (local meters)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Arena") FVector2D ArenaNorthBoundsM = FVector2D(-200.0, 650.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Arena") FVector2D ArenaEastBoundsM = FVector2D(-400.0, 400.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Arena") FVector2D ArenaAltBoundsM = FVector2D(35.0, 165.0);

	// Network (separate from all existing ports)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") int32 HssStateRxPort = 5511;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Simulation") bool bAutoStartJsbsimOnPlay = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Network") float ConnectionTimeoutSec = 1.5f;

	// UI Toggles
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowHud = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowToolsDrawer = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowMiniMap = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|UI") bool bShowFlightTrails = true;

	// Interactive API
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ToggleCameraView();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void SetCameraMode(ETalonHssCameraMode NewMode);
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ToggleHudVisibility();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ToggleToolsDrawer();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ToggleMiniMap();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ToggleFlightTrails();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void TogglePauseFlight();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ResetMission();
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void SelectScenarioPreset(ETalonHssScenarioPreset NewPreset);
	UFUNCTION(BlueprintCallable, Category="Talon|HSS") void ToggleLiveJsbsimProcess();

	UFUNCTION(BlueprintPure, Category="Talon|HSS") ETalonHssCameraMode GetCameraMode() const { return ActiveCameraMode; }
	UFUNCTION(BlueprintPure, Category="Talon|HSS") ETalonHssScenarioPreset GetScenarioPreset() const { return ActivePreset; }
	UFUNCTION(BlueprintPure, Category="Talon|HSS") bool IsFlightMoving() const { return bBuiltinMoving; }
	UFUNCTION(BlueprintPure, Category="Talon|HSS") bool IsToolsDrawerVisible() const { return bShowToolsDrawer; }
	UFUNCTION(BlueprintPure, Category="Talon|HSS") bool IsMiniMapVisible() const { return bShowMiniMap; }
	UFUNCTION(BlueprintPure, Category="Talon|HSS") bool IsFlightTrailsVisible() const { return bShowFlightTrails; }
	UFUNCTION(BlueprintPure, Category="Talon|HSS") bool IsLiveJsbsimProcessRunning() const;
	UFUNCTION(BlueprintPure, Category="Talon|HSS") FTalonHssSnapshot GetLatestSnapshot() const { return LatestSnapshot; }
	const TArray<FVector2D>& GetMiniMapTrailNedM() const { return TrailNedPtsM; }
	bool ProjectWorldToViewportUv(const FVector& WorldPosCm, FVector2D& OutUv) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	// Dependencies
	TWeakObjectPtr<UTalonControlsComponent> MainControlsComp;
	TWeakObjectPtr<USceneCaptureComponent2D> NoseSceneCapture;
	TWeakObjectPtr<AActor> ChaseCameraActor;
	TWeakObjectPtr<ACameraActor> OverviewCameraActor;
	ETalonHssCameraMode ActiveCameraMode = ETalonHssCameraMode::ChaseCam;
	ETalonHssScenarioPreset ActivePreset = ETalonHssScenarioPreset::DynamicHss;
	bool bInputBound = false;

	// 3D Translucent Cylinder Pool
	TArray<TWeakObjectPtr<AStaticMeshActor>> ZoneCylinders;
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> ZoneDynamicMaterials;
	TArray<FString> ZoneVisualStatuses;
	TObjectPtr<UStaticMesh> CachedCylinderMesh = nullptr;

	// Socket (UDP 5511)
	FSocket* HssRxSocket = nullptr;
	bool bHssNetConnected = false;
	double LastHssRxWorldTime = -100.0;
	FTalonHssSnapshot NetSnapshot;

	// Lightweight kinematic fallback, clearly marked as preview when JSBSim is unavailable.
	bool bBuiltinMoving = true;
	double BuiltinTimeSec = 0.0;
	FVector BuiltinPosM = FVector(10.0, 0.0, 100.0);
	float BuiltinHeadingDeg = 0.0f;
	float BuiltinPitchDeg = 1.5f;
	float BuiltinRollDeg = 0.0f;
	float BuiltinSpeedMps = 16.8f;
	int32 BuiltinWpIdx = 0;
	TArray<FVector2D> BuiltinWaypoints;
	TArray<FTalonHssZoneRuntime> BuiltinZones;
	TMap<FString, float> BuiltinTangentSides;
	float BuiltinViolationSec = 0.0f;
	float BuiltinTelDropSec = 0.0f;
	float BuiltinRcDropSec = 0.0f;
	bool bBuiltinRtlActive = false;
	bool bBuiltinTerminateActive = false;
	int32 BuiltinFenceBreaches = 0;
	bool bBuiltinWasOutFence = false;
	bool bChaseInit = false;
	float ChaseYawDeg = 0.0f;
	bool bOverviewInit = false;
	FVector OverviewLoc = FVector::ZeroVector;
	FQuat OverviewRot = FQuat::Identity;

	// Flight trail (3D UE cm + 2D Mini-Map NED m)
	TArray<FVector> TrailPtsCm;
	TArray<FVector2D> TrailNedPtsM;
	double TrailSampleAccumSec = 0.0;

	// Render CVar & idle SceneCapture cleanup
	bool bSavedCaptureEveryFrame = false;
	bool bSavedCaptureOnMovement = false;
	bool bCaptureThrottleApplied = false;

	// Child Python JSBSim 6-DoF launcher handle
	FProcHandle LiveRunnerProc;

	FTalonHssSnapshot LatestSnapshot;
	TSharedPtr<SWidget> UiOverlayRoot;
	TSharedPtr<STalonHssFailsafeHudPanel> HudPanelWidget;

	void ResolveDependencies();
	void EnsureInputBound();
	void OpenSocket();
	void CloseSocket();
	void PollHssPackets();
	void ApplyHssPacketJson(const FString& JsonPayload);
	void StopLiveJsbsimProcess();

	void SetupBuiltinScenario(ETalonHssScenarioPreset Preset);
	void StepBuiltinFlight(float DeltaSeconds);
	void UpdateBuiltinChaseCamera(float DeltaSeconds, bool bSnap);
	void EnsureOverviewCamera();
	void UpdateOverviewCamera(float DeltaSeconds, bool bSnap);

	void EnsureZoneCylinderPool(int32 Count);
	void SyncZoneCylinderVisuals(const FTalonHssSnapshot& Snap);
	void DrawTacticalOverlays(const FTalonHssSnapshot& Snap, float DeltaSeconds);

	void CreateUiOverlay();
	void DestroyUiOverlay();
	void UpdateUiWidgets();
};
