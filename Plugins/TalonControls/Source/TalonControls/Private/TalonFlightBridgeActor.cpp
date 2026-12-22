#include "TalonFlightBridgeActor.h"
#include "TalonControlsComponent.h"
#include "TalonHssFailsafeManager.h"
#include "TalonKamikazeMissionManager.h"
#include "TalonLockOnMissionManager.h"
#include "TalonTargetTrackingManager.h"
#include "Common/UdpSocketBuilder.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

ATalonFlightBridgeActor::ATalonFlightBridgeActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	// Tick before TalonControlsComponent so attached nose camera & chase camera update with zero 1-frame lag
	PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void ATalonFlightBridgeActor::BeginPlay()
{
	Super::BeginPlay();
	LastRosTxWorldTime = -100.0;
	ResolveSceneActors();
	ResetToStandbyPose();
	OpenSocket();
	if (bEnableRosTelemetryOut)
	{
		EnsureRosTxSocket();
	}
	if (bAutoStartJsbsimOnPlay)
	{
		StartAutoFlightStream();
	}
}

void ATalonFlightBridgeActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopAutoFlightStream();
	CloseRosTxSocket();
	CloseSocket();
	Super::EndPlay(EndPlayReason);
}

void ATalonFlightBridgeActor::StartAutoFlightStream()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	// Only auto-start standalone JSBSim flight on L_FlightTest (never conflict with dedicated mission managers)
	for (TActorIterator<ATalonLockOnMissionManager> It(World); It; ++It) return;
	for (TActorIterator<ATalonKamikazeMissionManager> It(World); It; ++It) return;
	for (TActorIterator<ATalonHssFailsafeManager> It(World); It; ++It) return;
	for (TActorIterator<ATalonTargetTrackingManager> It(World); It; ++It) return;

	if (AutoStreamProc.IsValid() && FPlatformProcess::IsProcRunning(AutoStreamProc)) return;

	const FString ProjDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
#if PLATFORM_WINDOWS
	const FString PyExe = FPaths::Combine(ProjDir, TEXT("Sim/.venv/Scripts/python.exe"));
#else
	const FString PyExe = FPaths::Combine(ProjDir, TEXT("Sim/.venv/bin/python"));
#endif
	const FString ScriptPath = FPaths::Combine(ProjDir, TEXT("Sim/stream_to_unreal.py"));
	if (!FPaths::FileExists(PyExe) || !FPaths::FileExists(ScriptPath))
	{
		UE_LOG(LogTemp, Warning, TEXT("TalonFlightBridge: Sim/.venv or stream_to_unreal.py not found; skipping auto-launch."));
		return;
	}

	const FString Args = FString::Printf(TEXT("\"%s\" --loop --port %d"), *ScriptPath, ListenPort);
	AutoStreamProc = FPlatformProcess::CreateProc(*PyExe, *Args, true, true, true, nullptr, 0, *ProjDir, nullptr);
	if (AutoStreamProc.IsValid())
	{
		UE_LOG(LogTemp, Log, TEXT("TalonFlightBridge: auto-started standalone JSBSim 6-DoF flight stream (--loop on UDP %d)"), ListenPort);
	}
}

void ATalonFlightBridgeActor::StopAutoFlightStream()
{
	if (AutoStreamProc.IsValid())
	{
		if (FPlatformProcess::IsProcRunning(AutoStreamProc))
		{
			FPlatformProcess::TerminateProc(AutoStreamProc, true);
		}
		FPlatformProcess::CloseProc(AutoStreamProc);
	}
}

void ATalonFlightBridgeActor::OpenSocket()
{
	CloseSocket();

	const FIPv4Address BindAddr = bBindLocalhostOnly ? FIPv4Address::InternalLoopback : FIPv4Address::Any;
	const FIPv4Endpoint Endpoint(BindAddr, static_cast<uint16>(FMath::Clamp(ListenPort, 1024, 65535)));

	UdpSocket = FUdpSocketBuilder(TEXT("TalonJSBSimUDP"))
		.AsNonBlocking()
		.AsReusable()
		.BoundToEndpoint(Endpoint)
		.WithReceiveBufferSize(65536)
		.Build();

	if (UdpSocket)
	{
		UE_LOG(LogTemp, Log, TEXT("TalonFlightBridge: listening for JSBSim UDP JSON packets on %s:%d"),
			*BindAddr.ToString(), ListenPort);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("TalonFlightBridge: failed to bind UDP port %d"), ListenPort);
	}
}

void ATalonFlightBridgeActor::CloseSocket()
{
	if (UdpSocket)
	{
		UdpSocket->Close();
		if (ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			SocketSub->DestroySocket(UdpSocket);
		}
		UdpSocket = nullptr;
	}
}

bool ATalonFlightBridgeActor::EnsureRosTxSocket()
{
	ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SocketSub)
	{
		return false;
	}

	const FString TrimmedIp = RosTelemetryTargetIp.TrimStartAndEnd();
	const int32 ClampedPort = FMath::Clamp(RosTelemetryTargetPort, 1024, 65535);
	const bool bTargetChanged = !RosTxAddr.IsValid() || CachedRosTxIp != TrimmedIp || CachedRosTxPort != ClampedPort;

	if (!RosTxSocket)
	{
		RosTxSocket = FUdpSocketBuilder(TEXT("TalonRos2TelemetryTx"))
			.AsNonBlocking()
			.AsReusable()
			.WithSendBufferSize(65536)
			.Build();
		if (!RosTxSocket)
		{
			UE_LOG(LogTemp, Error, TEXT("TalonFlightBridge: failed to create outbound ROS 2 UDP socket"));
			return false;
		}
	}

	if (bTargetChanged)
	{
		TSharedRef<FInternetAddr> Addr = SocketSub->CreateInternetAddr();
		bool bValidIp = false;
		Addr->SetIp(*TrimmedIp, bValidIp);
		if (!bValidIp)
		{
			UE_LOG(LogTemp, Warning, TEXT("TalonFlightBridge: invalid ROS 2 telemetry target IP '%s'"), *TrimmedIp);
			RosTxAddr.Reset();
			return false;
		}
		Addr->SetPort(ClampedPort);
		RosTxAddr = Addr;
		CachedRosTxIp = TrimmedIp;
		CachedRosTxPort = ClampedPort;
		UE_LOG(LogTemp, Log, TEXT("TalonFlightBridge: streaming ROS 2 UDP JSON telemetry to %s:%d (%.1f Hz, frame=%s)"),
			*CachedRosTxIp, CachedRosTxPort, RosTelemetryRateHz, bRosTelemetryUseEnu ? TEXT("enu") : TEXT("ned"));
	}

	return RosTxSocket != nullptr && RosTxAddr.IsValid();
}

void ATalonFlightBridgeActor::CloseRosTxSocket()
{
	if (RosTxSocket)
	{
		RosTxSocket->Close();
		if (ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			SocketSub->DestroySocket(RosTxSocket);
		}
		RosTxSocket = nullptr;
	}
	RosTxAddr.Reset();
	CachedRosTxIp.Empty();
	CachedRosTxPort = 0;
}

bool ATalonFlightBridgeActor::SendRosTelemetryNow()
{
	if (!EnsureRosTxSocket())
	{
		return false;
	}

	// Read current aircraft world state relative to OriginWorldCm (cm -> m)
	const FVector RelM = (RenderAircraftLoc - OriginWorldCm) * 0.01;
	const FRotator Rot = RenderAircraftQuat.Rotator();

	const double NorthM = RelM.X;
	const double EastM  = RelM.Y;
	const double AltM   = RelM.Z;
	const double VnMps  = PacketVelCmPerSec.X * 0.01;
	const double VeMps  = PacketVelCmPerSec.Y * 0.01;
	const double VuMps  = PacketVelCmPerSec.Z * 0.01;

	// Strict NED (+X North, +Y East, +Z Down) vs ENU (+X East, +Y North, +Z Up)
	const double OutX  = bRosTelemetryUseEnu ? EastM : NorthM;
	const double OutY  = bRosTelemetryUseEnu ? NorthM : EastM;
	const double OutZ  = bRosTelemetryUseEnu ? AltM : -AltM;
	const double OutVx = bRosTelemetryUseEnu ? VeMps : VnMps;
	const double OutVy = bRosTelemetryUseEnu ? VnMps : VeMps;
	const double OutVz = bRosTelemetryUseEnu ? VuMps : -VuMps;

	const double SimTime = bBridgeConnected
		? LatestSimTimeSecDouble
		: (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0);
	const double WallTime = FDateTime::UtcNow().ToUnixTimestampDecimal();
	const TCHAR* CoordFrame = bRosTelemetryUseEnu ? TEXT("enu") : TEXT("ned");
	const FString SafePhase = LatestPacket.Phase.Replace(TEXT("\""), TEXT("")).ToLower();

	const FString Payload = FString::Printf(
		TEXT("{\"seq\":%u,\"sim_time\":%.4f,\"wall_time\":%.4f,\"connected\":%s,\"coord_frame\":\"%s\",")
		TEXT("\"x\":%.4f,\"y\":%.4f,\"z\":%.4f,\"alt_agl\":%.4f,\"alt_msl\":%.4f,")
		TEXT("\"lat\":%.7f,\"lon\":%.7f,\"origin_lat\":%.7f,\"origin_lon\":%.7f,")
		TEXT("\"vx\":%.3f,\"vy\":%.3f,\"vz\":%.3f,\"climb_mps\":%.3f,\"u\":%.3f,\"v\":%.3f,\"w\":%.3f,")
		TEXT("\"roll\":%.3f,\"pitch\":%.3f,\"yaw\":%.3f,\"p_dps\":%.3f,\"q_dps\":%.3f,\"r_dps\":%.3f,")
		TEXT("\"ias_kmh\":%.2f,\"vt_mps\":%.2f,\"nx\":%.4f,\"ny\":%.4f,\"nz\":%.4f,")
		TEXT("\"alpha\":%.2f,\"beta\":%.2f,\"baro_pa\":%.2f,\"qbar_pa\":%.2f,")
		TEXT("\"rpm\":%.1f,\"thrust_n\":%.3f,\"power_w\":%.2f,\"thr\":%.3f,")
		TEXT("\"ail\":%.3f,\"elev\":%.3f,\"rud\":%.3f,")
		TEXT("\"ail_l_deg\":%.2f,\"ail_r_deg\":%.2f,\"vtail_l_deg\":%.2f,\"vtail_r_deg\":%.2f,\"phase\":\"%s\"}"),
		++RosTelemetrySeq,
		SimTime,
		WallTime,
		bBridgeConnected ? TEXT("true") : TEXT("false"),
		CoordFrame,
		OutX, OutY, OutZ, AltM, static_cast<double>(LatestPacket.AltMslM),
		LatestPacket.LatDeg, LatestPacket.LonDeg, LatestPacket.OriginLatDeg, LatestPacket.OriginLonDeg,
		OutVx, OutVy, OutVz, VuMps,
		static_cast<double>(LatestPacket.BodyUMps), static_cast<double>(LatestPacket.BodyVMps), static_cast<double>(LatestPacket.BodyWMps),
		Rot.Roll, Rot.Pitch, Rot.Yaw,
		static_cast<double>(LatestPacket.RollRateDps), static_cast<double>(LatestPacket.PitchRateDps), static_cast<double>(LatestPacket.YawRateDps),
		LatestPacket.AirspeedKmh, LatestPacket.AirspeedMps,
		LatestPacket.AccelXG, LatestPacket.AccelYG, LatestPacket.LoadFactorG,
		LatestPacket.AlphaDeg, LatestPacket.BetaDeg,
		LatestPacket.BaroPressurePa, LatestPacket.DynamicPressurePa,
		LatestPacket.PropRPM, LatestPacket.ThrustN, LatestPacket.ShaftPowerW, LatestPacket.ThrottleNorm,
		LatestPacket.AileronCmd, LatestPacket.ElevatorCmd, LatestPacket.RudderCmd,
		LatestPacket.AilLeftDeg, LatestPacket.AilRightDeg, LatestPacket.VTailLeftDeg, LatestPacket.VTailRightDeg,
		*SafePhase);

	FTCHARToUTF8 Utf8(*Payload);
	int32 BytesSent = 0;
	return RosTxSocket->SendTo(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), BytesSent, *RosTxAddr) && BytesSent > 0;
}

void ATalonFlightBridgeActor::ResolveSceneActors()
{
	UWorld* World = GetWorld();
	if (!World) return;

	if (!TargetAircraft)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Candidate = *It;
			if (Candidate && Candidate->FindComponentByClass<UTalonControlsComponent>())
			{
				TargetAircraft = Candidate;
				break;
			}
		}
	}

	if (TargetAircraft)
	{
		CachedControlsComp = TargetAircraft->FindComponentByClass<UTalonControlsComponent>();
		if (UTalonControlsComponent* Controls = CachedControlsComp.Get())
		{
			// Guarantee aircraft & chase camera pose finish updating BEFORE TalonControlsComponent updates TransitionCamera/HUD
			Controls->AddTickPrerequisiteActor(this);
		}
	}

	if (!ChaseCameraActor)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Candidate = *It;
			if (Candidate && Candidate->ActorHasTag(FName(TEXT("TalonExternalView"))))
			{
				ChaseCameraActor = Candidate;
				break;
			}
		}
	}
}

void ATalonFlightBridgeActor::ResetToStandbyPose()
{
	LatestPacket = FTalonLiveFlightPacket();
	LatestPacket.AltAglM = StandbyAltCm * 0.01f;
	LatestPacket.PitchDeg = StandbyPitchDeg;
	LatestPacket.Phase = TEXT("STANDBY");
	LatestSimTimeSecDouble = 0.0;
	EpochTimeOffsetSec = 0.0;
	bHasEpochTimeOffset = false;
	bHasReceivedPacket = false;
	bBridgeConnected = false;
	bChaseInitialized = false;
	bRenderPoseInitialized = false;
	TimeSinceLastPacketSec = 0.0f;

	PacketAnchorLoc = OriginWorldCm + FVector(0.0, 0.0, static_cast<double>(StandbyAltCm));
	PacketVelCmPerSec = FVector::ZeroVector;
	PacketTargetQuat = FRotator(StandbyPitchDeg, 0.0f, 0.0f).Quaternion();

	UpdateRenderedPose(0.0f, true);
	PushHudState(false);
	UpdateChaseCamera(0.0f, true);
}

bool ATalonFlightBridgeActor::ApplyFlightPacketJson(const FString& JsonPayload)
{
	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonPayload);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return false;
	}

	auto ReadFloat = [&Root](const TCHAR* Key, float Fallback) -> float
	{
		double Val = 0.0;
		return (Root->TryGetNumberField(Key, Val) && FMath::IsFinite(Val)) ? static_cast<float>(Val) : Fallback;
	};

	auto ReadDouble = [&Root](const TCHAR* Key, double Fallback) -> double
	{
		double Val = 0.0;
		return (Root->TryGetNumberField(Key, Val) && FMath::IsFinite(Val)) ? Val : Fallback;
	};

	// Guard against uninitialized MAVROS/EKF NaN/Inf pose packets
	double TestVal = 0.0;
	const TCHAR* PoseKeys[] = { TEXT("n"), TEXT("e"), TEXT("alt"), TEXT("roll"), TEXT("pitch"), TEXT("yaw") };
	for (const TCHAR* Key : PoseKeys)
	{
		if (Root->TryGetNumberField(Key, TestVal) && !FMath::IsFinite(TestVal))
		{
			return false;
		}
	}

	const double PrevSimTime = LatestSimTimeSecDouble;
	const FVector PrevAnchor = PacketAnchorLoc;
	const bool bHadPrevious = bHasReceivedPacket;

	double RawTimeVal = 0.0;
	const bool bHasRawTime = Root->TryGetNumberField(TEXT("t"), RawTimeVal) && FMath::IsFinite(RawTimeVal);
	double NormalizedSimTime = PrevSimTime;
	if (bHasRawTime)
	{
		// Auto-rebase Unix epoch timestamps (e.g. MAVROS header.stamp ~1.7e9) in double precision
		if (RawTimeVal > 1.0e8)
		{
			if (!bHasEpochTimeOffset || !bHadPrevious)
			{
				EpochTimeOffsetSec = RawTimeVal;
				bHasEpochTimeOffset = true;
			}
			NormalizedSimTime = RawTimeVal - EpochTimeOffsetSec;
		}
		else
		{
			bHasEpochTimeOffset = false;
			NormalizedSimTime = RawTimeVal;
		}
	}
	else if (UWorld* World = GetWorld())
	{
		NormalizedSimTime = World->GetTimeSeconds();
	}

	LatestSimTimeSecDouble    = NormalizedSimTime;
	LatestPacket.SimTimeSec   = static_cast<float>(NormalizedSimTime);
	LatestPacket.NorthM       = ReadFloat(TEXT("n"), LatestPacket.NorthM);
	LatestPacket.EastM        = ReadFloat(TEXT("e"), LatestPacket.EastM);
	LatestPacket.AltAglM      = ReadFloat(TEXT("alt"), LatestPacket.AltAglM);
	LatestPacket.AltMslM      = ReadFloat(TEXT("alt_msl"), LatestPacket.AltAglM);
	LatestPacket.LatDeg       = ReadDouble(TEXT("lat"), LatestPacket.LatDeg);
	LatestPacket.LonDeg       = ReadDouble(TEXT("lon"), LatestPacket.LonDeg);
	LatestPacket.OriginLatDeg = ReadDouble(TEXT("origin_lat"), LatestPacket.OriginLatDeg);
	LatestPacket.OriginLonDeg = ReadDouble(TEXT("origin_lon"), LatestPacket.OriginLonDeg);
	LatestPacket.BodyUMps     = ReadFloat(TEXT("u_mps"), LatestPacket.BodyUMps);
	LatestPacket.BodyVMps     = ReadFloat(TEXT("v_mps"), LatestPacket.BodyVMps);
	LatestPacket.BodyWMps     = ReadFloat(TEXT("w_mps"), LatestPacket.BodyWMps);
	LatestPacket.RollDeg      = ReadFloat(TEXT("roll"), LatestPacket.RollDeg);
	LatestPacket.PitchDeg     = ReadFloat(TEXT("pitch"), LatestPacket.PitchDeg);
	LatestPacket.YawDeg       = ReadFloat(TEXT("yaw"), LatestPacket.YawDeg);
	LatestPacket.RollRateDps  = ReadFloat(TEXT("p_dps"), LatestPacket.RollRateDps);
	LatestPacket.PitchRateDps = ReadFloat(TEXT("q_dps"), LatestPacket.PitchRateDps);
	LatestPacket.YawRateDps   = ReadFloat(TEXT("r_dps"), LatestPacket.YawRateDps);

	double IasKmhVal = 0.0, VtMpsVal = 0.0;
	const bool bHasIasKmh = Root->TryGetNumberField(TEXT("ias_kmh"), IasKmhVal) && FMath::IsFinite(IasKmhVal);
	const bool bHasVtMps  = Root->TryGetNumberField(TEXT("vt_mps"), VtMpsVal) && FMath::IsFinite(VtMpsVal);
	if (bHasIasKmh)
	{
		LatestPacket.AirspeedKmh = static_cast<float>(IasKmhVal);
		LatestPacket.AirspeedMps = bHasVtMps ? static_cast<float>(VtMpsVal) : (LatestPacket.AirspeedKmh / 3.6f);
	}
	else if (bHasVtMps)
	{
		LatestPacket.AirspeedMps = static_cast<float>(VtMpsVal);
		LatestPacket.AirspeedKmh = LatestPacket.AirspeedMps * 3.6f;
	}

	LatestPacket.AccelXG      = ReadFloat(TEXT("nx"), LatestPacket.AccelXG);
	LatestPacket.AccelYG      = ReadFloat(TEXT("ny"), LatestPacket.AccelYG);
	LatestPacket.LoadFactorG  = ReadFloat(TEXT("nz"), LatestPacket.LoadFactorG);
	LatestPacket.AlphaDeg     = ReadFloat(TEXT("alpha"), LatestPacket.AlphaDeg);
	LatestPacket.BetaDeg      = ReadFloat(TEXT("beta"), LatestPacket.BetaDeg);
	LatestPacket.BaroPressurePa = ReadFloat(TEXT("baro_pa"), LatestPacket.BaroPressurePa);
	LatestPacket.DynamicPressurePa = ReadFloat(TEXT("qbar_pa"), LatestPacket.DynamicPressurePa);
	LatestPacket.ThrustN      = ReadFloat(TEXT("thrust_n"), LatestPacket.ThrustN);
	LatestPacket.ShaftPowerW  = ReadFloat(TEXT("power_w"), LatestPacket.ShaftPowerW);
	LatestPacket.ThrottleNorm = FMath::Clamp(ReadFloat(TEXT("thr"), LatestPacket.ThrottleNorm), 0.0f, 1.0f);

	double RpmVal = 0.0;
	const bool bHasRpm = Root->TryGetNumberField(TEXT("rpm"), RpmVal) && FMath::IsFinite(RpmVal);
	if (bHasRpm && (RpmVal > 0.1 || LatestPacket.ThrottleNorm <= 0.02f))
	{
		LatestPacket.PropRPM = static_cast<float>(FMath::Max(0.0, RpmVal));
	}
	else
	{
		// Fallback for MAVROS/ArduPlane setups without an RPM sensor so the propeller still spins visually
		LatestPacket.PropRPM = LatestPacket.ThrottleNorm * 9230.0f;
	}

	LatestPacket.AileronCmd   = FMath::Clamp(ReadFloat(TEXT("ail"), LatestPacket.AileronCmd), -1.0f, 1.0f);
	LatestPacket.ElevatorCmd  = FMath::Clamp(ReadFloat(TEXT("elev"), LatestPacket.ElevatorCmd), -1.0f, 1.0f);
	LatestPacket.RudderCmd    = FMath::Clamp(ReadFloat(TEXT("rud"), LatestPacket.RudderCmd), -1.0f, 1.0f);
	LatestPacket.AilLeftDeg   = ReadFloat(TEXT("ail_l_deg"), LatestPacket.AileronCmd * 15.0f);
	LatestPacket.AilRightDeg  = ReadFloat(TEXT("ail_r_deg"), -LatestPacket.AileronCmd * 15.0f);
	LatestPacket.VTailLeftDeg = ReadFloat(TEXT("vtail_l_deg"), LatestPacket.VTailLeftDeg);
	LatestPacket.VTailRightDeg = ReadFloat(TEXT("vtail_r_deg"), LatestPacket.VTailRightDeg);

	FString PhaseStr;
	if (Root->TryGetStringField(TEXT("phase"), PhaseStr) && !PhaseStr.IsEmpty())
	{
		LatestPacket.Phase = PhaseStr.ToUpper();
	}

	// JSBSim/MAVROS local frame (m) -> UE Left-Handed World (cm): X = North, Y = East, Z = AltAGL
	const FVector NewAnchor = OriginWorldCm + FVector(
		static_cast<double>(LatestPacket.NorthM) * 100.0,
		static_cast<double>(LatestPacket.EastM) * 100.0,
		static_cast<double>(LatestPacket.AltAglM) * 100.0);

	// Prefer explicit velocity from JSBSim/MAVROS; fall back to finite difference if absent
	double VnVal = 0.0, VeVal = 0.0, VuVal = 0.0;
	const bool bHasVel = Root->TryGetNumberField(TEXT("vn"), VnVal) && FMath::IsFinite(VnVal)
		&& Root->TryGetNumberField(TEXT("ve"), VeVal) && FMath::IsFinite(VeVal)
		&& Root->TryGetNumberField(TEXT("vu"), VuVal) && FMath::IsFinite(VuVal);

	const double SimDt = NormalizedSimTime - PrevSimTime;
	const bool bTeleportReset = !bRenderPoseInitialized
		|| (bHadPrevious && (SimDt < -0.05 || FVector::DistSquared(NewAnchor, RenderAircraftLoc) > (2500.0 * 2500.0)));

	if (bHasVel)
	{
		LatestPacket.VelNorthMps = static_cast<float>(VnVal);
		LatestPacket.VelEastMps  = static_cast<float>(VeVal);
		LatestPacket.VelUpMps    = static_cast<float>(VuVal);
		PacketVelCmPerSec = FVector(VnVal * 100.0, VeVal * 100.0, VuVal * 100.0);
		if (!bHasIasKmh && !bHasVtMps)
		{
			LatestPacket.AirspeedMps = static_cast<float>(FMath::Sqrt(VnVal * VnVal + VeVal * VeVal + VuVal * VuVal));
			LatestPacket.AirspeedKmh = LatestPacket.AirspeedMps * 3.6f;
		}
	}
	else if (bHadPrevious && !bTeleportReset && SimDt > 0.001 && SimDt < 0.25)
	{
		PacketVelCmPerSec = (NewAnchor - PrevAnchor) / SimDt;
	}
	else
	{
		PacketVelCmPerSec = FVector::ZeroVector;
	}

	PacketAnchorLoc = NewAnchor;
	// UE FRotator(Pitch, Yaw, Roll) matches aerospace intrinsic Z(psi)-Y(theta)-X(phi) with same signs
	PacketTargetQuat = FRotator(LatestPacket.PitchDeg, LatestPacket.YawDeg, LatestPacket.RollDeg).Quaternion();
	TimeSinceLastPacketSec = 0.0f;

	bHasReceivedPacket = true;
	bBridgeConnected = true;
	if (UWorld* World = GetWorld())
	{
		LastPacketWorldTime = World->GetTimeSeconds();
	}

	// Snap immediately on first packet, loop restart, or Editor-mode direct API call (non-game world)
	const bool bIsGameWorld = GetWorld() && GetWorld()->IsGameWorld();
	if (bTeleportReset || !bIsGameWorld)
	{
		UpdateRenderedPose(0.0f, true);
		UpdateChaseCamera(0.0f, true);
	}
	PushHudState(true);
	return true;
}

void ATalonFlightBridgeActor::UpdateRenderedPose(float DeltaSeconds, bool bSnapImmediate)
{
	if (!TargetAircraft)
	{
		ResolveSceneActors();
	}

	if (bSnapImmediate || !bRenderPoseInitialized || DeltaSeconds <= 0.0f)
	{
		RenderAircraftLoc = PacketAnchorLoc;
		RenderAircraftQuat = PacketTargetQuat;
		bRenderPoseInitialized = true;
	}
	else
	{
		// 1. Continuous velocity dead-reckoning between UDP packets eliminates UDP/FPS beat stutter
		const float ExtrapDt = FMath::Clamp(TimeSinceLastPacketSec, 0.0f, MaxExtrapolationSec);
		const FVector TargetLocNow = PacketAnchorLoc + PacketVelCmPerSec * static_cast<double>(ExtrapDt);

		// Advance rendered position smoothly by velocity, then exponentially damp any residual packet offset
		RenderAircraftLoc += PacketVelCmPerSec * static_cast<double>(DeltaSeconds);
		const float PosAlpha = 1.0f - FMath::Exp(-FMath::Max(1.0f, PositionCorrectionRate) * DeltaSeconds);
		RenderAircraftLoc = FMath::Lerp(RenderAircraftLoc, TargetLocNow, PosAlpha);

		// 2. Smooth quaternion slerp eliminates discrete attitude stepping in both Nose and Chase cams
		const float RotAlpha = 1.0f - FMath::Exp(-FMath::Max(1.0f, RotationSmoothRate) * DeltaSeconds);
		RenderAircraftQuat = FQuat::Slerp(RenderAircraftQuat, PacketTargetQuat, RotAlpha).GetNormalized();
	}

	if (TargetAircraft)
	{
		TargetAircraft->SetActorLocationAndRotation(
			RenderAircraftLoc,
			RenderAircraftQuat.Rotator(),
			false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void ATalonFlightBridgeActor::PushHudState(bool bConnected)
{
	if (!TargetAircraft)
	{
		ResolveSceneActors();
	}
	if (UTalonControlsComponent* Controls = CachedControlsComp.Get())
	{
		Controls->SetLiveFlightKinematics(
			LatestPacket.NorthM,
			LatestPacket.EastM,
			LatestPacket.VelNorthMps,
			LatestPacket.VelEastMps,
			LatestPacket.VelUpMps,
			LatestPacket.RollRateDps,
			LatestPacket.PitchRateDps,
			LatestPacket.YawRateDps);
		Controls->SetLiveFlightTelemetry(
			bConnected,
			ListenPort,
			LatestPacket.SimTimeSec,
			LatestPacket.AirspeedKmh,
			LatestPacket.AirspeedMps,
			LatestPacket.AltAglM,
			LatestPacket.LoadFactorG,
			LatestPacket.AlphaDeg,
			LatestPacket.RollDeg,
			LatestPacket.PitchDeg,
			LatestPacket.YawDeg,
			LatestPacket.PropRPM,
			LatestPacket.ThrottleNorm,
			LatestPacket.AileronCmd,
			LatestPacket.ElevatorCmd,
			LatestPacket.RudderCmd,
			LatestPacket.Phase);
	}
}

void ATalonFlightBridgeActor::UpdateChaseCamera(float DeltaSeconds, bool bSnapImmediate)
{
	if (!TargetAircraft || !ChaseCameraActor) return;

	// Use the smooth rendered pose directly — NEVER VInterpTo world position against a fast-moving
	// aircraft, which creates severe rubber-band vibration at 60+ km/h.
	const FVector AircraftLoc = RenderAircraftLoc;
	const float TargetYaw = RenderAircraftQuat.Rotator().Yaw;

	if (!bChaseInitialized || bSnapImmediate || DeltaSeconds <= 0.0f)
	{
		SmoothedChaseYawDeg = TargetYaw;
		bChaseInitialized = true;
	}
	else
	{
		const float DeltaYaw = FMath::FindDeltaAngleDegrees(SmoothedChaseYawDeg, TargetYaw);
		const float YawAlpha = 1.0f - FMath::Exp(-FMath::Max(0.5f, ChaseSmoothRate) * DeltaSeconds);
		SmoothedChaseYawDeg += DeltaYaw * YawAlpha;
	}

	const float YawRad = FMath::DegreesToRadians(SmoothedChaseYawDeg);
	const FVector HorizFwd(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0);
	const FVector CamLoc = AircraftLoc - HorizFwd * static_cast<double>(ChaseBackCm) + FVector(0.0, 0.0, static_cast<double>(ChaseUpCm));
	const FVector LookTarget = AircraftLoc + HorizFwd * static_cast<double>(ChaseLookAheadCm) + FVector(0.0, 0.0, 12.0);
	const FRotator CamRot = (LookTarget - CamLoc).Rotation();

	ChaseCameraActor->SetActorLocationAndRotation(CamLoc, CamRot, false, nullptr, ETeleportType::TeleportPhysics);
}

void ATalonFlightBridgeActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!TargetAircraft || !ChaseCameraActor)
	{
		ResolveSceneActors();
	}

	// Drain queued UDP packets (capped per tick so a flood can never block the game loop)
	bool bGotNewPacket = false;
	FString LatestJson;
	if (UdpSocket)
	{
		constexpr int32 MaxPacketsPerTick = 128;
		int32 PacketsDrained = 0;
		uint32 PendingSize = 0;
		TArray<uint8> RecvBuf;
		while (PacketsDrained < MaxPacketsPerTick && UdpSocket->HasPendingData(PendingSize))
		{
			const int32 ReadCap = FMath::Clamp(static_cast<int32>(PendingSize) + 1, 256, 8192);
			RecvBuf.SetNumUninitialized(ReadCap);
			int32 BytesRead = 0;
			if (UdpSocket->Recv(RecvBuf.GetData(), ReadCap - 1, BytesRead) && BytesRead > 0)
			{
				RecvBuf[BytesRead] = 0;
				LatestJson = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(RecvBuf.GetData())));
				bGotNewPacket = true;
				++PacketsDrained;
			}
			else
			{
				break;
			}
		}
	}

	const bool bAppliedValidPacket = bGotNewPacket && ApplyFlightPacketJson(LatestJson);
	if (!bAppliedValidPacket && bBridgeConnected)
	{
		TimeSinceLastPacketSec += DeltaSeconds;
		if (UWorld* World = GetWorld())
		{
			if ((World->GetTimeSeconds() - LastPacketWorldTime) > static_cast<double>(ConnectionTimeoutSec))
			{
				bBridgeConnected = false;
				PacketVelCmPerSec = FVector::ZeroVector;
				LatestPacket.Phase = TEXT("STANDBY");
				PushHudState(false);
			}
		}
	}

	// Always advance rendered pose smoothly on EVERY frame (even between UDP packets!)
	if (bHasReceivedPacket)
	{
		UpdateRenderedPose(DeltaSeconds, false);
	}
	UpdateChaseCamera(DeltaSeconds, false);

	// Outbound Unreal -> ROS 2 UDP JSON telemetry stream (throttled to RosTelemetryRateHz)
	if (bEnableRosTelemetryOut)
	{
		if (UWorld* World = GetWorld())
		{
			const double Now = World->GetTimeSeconds();
			const double MinPeriod = 1.0 / static_cast<double>(FMath::Clamp(RosTelemetryRateHz, 1.0f, 200.0f));
			if ((Now - LastRosTxWorldTime) >= MinPeriod)
			{
				// Advance by MinPeriod rather than resetting to Now so 50 Hz stays accurate at 60 FPS
				if (LastRosTxWorldTime < 0.0 || (Now - LastRosTxWorldTime) > (MinPeriod * 2.0))
				{
					LastRosTxWorldTime = Now;
				}
				else
				{
					LastRosTxWorldTime += MinPeriod;
				}
				SendRosTelemetryNow();
			}
		}
	}
}
