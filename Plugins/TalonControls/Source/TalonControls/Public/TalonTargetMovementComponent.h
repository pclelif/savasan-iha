#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TalonTargetMovementComponent.generated.h"

class USceneComponent;

UENUM(BlueprintType)
enum class ETalonTargetRoutePreset : uint8
{
	CloseFollow     UMETA(DisplayName = "Close Follow"),
	Approach        UMETA(DisplayName = "Approach"),
	LateralPass     UMETA(DisplayName = "Lateral Pass"),
	DistantTarget   UMETA(DisplayName = "Distant Target"),
	ExitAndReenter  UMETA(DisplayName = "Exit and Re-enter"),
	CustomWaypoints UMETA(DisplayName = "Custom Waypoints")
};

/**
 * Independent kinematic waypoint motion model for the rival Talon 1400
 * (BP_TargetAircraft); this is not a validated aerodynamic flight model. Supports repeatable presets that initialize
 * relative to the main aircraft's position, altitude, and heading, and adapt
 * cleanly whether the main aircraft is on standby or flying live under JSBSim.
 */
UCLASS(ClassGroup=(Talon), meta=(BlueprintSpawnableComponent))
class TALONCONTROLS_API UTalonTargetMovementComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UTalonTargetMovementComponent();

	/** World origin in UE cm corresponding to local (North=0, East=0, AltAGL=0) m. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	FVector OriginWorldCm = FVector::ZeroVector;

	/** Active scenario preset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	ETalonTargetRoutePreset RoutePreset = ETalonTargetRoutePreset::CloseFollow;

	/** Initial world position in local meters: (North_m, East_m, AltAGL_m). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	FVector InitialPositionM = FVector(12.0, -2.5, 4.4);

	/** Initial heading in degrees (0 = +X North, +90 = +Y East). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	float InitialHeadingDeg = 18.0f;

	/** Target airspeed in m/s (adjustable 8-32 m/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target", meta=(ClampMin="6.0", ClampMax="45.0"))
	float CruiseSpeedMps = 16.0f;

	/** Live vertical altitude offset applied on top of scenario trajectory (meters). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target", meta=(ClampMin="-20.0", ClampMax="120.0"))
	float AltitudeOffsetM = 0.0f;

	/** Maximum coordinated bank angle during turns (degrees). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target", meta=(ClampMin="10.0", ClampMax="65.0"))
	float MaxBankAngleDeg = 42.0f;

	/** Maximum pitch angle magnitude (degrees). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target", meta=(ClampMin="5.0", ClampMax="35.0"))
	float MaxPitchDeg = 20.0f;

	/** Loop seamlessly around the scenario trajectory. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	bool bLoopRoute = true;

	/** If true, starts flying automatically on BeginPlay (kept false when managed by TargetTrackingManager). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	bool bAutoStartOnBeginPlay = false;

	/** Animate propeller rotation and aileron/V-tail hinges during flight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	bool bAnimateSurfacesAndPropeller = true;

	/** Control waypoints in local meters: (North_m, East_m, AltAGL_m) defining the smooth spline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target")
	TArray<FVector> WaypointsMeters;

	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void StartMovement();

	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void StopMovement();

	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void ResetToInitialState();

	/**
	 * Anchor the active preset relative to the main aircraft's current position (m),
	 * horizontal heading (deg), and airspeed (m/s). When MainSpeedMps >= 4.0 m/s,
	 * builds an independent forward-advancing airborne encounter corridor so both
	 * aircraft reliably meet in the main camera during live JSBSim flights.
	 */
	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void ConfigureForMainAircraftState(
		ETalonTargetRoutePreset NewPreset,
		const FVector& MainPosMeters,
		float MainHeadingDeg,
		float MainSpeedMps,
		bool bResetPose = true);

	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void ApplyRoutePreset(ETalonTargetRoutePreset NewPreset, bool bResetPose = true);

	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void SetCruiseSpeedMps(float NewSpeedMps);

	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void SetAltitudeOffsetM(float NewOffsetM);

	/** Deterministic simulation advance (called from Tick when moving, or directly by test harness). */
	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	void StepMotion(float DeltaSeconds);

	/** Minimum 3D separation bubble against main aircraft (meters). Prevents mid-air mesh clipping cleanly. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Target", meta=(ClampMin="2.0", ClampMax="15.0"))
	float MinSafetySeparationM = 4.2f;

	/** Apply smooth climb/lateral evasive separation if the rival gets closer than MinSafetySeparationM to MainPosMeters. */
	UFUNCTION(BlueprintCallable, Category="Talon|Target")
	bool EnforceSafetySeparation(const FVector& MainPosMeters, float DeltaSeconds);

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	bool IsSafetySeparationActive() const { return bSafetySeparationActive; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	bool IsMoving() const { return bIsMoving; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	bool IsAirborneCorridorMode() const { return bAirborneCorridorActive; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	float GetCurrentSpeedMps() const { return CurrentSpeedMps; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	int32 GetCurrentWaypointIndex() const { return CurrentWaypointIndex; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	int32 GetWaypointCount() const { return WaypointsMeters.Num(); }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	FVector GetPositionMeters() const { return CurrentPositionM; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	FVector GetVelocityMetersPerSec() const { return CurrentVelocityMps; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	FRotator GetAttitudeDeg() const { return FRotator(CurrentPitchDeg, CurrentHeadingDeg, CurrentRollDeg); }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	double GetTargetSimTimeSec() const { return TargetSimTimeSec; }

	UFUNCTION(BlueprintPure, Category="Talon|Target")
	FString GetRoutePresetDisplayName() const;

	static FString RoutePresetToString(ETalonTargetRoutePreset Preset);

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaSeconds, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	bool bIsMoving = false;
	bool bComponentsResolved = false;
	bool bAirborneCorridorActive = false;
	bool bSafetySeparationActive = false;
	FVector SafetyOffsetM = FVector::ZeroVector;

	// Anchor frame captured at scenario initialization (independent world reference!)
	FVector AnchorPosM = FVector(0.0, 0.0, 2.0);
	float AnchorHeadingDeg = 0.0f;
	float AnchorMainSpeedMps = 0.0f;

	FVector CurrentPositionM = FVector(12.0, -2.5, 4.4);
	FVector CurrentVelocityMps = FVector::ZeroVector;
	float CurrentHeadingDeg = 18.0f;
	float CurrentPitchDeg = 0.0f;
	float CurrentRollDeg = 0.0f;
	float CurrentSpeedMps = 16.0f;
	int32 CurrentWaypointIndex = 0;
	double TargetSimTimeSec = 0.0;

	// Dense arc-length parameterized Catmull-Rom lookup table for smooth kinematic path following
	TArray<FVector> SplineSamplesM;
	TArray<double> SplineCumDistM;
	double SplineTotalLengthM = 0.0;
	double CurrentArcDistM = 0.0;
	bool bSplineClosed = true;

	// Visual hinge & propeller references (resolved from BP_TargetAircraft)
	USceneComponent* HingeAileronL = nullptr;
	USceneComponent* HingeAileronR = nullptr;
	USceneComponent* HingeVTailL = nullptr;
	USceneComponent* HingeVTailR = nullptr;
	USceneComponent* PropellerPivot = nullptr;
	TMap<FName, FQuat> BaseRotations;

	FVector LocalCorridorToWorldM(double ForwardM, double RightM, double UpOffsetM) const;
	void BuildPresetWaypoints(ETalonTargetRoutePreset Preset);
	void RebuildSplineCache();
	FVector EvaluateCatmullRom(int32 SegIndex, double T) const;
	FVector SampleSplineAtDistance(double ArcDistM, FVector& OutTangent, FVector& OutCurvature) const;
	void ResolveVisualComponents();
	void ApplyTransformToOwner(bool bTeleport = false);
	void UpdateVisualSurfaces(float DeltaSeconds, float RollCmdNorm, float PitchCmdNorm);
	FVector GetEffectiveWaypointMeters(int32 Index) const;
};
