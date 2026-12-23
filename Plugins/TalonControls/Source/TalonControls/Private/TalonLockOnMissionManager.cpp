#include "TalonLockOnMissionManager.h"
#include "STalonLockOnHud.h"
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
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "IPAddress.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstance.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif
#include "TextureResource.h"
#include "Widgets/SOverlay.h"

namespace TalonLockOnUtil
{
	static const FName HingeAilL(TEXT("Hinge_Aileron_L"));
	static const FName HingeAilR(TEXT("Hinge_Aileron_R"));
	static const FName HingeVtL(TEXT("Hinge_VTail_L"));
	static const FName HingeVtR(TEXT("Hinge_VTail_R"));
	static const FName PropPivot(TEXT("PropellerPivot"));

	static double SolveInverseRadialRadius(double TargetR, double A0, double A1, double A2)
	{
		if (TargetR <= 1e-12) return 0.0;
		const double SafeA0 = FMath::Max(0.05, A0);
		double r = TargetR / SafeA0;
		for (int32 Iter = 0; Iter < 10; ++Iter)
		{
			const double r2 = r * r;
			const double r4 = r2 * r2;
			const double f = r * (SafeA0 + A1 * r2 + A2 * r4) - TargetR;
			const double df = SafeA0 + 3.0 * A1 * r2 + 5.0 * A2 * r4;
			if (FMath::Abs(df) < 1e-12) break;
			const double NextR = FMath::Max(0.0, r - f / df);
			if (FMath::Abs(NextR - r) < 1e-10) { r = NextR; break; }
			r = NextR;
		}
		return r;
	}

	static FString EscapeJson(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
		Out.ReplaceInline(TEXT("\""), TEXT("\\\""));
		return Out;
	}

	static FString FormatServerClockUtc()
	{
		const FDateTime Now = FDateTime::UtcNow();
		return FString::Printf(TEXT("%02d:%02d:%02d.%03d"),
			Now.GetHour(), Now.GetMinute(), Now.GetSecond(), Now.GetMillisecond());
	}
}

ATalonLockOnMissionManager::ATalonLockOnMissionManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	Rival1State.Id = TEXT("rival_1");
	Rival1State.bActive = true;
	Rival2State.Id = TEXT("rival_2");
	Rival2State.bActive = false;
}

void ATalonLockOnMissionManager::BeginPlay()
{
	Super::BeginPlay();
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));

	bInputBound = false;
	bRivalsConnected = false;
	LastRivalRxWorldTime = -100.0;
	RivalPacketSimTimeSec = 0.0;
	StandbyPreviewTimeSec = 0.0;
	ActiveCameraMode = ETalonLockOnCameraMode::NoseIMX477;
	bShowHud = true;
	bShowToolsDrawer = false;
	bShowGroundTruthCompare = false;
	SmoothedFps = 60.0f;
	PreviewScanAccumSec = 0.0;
	PreviewScanTileIdx = 0;
	bA2ACamInit = false;
	bRivalCamInit = false;
	TrailSampleAccumSec = 0.0;
	GtTxAccumSec = 0.0;
	OwnTrailPtsCm.Reset();
	Rival1TrailPtsCm.Reset();
	Rival2TrailPtsCm.Reset();

	DetectorState = FTalonDetectorState();
	bJudgeAutonomousAtEntry = true;
	bJudgeWasInAv = false;
	bJudgeCurrentLockCounted = false;
	JudgeLastLockedTargetId.Empty();

	ResolveDependencies();
	RefreshDistortionParameters();
	ApplyMissionRenderQuality();
	OpenSockets();

	// Preserve ATalonCameraStreamActor's configured stream resolution (default 640x480 @ 25 FPS)
	// so live PIE frame rates remain smooth; higher 4:3 profiles can still be changed in Details.

	// Initialize continuous airborne dual-aircraft flight at 100 m AGL (starts flying immediately on Play!)
	// Make both rivals visible in the default preview so the two-aircraft interaction is immediately apparent.
	bPreviewRival2Visible = true;
	Rival1State.bActive = true;
	Rival2State.bActive = bPreviewRival2Visible;
	ResetBuiltinFlight();

	EnsureInputBound();
	CreateUiOverlay();

	LatestSnapshot = ComputeSnapshotNow();
	UpdateUiWidgets();

	if (bAutoStartJsbsimOnPlay)
	{
		ToggleLiveJsbsimProcess();
	}
}

void ATalonLockOnMissionManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopLiveJsbsimProcess();
	CloseSockets();
	if (ACameraActor* Cam = AirToAirCameraActor.Get())
	{
		Cam->Destroy();
		AirToAirCameraActor.Reset();
	}
	if (ACameraActor* Cam = RivalViewCameraActor.Get())
	{
		Cam->Destroy();
		RivalViewCameraActor.Reset();
	}
	RestoreMissionRenderQuality();
	DestroyUiOverlay();
	Super::EndPlay(EndPlayReason);
}

void ATalonLockOnMissionManager::ResolveDependencies()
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

	if (!Rival1Aircraft || !Rival2Aircraft)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Cand = *It;
			if (!Cand || Cand == MainAircraft) continue;
			if (!Rival1Aircraft && Cand->ActorHasTag(FName(TEXT("LockOnRival1"))))
			{
				Rival1Aircraft = Cand;
			}
			else if (!Rival2Aircraft && Cand->ActorHasTag(FName(TEXT("LockOnRival2"))))
			{
				Rival2Aircraft = Cand;
			}
		}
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

void ATalonLockOnMissionManager::RefreshDistortionParameters()
{
	if (!LensDistortionMI) return;
	float Val = 0.0f;
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("EnableDistortion"))), Val)) DistEnable = Val;
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionScale"))), Val)) DistScale = Val;
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionK1"))), Val)) DistK1 = Val;
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionK2"))), Val)) DistK2 = Val;
	if (LensDistortionMI->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("SensorAspectRatio"))), Val)) SensorAspectRatio = FMath::Max(0.1, static_cast<double>(Val));
}

void ATalonLockOnMissionManager::ApplyMissionRenderQuality()
{
	if (bRenderQualityOverridden) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	IConsoleManager& CM = IConsoleManager::Get();
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.AntiAliasingMethod"))) { SavedAAMethod = Var->GetInt(); Var->Set(4, ECVF_SetByGameSetting); }
	// Keep native 100% resolution (avoid 150% = 2.25x GPU cost on Retina displays) for smooth 60 FPS flight
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.ScreenPercentage"))) { SavedScreenPercentage = Var->GetFloat(); Var->Set(100.0f, ECVF_SetByGameSetting); }
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.Tonemapper.Sharpen"))) { SavedSharpen = Var->GetFloat(); Var->Set(0.40f, ECVF_SetByGameSetting); }
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.StaticMeshLODDistanceScale"))) { SavedLodScale = Var->GetFloat(); Var->Set(0.35f, ECVF_SetByGameSetting); }
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.MotionBlurQuality"))) { SavedMotionBlur = Var->GetInt(); Var->Set(0, ECVF_SetByGameSetting); }
	bRenderQualityOverridden = true;

	// Avoid redundant 60 FPS SceneCapture2D full-world pass when no TCP client is connected;
	// ATalonCameraStreamActor calls CaptureScene() on demand at 25 FPS when a CV/AI client connects.
	if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		if (!bCaptureThrottleApplied)
		{
			bSavedCaptureEveryFrame = Cap->bCaptureEveryFrame;
			bSavedCaptureOnMovement = Cap->bCaptureOnMovement;
			Cap->bCaptureEveryFrame = false;
			Cap->bCaptureOnMovement = false;
			bCaptureThrottleApplied = true;
		}
	}
}

void ATalonLockOnMissionManager::RestoreMissionRenderQuality()
{
	if (bCaptureThrottleApplied)
	{
		if (USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
		{
			Cap->bCaptureEveryFrame = bSavedCaptureEveryFrame;
			Cap->bCaptureOnMovement = bSavedCaptureOnMovement;
		}
		bCaptureThrottleApplied = false;
	}
	if (!bRenderQualityOverridden) return;
	IConsoleManager& CM = IConsoleManager::Get();
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.AntiAliasingMethod"))) Var->Set(SavedAAMethod, ECVF_SetByGameSetting);
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.ScreenPercentage"))) Var->Set(SavedScreenPercentage, ECVF_SetByGameSetting);
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.Tonemapper.Sharpen"))) Var->Set(SavedSharpen, ECVF_SetByGameSetting);
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.StaticMeshLODDistanceScale"))) Var->Set(SavedLodScale, ECVF_SetByGameSetting);
	if (IConsoleVariable* Var = CM.FindConsoleVariable(TEXT("r.MotionBlurQuality"))) Var->Set(SavedMotionBlur, ECVF_SetByGameSetting);
	bRenderQualityOverridden = false;
}

void ATalonLockOnMissionManager::EnsureInputBound()
{
	if (bInputBound) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return;

	EnableInput(PC);
	if (InputComponent)
	{
		InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &ATalonLockOnMissionManager::ToggleToolsDrawer);
		InputComponent->BindKey(EKeys::T, IE_Pressed, this, &ATalonLockOnMissionManager::ToggleReticleOverlay);
		InputComponent->BindKey(EKeys::G, IE_Pressed, this, &ATalonLockOnMissionManager::ToggleGroundTruthCompare);
		InputComponent->BindKey(EKeys::F, IE_Pressed, this, &ATalonLockOnMissionManager::ToggleFlightTrails);
		InputComponent->BindKey(EKeys::Two, IE_Pressed, this, &ATalonLockOnMissionManager::TogglePreviewRival2);
		InputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ATalonLockOnMissionManager::ToggleStandbyPreviewMotion);
		InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ATalonLockOnMissionManager::ResetBuiltinFlight);
		bInputBound = true;
	}

	PC->SetShowMouseCursor(true);
	FInputModeGameAndUI InputMode;
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(InputMode);
}

void ATalonLockOnMissionManager::OpenSockets()
{
	CloseSockets();

	const FIPv4Endpoint RivalEp(FIPv4Address::Any, static_cast<uint16>(FMath::Clamp(RivalStateRxPort, 1024, 65535)));
	RivalRxSocket = FUdpSocketBuilder(TEXT("TalonLockOnRivalRx"))
		.AsNonBlocking()
		.AsReusable()
		.BoundToEndpoint(RivalEp)
		.WithReceiveBufferSize(65536)
		.Build();

	const FIPv4Endpoint DetEp(FIPv4Address::Any, static_cast<uint16>(FMath::Clamp(DetectorRxPort, 1024, 65535)));
	DetectorRxSocket = FUdpSocketBuilder(TEXT("TalonLockOnDetectorRx"))
		.AsNonBlocking()
		.AsReusable()
		.BoundToEndpoint(DetEp)
		.WithReceiveBufferSize(65536)
		.Build();

	if (bEnableGroundTruthUdpOut)
	{
		if (ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			GtTxSocket = SS->CreateSocket(NAME_DGram, TEXT("TalonLockOnGtTx"), false);
			if (GtTxSocket)
			{
				GtTxSocket->SetNonBlocking(true);
				GtTxAddr = SS->CreateInternetAddr();
				bool bValidIp = false;
				GtTxAddr->SetIp(*GroundTruthTxIp, bValidIp);
				GtTxAddr->SetPort(FMath::Clamp(GroundTruthTxPort, 1024, 65535));
			}
		}
	}

	UE_LOG(LogTemp, Log, TEXT("TalonLockOnMissionManager: listening Rivals UDP:%d, Detector UDP:%d, broadcasting GT UDP:%s:%d"),
		RivalStateRxPort, DetectorRxPort, *GroundTruthTxIp, GroundTruthTxPort);
}

void ATalonLockOnMissionManager::CloseSockets()
{
	ISocketSubsystem* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	auto DestroySock = [&](FSocket*& Sock)
	{
		if (Sock)
		{
			Sock->Close();
			if (SS) SS->DestroySocket(Sock);
			Sock = nullptr;
		}
	};
	DestroySock(RivalRxSocket);
	DestroySock(DetectorRxSocket);
	DestroySock(GtTxSocket);
	GtTxAddr.Reset();
}

void ATalonLockOnMissionManager::CreateUiOverlay()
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
			SAssignNew(ReticleWidget, STalonLockOnReticleOverlay)
			.Manager(this)
		]
		+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)
		[
			SAssignNew(HudPanelWidget, STalonLockOnHudPanel)
			.Manager(this)
		];

	Viewport->AddViewportWidgetContent(UiOverlayRoot.ToSharedRef(), 26);
	UpdateUiWidgets();
}

void ATalonLockOnMissionManager::DestroyUiOverlay()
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
		ReticleWidget.Reset();
		HudPanelWidget.Reset();
	}
}

void ATalonLockOnMissionManager::UpdateUiWidgets()
{
	if (HudPanelWidget.IsValid())
	{
		HudPanelWidget->SetVisibility(bShowHud ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
	}
	if (ReticleWidget.IsValid())
	{
		const bool bShowNow = bShowReticleOverlay && IsNoseCameraActive();
		ReticleWidget->SetVisibility(bShowNow ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
		ReticleWidget->SetSnapshot(LatestSnapshot);
	}
}

AActor* ATalonLockOnMissionManager::GetRivalActorById(const FString& RivalId) const
{
	if (RivalId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase))
	{
		return Rival2Aircraft;
	}
	return Rival1Aircraft;
}

void ATalonLockOnMissionManager::ResolveRivalVisualComps(AActor* Actor, FRivalNetState& State)
{
	if (State.bCompsResolved || !Actor) return;
	TArray<USceneComponent*> Comps;
	Actor->GetComponents<USceneComponent>(Comps);
	for (USceneComponent* C : Comps)
	{
		if (!C) continue;
		const FName N = C->GetFName();
		if (N == TalonLockOnUtil::HingeAilL) { State.HingeAilL = C; State.BaseRots.Add(N, C->GetRelativeRotation().Quaternion()); }
		else if (N == TalonLockOnUtil::HingeAilR) { State.HingeAilR = C; State.BaseRots.Add(N, C->GetRelativeRotation().Quaternion()); }
		else if (N == TalonLockOnUtil::HingeVtL) { State.HingeVtL = C; State.BaseRots.Add(N, C->GetRelativeRotation().Quaternion()); }
		else if (N == TalonLockOnUtil::HingeVtR) { State.HingeVtR = C; State.BaseRots.Add(N, C->GetRelativeRotation().Quaternion()); }
		else if (N == TalonLockOnUtil::PropPivot) { State.PropPivot = C; }
	}

	// Build tight real-airframe hull points from each visible StaticMeshComponent's exact local bounds
	// (avoids oversized outer rectangular AABB brick during banked turns!)
	State.LocalHullPtsCm.Reset();
	const FTransform ActorTx = Actor->GetActorTransform();
	TArray<UStaticMeshComponent*> Meshes;
	Actor->GetComponents<UStaticMeshComponent>(Meshes);
	for (UStaticMeshComponent* SMC : Meshes)
	{
		if (!SMC || !SMC->IsVisible()) continue;
		UStaticMesh* SM = SMC->GetStaticMesh();
		if (!SM) continue;
		const FBox LocalBox = SM->GetBoundingBox();
		if (!LocalBox.IsValid) continue;
		const FTransform CompToActor = SMC->GetComponentTransform().GetRelativeTransform(ActorTx);
		const FVector Ext = LocalBox.GetExtent();
		if (Ext.GetMax() > 250.0) continue; // ignore any non-airframe helper geometry
		for (int32 ix = 0; ix < 2; ++ix)
		for (int32 iy = 0; iy < 2; ++iy)
		for (int32 iz = 0; iz < 2; ++iz)
		{
			const FVector Pt(
				ix ? LocalBox.Max.X : LocalBox.Min.X,
				iy ? LocalBox.Max.Y : LocalBox.Min.Y,
				iz ? LocalBox.Max.Z : LocalBox.Min.Z);
			State.LocalHullPtsCm.Add(CompToActor.TransformPosition(Pt));
		}
	}

	State.bCompsResolved = true;
}

const TArray<FVector>& ATalonLockOnMissionManager::GetRivalLocalHullPts(const AActor* Actor) const
{
	if (Actor == Rival1Aircraft && Rival1State.LocalHullPtsCm.Num() > 0) return Rival1State.LocalHullPtsCm;
	if (Actor == Rival2Aircraft && Rival2State.LocalHullPtsCm.Num() > 0) return Rival2State.LocalHullPtsCm;

	// Tight Talon 1400 fallback silhouette keypoints (nose, fuselage, swept wings, V-tail, prop)
	static const TArray<FVector> FallbackHull = {
		FVector( 42.0,   0.0,  -1.0), // Nose tip
		FVector( 16.0,  -6.5,   5.5), FVector( 16.0,   6.5,   5.5), // Canopy
		FVector( 16.0,  -6.5,  -7.5), FVector( 16.0,   6.5,  -7.5), // Belly
		FVector( 12.0, -65.2,   1.5), FVector( 12.0,  65.2,   1.5), // Wingtip LE
		FVector(-12.0, -65.2,   1.5), FVector(-12.0,  65.2,   1.5), // Wingtip TE
		FVector(-41.0,   0.0,   0.0), // Tail boom / motor
		FVector(-42.0, -21.0,  13.5), FVector(-42.0,  21.0,  13.5), // V-tail tips
		FVector(-41.5,   0.0, -10.5)  // Bottom prop arc
	};
	return FallbackHull;
}

void ATalonLockOnMissionManager::AnimateRivalVisuals(FRivalNetState& State, float DeltaSeconds)
{
	auto ApplyHinge = [&](FName Name, USceneComponent* Comp, float Deg)
	{
		if (!Comp) return;
		if (const FQuat* Base = State.BaseRots.Find(Name))
		{
			Comp->SetRelativeRotation((*Base * FRotator(Deg, 0.0f, 0.0f).Quaternion()).Rotator());
		}
	};

	ApplyHinge(TalonLockOnUtil::HingeAilL, State.HingeAilL, -State.AilCmd * 15.0f);
	ApplyHinge(TalonLockOnUtil::HingeAilR, State.HingeAilR,  State.AilCmd * 15.0f);
	const float VtL = (-State.ElevCmd + State.RudCmd) * 14.0f;
	const float VtR = (-State.ElevCmd - State.RudCmd) * 14.0f;
	ApplyHinge(TalonLockOnUtil::HingeVtL, State.HingeVtL, FMath::Clamp(VtL, -15.0f, 15.0f));
	ApplyHinge(TalonLockOnUtil::HingeVtR, State.HingeVtR, FMath::Clamp(VtR, -15.0f, 15.0f));

	if (State.PropPivot && DeltaSeconds > 0.0f)
	{
		const float VisualRpm = FMath::Lerp(55.0f, 120.0f, FMath::Clamp(State.PropRpm / 9000.0f, 0.0f, 1.0f));
		const float DeltaRad = FMath::DegreesToRadians(VisualRpm * 6.0f * DeltaSeconds);
		State.PropPivot->AddLocalRotation(FQuat(FVector(1.0, 0.0, 0.0), DeltaRad));
	}
}

void ATalonLockOnMissionManager::UpdateRivalActorPose(AActor* Actor, FRivalNetState& State, float DeltaSeconds, bool bSnap)
{
	if (!Actor) return;
	Actor->SetActorHiddenInGame(!State.bActive);
	if (!State.bActive) return;

	ResolveRivalVisualComps(Actor, State);

	if (bSnap || !State.bPoseInitialized || DeltaSeconds <= 0.0f)
	{
		State.RenderLocCm = State.AnchorLocCm;
		State.RenderQuat = State.TargetQuat;
		State.bPoseInitialized = true;
	}
	else
	{
		const float ExtrapDt = FMath::Clamp(State.TimeSincePacketSec, 0.0f, 0.06f);
		const FVector TargetNow = State.AnchorLocCm + State.VelCmPerSec * static_cast<double>(ExtrapDt);
		State.RenderLocCm += State.VelCmPerSec * static_cast<double>(DeltaSeconds);
		const float PosAlpha = 1.0f - FMath::Exp(-24.0f * DeltaSeconds);
		State.RenderLocCm = FMath::Lerp(State.RenderLocCm, TargetNow, static_cast<double>(PosAlpha));

		const float RotAlpha = 1.0f - FMath::Exp(-22.0f * DeltaSeconds);
		State.RenderQuat = FQuat::Slerp(State.RenderQuat, State.TargetQuat, RotAlpha).GetNormalized();
	}

	Actor->SetActorLocationAndRotation(
		State.RenderLocCm,
		State.RenderQuat.Rotator(),
		false,
		nullptr,
		bSnap ? ETeleportType::TeleportPhysics : ETeleportType::None);

	AnimateRivalVisuals(State, DeltaSeconds);
}

void ATalonLockOnMissionManager::PollRivalPackets()
{
	if (!RivalRxSocket) return;
	uint32 Pending = 0;
	TArray<uint8> Buf;
	FString LatestJson;
	bool bGotAny = false;
	while (RivalRxSocket->HasPendingData(Pending))
	{
		const int32 Cap = FMath::Clamp(static_cast<int32>(Pending) + 1, 256, 16384);
		Buf.SetNumUninitialized(Cap);
		int32 BytesRead = 0;
		if (RivalRxSocket->Recv(Buf.GetData(), Cap - 1, BytesRead) && BytesRead > 0)
		{
			Buf[BytesRead] = 0;
			LatestJson = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(Buf.GetData())));
			bGotAny = true;
		}
		else break;
	}
	if (bGotAny)
	{
		ApplyRivalPacketJson(LatestJson);
	}
}

void ATalonLockOnMissionManager::ApplyRivalPacketJson(const FString& JsonPayload)
{
	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonPayload);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) return;

	double Val = 0.0;
	const double PrevSimTime = RivalPacketSimTimeSec;
	if (Root->TryGetNumberField(TEXT("t"), Val)) RivalPacketSimTimeSec = Val;
	FString ScenStr;
	if (Root->TryGetStringField(TEXT("scenario"), ScenStr) && !ScenStr.IsEmpty()) ActiveScenarioName = ScenStr.ToUpper();
	if (Root->TryGetNumberField(TEXT("seed"), Val)) ActiveRandomSeed = static_cast<int32>(Val);

	const bool bSimReset = (RivalPacketSimTimeSec < PrevSimTime - 0.15);
	if (bSimReset)
	{
		OwnTrailPtsCm.Reset();
		Rival1TrailPtsCm.Reset();
		Rival2TrailPtsCm.Reset();
	}

	const TArray<TSharedPtr<FJsonValue>>* RivalsArr = nullptr;
	if (Root->TryGetArrayField(TEXT("rivals"), RivalsArr) && RivalsArr)
	{
		for (const TSharedPtr<FJsonValue>& Item : *RivalsArr)
		{
			const TSharedPtr<FJsonObject> Obj = Item.IsValid() ? Item->AsObject() : nullptr;
			if (!Obj.IsValid()) continue;

			FString IdStr;
			Obj->TryGetStringField(TEXT("id"), IdStr);
			FRivalNetState* TargetState = nullptr;
			AActor* TargetActor = nullptr;
			if (IdStr.Equals(TEXT("rival_1"), ESearchCase::IgnoreCase))
			{
				TargetState = &Rival1State;
				TargetActor = Rival1Aircraft;
			}
			else if (IdStr.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase))
			{
				TargetState = &Rival2State;
				TargetActor = Rival2Aircraft;
			}
			if (!TargetState) continue;

			auto GetNum = [&](const TCHAR* Key, double Fallback) -> double
			{
				double V = Fallback;
				Obj->TryGetNumberField(Key, V);
				return V;
			};

			bool bAct = true;
			Obj->TryGetBoolField(TEXT("active"), bAct);
			TargetState->bActive = bAct;

			FString ManStr;
			if (Obj->TryGetStringField(TEXT("maneuver"), ManStr)) TargetState->Maneuver = ManStr.ToUpper();

			const double N = GetNum(TEXT("n"), 0.0);
			const double E = GetNum(TEXT("e"), 0.0);
			const double Alt = GetNum(TEXT("alt"), 100.0);
			const FVector NewAnchor = OriginWorldCm + FVector(N * 100.0, E * 100.0, Alt * 100.0);

			const bool bTeleport = !TargetState->bPoseInitialized || bSimReset
				|| FVector::DistSquared(NewAnchor, TargetState->RenderLocCm) > (2500.0 * 2500.0);

			TargetState->AnchorLocCm = NewAnchor;
			TargetState->VelCmPerSec = FVector(
				GetNum(TEXT("vn"), 0.0) * 100.0,
				GetNum(TEXT("ve"), 0.0) * 100.0,
				GetNum(TEXT("vu"), 0.0) * 100.0);
			TargetState->SpeedMps = static_cast<float>(GetNum(TEXT("speed_mps"), TargetState->VelCmPerSec.Size() * 0.01));

			const float RollDeg  = static_cast<float>(GetNum(TEXT("roll"), 0.0));
			const float PitchDeg = static_cast<float>(GetNum(TEXT("pitch"), 0.0));
			const float YawDeg   = static_cast<float>(GetNum(TEXT("yaw"), 0.0));
			TargetState->TargetQuat = FRotator(PitchDeg, YawDeg, RollDeg).Quaternion();

			TargetState->AilCmd = static_cast<float>(GetNum(TEXT("ail"), 0.0));
			TargetState->ElevCmd = static_cast<float>(GetNum(TEXT("elev"), 0.0));
			TargetState->RudCmd = static_cast<float>(GetNum(TEXT("rud"), 0.0));
			TargetState->PropRpm = static_cast<float>(GetNum(TEXT("rpm"), 6500.0));
			TargetState->TimeSincePacketSec = 0.0f;

			if (bTeleport && TargetActor)
			{
				UpdateRivalActorPose(TargetActor, *TargetState, 0.0f, true);
			}
		}
	}

	bRivalsConnected = true;
	if (UWorld* World = GetWorld())
	{
		LastRivalRxWorldTime = World->GetTimeSeconds();
	}
	LastStatusMessage = FString::Printf(TEXT("LIVE 6-DoF: %s"), *ActiveScenarioName);
}

void ATalonLockOnMissionManager::PollDetectorPackets()
{
	if (!DetectorRxSocket) return;
	uint32 Pending = 0;
	TArray<uint8> Buf;
	FString LatestJson;
	bool bGotAny = false;
	while (DetectorRxSocket->HasPendingData(Pending))
	{
		const int32 Cap = FMath::Clamp(static_cast<int32>(Pending) + 1, 256, 16384);
		Buf.SetNumUninitialized(Cap);
		int32 BytesRead = 0;
		if (DetectorRxSocket->Recv(Buf.GetData(), Cap - 1, BytesRead) && BytesRead > 0)
		{
			Buf[BytesRead] = 0;
			LatestJson = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(Buf.GetData())));
			bGotAny = true;
		}
		else break;
	}
	if (bGotAny)
	{
		ApplyDetectorPacketJson(LatestJson);
	}
}

void ATalonLockOnMissionManager::ApplyDetectorPacketJson(const FString& JsonPayload)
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

	DetectorState.bConnected = true;
	if (UWorld* World = GetWorld()) DetectorState.LastRxWorldTime = World->GetTimeSeconds();
	DetectorState.SimTimeSec = GetNum(TEXT("t"), DetectorState.SimTimeSec);
	DetectorState.FrameSeq = static_cast<int32>(GetNum(TEXT("frame_seq"), DetectorState.FrameSeq));
	DetectorState.DetectorSource = GetStr(TEXT("detector_source"), DetectorState.DetectorSource);
	DetectorState.ControlMode = GetStr(TEXT("control_mode"), TEXT("AUTONOMOUS")).ToUpper();
	DetectorState.FsmState = GetStr(TEXT("fsm_state"), TEXT("SEARCH")).ToUpper();
	DetectorState.TargetId = GetStr(TEXT("target_id"), TEXT("rival_1"));
	DetectorState.LastLockedId = GetStr(TEXT("last_locked_id"), DetectorState.LastLockedId);
	DetectorState.ServerClockStr = GetStr(TEXT("server_clock"), TalonLockOnUtil::FormatServerClockUtc());

	bool bDet = false;
	Root->TryGetBoolField(TEXT("detected"), bDet);
	DetectorState.bDetected = bDet;
	DetectorState.Confidence = static_cast<float>(GetNum(TEXT("confidence"), 0.0));
	DetectorState.LatencyMs = static_cast<float>(GetNum(TEXT("latency_ms"), 0.0));
	DetectorState.ErrEx = static_cast<float>(GetNum(TEXT("err_ex"), 0.0));
	DetectorState.ErrEy = static_cast<float>(GetNum(TEXT("err_ey"), 0.0));
	DetectorState.LockSec = static_cast<float>(GetNum(TEXT("lock_sec"), 0.0));
	DetectorState.RequiredLockSec = static_cast<float>(GetNum(TEXT("required_lock_sec"), 4.0));
	DetectorState.LocksConfirmed = static_cast<int32>(GetNum(TEXT("locks_confirmed"), DetectorState.LocksConfirmed));
	DetectorState.PacketSentCount = static_cast<int32>(GetNum(TEXT("packet_sent_count"), DetectorState.PacketSentCount));

	const TArray<TSharedPtr<FJsonValue>>* AhArr = nullptr;
	if (Root->TryGetArrayField(TEXT("ah_box_uv"), AhArr) && AhArr && AhArr->Num() >= 4)
	{
		DetectorState.AhMinUv = FVector2D(
			FMath::Clamp((*AhArr)[0]->AsNumber(), 0.0, 1.0),
			FMath::Clamp((*AhArr)[1]->AsNumber(), 0.0, 1.0));
		DetectorState.AhMaxUv = FVector2D(
			FMath::Clamp((*AhArr)[2]->AsNumber(), 0.0, 1.0),
			FMath::Clamp((*AhArr)[3]->AsNumber(), 0.0, 1.0));
	}
	else if (!bDet)
	{
		DetectorState.AhMinUv = FVector2D::ZeroVector;
		DetectorState.AhMaxUv = FVector2D::ZeroVector;
	}

	const TArray<TSharedPtr<FJsonValue>>* PredArr = nullptr;
	if (Root->TryGetArrayField(TEXT("predicted_uv"), PredArr) && PredArr && PredArr->Num() >= 2)
	{
		DetectorState.PredictedUv = FVector2D((*PredArr)[0]->AsNumber(), (*PredArr)[1]->AsNumber());
		DetectorState.bHasPredictedUv = true;
	}
	else
	{
		DetectorState.bHasPredictedUv = false;
	}

	DetectorState.ScanMode = GetStr(TEXT("scan_mode"), TEXT("FULL"));
	DetectorState.ScanTileIdx = static_cast<int32>(GetNum(TEXT("scan_tile_idx"), -1));
	DetectorState.ScanTileCount = FMath::Max(1, static_cast<int32>(GetNum(TEXT("scan_tile_count"), 1)));
	const TArray<TSharedPtr<FJsonValue>>* GridArr = nullptr;
	if (Root->TryGetArrayField(TEXT("scan_grid"), GridArr) && GridArr && GridArr->Num() >= 2)
	{
		DetectorState.ScanGridCols = FMath::Max(1, static_cast<int32>((*GridArr)[0]->AsNumber()));
		DetectorState.ScanGridRows = FMath::Max(1, static_cast<int32>((*GridArr)[1]->AsNumber()));
	}
	else
	{
		DetectorState.ScanGridCols = 1;
		DetectorState.ScanGridRows = 1;
	}
	const TArray<TSharedPtr<FJsonValue>>* TileUvArr = nullptr;
	if (Root->TryGetArrayField(TEXT("scan_tile_uv"), TileUvArr) && TileUvArr && TileUvArr->Num() >= 4)
	{
		DetectorState.ScanTileMinUv = FVector2D(
			FMath::Clamp((*TileUvArr)[0]->AsNumber(), 0.0, 1.0),
			FMath::Clamp((*TileUvArr)[1]->AsNumber(), 0.0, 1.0));
		DetectorState.ScanTileMaxUv = FVector2D(
			FMath::Clamp((*TileUvArr)[2]->AsNumber(), 0.0, 1.0),
			FMath::Clamp((*TileUvArr)[3]->AsNumber(), 0.0, 1.0));
	}
	else
	{
		DetectorState.ScanTileMinUv = FVector2D::ZeroVector;
		DetectorState.ScanTileMaxUv = FVector2D(1.0, 1.0);
	}
}

void ATalonLockOnMissionManager::ResetBuiltinFlight()
{
	StandbyPreviewTimeSec = 0.0;
	BuiltinOwnPosM = FVector(0.0, 0.0, 100.0);
	BuiltinOwnHeadingDeg = 0.0f;
	BuiltinOwnPitchDeg = 1.5f;
	BuiltinOwnRollDeg = 0.0f;
	BuiltinOwnSpeedMps = 16.6f;
	BuiltinOwnVelMps = FVector(16.6, 0.0, 0.0);

	BuiltinR1PosM = FVector(16.0, 1.5, 98.5);
	BuiltinR1HdgDeg = 0.0f;
	BuiltinR1PitchDeg = 1.5f;
	BuiltinR1RollDeg = 0.0f;
	BuiltinR1WpIdx = 0;

	// Keep blue/yellow Rival 2 inside the initial forward camera frame with safe spacing from Rival 1.
	BuiltinR2PosM = FVector(30.0, 6.0, 100.5);
	BuiltinR2HdgDeg = 0.0f;
	BuiltinR2PitchDeg = 1.5f;
	BuiltinR2RollDeg = 0.0f;
	BuiltinR2WpIdx = 0;

	BuiltinTargetId = TEXT("rival_1");
	BuiltinLastLockedId.Empty();
	BuiltinLockTimerSec = 0.0f;
	BuiltinLocksConfirmed = 0;
	bBuiltinChaseInit = false;

	OwnTrailPtsCm.Reset();
	Rival1TrailPtsCm.Reset();
	Rival2TrailPtsCm.Reset();

	Rival1State.bActive = true;
	Rival1State.bPoseInitialized = false;
	Rival2State.bActive = bPreviewRival2Visible;
	Rival2State.bPoseInitialized = false;

	StepStandbyAirbornePreview(0.0f);
	LastStatusMessage = TEXT("Dual-Aircraft Airborne Flight Reset");
}

void ATalonLockOnMissionManager::StepBuiltinRivalKinematic(
	FVector& PosM, float& HdgDeg, float& PitchDeg, float& RollDeg, int32& WpIdx,
	const TArray<FVector2D>& Wps, float BaseAltM, float SpeedMps, float WeaveAmpDeg, float WeaveFreq,
	float DeltaSeconds, FRivalNetState& OutState, AActor* RivalActor)
{
	const float Dt = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
	if (Wps.Num() > 0 && Dt > 0.0f)
	{
		const FVector2D Wp = Wps[WpIdx % Wps.Num()];
		if (FVector2D::Distance(FVector2D(PosM.X, PosM.Y), Wp) < 75.0)
		{
			WpIdx = (WpIdx + 1) % Wps.Num();
		}
		const FVector2D CurWp = Wps[WpIdx % Wps.Num()];
		float DesHdg = FMath::RadiansToDegrees(FMath::Atan2(CurWp.Y - PosM.Y, CurWp.X - PosM.X));
		DesHdg += WeaveAmpDeg * FMath::Sin(static_cast<float>(StandbyPreviewTimeSec) * WeaveFreq);

		const float HdgErr = FMath::FindDeltaAngleDegrees(HdgDeg, DesHdg);
		const float TargetRoll = FMath::Clamp(HdgErr * 0.95f, -26.0f, 26.0f);
		const float RollAlpha = 1.0f - FMath::Exp(-5.5f * Dt);
		RollDeg = FMath::Lerp(RollDeg, TargetRoll, RollAlpha);

		// Coordinated fixed-wing turn kinematics: psi_dot = (g / v) * tan(roll)
		const float YawRateRad = (9.80665f / FMath::Max(10.0f, SpeedMps)) * FMath::Tan(FMath::DegreesToRadians(RollDeg));
		HdgDeg = FMath::UnwindDegrees(HdgDeg + FMath::RadiansToDegrees(YawRateRad) * Dt);

		const float DesAlt = BaseAltM + 9.0f * FMath::Sin(static_cast<float>(StandbyPreviewTimeSec) * 0.24f);
		const float TargetPitch = FMath::Clamp(1.5f + (DesAlt - static_cast<float>(PosM.Z)) * 0.45f, -9.0f, 11.0f);
		PitchDeg = FMath::Lerp(PitchDeg, TargetPitch, 1.0f - FMath::Exp(-4.5f * Dt));

		const float HdgRad = FMath::DegreesToRadians(HdgDeg);
		const float PitchRad = FMath::DegreesToRadians(PitchDeg);
		const FVector Dir(FMath::Cos(PitchRad) * FMath::Cos(HdgRad), FMath::Cos(PitchRad) * FMath::Sin(HdgRad), FMath::Sin(PitchRad));
		PosM += Dir * static_cast<double>(SpeedMps * Dt);
		PosM.Z = FMath::Clamp(PosM.Z, 45.0, 155.0);
		OutState.VelCmPerSec = Dir * static_cast<double>(SpeedMps * 100.0f);
	}
	else
	{
		const float HdgRad = FMath::DegreesToRadians(HdgDeg);
		OutState.VelCmPerSec = FVector(FMath::Cos(HdgRad), FMath::Sin(HdgRad), 0.0) * static_cast<double>(SpeedMps * 100.0f);
	}

	OutState.Maneuver = FString::Printf(TEXT("AIRBORNE WP%d"), WpIdx + 1);
	OutState.AnchorLocCm = OriginWorldCm + PosM * 100.0;
	OutState.TargetQuat = FRotator(PitchDeg, HdgDeg, RollDeg).Quaternion();
	OutState.SpeedMps = SpeedMps;
	OutState.AilCmd = FMath::Clamp(RollDeg / 30.0f, -1.0f, 1.0f);
	OutState.ElevCmd = FMath::Clamp((PitchDeg - 1.5f) / 14.0f, -1.0f, 1.0f);
	OutState.RudCmd = FMath::Clamp(RollDeg / 90.0f, -0.35f, 0.35f);
	OutState.PropRpm = 6400.0f;
	OutState.TimeSincePacketSec = 0.0f;
	// Built-in kinematics already integrate smoothly at full render framerate — snap directly to avoid double-Lerp lag!
	UpdateRivalActorPose(RivalActor, OutState, Dt, true);
}

void ATalonLockOnMissionManager::UpdateBuiltinChaseCamera(float DeltaSeconds, bool bSnap)
{
	AActor* Chase = ChaseCameraActor.Get();
	if (!MainAircraft || !Chase) return;

	const FVector AcLoc = MainAircraft->GetActorLocation();
	const float TargetYaw = MainAircraft->GetActorRotation().Yaw;
	if (!bBuiltinChaseInit || bSnap || DeltaSeconds <= 0.0f)
	{
		BuiltinChaseYawDeg = TargetYaw;
		bBuiltinChaseInit = true;
	}
	else
	{
		const float DeltaYaw = FMath::FindDeltaAngleDegrees(BuiltinChaseYawDeg, TargetYaw);
		const float Alpha = 1.0f - FMath::Exp(-4.5f * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f));
		BuiltinChaseYawDeg += DeltaYaw * Alpha;
	}

	const float YawRad = FMath::DegreesToRadians(BuiltinChaseYawDeg);
	const FVector HorizFwd(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0);
	const FVector CamLoc = AcLoc - HorizFwd * 340.0 + FVector(0.0, 0.0, 105.0);
	const FVector LookPt = AcLoc + HorizFwd * 90.0 + FVector(0.0, 0.0, 12.0);
	Chase->SetActorLocationAndRotation(CamLoc, (LookPt - CamLoc).Rotation(), false, nullptr, ETeleportType::TeleportPhysics);
}

void ATalonLockOnMissionManager::StepStandbyAirbornePreview(float DeltaSeconds)
{
	const float Dt = bStandbyPreviewMoving ? FMath::Clamp(DeltaSeconds, 0.0f, 0.1f) : 0.0f;
	StandbyPreviewTimeSec += static_cast<double>(Dt);

	static const TArray<FVector2D> R1Wps = {
		FVector2D(430.0, 0.0), FVector2D(530.0, 150.0), FVector2D(430.0, 290.0),
		FVector2D(-30.0, 290.0), FVector2D(-120.0, 150.0), FVector2D(-30.0, 0.0)
	};
	static const TArray<FVector2D> R2Wps = {
		FVector2D(470.0, 65.0), FVector2D(560.0, 200.0), FVector2D(460.0, 330.0),
		FVector2D(-10.0, 330.0), FVector2D(-100.0, 200.0), FVector2D(-10.0, 65.0)
	};

	// 1. Fly Rival 1 (Crimson Red) and optional Rival 2 (Cobalt Blue) with natural dogfight S-turns & gentle climbs/dives
	Rival1State.bActive = true;
	StepBuiltinRivalKinematic(BuiltinR1PosM, BuiltinR1HdgDeg, BuiltinR1PitchDeg, BuiltinR1RollDeg, BuiltinR1WpIdx,
		R1Wps, 98.5f, 15.5f, 16.0f, 0.34f, Dt, Rival1State, Rival1Aircraft);

	Rival2State.bActive = bPreviewRival2Visible;
	if (Rival2State.bActive)
	{
		StepBuiltinRivalKinematic(BuiltinR2PosM, BuiltinR2HdgDeg, BuiltinR2PitchDeg, BuiltinR2RollDeg, BuiltinR2WpIdx,
			R2Wps, 101.0f, 15.2f, 18.0f, 0.28f, Dt, Rival2State, Rival2Aircraft);
	}
	else if (Rival2Aircraft)
	{
		Rival2Aircraft->SetActorHiddenInGame(true);
	}

	// 2. Fly OUR Talon 1400 actively in 3D pursuit of the selected rival (when external JSBSim isn't connected)!
	const bool bOwnExternal = FlightBridge && FlightBridge->IsBridgeConnected();
	if (!bOwnExternal && MainAircraft)
	{
		if (BuiltinTargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) && !Rival2State.bActive)
		{
			BuiltinTargetId = TEXT("rival_1");
		}
		const FVector TgtPosM = BuiltinTargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? BuiltinR2PosM : BuiltinR1PosM;
		const float TgtHdgDeg = BuiltinTargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? BuiltinR2HdgDeg : BuiltinR1HdgDeg;
		const float TgtSpdMps = BuiltinTargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? 15.2f : 15.5f;

		if (Dt > 0.0f)
		{
			const float TgtRad = FMath::DegreesToRadians(TgtHdgDeg);
			const FVector2D TgtFwd(FMath::Cos(TgtRad), FMath::Sin(TgtRad));
			const FVector2D Rel2D(TgtPosM.X - BuiltinOwnPosM.X, TgtPosM.Y - BuiltinOwnPosM.Y);
			const double Dist2D = Rel2D.Size();
			const double Along = FVector2D::DotProduct(Rel2D, TgtFwd);

			// Smoothly blend lead distance and target speed continuously (eliminates step twitch at 28-30 m)
			const double FarAlpha = FMath::Clamp((Dist2D - 14.0) / 24.0, 0.0, 1.0);
			const double LeadM = FMath::Lerp(4.2, 14.0, FarAlpha);
			const FVector2D Aim2D = FVector2D(TgtPosM.X, TgtPosM.Y) + TgtFwd * LeadM;
			const float DesHdg = FMath::RadiansToDegrees(FMath::Atan2(Aim2D.Y - BuiltinOwnPosM.Y, Aim2D.X - BuiltinOwnPosM.X));
			const float HdgErr = FMath::FindDeltaAngleDegrees(BuiltinOwnHeadingDeg, DesHdg);

			const float TargetRoll = FMath::Clamp(HdgErr * 1.05f, -32.0f, 32.0f);
			BuiltinOwnRollDeg = FMath::Lerp(BuiltinOwnRollDeg, TargetRoll, 1.0f - FMath::Exp(-5.5f * Dt));

			const float YawRateRad = (9.80665f / FMath::Max(11.0f, BuiltinOwnSpeedMps)) * FMath::Tan(FMath::DegreesToRadians(BuiltinOwnRollDeg));
			BuiltinOwnHeadingDeg = FMath::UnwindDegrees(BuiltinOwnHeadingDeg + FMath::RadiansToDegrees(YawRateRad) * Dt);

			// Hold +1.15 m above rival so the fixed -10 deg IMX477 nose camera centers the rival dead in AV!
			const float DesAlt = FMath::Clamp(static_cast<float>(TgtPosM.Z) + 1.15f, 45.0f, 155.0f);
			const float TargetPitch = FMath::Clamp(1.5f + (DesAlt - static_cast<float>(BuiltinOwnPosM.Z)) * 0.55f, -8.5f, 11.0f);
			BuiltinOwnPitchDeg = FMath::Lerp(BuiltinOwnPitchDeg, TargetPitch, 1.0f - FMath::Exp(-5.0f * Dt));

			// Smoothly regulate airspeed to hold ~7.8 m behind rival (~7.2% apparent span, zero overshoot!)
			const float CloseSpd = FMath::Clamp(TgtSpdMps + static_cast<float>(Along - 7.8) * 0.42f, 13.6f, 20.4f);
			const float TargetSpd = FMath::Lerp(CloseSpd, 20.6f, static_cast<float>(FarAlpha));
			BuiltinOwnSpeedMps = FMath::Lerp(BuiltinOwnSpeedMps, TargetSpd, 1.0f - FMath::Exp(-2.4f * Dt));

			const float HdgRad = FMath::DegreesToRadians(BuiltinOwnHeadingDeg);
			const float PitchRad = FMath::DegreesToRadians(BuiltinOwnPitchDeg);
			const FVector Dir(FMath::Cos(PitchRad) * FMath::Cos(HdgRad), FMath::Cos(PitchRad) * FMath::Sin(HdgRad), FMath::Sin(PitchRad));
			BuiltinOwnVelMps = Dir * static_cast<double>(BuiltinOwnSpeedMps);
			BuiltinOwnPosM += BuiltinOwnVelMps * static_cast<double>(Dt);
			BuiltinOwnPosM.Z = FMath::Clamp(BuiltinOwnPosM.Z, 40.0, 160.0);
		}

		const FVector OwnLocCm = OriginWorldCm + BuiltinOwnPosM * 100.0;
		const FRotator OwnRot(BuiltinOwnPitchDeg, BuiltinOwnHeadingDeg, BuiltinOwnRollDeg);
		MainAircraft->SetActorLocationAndRotation(OwnLocCm, OwnRot, false, nullptr,
			Dt <= 0.0f ? ETeleportType::TeleportPhysics : ETeleportType::None);

		// Animate Ownship ailerons, V-tail, and spinning propeller!
		if (UTalonControlsComponent* Controls = MainControlsComp.Get())
		{
			const float Nz = 1.0f / FMath::Max(0.45f, FMath::Cos(FMath::DegreesToRadians(BuiltinOwnRollDeg)));
			Controls->SetLiveFlightTelemetry(
				true, 0, static_cast<float>(StandbyPreviewTimeSec),
				BuiltinOwnSpeedMps * 3.6f, BuiltinOwnSpeedMps, static_cast<float>(BuiltinOwnPosM.Z),
				Nz, 1.5f, BuiltinOwnRollDeg, BuiltinOwnPitchDeg, BuiltinOwnHeadingDeg,
				6600.0f, 0.45f,
				FMath::Clamp(BuiltinOwnRollDeg / 32.0f, -1.0f, 1.0f),
				FMath::Clamp((BuiltinOwnPitchDeg - 1.5f) / 14.0f, -1.0f, 1.0f),
				FMath::Clamp(BuiltinOwnRollDeg / 95.0f, -0.35f, 0.35f),
				TEXT("BUILTIN AIRBORNE"));
		}
		UpdateBuiltinChaseCamera(Dt, Dt <= 0.0f);
		ActiveScenarioName = TEXT("BUILTIN AIRBORNE FLIGHT");
	}
}

bool ATalonLockOnMissionManager::IsLiveJsbsimProcessRunning() const
{
	return LiveRunnerProc.IsValid() && FPlatformProcess::IsProcRunning(const_cast<FProcHandle&>(LiveRunnerProc));
}

void ATalonLockOnMissionManager::StopLiveJsbsimProcess()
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

void ATalonLockOnMissionManager::ToggleLiveJsbsimProcess()
{
	if (IsLiveJsbsimProcessRunning())
	{
		StopLiveJsbsimProcess();
		LastStatusMessage = TEXT("Stopped JSBSim + CV runner (returned to built-in flight)");
		return;
	}

	const FString ProjDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
#if PLATFORM_WINDOWS
	const FString PyExe = FPaths::Combine(ProjDir, TEXT("Sim/.venv/Scripts/python.exe"));
#else
	const FString PyExe = FPaths::Combine(ProjDir, TEXT("Sim/.venv/bin/python"));
#endif
	const FString ScriptPath = FPaths::Combine(ProjDir, TEXT("Sim/lockon_mission_runner.py"));

	if (!FPaths::FileExists(PyExe) || !FPaths::FileExists(ScriptPath))
	{
		LastStatusMessage = TEXT("Missing Sim/.venv python — run ./Sim/run_lockon_mission.sh in terminal");
		return;
	}

	const TCHAR* TileArg = TEXT("3x3");
	switch (TileScanMode)
	{
	case ETalonTileScanMode::Off:     TileArg = TEXT("off"); break;
	case ETalonTileScanMode::Grid2x2: TileArg = TEXT("2x2"); break;
	case ETalonTileScanMode::Grid3x3: TileArg = TEXT("3x3"); break;
	case ETalonTileScanMode::Grid4x3: TileArg = TEXT("4x3"); break;
	}
	const FString Scen = bPreviewRival2Visible ? TEXT("dual_rival_swap --rivals 2 --duration 120") : TEXT("tail_chase --rivals 1 --duration 120");
	const FString Args = bUseExternalAiDetector
		? FString::Printf(TEXT("\"%s\" --scenario %s --detector external --external-det-port %d --tile-grid %s --tile-overlap 0.20"), *ScriptPath, *Scen, ExternalAiDetPort, TileArg)
		: FString::Printf(TEXT("\"%s\" --scenario %s --detector vision --tile-grid %s --tile-overlap 0.20"), *ScriptPath, *Scen, TileArg);

	LiveRunnerProc = FPlatformProcess::CreateProc(*PyExe, *Args, true, true, true, nullptr, 0, *ProjDir, nullptr);
	if (LiveRunnerProc.IsValid())
	{
		LastStatusMessage = bUseExternalAiDetector
			? FString::Printf(TEXT("Started LIVE JSBSim 6-DoF + EXTERNAL AI (listening UDP %d)"), ExternalAiDetPort)
			: TEXT("Started LIVE JSBSim 6-DoF + KTR CV (connecting...)");
	}
	else
	{
		LastStatusMessage = TEXT("Could not launch Python — run ./Sim/run_lockon_mission.sh in terminal");
	}
}

void ATalonLockOnMissionManager::ToggleDetectorSourceMode()
{
	bUseExternalAiDetector = !bUseExternalAiDetector;
	if (IsLiveJsbsimProcessRunning())
	{
		StopLiveJsbsimProcess();
		ToggleLiveJsbsimProcess();
	}
	else
	{
		LastStatusMessage = bUseExternalAiDetector
			? FString::Printf(TEXT("Detector mode: EXTERNAL AI (UDP %d) — press Start JSBSim 6-DoF"), ExternalAiDetPort)
			: TEXT("Detector mode: BUILT-IN KTR CV");
	}
	UpdateUiWidgets();
}

bool ATalonLockOnMissionManager::GetCameraOpticalTransform(FTransform& OutTransform, double& OutPrewarpHFovDeg) const
{
	OutPrewarpHFovDeg = static_cast<double>(PrewarpHFovDeg);

	if (const USceneCaptureComponent2D* Cap = NoseSceneCapture.Get())
	{
		OutTransform = Cap->GetComponentTransform();
		if (Cap->FOVAngle > 5.0f && Cap->FOVAngle < 175.0f) OutPrewarpHFovDeg = static_cast<double>(Cap->FOVAngle);
		return true;
	}
	if (NosePlayerCameraActor)
	{
		if (UCameraComponent* Cam = NosePlayerCameraActor->FindComponentByClass<UCameraComponent>())
		{
			FMinimalViewInfo View;
			Cam->GetCameraView(0.0f, View);
			OutTransform = FTransform(View.Rotation, View.Location, FVector::OneVector);
			if (View.FOV > 5.0f && View.FOV < 175.0f) OutPrewarpHFovDeg = static_cast<double>(View.FOV);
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

FVector2D ATalonLockOnMissionManager::ApplyForwardShaderDistortionUv(
	const FVector2D& DistUv, double DistortionAspect, double InDistEnable, double InDistScale, double InDistK1, double InDistK2)
{
	const double EffEnable = FMath::Clamp(InDistEnable, 0.0, 1.0);
	if (EffEnable <= 1e-4) return DistUv;

	const double SafeAspect = FMath::Max(0.1, DistortionAspect);
	const double Px = (DistUv.X - 0.5) * 2.0;
	const double Py = (DistUv.Y - 0.5) * 2.0;
	const double A0 = (1.0 - EffEnable) + EffEnable * InDistScale;
	const double A1 = EffEnable * InDistK1;
	const double A2 = EffEnable * InDistK2;

	const double R2 = Px * Px + (Py / SafeAspect) * (Py / SafeAspect);
	const double Factor = A0 + A1 * R2 + A2 * R2 * R2;
	return FVector2D((Px * Factor) * 0.5 + 0.5, (Py * Factor) * 0.5 + 0.5);
}

FVector2D ATalonLockOnMissionManager::InvertShaderDistortionUv(
	const FVector2D& UndistUv, double DistortionAspect, double InDistEnable, double InDistScale, double InDistK1, double InDistK2)
{
	const double EffEnable = FMath::Clamp(InDistEnable, 0.0, 1.0);
	if (EffEnable <= 1e-4) return UndistUv;

	const double SafeAspect = FMath::Max(0.1, DistortionAspect);
	const double Wx = (UndistUv.X - 0.5) * 2.0;
	const double Wy = (UndistUv.Y - 0.5) * 2.0;
	const double A0 = (1.0 - EffEnable) + EffEnable * InDistScale;
	const double A1 = EffEnable * InDistK1;
	const double A2 = EffEnable * InDistK2;

	const double Rw = FMath::Sqrt(Wx * Wx + (Wy / SafeAspect) * (Wy / SafeAspect));
	const double R = TalonLockOnUtil::SolveInverseRadialRadius(Rw, A0, A1, A2);
	const double R2 = R * R;
	const double Factor = FMath::Max(1e-4, A0 + A1 * R2 + A2 * R2 * R2);
	return FVector2D((Wx / Factor) * 0.5 + 0.5, (Wy / Factor) * 0.5 + 0.5);
}

FVector2D ATalonLockOnMissionManager::MapSensorUvToViewportUv(const FVector2D& SensorUv) const
{
	UWorld* World = GetWorld();
	APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	if (!PC) return SensorUv;
	int32 VpW = 0, VpH = 0;
	PC->GetViewportSize(VpW, VpH);
	if (VpW <= 16 || VpH <= 16) return SensorUv;

	const double NativeAspect = static_cast<double>(FMath::Max(1, NativeImageWidth)) / static_cast<double>(FMath::Max(1, NativeImageHeight));
	const double VpAspect = static_cast<double>(VpW) / static_cast<double>(VpH);

	// Check if the active nose camera enforces black-bar aspect-ratio constraints
	bool bConstrained = false;
	double ConstrainedAspect = NativeAspect;
	if (NosePlayerCameraActor)
	{
		if (const UCameraComponent* Cam = NosePlayerCameraActor->FindComponentByClass<UCameraComponent>())
		{
			bConstrained = Cam->bConstrainAspectRatio;
			if (Cam->AspectRatio > 0.1f) ConstrainedAspect = static_cast<double>(Cam->AspectRatio);
		}
	}

	if (bConstrained)
	{
		// Map 4:3 sensor UV into the letterboxed / pillarboxed active region of the viewport
		if (VpAspect > ConstrainedAspect + 1e-3)
		{
			const double ActiveW = ConstrainedAspect / VpAspect;
			const double MarginU = (1.0 - ActiveW) * 0.5;
			return FVector2D(MarginU + SensorUv.X * ActiveW, SensorUv.Y);
		}
		if (VpAspect < ConstrainedAspect - 1e-3)
		{
			const double ActiveH = VpAspect / ConstrainedAspect;
			const double MarginV = (1.0 - ActiveH) * 0.5;
			return FVector2D(SensorUv.X, MarginV + SensorUv.Y * ActiveH);
		}
		return SensorUv;
	}

	if (FMath::Abs(VpAspect - NativeAspect) < 1e-3) return SensorUv;

	// Unconstrained viewport (e.g. 16:9 PIE): un-distort 4:3 sensor UV -> rescale NDC -> re-distort onto viewport
	const FVector2D UndistSensor = ApplyForwardShaderDistortionUv(SensorUv, SensorAspectRatio, DistEnable, DistScale, DistK1, DistK2);
	double Wx = (UndistSensor.X - 0.5) * 2.0;
	double Wy = (UndistSensor.Y - 0.5) * 2.0;

	// UE default AspectRatio_MaintainXFOV preserves horizontal FOV -> vertical NDC scales by VpAspect / NativeAspect
	Wy *= (VpAspect / NativeAspect);

	const FVector2D UndistVp(Wx * 0.5 + 0.5, Wy * 0.5 + 0.5);
	return InvertShaderDistortionUv(UndistVp, SensorAspectRatio, DistEnable, DistScale, DistK1, DistK2);
}

void ATalonLockOnMissionManager::MapSensorBoxToViewportUv(
	const FVector2D& SensorMinUv, const FVector2D& SensorMaxUv, FVector2D& OutVpMinUv, FVector2D& OutVpMaxUv) const
{
	const double MidU = (SensorMinUv.X + SensorMaxUv.X) * 0.5;
	const double MidV = (SensorMinUv.Y + SensorMaxUv.Y) * 0.5;
	const FVector2D Samples[8] = {
		FVector2D(SensorMinUv.X, SensorMinUv.Y), FVector2D(SensorMaxUv.X, SensorMinUv.Y),
		FVector2D(SensorMinUv.X, SensorMaxUv.Y), FVector2D(SensorMaxUv.X, SensorMaxUv.Y),
		FVector2D(MidU, SensorMinUv.Y),          FVector2D(MidU, SensorMaxUv.Y),
		FVector2D(SensorMinUv.X, MidV),          FVector2D(SensorMaxUv.X, MidV)
	};
	double MinU = DBL_MAX, MinV = DBL_MAX, MaxU = -DBL_MAX, MaxV = -DBL_MAX;
	for (const FVector2D& S : Samples)
	{
		const FVector2D P = MapSensorUvToViewportUv(S);
		MinU = FMath::Min(MinU, P.X); MinV = FMath::Min(MinV, P.Y);
		MaxU = FMath::Max(MaxU, P.X); MaxV = FMath::Max(MaxV, P.Y);
	}
	OutVpMinUv = FVector2D(FMath::Clamp(MinU, 0.0, 1.0), FMath::Clamp(MinV, 0.0, 1.0));
	OutVpMaxUv = FVector2D(FMath::Clamp(MaxU, 0.0, 1.0), FMath::Clamp(MaxV, 0.0, 1.0));
}

void ATalonLockOnMissionManager::ProjectWorldPoint(
	const FVector& WorldPointCm, const FTransform& CamTx, double InPrewarpHFovDeg, double RenderAspect,
	double DistortionAspect, double InDistEnable, double InDistScale, double InDistK1, double InDistK2,
	FVector& OutCamRelM, FVector2D& OutUndistUv, FVector2D& OutDistUv, bool& bOutInFront)
{
	const FVector LocalCm = CamTx.InverseTransformPosition(WorldPointCm);
	OutCamRelM = LocalCm * 0.01;
	bOutInFront = LocalCm.X > 1.0;
	if (!bOutInFront)
	{
		OutUndistUv = FVector2D(-1.0, -1.0);
		OutDistUv = FVector2D(-1.0, -1.0);
		return;
	}

	const double SafeAspect = FMath::Max(0.1, RenderAspect);
	const double TanHalfH = FMath::Tan(FMath::DegreesToRadians(InPrewarpHFovDeg * 0.5));
	const double TanHalfV = TanHalfH / SafeAspect;
	const double Wx = (LocalCm.Y / LocalCm.X) / TanHalfH;
	const double Wy = (-LocalCm.Z / LocalCm.X) / TanHalfV;

	OutUndistUv = FVector2D(Wx * 0.5 + 0.5, Wy * 0.5 + 0.5);
	OutDistUv = InvertShaderDistortionUv(OutUndistUv, DistortionAspect, InDistEnable, InDistScale, InDistK1, InDistK2);
}

bool ATalonLockOnMissionManager::ProjectLiveActorToViewportUv(
	const AActor* Actor, FVector2D& OutCenterUv, FVector2D& OutMinUv, FVector2D& OutMaxUv) const
{
	if (!Actor || Actor->IsHidden()) return false;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return false;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return false;
	int32 VpW = 0, VpH = 0;
	PC->GetViewportSize(VpW, VpH);
	if (VpW <= 16 || VpH <= 16) return false;

	auto ProjOne = [&](const FVector& Pt, FVector2D& OutUv) -> bool
	{
		FVector2D Scr;
		if (!PC->ProjectWorldLocationToScreen(Pt, Scr, true)) return false;
		const FVector2D Undist(Scr.X / static_cast<double>(VpW), Scr.Y / static_cast<double>(VpH));
		OutUv = InvertShaderDistortionUv(Undist, SensorAspectRatio, DistEnable, DistScale, DistK1, DistK2);
		return true;
	};

	const FTransform Tx = Actor->GetActorTransform();
	const bool bCenterOk = ProjOne(Tx.GetLocation(), OutCenterUv);

	const TArray<FVector>& HullPts = GetRivalLocalHullPts(Actor);
	double MinU = DBL_MAX, MinV = DBL_MAX, MaxU = -DBL_MAX, MaxV = -DBL_MAX;
	int32 Hits = 0;
	for (const FVector& LocalPt : HullPts)
	{
		FVector2D Uv;
		if (ProjOne(Tx.TransformPosition(LocalPt), Uv))
		{
			++Hits;
			MinU = FMath::Min(MinU, Uv.X); MinV = FMath::Min(MinV, Uv.Y);
			MaxU = FMath::Max(MaxU, Uv.X); MaxV = FMath::Max(MaxV, Uv.Y);
		}
	}
	if (Hits <= 0) return false;
	if (!bCenterOk) OutCenterUv = FVector2D((MinU + MaxU) * 0.5, (MinV + MaxV) * 0.5);
	OutMinUv = FVector2D(FMath::Clamp(MinU, 0.0, 1.0), FMath::Clamp(MinV, 0.0, 1.0));
	OutMaxUv = FVector2D(FMath::Clamp(MaxU, 0.0, 1.0), FMath::Clamp(MaxV, 0.0, 1.0));
	return (MaxU >= 0.0 && MinU <= 1.0 && MaxV >= 0.0 && MinV <= 1.0);
}

FTalonRivalGroundTruth ATalonLockOnMissionManager::ComputeRivalGroundTruth(
	const AActor* RivalActor, const FRivalNetState& State, const FTransform& CamTx, double PrewarpHFov) const
{
	FTalonRivalGroundTruth GT;
	GT.RivalId = State.Id;
	GT.bActive = State.bActive && (RivalActor != nullptr);
	GT.Maneuver = State.Maneuver;
	if (!GT.bActive) return GT;

	GT.PosUeCm = RivalActor->GetActorLocation();
	GT.PosNedM = (GT.PosUeCm - OriginWorldCm) * 0.01;
	GT.RotDeg = RivalActor->GetActorRotation();
	GT.VelMps = State.VelCmPerSec * 0.01;
	GT.SpeedMps = State.SpeedMps;

	const FVector OwnNedM = MainAircraft ? ((MainAircraft->GetActorLocation() - OriginWorldCm) * 0.01) : FVector::ZeroVector;
	GT.Distance3DM = static_cast<float>((GT.PosNedM - OwnNedM).Size());

	const double NativeAspect = static_cast<double>(FMath::Max(1, NativeImageWidth)) / static_cast<double>(FMath::Max(1, NativeImageHeight));
	FVector2D Undist;
	ProjectWorldPoint(GT.PosUeCm, CamTx, PrewarpHFov, NativeAspect, SensorAspectRatio,
		DistEnable, DistScale, DistK1, DistK2, GT.CameraRelPosM, Undist, GT.CenterUv, GT.bInFront);

	GT.AzimuthDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(GT.CameraRelPosM.Y, GT.CameraRelPosM.X)));
	const double CamH = FMath::Sqrt(GT.CameraRelPosM.X * GT.CameraRelPosM.X + GT.CameraRelPosM.Y * GT.CameraRelPosM.Y);
	GT.ElevationDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(GT.CameraRelPosM.Z, FMath::Max(1e-6, CamH))));

	if (GT.bInFront)
	{
		GT.bInFov = (GT.CenterUv.X >= 0.0 && GT.CenterUv.X <= 1.0 && GT.CenterUv.Y >= 0.0 && GT.CenterUv.Y <= 1.0);
		GT.bInHitZoneAV = (GT.CenterUv.X >= 0.25 && GT.CenterUv.X <= 0.75 && GT.CenterUv.Y >= 0.10 && GT.CenterUv.Y <= 0.90);
	}

	const FTransform RivalTx = RivalActor->GetActorTransform();
	const TArray<FVector>& HullPts = GetRivalLocalHullPts(RivalActor);
	double MinU = DBL_MAX, MinV = DBL_MAX, MaxU = -DBL_MAX, MaxV = -DBL_MAX;
	int32 FrontHits = 0;

	for (const FVector& LocalPt : HullPts)
	{
		FVector CRel; FVector2D CU, CD; bool bF = false;
		ProjectWorldPoint(RivalTx.TransformPosition(LocalPt), CamTx, PrewarpHFov, NativeAspect, SensorAspectRatio,
			DistEnable, DistScale, DistK1, DistK2, CRel, CU, CD, bF);
		if (bF)
		{
			++FrontHits;
			MinU = FMath::Min(MinU, CD.X); MinV = FMath::Min(MinV, CD.Y);
			MaxU = FMath::Max(MaxU, CD.X); MaxV = FMath::Max(MaxV, CD.Y);
		}
	}

	if (FrontHits > 0)
	{
		const bool bOverlaps = (MaxU >= 0.0 && MinU <= 1.0 && MaxV >= 0.0 && MinV <= 1.0);
		GT.bPartiallyInFov = GT.bInFov || bOverlaps;
		GT.bFullyVisible = (FrontHits == HullPts.Num() && MinU >= 0.0 && MinV >= 0.0 && MaxU <= 1.0 && MaxV <= 1.0);
		if (GT.bPartiallyInFov)
		{
			GT.BBoxMinUv = FVector2D(FMath::Clamp(MinU, 0.0, 1.0), FMath::Clamp(MinV, 0.0, 1.0));
			GT.BBoxMaxUv = FVector2D(FMath::Clamp(MaxU, 0.0, 1.0), FMath::Clamp(MaxV, 0.0, 1.0));
			GT.BBoxWidthPct  = static_cast<float>((GT.BBoxMaxUv.X - GT.BBoxMinUv.X) * 100.0);
			GT.BBoxHeightPct = static_cast<float>((GT.BBoxMaxUv.Y - GT.BBoxMinUv.Y) * 100.0);
			GT.BBoxMaxPct    = FMath::Max(GT.BBoxWidthPct, GT.BBoxHeightPct);
		}
	}
	return GT;
}

void ATalonLockOnMissionManager::RunJudgeAudit(float DeltaSeconds, FTalonLockOnSnapshot& Snap)
{
	FTalonDetectorState& Det = DetectorState;
	Det.ServerClockStr = Det.bConnected ? Det.ServerClockStr : TalonLockOnUtil::FormatServerClockUtc();

	// Pick ground truth corresponding to the rival the detector is targeting
	const FTalonRivalGroundTruth& GT = Det.TargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase) ? Snap.Rival2 : Snap.Rival1;

	// Track TEKNOFEST 2026 Sartname 6.1.1 autonomous-entry rule:
	// Aircraft must already be in AUTONOMOUS mode BEFORE target enters AV with >= 5% size!
	const bool bTargetInAvWithSize = GT.bActive && GT.bInHitZoneAV && (GT.BBoxMaxPct >= 5.0f);
	if (bTargetInAvWithSize && !bJudgeWasInAv)
	{
		bJudgeAutonomousAtEntry = Det.ControlMode.Equals(TEXT("AUTONOMOUS"), ESearchCase::IgnoreCase);
	}
	else if (!bTargetInAvWithSize)
	{
		bJudgeAutonomousAtEntry = true;
	}
	bJudgeWasInAv = bTargetInAvWithSize;

	if (!Det.bConnected || !Det.bDetected || !GT.bActive || !GT.bPartiallyInFov)
	{
		Det.bJudgeFrameValid = false;
		Det.JudgeCoveragePct = 0.0f;
		Det.JudgeIoU = 0.0f;
		Det.bJudgeCenterAligned = false;
		Det.bJudgeSize5Pct = GT.BBoxMaxPct >= 5.0f;
		Det.bJudgeSize6Pct = GT.BBoxMaxPct >= 6.0f;
		Det.JudgeContinuousLockSec = 0.0f;
		bJudgeCurrentLockCounted = false;
		Det.JudgeVerdict = Det.bConnected ? TEXT("NO_DETECTION") : TEXT("WAITING_DETECTOR");
		Snap.Detector = Det;
		return;
	}

	const double AhW = FMath::Max(0.0, Det.AhMaxUv.X - Det.AhMinUv.X);
	const double AhH = FMath::Max(0.0, Det.AhMaxUv.Y - Det.AhMinUv.Y);
	const double HhW = FMath::Max(1e-6, GT.BBoxMaxUv.X - GT.BBoxMinUv.X);
	const double HhH = FMath::Max(1e-6, GT.BBoxMaxUv.Y - GT.BBoxMinUv.Y);

	const double InterMinX = FMath::Max(Det.AhMinUv.X, GT.BBoxMinUv.X);
	const double InterMinY = FMath::Max(Det.AhMinUv.Y, GT.BBoxMinUv.Y);
	const double InterMaxX = FMath::Min(Det.AhMaxUv.X, GT.BBoxMaxUv.X);
	const double InterMaxY = FMath::Min(Det.AhMaxUv.Y, GT.BBoxMaxUv.Y);
	const double InterArea = FMath::Max(0.0, InterMaxX - InterMinX) * FMath::Max(0.0, InterMaxY - InterMinY);
	const double AhArea = AhW * AhH;
	const double HhArea = HhW * HhH;
	const double UnionArea = FMath::Max(1e-9, AhArea + HhArea - InterArea);

	Det.JudgeCoveragePct = static_cast<float>((InterArea / HhArea) * 100.0);
	Det.JudgeIoU = static_cast<float>(InterArea / UnionArea);
	Det.bJudgeSize5Pct = (GT.BBoxMaxPct >= 5.0f);
	Det.bJudgeSize6Pct = (GT.BBoxMaxPct >= 6.0f);

	const double AhCx = (Det.AhMinUv.X + Det.AhMaxUv.X) * 0.5;
	const double AhCy = (Det.AhMinUv.Y + Det.AhMaxUv.Y) * 0.5;
	const bool bAhCenterInAv = (AhCx >= 0.25 && AhCx <= 0.75 && AhCy >= 0.10 && AhCy <= 0.90);
	const bool bHhCenterInAh = (GT.CenterUv.X >= Det.AhMinUv.X && GT.CenterUv.X <= Det.AhMaxUv.X
		&& GT.CenterUv.Y >= Det.AhMinUv.Y && GT.CenterUv.Y <= Det.AhMaxUv.Y);
	Det.bJudgeCenterAligned = (FMath::Abs(AhCx - GT.CenterUv.X) <= HhW * 0.5)
		&& (FMath::Abs(AhCy - GT.CenterUv.Y) <= HhH * 0.5);

	const bool bNotRepeatSameTarget = JudgeLastLockedTargetId.IsEmpty()
		|| !JudgeLastLockedTargetId.Equals(GT.RivalId, ESearchCase::IgnoreCase)
		|| !Snap.Rival2.bActive;

	const bool bValidBox = GT.bInHitZoneAV && bAhCenterInAv && bHhCenterInAh
		&& Det.bJudgeCenterAligned && (Det.JudgeCoveragePct >= 90.0f) && Det.bJudgeSize5Pct;

	Det.bJudgeFrameValid = bValidBox && bNotRepeatSameTarget;

	if (Det.bJudgeFrameValid && DeltaSeconds > 0.0f)
	{
		Det.JudgeContinuousLockSec += DeltaSeconds;
		if (Det.JudgeContinuousLockSec >= Det.RequiredLockSec && !bJudgeCurrentLockCounted)
		{
			bJudgeCurrentLockCounted = true;
			++Det.JudgeValidLocks;
			JudgeLastLockedTargetId = GT.RivalId;
		}
		if (!bJudgeAutonomousAtEntry || !Det.ControlMode.Equals(TEXT("AUTONOMOUS"), ESearchCase::IgnoreCase))
		{
			Det.JudgeVerdict = (Det.JudgeContinuousLockSec >= Det.RequiredLockSec) ? TEXT("MANUAL_LOCK_VALID") : TEXT("MANUAL_LOCKING");
		}
		else
		{
			Det.JudgeVerdict = (Det.JudgeContinuousLockSec >= Det.RequiredLockSec) ? TEXT("AUTO_LOCK_VALID") : TEXT("AUTO_LOCKING");
		}
	}
	else
	{
		Det.JudgeContinuousLockSec = 0.0f;
		bJudgeCurrentLockCounted = false;
		if (!GT.bInHitZoneAV) Det.JudgeVerdict = TEXT("OUTSIDE_AV");
		else if (!Det.bJudgeSize5Pct) Det.JudgeVerdict = TEXT("TOO_SMALL_<5%");
		else if (Det.JudgeCoveragePct < 90.0f) Det.JudgeVerdict = TEXT("LOW_COVERAGE_<90%");
		else if (!Det.bJudgeCenterAligned || !bHhCenterInAh) Det.JudgeVerdict = TEXT("CENTER_OFFSET");
		else if (!bNotRepeatSameTarget) Det.JudgeVerdict = TEXT("REPEAT_TARGET_BLOCKED");
		else Det.JudgeVerdict = TEXT("TRACKING");
	}

	Snap.Detector = Det;
}

FTalonLockOnSnapshot ATalonLockOnMissionManager::ComputeSnapshotNow()
{
	ResolveDependencies();
	RefreshDistortionParameters();

	FTalonLockOnSnapshot Snap;
	Snap.ScenarioName = ActiveScenarioName;
	Snap.RandomSeed = ActiveRandomSeed;
	Snap.bOwnshipConnected = FlightBridge ? FlightBridge->IsBridgeConnected() : false;
	Snap.bRivalsConnected = bRivalsConnected;
	Snap.SimTimeSec = Snap.bOwnshipConnected
		? static_cast<double>(FlightBridge->GetLatestSimTimeSec())
		: (bRivalsConnected ? RivalPacketSimTimeSec : StandbyPreviewTimeSec);

	if (MainAircraft)
	{
		Snap.OwnPosNedM = (MainAircraft->GetActorLocation() - OriginWorldCm) * 0.01;
		Snap.OwnRotDeg = MainAircraft->GetActorRotation();
	}
	if (FlightBridge && FlightBridge->IsBridgeConnected())
	{
		Snap.OwnVelMps = FlightBridge->GetCurrentVelocityMps();
		Snap.OwnSpeedMps = FlightBridge->GetCurrentAirspeedMps();
	}
	else
	{
		Snap.OwnVelMps = BuiltinOwnVelMps;
		Snap.OwnSpeedMps = BuiltinOwnSpeedMps;
	}

	if (const UTalonControlsComponent* Controls = MainControlsComp.Get())
	{
		Snap.OwnAileronCmd = Controls->GetCurrentAileronCmd();
		Snap.OwnElevatorCmd = Controls->GetCurrentElevatorCmd();
		Snap.OwnRudderCmd = Controls->GetCurrentRudderCmd();
		Snap.OwnThrottleNorm = Controls->GetCurrentThrottleNorm();
	}
	Snap.MeasuredFps = SmoothedFps;

	Snap.bOwnshipInArena = (Snap.OwnPosNedM.X >= ArenaNorthBoundsM.X && Snap.OwnPosNedM.X <= ArenaNorthBoundsM.Y
		&& Snap.OwnPosNedM.Y >= ArenaEastBoundsM.X && Snap.OwnPosNedM.Y <= ArenaEastBoundsM.Y
		&& Snap.OwnPosNedM.Z >= ArenaAltBoundsM.X && Snap.OwnPosNedM.Z <= ArenaAltBoundsM.Y);

	FTransform CamTx;
	double PrewarpHFov = static_cast<double>(PrewarpHFovDeg);
	if (GetCameraOpticalTransform(CamTx, PrewarpHFov))
	{
		Snap.Rival1 = ComputeRivalGroundTruth(Rival1Aircraft, Rival1State, CamTx, PrewarpHFov);
		Snap.Rival2 = ComputeRivalGroundTruth(Rival2Aircraft, Rival2State, CamTx, PrewarpHFov);
	}

	Snap.Detector = DetectorState;
	return Snap;
}

void ATalonLockOnMissionManager::SendGroundTruthUdp(const FTalonLockOnSnapshot& S)
{
	if (!bEnableGroundTruthUdpOut || !GtTxSocket || !GtTxAddr.IsValid()) return;

	auto FormatRivalJson = [](const FTalonRivalGroundTruth& R) -> FString
	{
		return FString::Printf(
			TEXT("{\"id\":\"%s\",\"active\":%s,\"maneuver\":\"%s\",\"n\":%.3f,\"e\":%.3f,\"alt\":%.3f,\"vn\":%.3f,\"ve\":%.3f,\"vu\":%.3f,\"roll\":%.2f,\"pitch\":%.2f,\"yaw\":%.2f,\"speed_mps\":%.2f,\"dist_3d\":%.2f,\"az_deg\":%.2f,\"el_deg\":%.2f,\"in_front\":%s,\"in_fov\":%s,\"partially_in_fov\":%s,\"fully_visible\":%s,\"in_av\":%s,\"center_uv\":[%.5f,%.5f],\"hh_box_uv\":[%.5f,%.5f,%.5f,%.5f],\"bbox_w_pct\":%.2f,\"bbox_h_pct\":%.2f,\"bbox_max_pct\":%.2f}"),
			*TalonLockOnUtil::EscapeJson(R.RivalId),
			R.bActive ? TEXT("true") : TEXT("false"),
			*TalonLockOnUtil::EscapeJson(R.Maneuver),
			R.PosNedM.X, R.PosNedM.Y, R.PosNedM.Z,
			R.VelMps.X, R.VelMps.Y, R.VelMps.Z,
			R.RotDeg.Roll, R.RotDeg.Pitch, R.RotDeg.Yaw, R.SpeedMps,
			R.Distance3DM, R.AzimuthDeg, R.ElevationDeg,
			R.bInFront ? TEXT("true") : TEXT("false"),
			R.bInFov ? TEXT("true") : TEXT("false"),
			R.bPartiallyInFov ? TEXT("true") : TEXT("false"),
			R.bFullyVisible ? TEXT("true") : TEXT("false"),
			R.bInHitZoneAV ? TEXT("true") : TEXT("false"),
			R.CenterUv.X, R.CenterUv.Y,
			R.BBoxMinUv.X, R.BBoxMinUv.Y, R.BBoxMaxUv.X, R.BBoxMaxUv.Y,
			R.BBoxWidthPct, R.BBoxHeightPct, R.BBoxMaxPct);
	};

	const FString Payload = FString::Printf(
		TEXT("{\"t\":%.4f,\"source\":\"ground_truth_oracle\",\"map\":\"L_LockOnTest\",\"scenario\":\"%s\",\"own\":{\"n\":%.3f,\"e\":%.3f,\"alt\":%.3f,\"vn\":%.3f,\"ve\":%.3f,\"vu\":%.3f,\"roll\":%.2f,\"pitch\":%.2f,\"yaw\":%.2f,\"speed_mps\":%.2f,\"in_arena\":%s},\"rivals\":[%s,%s]}"),
		S.SimTimeSec,
		*TalonLockOnUtil::EscapeJson(S.ScenarioName),
		S.OwnPosNedM.X, S.OwnPosNedM.Y, S.OwnPosNedM.Z,
		S.OwnVelMps.X, S.OwnVelMps.Y, S.OwnVelMps.Z,
		S.OwnRotDeg.Roll, S.OwnRotDeg.Pitch, S.OwnRotDeg.Yaw, S.OwnSpeedMps,
		S.bOwnshipInArena ? TEXT("true") : TEXT("false"),
		*FormatRivalJson(S.Rival1),
		*FormatRivalJson(S.Rival2));

	FTCHARToUTF8 Utf8(*Payload);
	int32 Sent = 0;
	GtTxSocket->SendTo(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent, *GtTxAddr);
}

void ATalonLockOnMissionManager::EnsureTacticalCameras()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	FActorSpawnParameters SP;
	SP.ObjectFlags |= RF_Transient;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	if (!AirToAirCameraActor.IsValid())
	{
		if (ACameraActor* Cam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SP))
		{
			Cam->SetActorHiddenInGame(true);
			if (UCameraComponent* CC = Cam->GetCameraComponent()) { CC->SetFieldOfView(62.0f); CC->bConstrainAspectRatio = false; }
			AirToAirCameraActor = Cam;
			bA2ACamInit = false;
		}
	}
	if (!RivalViewCameraActor.IsValid())
	{
		if (ACameraActor* Cam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SP))
		{
			Cam->SetActorHiddenInGame(true);
			if (UCameraComponent* CC = Cam->GetCameraComponent()) { CC->SetFieldOfView(65.0f); CC->bConstrainAspectRatio = false; }
			RivalViewCameraActor = Cam;
			bRivalCamInit = false;
		}
	}
}

void ATalonLockOnMissionManager::UpdateAirToAirCamera(float DeltaSeconds, bool bSnap)
{
	AActor* ActiveRival = GetRivalActorById(DetectorState.TargetId);
	if (!ActiveRival || ActiveRival->IsHidden()) ActiveRival = Rival1Aircraft;
	if (!AirToAirCameraActor.IsValid() || !MainAircraft || !ActiveRival) return;

	const FVector MainLoc = MainAircraft->GetActorLocation();
	const FVector RivalLoc = ActiveRival->GetActorLocation();
	const FVector MidPt = (MainLoc + RivalLoc) * 0.5;
	FVector Sep = RivalLoc - MainLoc;
	const double SepLen = Sep.Size();
	FVector SepDir = (SepLen > 50.0) ? (Sep / SepLen) : MainAircraft->GetActorForwardVector();
	FVector SideDir(-SepDir.Y, SepDir.X, 0.0);
	if (!SideDir.Normalize()) SideDir = FVector(0.0, 1.0, 0.0);

	const double CamDistCm = FMath::Clamp(SepLen * 0.90 + 520.0, 700.0, 5600.0);
	FVector DesiredLoc = MidPt + SideDir * (CamDistCm * 0.85) - SepDir * (CamDistCm * 0.45) + FVector(0.0, 0.0, CamDistCm * 0.34);
	DesiredLoc.Z = FMath::Max(DesiredLoc.Z, 400.0);
	const FQuat DesiredRot = (MidPt - DesiredLoc).GetSafeNormal().ToOrientationQuat();

	if (bSnap || !bA2ACamInit)
	{
		SmoothedA2ALoc = DesiredLoc;
		SmoothedA2ARot = DesiredRot;
		bA2ACamInit = true;
	}
	else
	{
		const float A = 1.0f - FMath::Exp(-5.5f * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f));
		SmoothedA2ALoc = FMath::Lerp(SmoothedA2ALoc, DesiredLoc, static_cast<double>(A));
		SmoothedA2ARot = FQuat::Slerp(SmoothedA2ARot, DesiredRot, A).GetNormalized();
	}

	AirToAirCameraActor->SetActorLocationAndRotation(SmoothedA2ALoc, SmoothedA2ARot.Rotator(), false, nullptr,
		bSnap ? ETeleportType::TeleportPhysics : ETeleportType::None);
}

void ATalonLockOnMissionManager::UpdateRivalViewCamera(float DeltaSeconds, bool bSnap)
{
	AActor* ActiveRival = GetRivalActorById(DetectorState.TargetId);
	if (!ActiveRival || ActiveRival->IsHidden()) ActiveRival = Rival1Aircraft;
	if (!RivalViewCameraActor.IsValid() || !MainAircraft || !ActiveRival) return;

	// Positioned just ahead & slightly above the Rival looking back at both Rival + pursuing Ownship
	const FVector RivalLoc = ActiveRival->GetActorLocation();
	const FVector OwnLoc = MainAircraft->GetActorLocation();
	const FVector RivalFwd = ActiveRival->GetActorForwardVector();
	const FVector RivalRight = ActiveRival->GetActorRightVector();

	const FVector DesiredLoc = RivalLoc + RivalFwd * 280.0 + RivalRight * 140.0 + FVector(0.0, 0.0, 110.0);
	const FVector LookTarget = FMath::Lerp(RivalLoc, OwnLoc, 0.45);
	const FQuat DesiredRot = (LookTarget - DesiredLoc).GetSafeNormal().ToOrientationQuat();

	if (bSnap || !bRivalCamInit)
	{
		SmoothedRivalCamLoc = DesiredLoc;
		SmoothedRivalCamRot = DesiredRot;
		bRivalCamInit = true;
	}
	else
	{
		const float A = 1.0f - FMath::Exp(-6.0f * FMath::Clamp(DeltaSeconds, 0.0f, 0.1f));
		SmoothedRivalCamLoc = FMath::Lerp(SmoothedRivalCamLoc, DesiredLoc, static_cast<double>(A));
		SmoothedRivalCamRot = FQuat::Slerp(SmoothedRivalCamRot, DesiredRot, A).GetNormalized();
	}

	RivalViewCameraActor->SetActorLocationAndRotation(SmoothedRivalCamLoc, SmoothedRivalCamRot.Rotator(), false, nullptr,
		bSnap ? ETeleportType::TeleportPhysics : ETeleportType::None);
}

void ATalonLockOnMissionManager::UpdateAndDrawFlightTrails(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	if (MainAircraft && (bRivalsConnected || bStandbyPreviewMoving || (FlightBridge && FlightBridge->IsBridgeConnected())))
	{
		TrailSampleAccumSec += static_cast<double>(DeltaSeconds);
		if (TrailSampleAccumSec >= 0.10)
		{
			TrailSampleAccumSec = 0.0;
			constexpr int32 MaxPts = 220;
			OwnTrailPtsCm.Add(MainAircraft->GetActorLocation());
			if (OwnTrailPtsCm.Num() > MaxPts) OwnTrailPtsCm.RemoveAt(0);
			if (Rival1Aircraft && Rival1State.bActive)
			{
				Rival1TrailPtsCm.Add(Rival1Aircraft->GetActorLocation());
				if (Rival1TrailPtsCm.Num() > MaxPts) Rival1TrailPtsCm.RemoveAt(0);
			}
			if (Rival2Aircraft && Rival2State.bActive)
			{
				Rival2TrailPtsCm.Add(Rival2Aircraft->GetActorLocation());
				if (Rival2TrailPtsCm.Num() > MaxPts) Rival2TrailPtsCm.RemoveAt(0);
			}
		}
	}

	// NEVER draw debug trails in IMX477 Nose Cam (keeps live camera stream & AI frames 100% pure!)
	if (!bShowFlightTrails || IsNoseCameraActive()) return;

	auto DrawTrail = [&](const TArray<FVector>& Pts, const FColor& Col, float Thick)
	{
		for (int32 i = 1; i < Pts.Num(); ++i)
		{
			if (FVector::DistSquared(Pts[i - 1], Pts[i]) < 2.5e7)
			{
				DrawDebugLine(World, Pts[i - 1], Pts[i], Col, false, -1.0f, 0, Thick);
			}
		}
	};

	DrawTrail(OwnTrailPtsCm, FColor(82, 196, 255, 230), 6.0f);
	DrawTrail(Rival1TrailPtsCm, FColor(255, 78, 82, 235), 6.0f);
	DrawTrail(Rival2TrailPtsCm, FColor(72, 150, 255, 235), 6.0f);
}

void ATalonLockOnMissionManager::DrawArenaBoundsDebug()
{
	if (!bShowArenaBounds || IsNoseCameraActive()) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;

	const double MinX = OriginWorldCm.X + ArenaNorthBoundsM.X * 100.0;
	const double MaxX = OriginWorldCm.X + ArenaNorthBoundsM.Y * 100.0;
	const double MinY = OriginWorldCm.Y + ArenaEastBoundsM.X * 100.0;
	const double MaxY = OriginWorldCm.Y + ArenaEastBoundsM.Y * 100.0;
	const double ZAlt = OriginWorldCm.Z + 10000.0; // 100 m AGL reference ring
	const FColor Col = LatestSnapshot.bOwnshipInArena ? FColor(242, 106, 27, 160) : FColor(255, 40, 40, 220);

	const FVector C0(MinX, MinY, ZAlt), C1(MaxX, MinY, ZAlt), C2(MaxX, MaxY, ZAlt), C3(MinX, MaxY, ZAlt);
	DrawDebugLine(World, C0, C1, Col, false, -1.0f, 0, 8.0f);
	DrawDebugLine(World, C1, C2, Col, false, -1.0f, 0, 8.0f);
	DrawDebugLine(World, C2, C3, Col, false, -1.0f, 0, 8.0f);
	DrawDebugLine(World, C3, C0, Col, false, -1.0f, 0, 8.0f);
}

void ATalonLockOnMissionManager::SetCameraMode(ETalonLockOnCameraMode NewMode)
{
	ResolveDependencies();
	UWorld* World = GetWorld();
	APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	UTalonControlsComponent* Controls = MainControlsComp.Get();
	ActiveCameraMode = NewMode;

	if (PC)
	{
		if (Controls) Controls->CancelCameraTransition();
		if (NewMode == ETalonLockOnCameraMode::NoseIMX477 && NosePlayerCameraActor)
		{
			PC->SetViewTargetWithBlend(NosePlayerCameraActor, 0.25f, VTBlend_Cubic);
		}
		else if (NewMode == ETalonLockOnCameraMode::ChaseCam && ChaseCameraActor.IsValid())
		{
			PC->SetViewTargetWithBlend(ChaseCameraActor.Get(), 0.25f, VTBlend_Cubic);
		}
		else if (NewMode == ETalonLockOnCameraMode::AirToAirCam)
		{
			EnsureTacticalCameras();
			UpdateAirToAirCamera(0.0f, true);
			if (ACameraActor* A2A = AirToAirCameraActor.Get()) PC->SetViewTargetWithBlend(A2A, 0.30f, VTBlend_Cubic);
		}
		else if (NewMode == ETalonLockOnCameraMode::RivalViewCam)
		{
			EnsureTacticalCameras();
			UpdateRivalViewCamera(0.0f, true);
			if (ACameraActor* RC = RivalViewCameraActor.Get()) PC->SetViewTargetWithBlend(RC, 0.30f, VTBlend_Cubic);
		}
	}
	UpdateUiWidgets();
}

void ATalonLockOnMissionManager::ToggleCameraView()
{
	switch (ActiveCameraMode)
	{
	case ETalonLockOnCameraMode::NoseIMX477:   SetCameraMode(ETalonLockOnCameraMode::ChaseCam); break;
	case ETalonLockOnCameraMode::ChaseCam:     SetCameraMode(ETalonLockOnCameraMode::AirToAirCam); break;
	case ETalonLockOnCameraMode::AirToAirCam:  SetCameraMode(ETalonLockOnCameraMode::RivalViewCam); break;
	default:                                   SetCameraMode(ETalonLockOnCameraMode::NoseIMX477); break;
	}
}

void ATalonLockOnMissionManager::ToggleHudVisibility() { bShowHud = !bShowHud; UpdateUiWidgets(); }
void ATalonLockOnMissionManager::ToggleToolsDrawer() { bShowToolsDrawer = !bShowToolsDrawer; UpdateUiWidgets(); }
void ATalonLockOnMissionManager::ToggleReticleOverlay() { bShowReticleOverlay = !bShowReticleOverlay; UpdateUiWidgets(); }
void ATalonLockOnMissionManager::ToggleScanGridOverlay() { bShowScanGridOverlay = !bShowScanGridOverlay; UpdateUiWidgets(); }
void ATalonLockOnMissionManager::SetTileScanMode(ETalonTileScanMode NewMode)
{
	if (TileScanMode == NewMode) return;
	TileScanMode = NewMode;
	PreviewScanTileIdx = 0;
	PreviewScanAccumSec = 0.0;
	if (IsLiveJsbsimProcessRunning())
	{
		StopLiveJsbsimProcess();
		ToggleLiveJsbsimProcess();
	}
	UpdateUiWidgets();
}
void ATalonLockOnMissionManager::CycleTileScanMode()
{
	switch (TileScanMode)
	{
	case ETalonTileScanMode::Off:     SetTileScanMode(ETalonTileScanMode::Grid2x2); break;
	case ETalonTileScanMode::Grid2x2: SetTileScanMode(ETalonTileScanMode::Grid3x3); break;
	case ETalonTileScanMode::Grid3x3: SetTileScanMode(ETalonTileScanMode::Grid4x3); break;
	default:                          SetTileScanMode(ETalonTileScanMode::Off); break;
	}
}
void ATalonLockOnMissionManager::ToggleGroundTruthCompare() { bShowGroundTruthCompare = !bShowGroundTruthCompare; UpdateUiWidgets(); }
void ATalonLockOnMissionManager::ToggleFlightTrails() { bShowFlightTrails = !bShowFlightTrails; }
void ATalonLockOnMissionManager::TogglePreviewRival2()
{
	if (bRivalsConnected)
	{
		LastStatusMessage = TEXT("Rival 2 is controlled by the live mission runner");
		return;
	}

	bPreviewRival2Visible = !bPreviewRival2Visible;
	Rival2State.bActive = bPreviewRival2Visible;
	if (Rival2Aircraft) Rival2Aircraft->SetActorHiddenInGame(!bPreviewRival2Visible);
	LastStatusMessage = bPreviewRival2Visible
		? TEXT("RIVAL 2 BLUE/YELLOW VISIBLE — press 2 to hide")
		: TEXT("RIVAL 2 HIDDEN — press 2 to show");
	LatestSnapshot = ComputeSnapshotNow();
	UpdateUiWidgets();
}
void ATalonLockOnMissionManager::ToggleStandbyPreviewMotion()
{
	bStandbyPreviewMoving = !bStandbyPreviewMoving;
	LastStatusMessage = bStandbyPreviewMoving ? TEXT("Airborne standby preview: MOVING") : TEXT("Airborne standby preview: PAUSED");
}

bool ATalonLockOnMissionManager::CaptureSceneTargetToPng(UTextureRenderTarget2D* TargetRT, const FString& OutputPath)
{
	if (!TargetRT) return false;
	FTextureRenderTargetResource* RTRes = TargetRT->GameThread_GetRenderTargetResource();
	if (!RTRes) return false;
	FlushRenderingCommands();

	TArray<FColor> Pixels;
	FReadSurfaceDataFlags Flags(RCM_UNorm);
	Flags.SetLinearToGamma(!TargetRT->SRGB && (TargetRT->TargetGamma < 1.1f));
	if (!RTRes->ReadPixels(Pixels, Flags)) return false;

	const int32 W = TargetRT->SizeX, H = TargetRT->SizeY;
	if (Pixels.Num() != W * H) return false;
	for (FColor& P : Pixels) P.A = 255;

	IImageWrapperModule& ImgMod = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	TSharedPtr<IImageWrapper> Wrap = ImgMod.CreateImageWrapper(EImageFormat::PNG);
	if (!Wrap.IsValid() || !Wrap->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), W, H, ERGBFormat::BGRA, 8)) return false;

	const TArray64<uint8>& Bytes = Wrap->GetCompressed(0);
	return Bytes.Num() > 0 && FFileHelper::SaveArrayToFile(TArrayView<const uint8>(Bytes.GetData(), static_cast<int32>(Bytes.Num())), *OutputPath);
}

FString ATalonLockOnMissionManager::CaptureFullResRawSnapshot()
{
	ResolveDependencies();
	USceneCaptureComponent2D* Cap = NoseSceneCapture.Get();
	if (!Cap || !FullResRenderTarget)
	{
		LastStatusMessage = TEXT("Missing IMX477 SceneCapture or FullRes RT");
		return FString();
	}

	const FString OutDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("Saved/LockOnMissionLogs/snapshots")));
	IFileManager::Get().MakeDirectory(*OutDir, true);

	const FTalonLockOnSnapshot Snap = ComputeSnapshotNow();
	const FString BaseName = FString::Printf(TEXT("lockon_4056x3040_t%.2f_%s"), Snap.SimTimeSec, *FDateTime::Now().ToString(TEXT("%H%M%S")));
	const FString PngPath = FPaths::Combine(OutDir, BaseName + TEXT(".png"));
	const FString YoloPath = FPaths::Combine(OutDir, BaseName + TEXT(".txt"));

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

	// Use clean rectilinear optical capture for crisp edge-to-edge 4K AI training images (no distorted edge clamping border)
	const TArray<FWeightedBlendable> SavedBlendables = Cap->PostProcessSettings.WeightedBlendables.Array;
	const float SavedFov = Cap->FOVAngle;
	Cap->TextureTarget = FullResRenderTarget;
	Cap->CaptureScene();
	FlushRenderingCommands();
	// Second capture ensures eye adaptation & RT mip state are fully settled
	Cap->CaptureScene();
	FlushRenderingCommands();
	const bool bSaved = CaptureSceneTargetToPng(FullResRenderTarget, PngPath);
	Cap->FOVAngle = SavedFov;
	Cap->PostProcessSettings.WeightedBlendables.Array = SavedBlendables;
	Cap->TextureTarget = PrevRT ? PrevRT : StreamRenderTarget.Get();

	if (bSaved)
	{
		// Emit multi-target YOLO bounding box labels (class 0 = rival_uav) for AI training dataset!
		FString YoloLines;
		auto AppendYolo = [&](const FTalonRivalGroundTruth& R)
		{
			if (!R.bActive || !R.bPartiallyInFov) return;
			const double Bw = R.BBoxMaxUv.X - R.BBoxMinUv.X;
			const double Bh = R.BBoxMaxUv.Y - R.BBoxMinUv.Y;
			if (Bw <= 1e-4 || Bh <= 1e-4) return;
			const double Cx = (R.BBoxMinUv.X + R.BBoxMaxUv.X) * 0.5;
			const double Cy = (R.BBoxMinUv.Y + R.BBoxMaxUv.Y) * 0.5;
			YoloLines += FString::Printf(TEXT("0 %.6f %.6f %.6f %.6f\n"),
				FMath::Clamp(Cx, 0.0, 1.0), FMath::Clamp(Cy, 0.0, 1.0),
				FMath::Clamp(Bw, 0.0, 1.0), FMath::Clamp(Bh, 0.0, 1.0));
		};
		AppendYolo(Snap.Rival1);
		AppendYolo(Snap.Rival2);
		FFileHelper::SaveStringToFile(YoloLines, *YoloPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

		LastStatusMessage = FString::Printf(TEXT("Saved 4K + YOLO -> %s.png"), *BaseName);
		return PngPath;
	}
	LastStatusMessage = TEXT("4K snapshot failed");
	return FString();
}

void ATalonLockOnMissionManager::FinishPendingShaderCompilation()
{
#if WITH_EDITOR
	if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
#endif
	FlushRenderingCommands();
}

void ATalonLockOnMissionManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (DeltaSeconds > 1e-4f)
	{
		const float InstFps = FMath::Clamp(1.0f / DeltaSeconds, 1.0f, 240.0f);
		SmoothedFps = FMath::Lerp(SmoothedFps, InstFps, 0.12f);
	}

	if (!bInputBound) EnsureInputBound();
	if (!UiOverlayRoot.IsValid()) CreateUiOverlay();

	PollRivalPackets();
	PollDetectorPackets();

	const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (bRivalsConnected && (WorldNow - LastRivalRxWorldTime) > static_cast<double>(ConnectionTimeoutSec))
	{
		bRivalsConnected = false;
		ActiveScenarioName = TEXT("AIRBORNE STANDBY");
		LastStatusMessage = TEXT("Rivals disconnected — waiting for ./Sim/run_lockon_mission.sh");
	}
	if (DetectorState.bConnected && (WorldNow - DetectorState.LastRxWorldTime) > static_cast<double>(ConnectionTimeoutSec))
	{
		DetectorState.bConnected = false;
		DetectorState.bDetected = false;
		DetectorState.DetectorSource = TEXT("NONE");
		DetectorState.FsmState = TEXT("SEARCH");
	}

	if (bRivalsConnected)
	{
		Rival1State.TimeSincePacketSec += DeltaSeconds;
		Rival2State.TimeSincePacketSec += DeltaSeconds;
		UpdateRivalActorPose(Rival1Aircraft, Rival1State, DeltaSeconds, false);
		UpdateRivalActorPose(Rival2Aircraft, Rival2State, DeltaSeconds, false);
	}
	else
	{
		StepStandbyAirbornePreview(DeltaSeconds);
	}

	LatestSnapshot = ComputeSnapshotNow();

	// When external detector (UDP 5508) is not connected, drive the built-in GT preview lock timer
	// (explicitly labeled BUILTIN_GT_PREVIEW — never confused with real vision detector!)
	if (!DetectorState.bConnected && bStandbyPreviewMoving)
	{
		const FTalonRivalGroundTruth& ActiveGT = BuiltinTargetId.Equals(TEXT("rival_2"), ESearchCase::IgnoreCase)
			? LatestSnapshot.Rival2 : LatestSnapshot.Rival1;
		const bool bCanLock = ActiveGT.bActive && ActiveGT.bInHitZoneAV && ActiveGT.BBoxMaxPct >= 6.0f;
		if (bCanLock)
		{
			BuiltinLockTimerSec += DeltaSeconds;
			if (BuiltinLockTimerSec >= 4.0f)
			{
				++BuiltinLocksConfirmed;
				BuiltinLastLockedId = BuiltinTargetId;
				BuiltinLockTimerSec = 0.0f;
				LastStatusMessage = FString::Printf(TEXT("BUILTIN GT LOCK #%d on %s!"), BuiltinLocksConfirmed, *BuiltinLastLockedId.ToUpper());
				if (Rival2State.bActive)
				{
					BuiltinTargetId = BuiltinTargetId.Equals(TEXT("rival_1"), ESearchCase::IgnoreCase) ? TEXT("rival_2") : TEXT("rival_1");
				}
			}
		}
		else
		{
			BuiltinLockTimerSec = 0.0f;
		}

		FTalonDetectorState& D = LatestSnapshot.Detector;
		D.bConnected = false;
		D.DetectorSource = TEXT("BUILTIN_GT_PREVIEW");
		D.ControlMode = TEXT("PREVIEW");
		D.TargetId = BuiltinTargetId;
		D.LastLockedId = BuiltinLastLockedId;
		D.ServerClockStr = TalonLockOnUtil::FormatServerClockUtc();
		D.bDetected = ActiveGT.bActive && ActiveGT.bPartiallyInFov;
		D.Confidence = D.bDetected ? 1.0f : 0.0f;
		D.AhMinUv = ActiveGT.BBoxMinUv;
		D.AhMaxUv = ActiveGT.BBoxMaxUv;
		D.ErrEx = static_cast<float>((ActiveGT.CenterUv.X - 0.5) * 2.0);
		D.ErrEy = static_cast<float>((ActiveGT.CenterUv.Y - 0.5) * 2.0);
		D.LockSec = BuiltinLockTimerSec;
		D.RequiredLockSec = 4.0f;
		D.LocksConfirmed = BuiltinLocksConfirmed;
		D.FsmState = bCanLock ? TEXT("LOCK_CANDIDATE") : (D.bDetected ? TEXT("TRACK") : TEXT("SEARCH"));
		D.JudgeVerdict = TEXT("BUILTIN_PREVIEW_NOT_CV");

		// Adaptive tiled search & ROI_ZOOM preview aligned with AI scanning rules:
		// - SEARCH: 1 Full Frame + N center-out overlapping tiles (20% overlap)
		// - TRACK/LOCK (<= 22% target): dynamic ROI_ZOOM around target center
		// - TRACK/LOCK (> 22% target): FULL frame
		if (!D.bDetected && TileScanMode != ETalonTileScanMode::Off)
		{
			const int32 Cols = (TileScanMode == ETalonTileScanMode::Grid2x2) ? 2 : (TileScanMode == ETalonTileScanMode::Grid4x3 ? 4 : 3);
			const int32 Rows = (TileScanMode == ETalonTileScanMode::Grid2x2) ? 2 : 3;
			const int32 Total = Cols * Rows;
			const int32 CycleSteps = Total + 1; // Step 0 = FULL, Steps 1..Total = center-out tiles
			PreviewScanAccumSec += static_cast<double>(DeltaSeconds);
			if (PreviewScanAccumSec >= 0.16)
			{
				PreviewScanAccumSec = FMath::Fmod(PreviewScanAccumSec, 0.16);
				PreviewScanTileIdx = (PreviewScanTileIdx + 1) % CycleSteps;
			}
			if (PreviewScanTileIdx == 0)
			{
				D.ScanMode = TEXT("FULL");
				D.ScanGridCols = Cols;
				D.ScanGridRows = Rows;
				D.ScanTileIdx = -1;
				D.ScanTileCount = Total;
				D.ScanTileMinUv = FVector2D::ZeroVector;
				D.ScanTileMaxUv = FVector2D(1.0, 1.0);
			}
			else
			{
				constexpr double Ov = 0.20;
				const double TileW = 1.0 / (Cols - (Cols - 1) * Ov);
				const double TileH = 1.0 / (Rows - (Rows - 1) * Ov);
				const double StepU = (Cols > 1) ? ((1.0 - TileW) / (Cols - 1)) : 0.0;
				const double StepV = (Rows > 1) ? ((1.0 - TileH) / (Rows - 1)) : 0.0;

				struct FTileOrderEntry { double Dist2; int32 R; int32 C; double U0; double V0; };
				TArray<FTileOrderEntry> OrderedTiles;
				OrderedTiles.Reserve(Total);
				for (int32 r = 0; r < Rows; ++r)
				{
					const double V0 = FMath::Clamp(r * StepV, 0.0, 1.0 - TileH);
					const double Cy = V0 + 0.5 * TileH;
					for (int32 c = 0; c < Cols; ++c)
					{
						const double U0 = FMath::Clamp(c * StepU, 0.0, 1.0 - TileW);
						const double Cx = U0 + 0.5 * TileW;
						const double D2 = FMath::Square(Cx - 0.5) + FMath::Square(Cy - 0.5);
						OrderedTiles.Add({ D2, r, c, U0, V0 });
					}
				}
				OrderedTiles.Sort([](const FTileOrderEntry& A, const FTileOrderEntry& B)
				{
					if (!FMath::IsNearlyEqual(A.Dist2, B.Dist2, 1e-6)) return A.Dist2 < B.Dist2;
					if (A.R != B.R) return A.R < B.R;
					return A.C < B.C;
				});

				const int32 TileOrderIdx = FMath::Clamp(PreviewScanTileIdx - 1, 0, Total - 1);
				const FTileOrderEntry& Entry = OrderedTiles[TileOrderIdx];

				D.ScanMode = FString::Printf(TEXT("TILE_%dX%d"), Cols, Rows);
				D.ScanGridCols = Cols;
				D.ScanGridRows = Rows;
				D.ScanTileIdx = TileOrderIdx;
				D.ScanTileCount = Total;
				D.ScanTileMinUv = FVector2D(Entry.U0, Entry.V0);
				D.ScanTileMaxUv = FVector2D(FMath::Min(1.0, Entry.U0 + TileW), FMath::Min(1.0, Entry.V0 + TileH));
			}
		}
		else if (D.bDetected && TileScanMode != ETalonTileScanMode::Off && ActiveGT.BBoxMaxPct <= 22.0)
		{
			const double Span = FMath::Clamp(FMath::Max(2.0, ActiveGT.BBoxMaxPct) * 0.03, 0.30, 0.58);
			const double Half = 0.5 * Span;
			const double U0 = FMath::Clamp(ActiveGT.CenterUv.X - Half, 0.0, 1.0 - Span);
			const double V0 = FMath::Clamp(ActiveGT.CenterUv.Y - Half, 0.0, 1.0 - Span);
			D.ScanMode = TEXT("ROI_ZOOM");
			D.ScanGridCols = 1;
			D.ScanGridRows = 1;
			D.ScanTileIdx = 0;
			D.ScanTileCount = 1;
			D.ScanTileMinUv = FVector2D(U0, V0);
			D.ScanTileMaxUv = FVector2D(FMath::Min(1.0, U0 + Span), FMath::Min(1.0, V0 + Span));
		}
		else
		{
			D.ScanMode = TEXT("FULL");
			D.ScanGridCols = 1;
			D.ScanGridRows = 1;
			D.ScanTileIdx = -1;
			D.ScanTileCount = 1;
			D.ScanTileMinUv = FVector2D::ZeroVector;
			D.ScanTileMaxUv = FVector2D(1.0, 1.0);
		}
	}
	else
	{
		RunJudgeAudit(DeltaSeconds, LatestSnapshot);
	}

	if (ActiveCameraMode == ETalonLockOnCameraMode::AirToAirCam) UpdateAirToAirCamera(DeltaSeconds, false);
	else if (ActiveCameraMode == ETalonLockOnCameraMode::RivalViewCam) UpdateRivalViewCamera(DeltaSeconds, false);

	UpdateAndDrawFlightTrails(DeltaSeconds);
	DrawArenaBoundsDebug();

	// Broadcast 50 Hz synchronized Ground-Truth HH state to Python / AI / Judge clients on UDP 5507
	GtTxAccumSec += static_cast<double>(DeltaSeconds);
	if (GtTxAccumSec >= 0.02)
	{
		GtTxAccumSec = FMath::Fmod(GtTxAccumSec, 0.02);
		SendGroundTruthUdp(LatestSnapshot);
	}

	UpdateUiWidgets();
}
