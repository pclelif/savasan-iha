#include "TalonTargetTrackingManager.h"
#include "STalonTargetTrackingPanel.h"
#include "TalonControlsComponent.h"
#include "TalonFlightBridgeActor.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "DrawDebugHelpers.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "InputCoreTypes.h"
#include "IPAddress.h"
#include "Materials/MaterialInstance.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif
#include "TextureResource.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"

namespace
{
	// Solve r * (A0 + A1*r^2 + A2*r^4) = TargetR for monotonic radial barrel distortion
	double SolveInverseRadialRadius(double TargetR, double A0, double A1, double A2)
	{
		if (TargetR <= 1e-12)
		{
			return 0.0;
		}
		const double SafeA0 = FMath::Max(0.05, A0);
		double r = TargetR / SafeA0;
		for (int32 Iter = 0; Iter < 10; ++Iter)
		{
			const double r2 = r * r;
			const double r4 = r2 * r2;
			const double f = r * (SafeA0 + A1 * r2 + A2 * r4) - TargetR;
			const double df = SafeA0 + 3.0 * A1 * r2 + 5.0 * A2 * r4;
			if (FMath::Abs(df) < 1e-12)
			{
				break;
			}
			const double NextR = FMath::Max(0.0, r - f / df);
			if (FMath::Abs(NextR - r) < 1e-10)
			{
				r = NextR;
				break;
			}
			r = NextR;
		}
		return r;
	}

	FString EscapeTalonJson(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
		Out.ReplaceInline(TEXT("\""), TEXT("\\\""));
		return Out;
	}
}

ATalonTargetTrackingManager::ATalonTargetTrackingManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
}

FString ATalonTargetTrackingManager::MakePresetSlug(ETalonTargetRoutePreset Preset)
{
	switch (Preset)
	{
	case ETalonTargetRoutePreset::CloseFollow:     return TEXT("close_follow");
	case ETalonTargetRoutePreset::Approach:        return TEXT("approach");
	case ETalonTargetRoutePreset::LateralPass:     return TEXT("lateral_pass");
	case ETalonTargetRoutePreset::DistantTarget:   return TEXT("distant_target");
	case ETalonTargetRoutePreset::ExitAndReenter:  return TEXT("exit_reenter");
	case ETalonTargetRoutePreset::CustomWaypoints: return TEXT("custom");
	default:                                       return TEXT("scenario");
	}
}

void ATalonTargetTrackingManager::BeginPlay()
{
	Super::BeginPlay();
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));

	bInputBound = false;
	bAnchoredForAirborneFlight = false;
	bHasPrevMainPos = false;
	EstimatedMainVelMps = FVector::ZeroVector;
	ScenarioSimTimeSec = 0.0;
	LogAccumSec = 0.0;
	NextFrameId = 0;
	SavedFrameCount = 0;
	ActiveLockTimerSec = 0.0;
	bCurrentLockCounted = false;
	CompletedLockCount = 0;
	bScenarioRunning = false;
	bLoggingActive = false;
	bEventStateInitialized = false;
	bPrevSafetySeparation = false;
	SafetySeparationCount = 0;
	AutoReengageCount = 0;
	OutOfFrameAirborneSec = 0.0;
	ActiveCameraMode = ETalonTrackingCameraMode::NoseIMX477;
	bShowHud = true;
	bShowToolsDrawer = false;
	bAirToAirCamInitialized = false;
	TrailSampleAccumSec = 0.0;
	TargetUdpAccumSec = 0.0;
	ClearFlightTrails();

	ResolveDependencies();
	RefreshDistortionParameters();
	ApplyTrackingRenderQuality();
	EnsureTargetUdpSocket();
	ResetScenario();
	EnsureInputBound();
	CreateUiOverlay();

	// Always start rival flight immediately on Play so the scene comes alive right away (SPACE pauses/resumes)
	StartScenario();

	LatestSample = ComputeGroundTruthSampleNow();
	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bLoggingActive)
	{
		LogScenarioEvent(TEXT("SESSION_ENDED"), TEXT("EndPlay"));
		StopLogging();
	}
	CloseTargetUdpSocket();
	if (ACameraActor* A2A = AirToAirCameraActor.Get())
	{
		A2A->Destroy();
		AirToAirCameraActor.Reset();
	}
	ClearFlightTrails();
	RestoreTrackingRenderQuality();
	DestroyUiOverlay();
	Super::EndPlay(EndPlayReason);
}

void ATalonTargetTrackingManager::ApplyTrackingRenderQuality()
{
	if (bRenderQualityOverridden)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	IConsoleManager& CM = IConsoleManager::Get();
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
	{
		SavedAAMethod = Var->GetInt();
		Var->Set(4, ECVF_SetByGameSetting); // TSR for razor-sharp moving small aircraft
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.ScreenPercentage")))
	{
		SavedScreenPercentage = Var->GetFloat();
		// Compensate 1.45x central magnification of IMX477 barrel lens distortion shader -> true 1:1 native sharpness
		Var->Set(150.0f, ECVF_SetByGameSetting);
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.Tonemapper.Sharpen")))
	{
		SavedSharpen = Var->GetFloat();
		Var->Set(0.55f, ECVF_SetByGameSetting);
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.StaticMeshLODDistanceScale")))
	{
		SavedLodScale = Var->GetFloat();
		Var->Set(0.20f, ECVF_SetByGameSetting); // Keep LOD0 high detail on rival airframe at all test distances
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.MotionBlurQuality")))
	{
		SavedMotionBlur = Var->GetInt();
		Var->Set(0, ECVF_SetByGameSetting);
	}
	bRenderQualityOverridden = true;
}

void ATalonTargetTrackingManager::RestoreTrackingRenderQuality()
{
	if (!bRenderQualityOverridden)
	{
		return;
	}
	IConsoleManager& CM = IConsoleManager::Get();
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
	{
		Var->Set(SavedAAMethod, ECVF_SetByGameSetting);
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.ScreenPercentage")))
	{
		Var->Set(SavedScreenPercentage, ECVF_SetByGameSetting);
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.Tonemapper.Sharpen")))
	{
		Var->Set(SavedSharpen, ECVF_SetByGameSetting);
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.StaticMeshLODDistanceScale")))
	{
		Var->Set(SavedLodScale, ECVF_SetByGameSetting);
	}
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.MotionBlurQuality")))
	{
		Var->Set(SavedMotionBlur, ECVF_SetByGameSetting);
	}
	bRenderQualityOverridden = false;
}

void ATalonTargetTrackingManager::ResolveDependencies()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (!FlightBridge)
	{
		for (TActorIterator<ATalonFlightBridgeActor> It(World); It; ++It)
		{
			FlightBridge = *It;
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

	if (!RivalAircraft)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->FindComponentByClass<UTalonTargetMovementComponent>())
			{
				RivalAircraft = *It;
				break;
			}
		}
	}

	if (RivalAircraft)
	{
		RivalMovementComp = RivalAircraft->FindComponentByClass<UTalonTargetMovementComponent>();
		if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
		{
			AddTickPrerequisiteComponent(Move);
		}
	}

	if (FlightBridge)
	{
		AddTickPrerequisiteActor(FlightBridge);
	}

	if (!NoseCameraRigActor)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->FindComponentByClass<USceneCaptureComponent2D>())
			{
				NoseCameraRigActor = *It;
				break;
			}
		}
	}

	if (NoseCameraRigActor)
	{
		NoseSceneCapture = NoseCameraRigActor->FindComponentByClass<USceneCaptureComponent2D>();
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

	if (!StreamRenderTarget)
	{
		if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
		{
			StreamRenderTarget = Cap->TextureTarget;
		}
		if (!StreamRenderTarget)
		{
			StreamRenderTarget = LoadObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Talon1400/RT_IMX477_Stream.RT_IMX477_Stream"));
		}
	}

	if (!FullResRenderTarget)
	{
		FullResRenderTarget = LoadObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Talon1400/RT_IMX477_FullResolution.RT_IMX477_FullResolution"));
	}

	if (!LensDistortionMI)
	{
		LensDistortionMI = LoadObject<UMaterialInstance>(nullptr, TEXT("/Game/Talon1400/Materials/MI_IMX477_LensDistortion.MI_IMX477_LensDistortion"));
	}
}

void ATalonTargetTrackingManager::RefreshDistortionParameters()
{
	if (!LensDistortionMI)
	{
		return;
	}
	float Val = 0.0f;
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("EnableDistortion"))), Val))
	{
		DistEnable = static_cast<double>(Val);
	}
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionScale"))), Val))
	{
		DistScale = static_cast<double>(Val);
	}
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionK1"))), Val))
	{
		DistK1 = static_cast<double>(Val);
	}
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionK2"))), Val))
	{
		DistK2 = static_cast<double>(Val);
	}
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("SensorAspectRatio"))), Val))
	{
		SensorAspectRatio = FMath::Max(0.1, static_cast<double>(Val));
	}
}

void ATalonTargetTrackingManager::EnsureInputBound()
{
	if (bInputBound)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}

	EnableInput(PC);
	if (InputComponent)
	{
		InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &ATalonTargetTrackingManager::ToggleToolsDrawer);
		InputComponent->BindKey(EKeys::T, IE_Pressed, this, &ATalonTargetTrackingManager::ToggleViewportReticle);
		InputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ATalonTargetTrackingManager::ToggleScenarioRunning);
		bInputBound = true;
	}

	PC->SetShowMouseCursor(true);
	FInputModeGameAndUI InputMode;
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(InputMode);
}

void ATalonTargetTrackingManager::CreateUiOverlay()
{
	if (UiOverlayRoot.IsValid())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	UGameViewportClient* Viewport = World->GetGameViewport();
	if (!Viewport)
	{
		return;
	}

	UiOverlayRoot =
		SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SAssignNew(ReticleOverlayWidget, STalonTargetReticleOverlay)
			.Manager(this)
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SAssignNew(DebugPanelWidget, STalonTargetTrackingPanel)
			.Manager(this)
		];

	Viewport->AddViewportWidgetContent(UiOverlayRoot.ToSharedRef(), 25);
	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::DestroyUiOverlay()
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
		DebugPanelWidget.Reset();
		ReticleOverlayWidget.Reset();
	}
}

void ATalonTargetTrackingManager::UpdateReticleAndPanel()
{
	if (DebugPanelWidget.IsValid())
	{
		DebugPanelWidget->SetVisibility(bShowHud ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
	if (ReticleOverlayWidget.IsValid())
	{
		// Independent of HUD (H): target bounding box & AV hit zone stay visible even when HUD panels are hidden!
		const bool bShowReticleNow = bShowViewportReticle && IsNoseCameraActive();
		ReticleOverlayWidget->SetVisibility(bShowReticleNow ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
		ReticleOverlayWidget->SetSample(LatestSample);
	}
}

void ATalonTargetTrackingManager::GetMainAircraftKinematicState(
	FVector& OutPosM,
	float& OutHeadingDeg,
	float& OutSpeedMps,
	FVector& OutVelMps) const
{
	OutPosM = FVector(0.0, 0.0, 2.0);
	OutHeadingDeg = 0.0f;
	OutSpeedMps = 0.0f;
	OutVelMps = FVector::ZeroVector;

	if (MainAircraft)
	{
		OutPosM = (MainAircraft->GetActorLocation() - OriginWorldCm) * 0.01;
		OutHeadingDeg = MainAircraft->GetActorRotation().Yaw;
	}

	if (FlightBridge && FlightBridge->IsBridgeConnected())
	{
		OutVelMps = FlightBridge->GetCurrentVelocityMps();
		OutSpeedMps = FMath::Max(FlightBridge->GetCurrentAirspeedMps(), static_cast<float>(OutVelMps.Size()));
	}
	else
	{
		OutVelMps = EstimatedMainVelMps;
		OutSpeedMps = static_cast<float>(EstimatedMainVelMps.Size());
	}

	// Prefer ground-track heading when flying fast so rival aligns with actual flight vector
	const double HorizSpeed = FVector2D(OutVelMps.X, OutVelMps.Y).Size();
	if (HorizSpeed > 3.5)
	{
		OutHeadingDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(OutVelMps.Y, OutVelMps.X)));
	}
}

void ATalonTargetTrackingManager::RealignRivalToMainAircraft(bool bResetPose, float OverrideMainSpeedMps)
{
	ResolveDependencies();
	UTalonTargetMovementComponent* Move = RivalMovementComp.Get();
	if (!Move)
	{
		return;
	}

	FVector MainPosM;
	float MainHdgDeg = 0.0f;
	float MainSpeedMps = 0.0f;
	FVector MainVelMps;
	GetMainAircraftKinematicState(MainPosM, MainHdgDeg, MainSpeedMps, MainVelMps);

	const float EffectiveSpeed = (OverrideMainSpeedMps >= 0.0f) ? OverrideMainSpeedMps : MainSpeedMps;
	Move->ConfigureForMainAircraftState(Move->RoutePreset, MainPosM, MainHdgDeg, EffectiveSpeed, bResetPose);
	bAnchoredForAirborneFlight = Move->IsAirborneCorridorMode();
}

void ATalonTargetTrackingManager::LogScenarioEvent(const FString& EventType, const FString& Detail)
{
	FTalonScenarioEvent Ev;
	Ev.SimTimeSec = ScenarioSimTimeSec;
	Ev.WorldTimeSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	Ev.FrameId = NextFrameId;
	Ev.EventType = EventType;
	Ev.Detail = Detail;
	LoggedEvents.Add(Ev);
}

void ATalonTargetTrackingManager::EvaluateScenarioEvents(const FTalonTargetGroundTruthSample& Sample)
{
	if (!bEventStateInitialized)
	{
		bEventStateInitialized = true;
		bPrevInFov = Sample.bInFov;
		bPrevInHitZoneAV = Sample.bInHitZoneAV;
		bPrevLockConditionMet = Sample.bLockConditionMet;
		bPrevSafetySeparation = Sample.bSafetySeparationActive;
		return;
	}

	if (Sample.bSafetySeparationActive && !bPrevSafetySeparation)
	{
		++SafetySeparationCount;
		LogScenarioEvent(TEXT("SAFETY_SEPARATION"), FString::Printf(TEXT("dist=%.2fm"), Sample.Distance3DM));
	}

	if (Sample.bInFov && !bPrevInFov)
	{
		LogScenarioEvent(TEXT("TARGET_ENTERED_FOV"), FString::Printf(TEXT("dist=%.1fm az=%.1fdeg"), Sample.Distance3DM, Sample.AzimuthDeg));
	}
	else if (!Sample.bInFov && bPrevInFov)
	{
		LogScenarioEvent(TEXT("TARGET_EXITED_FOV"), FString::Printf(TEXT("status=%s dist=%.1fm"), *Sample.VisibilityStatus, Sample.Distance3DM));
	}

	if (Sample.bInHitZoneAV && !bPrevInHitZoneAV)
	{
		LogScenarioEvent(TEXT("TARGET_ENTERED_AV"), FString::Printf(TEXT("size=%.1f%% dist=%.1fm"), Sample.BBoxMaxPct, Sample.Distance3DM));
	}
	else if (!Sample.bInHitZoneAV && bPrevInHitZoneAV)
	{
		LogScenarioEvent(TEXT("TARGET_EXITED_AV"), FString::Printf(TEXT("dist=%.1fm"), Sample.Distance3DM));
	}

	if (Sample.bLockConditionMet && !bPrevLockConditionMet)
	{
		LogScenarioEvent(TEXT("LOCK_STARTED"), FString::Printf(TEXT("size=%.1f%% dist=%.1fm"), Sample.BBoxMaxPct, Sample.Distance3DM));
	}
	else if (!Sample.bLockConditionMet && bPrevLockConditionMet)
	{
		LogScenarioEvent(TEXT("LOCK_LOST"), FString::Printf(TEXT("held=%.2fs"), Sample.ContinuousLockSec));
	}

	bPrevInFov = Sample.bInFov;
	bPrevInHitZoneAV = Sample.bInHitZoneAV;
	bPrevLockConditionMet = Sample.bLockConditionMet;
	bPrevSafetySeparation = Sample.bSafetySeparationActive;
}

void ATalonTargetTrackingManager::StartScenario()
{
	ResolveDependencies();
	const bool bFreshRun = (ScenarioSimTimeSec < 0.05);

	if (bFreshRun)
	{
		RealignRivalToMainAircraft(true);
		bEventStateInitialized = false;
	}

	bScenarioRunning = true;
	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->StartMovement();
	}

	// Automatically start per-run ground-truth recording when a fresh test run starts
	if (bAutoRecordPerRun && !bLoggingActive)
	{
		StartLogging();
	}

	LatestSample = ComputeGroundTruthSampleNow();
	if (bFreshRun)
	{
		const FString ModeStr = LatestSample.bAirborneCorridorMode ? TEXT("Airborne") : TEXT("Standby");
		LogScenarioEvent(TEXT("SCENARIO_STARTED"), FString::Printf(TEXT("preset=%s mode=%s main_spd=%.1fm/s"),
			*LatestSample.RoutePresetName, *ModeStr, LatestSample.MainSpeedMps));
		if (bLoggingActive && LoggedSamples.Num() == 0)
		{
			RecordSampleInternal(LatestSample, bSaveSynchronizedFrames);
		}
		bEventStateInitialized = false;
		EvaluateScenarioEvents(LatestSample);
	}
	else
	{
		LogScenarioEvent(TEXT("SCENARIO_RESUMED"), FString::Printf(TEXT("t=%.2fs"), ScenarioSimTimeSec));
	}

	UpdateReticleAndPanel();
	LastStatusMessage = FString::Printf(TEXT("Running: %s"), *LatestSample.RoutePresetName);
}

void ATalonTargetTrackingManager::StopScenario()
{
	if (!bScenarioRunning)
	{
		return;
	}
	bScenarioRunning = false;
	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->StopMovement();
	}
	LogScenarioEvent(TEXT("SCENARIO_PAUSED"), FString::Printf(TEXT("t=%.2fs"), ScenarioSimTimeSec));
	if (bLoggingActive)
	{
		FlushCsvAndJson();
	}
	LatestSample = ComputeGroundTruthSampleNow();
	UpdateReticleAndPanel();
	LastStatusMessage = TEXT("Scenario paused (log flushed)");
}

void ATalonTargetTrackingManager::ToggleScenarioRunning()
{
	if (bScenarioRunning) StopScenario();
	else StartScenario();
}

void ATalonTargetTrackingManager::ResetScenario()
{
	ResolveDependencies();

	// Finalize any active auto-recorded run so every test run yields a clean exported dataset
	if (bLoggingActive)
	{
		LogScenarioEvent(TEXT("SCENARIO_RESET"), FString::Printf(TEXT("samples=%d"), LoggedSamples.Num()));
		StopLogging();
	}

	bScenarioRunning = false;
	ScenarioSimTimeSec = 0.0;
	LogAccumSec = 0.0;
	ActiveLockTimerSec = 0.0;
	bCurrentLockCounted = false;
	CompletedLockCount = 0;
	SafetySeparationCount = 0;
	AutoReengageCount = 0;
	OutOfFrameAirborneSec = 0.0;
	bEventStateInitialized = false;
	ClearFlightTrails();

	if (FlightBridge && !FlightBridge->IsBridgeConnected())
	{
		FlightBridge->ResetToStandbyPose();
	}

	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->StopMovement();
		RealignRivalToMainAircraft(true);
	}

	LatestSample = ComputeGroundTruthSampleNow();
	UpdateReticleAndPanel();
	LastStatusMessage = FString::Printf(TEXT("Ready: %s"), *LatestSample.RoutePresetName);
}

void ATalonTargetTrackingManager::StartRival()
{
	ResolveDependencies();
	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->StartMovement();
		LogScenarioEvent(TEXT("RIVAL_STARTED"), FString::Printf(TEXT("speed=%.1fm/s"), Move->CruiseSpeedMps));
		LastStatusMessage = TEXT("Rival flying");
	}
}

void ATalonTargetTrackingManager::StopRival()
{
	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->StopMovement();
		LogScenarioEvent(TEXT("RIVAL_PAUSED"), FString::Printf(TEXT("t=%.2fs"), ScenarioSimTimeSec));
		LastStatusMessage = TEXT("Rival paused");
	}
}

void ATalonTargetTrackingManager::ResetRivalToStart()
{
	ResolveDependencies();
	ActiveLockTimerSec = 0.0;
	bCurrentLockCounted = false;
	bEventStateInitialized = false;

	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		const bool bWasMoving = Move->IsMoving();
		RealignRivalToMainAircraft(true);
		if (bWasMoving && bScenarioRunning)
		{
			Move->StartMovement();
		}
		else
		{
			Move->StopMovement();
		}
		LogScenarioEvent(TEXT("RIVAL_RESET"), FString::Printf(TEXT("preset=%s"), *Move->GetRoutePresetDisplayName()));
		LatestSample = ComputeGroundTruthSampleNow();
		UpdateReticleAndPanel();
		LastStatusMessage = TEXT("Rival re-anchored to main aircraft");
	}
}

void ATalonTargetTrackingManager::SetRivalSpeedMps(float NewSpeedMps)
{
	ResolveDependencies();
	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->SetCruiseSpeedMps(NewSpeedMps);
		LastStatusMessage = FString::Printf(TEXT("Rival speed: %.1f m/s (%.0f km/h)"),
			Move->CruiseSpeedMps, Move->CruiseSpeedMps * 3.6f);
	}
}

void ATalonTargetTrackingManager::SetRivalAltitudeOffsetM(float NewOffsetM)
{
	ResolveDependencies();
	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->SetAltitudeOffsetM(NewOffsetM);
		LatestSample = ComputeGroundTruthSampleNow();
		UpdateReticleAndPanel();
		LastStatusMessage = FString::Printf(TEXT("Rival alt offset: %+.0f m"), Move->AltitudeOffsetM);
	}
}

void ATalonTargetTrackingManager::SetRivalRoutePreset(ETalonTargetRoutePreset NewPreset)
{
	ResolveDependencies();

	const bool bWasRunning = bScenarioRunning;
	if (bLoggingActive && LoggedSamples.Num() > 0)
	{
		LogScenarioEvent(TEXT("PRESET_CHANGED"), UTalonTargetMovementComponent::RoutePresetToString(NewPreset));
		StopLogging();
	}

	ScenarioSimTimeSec = 0.0;
	LogAccumSec = 0.0;
	ActiveLockTimerSec = 0.0;
	bCurrentLockCounted = false;
	CompletedLockCount = 0;
	SafetySeparationCount = 0;
	AutoReengageCount = 0;
	OutOfFrameAirborneSec = 0.0;
	bEventStateInitialized = false;
	ClearFlightTrails();

	if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		Move->RoutePreset = NewPreset;
		RealignRivalToMainAircraft(true);

		if (bWasRunning)
		{
			Move->StartMovement();
			if (bAutoRecordPerRun && !bLoggingActive)
			{
				StartLogging();
			}
			LatestSample = ComputeGroundTruthSampleNow();
			LogScenarioEvent(TEXT("SCENARIO_STARTED"), FString::Printf(TEXT("preset=%s"), *LatestSample.RoutePresetName));
			if (bLoggingActive && LoggedSamples.Num() == 0)
			{
				RecordSampleInternal(LatestSample, bSaveSynchronizedFrames);
			}
			EvaluateScenarioEvents(LatestSample);
		}
		else
		{
			Move->StopMovement();
			LatestSample = ComputeGroundTruthSampleNow();
		}

		UpdateReticleAndPanel();
		LastStatusMessage = FString::Printf(TEXT("Scenario: %s"), *Move->GetRoutePresetDisplayName());
	}
}

void ATalonTargetTrackingManager::SetSaveSynchronizedFrames(bool bEnable)
{
	bSaveSynchronizedFrames = bEnable;
	LastStatusMessage = bEnable ? TEXT("Synced frames: ON") : TEXT("Synced frames: OFF (manual 4K)");
}

void ATalonTargetTrackingManager::EnsureAirToAirCamera()
{
	if (AirToAirCameraActor.IsValid())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACameraActor* Cam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	if (Cam)
	{
		Cam->SetActorHiddenInGame(true);
		if (UCameraComponent* CC = Cam->GetCameraComponent())
		{
			CC->SetFieldOfView(60.0f);
			CC->bConstrainAspectRatio = false;
		}
		AirToAirCameraActor = Cam;
		bAirToAirCamInitialized = false;
	}
}

void ATalonTargetTrackingManager::UpdateAirToAirCamera(float DeltaSeconds, bool bSnapImmediate)
{
	if (!AirToAirCameraActor.IsValid() || !MainAircraft || !RivalAircraft)
	{
		return;
	}

	const FVector MainLoc = MainAircraft->GetActorLocation();
	const FVector RivalLoc = RivalAircraft->GetActorLocation();
	const FVector MidPt = (MainLoc + RivalLoc) * 0.5;

	FVector Sep = RivalLoc - MainLoc;
	const double SepLen = Sep.Size();
	FVector SepDir = (SepLen > 50.0) ? (Sep / SepLen) : MainAircraft->GetActorForwardVector();

	// Elevated lateral-rear perspective framing BOTH Talon-1400 aircraft cleanly in one shot
	FVector SideDir(-SepDir.Y, SepDir.X, 0.0);
	if (!SideDir.Normalize())
	{
		SideDir = FVector(0.0, 1.0, 0.0);
	}
	const double CamDistCm = FMath::Clamp(SepLen * 0.95 + 520.0, 680.0, 4800.0);
	FVector DesiredLoc = MidPt + SideDir * (CamDistCm * 0.85) - SepDir * (CamDistCm * 0.42) + FVector(0.0, 0.0, CamDistCm * 0.36);
	DesiredLoc.Z = FMath::Max(DesiredLoc.Z, 260.0);

	const FQuat DesiredRot = (MidPt - DesiredLoc).GetSafeNormal().ToOrientationQuat();

	if (bSnapImmediate || !bAirToAirCamInitialized)
	{
		SmoothedAirToAirLoc = DesiredLoc;
		SmoothedAirToAirRot = DesiredRot;
		bAirToAirCamInitialized = true;
	}
	else
	{
		const float Alpha = 1.0f - FMath::Exp(-5.5f * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f));
		SmoothedAirToAirLoc = FMath::Lerp(SmoothedAirToAirLoc, DesiredLoc, static_cast<double>(Alpha));
		SmoothedAirToAirRot = FQuat::Slerp(SmoothedAirToAirRot, DesiredRot, Alpha).GetNormalized();
	}

	AirToAirCameraActor->SetActorLocationAndRotation(
		SmoothedAirToAirLoc,
		SmoothedAirToAirRot.Rotator(),
		false,
		nullptr,
		bSnapImmediate ? ETeleportType::TeleportPhysics : ETeleportType::None);
}

void ATalonTargetTrackingManager::SetCameraMode(ETalonTrackingCameraMode NewMode)
{
	ResolveDependencies();
	UWorld* World = GetWorld();
	APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	UTalonControlsComponent* Controls = MainControlsComp.Get();
	const ETalonTrackingCameraMode PrevMode = ActiveCameraMode;
	ActiveCameraMode = NewMode;

	if (PC)
	{
		if (NewMode == ETalonTrackingCameraMode::NoseIMX477)
		{
			if (PrevMode == ETalonTrackingCameraMode::ChaseCam && Controls && !Controls->IsNoseCameraActive())
			{
				Controls->ToggleCameraView();
			}
			else
			{
				if (Controls) Controls->CancelCameraTransition();
				if (NosePlayerCameraActor)
				{
					PC->SetViewTargetWithBlend(NosePlayerCameraActor, 0.32f, VTBlend_Cubic);
				}
			}
		}
		else if (NewMode == ETalonTrackingCameraMode::ChaseCam)
		{
			if (PrevMode == ETalonTrackingCameraMode::NoseIMX477 && Controls && Controls->IsNoseCameraActive())
			{
				Controls->ToggleCameraView();
			}
			else
			{
				if (Controls) Controls->CancelCameraTransition();
				if (AActor* Chase = ChaseCameraActor.Get())
				{
					PC->SetViewTargetWithBlend(Chase, 0.32f, VTBlend_Cubic);
				}
			}
		}
		else // ETalonTrackingCameraMode::AirToAirCam
		{
			EnsureAirToAirCamera();
			UpdateAirToAirCamera(0.0f, true);
			if (Controls) Controls->CancelCameraTransition();
			if (ACameraActor* A2A = AirToAirCameraActor.Get())
			{
				PC->SetViewTargetWithBlend(A2A, 0.40f, VTBlend_Cubic);
			}
		}
	}

	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::ToggleCameraView()
{
	switch (ActiveCameraMode)
	{
	case ETalonTrackingCameraMode::NoseIMX477:  SetCameraMode(ETalonTrackingCameraMode::ChaseCam);    break;
	case ETalonTrackingCameraMode::ChaseCam:    SetCameraMode(ETalonTrackingCameraMode::AirToAirCam); break;
	case ETalonTrackingCameraMode::AirToAirCam: SetCameraMode(ETalonTrackingCameraMode::NoseIMX477);  break;
	default:                                    SetCameraMode(ETalonTrackingCameraMode::NoseIMX477);  break;
	}
}

void ATalonTargetTrackingManager::ToggleFlightTrails()
{
	bShowFlightTrails = !bShowFlightTrails;
	LastStatusMessage = bShowFlightTrails ? TEXT("3D Flight Trails: ON (external cams)") : TEXT("3D Flight Trails: OFF");
}

void ATalonTargetTrackingManager::ToggleAutoReengage()
{
	bAutoReengageAirborne = !bAutoReengageAirborne;
	LastStatusMessage = bAutoReengageAirborne ? TEXT("Auto Re-engage: ON") : TEXT("Auto Re-engage: OFF");
}

void ATalonTargetTrackingManager::ClearFlightTrails()
{
	MainTrailPtsCm.Reset();
	RivalTrailPtsCm.Reset();
	TrailSampleAccumSec = 0.0;
}

void ATalonTargetTrackingManager::UpdateAndDrawFlightTrails(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	if (bScenarioRunning && MainAircraft && RivalAircraft)
	{
		TrailSampleAccumSec += static_cast<double>(DeltaSeconds);
		if (TrailSampleAccumSec >= 0.12)
		{
			TrailSampleAccumSec = 0.0;
			constexpr int32 MaxPts = 160;
			MainTrailPtsCm.Add(MainAircraft->GetActorLocation());
			RivalTrailPtsCm.Add(RivalAircraft->GetActorLocation());
			if (MainTrailPtsCm.Num() > MaxPts) MainTrailPtsCm.RemoveAt(0);
			if (RivalTrailPtsCm.Num() > MaxPts) RivalTrailPtsCm.RemoveAt(0);
		}
	}

	// Render crisp 3D trails ONLY in external views so IMX477 nose feed & 4K raw frames remain 100% pure!
	if (!bShowFlightTrails || IsNoseCameraActive())
	{
		return;
	}

	const FColor MainCol(82, 196, 255, 220);
	const FColor RivalCol(255, 78, 82, 235);
	for (int32 i = 1; i < MainTrailPtsCm.Num(); ++i)
	{
		if (FVector::DistSquared(MainTrailPtsCm[i - 1], MainTrailPtsCm[i]) < 2.5e7) // skip teleport jumps
		{
			DrawDebugLine(World, MainTrailPtsCm[i - 1], MainTrailPtsCm[i], MainCol, false, -1.0f, 0, 5.0f);
		}
	}
	for (int32 i = 1; i < RivalTrailPtsCm.Num(); ++i)
	{
		if (FVector::DistSquared(RivalTrailPtsCm[i - 1], RivalTrailPtsCm[i]) < 2.5e7)
		{
			DrawDebugLine(World, RivalTrailPtsCm[i - 1], RivalTrailPtsCm[i], RivalCol, false, -1.0f, 0, 6.0f);
		}
	}
}

void ATalonTargetTrackingManager::EnsureTargetUdpSocket()
{
	if (!bEnableTargetStateUdpOut || TargetUdpSocket)
	{
		return;
	}
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SS)
	{
		return;
	}
	TargetUdpSocket = SS->CreateSocket(NAME_DGram, TEXT("TalonTargetStateUdp"), false);
	if (TargetUdpSocket)
	{
		TargetUdpSocket->SetNonBlocking(true);
		TargetUdpAddr = SS->CreateInternetAddr();
		bool bValidIp = false;
		TargetUdpAddr->SetIp(*TargetStateUdpIp, bValidIp);
		TargetUdpAddr->SetPort(TargetStateUdpPort);
	}
}

void ATalonTargetTrackingManager::CloseTargetUdpSocket()
{
	if (TargetUdpSocket)
	{
		TargetUdpSocket->Close();
		if (ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			SS->DestroySocket(TargetUdpSocket);
		}
		TargetUdpSocket = nullptr;
	}
	TargetUdpAddr.Reset();
}

void ATalonTargetTrackingManager::SendTargetStateUdp(const FTalonTargetGroundTruthSample& S)
{
	if (!bEnableTargetStateUdpOut)
	{
		return;
	}
	if (!TargetUdpSocket)
	{
		EnsureTargetUdpSocket();
	}
	if (!TargetUdpSocket || !TargetUdpAddr.IsValid())
	{
		return;
	}

	const FString Payload = FString::Printf(
		TEXT("{\"t\":%.3f,\"target_state_source\":\"ground_truth_oracle\",\"running\":%s,\"preset\":\"%s\",\"target_n\":%.3f,\"target_e\":%.3f,\"target_alt\":%.3f,\"target_vn\":%.3f,\"target_ve\":%.3f,\"target_vu\":%.3f,\"target_spd\":%.2f,\"dist_3d\":%.2f,\"in_fov\":%s,\"in_av\":%s,\"bbox_max_pct\":%.2f,\"lock_sec\":%.2f,\"locked\":%s}"),
		S.SimTimeSec,
		S.bScenarioRunning ? TEXT("true") : TEXT("false"),
		*EscapeTalonJson(S.RoutePresetName),
		S.TargetPosNedM.X, S.TargetPosNedM.Y, S.TargetPosNedM.Z,
		S.TargetVelMps.X, S.TargetVelMps.Y, S.TargetVelMps.Z,
		S.TargetSpeedMps, S.Distance3DM,
		S.bInFov ? TEXT("true") : TEXT("false"),
		S.bInHitZoneAV ? TEXT("true") : TEXT("false"),
		S.BBoxMaxPct, S.ContinuousLockSec,
		S.bLockAchieved ? TEXT("true") : TEXT("false"));

	FTCHARToUTF8 Utf8(*Payload);
	int32 BytesSent = 0;
	TargetUdpSocket->SendTo(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), BytesSent, *TargetUdpAddr);
}

void ATalonTargetTrackingManager::ToggleDebugPanel()
{
	bShowDebugPanel = !bShowDebugPanel;
	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::ToggleHudVisibility()
{
	bShowHud = !bShowHud;
	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::ToggleToolsDrawer()
{
	bShowToolsDrawer = !bShowToolsDrawer;
	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::ToggleViewportReticle()
{
	bShowViewportReticle = !bShowViewportReticle;
	UpdateReticleAndPanel();
}

void ATalonTargetTrackingManager::SetShowViewportReticle(bool bShow)
{
	bShowViewportReticle = bShow;
	UpdateReticleAndPanel();
}

bool ATalonTargetTrackingManager::ProjectLiveRivalToViewportUv(
	FVector2D& OutCenterUv,
	FVector2D& OutMinUv,
	FVector2D& OutMaxUv) const
{
	if (!RivalAircraft)
	{
		return false;
	}
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return false;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC)
	{
		return false;
	}
	int32 VpSizeX = 0, VpSizeY = 0;
	PC->GetViewportSize(VpSizeX, VpSizeY);
	if (VpSizeX <= 16 || VpSizeY <= 16)
	{
		return false;
	}

	auto ProjectOne = [&](const FVector& WorldPt, FVector2D& OutDistUv) -> bool
	{
		FVector2D ScreenPos;
		if (!PC->ProjectWorldLocationToScreen(WorldPt, ScreenPos, true))
		{
			return false;
		}
		const FVector2D UndistUv(
			ScreenPos.X / static_cast<double>(VpSizeX),
			ScreenPos.Y / static_cast<double>(VpSizeY));
		OutDistUv = InvertShaderDistortionUv(UndistUv, SensorAspectRatio, DistEnable, DistScale, DistK1, DistK2);
		return true;
	};

	const FTransform RivalTx = RivalAircraft->GetActorTransform();
	const bool bCenterOk = ProjectOne(RivalTx.GetLocation(), OutCenterUv);

	const FVector LocalMin(-43.0, -65.5, -12.0);
	const FVector LocalMax( 43.0,  65.5,  14.0);
	double MinU = DBL_MAX, MinV = DBL_MAX;
	double MaxU = -DBL_MAX, MaxV = -DBL_MAX;
	int32 Hits = 0;

	for (int32 ix = 0; ix < 2; ++ix)
	{
		for (int32 iy = 0; iy < 2; ++iy)
		{
			for (int32 iz = 0; iz < 2; ++iz)
			{
				const FVector LocalCorner(
					ix ? LocalMax.X : LocalMin.X,
					iy ? LocalMax.Y : LocalMin.Y,
					iz ? LocalMax.Z : LocalMin.Z);
				FVector2D CornerUv;
				if (ProjectOne(RivalTx.TransformPosition(LocalCorner), CornerUv))
				{
					++Hits;
					MinU = FMath::Min(MinU, CornerUv.X);
					MinV = FMath::Min(MinV, CornerUv.Y);
					MaxU = FMath::Max(MaxU, CornerUv.X);
					MaxV = FMath::Max(MaxV, CornerUv.Y);
				}
			}
		}
	}

	if (Hits <= 0)
	{
		return false;
	}
	if (!bCenterOk)
	{
		OutCenterUv = FVector2D((MinU + MaxU) * 0.5, (MinV + MaxV) * 0.5);
	}
	OutMinUv = FVector2D(FMath::Clamp(MinU, 0.0, 1.0), FMath::Clamp(MinV, 0.0, 1.0));
	OutMaxUv = FVector2D(FMath::Clamp(MaxU, 0.0, 1.0), FMath::Clamp(MaxV, 0.0, 1.0));
	return (MaxU >= 0.0 && MinU <= 1.0 && MaxV >= 0.0 && MinV <= 1.0);
}

bool ATalonTargetTrackingManager::IsRivalMoving() const
{
	return RivalMovementComp.IsValid() ? RivalMovementComp->IsMoving() : false;
}

bool ATalonTargetTrackingManager::IsJsbsimConnected() const
{
	return FlightBridge ? FlightBridge->IsBridgeConnected() : false;
}

bool ATalonTargetTrackingManager::IsNoseCameraActive() const
{
	return ActiveCameraMode == ETalonTrackingCameraMode::NoseIMX477;
}

float ATalonTargetTrackingManager::GetRivalSpeedMps() const
{
	return RivalMovementComp.IsValid() ? RivalMovementComp->CruiseSpeedMps : 16.0f;
}

float ATalonTargetTrackingManager::GetRivalAltitudeOffsetM() const
{
	return RivalMovementComp.IsValid() ? RivalMovementComp->AltitudeOffsetM : 0.0f;
}

ETalonTargetRoutePreset ATalonTargetTrackingManager::GetRivalRoutePreset() const
{
	return RivalMovementComp.IsValid() ? RivalMovementComp->RoutePreset : ETalonTargetRoutePreset::CloseFollow;
}

int32 ATalonTargetTrackingManager::GetRivalWaypointIndex() const
{
	return RivalMovementComp.IsValid() ? RivalMovementComp->GetCurrentWaypointIndex() : 0;
}

int32 ATalonTargetTrackingManager::GetRivalWaypointCount() const
{
	return RivalMovementComp.IsValid() ? RivalMovementComp->GetWaypointCount() : 0;
}

bool ATalonTargetTrackingManager::GetCameraOpticalTransform(FTransform& OutTransform, double& OutPrewarpHFovDeg) const
{
	OutPrewarpHFovDeg = static_cast<double>(PrewarpHFovDeg);

	if (const USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		OutTransform = Cap->GetComponentTransform();
		if (Cap->FOVAngle > 5.0f && Cap->FOVAngle < 175.0f)
		{
			OutPrewarpHFovDeg = static_cast<double>(Cap->FOVAngle);
		}
		return true;
	}

	if (NosePlayerCameraActor)
	{
		if (UCameraComponent* Cam = NosePlayerCameraActor->FindComponentByClass<UCameraComponent>())
		{
			FMinimalViewInfo View;
			Cam->GetCameraView(0.0f, View);
			OutTransform = FTransform(View.Rotation, View.Location, FVector::OneVector);
			if (View.FOV > 5.0f && View.FOV < 175.0f)
			{
				OutPrewarpHFovDeg = static_cast<double>(View.FOV);
			}
			return true;
		}
	}

	if (MainAircraft)
	{
		const FTransform MountLocal(FRotator(-10.0, 0.0, 0.0), FVector(42.826, 0.0, 0.0));
		OutTransform = MountLocal * MainAircraft->GetActorTransform();
		return true;
	}

	return false;
}

FVector2D ATalonTargetTrackingManager::InvertShaderDistortionUv(
	const FVector2D& UndistUv,
	double DistortionAspect,
	double InDistEnable,
	double InDistScale,
	double InDistK1,
	double InDistK2)
{
	const double EffEnable = FMath::Clamp(InDistEnable, 0.0, 1.0);
	if (EffEnable <= 1e-4)
	{
		return UndistUv;
	}

	const double SafeDistAspect = FMath::Max(0.1, DistortionAspect);
	const double Wx = (UndistUv.X - 0.5) * 2.0;
	const double Wy = (UndistUv.Y - 0.5) * 2.0;

	const double A0 = (1.0 - EffEnable) + EffEnable * InDistScale;
	const double A1 = EffEnable * InDistK1;
	const double A2 = EffEnable * InDistK2;

	const double IsoWx = Wx;
	const double IsoWy = Wy / SafeDistAspect;
	const double Rw = FMath::Sqrt(IsoWx * IsoWx + IsoWy * IsoWy);
	const double R = SolveInverseRadialRadius(Rw, A0, A1, A2);
	const double R2 = R * R;
	const double Factor = FMath::Max(1e-4, A0 + A1 * R2 + A2 * R2 * R2);

	const double Px = Wx / Factor;
	const double Py = Wy / Factor;
	return FVector2D(Px * 0.5 + 0.5, Py * 0.5 + 0.5);
}

void ATalonTargetTrackingManager::ProjectWorldPoint(
	const FVector& WorldPointCm,
	const FTransform& CamWorldTransform,
	double InPrewarpHFovDeg,
	double RenderAspect,
	double DistortionAspect,
	double InDistEnable,
	double InDistScale,
	double InDistK1,
	double InDistK2,
	FVector& OutCamRelM,
	FVector2D& OutUndistUv,
	FVector2D& OutDistUv,
	bool& bOutInFront)
{
	const FVector LocalCm = CamWorldTransform.InverseTransformPosition(WorldPointCm);
	OutCamRelM = LocalCm * 0.01;
	bOutInFront = LocalCm.X > 1.0;

	if (!bOutInFront)
	{
		OutUndistUv = FVector2D(-1.0, -1.0);
		OutDistUv = FVector2D(-1.0, -1.0);
		return;
	}

	const double SafeRenderAspect = FMath::Max(0.1, RenderAspect);
	const double TanHalfH = FMath::Tan(FMath::DegreesToRadians(InPrewarpHFovDeg * 0.5));
	const double TanHalfV = TanHalfH / SafeRenderAspect;

	const double Wx = (LocalCm.Y / LocalCm.X) / TanHalfH;
	const double Wy = (-LocalCm.Z / LocalCm.X) / TanHalfV;

	OutUndistUv = FVector2D(Wx * 0.5 + 0.5, Wy * 0.5 + 0.5);
	OutDistUv = InvertShaderDistortionUv(OutUndistUv, DistortionAspect, InDistEnable, InDistScale, InDistK1, InDistK2);
}

void ATalonTargetTrackingManager::UpdateLockOnState(float DeltaSeconds, FTalonTargetGroundTruthSample& Sample)
{
	if (Sample.bLockConditionMet)
	{
		if (DeltaSeconds > 0.0f && (bScenarioRunning || IsRivalMoving()))
		{
			ActiveLockTimerSec += static_cast<double>(DeltaSeconds);
		}
		if (ActiveLockTimerSec >= RequiredLockDurationSec && !bCurrentLockCounted)
		{
			bCurrentLockCounted = true;
			++CompletedLockCount;
			LogScenarioEvent(TEXT("LOCK_ACHIEVED"), FString::Printf(TEXT("lock_num=%d duration=%.2fs dist=%.1fm"),
				CompletedLockCount, ActiveLockTimerSec, Sample.Distance3DM));
			LastStatusMessage = FString::Printf(TEXT("GT ORACLE LOCK (#%d, %.1fs)"), CompletedLockCount, ActiveLockTimerSec);
		}
	}
	else
	{
		ActiveLockTimerSec = 0.0;
		bCurrentLockCounted = false;
	}

	Sample.ContinuousLockSec = static_cast<float>(ActiveLockTimerSec);
	Sample.RequiredLockSec = RequiredLockDurationSec;
	Sample.bLockAchieved = (ActiveLockTimerSec >= RequiredLockDurationSec);
}

FTalonTargetGroundTruthSample ATalonTargetTrackingManager::ComputeGroundTruthSampleNow()
{
	ResolveDependencies();
	RefreshDistortionParameters();

	FTalonTargetGroundTruthSample S;
	S.FrameId = NextFrameId;
	S.WorldTimeSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	// Canonical monotonic simulation clock shared identically across HUD, overlay, CSV, JSON, and events
	S.SimTimeSec = ScenarioSimTimeSec;
	S.WallTimeUnix = FDateTime::UtcNow().ToUnixTimestampDecimal();
	S.bScenarioRunning = bScenarioRunning;
	S.bJsbsimConnected = IsJsbsimConnected();

	FVector MainPosM;
	float MainHdgDeg = 0.0f;
	GetMainAircraftKinematicState(MainPosM, MainHdgDeg, S.MainSpeedMps, S.MainVelMps);

	if (const UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		S.RoutePresetName = Move->GetRoutePresetDisplayName();
		S.bAirborneCorridorMode = Move->IsAirborneCorridorMode();
		S.bSafetySeparationActive = Move->IsSafetySeparationActive();
		S.TargetVelMps = Move->IsMoving() ? Move->GetVelocityMetersPerSec() : FVector::ZeroVector;
		S.TargetSpeedMps = Move->IsMoving() ? Move->GetCurrentSpeedMps() : 0.0f;
		S.TargetWaypointIndex = Move->GetCurrentWaypointIndex();
	}

	if (MainAircraft)
	{
		S.MainPosUeCm = MainAircraft->GetActorLocation();
		S.MainPosNedM = (S.MainPosUeCm - OriginWorldCm) * 0.01;
		S.MainRotDeg = MainAircraft->GetActorRotation();
	}

	if (RivalAircraft)
	{
		S.TargetPosUeCm = RivalAircraft->GetActorLocation();
		S.TargetPosNedM = (S.TargetPosUeCm - OriginWorldCm) * 0.01;
		S.TargetRotDeg = RivalAircraft->GetActorRotation();
	}

	S.RelativePosNedM = S.TargetPosNedM - S.MainPosNedM;
	S.Distance3DM = static_cast<float>(S.RelativePosNedM.Size());
	S.HorizontalDistanceM = static_cast<float>(FVector2D(S.RelativePosNedM.X, S.RelativePosNedM.Y).Size());
	S.VerticalDistanceM = static_cast<float>(S.RelativePosNedM.Z);

	FTransform CamTransform;
	double ActivePrewarpHFov = static_cast<double>(PrewarpHFovDeg);
	if (RivalAircraft && GetCameraOpticalTransform(CamTransform, ActivePrewarpHFov))
	{
		const double NativeW = static_cast<double>(FMath::Max(1, NativeImageWidth));
		const double NativeH = static_cast<double>(FMath::Max(1, NativeImageHeight));
		const double NativeAspect = NativeW / NativeH;
		const double StreamW = StreamRenderTarget ? static_cast<double>(StreamRenderTarget->SizeX) : 1280.0;
		const double StreamH = StreamRenderTarget ? static_cast<double>(StreamRenderTarget->SizeY) : 960.0;

		ProjectWorldPoint(
			S.TargetPosUeCm,
			CamTransform,
			ActivePrewarpHFov,
			NativeAspect,
			SensorAspectRatio,
			DistEnable, DistScale, DistK1, DistK2,
			S.CameraRelPosM,
			S.UndistortedUv,
			S.DistortedUv,
			S.bInFrontOfCamera);

		S.AzimuthDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(S.CameraRelPosM.Y, S.CameraRelPosM.X)));
		const double CamHoriz = FMath::Sqrt(S.CameraRelPosM.X * S.CameraRelPosM.X + S.CameraRelPosM.Y * S.CameraRelPosM.Y);
		S.ElevationDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(S.CameraRelPosM.Z, FMath::Max(1e-6, CamHoriz))));
		const double CamDist = FMath::Max(1e-6, S.CameraRelPosM.Size());
		S.OffAxisAngleDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(S.CameraRelPosM.X / CamDist, -1.0, 1.0))));

		if (S.bInFrontOfCamera)
		{
			S.PixelUndistorted4K = FVector2D(S.UndistortedUv.X * NativeW, S.UndistortedUv.Y * NativeH);
			S.PixelDistorted4K = FVector2D(S.DistortedUv.X * NativeW, S.DistortedUv.Y * NativeH);
			S.PixelDistortedStream = FVector2D(S.DistortedUv.X * StreamW, S.DistortedUv.Y * StreamH);
			S.bInFov = (S.DistortedUv.X >= 0.0 && S.DistortedUv.X <= 1.0 && S.DistortedUv.Y >= 0.0 && S.DistortedUv.Y <= 1.0);
			S.bInHitZoneAV = (S.DistortedUv.X >= 0.25 && S.DistortedUv.X <= 0.75 && S.DistortedUv.Y >= 0.10 && S.DistortedUv.Y <= 0.90);
			S.CenteringErrorU = static_cast<float>(S.DistortedUv.X - 0.5);
			S.CenteringErrorV = static_cast<float>(S.DistortedUv.Y - 0.5);
		}

		// Project 8 oriented airframe bounding-box corners (Talon 1400: 86 cm L x 131 cm span x 26 cm H)
		const FTransform RivalTx = RivalAircraft->GetActorTransform();
		const FVector LocalMin(-43.0, -65.5, -12.0);
		const FVector LocalMax( 43.0,  65.5,  14.0);

		double MinU = DBL_MAX, MinV = DBL_MAX;
		double MaxU = -DBL_MAX, MaxV = -DBL_MAX;
		int32 FrontCorners = 0;

		UWorld* World = GetWorld();
		APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
		int32 VpSizeX = 0, VpSizeY = 0;
		if (PC)
		{
			PC->GetViewportSize(VpSizeX, VpSizeY);
		}
		const bool bCanProjectLiveVp = (PC != nullptr && VpSizeX > 16 && VpSizeY > 16);

		auto ProjectPointToLiveViewportDistortedUv = [&](const FVector& WorldPt, FVector2D& OutVpDistUv) -> bool
		{
			if (!bCanProjectLiveVp) return false;
			FVector2D ScreenPos;
			if (!PC->ProjectWorldLocationToScreen(WorldPt, ScreenPos, true))
			{
				return false;
			}
			const FVector2D UndistVpUv(
				ScreenPos.X / static_cast<double>(VpSizeX),
				ScreenPos.Y / static_cast<double>(VpSizeY));
			OutVpDistUv = InvertShaderDistortionUv(UndistVpUv, SensorAspectRatio, DistEnable, DistScale, DistK1, DistK2);
			return true;
		};

		S.bViewportProjected = ProjectPointToLiveViewportDistortedUv(S.TargetPosUeCm, S.ViewportDistortedUv);

		double VpMinU = DBL_MAX, VpMinV = DBL_MAX;
		double VpMaxU = -DBL_MAX, VpMaxV = -DBL_MAX;
		int32 VpCornerHits = 0;

		for (int32 ix = 0; ix < 2; ++ix)
		{
			for (int32 iy = 0; iy < 2; ++iy)
			{
				for (int32 iz = 0; iz < 2; ++iz)
				{
					const FVector LocalCorner(
						ix ? LocalMax.X : LocalMin.X,
						iy ? LocalMax.Y : LocalMin.Y,
						iz ? LocalMax.Z : LocalMin.Z);
					const FVector WorldCorner = RivalTx.TransformPosition(LocalCorner);

					FVector CRel;
					FVector2D CUndist, CDist;
					bool bCFront = false;
					ProjectWorldPoint(
						WorldCorner, CamTransform, ActivePrewarpHFov, NativeAspect, SensorAspectRatio,
						DistEnable, DistScale, DistK1, DistK2, CRel, CUndist, CDist, bCFront);
					if (bCFront)
					{
						++FrontCorners;
						MinU = FMath::Min(MinU, CDist.X * NativeW);
						MinV = FMath::Min(MinV, CDist.Y * NativeH);
						MaxU = FMath::Max(MaxU, CDist.X * NativeW);
						MaxV = FMath::Max(MaxV, CDist.Y * NativeH);
					}

					FVector2D VpCornerDistUv;
					if (ProjectPointToLiveViewportDistortedUv(WorldCorner, VpCornerDistUv))
					{
						++VpCornerHits;
						VpMinU = FMath::Min(VpMinU, VpCornerDistUv.X);
						VpMinV = FMath::Min(VpMinV, VpCornerDistUv.Y);
						VpMaxU = FMath::Max(VpMaxU, VpCornerDistUv.X);
						VpMaxV = FMath::Max(VpMaxV, VpCornerDistUv.Y);
					}
				}
			}
		}

		if (FrontCorners > 0)
		{
			const bool bOverlaps = (MaxU >= 0.0 && MinU <= NativeW && MaxV >= 0.0 && MinV <= NativeH);
			S.bPartiallyInFov = S.bInFov || bOverlaps;
			S.bTargetGeometryFullyVisible = FrontCorners == 8
				&& MinU >= 0.0 && MinV >= 0.0 && MaxU <= NativeW && MaxV <= NativeH;
			if (S.bPartiallyInFov)
			{
				S.BBoxMin4K = FVector2D(FMath::Clamp(MinU, 0.0, NativeW), FMath::Clamp(MinV, 0.0, NativeH));
				S.BBoxMax4K = FVector2D(FMath::Clamp(MaxU, 0.0, NativeW), FMath::Clamp(MaxV, 0.0, NativeH));
				S.BBoxSizePx4K = FVector2D(
					FMath::Max(0.0, S.BBoxMax4K.X - S.BBoxMin4K.X),
					FMath::Max(0.0, S.BBoxMax4K.Y - S.BBoxMin4K.Y));

				S.BBoxWidthPct  = static_cast<float>((S.BBoxSizePx4K.X / NativeW) * 100.0);
				S.BBoxHeightPct = static_cast<float>((S.BBoxSizePx4K.Y / NativeH) * 100.0);
				S.BBoxMaxPct    = FMath::Max(S.BBoxWidthPct, S.BBoxHeightPct);
				S.BBoxAreaPct   = (S.BBoxWidthPct * S.BBoxHeightPct) / 100.0f;
				S.bMeetsSize5Pct = (S.BBoxMaxPct >= 5.0f);
				S.bMeetsSize6Pct = (S.BBoxMaxPct >= 6.0f);

				// The current lock box is the projected ground-truth airframe box (oracle baseline),
				// not an AI detection. Requiring complete visibility makes its coverage explicit:
				// the ground-truth box contains the full projected target, otherwise it cannot qualify.
				const double BoxCenterU = ((MinU + MaxU) * 0.5) / NativeW;
				const double BoxCenterV = ((MinV + MaxV) * 0.5) / NativeH;
				S.bLockBoxCenterInHitZone = BoxCenterU >= 0.25 && BoxCenterU <= 0.75
					&& BoxCenterV >= 0.10 && BoxCenterV <= 0.90;
				const double TargetCenterPxU = S.DistortedUv.X * NativeW;
				const double TargetCenterPxV = S.DistortedUv.Y * NativeH;
				S.bTargetCenterInsideLockBox = TargetCenterPxU >= MinU && TargetCenterPxU <= MaxU
					&& TargetCenterPxV >= MinV && TargetCenterPxV <= MaxV;
				S.bLockBoxCenterAlignedWithTarget = FMath::Abs(BoxCenterU * NativeW - TargetCenterPxU) <= S.BBoxSizePx4K.X * 0.5
					&& FMath::Abs(BoxCenterV * NativeH - TargetCenterPxV) <= S.BBoxSizePx4K.Y * 0.5;
				S.LockBoxTargetCoveragePct = S.bTargetGeometryFullyVisible ? 100.0f : 0.0f;
			}
		}

		if (VpCornerHits > 0)
		{
			S.ViewportBBoxMinUv = FVector2D(FMath::Clamp(VpMinU, 0.0, 1.0), FMath::Clamp(VpMinV, 0.0, 1.0));
			S.ViewportBBoxMaxUv = FVector2D(FMath::Clamp(VpMaxU, 0.0, 1.0), FMath::Clamp(VpMaxV, 0.0, 1.0));
		}
		else if (S.bPartiallyInFov)
		{
			S.ViewportBBoxMinUv = FVector2D(S.BBoxMin4K.X / NativeW, S.BBoxMin4K.Y / NativeH);
			S.ViewportBBoxMaxUv = FVector2D(S.BBoxMax4K.X / NativeW, S.BBoxMax4K.Y / NativeH);
		}

		// Conservative test threshold follows the 2026 recommendation (>=6%, rule minimum 5%).
		// This is an oracle geometry baseline; autonomous vision lock must later supply its own box.
		S.bLockConditionMet = S.bInHitZoneAV
			&& S.bLockBoxCenterInHitZone
			&& S.bTargetCenterInsideLockBox
			&& S.bLockBoxCenterAlignedWithTarget
			&& S.bTargetGeometryFullyVisible
			&& S.LockBoxTargetCoveragePct >= 90.0f
			&& S.BBoxMaxPct >= LockMinimumSizePct;
	}

	if (!S.bInFrontOfCamera)
	{
		S.VisibilityStatus = TEXT("LOST_BEHIND");
	}
	else if (S.bInHitZoneAV)
	{
		S.VisibilityStatus = TEXT("IN_AV");
	}
	else if (S.bInFov)
	{
		S.VisibilityStatus = TEXT("IN_FOV");
	}
	else if (S.bPartiallyInFov)
	{
		S.VisibilityStatus = TEXT("PARTIAL");
	}
	else
	{
		S.VisibilityStatus = TEXT("OUT_OF_FRAME");
	}

	S.ContinuousLockSec = static_cast<float>(ActiveLockTimerSec);
	S.RequiredLockSec = RequiredLockDurationSec;
	S.bLockAchieved = (ActiveLockTimerSec >= RequiredLockDurationSec);
	return S;
}

bool ATalonTargetTrackingManager::StartLogging(const FString& CustomSessionName)
{
	ResolveDependencies();
	if (bLoggingActive)
	{
		StopLogging();
	}

	const FString BaseDir = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectDir(), OutputBaseDirRelative));
	const FString PresetSlug = MakePresetSlug(GetRivalRoutePreset());
	CurrentSessionId = CustomSessionName.IsEmpty()
		? FString::Printf(TEXT("session_%s_%s"), *PresetSlug, *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")))
		: CustomSessionName;
	CurrentSessionDir = FPaths::Combine(BaseDir, CurrentSessionId);

	IFileManager::Get().MakeDirectory(*CurrentSessionDir, true);
	if (bSaveSynchronizedFrames)
	{
		IFileManager::Get().MakeDirectory(*FPaths::Combine(CurrentSessionDir, TEXT("frames")), true);
	}

	CurrentCsvPath = FPaths::Combine(CurrentSessionDir, TEXT("ground_truth.csv"));
	CurrentJsonPath = FPaths::Combine(CurrentSessionDir, TEXT("ground_truth.json"));

	LoggedSamples.Reset();
	LoggedEvents.Reset();
	CsvLines.Reset();
	CsvLines.Add(GetCsvHeader());
	NextFrameId = 0;
	SavedFrameCount = 0;
	LogAccumSec = 0.0;
	bLoggingActive = true;

	LastStatusMessage = FString::Printf(TEXT("Recording -> %s"), *CurrentSessionId);
	UE_LOG(LogTemp, Log, TEXT("TalonTargetTracking: started logging session '%s' at %s"), *CurrentSessionId, *CurrentSessionDir);
	return true;
}

bool ATalonTargetTrackingManager::StopLogging()
{
	if (!bLoggingActive)
	{
		return false;
	}
	bLoggingActive = false;
	const bool bOk = FlushCsvAndJson();
	LastStatusMessage = bOk
		? FString::Printf(TEXT("Saved %d rows, %d events (%s)"), LoggedSamples.Num(), LoggedEvents.Num(), *CurrentSessionId)
		: TEXT("Failed to write ground truth files");
	UE_LOG(LogTemp, Log, TEXT("TalonTargetTracking: stopped logging (%d samples, %d events, %d frames) -> %s"),
		LoggedSamples.Num(), LoggedEvents.Num(), SavedFrameCount, *CurrentSessionDir);
	return bOk;
}

bool ATalonTargetTrackingManager::CaptureSceneTargetToPng(UTextureRenderTarget2D* TargetRT, const FString& OutputPath)
{
	if (!TargetRT)
	{
		return false;
	}

	FTextureRenderTargetResource* RTResource = TargetRT->GameThread_GetRenderTargetResource();
	if (!RTResource)
	{
		return false;
	}

	// Readback must follow queued SceneCapture work; otherwise CPU readback can see a stale frame.
	FlushRenderingCommands();

	TArray<FColor> Pixels;
	FReadSurfaceDataFlags ReadFlags(RCM_UNorm);
	ReadFlags.SetLinearToGamma(!TargetRT->SRGB && (TargetRT->TargetGamma < 1.1f));
	if (!RTResource->ReadPixels(Pixels, ReadFlags))
	{
		UE_LOG(LogTemp, Warning, TEXT("TalonTargetTracking: ReadPixels failed for %s"), *TargetRT->GetName());
		return false;
	}

	const int32 W = TargetRT->SizeX;
	const int32 H = TargetRT->SizeY;
	if (Pixels.Num() != W * H)
	{
		return false;
	}
	for (FColor& Px : Pixels)
	{
		Px.A = 255;
	}

	IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	TSharedPtr<IImageWrapper> PngWrapper = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
	if (!PngWrapper.IsValid() || !PngWrapper->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), W, H, ERGBFormat::BGRA, 8))
	{
		return false;
	}

	const TArray64<uint8>& PngBytes = PngWrapper->GetCompressed(0);
	if (PngBytes.Num() <= 0)
	{
		return false;
	}

	return FFileHelper::SaveArrayToFile(
		TArrayView<const uint8>(PngBytes.GetData(), static_cast<int32>(PngBytes.Num())),
		*OutputPath);
}

FString ATalonTargetTrackingManager::CaptureFullResRawSnapshot()
{
	ResolveDependencies();
	USceneCaptureComponent2D* Cap = NoseSceneCapture.Get();
	if (!Cap || !FullResRenderTarget)
	{
		LastStatusMessage = TEXT("Missing IMX477 SceneCapture or FullRes RT");
		return FString();
	}

	FString OutDir = CurrentSessionDir;
	if (OutDir.IsEmpty())
	{
		OutDir = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectDir(), OutputBaseDirRelative, TEXT("snapshots")));
		IFileManager::Get().MakeDirectory(*OutDir, true);
	}

	FTalonTargetGroundTruthSample SnapSample = LatestSample;
	if (SnapSample.RoutePresetName.IsEmpty())
	{
		SnapSample = ComputeGroundTruthSampleNow();
	}

	const FString BaseName = FString::Printf(TEXT("imx477_4056x3040_t%.3f_%s"),
		SnapSample.SimTimeSec, *FDateTime::Now().ToString(TEXT("%H%M%S")));
	const FString PngPath = FPaths::Combine(OutDir, BaseName + TEXT(".png"));
	const FString JsonPath = FPaths::Combine(OutDir, BaseName + TEXT(".json"));

	UTextureRenderTarget2D* PrevRT = Cap->TextureTarget;
	Cap->bAlwaysPersistRenderingState = true;
	Cap->PostProcessBlendWeight = 1.0f;
	Cap->PostProcessSettings.bOverride_VignetteIntensity = true;
	Cap->PostProcessSettings.VignetteIntensity = 0.0f;
	Cap->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Cap->PostProcessSettings.AutoExposureMethod = EAutoExposureMethod::AEM_Basic;
	Cap->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
	Cap->PostProcessSettings.AutoExposureMinBrightness = 1.0f;
	Cap->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
	Cap->PostProcessSettings.AutoExposureMaxBrightness = 1.0f;
	Cap->PostProcessSettings.bOverride_AutoExposureBias = true;
	Cap->PostProcessSettings.AutoExposureBias = 1.85f;
	Cap->TextureTarget = FullResRenderTarget;
	Cap->CaptureScene();
	FlushRenderingCommands();
	Cap->CaptureScene();
	FlushRenderingCommands();

	const bool bSaved = CaptureSceneTargetToPng(FullResRenderTarget, PngPath);

	Cap->TextureTarget = PrevRT ? PrevRT : StreamRenderTarget.Get();

	if (bSaved)
	{
		++SavedFrameCount;
		SnapSample.ImageFileName = FPaths::GetCleanFilename(PngPath);
		FFileHelper::SaveStringToFile(FormatSampleJsonObject(SnapSample), *JsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

		// Also emit standard YOLO bounding-box label (.txt: class_id cx cy w h normalized [0..1])
		const FString YoloPath = FPaths::Combine(OutDir, BaseName + TEXT(".txt"));
		FString YoloText;
		if (SnapSample.bPartiallyInFov && SnapSample.BBoxSizePx4K.X > 1.0 && SnapSample.BBoxSizePx4K.Y > 1.0)
		{
			const double W = static_cast<double>(FMath::Max(1, NativeImageWidth));
			const double H = static_cast<double>(FMath::Max(1, NativeImageHeight));
			const double Cx = ((SnapSample.BBoxMin4K.X + SnapSample.BBoxMax4K.X) * 0.5) / W;
			const double Cy = ((SnapSample.BBoxMin4K.Y + SnapSample.BBoxMax4K.Y) * 0.5) / H;
			const double Bw = SnapSample.BBoxSizePx4K.X / W;
			const double Bh = SnapSample.BBoxSizePx4K.Y / H;
			YoloText = FString::Printf(TEXT("0 %.6f %.6f %.6f %.6f\n"),
				FMath::Clamp(Cx, 0.0, 1.0), FMath::Clamp(Cy, 0.0, 1.0),
				FMath::Clamp(Bw, 0.0, 1.0), FMath::Clamp(Bh, 0.0, 1.0));
		}
		FFileHelper::SaveStringToFile(YoloText, *YoloPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

		LogScenarioEvent(TEXT("RAW_FRAME_CAPTURED"), SnapSample.ImageFileName);
		if (bLoggingActive)
		{
			FlushCsvAndJson();
		}
		LastStatusMessage = FString::Printf(TEXT("4K + YOLO saved: %s"), *SnapSample.ImageFileName);
		UE_LOG(LogTemp, Log, TEXT("TalonTargetTracking: captured 4056x3040 raw frame + YOLO -> %s"), *PngPath);
		return PngPath;
	}

	LastStatusMessage = TEXT("4K raw capture failed");
	return FString();
}

void ATalonTargetTrackingManager::RecordSampleInternal(FTalonTargetGroundTruthSample& Sample, bool bCaptureFrame)
{
	Sample.FrameId = ++NextFrameId;

	if (bCaptureFrame && NoseSceneCapture.IsValid() && StreamRenderTarget)
	{
		const FString FramesDir = FPaths::Combine(CurrentSessionDir, TEXT("frames"));
		IFileManager::Get().MakeDirectory(*FramesDir, true);

		USceneCaptureComponent2D* Cap = NoseSceneCapture.Get();
		Cap->TextureTarget = StreamRenderTarget;
		Cap->CaptureScene();
		FlushRenderingCommands();

		const FString RelName = FString::Printf(TEXT("frames/frame_%06d_t%.3f.png"), Sample.FrameId, Sample.SimTimeSec);
		const FString FullImgPath = FPaths::Combine(CurrentSessionDir, RelName);
		if (CaptureSceneTargetToPng(StreamRenderTarget, FullImgPath))
		{
			Sample.ImageFileName = RelName;
			++SavedFrameCount;
		}
	}

	LoggedSamples.Add(Sample);
	CsvLines.Add(FormatSampleCsvRow(Sample));
}

FTalonTargetGroundTruthSample ATalonTargetTrackingManager::StepScenarioDeterministic(float DeltaSeconds, bool bRecordIfLogging, bool bCaptureFrame)
{
	ResolveDependencies();
	if (DeltaSeconds > 0.0f)
	{
		bScenarioRunning = true;
		ScenarioSimTimeSec += static_cast<double>(DeltaSeconds);
		if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
		{
			Move->StepMotion(DeltaSeconds);
			if (MainAircraft)
			{
				const FVector MainPosM = (MainAircraft->GetActorLocation() - OriginWorldCm) * 0.01;
				Move->EnforceSafetySeparation(MainPosM, DeltaSeconds);
			}
		}
	}

	LatestSample = ComputeGroundTruthSampleNow();
	UpdateLockOnState(DeltaSeconds, LatestSample);
	EvaluateScenarioEvents(LatestSample);
	if (bLoggingActive && bRecordIfLogging)
	{
		RecordSampleInternal(LatestSample, bCaptureFrame);
	}
	UpdateReticleAndPanel();
	return LatestSample;
}

void ATalonTargetTrackingManager::FinishPendingShaderCompilation()
{
#if WITH_EDITOR
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
#endif
	FlushRenderingCommands();
}

void ATalonTargetTrackingManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!bInputBound)
	{
		EnsureInputBound();
	}
	if (!UiOverlayRoot.IsValid())
	{
		CreateUiOverlay();
	}

	// Track finite-difference velocity of main aircraft as fallback
	if (MainAircraft && DeltaSeconds > 1e-4f)
	{
		const FVector CurLocCm = MainAircraft->GetActorLocation();
		if (bHasPrevMainPos)
		{
			const FVector InstantVelMps = ((CurLocCm - PrevMainPosUeCm) * 0.01) / static_cast<double>(DeltaSeconds);
			const double Alpha = FMath::Clamp(static_cast<double>(DeltaSeconds) * 8.0, 0.0, 1.0);
			EstimatedMainVelMps = FMath::Lerp(EstimatedMainVelMps, InstantVelMps, Alpha);
		}
		PrevMainPosUeCm = CurLocCm;
		bHasPrevMainPos = true;
	}

	// If main UAV transitions from runway standby to live airborne flight while scenario is running,
	// seamlessly re-anchor the rival onto the airborne corridor ahead of the main aircraft!
	if (bScenarioRunning && FlightBridge && FlightBridge->IsBridgeConnected() && !bAnchoredForAirborneFlight)
	{
		FVector MainPosM;
		float MainHdgDeg = 0.0f;
		float MainSpeedMps = 0.0f;
		FVector MainVelMps;
		GetMainAircraftKinematicState(MainPosM, MainHdgDeg, MainSpeedMps, MainVelMps);
		if (MainSpeedMps >= 8.0f && MainPosM.Z >= 10.0)
		{
			RealignRivalToMainAircraft(true);
			if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
			{
				Move->StartMovement();
			}
			LogScenarioEvent(TEXT("AIRBORNE_ENCOUNTER_ANCHORED"), FString::Printf(TEXT("alt=%.1fm spd=%.1fm/s hdg=%.1fdeg"),
				MainPosM.Z, MainSpeedMps, MainHdgDeg));
			LastStatusMessage = TEXT("Rival aligned to live airborne corridor");
		}
	}

	if (bScenarioRunning)
	{
		ScenarioSimTimeSec += static_cast<double>(DeltaSeconds);
		if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
		{
			if (MainAircraft)
			{
				const FVector MainPosM = (MainAircraft->GetActorLocation() - OriginWorldCm) * 0.01;
				Move->EnforceSafetySeparation(MainPosM, DeltaSeconds);
			}
		}
	}

	LatestSample = ComputeGroundTruthSampleNow();
	UpdateLockOnState(DeltaSeconds, LatestSample);
	if (bScenarioRunning)
	{
		EvaluateScenarioEvents(LatestSample);

		// Auto Re-engage during live airborne turning flights (e.g., orbit / catapult) if rival falls far behind/out-of-frame
		if (bAutoReengageAirborne && LatestSample.bAirborneCorridorMode && LatestSample.bJsbsimConnected)
		{
			if (!LatestSample.bInFov)
			{
				OutOfFrameAirborneSec += static_cast<double>(DeltaSeconds);
			}
			else
			{
				OutOfFrameAirborneSec = 0.0;
			}

			if (LatestSample.Distance3DM > 155.0f || (OutOfFrameAirborneSec > 11.0 && LatestSample.Distance3DM > 75.0f))
			{
				RealignRivalToMainAircraft(true);
				if (UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
				{
					Move->StartMovement();
				}
				OutOfFrameAirborneSec = 0.0;
				++AutoReengageCount;
				LogScenarioEvent(TEXT("AUTO_REENGAGE"), FString::Printf(TEXT("count=%d prev_dist=%.1fm"), AutoReengageCount, LatestSample.Distance3DM));
				LatestSample = ComputeGroundTruthSampleNow();
				LastStatusMessage = TEXT("Auto re-engaged rival ahead of main UAV");
			}
		}
	}

	// Update 3rd Air-to-Air camera, 3D flight trails (external views), and 50 Hz target UDP state broadcast
	if (ActiveCameraMode == ETalonTrackingCameraMode::AirToAirCam)
	{
		UpdateAirToAirCamera(DeltaSeconds, false);
	}
	UpdateAndDrawFlightTrails(DeltaSeconds);

	TargetUdpAccumSec += static_cast<double>(DeltaSeconds);
	if (TargetUdpAccumSec >= 0.02)
	{
		TargetUdpAccumSec = FMath::Fmod(TargetUdpAccumSec, 0.02);
		SendTargetStateUdp(LatestSample);
	}

	if (bLoggingActive && bScenarioRunning)
	{
		LogAccumSec += static_cast<double>(DeltaSeconds);
		const double LogPeriod = 1.0 / static_cast<double>(FMath::Clamp(LogRateHz, 1.0f, 60.0f));
		if (LogAccumSec >= LogPeriod)
		{
			LogAccumSec = FMath::Fmod(LogAccumSec, LogPeriod);
			const int32 SaveStride = FMath::Max(1, FrameSaveEveryNSamples);
			const bool bShouldCapture = bSaveSynchronizedFrames && ((NextFrameId % SaveStride) == 0);
			RecordSampleInternal(LatestSample, bShouldCapture);

			if ((LoggedSamples.Num() % 25) == 0)
			{
				FFileHelper::SaveStringArrayToFile(CsvLines, *CurrentCsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}
		}
	}

	UpdateReticleAndPanel();
}

FString ATalonTargetTrackingManager::GetCsvHeader()
{
	return TEXT(
		"frame_id,sim_time_sec,world_time_sec,wall_time_unix,scenario_running,jsbsim_connected,airborne_mode,route_preset,"
		"main_world_ue_x_cm,main_world_ue_y_cm,main_world_ue_z_cm,main_world_north_m,main_world_east_m,main_world_alt_agl_m,main_roll_deg,main_pitch_deg,main_yaw_deg,main_speed_mps,"
		"target_world_ue_x_cm,target_world_ue_y_cm,target_world_ue_z_cm,target_world_north_m,target_world_east_m,target_world_alt_agl_m,target_roll_deg,target_pitch_deg,target_yaw_deg,target_speed_mps,target_waypoint_idx,"
		"rel_world_north_m,rel_world_east_m,rel_world_up_m,rel_cam_fwd_m,rel_cam_right_m,rel_cam_up_m,distance_3d_m,distance_horiz_m,distance_vert_m,azimuth_deg,elevation_deg,off_axis_deg,"
		"visibility_status,in_front,in_fov,partially_in_fov,uv_x,uv_y,pixel_u_4k,pixel_v_4k,pixel_u_undist_4k,pixel_v_undist_4k,pixel_u_stream,pixel_v_stream,"
		"bbox_xmin_4k,bbox_ymin_4k,bbox_xmax_4k,bbox_ymax_4k,bbox_w_px_4k,bbox_h_px_4k,"
		"in_hit_zone_av,bbox_w_pct,bbox_h_pct,bbox_max_pct,bbox_area_pct,meets_size_5pct,meets_size_6pct,"
		"lock_box_center_in_av,target_center_in_lock_box,lock_box_center_aligned,geometry_fully_visible,lock_box_target_coverage_pct,centering_err_u,centering_err_v,"
		"lock_condition_met,continuous_lock_sec,required_lock_sec,lock_achieved,image_file");
}

FString ATalonTargetTrackingManager::FormatSampleCsvRow(const FTalonTargetGroundTruthSample& S)
{
	return FString::Printf(
		TEXT("%d,%.4f,%.4f,%.4f,%d,%d,%d,%s,")
		TEXT("%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,")
		TEXT("%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%d,")
		TEXT("%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,")
		TEXT("%s,%d,%d,%d,%.6f,%.6f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,")
		TEXT("%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,")
		TEXT("%d,%.3f,%.3f,%.3f,%.4f,%d,%d,%d,%d,%d,%d,%.2f,%.5f,%.5f,%d,%.3f,%.1f,%d,%s"),
		S.FrameId, S.SimTimeSec, S.WorldTimeSec, S.WallTimeUnix,
		S.bScenarioRunning ? 1 : 0, S.bJsbsimConnected ? 1 : 0, S.bAirborneCorridorMode ? 1 : 0, *S.RoutePresetName,
		S.MainPosUeCm.X, S.MainPosUeCm.Y, S.MainPosUeCm.Z, S.MainPosNedM.X, S.MainPosNedM.Y, S.MainPosNedM.Z,
		S.MainRotDeg.Roll, S.MainRotDeg.Pitch, S.MainRotDeg.Yaw, S.MainSpeedMps,
		S.TargetPosUeCm.X, S.TargetPosUeCm.Y, S.TargetPosUeCm.Z, S.TargetPosNedM.X, S.TargetPosNedM.Y, S.TargetPosNedM.Z,
		S.TargetRotDeg.Roll, S.TargetRotDeg.Pitch, S.TargetRotDeg.Yaw, S.TargetSpeedMps, S.TargetWaypointIndex,
		S.RelativePosNedM.X, S.RelativePosNedM.Y, S.RelativePosNedM.Z,
		S.CameraRelPosM.X, S.CameraRelPosM.Y, S.CameraRelPosM.Z,
		S.Distance3DM, S.HorizontalDistanceM, S.VerticalDistanceM, S.AzimuthDeg, S.ElevationDeg, S.OffAxisAngleDeg,
		*S.VisibilityStatus, S.bInFrontOfCamera ? 1 : 0, S.bInFov ? 1 : 0, S.bPartiallyInFov ? 1 : 0,
		S.DistortedUv.X, S.DistortedUv.Y,
		S.PixelDistorted4K.X, S.PixelDistorted4K.Y,
		S.PixelUndistorted4K.X, S.PixelUndistorted4K.Y,
		S.PixelDistortedStream.X, S.PixelDistortedStream.Y,
		S.BBoxMin4K.X, S.BBoxMin4K.Y, S.BBoxMax4K.X, S.BBoxMax4K.Y, S.BBoxSizePx4K.X, S.BBoxSizePx4K.Y,
		S.bInHitZoneAV ? 1 : 0, S.BBoxWidthPct, S.BBoxHeightPct, S.BBoxMaxPct, S.BBoxAreaPct,
		S.bMeetsSize5Pct ? 1 : 0, S.bMeetsSize6Pct ? 1 : 0,
		S.bLockBoxCenterInHitZone ? 1 : 0, S.bTargetCenterInsideLockBox ? 1 : 0,
		S.bLockBoxCenterAlignedWithTarget ? 1 : 0, S.bTargetGeometryFullyVisible ? 1 : 0, S.LockBoxTargetCoveragePct,
		S.CenteringErrorU, S.CenteringErrorV,
		S.bLockConditionMet ? 1 : 0, S.ContinuousLockSec, S.RequiredLockSec, S.bLockAchieved ? 1 : 0,
		*S.ImageFileName);
}

FString ATalonTargetTrackingManager::FormatEventJsonObject(const FTalonScenarioEvent& E)
{
	return FString::Printf(
		TEXT("{\"sim_time_sec\":%.4f,\"world_time_sec\":%.4f,\"frame_id\":%d,\"event\":\"%s\",\"detail\":\"%s\"}"),
		E.SimTimeSec, E.WorldTimeSec, E.FrameId, *EscapeTalonJson(E.EventType), *EscapeTalonJson(E.Detail));
}

FString ATalonTargetTrackingManager::FormatSampleJsonObject(const FTalonTargetGroundTruthSample& S) const
{
	return FString::Printf(
		TEXT("{\"frame_id\":%d,\"sim_time_sec\":%.4f,\"world_time_sec\":%.4f,\"wall_time_unix\":%.4f,\"scenario_running\":%s,\"jsbsim_connected\":%s,\"airborne_mode\":%s,\"route_preset\":\"%s\",")
		TEXT("\"world\":{\"main_uav\":{\"ue_cm\":[%.2f,%.2f,%.2f],\"local_m\":[%.4f,%.4f,%.4f],\"rot_deg\":[%.3f,%.3f,%.3f],\"speed_mps\":%.3f},")
		TEXT("\"target_uav\":{\"ue_cm\":[%.2f,%.2f,%.2f],\"local_m\":[%.4f,%.4f,%.4f],\"rot_deg\":[%.3f,%.3f,%.3f],\"speed_mps\":%.3f,\"waypoint_idx\":%d}},")
		TEXT("\"relative\":{\"world_local_m\":[%.4f,%.4f,%.4f],\"camera_optical_m\":[%.4f,%.4f,%.4f],\"distance_3d_m\":%.4f,\"distance_horiz_m\":%.4f,\"distance_vert_m\":%.4f,\"azimuth_deg\":%.3f,\"elevation_deg\":%.3f,\"off_axis_deg\":%.3f},")
		TEXT("\"camera_image\":{\"visibility_status\":\"%s\",\"in_front\":%s,\"in_fov\":%s,\"partially_in_fov\":%s,\"uv\":[%.6f,%.6f],\"pixel_4k\":[%.2f,%.2f],\"pixel_undist_4k\":[%.2f,%.2f],\"pixel_stream\":[%.2f,%.2f],\"bbox_4k\":[%.2f,%.2f,%.2f,%.2f],\"bbox_size_px_4k\":[%.2f,%.2f]},")
		TEXT("\"lock_on\":{\"evaluation_source\":\"ground_truth_geometry_oracle\",\"in_hit_zone_av\":%s,\"bbox_w_pct\":%.3f,\"bbox_h_pct\":%.3f,\"bbox_max_pct\":%.3f,\"bbox_area_pct\":%.4f,\"meets_5pct\":%s,\"meets_6pct\":%s,\"lock_box_center_in_av\":%s,\"target_center_inside_lock_box\":%s,\"lock_box_center_aligned_with_target\":%s,\"geometry_fully_visible\":%s,\"lock_box_target_coverage_pct\":%.2f,\"minimum_size_pct\":%.2f,\"centering_err_uv\":[%.5f,%.5f],\"lock_condition_met\":%s,\"continuous_lock_sec\":%.3f,\"required_lock_sec\":%.1f,\"lock_achieved\":%s},")
		TEXT("\"image_file\":\"%s\"}"),
		S.FrameId, S.SimTimeSec, S.WorldTimeSec, S.WallTimeUnix,
		S.bScenarioRunning ? TEXT("true") : TEXT("false"),
		S.bJsbsimConnected ? TEXT("true") : TEXT("false"),
		S.bAirborneCorridorMode ? TEXT("true") : TEXT("false"),
		*EscapeTalonJson(S.RoutePresetName),
		S.MainPosUeCm.X, S.MainPosUeCm.Y, S.MainPosUeCm.Z, S.MainPosNedM.X, S.MainPosNedM.Y, S.MainPosNedM.Z,
		S.MainRotDeg.Roll, S.MainRotDeg.Pitch, S.MainRotDeg.Yaw, S.MainSpeedMps,
		S.TargetPosUeCm.X, S.TargetPosUeCm.Y, S.TargetPosUeCm.Z, S.TargetPosNedM.X, S.TargetPosNedM.Y, S.TargetPosNedM.Z,
		S.TargetRotDeg.Roll, S.TargetRotDeg.Pitch, S.TargetRotDeg.Yaw, S.TargetSpeedMps, S.TargetWaypointIndex,
		S.RelativePosNedM.X, S.RelativePosNedM.Y, S.RelativePosNedM.Z,
		S.CameraRelPosM.X, S.CameraRelPosM.Y, S.CameraRelPosM.Z,
		S.Distance3DM, S.HorizontalDistanceM, S.VerticalDistanceM, S.AzimuthDeg, S.ElevationDeg, S.OffAxisAngleDeg,
		*EscapeTalonJson(S.VisibilityStatus),
		S.bInFrontOfCamera ? TEXT("true") : TEXT("false"),
		S.bInFov ? TEXT("true") : TEXT("false"),
		S.bPartiallyInFov ? TEXT("true") : TEXT("false"),
		S.DistortedUv.X, S.DistortedUv.Y,
		S.PixelDistorted4K.X, S.PixelDistorted4K.Y,
		S.PixelUndistorted4K.X, S.PixelUndistorted4K.Y,
		S.PixelDistortedStream.X, S.PixelDistortedStream.Y,
		S.BBoxMin4K.X, S.BBoxMin4K.Y, S.BBoxMax4K.X, S.BBoxMax4K.Y, S.BBoxSizePx4K.X, S.BBoxSizePx4K.Y,
		S.bInHitZoneAV ? TEXT("true") : TEXT("false"), S.BBoxWidthPct, S.BBoxHeightPct, S.BBoxMaxPct, S.BBoxAreaPct,
		S.bMeetsSize5Pct ? TEXT("true") : TEXT("false"), S.bMeetsSize6Pct ? TEXT("true") : TEXT("false"),
		S.bLockBoxCenterInHitZone ? TEXT("true") : TEXT("false"),
		S.bTargetCenterInsideLockBox ? TEXT("true") : TEXT("false"),
		S.bLockBoxCenterAlignedWithTarget ? TEXT("true") : TEXT("false"),
		S.bTargetGeometryFullyVisible ? TEXT("true") : TEXT("false"),
		S.LockBoxTargetCoveragePct, LockMinimumSizePct,
		S.CenteringErrorU, S.CenteringErrorV,
		S.bLockConditionMet ? TEXT("true") : TEXT("false"), S.ContinuousLockSec, S.RequiredLockSec, S.bLockAchieved ? TEXT("true") : TEXT("false"),
		*EscapeTalonJson(S.ImageFileName));
}

FString ATalonTargetTrackingManager::BuildSessionJson() const
{
	const int32 StreamW = StreamRenderTarget ? StreamRenderTarget->SizeX : 1280;
	const int32 StreamH = StreamRenderTarget ? StreamRenderTarget->SizeY : 960;
	const FString MapName = GetWorld() ? GetWorld()->GetMapName() : TEXT("L_TargetTrackingTest");

	FString WaypointsJson = TEXT("[");
	FString RouteName = TEXT("Close Follow");
	FVector InitPos(7.8, -2.5, 3.3);
	float InitHdg = 0.0f;
	float CruiseSpd = 9.5f;
	float AltOff = 0.0f;
	bool bAirborne = false;

	if (const UTalonTargetMovementComponent* Move = RivalMovementComp.Get())
	{
		RouteName = Move->GetRoutePresetDisplayName();
		InitPos = Move->InitialPositionM;
		InitHdg = Move->InitialHeadingDeg;
		CruiseSpd = Move->CruiseSpeedMps;
		AltOff = Move->AltitudeOffsetM;
		bAirborne = Move->IsAirborneCorridorMode();
		for (int32 i = 0; i < Move->WaypointsMeters.Num(); ++i)
		{
			if (i > 0) WaypointsJson += TEXT(",");
			const FVector& Wp = Move->WaypointsMeters[i];
			WaypointsJson += FString::Printf(TEXT("[%.2f,%.2f,%.2f]"), Wp.X, Wp.Y, Wp.Z);
		}
	}
	WaypointsJson += TEXT("]");

	FString Out;
	Out.Reserve(LoggedSamples.Num() * 720 + LoggedEvents.Num() * 140 + 2560);
	Out += TEXT("{\n");
	Out += TEXT("  \"schema_version\": 4,\n");
	Out += FString::Printf(TEXT("  \"session_id\": \"%s\",\n"), *EscapeTalonJson(CurrentSessionId));
	Out += FString::Printf(TEXT("  \"created_utc\": \"%s\",\n"), *FDateTime::UtcNow().ToIso8601());
	Out += FString::Printf(TEXT("  \"map_name\": \"%s\",\n"), *EscapeTalonJson(MapName));
	Out += TEXT("  \"coordinate_frames\": {\n");
	Out += TEXT("    \"world_ue_cm\": \"Unreal world coordinates in cm (+X North, +Y East, +Z Up)\",\n");
	Out += TEXT("    \"world_local_m\": \"Local meters relative to airfield origin [North_m, East_m, AltAGL_m]\",\n");
	Out += TEXT("    \"relative_world_m\": \"Target minus Main in world_local_m [dNorth_m, dEast_m, dAlt_m]\",\n");
	Out += TEXT("    \"relative_camera_m\": \"Target in IMX477 camera optical frame [Forward_m, Right_m, Up_m]\",\n");
	Out += TEXT("    \"camera_image\": \"Distorted & undistorted IMX477 pixel coords (origin top-left, u right, v down, 4056x3040 native)\"\n");
	Out += TEXT("  },\n");
	Out += FString::Printf(
		TEXT("  \"camera\": {\"sensor_model\":\"Sony IMX477\",\"width\":%d,\"height\":%d,\"pixel_pitch_um\":%.2f,\"aperture_fstop\":%.2f,\"effective_hfov_deg\":%.2f,\"prewarp_hfov_deg\":%.2f,\"stream_width\":%d,\"stream_height\":%d,\"distortion\":{\"enable\":%.4f,\"scale\":%.6f,\"k1\":%.6f,\"k2\":%.6f,\"sensor_aspect_ratio\":%.6f}},\n"),
		NativeImageWidth, NativeImageHeight, PixelPitchUm, ApertureFStop, EffectiveHFovDeg, PrewarpHFovDeg,
		StreamW, StreamH, DistEnable, DistScale, DistK1, DistK2, SensorAspectRatio);
	Out += FString::Printf(TEXT("  \"lock_on_rules\": {\"av_u_range\":[0.25,0.75],\"av_v_range\":[0.10,0.90],\"rule_min_size_pct\":5.0,\"simulated_min_size_pct\":%.2f,\"required_continuous_sec\":%.2f,\"geometry_source\":\"ground_truth_geometry_oracle_not_vision_detection\",\"requires_target_center_in_av\":true,\"requires_lock_box_center_in_av\":true,\"requires_target_center_inside_lock_box\":true,\"requires_center_error_within_half_target\":true,\"requires_full_target_visible\":true,\"requires_90pct_target_coverage\":true},\n"), LockMinimumSizePct, RequiredLockDurationSec);
	Out += FString::Printf(
		TEXT("  \"scenario\": {\"route_preset\":\"%s\",\"airborne_corridor\":%s,\"initial_position_m\":[%.2f,%.2f,%.2f],\"initial_heading_deg\":%.2f,\"cruise_speed_mps\":%.2f,\"altitude_offset_m\":%.2f,\"log_rate_hz\":%.2f,\"random_seed\":null,\"randomization\":\"none_deterministic_waypoint_spline\",\"waypoints_m\":%s},\n"),
		*EscapeTalonJson(RouteName), bAirborne ? TEXT("true") : TEXT("false"),
		InitPos.X, InitPos.Y, InitPos.Z, InitHdg, CruiseSpd, AltOff, LogRateHz, *WaypointsJson);
	// Compute automatic per-run summary metrics directly from canonical LoggedSamples
	int32 SumInFov = 0;
	int32 SumInAv = 0;
	double SumDist = 0.0;
	double MinDist = DBL_MAX;
	double MaxDist = 0.0;
	double MaxBBoxPct = 0.0;
	double DurationSec = 0.0;
	double FirstLockTimeSec = -1.0;

	for (const FTalonTargetGroundTruthSample& S : LoggedSamples)
	{
		if (S.bInFov) ++SumInFov;
		if (S.bInHitZoneAV) ++SumInAv;
		SumDist += static_cast<double>(S.Distance3DM);
		MinDist = FMath::Min(MinDist, static_cast<double>(S.Distance3DM));
		MaxDist = FMath::Max(MaxDist, static_cast<double>(S.Distance3DM));
		MaxBBoxPct = FMath::Max(MaxBBoxPct, static_cast<double>(S.BBoxMaxPct));
		DurationSec = FMath::Max(DurationSec, S.SimTimeSec);
		if (FirstLockTimeSec < 0.0 && S.bLockAchieved)
		{
			FirstLockTimeSec = S.SimTimeSec;
		}
	}
	const int32 N = LoggedSamples.Num();
	const double InFovPct = (N > 0) ? (100.0 * static_cast<double>(SumInFov) / static_cast<double>(N)) : 0.0;
	const double InAvPct = (N > 0) ? (100.0 * static_cast<double>(SumInAv) / static_cast<double>(N)) : 0.0;
	const double MeanDist = (N > 0) ? (SumDist / static_cast<double>(N)) : 0.0;
	if (N == 0) MinDist = 0.0;

	Out += FString::Printf(TEXT("  \"sample_count\": %d,\n"), N);
	Out += FString::Printf(TEXT("  \"event_count\": %d,\n"), LoggedEvents.Num());
	Out += FString::Printf(TEXT("  \"saved_frame_count\": %d,\n"), SavedFrameCount);
	Out += FString::Printf(TEXT("  \"completed_lock_count\": %d,\n"), CompletedLockCount);
	Out += FString::Printf(
		TEXT("  \"summary\": {\"duration_sec\":%.3f,\"in_fov_count\":%d,\"in_fov_pct\":%.2f,\"in_av_count\":%d,\"in_av_pct\":%.2f,\"min_distance_m\":%.3f,\"max_distance_m\":%.3f,\"mean_distance_m\":%.3f,\"max_bbox_pct\":%.3f,\"completed_lock_count\":%d,\"first_lock_time_sec\":%.3f,\"safety_separation_events\":%d,\"auto_reengage_events\":%d},\n"),
		DurationSec, SumInFov, InFovPct, SumInAv, InAvPct, MinDist, MaxDist, MeanDist, MaxBBoxPct,
		CompletedLockCount, FirstLockTimeSec, SafetySeparationCount, AutoReengageCount);
	Out += TEXT("  \"events\": [\n");
	for (int32 i = 0; i < LoggedEvents.Num(); ++i)
	{
		Out += TEXT("    ");
		Out += FormatEventJsonObject(LoggedEvents[i]);
		if (i + 1 < LoggedEvents.Num())
		{
			Out += TEXT(",");
		}
		Out += TEXT("\n");
	}
	Out += TEXT("  ],\n");
	Out += TEXT("  \"samples\": [\n");

	for (int32 i = 0; i < LoggedSamples.Num(); ++i)
	{
		Out += TEXT("    ");
		Out += FormatSampleJsonObject(LoggedSamples[i]);
		if (i + 1 < LoggedSamples.Num())
		{
			Out += TEXT(",");
		}
		Out += TEXT("\n");
	}
	Out += TEXT("  ]\n}\n");
	return Out;
}

bool ATalonTargetTrackingManager::FlushCsvAndJson()
{
	if (CurrentCsvPath.IsEmpty() || CurrentJsonPath.IsEmpty())
	{
		return false;
	}
	const bool bCsvOk = FFileHelper::SaveStringArrayToFile(CsvLines, *CurrentCsvPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	const bool bJsonOk = FFileHelper::SaveStringToFile(BuildSessionJson(), *CurrentJsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	return bCsvOk && bJsonOk;
}
