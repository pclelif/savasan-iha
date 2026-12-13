#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

struct FTalonHudTelemetry
{
	float AileronCmd = 0.0f;
	float ElevatorCmd = 0.0f;
	float RudderCmd = 0.0f;
	float AilLeftDeg = 0.0f;
	float AilRightDeg = 0.0f;
	float VTailLeftDeg = 0.0f;
	float VTailRightDeg = 0.0f;
	float MaxSurfaceDeg = 15.0f;
	float PropRPM = 0.0f;
	float MaxPropRPM = 120.0f;
	float PropPhaseRad = 0.0f;
	float CameraAspectRatio = 0.0f;
	bool bPropEnabled = false;
	bool bCameraTestMode = false;
	bool bFlightSimMode = false;
	bool bBridgeConnected = false;
	bool bIsNoseCameraActive = true;

	// Live JSBSim flight-test telemetry (shown on L_FlightTest)
	int32 BridgeListenPort = 5505;
	float SimTimeSec = 0.0f;
	float AirspeedKmh = 0.0f;
	float AirspeedMps = 0.0f;
	float AltitudeAglM = 2.0f;
	float LoadFactorG = 1.0f;
	float AlphaDeg = 0.0f;
	float RollDeg = 0.0f;
	float PitchDeg = 12.0f;
	float HeadingDeg = 0.0f;
	float RealPropRPM = 0.0f;
	float ThrottleNorm = 0.0f;
	float NorthM = 0.0f;
	float EastM = 0.0f;
	float VelNorthMps = 0.0f;
	float VelEastMps = 0.0f;
	float VelUpMps = 0.0f;
	float RollRateDps = 0.0f;
	float PitchRateDps = 0.0f;
	float YawRateDps = 0.0f;
	FString PhaseText = TEXT("STANDBY");
};

class STalonFlightHud : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STalonFlightHud) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetTelemetry(const FTalonHudTelemetry& InTelemetry);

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
	FTalonHudTelemetry Telemetry;
};
