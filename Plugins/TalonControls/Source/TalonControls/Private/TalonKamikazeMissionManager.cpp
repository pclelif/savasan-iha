#include "TalonKamikazeMissionManager.h"
#include "STalonKamikazeHud.h"
#include "TalonCameraStreamActor.h"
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
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "IPAddress.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Widgets/SOverlay.h"

ATalonKamikazeMissionManager::ATalonKamikazeMissionManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
}

void ATalonKamikazeMissionManager::BeginPlay()
{
	Super::BeginPlay();

	bInputBound = false;
	bKamikazeNetConnected = false;
	LastNetRxWorldTime = -100.0;
	ActiveCameraMode = ETalonKamikazeCameraMode::NoseIMX477;
	ActivePreset = ETalonKamikazeScenarioPreset::StandardDive;
	bShowHud = true;
	bShowToolsDrawer = false;
	bShowGroundTruthCompare = false;
	bPreviewMoving = true;
	PreviewTimeSec = 0.0;
	TrailPtsCm.Reset();
	TrailNedPtsM.Reset();
	TrailSampleAccumSec = 0.0;

	ResolveDependencies();

	// Hide default flight HUD so only our clean Kamikaze Mission HUD renders
	if (UTalonControlsComponent* Controls = MainControlsComp.Get())
	{
		Controls->bShowOnScreenStatus = false;
	}

	// Match L_LockOnTest smooth 60 FPS render settings (prevent 2.25x Retina GPU overhead)
	{
		IConsoleManager& CM = IConsoleManager::Get();
		if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.ScreenPercentage")))
		{
			SavedScreenPercentage = Var->GetFloat();
			Var->Set(100.0f, ECVF_SetByGameSetting);
		}
		if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.MotionBlurQuality")))
		{
			SavedMotionBlur = Var->GetInt();
			Var->Set(0, ECVF_SetByGameSetting);
		}
		bRenderQualityOverridden = true;
	}

	// CRITICAL: Disable automatic per-frame SceneCapture2D and enforce 76.0 deg rectilinear
	// IMX477 1:1 center-crop Kamikaze optics (overriding BP_IMX477CameraRig's 123.8 deg Blueprint
	// BeginPlay/ConstructionScript barrel-warp reset so live streamed QR pixels stay crisp!).
	if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		bSavedCaptureEveryFrame = Cap->bCaptureEveryFrame;
		bSavedCaptureOnMovement = Cap->bCaptureOnMovement;
		Cap->bCaptureEveryFrame = false;
		Cap->bCaptureOnMovement = false;
		Cap->bAlwaysPersistRenderingState = true;
		Cap->FOVAngle = 76.0f;
		Cap->PostProcessBlendWeight = 1.0f;
		Cap->PostProcessSettings.WeightedBlendables.Array.Reset();
		Cap->PostProcessSettings.bOverride_VignetteIntensity = true;
		Cap->PostProcessSettings.VignetteIntensity = 0.0f;
		Cap->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Cap->PostProcessSettings.AutoExposureMethod = EAutoExposureMethod::AEM_Basic;
		Cap->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
		Cap->PostProcessSettings.AutoExposureMinBrightness = 1.0f;
		Cap->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
		Cap->PostProcessSettings.AutoExposureMaxBrightness = 1.0f;
		Cap->PostProcessSettings.bOverride_AutoExposureBias = true;
		Cap->PostProcessSettings.AutoExposureBias = 1.55f;
		Cap->ShowFlags.SetTemporalAA(false);
		Cap->ShowFlags.SetMotionBlur(false);
		Cap->ShowFlags.SetBloom(false);
		Cap->ShowFlags.SetLensFlares(false);
		if (StreamRenderTarget && Cap->TextureTarget != StreamRenderTarget)
		{
			Cap->TextureTarget = StreamRenderTarget;
		}
		bCaptureThrottleApplied = true;
	}
	if (NosePlayerCameraActor)
	{
		if (UCameraComponent* CamComp = NosePlayerCameraActor->FindComponentByClass<UCameraComponent>())
		{
			CamComp->SetFieldOfView(76.0f);
			CamComp->PostProcessBlendWeight = 0.0f;
			CamComp->PostProcessSettings.WeightedBlendables.Array.Reset();
		}
	}
	if (CameraStreamActor)
	{
		CameraStreamActor->TargetFps = 10.0f;
		CameraStreamActor->JpegQuality = 88;
		if (StreamRenderTarget)
		{
			CameraStreamActor->RenderTarget = StreamRenderTarget;
		}
	}

	OpenSocket();
	SyncShieldWallsVisibility(bShow45DegWalls);
	StepPreviewFlight(0.0f);

	EnsureInputBound();
	CreateUiOverlay();
	SetCameraMode(ETalonKamikazeCameraMode::NoseIMX477);

	if (bAutoStartJsbsimOnPlay)
	{
		ToggleLiveJsbsimProcess();
	}
}

void ATalonKamikazeMissionManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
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
	if (bRenderQualityOverridden)
	{
		IConsoleManager& CM = IConsoleManager::Get();
		if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.ScreenPercentage"))) Var->Set(SavedScreenPercentage, ECVF_SetByGameSetting);
		if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.MotionBlurQuality"))) Var->Set(SavedMotionBlur, ECVF_SetByGameSetting);
		bRenderQualityOverridden = false;
	}

	for (TWeakObjectPtr<AStaticMeshActor>& Cyl : ZoneCylinders)
	{
		if (AStaticMeshActor* A = Cyl.Get()) A->Destroy();
	}
	ZoneCylinders.Reset();
	ZoneDynamicMaterials.Reset();
	ZoneVisualStatuses.Reset();

	if (ACameraActor* Cam = DiveTacticalCameraActor.Get())
	{
		Cam->Destroy();
		DiveTacticalCameraActor.Reset();
	}
	if (ACameraActor* Cam = GroundUpCameraActor.Get())
	{
		Cam->Destroy();
		GroundUpCameraActor.Reset();
	}

	DestroyUiOverlay();
	Super::EndPlay(EndPlayReason);
}

void ATalonKamikazeMissionManager::ResolveDependencies()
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

	if (!CameraStreamActor)
	{
		for (TActorIterator<ATalonCameraStreamActor> It(World); It; ++It)
		{
			CameraStreamActor = *It;
			break;
		}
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

	if (!NosePlayerCameraActor)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName("NoseCameraView")) || It->GetActorLabel().Contains(TEXT("IMX477 Active Player Camera")))
			{
				NosePlayerCameraActor = *It;
				break;
			}
		}
	}

	if (!ChaseCameraActor.IsValid())
	{
		for (TActorIterator<ACameraActor> It(World); It; ++It)
		{
			if (*It != NosePlayerCameraActor && *It != DiveTacticalCameraActor.Get() && *It != GroundUpCameraActor.Get())
			{
				if (It->GetActorLabel().Contains(TEXT("Chase")) || It->ActorHasTag(FName("ChaseCamera")))
				{
					ChaseCameraActor = *It;
					break;
				}
			}
		}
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

	if (ShieldWallActors.Num() == 0)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName("KamikazeShieldWall")))
			{
				ShieldWallActors.Add(*It);
			}
		}
	}

	if (!QrTargetActor)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName("KamikazeQrTarget")))
			{
				QrTargetActor = *It;
				break;
			}
		}
	}
}

void ATalonKamikazeMissionManager::EnsureInputBound()
{
	if (bInputBound) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return;

	EnableInput(PC);
	if (!InputComponent) return;

	auto BindKey = [this](const FKey& Key, auto Method)
	{
		FInputKeyBinding Binding(FInputChord(Key), IE_Pressed);
		Binding.bConsumeInput = false;
		Binding.KeyDelegate.BindDelegate(this, Method);
		InputComponent->KeyBindings.Add(MoveTemp(Binding));
	};

	BindKey(EKeys::Tab, &ATalonKamikazeMissionManager::ToggleToolsDrawer);
	BindKey(EKeys::T, &ATalonKamikazeMissionManager::ToggleReticleOverlay);
	BindKey(EKeys::G, &ATalonKamikazeMissionManager::ToggleGroundTruthCompare);
	BindKey(EKeys::W, &ATalonKamikazeMissionManager::Toggle45DegWalls);
	BindKey(EKeys::F, &ATalonKamikazeMissionManager::ToggleFlightTrails);
	BindKey(EKeys::SpaceBar, &ATalonKamikazeMissionManager::TogglePausePreview);
	BindKey(EKeys::R, &ATalonKamikazeMissionManager::ResetMission);

	auto BindPreset = [this](const FKey& Key, ETalonKamikazeScenarioPreset Preset)
	{
		FInputKeyBinding Binding(FInputChord(Key), IE_Pressed);
		Binding.bConsumeInput = false;
		Binding.KeyDelegate.GetDelegateForManualSet().BindWeakLambda(this, [this, Preset]()
		{
			SelectScenarioPreset(Preset);
		});
		InputComponent->KeyBindings.Add(MoveTemp(Binding));
	};

	BindPreset(EKeys::One,   ETalonKamikazeScenarioPreset::StandardDive);
	BindPreset(EKeys::Two,   ETalonKamikazeScenarioPreset::OpenRunway);
	BindPreset(EKeys::Three, ETalonKamikazeScenarioPreset::Crosswind4);
	BindPreset(EKeys::Four,  ETalonKamikazeScenarioPreset::HssApproach);
	BindPreset(EKeys::Five,  ETalonKamikazeScenarioPreset::LowAltAbort);

	bInputBound = true;
}

void ATalonKamikazeMissionManager::OpenSocket()
{
	CloseSocket();
	KamikazeRxSocket = FUdpSocketBuilder(TEXT("TalonKamikazeStateRx"))
		.AsNonBlocking()
		.AsReusable()
		.BoundToPort(KamikazeStateRxPort)
		.WithReceiveBufferSize(256 * 1024)
		.Build();
}

void ATalonKamikazeMissionManager::CloseSocket()
{
	if (KamikazeRxSocket)
	{
		KamikazeRxSocket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(KamikazeRxSocket);
		KamikazeRxSocket = nullptr;
	}
}

void ATalonKamikazeMissionManager::PollKamikazePackets()
{
	if (!KamikazeRxSocket) return;

	uint32 PendingSize = 0;
	while (KamikazeRxSocket->HasPendingData(PendingSize))
	{
		TArray<uint8> Buf;
		Buf.SetNumUninitialized(FMath::Min<uint32>(PendingSize + 1, 65536));
		int32 BytesRead = 0;
		if (!KamikazeRxSocket->Recv(Buf.GetData(), Buf.Num() - 1, BytesRead) || BytesRead <= 0)
		{
			break;
		}
		Buf[BytesRead] = 0;
		const FString JsonStr = UTF8_TO_TCHAR(reinterpret_cast<const char*>(Buf.GetData()));
		TSharedPtr<FJsonObject> Obj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
		if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
		{
			continue;
		}

		FTalonKamikazeSnapshot S = NetSnapshot;
		S.SimTimeSec = Obj->GetNumberField(TEXT("t"));
		Obj->TryGetStringField(TEXT("server_clock"), S.ServerClockStr);
		Obj->TryGetStringField(TEXT("scenario"), S.ScenarioName);
		Obj->TryGetStringField(TEXT("fsm_state"), S.FsmState);
		Obj->TryGetStringField(TEXT("control_mode"), S.ControlMode);
		Obj->TryGetBoolField(TEXT("walls_enabled"), S.bWallsEnabled);

		double Val = 0.0;
		if (Obj->TryGetNumberField(TEXT("qr_n_m"), Val)) S.QrNorthM = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("qr_e_m"), Val)) S.QrEastM = static_cast<float>(Val);
		Obj->TryGetStringField(TEXT("expected_qr_text"), S.ExpectedQrText);
		if (Obj->TryGetNumberField(TEXT("dive_start_alt_m"), Val)) S.DiveStartAltM = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("dive_end_alt_m"), Val)) S.DiveEndAltM = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("horiz_dist_m"), Val)) S.HorizDistM = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("slant_range_m"), Val)) S.SlantRangeM = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("elev_deg"), Val)) S.ElevationDeg = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("nz_g"), Val)) S.NzG = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("max_nz_g"), Val)) S.MaxNzG = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("min_alt_m"), Val)) S.MinAltM = static_cast<float>(Val);

		Obj->TryGetStringField(TEXT("det_source"), S.DetSource);
		Obj->TryGetBoolField(TEXT("det_detected"), S.bDetDetected);
		Obj->TryGetBoolField(TEXT("det_decoded"), S.bDetDecoded);
		Obj->TryGetStringField(TEXT("det_qr_text"), S.DetQrText);
		Obj->TryGetStringField(TEXT("confirmed_qr_text"), S.ConfirmedQrText);
		if (Obj->TryGetNumberField(TEXT("valid_reads"), Val)) S.ValidReads = static_cast<int32>(Val);
		Obj->TryGetBoolField(TEXT("det_full_av"), S.bDetFullAv);
		if (Obj->TryGetNumberField(TEXT("det_ex"), Val)) S.DetErrEx = static_cast<float>(Val);
		if (Obj->TryGetNumberField(TEXT("det_ey"), Val)) S.DetErrEy = static_cast<float>(Val);

		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (Obj->TryGetArrayField(TEXT("det_bbox_uv"), Arr) && Arr && Arr->Num() >= 4)
		{
			S.DetBboxUv = FVector4f(
				static_cast<float>((*Arr)[0]->AsNumber()),
				static_cast<float>((*Arr)[1]->AsNumber()),
				static_cast<float>((*Arr)[2]->AsNumber()),
				static_cast<float>((*Arr)[3]->AsNumber()));
		}
		if (Obj->TryGetArrayField(TEXT("gt_bbox_uv"), Arr) && Arr && Arr->Num() >= 4)
		{
			S.GtBboxUv = FVector4f(
				static_cast<float>((*Arr)[0]->AsNumber()),
				static_cast<float>((*Arr)[1]->AsNumber()),
				static_cast<float>((*Arr)[2]->AsNumber()),
				static_cast<float>((*Arr)[3]->AsNumber()));
		}

		Obj->TryGetBoolField(TEXT("gt_in_frame"), S.bGtInFrame);
		Obj->TryGetBoolField(TEXT("gt_clear"), S.bGtClear);
		Obj->TryGetBoolField(TEXT("gt_full_av"), S.bGtFullAv);
		Obj->TryGetBoolField(TEXT("packet_sent"), S.bPacketSent);
		Obj->TryGetBoolField(TEXT("judge_valid"), S.bJudgeValid);
		if (Obj->TryGetNumberField(TEXT("judge_score"), Val)) S.JudgeScore = static_cast<float>(Val);
		Obj->TryGetStringField(TEXT("abort_reason"), S.AbortReason);
		if (Obj->TryGetNumberField(TEXT("hss_violation_sec"), Val)) S.HssViolationSec = static_cast<float>(Val);

		S.Zones.Reset();
		if (Obj->TryGetArrayField(TEXT("zones"), Arr) && Arr)
		{
			for (const TSharedPtr<FJsonValue>& Zv : *Arr)
			{
				const TSharedPtr<FJsonObject> Zo = Zv->AsObject();
				if (!Zo.IsValid()) continue;
				FTalonHssZoneRuntime Z;
				Zo->TryGetStringField(TEXT("id"), Z.ZoneId);
				Zo->TryGetStringField(TEXT("type"), Z.ZoneType);
				Zo->TryGetStringField(TEXT("status"), Z.Status);
				double Zn = 0.0;
				if (Zo->TryGetNumberField(TEXT("n"), Zn)) Z.CenterNorthM = static_cast<float>(Zn);
				if (Zo->TryGetNumberField(TEXT("e"), Zn)) Z.CenterEastM = static_cast<float>(Zn);
				if (Zo->TryGetNumberField(TEXT("radius_m"), Zn)) Z.RadiusM = static_cast<float>(Zn);
				if (Zo->TryGetNumberField(TEXT("sec_to_active"), Zn)) Z.SecToActive = static_cast<float>(Zn);
				S.Zones.Add(Z);
			}
		}

		S.bKamikazeNetConnected = true;
		NetSnapshot = S;
		bKamikazeNetConnected = true;
		LastNetRxWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
		bShow45DegWalls = S.bWallsEnabled;
	}
}

bool ATalonKamikazeMissionManager::IsLiveJsbsimProcessRunning() const
{
	if (!LiveRunnerProc.IsValid()) return false;
	return FPlatformProcess::IsProcRunning(const_cast<FProcHandle&>(LiveRunnerProc));
}

void ATalonKamikazeMissionManager::StopLiveJsbsimProcess()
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

void ATalonKamikazeMissionManager::ToggleLiveJsbsimProcess()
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
	const FString ScriptPath = FPaths::Combine(ProjDir, TEXT("Sim/kamikaze_mission_runner.py"));
	if (!FPaths::FileExists(PyExe) || !FPaths::FileExists(ScriptPath))
	{
		UE_LOG(LogTemp, Warning, TEXT("KAMIKAZE: Python venv or runner missing at %s"), *PyExe);
		return;
	}

	FString ScenArg = TEXT("kamikaze_standard_dive");
	switch (ActivePreset)
	{
	case ETalonKamikazeScenarioPreset::OpenRunway:  ScenArg = TEXT("kamikaze_open_runway"); break;
	case ETalonKamikazeScenarioPreset::Crosswind4:  ScenArg = TEXT("kamikaze_crosswind"); break;
	case ETalonKamikazeScenarioPreset::HssApproach: ScenArg = TEXT("kamikaze_hss_approach"); break;
	case ETalonKamikazeScenarioPreset::LowAltAbort: ScenArg = TEXT("kamikaze_low_alt_abort"); break;
	default:                                        ScenArg = TEXT("kamikaze_standard_dive"); break;
	}

	TrailPtsCm.Reset();
	TrailNedPtsM.Reset();
	const FString Args = bUseExternalQrDetector
		? FString::Printf(TEXT("\"%s\" --scenario %s --duration 48 --detector external --external-det-port %d"), *ScriptPath, *ScenArg, ExternalQrDetPort)
		: FString::Printf(TEXT("\"%s\" --scenario %s --duration 48 --detector vision"), *ScriptPath, *ScenArg);
	LiveRunnerProc = FPlatformProcess::CreateProc(*PyExe, *Args, true, true, true, nullptr, 0, *ProjDir, nullptr);
	if (!LiveRunnerProc.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("KAMIKAZE: Failed to start JSBSim runner %s"), *ScriptPath);
	}
	else
	{
		UE_LOG(LogTemp, Log, TEXT("KAMIKAZE: Started JSBSim 6-DoF runner (%s, detector=%s)"),
			*ScenArg, bUseExternalQrDetector ? TEXT("external") : TEXT("vision"));
	}
}

void ATalonKamikazeMissionManager::ToggleDetectorSourceMode()
{
	bUseExternalQrDetector = !bUseExternalQrDetector;
	if (IsLiveJsbsimProcessRunning())
	{
		StopLiveJsbsimProcess();
		ToggleLiveJsbsimProcess();
	}
}

void ATalonKamikazeMissionManager::StepPreviewFlight(float DeltaSeconds)
{
	// Lightweight kinematic dive-and-pullup preview ONLY when JSBSim 6-DoF isn't streaming yet.
	// Clearly tagged KINEMATIC PREVIEW in HUD — never presented as physics proof!
	if (bPreviewMoving)
	{
		PreviewTimeSec += static_cast<double>(DeltaSeconds);
		if (PreviewTimeSec > 26.0)
		{
			PreviewTimeSec = 0.0;
			TrailPtsCm.Reset();
			TrailNedPtsM.Reset();
		}
	}

	const float T = static_cast<float>(PreviewTimeSec);
	float N = -80.0f;
	float E = 0.0f;
	float Alt = 118.0f;
	float Pitch = 1.5f;
	float Speed = 17.5f;
	FString Fsm = TEXT("APPROACH");

	if (T < 8.0f)
	{
		N = FMath::Lerp(-80.0f, 70.0f, T / 8.0f);
		Alt = 118.0f;
		Pitch = 1.2f;
		Speed = 17.5f;
		Fsm = (T > 5.5f) ? TEXT("DIVE_ALIGN") : TEXT("APPROACH");
	}
	else if (T < 15.5f)
	{
		const float A = (T - 8.0f) / 7.5f;
		N = FMath::Lerp(70.0f, 250.0f, A);
		Alt = FMath::Lerp(118.0f, 36.0f, A);
		Pitch = FMath::Lerp(-12.0f, -34.0f, FMath::Clamp(A * 2.5f, 0.0f, 1.0f));
		Speed = FMath::Lerp(18.0f, 27.5f, A);
		Fsm = TEXT("DIVING");
	}
	else if (T < 19.5f)
	{
		const float A = (T - 15.5f) / 4.0f;
		N = FMath::Lerp(250.0f, 355.0f, A);
		Alt = 36.0f - 8.0f * FMath::Sin(A * PI * 0.5f) + 34.0f * A * A;
		Pitch = FMath::Lerp(-34.0f, 15.0f, A);
		Speed = FMath::Lerp(27.5f, 20.0f, A);
		Fsm = TEXT("PULL_UP");
	}
	else
	{
		const float A = (T - 19.5f) / 6.5f;
		N = FMath::Lerp(355.0f, 490.0f, A);
		Alt = FMath::Lerp(62.0f, 110.0f, A);
		Pitch = FMath::Lerp(14.0f, 2.0f, A);
		Speed = 18.0f;
		Fsm = TEXT("CLIMB_OUT");
	}

	PreviewPosM = FVector(N, E, Alt);
	PreviewRotDeg = FRotator(Pitch, 0.0f, 0.0f);

	if (MainAircraft && (!FlightBridge || !FlightBridge->IsBridgeConnected()))
	{
		MainAircraft->SetActorLocationAndRotation(
			OriginWorldCm + FVector(N * 100.0f, E * 100.0f, Alt * 100.0f),
			PreviewRotDeg,
			false, nullptr, ETeleportType::TeleportPhysics);
	}

	FTalonKamikazeSnapshot S;
	S.SimTimeSec = PreviewTimeSec;
	const int32 TotalMs = FMath::RoundToInt(PreviewTimeSec * 1000.0);
	S.ServerClockStr = FString::Printf(TEXT("14:30:%02d.%03d"), (TotalMs / 1000) % 60, TotalMs % 1000);
	S.ScenarioName = TEXT("KINEMATIC_PREVIEW");
	S.FsmState = Fsm;
	S.ControlMode = TEXT("PREVIEW");
	S.bJsbsimConnected = false;
	S.bKamikazeNetConnected = false;
	S.bWallsEnabled = bShow45DegWalls;
	S.OwnPosNedM = PreviewPosM;
	S.OwnRotDeg = PreviewRotDeg;
	S.OwnSpeedMps = Speed;
	S.NzG = (Fsm == TEXT("PULL_UP")) ? 1.93f : 1.0f;
	S.MaxNzG = 1.93f;
	S.MinAltM = FMath::Min(Alt, 118.0f);
	S.QrNorthM = QrNorthM;
	S.QrEastM = QrEastM;
	S.ExpectedQrText = ExpectedQrText;
	S.HorizDistM = FMath::Sqrt(FMath::Square(QrNorthM - N) + FMath::Square(QrEastM - E));
	S.SlantRangeM = FMath::Sqrt(S.HorizDistM * S.HorizDistM + Alt * Alt);
	S.ElevationDeg = FMath::RadiansToDegrees(FMath::Atan2(Alt, FMath::Max(1.0f, S.HorizDistM)));
	S.DiveStartAltM = (T >= 8.0f) ? 118.0f : 0.0f;
	S.DetSource = TEXT("KINEMATIC_PREVIEW");
	LatestSnapshot = S;
}

void ATalonKamikazeMissionManager::SyncShieldWallsVisibility(bool bVisible)
{
	for (TObjectPtr<AActor>& Wall : ShieldWallActors)
	{
		if (AActor* A = Wall.Get())
		{
			A->SetActorHiddenInGame(!bVisible);
		}
	}
}

void ATalonKamikazeMissionManager::SyncZoneCylinderVisuals(const FTalonKamikazeSnapshot& Snap)
{
	UWorld* World = GetWorld();
	if (!World) return;

	if (!CachedCylinderMesh)
	{
		CachedCylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	}

	while (ZoneCylinders.Num() < Snap.Zones.Num())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AStaticMeshActor* Cyl = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Cyl) break;
		if (UStaticMeshComponent* Smc = Cyl->GetStaticMeshComponent())
		{
			Smc->SetMobility(EComponentMobility::Movable);
			if (CachedCylinderMesh) Smc->SetStaticMesh(CachedCylinderMesh);
			Smc->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Smc->SetCastShadow(false);
		}
		ZoneCylinders.Add(Cyl);
		ZoneDynamicMaterials.Add(nullptr);
		ZoneVisualStatuses.Add(TEXT(""));
	}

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
		const float ScaleXY = (Z.RadiusM * 2.0f) / 1.0f; // Engine Cylinder is 100cm dia -> scale = 2*R_m
		const float HeightM = 175.0f;
		Cyl->SetActorLocation(OriginWorldCm + FVector(Z.CenterNorthM * 100.0f, Z.CenterEastM * 100.0f, HeightM * 50.0f));
		Cyl->SetActorScale3D(FVector(ScaleXY, ScaleXY, HeightM));

		if (ZoneVisualStatuses[i] != Z.Status)
		{
			ZoneVisualStatuses[i] = Z.Status;
			UMaterialInterface* Mat = InactiveZoneMaterial;
			if (Z.Status == TEXT("ACTIVE")) Mat = ActiveZoneMaterial;
			else if (Z.Status == TEXT("PRE_WARNING")) Mat = PreWarnZoneMaterial;
			if (Mat)
			{
				if (UStaticMeshComponent* Smc = Cyl->GetStaticMeshComponent())
				{
					Smc->SetMaterial(0, Mat);
				}
			}
		}
	}
}

void ATalonKamikazeMissionManager::DrawExternalOverlays(const FTalonKamikazeSnapshot& Snap, float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!World) return;

	// Record flight trail (used both for 2D dive elevation profile and external-cam 3D trail)
	TrailSampleAccumSec += static_cast<double>(DeltaSeconds);
	if (TrailSampleAccumSec >= 0.08)
	{
		TrailSampleAccumSec = 0.0;
		const FVector PosCm = OriginWorldCm + FVector(Snap.OwnPosNedM.X * 100.0, Snap.OwnPosNedM.Y * 100.0, Snap.OwnPosNedM.Z * 100.0);
		if (TrailPtsCm.Num() == 0 || FVector::DistSquared(TrailPtsCm.Last(), PosCm) > 2500.0f)
		{
			TrailPtsCm.Add(PosCm);
			TrailNedPtsM.Add(Snap.OwnPosNedM);
			if (TrailPtsCm.Num() > 450)
			{
				TrailPtsCm.RemoveAt(0);
				TrailNedPtsM.RemoveAt(0);
			}
		}
	}

	// NEVER draw debug trails in IMX477 Nose Cam (would pollute raw camera & visual immersion!)
	if (!bShowFlightTrails || ActiveCameraMode == ETalonKamikazeCameraMode::NoseIMX477)
	{
		return;
	}

	for (int32 i = 1; i < TrailPtsCm.Num(); ++i)
	{
		const float AltM = static_cast<float>(TrailNedPtsM[i].Z);
		const FColor Col = (AltM < 45.0f) ? FColor(46, 204, 113) : ((AltM < 98.0f) ? FColor(242, 106, 27) : FColor(82, 196, 255));
		DrawDebugLine(World, TrailPtsCm[i - 1], TrailPtsCm[i], Col, false, -1.0f, 0, 14.0f);
	}
}

void ATalonKamikazeMissionManager::EnsureAuxCameras()
{
	UWorld* World = GetWorld();
	if (!World) return;

	if (!DiveTacticalCameraActor.IsValid())
	{
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACameraActor* Cam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, P);
		if (Cam)
		{
			if (UCameraComponent* Cc = Cam->GetCameraComponent()) Cc->FieldOfView = 58.0f;
			DiveTacticalCameraActor = Cam;
		}
	}

	if (!GroundUpCameraActor.IsValid())
	{
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACameraActor* Cam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, P);
		if (Cam)
		{
			if (UCameraComponent* Cc = Cam->GetCameraComponent()) Cc->FieldOfView = 62.0f;
			GroundUpCameraActor = Cam;
		}
	}
}

void ATalonKamikazeMissionManager::UpdateAuxCameras(float DeltaSeconds, bool bSnap)
{
	if (!MainAircraft) return;
	const FVector AcLoc = MainAircraft->GetActorLocation();
	const FVector QrLoc = OriginWorldCm + FVector(QrNorthM * 100.0f, QrEastM * 100.0f, 150.0f);

	if (ACameraActor* SideCam = DiveTacticalCameraActor.Get())
	{
		// Side flank camera showing the entire 118 m -> 30 m dive arc & 45° QR pit simultaneously
		const FVector CamPos = OriginWorldCm + FVector((QrNorthM - 85.0f) * 100.0f, (QrEastM + 165.0f) * 100.0f, 6800.0f);
		const FVector AimPt = FMath::Lerp(QrLoc, AcLoc, 0.45f);
		const FRotator LookRot = (AimPt - CamPos).Rotation();
		SideCam->SetActorLocationAndRotation(CamPos, bSnap ? LookRot : FMath::RInterpTo(SideCam->GetActorRotation(), LookRot, DeltaSeconds, 5.0f));
	}

	if (ACameraActor* GndCam = GroundUpCameraActor.Get())
	{
		// Dramatic ground-spotter camera just outside the 45° shield wall tracking Talon diving overhead
		const FVector CamPos = OriginWorldCm + FVector((QrNorthM + 14.0f) * 100.0f, (QrEastM + 11.0f) * 100.0f, 360.0f);
		const FRotator LookRot = (AcLoc - CamPos).Rotation();
		GndCam->SetActorLocationAndRotation(CamPos, bSnap ? LookRot : FMath::RInterpTo(GndCam->GetActorRotation(), LookRot, DeltaSeconds, 8.0f));
	}
}

void ATalonKamikazeMissionManager::SetCameraMode(ETalonKamikazeCameraMode NewMode)
{
	ResolveDependencies();
	ActiveCameraMode = NewMode;
	UWorld* World = GetWorld();
	APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	if (!PC) return;

	if (UTalonControlsComponent* Controls = MainControlsComp.Get())
	{
		Controls->CancelCameraTransition();
	}

	if (NewMode == ETalonKamikazeCameraMode::NoseIMX477 && NosePlayerCameraActor)
	{
		PC->SetViewTargetWithBlend(NosePlayerCameraActor, 0.20f, VTBlend_Cubic);
	}
	else if (NewMode == ETalonKamikazeCameraMode::ChaseCam && ChaseCameraActor.IsValid())
	{
		PC->SetViewTargetWithBlend(ChaseCameraActor.Get(), 0.25f, VTBlend_Cubic);
	}
	else if (NewMode == ETalonKamikazeCameraMode::DiveTactical)
	{
		EnsureAuxCameras();
		UpdateAuxCameras(0.0f, true);
		if (ACameraActor* Cam = DiveTacticalCameraActor.Get()) PC->SetViewTargetWithBlend(Cam, 0.25f, VTBlend_Cubic);
	}
	else if (NewMode == ETalonKamikazeCameraMode::GroundUpCam)
	{
		EnsureAuxCameras();
		UpdateAuxCameras(0.0f, true);
		if (ACameraActor* Cam = GroundUpCameraActor.Get()) PC->SetViewTargetWithBlend(Cam, 0.25f, VTBlend_Cubic);
	}
}

void ATalonKamikazeMissionManager::ToggleCameraView()
{
	switch (ActiveCameraMode)
	{
	case ETalonKamikazeCameraMode::NoseIMX477:   SetCameraMode(ETalonKamikazeCameraMode::ChaseCam); break;
	case ETalonKamikazeCameraMode::ChaseCam:     SetCameraMode(ETalonKamikazeCameraMode::DiveTactical); break;
	case ETalonKamikazeCameraMode::DiveTactical: SetCameraMode(ETalonKamikazeCameraMode::GroundUpCam); break;
	default:                                     SetCameraMode(ETalonKamikazeCameraMode::NoseIMX477); break;
	}
}

void ATalonKamikazeMissionManager::ToggleHudVisibility()      { bShowHud = !bShowHud; UpdateUiWidgets(); }
void ATalonKamikazeMissionManager::ToggleToolsDrawer()        { bShowToolsDrawer = !bShowToolsDrawer; UpdateUiWidgets(); }
void ATalonKamikazeMissionManager::ToggleReticleOverlay()     { bShowReticleOverlay = !bShowReticleOverlay; }
void ATalonKamikazeMissionManager::ToggleGroundTruthCompare() { bShowGroundTruthCompare = !bShowGroundTruthCompare; }
void ATalonKamikazeMissionManager::ToggleFlightTrails()       { bShowFlightTrails = !bShowFlightTrails; }
void ATalonKamikazeMissionManager::TogglePausePreview()       { bPreviewMoving = !bPreviewMoving; }

void ATalonKamikazeMissionManager::Toggle45DegWalls()
{
	bShow45DegWalls = !bShow45DegWalls;
	SyncShieldWallsVisibility(bShow45DegWalls);
}

void ATalonKamikazeMissionManager::ResetMission()
{
	const bool bWasLive = IsLiveJsbsimProcessRunning();
	if (bWasLive) StopLiveJsbsimProcess();
	PreviewTimeSec = 0.0;
	TrailPtsCm.Reset();
	TrailNedPtsM.Reset();
	StepPreviewFlight(0.0f);
	if (bWasLive) ToggleLiveJsbsimProcess();
}

void ATalonKamikazeMissionManager::SelectScenarioPreset(ETalonKamikazeScenarioPreset NewPreset)
{
	const bool bWasLive = IsLiveJsbsimProcessRunning();
	if (bWasLive) StopLiveJsbsimProcess();
	ActivePreset = NewPreset;
	bShow45DegWalls = (NewPreset != ETalonKamikazeScenarioPreset::OpenRunway);
	SyncShieldWallsVisibility(bShow45DegWalls);
	PreviewTimeSec = 0.0;
	TrailPtsCm.Reset();
	TrailNedPtsM.Reset();
	StepPreviewFlight(0.0f);
	if (bWasLive || bAutoStartJsbsimOnPlay) ToggleLiveJsbsimProcess();
}

bool ATalonKamikazeMissionManager::Capture4KRawAndQrLabel()
{
	ResolveDependencies();
	UTextureRenderTarget2D* RT = FullResRenderTarget ? FullResRenderTarget.Get() : StreamRenderTarget.Get();
	if (!RT) return false;

	if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		UTextureRenderTarget2D* PrevRT = Cap->TextureTarget;
		Cap->TextureTarget = RT;
		Cap->CaptureScene();
		FlushRenderingCommands();
		Cap->CaptureScene();
		FlushRenderingCommands();
		Cap->TextureTarget = PrevRT ? PrevRT : StreamRenderTarget.Get();
	}

	FTextureRenderTargetResource* Res = RT->GameThread_GetRenderTargetResource();
	if (!Res) return false;

	TArray<FColor> Pixels;
	FReadSurfaceDataFlags Flags(RCM_UNorm, CubeFace_MAX);
	Flags.SetLinearToGamma(!RT->SRGB && (RT->TargetGamma < 1.1f));
	if (!Res->ReadPixels(Pixels, Flags) || Pixels.Num() == 0) return false;
	for (FColor& C : Pixels) C.A = 255;

	const int32 W = RT->SizeX;
	const int32 H = RT->SizeY;

	IImageWrapperModule& ImgMod = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	TSharedPtr<IImageWrapper> Png = ImgMod.CreateImageWrapper(EImageFormat::PNG);
	if (!Png.IsValid() || !Png->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), W, H, ERGBFormat::BGRA, 8))
	{
		return false;
	}

	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("KamikazeMissionLogs/snapshots"));
	IFileManager::Get().MakeDirectory(*Dir, true);
	++CaptureCounter;
	const FString Stem = FString::Printf(TEXT("kamikaze_qr_%04d"), CaptureCounter);
	const FString PngPath = FPaths::Combine(Dir, Stem + TEXT(".png"));
	const FString TxtPath = FPaths::Combine(Dir, Stem + TEXT(".txt"));

	const TArray64<uint8>& PngBytes = Png->GetCompressed(100);
	const bool bSaved = FFileHelper::SaveArrayToFile(PngBytes, *PngPath);

	// YOLO format label for QR plate (class 0 = qr_target) using GT bbox
	const FTalonKamikazeSnapshot S = LatestSnapshot;
	FString LabelContent;
	if (S.bGtInFrame && S.GtBboxUv.Z > S.GtBboxUv.X && S.GtBboxUv.W > S.GtBboxUv.Y)
	{
		const float Cx = 0.5f * (S.GtBboxUv.X + S.GtBboxUv.Z);
		const float Cy = 0.5f * (S.GtBboxUv.Y + S.GtBboxUv.W);
		const float Bw = S.GtBboxUv.Z - S.GtBboxUv.X;
		const float Bh = S.GtBboxUv.W - S.GtBboxUv.Y;
		LabelContent = FString::Printf(TEXT("0 %.6f %.6f %.6f %.6f\n"), Cx, Cy, Bw, Bh);
	}
	FFileHelper::SaveStringToFile(LabelContent, *TxtPath);
	UE_LOG(LogTemp, Log, TEXT("KAMIKAZE: Exported raw frame + QR label -> %s"), *PngPath);
	return bSaved;
}

void ATalonKamikazeMissionManager::CreateUiOverlay()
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
			SAssignNew(ReticleOverlayWidget, STalonKamikazeReticleOverlay)
			.Manager(this)
		]
		+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)
		[
			SAssignNew(HudPanelWidget, STalonKamikazeHudPanel)
			.Manager(this)
		];

	Viewport->AddViewportWidgetContent(UiOverlayRoot.ToSharedRef(), 27);
	UpdateUiWidgets();
}

void ATalonKamikazeMissionManager::DestroyUiOverlay()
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
		ReticleOverlayWidget.Reset();
		HudPanelWidget.Reset();
	}
}

void ATalonKamikazeMissionManager::UpdateUiWidgets()
{
	if (HudPanelWidget.IsValid())
	{
		HudPanelWidget->SetVisibility(bShowHud ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
}

void ATalonKamikazeMissionManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!bInputBound) EnsureInputBound();
	if (!UiOverlayRoot.IsValid()) CreateUiOverlay();

	// Keep 76.0 deg rectilinear sharp Kamikaze optics locked in case BP_IMX477CameraRig re-applies 123.8 deg warp
	if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		if (!FMath::IsNearlyEqual(Cap->FOVAngle, 76.0f, 0.1f))
		{
			Cap->FOVAngle = 76.0f;
		}
		if (Cap->PostProcessSettings.WeightedBlendables.Array.Num() > 0)
		{
			Cap->PostProcessSettings.WeightedBlendables.Array.Reset();
		}
		Cap->PostProcessBlendWeight = 1.0f;
		Cap->bCaptureEveryFrame = false;
		Cap->bCaptureOnMovement = false;
	}
	if (NosePlayerCameraActor)
	{
		if (UCameraComponent* CamComp = NosePlayerCameraActor->FindComponentByClass<UCameraComponent>())
		{
			if (!FMath::IsNearlyEqual(CamComp->FieldOfView, 76.0f, 0.1f))
			{
				CamComp->SetFieldOfView(76.0f);
			}
			if (CamComp->PostProcessBlendWeight > 0.0f || CamComp->PostProcessSettings.WeightedBlendables.Array.Num() > 0)
			{
				CamComp->PostProcessBlendWeight = 0.0f;
				CamComp->PostProcessSettings.WeightedBlendables.Array.Reset();
			}
		}
	}

	PollKamikazePackets();

	const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (bKamikazeNetConnected && (WorldNow - LastNetRxWorldTime) > static_cast<double>(ConnectionTimeoutSec))
	{
		bKamikazeNetConnected = false;
	}

	if (bKamikazeNetConnected)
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
		StepPreviewFlight(DeltaSeconds);
	}

	SyncShieldWallsVisibility(bShow45DegWalls);
	SyncZoneCylinderVisuals(LatestSnapshot);
	DrawExternalOverlays(LatestSnapshot, DeltaSeconds);

	if (ActiveCameraMode == ETalonKamikazeCameraMode::DiveTactical || ActiveCameraMode == ETalonKamikazeCameraMode::GroundUpCam)
	{
		UpdateAuxCameras(DeltaSeconds, false);
	}
}
