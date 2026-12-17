#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TalonControlsComponent.generated.h"

class USceneComponent;
class SWidget;
class STalonFlightHud;
class ACameraActor;
class UMaterialInstanceDynamic;

UCLASS(ClassGroup=(Talon), meta=(BlueprintSpawnableComponent))
class TALONCONTROLS_API UTalonControlsComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UTalonControlsComponent();

	UFUNCTION(BlueprintCallable, Category="Talon|Controls") void SetAileronCommand(float Command);
	UFUNCTION(BlueprintCallable, Category="Talon|Controls") void SetElevatorCommand(float Command);
	UFUNCTION(BlueprintCallable, Category="Talon|Controls") void SetRudderCommand(float Command);
	UFUNCTION(BlueprintCallable, Category="Talon|Propeller") void SetPropellerRPM(float RPM);
	UFUNCTION(BlueprintCallable, Category="Talon|Propeller") void SetThrottle(float Throttle);
	UFUNCTION(BlueprintCallable, Category="Talon|Controls") void SetSurfaceDeflectionDeg(FName SurfaceName, float Degrees);
	// Also used by deterministic editor automation; Tick calls the same implementation.
	UFUNCTION(BlueprintCallable, Category="Talon|Controls") void AdvanceControls(float DeltaSeconds);
	UFUNCTION(BlueprintCallable, Category="Talon|FlightBridge") void SetLiveFlightKinematics(
		float NorthM,
		float EastM,
		float VelNorthMps,
		float VelEastMps,
		float VelUpMps,
		float RollRateDps,
		float PitchRateDps,
		float YawRateDps);
	UFUNCTION(BlueprintCallable, Category="Talon|FlightBridge") void SetLiveFlightTelemetry(
		bool bConnected,
		int32 ListenPort,
		float SimTimeSec,
		float AirspeedKmh,
		float AirspeedMps,
		float AltAglM,
		float LoadFactorG,
		float AlphaDeg,
		float RollDeg,
		float PitchDeg,
		float HeadingDeg,
		float RealPropRPM,
		float ThrottleNorm,
		float AileronCmd,
		float ElevatorCmd,
		float RudderCmd,
		const FString& PhaseText);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls", meta=(ClampMin="0.0")) float MaxAileronLeftDeg = 15.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls", meta=(ClampMin="0.0")) float MaxAileronRightDeg = 15.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls", meta=(ClampMin="0.0")) float MaxVTailLeftDeg = 15.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls", meta=(ClampMin="0.0")) float MaxVTailRightDeg = 15.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls" ) bool bInvertAileronLeft = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls" ) bool bInvertAileronRight = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls" ) bool bInvertVTailLeft = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls" ) bool bInvertVTailRight = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls" ) bool bInvertRudderMix = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Controls", meta=(ClampMin="0.01")) float CommandSlewRate = 3.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Propeller") FVector PropellerShaftAxis = FVector(1.0, 0.0, 0.0);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Propeller", meta=(ClampMin="0.0")) float VisualMaxRPM = 120.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Propeller", meta=(ClampMin="0.0")) float PropellerRPMScale = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Debug") bool bShowOnScreenStatus = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Debug") bool bHideDefaultPawn = true;

	UFUNCTION(BlueprintPure, Category="Talon|Controls") float GetAileronCommand() const { return CurrentAileron; }
	UFUNCTION(BlueprintPure, Category="Talon|Controls") float GetElevatorCommand() const { return CurrentElevator; }
	UFUNCTION(BlueprintPure, Category="Talon|Controls") float GetRudderCommand() const { return CurrentRudder; }
	UFUNCTION(BlueprintPure, Category="Talon|Propeller") float GetCurrentPropellerRPM() const { return CurrentPropellerRPM; }
	UFUNCTION(BlueprintCallable, Category="Talon|Camera") void ToggleCameraView();
	UFUNCTION(BlueprintCallable, Category="Talon|Camera") void CancelCameraTransition();
	UFUNCTION(BlueprintPure, Category="Talon|Camera") bool IsNoseCameraActive() const;
	float GetCurrentAileronCmd() const { return CurrentAileron; }
	float GetCurrentElevatorCmd() const { return CurrentElevator; }
	float GetCurrentRudderCmd() const { return CurrentRudder; }
	float GetCurrentThrottleNorm() const { return LiveThrottleNorm; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaSeconds, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	USceneComponent* HingeAileronL = nullptr;
	USceneComponent* HingeAileronR = nullptr;
	USceneComponent* HingeVTailL = nullptr;
	USceneComponent* HingeVTailR = nullptr;
	USceneComponent* PropellerPivot = nullptr;
	TMap<FName, FQuat> BaseRotations;
	float TargetAileron = 0.0f, TargetElevator = 0.0f, TargetRudder = 0.0f;
	float CurrentAileron = 0.0f, CurrentElevator = 0.0f, CurrentRudder = 0.0f;
	float TargetPropellerRPM = 0.0f, CurrentPropellerRPM = 0.0f;
	float PropellerPhaseRad = 0.0f;
	bool bPropellerToggled = false;
	bool bInputBound = false;
	bool bDefaultPawnHidden = false;
	bool bI=false, bK=false, bJ=false, bL=false, bU=false, bO=false;

	TSharedPtr<SWidget> HudRoot;
	TSharedPtr<STalonFlightHud> FlightHudWidget;

	// Live JSBSim flight telemetry cache (populated by ATalonFlightBridgeActor on L_FlightTest)
	bool bLiveBridgeConnected = false;
	int32 LiveBridgePort = 5505;
	float LiveSimTimeSec = 0.0f;
	float LiveAirspeedKmh = 0.0f;
	float LiveAirspeedMps = 0.0f;
	float LiveAltAglM = 2.0f;
	float LiveLoadFactorG = 1.0f;
	float LiveAlphaDeg = 0.0f;
	float LiveRollDeg = 0.0f;
	float LivePitchDeg = 12.0f;
	float LiveHeadingDeg = 0.0f;
	float LiveRealPropRPM = 0.0f;
	float LiveThrottleNorm = 0.0f;
	float LiveNorthM = 0.0f;
	float LiveEastM = 0.0f;
	float LiveVelNorthMps = 0.0f;
	float LiveVelEastMps = 0.0f;
	float LiveVelUpMps = 0.0f;
	float LiveRollRateDps = 0.0f;
	float LivePitchRateDps = 0.0f;
	float LiveYawRateDps = 0.0f;
	FString LivePhaseText = TEXT("STANDBY");

	// Smooth arc-path camera transition (zero fuselage clipping, zero distortion-pop)
	TWeakObjectPtr<AActor> CachedNoseCamera;
	TWeakObjectPtr<AActor> CachedExternalCamera;
	TWeakObjectPtr<ACameraActor> TransitionCamera;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> TransitionDistortionMID = nullptr;
	bool bCameraTransitionActive = false;
	bool bTargetExternalView = false;
	float CameraTransitionAlpha = 0.0f; // 0 = Nose, 1 = Chase
	float CameraTransitionDuration = 0.72f;
	float BaseDistortionScale = 0.69041f;
	float BaseDistortionK1 = 0.19823f;
	float BaseDistortionK2 = 0.0f;

	void UpdateCameraTransition(float DeltaSeconds);
	void CleanupCameraTransition();

	bool ResolveComponents();
	void EnsureInputBound();
	void HideDefaultPawnIfPresent();
	void CreateHudOverlay();
	void DestroyHudOverlay();
	void ApplySurfaces();
	void ApplySurface(FName Name, USceneComponent* Component, float PhysicalDownDeg, bool bInvert);
	void UpdateAileronTarget();
	void UpdateElevatorTarget();
	void UpdateRudderTarget();
	void UpdateDebugText();
	void ResetControls();
	void TogglePropeller();
	void IPressed(); void IReleased(); void KPressed(); void KReleased();
	void JPressed(); void JReleased(); void LPressed(); void LReleased();
	void UPressed(); void UReleased(); void OPressed(); void OReleased();
	void PPressed(); void RPressed(); void HPressed(); void CPressed();
};
