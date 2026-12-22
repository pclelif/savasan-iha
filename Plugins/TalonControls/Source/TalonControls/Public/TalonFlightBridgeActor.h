#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonFlightBridgeActor.generated.h"

class FSocket;
class UTalonControlsComponent;

USTRUCT(BlueprintType)
struct TALONCONTROLS_API FTalonLiveFlightPacket
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float SimTimeSec = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float NorthM = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float EastM = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AltAglM = 2.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AltMslM = 2.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") double LatDeg = 39.9208;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") double LonDeg = 32.8541;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") double OriginLatDeg = 39.9208;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") double OriginLonDeg = 32.8541;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float VelNorthMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float VelEastMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float VelUpMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float BodyUMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float BodyVMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float BodyWMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float RollDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float PitchDeg = 12.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float YawDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float RollRateDps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float PitchRateDps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float YawRateDps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AirspeedKmh = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AirspeedMps = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AccelXG = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AccelYG = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float LoadFactorG = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AlphaDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float BetaDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float BaroPressurePa = 101301.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float DynamicPressurePa = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float PropRPM = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float ThrustN = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float ShaftPowerW = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float ThrottleNorm = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AileronCmd = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float ElevatorCmd = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float RudderCmd = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AilLeftDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float AilRightDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float VTailLeftDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float VTailRightDeg = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") FString Phase = TEXT("STANDBY");
};

/**
 * Receives real-time 6-DoF JSBSim state over UDP (JSON) and drives BP_Talon1400,
 * its control surfaces/propeller, the trailing Chase Camera, and the live flight HUD.
 */
UCLASS(Blueprintable, ClassGroup=(Talon))
class TALONCONTROLS_API ATalonFlightBridgeActor : public AActor
{
	GENERATED_BODY()

public:
	ATalonFlightBridgeActor();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") int32 ListenPort = 5505;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") bool bBindLocalhostOnly = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") FVector OriginWorldCm = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float StandbyAltCm = 200.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float StandbyPitchDeg = 12.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float ConnectionTimeoutSec = 0.75f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|Simulation") bool bAutoStartJsbsimOnPlay = true;

	// Outbound Unreal -> ROS 2 UDP JSON telemetry stream (Ubuntu / LAN / Tailscale / localhost ready)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ROS2Telemetry") bool bEnableRosTelemetryOut = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ROS2Telemetry") FString RosTelemetryTargetIp = TEXT("192.168.56.101");
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ROS2Telemetry") int32 RosTelemetryTargetPort = 5506;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ROS2Telemetry") float RosTelemetryRateHz = 50.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ROS2Telemetry") bool bRosTelemetryUseEnu = false;

	// Trailing chase camera tuning (smooth yaw lag, zero distance rubber-band jitter)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ChaseCamera") float ChaseBackCm = 340.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ChaseCamera") float ChaseUpCm = 105.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ChaseCamera") float ChaseLookAheadCm = 90.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|ChaseCamera") float ChaseSmoothRate = 4.5f;
	// Frame-rate-independent UDP smoothing rates (eliminates UDP/FPS beat-frequency stutter)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float PositionCorrectionRate = 24.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float RotationSmoothRate = 22.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") float MaxExtrapolationSec = 0.06f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") TObjectPtr<AActor> TargetAircraft = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|FlightBridge") TObjectPtr<AActor> ChaseCameraActor = nullptr;

	UFUNCTION(BlueprintCallable, Category="Talon|FlightBridge") bool ApplyFlightPacketJson(const FString& JsonPayload);
	UFUNCTION(BlueprintCallable, Category="Talon|FlightBridge") void ResetToStandbyPose();
	UFUNCTION(BlueprintPure, Category="Talon|FlightBridge") bool IsBridgeConnected() const { return bBridgeConnected; }
	UFUNCTION(BlueprintPure, Category="Talon|FlightBridge") float GetLatestSimTimeSec() const { return LatestPacket.SimTimeSec; }
	UFUNCTION(BlueprintPure, Category="Talon|FlightBridge") float GetCurrentAirspeedMps() const { return bBridgeConnected ? LatestPacket.AirspeedMps : 0.0f; }
	UFUNCTION(BlueprintPure, Category="Talon|FlightBridge") FVector GetCurrentVelocityMps() const { return bBridgeConnected ? (PacketVelCmPerSec * 0.01) : FVector::ZeroVector; }
	UFUNCTION(BlueprintPure, Category="Talon|FlightBridge") FString GetCurrentPhase() const { return bBridgeConnected ? LatestPacket.Phase : TEXT("STANDBY"); }
	UFUNCTION(BlueprintCallable, Category="Talon|ROS2Telemetry") bool SendRosTelemetryNow();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	FSocket* UdpSocket = nullptr;
	FSocket* RosTxSocket = nullptr;
	TSharedPtr<class FInternetAddr> RosTxAddr;
	FString CachedRosTxIp;
	int32 CachedRosTxPort = 0;
	double LastRosTxWorldTime = -100.0;
	uint32 RosTelemetrySeq = 0;
	TWeakObjectPtr<UTalonControlsComponent> CachedControlsComp;

	FTalonLiveFlightPacket LatestPacket;
	double LatestSimTimeSecDouble = 0.0;
	double EpochTimeOffsetSec = 0.0;
	bool bHasEpochTimeOffset = false;
	bool bHasReceivedPacket = false;
	bool bBridgeConnected = false;
	double LastPacketWorldTime = -100.0;
	float SmoothedChaseYawDeg = 0.0f;
	bool bChaseInitialized = false;

	// Smooth rendered pose (dead-reckoned between UDP packets + smoothly corrected on arrival)
	FVector PacketAnchorLoc = FVector(0.0, 0.0, 200.0);
	FVector PacketVelCmPerSec = FVector::ZeroVector;
	FQuat PacketTargetQuat = FQuat::Identity;
	FVector RenderAircraftLoc = FVector(0.0, 0.0, 200.0);
	FQuat RenderAircraftQuat = FQuat::Identity;
	bool bRenderPoseInitialized = false;
	float TimeSinceLastPacketSec = 0.0f;
	FProcHandle AutoStreamProc;

	void StartAutoFlightStream();
	void StopAutoFlightStream();
	void OpenSocket();
	void CloseSocket();
	bool EnsureRosTxSocket();
	void CloseRosTxSocket();
	void ResolveSceneActors();
	void UpdateRenderedPose(float DeltaSeconds, bool bSnapImmediate);
	void PushHudState(bool bConnected);
	void UpdateChaseCamera(float DeltaSeconds, bool bSnapImmediate);
};
