#include "TalonHssFailsafeManager.h"
#include "STalonHssFailsafeHud.h"
#include "TalonControlsComponent.h"
#include "TalonFlightBridgeActor.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Common/UdpSocketBuilder.h"
#include "Components/InputComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "DrawDebugHelpers.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "IPAddress.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Widgets/SOverlay.h"

ATalonHssFailsafeManager::ATalonHssFailsafeManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
}

void ATalonHssFailsafeManager::BeginPlay()
{
	Super::BeginPlay();

	bInputBound = false;
	bHssNetConnected = false;
	LastHssRxWorldTime = -100.0;
	ActiveCameraMode = ETalonHssCameraMode::ChaseCam;
	ActivePreset = ETalonHssScenarioPreset::DynamicHss;
	bBuiltinMoving = true;
	bShowHud = true;
	bShowToolsDrawer = false;
	bShowMiniMap = true;
	bChaseInit = false;
	bOverviewInit = false;
	TrailPtsCm.Reset();
	TrailNedPtsM.Reset();
	TrailSampleAccumSec = 0.0;

	ResolveDependencies();

	// Keep generic FlightHud hidden so only our clean minimalist HSS HUD displays
	if (UTalonControlsComponent* Controls = MainControlsComp.Get())
	{
		Controls->bShowOnScreenStatus = false;
	}

	// Disable redundant 60 FPS nose SceneCapture2D when idle (keeps framerate silky smooth)
	if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		bSavedCaptureEveryFrame = Cap->bCaptureEveryFrame;
		bSavedCaptureOnMovement = Cap->bCaptureOnMovement;
		Cap->bCaptureEveryFrame = false;
		Cap->bCaptureOnMovement = false;
		bCaptureThrottleApplied = true;
	}

	OpenSocket();
	SetupBuiltinScenario(ActivePreset);
	StepBuiltinFlight(0.0f);

	EnsureInputBound();
	CreateUiOverlay();
	SetCameraMode(ETalonHssCameraMode::ChaseCam);
	if (bAutoStartJsbsimOnPlay)
	{
		ToggleLiveJsbsimProcess();
	}
}

void ATalonHssFailsafeManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopLiveJsbsimProcess();
	CloseSocket();

	if (bCaptureThrottleApplied)
	{
		if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
		{
			Cap->bCaptureEveryFrame = bSavedCaptureEveryFrame;
			Cap->bCaptureOnMovement = bSavedCaptureOnMovement;
		}
		bCaptureThrottleApplied = false;
	}

	for (TWeakObjectPtr<AStaticMeshActor>& Cyl : ZoneCylinders)
	{
		if (AStaticMeshActor* A = Cyl.Get()) A->Destroy();
	}
	ZoneCylinders.Reset();
	ZoneDynamicMaterials.Reset();
	ZoneVisualStatuses.Reset();

	if (ACameraActor* Cam = OverviewCameraActor.Get())
	{
		Cam->Destroy();
		OverviewCameraActor.Reset();
	}

	DestroyUiOverlay();
	Super::EndPlay(EndPlayReason);
}

void ATalonHssFailsafeManager::ResolveDependencies()
{
	UWorld* World = GetWorld();
	if (!World) return;

	if (!FlightBridge)
	{
		for (TActorIterator<ATalonFlightBridgeActor> It(World); It; ++It)
		{
			FlightBridge = *It;
			break;
		}
	}
	if (FlightBridge)
	{
		AddTickPrerequisiteActor(FlightBridge);
	}

	if (!MainAircraft)
	{
		if (FlightBridge && FlightBridge->TargetAircraft)
		{
			MainAircraft = FlightBridge->TargetAircraft;
		}
		else
		{
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				if (It->FindComponentByClass<UTalonControlsComponent>())
				{
					MainAircraft = *It;
					break;
				}
			}
		}
	}
	if (MainAircraft)
	{
		MainControlsComp = MainAircraft->FindComponentByClass<UTalonControlsComponent>();
	}

	if (!NoseSceneCapture.IsValid())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (USceneCaptureComponent2D* Cap = It->FindComponentByClass<USceneCaptureComponent2D>())
			{
				NoseSceneCapture = Cap;
				break;
			}
		}
	}

	if (!NosePlayerCameraActor)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName(TEXT("NoseCameraView"))))
			{
				NosePlayerCameraActor = *It;
				break;
			}
		}
	}

	if (!ChaseCameraActor.IsValid())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName(TEXT("TalonExternalView"))))
			{
				ChaseCameraActor = *It;
				break;
			}
		}
	}

	if (!CachedCylinderMesh)
	{
		CachedCylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	}
	if (!ActiveZoneMaterial)
	{
		ActiveZoneMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Talon1400/Materials/MI_HssZone_Active.MI_HssZone_Active"));
	}
	if (!PreWarnZoneMaterial)
	{
		PreWarnZoneMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Talon1400/Materials/MI_HssZone_PreWarn.MI_HssZone_PreWarn"));
	}
	if (!InactiveZoneMaterial)
	{
		InactiveZoneMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Talon1400/Materials/MI_HssZone_Inactive.MI_HssZone_Inactive"));
	}
}

void ATalonHssFailsafeManager::EnsureInputBound()
{
	if (bInputBound) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return;

	EnableInput(PC);
	if (InputComponent)
	{
		InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &ATalonHssFailsafeManager::ToggleToolsDrawer);
		InputComponent->BindKey(EKeys::M, IE_Pressed, this, &ATalonHssFailsafeManager::ToggleMiniMap);
		InputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ATalonHssFailsafeManager::TogglePauseFlight);
		InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ATalonHssFailsafeManager::ResetMission);
		InputComponent->BindKey(EKeys::F, IE_Pressed, this, &ATalonHssFailsafeManager::ToggleFlightTrails);
		auto BindPresetKey = [&](FKey Key, ETalonHssScenarioPreset Preset)
		{
			FInputKeyBinding KB(FInputChord(Key), IE_Pressed);
			KB.KeyDelegate.GetDelegateForManualSet().BindLambda([this, Preset]() { SelectScenarioPreset(Preset); });
			InputComponent->KeyBindings.Add(MoveTemp(KB));
		};
		BindPresetKey(EKeys::One,   ETalonHssScenarioPreset::DynamicHss);
		BindPresetKey(EKeys::Two,   ETalonHssScenarioPreset::HssCorridor);
		BindPresetKey(EKeys::Three, ETalonHssScenarioPreset::TelemetryRtl);
		BindPresetKey(EKeys::Four,  ETalonHssScenarioPreset::RcTerminate);
		BindPresetKey(EKeys::Five,  ETalonHssScenarioPreset::GeofenceTest);
		BindPresetKey(EKeys::Six,   ETalonHssScenarioPreset::DetWatchdog);
		bInputBound = true;
	}

	PC->SetShowMouseCursor(true);
	FInputModeGameAndUI InputMode;
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(InputMode);
}

void ATalonHssFailsafeManager::OpenSocket()
{
	CloseSocket();
	const FIPv4Endpoint Ep(FIPv4Address::Any, static_cast<uint16>(FMath::Clamp(HssStateRxPort, 1024, 65535)));
	HssRxSocket = FUdpSocketBuilder(TEXT("TalonHssRx"))
		.AsNonBlocking()
		.AsReusable()
		.BoundToEndpoint(Ep)
		.WithReceiveBufferSize(65536)
		.Build();
}

void ATalonHssFailsafeManager::CloseSocket()
{
	if (HssRxSocket)
	{
		HssRxSocket->Close();
		if (ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			SS->DestroySocket(HssRxSocket);
		}
		HssRxSocket = nullptr;
	}
}

void ATalonHssFailsafeManager::PollHssPackets()
{
	if (!HssRxSocket) return;
	uint32 Pending = 0;
	TArray<uint8> Buf;
	FString LatestJson;
	bool bGotAny = false;
	while (HssRxSocket->HasPendingData(Pending))
	{
		const int32 Cap = FMath::Clamp(static_cast<int32>(Pending) + 1, 256, 16384);
		Buf.SetNumUninitialized(Cap);
		int32 BytesRead = 0;
		if (HssRxSocket->Recv(Buf.GetData(), Cap - 1, BytesRead) && BytesRead > 0)
		{
			Buf[BytesRead] = 0;
			LatestJson = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(Buf.GetData())));
			bGotAny = true;
		}
		else break;
	}
	if (bGotAny)
	{
		ApplyHssPacketJson(LatestJson);
	}
}

void ATalonHssFailsafeManager::ApplyHssPacketJson(const FString& JsonPayload)
{
	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonPayload);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) return;

	auto GetNum = [&](const TCHAR* Key, double Fallback) -> double
	{
		double V = Fallback;
		Root->TryGetNumberField(Key, V);
		return V;
	};
	auto GetStr = [&](const TCHAR* Key, const FString& Fallback) -> FString
	{
		FString S;
		return (Root->TryGetStringField(Key, S) && !S.IsEmpty()) ? S : Fallback;
	};
	auto GetBool = [&](const TCHAR* Key, bool Fallback) -> bool
	{
		bool B = Fallback;
		Root->TryGetBoolField(Key, B);
		return B;
	};

	const double PrevT = NetSnapshot.SimTimeSec;
	NetSnapshot.SimTimeSec = GetNum(TEXT("t"), NetSnapshot.SimTimeSec);
	if (NetSnapshot.SimTimeSec < PrevT - 0.15)
	{
		TrailPtsCm.Reset();
		TrailNedPtsM.Reset();
	}

	NetSnapshot.bHssNetConnected = true;
	NetSnapshot.ScenarioName = GetStr(TEXT("scenario"), TEXT("HSS LIVE")).ToUpper();
	NetSnapshot.FailsafeMode = GetStr(TEXT("failsafe_mode"), TEXT("AUTONOMOUS_PATROL")).ToUpper();
	NetSnapshot.FailsafeReason = GetStr(TEXT("failsafe_reason"), TEXT("NOMINAL")).ToUpper();
	NetSnapshot.ControlMode = GetStr(TEXT("control_mode"), TEXT("AUTONOMOUS")).ToUpper();
	NetSnapshot.bTelemetryOk = GetBool(TEXT("telemetry_ok"), true);
	NetSnapshot.bRcOk = GetBool(TEXT("rc_ok"), true);
	NetSnapshot.bInArena = GetBool(TEXT("in_arena"), true);
	NetSnapshot.NearestHssId = GetStr(TEXT("nearest_hss_id"), TEXT(""));
	NetSnapshot.NearestClearanceM = static_cast<float>(GetNum(TEXT("nearest_clearance_m"), 999.0));
	NetSnapshot.HssViolationSec = static_cast<float>(GetNum(TEXT("hss_violation_sec"), 0.0));
	NetSnapshot.HssPenaltyPts = static_cast<float>(GetNum(TEXT("hss_penalty_pts"), 0.0));
	NetSnapshot.GeofenceBreachCount = static_cast<int32>(GetNum(TEXT("geofence_breach_count"), 0.0));
	NetSnapshot.TotalPenaltyPts = static_cast<float>(GetNum(TEXT("total_penalty_pts"), 0.0));

	const TSharedPtr<FJsonObject>* HomeObj = nullptr;
	if (Root->TryGetObjectField(TEXT("home"), HomeObj) && HomeObj && HomeObj->IsValid())
	{
		double Hn = 0.0, He = 0.0, Hr = 65.0;
		(*HomeObj)->TryGetNumberField(TEXT("n"), Hn);
		(*HomeObj)->TryGetNumberField(TEXT("e"), He);
		(*HomeObj)->TryGetNumberField(TEXT("orbit_r"), Hr);
		NetSnapshot.HomeNorthEastM = FVector2D(Hn, He);
		NetSnapshot.HomeOrbitRadiusM = static_cast<float>(Hr);
	}

	NetSnapshot.Zones.Reset();
	const TArray<TSharedPtr<FJsonValue>>* ZonesArr = nullptr;
	if (Root->TryGetArrayField(TEXT("zones"), ZonesArr) && ZonesArr)
	{
		for (const TSharedPtr<FJsonValue>& Val : *ZonesArr)
		{
			const TSharedPtr<FJsonObject> ZObj = Val.IsValid() ? Val->AsObject() : nullptr;
			if (!ZObj.IsValid()) continue;
			FTalonHssZoneRuntime Z;
			ZObj->TryGetStringField(TEXT("id"), Z.ZoneId);
			ZObj->TryGetStringField(TEXT("type"), Z.ZoneType);
			ZObj->TryGetStringField(TEXT("status"), Z.Status);
			double N = 0.0, E = 0.0, R = 50.0, Sta = 0.0;
			ZObj->TryGetNumberField(TEXT("n"), N);
			ZObj->TryGetNumberField(TEXT("e"), E);
			ZObj->TryGetNumberField(TEXT("radius_m"), R);
			ZObj->TryGetNumberField(TEXT("sec_to_active"), Sta);
			Z.CenterNorthM = static_cast<float>(N);
			Z.CenterEastM = static_cast<float>(E);
			Z.RadiusM = static_cast<float>(R);
			Z.SecToActive = static_cast<float>(Sta);
			NetSnapshot.Zones.Add(Z);
		}
	}

	bHssNetConnected = true;
	if (UWorld* World = GetWorld()) LastHssRxWorldTime = World->GetTimeSeconds();
}

void ATalonHssFailsafeManager::SetupBuiltinScenario(ETalonHssScenarioPreset Preset)
{
	ActivePreset = Preset;
	BuiltinTimeSec = 0.0;
	BuiltinPosM = FVector(10.0, 0.0, 100.0);
	BuiltinHeadingDeg = 0.0f;
	BuiltinPitchDeg = 1.5f;
	BuiltinRollDeg = 0.0f;
	BuiltinSpeedMps = 16.8f;
	BuiltinWpIdx = 0;
	BuiltinTangentSides.Reset();
	BuiltinViolationSec = 0.0f;
	BuiltinTelDropSec = 0.0f;
	BuiltinRcDropSec = 0.0f;
	bBuiltinRtlActive = false;
	bBuiltinTerminateActive = false;
	BuiltinFenceBreaches = 0;
	bBuiltinWasOutFence = false;
	TrailPtsCm.Reset();
	TrailNedPtsM.Reset();
	BuiltinZones.Reset();
	BuiltinWaypoints.Reset();

	auto AddZone = [&](const TCHAR* Id, const TCHAR* Type, float N, float E, float R, float PreW, float Act, float Deact)
	{
		FTalonHssZoneRuntime Z;
		Z.ZoneId = Id; Z.ZoneType = Type;
		Z.CenterNorthM = N; Z.CenterEastM = E; Z.RadiusM = R;
		Z.PreWarnSec = PreW; Z.ActivateSec = Act; Z.DeactivateSec = Deact;
		Z.Status = TEXT("INACTIVE");
		BuiltinZones.Add(Z);
	};

	if (Preset == ETalonHssScenarioPreset::DynamicHss)
	{
		BuiltinWaypoints = { FVector2D(360, 20), FVector2D(460, 260), FVector2D(80, 260), FVector2D(20, 10) };
		AddZone(TEXT("HSS-1"), TEXT("HSS"),     248.0f,  35.0f, 52.0f,  1.0f,  5.0f, 60.0f);
		AddZone(TEXT("HSS-2"), TEXT("HSS"),     390.0f, 165.0f, 60.0f,  8.0f, 14.0f, 80.0f);
		AddZone(TEXT("JAM-3"), TEXT("JAMMING"), 150.0f, 205.0f, 50.0f, 16.0f, 22.0f, 95.0f);
	}
	else if (Preset == ETalonHssScenarioPreset::HssCorridor)
	{
		BuiltinWaypoints = { FVector2D(520, 5), FVector2D(520, 240), FVector2D(20, 240), FVector2D(20, 5) };
		AddZone(TEXT("HSS-L"), TEXT("HSS"),     250.0f, -92.0f, 58.0f, 0.0f,  1.5f, 300.0f);
		AddZone(TEXT("HSS-R"), TEXT("HSS"),     250.0f, 102.0f, 58.0f, 0.0f,  1.5f, 300.0f);
		AddZone(TEXT("JAM-F"), TEXT("JAMMING"), 455.0f,  10.0f, 55.0f, 6.0f, 12.0f, 300.0f);
	}
	else if (Preset == ETalonHssScenarioPreset::TelemetryRtl)
	{
		BuiltinPosM = FVector(60.0, 0.0, 100.0);
		BuiltinWaypoints = { FVector2D(360, 45), FVector2D(460, 220), FVector2D(120, 240) };
		AddZone(TEXT("HSS-RTL"), TEXT("HSS"), 235.0f, 58.0f, 50.0f, 2.0f, 6.0f, 60.0f);
	}
	else if (Preset == ETalonHssScenarioPreset::RcTerminate)
	{
		BuiltinWaypoints = { FVector2D(400, 0), FVector2D(400, 220) };
		AddZone(TEXT("HSS-1"), TEXT("HSS"), 240.0f, 60.0f, 50.0f, 0.0f, 3.0f, 300.0f);
	}
	else if (Preset == ETalonHssScenarioPreset::DetWatchdog)
	{
		BuiltinWaypoints = { FVector2D(380, 40), FVector2D(420, 240), FVector2D(60, 200) };
		AddZone(TEXT("HSS-1"), TEXT("HSS"), 240.0f, 60.0f, 50.0f, 0.0f, 3.0f, 300.0f);
	}
	else // GeofenceTest
	{
		BuiltinPosM = FVector(480.0, 10.0, 62.0);
		BuiltinWaypoints = { FVector2D(700, 30), FVector2D(320, 440), FVector2D(100, 0) };
		AddZone(TEXT("HSS-1"), TEXT("HSS"), 240.0f, 60.0f, 50.0f, 0.0f, 3.0f, 300.0f);
	}
}

void ATalonHssFailsafeManager::StepBuiltinFlight(float DeltaSeconds)
{
	const float Dt = bBuiltinMoving ? FMath::Clamp(DeltaSeconds, 0.0f, 0.08f) : 0.0f;
	BuiltinTimeSec += static_cast<double>(Dt);

	// 1. Update mock HSS zone statuses
	for (FTalonHssZoneRuntime& Z : BuiltinZones)
	{
		if (BuiltinTimeSec < Z.PreWarnSec) { Z.Status = TEXT("INACTIVE"); Z.SecToActive = FMath::Max(0.0f, Z.ActivateSec - static_cast<float>(BuiltinTimeSec)); }
		else if (BuiltinTimeSec < Z.ActivateSec) { Z.Status = TEXT("PRE_WARNING"); Z.SecToActive = FMath::Max(0.0f, Z.ActivateSec - static_cast<float>(BuiltinTimeSec)); }
		else if (BuiltinTimeSec < Z.DeactivateSec) { Z.Status = TEXT("ACTIVE"); Z.SecToActive = 0.0f; }
		else { Z.Status = TEXT("INACTIVE"); Z.SecToActive = 0.0f; }
	}

	// 2. Scenario fault timing
	bool bTelOk = true;
	bool bRcOk = true;
	FString CtrlMode = TEXT("AUTONOMOUS");
	if (ActivePreset == ETalonHssScenarioPreset::TelemetryRtl && BuiltinTimeSec >= 10.0)
	{
		// This preset simulates aircraft control-link loss. Server telemetry is a separate channel.
		bRcOk = false;
		BuiltinRcDropSec += Dt;
		if (BuiltinRcDropSec >= 10.0f) bBuiltinRtlActive = true;
	}
	else if (ActivePreset == ETalonHssScenarioPreset::RcTerminate)
	{
		if (BuiltinTimeSec >= 3.0) CtrlMode = TEXT("MANUAL");
		if (BuiltinTimeSec >= 6.0)
		{
			bRcOk = false;
			BuiltinRcDropSec += Dt;
			if (BuiltinRcDropSec >= 10.0f) bBuiltinTerminateActive = true;
		}
	}

	// 3. Nominal waypoint / RTL heading
	float NomHdgDeg = BuiltinHeadingDeg;
	float DesAltM = 100.0f;
	if (bBuiltinRtlActive)
	{
		// Clockwise Home loiter orbit around (0, 0), R=65 m
		const double Dist = FMath::Max(1.0, FMath::Sqrt(BuiltinPosM.X * BuiltinPosM.X + BuiltinPosM.Y * BuiltinPosM.Y));
		const double Un = BuiltinPosM.X / Dist, Ue = BuiltinPosM.Y / Dist;
		const double Tn = Ue, Te = -Un;
		const double RadErr = FMath::Clamp((Dist - 65.0) / 65.0, -1.2, 1.5);
		NomHdgDeg = FMath::RadiansToDegrees(FMath::Atan2(Te - RadErr * Ue, Tn - RadErr * Un));
		DesAltM = 85.0f;
	}
	else if (BuiltinWaypoints.Num() > 0)
	{
		const FVector2D Wp = BuiltinWaypoints[BuiltinWpIdx % BuiltinWaypoints.Num()];
		if (FVector2D::Distance(FVector2D(BuiltinPosM.X, BuiltinPosM.Y), Wp) < 55.0)
		{
			BuiltinWpIdx = (BuiltinWpIdx + 1) % BuiltinWaypoints.Num();
		}
		const FVector2D CurWp = BuiltinWaypoints[BuiltinWpIdx % BuiltinWaypoints.Num()];
		NomHdgDeg = FMath::RadiansToDegrees(FMath::Atan2(CurWp.Y - BuiltinPosM.Y, CurWp.X - BuiltinPosM.X));
	}

	// 4. KTR Section 5 Local HSS Avoidance + Geofence Repulsion
	const double NomRad = FMath::DegreesToRadians(NomHdgDeg);
	const double VnNom = FMath::Cos(NomRad), VeNom = FMath::Sin(NomRad);
	double CorrN = 0.0, CorrE = 0.0;
	double MaxStrength = 0.0;
	float NearestActiveClr = 999.0f;
	FString NearestId;
	bool bInsideActive = false;

	const double HdgRadNow = FMath::DegreesToRadians(BuiltinHeadingDeg);
	const double VnHat = FMath::Cos(HdgRadNow), VeHat = FMath::Sin(HdgRadNow);

	for (const FTalonHssZoneRuntime& Z : BuiltinZones)
	{
		const double Dn = BuiltinPosM.X - Z.CenterNorthM;
		const double De = BuiltinPosM.Y - Z.CenterEastM;
		const double Dist = FMath::Max(0.1, FMath::Sqrt(Dn * Dn + De * De));
		const float Clr = static_cast<float>(Dist - Z.RadiusM);

		if (Z.Status == TEXT("ACTIVE"))
		{
			if (Clr < NearestActiveClr) { NearestActiveClr = Clr; NearestId = Z.ZoneId; }
			if (Clr <= 0.0f) bInsideActive = true;
		}

		const bool bEngage = (Z.Status == TEXT("ACTIVE")) || (Z.Status == TEXT("PRE_WARNING") && Z.SecToActive <= 8.0f);
		if (!bEngage) { BuiltinTangentSides.Remove(Z.ZoneId); continue; }

		const double UoutN = Dn / Dist, UoutE = De / Dist;
		const double Closing = -(VnHat * UoutN + VeHat * UoutE) * BuiltinSpeedMps;
		const double EffMargin = 62.0 + FMath::Max(0.0, Closing) * 1.25;

		if (Clr < EffMargin)
		{
			float Side = 1.0f;
			if (const float* Found = BuiltinTangentSides.Find(Z.ZoneId))
			{
				Side = *Found;
			}
			else
			{
				const double CrossZ = VnNom * (-UoutE) - VeNom * (-UoutN);
				Side = (CrossZ >= 0.0) ? -1.0f : 1.0f;
				BuiltinTangentSides.Add(Z.ZoneId, Side);
			}
			const double Tn = Side * UoutE, Te = -Side * UoutN;
			const double Pen = FMath::Max(0.0, (EffMargin - Clr) / FMath::Max(10.0, EffMargin));
			const double Strength = FMath::Min(3.0, FMath::Pow(Pen, 1.3) * 2.6 + (Clr < 16.0 ? 1.5 : 0.0));
			const double Wout = (Clr < 20.0) ? 1.15 : 0.72;
			const double Wtan = (Clr >= 0.0) ? 0.85 : 0.35;
			CorrN += Strength * (Wout * UoutN + Wtan * Tn);
			CorrE += Strength * (Wout * UoutE + Wtan * Te);
			MaxStrength = FMath::Max(MaxStrength, Strength);
		}
		else if (Clr > EffMargin + 22.0)
		{
			BuiltinTangentSides.Remove(Z.ZoneId);
		}
	}

	// Soft geofence repulsion (keeps UAV inside arena bounds)
	bool bFenceGuard = false;
	const double FenceM = 58.0;
	if (BuiltinPosM.X < ArenaNorthBoundsM.X + FenceM) { CorrN += ((ArenaNorthBoundsM.X + FenceM - BuiltinPosM.X) / FenceM) * 2.8; bFenceGuard = true; }
	else if (BuiltinPosM.X > ArenaNorthBoundsM.Y - FenceM) { CorrN -= ((BuiltinPosM.X - (ArenaNorthBoundsM.Y - FenceM)) / FenceM) * 2.8; bFenceGuard = true; }
	if (BuiltinPosM.Y < ArenaEastBoundsM.X + FenceM) { CorrE += ((ArenaEastBoundsM.X + FenceM - BuiltinPosM.Y) / FenceM) * 2.8; bFenceGuard = true; }
	else if (BuiltinPosM.Y > ArenaEastBoundsM.Y - FenceM) { CorrE -= ((BuiltinPosM.Y - (ArenaEastBoundsM.Y - FenceM)) / FenceM) * 2.8; bFenceGuard = true; }

	float CmdHdgDeg = NomHdgDeg;
	if (MaxStrength > 0.05 || bFenceGuard)
	{
		const double NomW = FMath::Max(0.10, 1.0 - FMath::Min(0.90, MaxStrength * 0.45));
		const double VnNew = VnNom * NomW + CorrN;
		const double VeNew = VeNom * NomW + CorrE;
		if (FMath::Sqrt(VnNew * VnNew + VeNew * VeNew) > 1e-4)
		{
			CmdHdgDeg = FMath::RadiansToDegrees(FMath::Atan2(VeNew, VnNew));
		}
	}

	// 5. Kinematics Step (or Sartname 9 Flight Termination spiral descent)
	FString ModeStr = TEXT("AUTONOMOUS_PATROL");
	FString ReasonStr = TEXT("NOMINAL");
	float AilAnim = 0.0f, ElevAnim = 0.0f, RudAnim = 0.0f, RpmAnim = 6500.0f, ThrAnim = 0.45f;

	if (bBuiltinTerminateActive)
	{
		ModeStr = TEXT("FLIGHT_TERMINATE");
		ReasonStr = TEXT("MANUAL_RC_LOSS");
		if (Dt > 0.0f && BuiltinPosM.Z > 4.0)
		{
			BuiltinRollDeg = FMath::Lerp(BuiltinRollDeg, 48.0f, 1.0f - FMath::Exp(-5.0f * Dt));
			BuiltinPitchDeg = FMath::Lerp(BuiltinPitchDeg, -22.0f, 1.0f - FMath::Exp(-3.5f * Dt));
			BuiltinSpeedMps = FMath::Lerp(BuiltinSpeedMps, 13.5f, 1.0f - FMath::Exp(-2.0f * Dt));
			BuiltinHeadingDeg = FMath::UnwindDegrees(BuiltinHeadingDeg + 42.0f * Dt);
			const float HR = FMath::DegreesToRadians(BuiltinHeadingDeg), PR = FMath::DegreesToRadians(BuiltinPitchDeg);
			BuiltinPosM += FVector(FMath::Cos(PR) * FMath::Cos(HR), FMath::Cos(PR) * FMath::Sin(HR), FMath::Sin(PR)) * static_cast<double>(BuiltinSpeedMps * Dt);
			BuiltinPosM.Z = FMath::Max(3.5, BuiltinPosM.Z);
		}
		AilAnim = 1.0f; ElevAnim = -1.0f; RudAnim = -1.0f; RpmAnim = 0.0f; ThrAnim = 0.0f;
	}
	else
	{
		if (bBuiltinRtlActive) { ModeStr = TEXT("RTL_FAILSAFE"); ReasonStr = TEXT("CONTROL_LINK_LOSS_10s"); }
		else if (bFenceGuard && MaxStrength < 0.15) { ModeStr = TEXT("GEOFENCE_RECOVERY"); ReasonStr = TEXT("ARENA_LIMIT"); }
		else if (MaxStrength > 0.05) { ModeStr = TEXT("HSS_AVOID"); ReasonStr = TEXT("HSS_NO_FLY_ZONE"); }
		else if (ActivePreset == ETalonHssScenarioPreset::DetWatchdog && BuiltinTimeSec >= 25.0 && BuiltinTimeSec <= 28.0) { ModeStr = TEXT("SIM_WATCHDOG_HOLD"); ReasonStr = TEXT("SIM_FREEZE_1.0s"); }
		else if (ActivePreset == ETalonHssScenarioPreset::DetWatchdog && BuiltinTimeSec >= 16.0 && BuiltinTimeSec <= 19.0) { ModeStr = TEXT("TARGET_LOST_SEARCH"); ReasonStr = TEXT("TARGET_LOST_FALLBACK"); }
		else if (CtrlMode == TEXT("MANUAL")) { ModeStr = TEXT("MANUAL_FLIGHT"); ReasonStr = TEXT("PILOT_CTRL"); }

		if (Dt > 0.0f)
		{
			const float HdgErr = FMath::FindDeltaAngleDegrees(BuiltinHeadingDeg, CmdHdgDeg);
			const float TargetRoll = FMath::Clamp(HdgErr * 1.05f, -34.0f, 34.0f);
			BuiltinRollDeg = FMath::Lerp(BuiltinRollDeg, TargetRoll, 1.0f - FMath::Exp(-5.2f * Dt));
			const float YawRateRad = (9.80665f / FMath::Max(11.0f, BuiltinSpeedMps)) * FMath::Tan(FMath::DegreesToRadians(BuiltinRollDeg));
			BuiltinHeadingDeg = FMath::UnwindDegrees(BuiltinHeadingDeg + FMath::RadiansToDegrees(YawRateRad) * Dt);

			const float SafeAlt = FMath::Clamp(DesAltM, static_cast<float>(ArenaAltBoundsM.X + 18.0), static_cast<float>(ArenaAltBoundsM.Y - 15.0));
			const float TargetPitch = FMath::Clamp(1.5f + (SafeAlt - static_cast<float>(BuiltinPosM.Z)) * 0.45f, -8.0f, 10.0f);
			BuiltinPitchDeg = FMath::Lerp(BuiltinPitchDeg, TargetPitch, 1.0f - FMath::Exp(-4.5f * Dt));

			const float HR = FMath::DegreesToRadians(BuiltinHeadingDeg), PR = FMath::DegreesToRadians(BuiltinPitchDeg);
			BuiltinPosM += FVector(FMath::Cos(PR) * FMath::Cos(HR), FMath::Cos(PR) * FMath::Sin(HR), FMath::Sin(PR)) * static_cast<double>(BuiltinSpeedMps * Dt);
		}
		AilAnim = FMath::Clamp(BuiltinRollDeg / 34.0f, -1.0f, 1.0f);
		ElevAnim = FMath::Clamp((BuiltinPitchDeg - 1.5f) / 14.0f, -1.0f, 1.0f);
		RudAnim = FMath::Clamp(BuiltinRollDeg / 95.0f, -0.35f, 0.35f);
	}

	if (bInsideActive && Dt > 0.0f) BuiltinViolationSec += Dt;
	const bool bInArenaNow = (BuiltinPosM.X >= ArenaNorthBoundsM.X && BuiltinPosM.X <= ArenaNorthBoundsM.Y
		&& BuiltinPosM.Y >= ArenaEastBoundsM.X && BuiltinPosM.Y <= ArenaEastBoundsM.Y
		&& BuiltinPosM.Z >= ArenaAltBoundsM.X && BuiltinPosM.Z <= ArenaAltBoundsM.Y);
	if (!bInArenaNow && !bBuiltinWasOutFence) ++BuiltinFenceBreaches;
	bBuiltinWasOutFence = !bInArenaNow;

	// Apply to MainAircraft (only when external JSBSim isn't driving it)
	const bool bOwnExternal = FlightBridge && FlightBridge->IsBridgeConnected();
	if (!bOwnExternal && MainAircraft)
	{
		MainAircraft->SetActorLocationAndRotation(
			OriginWorldCm + BuiltinPosM * 100.0,
			FRotator(BuiltinPitchDeg, BuiltinHeadingDeg, BuiltinRollDeg),
			false, nullptr, Dt <= 0.0f ? ETeleportType::TeleportPhysics : ETeleportType::None);

		if (UTalonControlsComponent* Controls = MainControlsComp.Get())
		{
			const float Nz = 1.0f / FMath::Max(0.45f, FMath::Cos(FMath::DegreesToRadians(BuiltinRollDeg)));
			Controls->SetLiveFlightTelemetry(
				true, 0, static_cast<float>(BuiltinTimeSec),
				BuiltinSpeedMps * 3.6f, BuiltinSpeedMps, static_cast<float>(BuiltinPosM.Z),
				Nz, 1.5f, BuiltinRollDeg, BuiltinPitchDeg, BuiltinHeadingDeg,
				RpmAnim, ThrAnim, AilAnim, ElevAnim, RudAnim, ModeStr);
		}
		UpdateBuiltinChaseCamera(Dt, Dt <= 0.0f);
	}

	// Populate snapshot
	FTalonHssSnapshot S;
	S.SimTimeSec = BuiltinTimeSec;
	S.bJsbsimConnected = bOwnExternal;
	S.bHssNetConnected = false;
	S.OwnPosNedM = BuiltinPosM;
	S.OwnRotDeg = FRotator(BuiltinPitchDeg, BuiltinHeadingDeg, BuiltinRollDeg);
	S.OwnSpeedMps = BuiltinSpeedMps;
	S.FailsafeMode = ModeStr;
	S.FailsafeReason = ReasonStr;
	S.ControlMode = CtrlMode;
	S.bTelemetryOk = bTelOk;
	S.bRcOk = bRcOk;
	S.bInArena = bInArenaNow;
	S.NearestHssId = NearestId;
	S.NearestClearanceM = NearestActiveClr;
	S.HssViolationSec = BuiltinViolationSec;
	S.HssPenaltyPts = -5.0f * FMath::FloorToFloat(BuiltinViolationSec);
	S.GeofenceBreachCount = BuiltinFenceBreaches;
	S.TotalPenaltyPts = FMath::Max(-150.0f, S.HssPenaltyPts);
	S.HomeNorthEastM = FVector2D(0.0, 0.0);
	S.HomeOrbitRadiusM = 65.0f;
	S.Zones = BuiltinZones;
	LatestSnapshot = S;
}

void ATalonHssFailsafeManager::UpdateBuiltinChaseCamera(float DeltaSeconds, bool bSnap)
{
	AActor* Chase = ChaseCameraActor.Get();
	if (!MainAircraft || !Chase) return;

	const FVector AcLoc = MainAircraft->GetActorLocation();
	const float TargetYaw = MainAircraft->GetActorRotation().Yaw;
	if (!bChaseInit || bSnap || DeltaSeconds <= 0.0f)
	{
		ChaseYawDeg = TargetYaw;
		bChaseInit = true;
	}
	else
	{
		const float DeltaYaw = FMath::FindDeltaAngleDegrees(ChaseYawDeg, TargetYaw);
		const float Alpha = 1.0f - FMath::Exp(-4.5f * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f));
		ChaseYawDeg += DeltaYaw * Alpha;
	}

	const float YawRad = FMath::DegreesToRadians(ChaseYawDeg);
	const FVector HorizFwd(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0);
	const FVector CamLoc = AcLoc - HorizFwd * 360.0 + FVector(0.0, 0.0, 120.0);
	const FVector LookPt = AcLoc + HorizFwd * 120.0 + FVector(0.0, 0.0, 10.0);
	Chase->SetActorLocationAndRotation(CamLoc, (LookPt - CamLoc).Rotation(), false, nullptr, ETeleportType::TeleportPhysics);
}

void ATalonHssFailsafeManager::EnsureOverviewCamera()
{
	if (OverviewCameraActor.IsValid()) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	FActorSpawnParameters SP;
	SP.ObjectFlags |= RF_Transient;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ACameraActor* Cam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SP))
	{
		Cam->SetActorHiddenInGame(true);
		if (UCameraComponent* CC = Cam->GetCameraComponent()) { CC->SetFieldOfView(66.0f); CC->bConstrainAspectRatio = false; }
		OverviewCameraActor = Cam;
		bOverviewInit = false;
	}
}

void ATalonHssFailsafeManager::UpdateOverviewCamera(float DeltaSeconds, bool bSnap)
{
	if (!OverviewCameraActor.IsValid() || !MainAircraft) return;
	const FVector AcLoc = MainAircraft->GetActorLocation();
	const FVector ArenaFocus = FMath::Lerp(AcLoc, OriginWorldCm + FVector(22000.0, 10000.0, 8000.0), 0.45);
	const FVector DesiredLoc = ArenaFocus + FVector(-22000.0, -18000.0, 26000.0);
	const FQuat DesiredRot = (ArenaFocus - DesiredLoc).GetSafeNormal().ToOrientationQuat();

	if (bSnap || !bOverviewInit || DeltaSeconds <= 0.0f)
	{
		OverviewLoc = DesiredLoc;
		OverviewRot = DesiredRot;
		bOverviewInit = true;
	}
	else
	{
		const float A = 1.0f - FMath::Exp(-3.5f * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f));
		OverviewLoc = FMath::Lerp(OverviewLoc, DesiredLoc, static_cast<double>(A));
		OverviewRot = FQuat::Slerp(OverviewRot, DesiredRot, A).GetNormalized();
	}
	OverviewCameraActor->SetActorLocationAndRotation(OverviewLoc, OverviewRot.Rotator(), false, nullptr,
		bSnap ? ETeleportType::TeleportPhysics : ETeleportType::None);
}

void ATalonHssFailsafeManager::EnsureZoneCylinderPool(int32 Count)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || !CachedCylinderMesh) return;

	while (ZoneCylinders.Num() < Count)
	{
		FActorSpawnParameters SP;
		SP.ObjectFlags |= RF_Transient;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AStaticMeshActor* Cyl = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SP);
		if (!Cyl) break;
		Cyl->SetMobility(EComponentMobility::Movable);
		Cyl->SetActorEnableCollision(false);
		if (UStaticMeshComponent* SMC = Cyl->GetStaticMeshComponent())
		{
			SMC->SetStaticMesh(CachedCylinderMesh);
			SMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			SMC->SetCastShadow(false);
			SMC->bReceivesDecals = false;
			if (ActiveZoneMaterial) SMC->SetMaterial(0, ActiveZoneMaterial);
		}
		Cyl->SetActorHiddenInGame(true);
		ZoneCylinders.Add(Cyl);
		ZoneDynamicMaterials.Add(nullptr);
		ZoneVisualStatuses.Add(TEXT(""));
	}
}

bool ATalonHssFailsafeManager::ProjectWorldToViewportUv(const FVector& WorldPosCm, FVector2D& OutUv) const
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return false;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return false;
	int32 VpW = 0, VpH = 0;
	PC->GetViewportSize(VpW, VpH);
	if (VpW <= 16 || VpH <= 16) return false;

	FVector2D Scr;
	if (!PC->ProjectWorldLocationToScreen(WorldPosCm, Scr, true)) return false;
	OutUv = FVector2D(Scr.X / static_cast<double>(VpW), Scr.Y / static_cast<double>(VpH));
	return (OutUv.X >= 0.03 && OutUv.X <= 0.97 && OutUv.Y >= 0.06 && OutUv.Y <= 0.94);
}

void ATalonHssFailsafeManager::SyncZoneCylinderVisuals(const FTalonHssSnapshot& Snap)
{
	// Engineering Flight-Sim Airspace Shell (Fresnel-only silhouette rim + crisp ground-projected band + 100 m altitude ring).
	// Straight-on center is crystal clear (~0.6% opacity); top & bottom caps are 100% masked out;
	// Inactive zones render ONLY a subtle gray ground ring (WallEnable = 0) with zero sky wall.
	EnsureZoneCylinderPool(Snap.Zones.Num());

	const double MaxAltM = FMath::Max(120.0, ArenaAltBoundsM.Y);
	for (int32 i = 0; i < ZoneCylinders.Num(); ++i)
	{
		AStaticMeshActor* Cyl = ZoneCylinders[i].Get();
		if (!Cyl) continue;
		if (i >= Snap.Zones.Num())
		{
			Cyl->SetActorHiddenInGame(true);
			continue;
		}

		const FTalonHssZoneRuntime& Z = Snap.Zones[i];
		Cyl->SetActorHiddenInGame(false);
		// BasicShapes Cylinder spans +/-50 cm -> map cleanly from ground (0 m) to ceiling (165 m) with exact radius Z.RadiusM
		const FVector LocCm = OriginWorldCm + FVector(Z.CenterNorthM * 100.0, Z.CenterEastM * 100.0, MaxAltM * 50.0);
		const FVector Scale(Z.RadiusM * 2.0, Z.RadiusM * 2.0, MaxAltM);
		Cyl->SetActorLocation(LocCm, false, nullptr, ETeleportType::TeleportPhysics);
		Cyl->SetActorScale3D(Scale);

		if (UStaticMeshComponent* SMC = Cyl->GetStaticMeshComponent())
		{
			UMaterialInterface* Mat = (Z.Status == TEXT("ACTIVE"))
				? ActiveZoneMaterial.Get()
				: ((Z.Status == TEXT("PRE_WARNING")) ? PreWarnZoneMaterial.Get() : InactiveZoneMaterial.Get());
			if (Mat && ZoneVisualStatuses.IsValidIndex(i) && ZoneVisualStatuses[i] != Z.Status)
			{
				SMC->SetMaterial(0, Mat);
				ZoneVisualStatuses[i] = Z.Status;
			}
			else if (Mat && SMC->GetMaterial(0) != Mat)
			{
				SMC->SetMaterial(0, Mat);
			}
		}
	}
}

void ATalonHssFailsafeManager::DrawTacticalOverlays(const FTalonHssSnapshot& Snap, float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	// Sample flight trail
	if (MainAircraft && (bHssNetConnected || bBuiltinMoving || (FlightBridge && FlightBridge->IsBridgeConnected())))
	{
		TrailSampleAccumSec += static_cast<double>(DeltaSeconds);
		if (TrailSampleAccumSec >= 0.12)
		{
			TrailSampleAccumSec = 0.0;
			constexpr int32 MaxPts = 300;
			TrailPtsCm.Add(MainAircraft->GetActorLocation());
			TrailNedPtsM.Add(FVector2D(Snap.OwnPosNedM.X, Snap.OwnPosNedM.Y));
			if (TrailPtsCm.Num() > MaxPts) { TrailPtsCm.RemoveAt(0); TrailNedPtsM.RemoveAt(0); }
		}
	}

	// Keep IMX477 Nose Cam 100% unobstructed and visually pure
	const bool bNose = (ActiveCameraMode == ETalonHssCameraMode::NoseIMX477);
	if (bNose) return;

	// 1. Clean restrained 3D telemetry flight trail
	if (bShowFlightTrails && TrailPtsCm.Num() > 1)
	{
		const FColor TrailCol = Snap.FailsafeMode.Contains(TEXT("TERMINATE")) ? FColor(200, 62, 58, 225)
			: (Snap.FailsafeMode.Contains(TEXT("RTL")) ? FColor(76, 178, 120, 225)
			: (Snap.FailsafeMode.Contains(TEXT("HSS")) ? FColor(214, 158, 54, 225) : FColor(88, 178, 226, 215)));
		for (int32 i = 1; i < TrailPtsCm.Num(); ++i)
		{
			if (FVector::DistSquared(TrailPtsCm[i - 1], TrailPtsCm[i]) < 2.5e7)
			{
				DrawDebugLine(World, TrailPtsCm[i - 1], TrailPtsCm[i], TrailCol, false, -1.0f, 0, 10.0f);
			}
		}
	}

	// 2. Competition Arena Ground Perimeter (ground projection only; zero sky cage)
	{
		const double MinX = OriginWorldCm.X + ArenaNorthBoundsM.X * 100.0;
		const double MaxX = OriginWorldCm.X + ArenaNorthBoundsM.Y * 100.0;
		const double MinY = OriginWorldCm.Y + ArenaEastBoundsM.X * 100.0;
		const double MaxY = OriginWorldCm.Y + ArenaEastBoundsM.Y * 100.0;
		const double ZGround = OriginWorldCm.Z + 140.0;
		const FColor ArenaCol = Snap.bInArena ? FColor(188, 128, 60, 175) : FColor(210, 58, 54, 235);
		const FVector C0(MinX, MinY, ZGround), C1(MaxX, MinY, ZGround), C2(MaxX, MaxY, ZGround), C3(MinX, MaxY, ZGround);
		DrawDebugLine(World, C0, C1, ArenaCol, false, -1.0f, 0, 22.0f);
		DrawDebugLine(World, C1, C2, ArenaCol, false, -1.0f, 0, 22.0f);
		DrawDebugLine(World, C2, C3, ArenaCol, false, -1.0f, 0, 22.0f);
		DrawDebugLine(World, C3, C0, ArenaCol, false, -1.0f, 0, 22.0f);
	}

	// 3. Home RTL Ground Orbit Ring & Small Center Crosshair
	{
		const double HomeX = OriginWorldCm.X + Snap.HomeNorthEastM.X * 100.0;
		const double HomeY = OriginWorldCm.Y + Snap.HomeNorthEastM.Y * 100.0;
		const FColor HomeCol(76, 176, 120, 195);
		const FVector HomeGnd(HomeX, HomeY, OriginWorldCm.Z + 130.0);
		DrawDebugCircle(World, HomeGnd, Snap.HomeOrbitRadiusM * 100.0f, 56, HomeCol, false, -1.0f, 0, 18.0f, FVector(1, 0, 0), FVector(0, 1, 0), false);
		DrawDebugLine(World, HomeGnd - FVector(600.0, 0.0, 0.0), HomeGnd + FVector(600.0, 0.0, 0.0), HomeCol, false, -1.0f, 0, 18.0f);
		DrawDebugLine(World, HomeGnd - FVector(0.0, 600.0, 0.0), HomeGnd + FVector(0.0, 600.0, 0.0), HomeCol, false, -1.0f, 0, 18.0f);
	}

	// 4. Small Ground Center Marker per HSS Zone (the circular perimeter & Fresnel silhouette rim are shaded cleanly by M_HssZoneCylinder!)
	for (const FTalonHssZoneRuntime& Z : Snap.Zones)
	{
		const bool bActive = (Z.Status == TEXT("ACTIVE"));
		const bool bPreWarn = (Z.Status == TEXT("PRE_WARNING"));
		const FColor MarkerCol = bActive
			? FColor(200, 58, 54, 225)
			: (bPreWarn ? FColor(206, 152, 52, 200) : FColor(142, 152, 164, 165));

		const double Cx = OriginWorldCm.X + Z.CenterNorthM * 100.0;
		const double Cy = OriginWorldCm.Y + Z.CenterEastM * 100.0;
		const FVector GndCenter(Cx, Cy, OriginWorldCm.Z + 135.0);
		const double ArmCm = FMath::Clamp(Z.RadiusM * 10.0, 450.0, 700.0);

		DrawDebugLine(World, GndCenter - FVector(ArmCm, 0.0, 0.0), GndCenter + FVector(ArmCm, 0.0, 0.0), MarkerCol, false, -1.0f, 0, 18.0f);
		DrawDebugLine(World, GndCenter - FVector(0.0, ArmCm, 0.0), GndCenter + FVector(0.0, ArmCm, 0.0), MarkerCol, false, -1.0f, 0, 18.0f);
		DrawDebugCircle(World, GndCenter, static_cast<float>(ArmCm * 0.42), 24, MarkerCol, false, -1.0f, 0, 14.0f, FVector(1, 0, 0), FVector(0, 1, 0), false);
	}
}

bool ATalonHssFailsafeManager::IsLiveJsbsimProcessRunning() const
{
	return LiveRunnerProc.IsValid() && FPlatformProcess::IsProcRunning(const_cast<FProcHandle&>(LiveRunnerProc));
}

void ATalonHssFailsafeManager::StopLiveJsbsimProcess()
{
	if (LiveRunnerProc.IsValid())
	{
		if (FPlatformProcess::IsProcRunning(LiveRunnerProc))
		{
			FPlatformProcess::TerminateProc(LiveRunnerProc, true);
		}
		FPlatformProcess::CloseProc(LiveRunnerProc);
	}
}

void ATalonHssFailsafeManager::ToggleLiveJsbsimProcess()
{
	if (IsLiveJsbsimProcessRunning())
	{
		StopLiveJsbsimProcess();
		return;
	}

	const FString ProjDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
#if PLATFORM_WINDOWS
	const FString PyExe = FPaths::Combine(ProjDir, TEXT("Sim/.venv/Scripts/python.exe"));
#else
	const FString PyExe = FPaths::Combine(ProjDir, TEXT("Sim/.venv/bin/python"));
#endif
	const FString ScriptPath = FPaths::Combine(ProjDir, TEXT("Sim/hss_failsafe_runner.py"));
	if (!FPaths::FileExists(PyExe) || !FPaths::FileExists(ScriptPath))
	{
		UE_LOG(LogTemp, Warning, TEXT("HSS: JSBSim not started. Python venv or runner missing at %s"), *PyExe);
		return;
	}

	FString ScenArg = TEXT("hss_dynamic_avoidance");
	switch (ActivePreset)
	{
	case ETalonHssScenarioPreset::HssCorridor:  ScenArg = TEXT("hss_corridor_transit"); break;
	case ETalonHssScenarioPreset::TelemetryRtl: ScenArg = TEXT("failsafe_control_link_rtl"); break;
	case ETalonHssScenarioPreset::RcTerminate:  ScenArg = TEXT("failsafe_rc_terminate"); break;
	case ETalonHssScenarioPreset::GeofenceTest: ScenArg = TEXT("failsafe_geofence"); break;
	case ETalonHssScenarioPreset::DetWatchdog:  ScenArg = TEXT("failsafe_false_det_watchdog"); break;
	default:                                    ScenArg = TEXT("hss_dynamic_avoidance"); break;
	}

	const FString Args = FString::Printf(TEXT("\"%s\" --scenario %s --duration 90"), *ScriptPath, *ScenArg);
	LiveRunnerProc = FPlatformProcess::CreateProc(*PyExe, *Args, true, true, true, nullptr, 0, *ProjDir, nullptr);
	if (!LiveRunnerProc.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("HSS: failed to launch JSBSim runner: %s"), *ScriptPath);
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("HSS: started JSBSim 6-DoF runner (%s)"), *ScenArg);
	}
}

void ATalonHssFailsafeManager::SetCameraMode(ETalonHssCameraMode NewMode)
{
	ResolveDependencies();
	ActiveCameraMode = NewMode;
	UWorld* World = GetWorld();
	APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	if (!PC) return;

	if (UTalonControlsComponent* Controls = MainControlsComp.Get()) Controls->CancelCameraTransition();
	if (NewMode == ETalonHssCameraMode::ChaseCam && ChaseCameraActor.IsValid())
	{
		PC->SetViewTargetWithBlend(ChaseCameraActor.Get(), 0.25f, VTBlend_Cubic);
	}
	else if (NewMode == ETalonHssCameraMode::OverviewCam)
	{
		EnsureOverviewCamera();
		UpdateOverviewCamera(0.0f, true);
		if (ACameraActor* Cam = OverviewCameraActor.Get()) PC->SetViewTargetWithBlend(Cam, 0.30f, VTBlend_Cubic);
	}
	else if (NewMode == ETalonHssCameraMode::NoseIMX477 && NosePlayerCameraActor)
	{
		PC->SetViewTargetWithBlend(NosePlayerCameraActor, 0.25f, VTBlend_Cubic);
	}
}

void ATalonHssFailsafeManager::ToggleCameraView()
{
	switch (ActiveCameraMode)
	{
	case ETalonHssCameraMode::ChaseCam:    SetCameraMode(ETalonHssCameraMode::OverviewCam); break;
	case ETalonHssCameraMode::OverviewCam: SetCameraMode(ETalonHssCameraMode::NoseIMX477); break;
	default:                               SetCameraMode(ETalonHssCameraMode::ChaseCam); break;
	}
}

void ATalonHssFailsafeManager::ToggleHudVisibility() { bShowHud = !bShowHud; UpdateUiWidgets(); }
void ATalonHssFailsafeManager::ToggleToolsDrawer()   { bShowToolsDrawer = !bShowToolsDrawer; UpdateUiWidgets(); }
void ATalonHssFailsafeManager::ToggleMiniMap()       { bShowMiniMap = !bShowMiniMap; UpdateUiWidgets(); }
void ATalonHssFailsafeManager::ToggleFlightTrails()  { bShowFlightTrails = !bShowFlightTrails; }
void ATalonHssFailsafeManager::TogglePauseFlight()   { bBuiltinMoving = !bBuiltinMoving; }
void ATalonHssFailsafeManager::ResetMission()
{
	SetupBuiltinScenario(ActivePreset);
	StepBuiltinFlight(0.0f);
}

void ATalonHssFailsafeManager::SelectScenarioPreset(ETalonHssScenarioPreset NewPreset)
{
	const bool bWasLive = IsLiveJsbsimProcessRunning();
	if (bWasLive) StopLiveJsbsimProcess();
	SetupBuiltinScenario(NewPreset);
	StepBuiltinFlight(0.0f);
	if (bWasLive) ToggleLiveJsbsimProcess();
}

void ATalonHssFailsafeManager::CreateUiOverlay()
{
	if (UiOverlayRoot.IsValid()) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	UGameViewportClient* Viewport = World->GetGameViewport();
	if (!Viewport) return;

	UiOverlayRoot =
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)
		[
			SNew(STalonHssWorldTagsOverlay)
			.Manager(this)
		]
		+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)
		[
			SAssignNew(HudPanelWidget, STalonHssFailsafeHudPanel)
			.Manager(this)
		];

	Viewport->AddViewportWidgetContent(UiOverlayRoot.ToSharedRef(), 26);
	UpdateUiWidgets();
}

void ATalonHssFailsafeManager::DestroyUiOverlay()
{
	if (UiOverlayRoot.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				Viewport->RemoveViewportWidgetContent(UiOverlayRoot.ToSharedRef());
			}
		}
		UiOverlayRoot.Reset();
		HudPanelWidget.Reset();
	}
}

void ATalonHssFailsafeManager::UpdateUiWidgets()
{
	if (HudPanelWidget.IsValid())
	{
		HudPanelWidget->SetVisibility(bShowHud ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
}

void ATalonHssFailsafeManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!bInputBound) EnsureInputBound();
	if (!UiOverlayRoot.IsValid()) CreateUiOverlay();

	PollHssPackets();

	const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (bHssNetConnected && (WorldNow - LastHssRxWorldTime) > static_cast<double>(ConnectionTimeoutSec))
	{
		bHssNetConnected = false;
	}

	if (bHssNetConnected)
	{
		LatestSnapshot = NetSnapshot;
		LatestSnapshot.bJsbsimConnected = FlightBridge ? FlightBridge->IsBridgeConnected() : false;
		if (MainAircraft)
		{
			LatestSnapshot.OwnPosNedM = (MainAircraft->GetActorLocation() - OriginWorldCm) * 0.01;
			LatestSnapshot.OwnRotDeg = MainAircraft->GetActorRotation();
		}
		if (FlightBridge && FlightBridge->IsBridgeConnected())
		{
			LatestSnapshot.OwnSpeedMps = FlightBridge->GetCurrentAirspeedMps();
		}
	}
	else
	{
		StepBuiltinFlight(DeltaSeconds);
	}

	SyncZoneCylinderVisuals(LatestSnapshot);
	DrawTacticalOverlays(LatestSnapshot, DeltaSeconds);

	if (ActiveCameraMode == ETalonHssCameraMode::OverviewCam)
	{
		UpdateOverviewCamera(DeltaSeconds, false);
	}
}
