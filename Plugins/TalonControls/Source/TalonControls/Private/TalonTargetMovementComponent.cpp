#include "TalonTargetMovementComponent.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"

namespace TalonTargetNames
{
	static const FName AileronL(TEXT("Hinge_Aileron_L"));
	static const FName AileronR(TEXT("Hinge_Aileron_R"));
	static const FName VTailL(TEXT("Hinge_VTail_L"));
	static const FName VTailR(TEXT("Hinge_VTail_R"));
	static const FName Propeller(TEXT("PropellerPivot"));
}

UTalonTargetMovementComponent::UTalonTargetMovementComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	BuildPresetWaypoints(ETalonTargetRoutePreset::CloseFollow);
}

FString UTalonTargetMovementComponent::RoutePresetToString(ETalonTargetRoutePreset Preset)
{
	switch (Preset)
	{
	case ETalonTargetRoutePreset::CloseFollow:     return TEXT("Close Follow");
	case ETalonTargetRoutePreset::Approach:        return TEXT("Approach");
	case ETalonTargetRoutePreset::LateralPass:     return TEXT("Lateral Pass");
	case ETalonTargetRoutePreset::DistantTarget:   return TEXT("Distant Target");
	case ETalonTargetRoutePreset::ExitAndReenter:  return TEXT("Exit and Re-enter");
	case ETalonTargetRoutePreset::CustomWaypoints: return TEXT("Custom");
	default:                                       return TEXT("Unknown");
	}
}

FString UTalonTargetMovementComponent::GetRoutePresetDisplayName() const
{
	return RoutePresetToString(RoutePreset);
}

FVector UTalonTargetMovementComponent::LocalCorridorToWorldM(double ForwardM, double RightM, double UpOffsetM) const
{
	const double Rad = FMath::DegreesToRadians(static_cast<double>(AnchorHeadingDeg));
	const double CosH = FMath::Cos(Rad);
	const double SinH = FMath::Sin(Rad);

	// UE horizontal axes: +X North (Cos), +Y East (Sin); Right = (-Sin, Cos)
	const double WorldN = AnchorPosM.X + ForwardM * CosH - RightM * SinH;
	const double WorldE = AnchorPosM.Y + ForwardM * SinH + RightM * CosH;
	const double WorldAlt = FMath::Max(3.2, AnchorPosM.Z + UpOffsetM);
	return FVector(WorldN, WorldE, WorldAlt);
}

void UTalonTargetMovementComponent::BuildPresetWaypoints(ETalonTargetRoutePreset Preset)
{
	if (Preset == ETalonTargetRoutePreset::CustomWaypoints)
	{
		if (WaypointsMeters.Num() < 3)
		{
			WaypointsMeters.Reset();
			WaypointsMeters.Add(LocalCorridorToWorldM(14.0, -6.0, 3.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(12.0,  6.0, 3.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(30.0,  8.0, 6.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(30.0, -8.0, 6.0));
		}
		bSplineClosed = true;
		RebuildSplineCache();
		return;
	}

	WaypointsMeters.Reset();
	bAirborneCorridorActive = (AnchorMainSpeedMps >= 4.0f);

	if (bAirborneCorridorActive)
	{
		// =========================================================================
		// AIRBORNE ENCOUNTER CORRIDOR (Main UAV flying under live JSBSim 6-DoF!)
		// Rival flies its own independent world-space fixed-wing trajectory ahead
		// of the main aircraft's initial (Position, Altitude, Heading, Speed) so
		// all 5 presets produce clear, distinct, repeatable IMX477 camera encounters.
		// =========================================================================
		const double RefSpeed = FMath::Clamp(static_cast<double>(AnchorMainSpeedMps), 12.0, 26.0);
		bSplineClosed = false;

		switch (Preset)
		{
		case ETalonTargetRoutePreset::CloseFollow:
			// Independent gentle weaving flight path ~8.5..10.5 m ahead at matched cruise speed -> >=5.5% occupancy inside AV!
			CruiseSpeedMps = static_cast<float>(RefSpeed);
			for (int32 i = 0; i <= 14; ++i)
			{
				const double Fwd = 8.6 + i * 38.0;
				const double Lat = 1.9 * FMath::Sin(i * 0.75);
				const double Up  = -1.3 + 0.75 * FMath::Cos(i * 0.65); // centered along -10 deg nose camera axis
				WaypointsMeters.Add(LocalCorridorToWorldM(Fwd, Lat, Up));
			}
			break;

		case ETalonTargetRoutePreset::Approach:
			// Rival starts 65 m ahead flying slower/converging along corridor -> main UAV closes from 65 m down to ~10 m!
			CruiseSpeedMps = static_cast<float>(FMath::Max(10.5, RefSpeed * 0.68));
			for (int32 i = 0; i <= 12; ++i)
			{
				const double Fwd = 65.0 + i * 32.0;
				const double Lat = 3.5 * FMath::Sin(i * 0.55);
				const double Up  = -3.0 + 0.35 * i;
				WaypointsMeters.Add(LocalCorridorToWorldM(Fwd, Lat, Up));
			}
			break;

		case ETalonTargetRoutePreset::LateralPass:
			// Rival starts ahead & to the left and crosses diagonally across the main aircraft's nose corridor repeatedly
			CruiseSpeedMps = static_cast<float>(FMath::Clamp(RefSpeed * 1.08, 14.0, 26.0));
			WaypointsMeters.Add(LocalCorridorToWorldM( 45.0, -32.0, -2.0));
			WaypointsMeters.Add(LocalCorridorToWorldM( 95.0,   0.0, -2.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(150.0,  34.0, -1.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(220.0,  18.0,  0.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(285.0, -30.0, -1.8));
			WaypointsMeters.Add(LocalCorridorToWorldM(355.0,   2.0, -2.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(430.0,  32.0, -0.5));
			break;

		case ETalonTargetRoutePreset::DistantTarget:
			// Rival maintains ~60-78 m ahead along corridor at matched cruise speed (small distant target test)
			CruiseSpeedMps = static_cast<float>(RefSpeed);
			for (int32 i = 0; i <= 14; ++i)
			{
				const double Fwd = 68.0 + i * 38.0;
				const double Lat = 7.5 * FMath::Sin(i * 0.55);
				const double Up  = -4.5 + 2.5 * FMath::Cos(i * 0.45);
				WaypointsMeters.Add(LocalCorridorToWorldM(Fwd, Lat, Up));
			}
			break;

		case ETalonTargetRoutePreset::ExitAndReenter:
			// Wide S-maneuver ahead of main UAV: enters AV, sweeps past +-59 deg HFOV edge (LOST), curves back in!
			CruiseSpeedMps = static_cast<float>(FMath::Clamp(RefSpeed * 1.15, 15.0, 28.0));
			WaypointsMeters.Add(LocalCorridorToWorldM( 15.0,  -3.0, -1.8));
			WaypointsMeters.Add(LocalCorridorToWorldM( 58.0,  26.0, -0.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(110.0,  38.0,  1.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(165.0,   2.0, -2.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(220.0, -36.0,  0.8));
			WaypointsMeters.Add(LocalCorridorToWorldM(280.0, -24.0, -1.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(340.0,   4.0, -2.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(405.0,  34.0,  0.5));
			break;

		default:
			break;
		}
	}
	else
	{
		// =========================================================================
		// STANDBY / STATIC-ORIGIN CAMERA CORRIDOR (Main UAV on launch rail +12 deg pitch,
		// IMX477 camera pitch = +2 deg world, looking straight along AnchorHeadingDeg!)
		// Closed Catmull-Rom splines tuned for IMX477 118 deg HFOV:
		//   At 8-12 m -> 5.5%..9.5% frame occupancy (real TEKNOFEST lock-on scale!)
		// =========================================================================
		bSplineClosed = true;

		switch (Preset)
		{
		case ETalonTargetRoutePreset::CloseFollow:
			// Stays close (~7.4..10.6 m) right inside the AV hit zone with silky figure-8 weaving
			// -> clearly visible, ~5.2%..9.5% occupancy, achieves continuous >= 4.0s TEKNOFEST lock-on!
			CruiseSpeedMps = 9.0f;
			WaypointsMeters.Add(LocalCorridorToWorldM( 7.8, -2.5, 1.3));
			WaypointsMeters.Add(LocalCorridorToWorldM( 7.2,  0.2, 1.2));
			WaypointsMeters.Add(LocalCorridorToWorldM( 7.9,  2.6, 1.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(10.0,  2.9, 2.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(10.4,  0.0, 2.4));
			WaypointsMeters.Add(LocalCorridorToWorldM( 9.9, -2.9, 2.1));
			break;

		case ETalonTargetRoutePreset::Approach:
			// Starts far (~62 m ahead) and flies a smooth converging approach right down to ~8.8 m
			// (dramatic apparent size growth ~1.1% -> 8.5%), banks smoothly wide, and repeats!
			CruiseSpeedMps = 12.0f;
			WaypointsMeters.Add(LocalCorridorToWorldM(62.0, -4.5, 11.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(38.0, -2.0,  7.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(19.0, -0.5,  3.8));
			WaypointsMeters.Add(LocalCorridorToWorldM( 9.2,  1.2,  2.1));
			WaypointsMeters.Add(LocalCorridorToWorldM(14.0, 20.0,  5.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(44.0, 26.0, 11.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(68.0,  8.0, 13.5));
			break;

		case ETalonTargetRoutePreset::LateralPass:
			// Smooth high-clarity lateral pass across optical center at ~12..18 m forward
			CruiseSpeedMps = 9.0f;
			WaypointsMeters.Add(LocalCorridorToWorldM(16.0, -18.0, 4.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(13.5,  -6.0, 3.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(12.5,   6.0, 3.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(16.0,  18.0, 4.4));
			WaypointsMeters.Add(LocalCorridorToWorldM(34.0,  22.0, 8.8));
			WaypointsMeters.Add(LocalCorridorToWorldM(38.0,   0.0, 9.6));
			WaypointsMeters.Add(LocalCorridorToWorldM(34.0, -22.0, 8.6));
			break;

		case ETalonTargetRoutePreset::DistantTarget:
			// Long-range small target visibility & detection benchmark (~48..92 m, ~0.8%..2.1% occupancy)
			CruiseSpeedMps = 12.0f;
			WaypointsMeters.Add(LocalCorridorToWorldM(54.0, -22.0, 14.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(48.0,  22.0, 13.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(74.0,  38.0, 20.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(92.0,   0.0, 24.0));
			WaypointsMeters.Add(LocalCorridorToWorldM(74.0, -38.0, 19.0));
			break;

		case ETalonTargetRoutePreset::ExitAndReenter:
			// Starts clearly in AV (~12 m), sweeps cleanly past right +59 deg HFOV edge (LOST),
			// loops wide behind/around flank, re-enters from far left, and repeats!
			CruiseSpeedMps = 12.0f;
			WaypointsMeters.Add(LocalCorridorToWorldM(13.0,  -6.5, 3.2));
			WaypointsMeters.Add(LocalCorridorToWorldM(10.5,   4.5, 2.5));
			WaypointsMeters.Add(LocalCorridorToWorldM( 6.0,  22.0, 4.5));   // Exits right HFOV edge (> 70 deg)
			WaypointsMeters.Add(LocalCorridorToWorldM(-8.0,  26.0, 7.5));   // Completely behind camera (LOST)
			WaypointsMeters.Add(LocalCorridorToWorldM(18.0,  34.0, 10.5));
			WaypointsMeters.Add(LocalCorridorToWorldM(34.0,   0.0, 11.0));  // Re-enters upper center
			WaypointsMeters.Add(LocalCorridorToWorldM(18.0, -34.0, 9.5));   // Exits left HFOV edge
			WaypointsMeters.Add(LocalCorridorToWorldM(-6.0, -24.0, 6.5));   // Behind camera on left
			break;

		default:
			break;
		}
	}

	if (WaypointsMeters.Num() > 0)
	{
		InitialPositionM = WaypointsMeters[0];
	}
	RebuildSplineCache();
}

FVector UTalonTargetMovementComponent::GetEffectiveWaypointMeters(int32 Index) const
{
	const int32 N = WaypointsMeters.Num();
	if (N == 0)
	{
		return CurrentPositionM;
	}
	const int32 SafeIdx = bSplineClosed
		? (((Index % N) + N) % N)
		: FMath::Clamp(Index, 0, N - 1);
	FVector Wp = WaypointsMeters[SafeIdx];
	Wp.Z = FMath::Max(3.2, Wp.Z + static_cast<double>(AltitudeOffsetM));
	return Wp;
}

FVector UTalonTargetMovementComponent::EvaluateCatmullRom(int32 SegIndex, double T) const
{
	const int32 N = WaypointsMeters.Num();
	if (N == 0) return FVector::ZeroVector;
	if (N == 1) return GetEffectiveWaypointMeters(0);

	const FVector P0 = GetEffectiveWaypointMeters(SegIndex - 1);
	const FVector P1 = GetEffectiveWaypointMeters(SegIndex);
	const FVector P2 = GetEffectiveWaypointMeters(SegIndex + 1);
	const FVector P3 = GetEffectiveWaypointMeters(SegIndex + 2);

	const double T2 = T * T;
	const double T3 = T2 * T;

	return 0.5 * (
		(2.0 * P1) +
		(-P0 + P2) * T +
		(2.0 * P0 - 5.0 * P1 + 4.0 * P2 - P3) * T2 +
		(-P0 + 3.0 * P1 - 3.0 * P2 + P3) * T3);
}

void UTalonTargetMovementComponent::RebuildSplineCache()
{
	SplineSamplesM.Reset();
	SplineCumDistM.Reset();
	SplineTotalLengthM = 0.0;

	const int32 N = WaypointsMeters.Num();
	if (N < 2)
	{
		return;
	}

	const int32 NumSegs = bSplineClosed ? N : (N - 1);
	constexpr int32 StepsPerSeg = 32;
	SplineSamplesM.Reserve(NumSegs * StepsPerSeg + 1);
	SplineCumDistM.Reserve(NumSegs * StepsPerSeg + 1);

	FVector PrevPt = EvaluateCatmullRom(0, 0.0);
	SplineSamplesM.Add(PrevPt);
	SplineCumDistM.Add(0.0);

	double CumDist = 0.0;
	for (int32 Seg = 0; Seg < NumSegs; ++Seg)
	{
		for (int32 s = 1; s <= StepsPerSeg; ++s)
		{
			const double T = static_cast<double>(s) / static_cast<double>(StepsPerSeg);
			FVector Pt = EvaluateCatmullRom(Seg, T);
			Pt.Z = FMath::Max(3.2, Pt.Z);
			CumDist += FVector::Dist(PrevPt, Pt);
			SplineSamplesM.Add(Pt);
			SplineCumDistM.Add(CumDist);
			PrevPt = Pt;
		}
	}
	SplineTotalLengthM = FMath::Max(0.1, CumDist);
}

FVector UTalonTargetMovementComponent::SampleSplineAtDistance(double ArcDistM, FVector& OutTangent, FVector& OutCurvature) const
{
	const int32 Count = SplineSamplesM.Num();
	if (Count < 2 || SplineTotalLengthM <= 0.01)
	{
		OutTangent = FVector(1.0, 0.0, 0.0);
		OutCurvature = FVector::ZeroVector;
		return CurrentPositionM;
	}

	auto SamplePosOnly = [&](double D) -> FVector
	{
		double Clamped = D;
		if (bSplineClosed && bLoopRoute)
		{
			Clamped = FMath::Fmod(D, SplineTotalLengthM);
			if (Clamped < 0.0) Clamped += SplineTotalLengthM;
		}
		else
		{
			Clamped = FMath::Clamp(D, 0.0, SplineTotalLengthM);
		}

		int32 Lo = 0;
		int32 Hi = Count - 1;
		while (Lo + 1 < Hi)
		{
			const int32 Mid = (Lo + Hi) >> 1;
			if (SplineCumDistM[Mid] <= Clamped) Lo = Mid;
			else Hi = Mid;
		}
		const double SegLen = FMath::Max(1e-6, SplineCumDistM[Hi] - SplineCumDistM[Lo]);
		const double Alpha = FMath::Clamp((Clamped - SplineCumDistM[Lo]) / SegLen, 0.0, 1.0);
		return FMath::Lerp(SplineSamplesM[Lo], SplineSamplesM[Hi], Alpha);
	};

	const double Eps = FMath::Clamp(SplineTotalLengthM * 0.004, 0.35, 1.8);
	const FVector PPrev = SamplePosOnly(ArcDistM - Eps);
	const FVector PCur  = SamplePosOnly(ArcDistM);
	const FVector PNext = SamplePosOnly(ArcDistM + Eps);

	OutTangent = (PNext - PPrev).GetSafeNormal();
	if (OutTangent.IsNearlyZero())
	{
		OutTangent = FVector(1.0, 0.0, 0.0);
	}
	OutCurvature = (PNext - 2.0 * PCur + PPrev) / (Eps * Eps);
	return PCur;
}

void UTalonTargetMovementComponent::ResolveVisualComponents()
{
	if (bComponentsResolved)
	{
		return;
	}
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	TArray<USceneComponent*> SceneComps;
	Owner->GetComponents<USceneComponent>(SceneComps);
	TMap<FName, USceneComponent*> ByName;
	for (USceneComponent* Comp : SceneComps)
	{
		if (Comp)
		{
			ByName.Add(Comp->GetFName(), Comp);
		}
	}

	HingeAileronL  = ByName.FindRef(TalonTargetNames::AileronL);
	HingeAileronR  = ByName.FindRef(TalonTargetNames::AileronR);
	HingeVTailL    = ByName.FindRef(TalonTargetNames::VTailL);
	HingeVTailR    = ByName.FindRef(TalonTargetNames::VTailR);
	PropellerPivot = ByName.FindRef(TalonTargetNames::Propeller);

	auto RecordBase = [&](FName Name, USceneComponent* Comp)
	{
		if (Comp)
		{
			BaseRotations.Add(Name, Comp->GetRelativeRotation().Quaternion());
		}
	};
	RecordBase(TalonTargetNames::AileronL, HingeAileronL);
	RecordBase(TalonTargetNames::AileronR, HingeAileronR);
	RecordBase(TalonTargetNames::VTailL, HingeVTailL);
	RecordBase(TalonTargetNames::VTailR, HingeVTailR);
	bComponentsResolved = true;
}

void UTalonTargetMovementComponent::BeginPlay()
{
	Super::BeginPlay();
	ResolveVisualComponents();
	if (WaypointsMeters.Num() < 2)
	{
		BuildPresetWaypoints(RoutePreset);
	}
	else
	{
		RebuildSplineCache();
	}
	ResetToInitialState();
	bIsMoving = bAutoStartOnBeginPlay;
}

void UTalonTargetMovementComponent::StartMovement()
{
	bIsMoving = true;
}

void UTalonTargetMovementComponent::StopMovement()
{
	bIsMoving = false;
}

void UTalonTargetMovementComponent::ConfigureForMainAircraftState(
	ETalonTargetRoutePreset NewPreset,
	const FVector& MainPosMeters,
	float MainHeadingDeg,
	float MainSpeedMps,
	bool bResetPose)
{
	RoutePreset = NewPreset;
	AnchorPosM = MainPosMeters;
	AnchorHeadingDeg = FMath::UnwindDegrees(MainHeadingDeg);
	AnchorMainSpeedMps = FMath::Max(0.0f, MainSpeedMps);
	BuildPresetWaypoints(NewPreset);
	if (bResetPose)
	{
		ResetToInitialState();
	}
}

void UTalonTargetMovementComponent::ApplyRoutePreset(ETalonTargetRoutePreset NewPreset, bool bResetPose)
{
	RoutePreset = NewPreset;
	BuildPresetWaypoints(NewPreset);
	if (bResetPose)
	{
		ResetToInitialState();
	}
}

void UTalonTargetMovementComponent::ResetToInitialState()
{
	if (WaypointsMeters.Num() < 2)
	{
		BuildPresetWaypoints(RoutePreset);
	}
	else
	{
		RebuildSplineCache();
	}

	CurrentArcDistM = 0.0;
	CurrentWaypointIndex = 0;
	TargetSimTimeSec = 0.0;
	bSafetySeparationActive = false;
	SafetyOffsetM = FVector::ZeroVector;
	CurrentSpeedMps = FMath::Clamp(CruiseSpeedMps, 6.0f, 45.0f);

	FVector Tangent(1.0, 0.0, 0.0);
	FVector Curvature = FVector::ZeroVector;
	CurrentPositionM = SampleSplineAtDistance(0.0, Tangent, Curvature);
	InitialPositionM = CurrentPositionM;

	CurrentHeadingDeg = FMath::RadiansToDegrees(FMath::Atan2(static_cast<float>(Tangent.Y), static_cast<float>(Tangent.X)));
	InitialHeadingDeg = CurrentHeadingDeg;
	const float HorizTan = FMath::Sqrt(static_cast<float>(Tangent.X * Tangent.X + Tangent.Y * Tangent.Y));
	CurrentPitchDeg = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(static_cast<float>(Tangent.Z), FMath::Max(1e-4f, HorizTan))), -MaxPitchDeg, MaxPitchDeg);

	constexpr float GravityMps2 = 9.80665f;
	const double SignedHorizCurv = Tangent.X * Curvature.Y - Tangent.Y * Curvature.X;
	const float LatAccel = static_cast<float>(CurrentSpeedMps * CurrentSpeedMps * SignedHorizCurv);
	CurrentRollDeg = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(LatAccel, GravityMps2)), -MaxBankAngleDeg, MaxBankAngleDeg);

	CurrentVelocityMps = Tangent * static_cast<double>(CurrentSpeedMps);

	ApplyTransformToOwner(true);
	UpdateVisualSurfaces(0.0f, 0.0f, 0.0f);
}

void UTalonTargetMovementComponent::SetCruiseSpeedMps(float NewSpeedMps)
{
	CruiseSpeedMps = FMath::Clamp(NewSpeedMps, 6.0f, 45.0f);
}

void UTalonTargetMovementComponent::SetAltitudeOffsetM(float NewOffsetM)
{
	AltitudeOffsetM = FMath::Clamp(NewOffsetM, -20.0f, 120.0f);
	RebuildSplineCache();
	FVector Tangent, Curvature;
	CurrentPositionM = SampleSplineAtDistance(CurrentArcDistM, Tangent, Curvature);
	ApplyTransformToOwner();
}

void UTalonTargetMovementComponent::StepMotion(float DeltaSeconds)
{
	const float Dt = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
	if (Dt <= 0.0f || WaypointsMeters.Num() < 2)
	{
		return;
	}

	if (!bComponentsResolved)
	{
		ResolveVisualComponents();
	}
	if (SplineSamplesM.Num() < 2)
	{
		RebuildSplineCache();
	}

	TargetSimTimeSec += static_cast<double>(Dt);

	const float TargetSpeed = FMath::Clamp(CruiseSpeedMps, 6.0f, 45.0f);
	CurrentSpeedMps = FMath::FInterpTo(CurrentSpeedMps, TargetSpeed, Dt, 3.5f);

	CurrentArcDistM += static_cast<double>(CurrentSpeedMps * Dt);
	if (bSplineClosed && bLoopRoute && SplineTotalLengthM > 0.1)
	{
		CurrentArcDistM = FMath::Fmod(CurrentArcDistM, SplineTotalLengthM);
		if (CurrentArcDistM < 0.0) CurrentArcDistM += SplineTotalLengthM;
	}
	else if (bLoopRoute && SplineTotalLengthM > 0.1 && CurrentArcDistM > SplineTotalLengthM)
	{
		CurrentArcDistM = FMath::Fmod(CurrentArcDistM, SplineTotalLengthM);
	}
	else
	{
		CurrentArcDistM = FMath::Clamp(CurrentArcDistM, 0.0, SplineTotalLengthM);
	}

	if (WaypointsMeters.Num() > 0 && SplineTotalLengthM > 0.1)
	{
		const double Frac = FMath::Clamp(CurrentArcDistM / SplineTotalLengthM, 0.0, 0.99999);
		CurrentWaypointIndex = FMath::FloorToInt(Frac * static_cast<double>(WaypointsMeters.Num()));
	}

	FVector Tangent(1.0, 0.0, 0.0);
	FVector Curvature = FVector::ZeroVector;
	CurrentPositionM = SampleSplineAtDistance(CurrentArcDistM, Tangent, Curvature) + SafetyOffsetM;
	CurrentPositionM.Z = FMath::Max(3.2, CurrentPositionM.Z);
	CurrentVelocityMps = Tangent * static_cast<double>(CurrentSpeedMps);

	const float TargetHeadingDeg = FMath::RadiansToDegrees(FMath::Atan2(
		static_cast<float>(Tangent.Y),
		static_cast<float>(Tangent.X)));
	const float DeltaHdg = FMath::FindDeltaAngleDegrees(CurrentHeadingDeg, TargetHeadingDeg);
	const float HdgAlpha = 1.0f - FMath::Exp(-14.0f * Dt);
	CurrentHeadingDeg = FMath::UnwindDegrees(CurrentHeadingDeg + DeltaHdg * HdgAlpha);

	const float HorizTan = FMath::Sqrt(static_cast<float>(Tangent.X * Tangent.X + Tangent.Y * Tangent.Y));
	const float TargetPitchDeg = FMath::Clamp(
		FMath::RadiansToDegrees(FMath::Atan2(static_cast<float>(Tangent.Z), FMath::Max(1e-4f, HorizTan))),
		-MaxPitchDeg, MaxPitchDeg);
	const float PitchAlpha = 1.0f - FMath::Exp(-8.0f * Dt);
	CurrentPitchDeg = FMath::Lerp(CurrentPitchDeg, TargetPitchDeg, PitchAlpha);

	constexpr float GravityMps2 = 9.80665f;
	const double SignedHorizCurv = Tangent.X * Curvature.Y - Tangent.Y * Curvature.X;
	const float LatAccel = static_cast<float>(CurrentSpeedMps * CurrentSpeedMps * SignedHorizCurv);
	const float TargetRollDeg = FMath::Clamp(
		FMath::RadiansToDegrees(FMath::Atan2(LatAccel, GravityMps2)),
		-MaxBankAngleDeg, MaxBankAngleDeg);
	const float PrevRollDeg = CurrentRollDeg;
	const float RollAlpha = 1.0f - FMath::Exp(-6.5f * Dt);
	CurrentRollDeg = FMath::Lerp(CurrentRollDeg, TargetRollDeg, RollAlpha);

	ApplyTransformToOwner(false);

	if (bAnimateSurfacesAndPropeller)
	{
		const float RollRateNorm = FMath::Clamp((CurrentRollDeg - PrevRollDeg) / FMath::Max(0.001f, Dt * 55.0f), -1.0f, 1.0f);
		const float RollCmdNorm = FMath::Clamp(RollRateNorm * 0.7f + (CurrentRollDeg / FMath::Max(10.0f, MaxBankAngleDeg)) * 0.25f, -1.0f, 1.0f);
		const float PitchCmdNorm = FMath::Clamp(CurrentPitchDeg / FMath::Max(5.0f, MaxPitchDeg), -1.0f, 1.0f);
		UpdateVisualSurfaces(Dt, RollCmdNorm, PitchCmdNorm);
	}
}

bool UTalonTargetMovementComponent::EnforceSafetySeparation(const FVector& MainPosMeters, float DeltaSeconds)
{
	const float Dt = FMath::Clamp(DeltaSeconds, 0.001f, 0.1f);
	const double SafeDist = static_cast<double>(FMath::Max(2.0f, MinSafetySeparationM));

	// Evaluate raw nominal position (without previous safety offset) against main UAV
	FVector Tangent(1.0, 0.0, 0.0), Curvature = FVector::ZeroVector;
	const FVector NominalPosM = (SplineSamplesM.Num() >= 2)
		? SampleSplineAtDistance(CurrentArcDistM, Tangent, Curvature)
		: CurrentPositionM;
	const FVector CurrentTotalPosM = NominalPosM + SafetyOffsetM;
	const FVector DeltaFromMain = CurrentTotalPosM - MainPosMeters;
	const double DistM = DeltaFromMain.Size();

	if (DistM < SafeDist)
	{
		// Smooth climb + lateral break-away push so rival never clips into main aircraft
		FVector AwayDir = DeltaFromMain;
		if (AwayDir.SizeSquared() < 1e-4)
		{
			AwayDir = FVector(0.0, 0.5, 1.0);
		}
		AwayDir.Z = FMath::Max(AwayDir.Z, 0.65 * SafeDist); // Bias upward climb away from nose
		AwayDir.Normalize();

		const double PushMag = (SafeDist - DistM) + 0.8;
		const FVector DesiredOffset = SafetyOffsetM + AwayDir * PushMag;
		const double Alpha = 1.0 - FMath::Exp(-14.0 * static_cast<double>(Dt));
		SafetyOffsetM = FMath::Lerp(SafetyOffsetM, DesiredOffset, Alpha);
		bSafetySeparationActive = true;

		CurrentPositionM = NominalPosM + SafetyOffsetM;
		CurrentPositionM.Z = FMath::Max(3.2, CurrentPositionM.Z);
		ApplyTransformToOwner(false);
		return true;
	}

	// Smoothly decay separation offset back to zero once safely clear
	if (!SafetyOffsetM.IsNearlyZero(0.02))
	{
		const double DecayAlpha = 1.0 - FMath::Exp(-1.8 * static_cast<double>(Dt));
		SafetyOffsetM = FMath::Lerp(SafetyOffsetM, FVector::ZeroVector, DecayAlpha);
		CurrentPositionM = NominalPosM + SafetyOffsetM;
		CurrentPositionM.Z = FMath::Max(3.2, CurrentPositionM.Z);
		ApplyTransformToOwner(false);
	}
	else
	{
		SafetyOffsetM = FVector::ZeroVector;
	}

	bSafetySeparationActive = false;
	return false;
}

void UTalonTargetMovementComponent::ApplyTransformToOwner(bool bTeleport)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	const FVector WorldLocCm = OriginWorldCm + CurrentPositionM * 100.0;
	const FRotator WorldRot(CurrentPitchDeg, CurrentHeadingDeg, CurrentRollDeg);
	// Use ETeleportType::None during continuous flight so UE5 emits exact per-pixel motion vectors for TSR (eliminates blur/ghosting!)
	Owner->SetActorLocationAndRotation(
		WorldLocCm,
		WorldRot,
		false,
		nullptr,
		bTeleport ? ETeleportType::TeleportPhysics : ETeleportType::None);
}

void UTalonTargetMovementComponent::UpdateVisualSurfaces(float DeltaSeconds, float RollCmdNorm, float PitchCmdNorm)
{
	auto ApplyHinge = [&](FName Name, USceneComponent* Comp, float DownDeg)
	{
		if (!Comp) return;
		const FQuat* Base = BaseRotations.Find(Name);
		if (!Base) return;
		const FQuat Delta = FRotator(DownDeg, 0.0f, 0.0f).Quaternion();
		Comp->SetRelativeRotation((*Base * Delta).Rotator());
	};

	ApplyHinge(TalonTargetNames::AileronL, HingeAileronL, -RollCmdNorm * 14.0f);
	ApplyHinge(TalonTargetNames::AileronR, HingeAileronR,  RollCmdNorm * 14.0f);
	ApplyHinge(TalonTargetNames::VTailL,   HingeVTailL,   -PitchCmdNorm * 12.0f);
	ApplyHinge(TalonTargetNames::VTailR,   HingeVTailR,   -PitchCmdNorm * 12.0f);

	if (PropellerPivot && DeltaSeconds > 0.0f)
	{
		const float VisualRpm = FMath::Lerp(60.0f, 120.0f, FMath::Clamp((CurrentSpeedMps - 8.0f) / 22.0f, 0.0f, 1.0f));
		const float DeltaRad = FMath::DegreesToRadians(VisualRpm * 6.0f * DeltaSeconds);
		PropellerPivot->AddLocalRotation(FQuat(FVector(1.0, 0.0, 0.0), DeltaRad));
	}
}

void UTalonTargetMovementComponent::TickComponent(float DeltaSeconds, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaSeconds, TickType, ThisTickFunction);
	if (bIsMoving)
	{
		StepMotion(DeltaSeconds);
	}
}
