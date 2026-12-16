#include "TalonControlsComponent.h"
#include "STalonFlightHud.h"
#include "TalonTargetTrackingManager.h"
#include "TalonLockOnMissionManager.h"
#include "TalonHssFailsafeManager.h"
#include "TalonKamikazeMissionManager.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InputComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Widgets/SOverlay.h"

namespace TalonNames
{
	static const FName AileronL(TEXT("Hinge_Aileron_L"));
	static const FName AileronR(TEXT("Hinge_Aileron_R"));
	static const FName VTailL(TEXT("Hinge_VTail_L"));
	static const FName VTailR(TEXT("Hinge_VTail_R"));
	static const FName Propeller(TEXT("PropellerPivot"));
}

UTalonControlsComponent::UTalonControlsComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

bool UTalonControlsComponent::ResolveComponents()
{
	AActor* Owner = GetOwner();
	if (!Owner) return false;
	TArray<USceneComponent*> SceneComponents;
	Owner->GetComponents<USceneComponent>(SceneComponents);
	TMap<FName, USceneComponent*> ByName;
	for (USceneComponent* Component : SceneComponents) if (Component) ByName.Add(Component->GetFName(), Component);
	auto Find = [&ByName](FName Name) -> USceneComponent* { return ByName.FindRef(Name); };
	HingeAileronL = Find(TalonNames::AileronL);
	HingeAileronR = Find(TalonNames::AileronR);
	HingeVTailL = Find(TalonNames::VTailL);
	HingeVTailR = Find(TalonNames::VTailR);
	PropellerPivot = Find(TalonNames::Propeller);
	const FName Required[] = { TalonNames::AileronL, TalonNames::AileronR, TalonNames::VTailL, TalonNames::VTailR, TalonNames::Propeller };
	for (FName Name : Required)
	{
		if (!ByName.Contains(Name))
		{
			const FString Message = FString::Printf(TEXT("TalonControls: required component '%s' is missing on %s"), *Name.ToString(), *Owner->GetName());
			UE_LOG(LogTemp, Error, TEXT("%s"), *Message);
			return false;
		}
		BaseRotations.Add(Name, Find(Name)->GetRelativeRotation().Quaternion());
	}
	return true;
}

void UTalonControlsComponent::HideDefaultPawnIfPresent()
{
	if (!bHideDefaultPawn || bDefaultPawnHidden) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return;
	APawn* Pawn = PC->GetPawn();
	if (!Pawn || Pawn == GetOwner()) return;

	if (Pawn->IsA<ADefaultPawn>())
	{
		Pawn->SetActorHiddenInGame(true);
		Pawn->SetActorEnableCollision(false);
		Pawn->SetActorTickEnabled(false);
		TArray<UPrimitiveComponent*> Primitives;
		Pawn->GetComponents<UPrimitiveComponent>(Primitives);
		for (UPrimitiveComponent* Prim : Primitives)
		{
			if (Prim)
			{
				Prim->SetVisibility(false, true);
				Prim->SetHiddenInGame(true, true);
				Prim->SetCastShadow(false);
				Prim->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
		}
		bDefaultPawnHidden = true;
	}
}

void UTalonControlsComponent::EnsureInputBound()
{
	if (bInputBound) return;
	AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC) return;

	Owner->EnableInput(PC);
	if (UInputComponent* IC = Owner->InputComponent)
	{
		IC->BindKey(EKeys::I, IE_Pressed, this, &UTalonControlsComponent::IPressed);
		IC->BindKey(EKeys::I, IE_Released, this, &UTalonControlsComponent::IReleased);
		IC->BindKey(EKeys::K, IE_Pressed, this, &UTalonControlsComponent::KPressed);
		IC->BindKey(EKeys::K, IE_Released, this, &UTalonControlsComponent::KReleased);
		IC->BindKey(EKeys::J, IE_Pressed, this, &UTalonControlsComponent::JPressed);
		IC->BindKey(EKeys::J, IE_Released, this, &UTalonControlsComponent::JReleased);
		IC->BindKey(EKeys::L, IE_Pressed, this, &UTalonControlsComponent::LPressed);
		IC->BindKey(EKeys::L, IE_Released, this, &UTalonControlsComponent::LReleased);
		IC->BindKey(EKeys::U, IE_Pressed, this, &UTalonControlsComponent::UPressed);
		IC->BindKey(EKeys::U, IE_Released, this, &UTalonControlsComponent::UReleased);
		IC->BindKey(EKeys::O, IE_Pressed, this, &UTalonControlsComponent::OPressed);
		IC->BindKey(EKeys::O, IE_Released, this, &UTalonControlsComponent::OReleased);
		IC->BindKey(EKeys::P, IE_Pressed, this, &UTalonControlsComponent::PPressed);
		IC->BindKey(EKeys::R, IE_Pressed, this, &UTalonControlsComponent::RPressed);
		IC->BindKey(EKeys::H, IE_Pressed, this, &UTalonControlsComponent::HPressed);
		IC->BindKey(EKeys::C, IE_Pressed, this, &UTalonControlsComponent::CPressed);
		bInputBound = true;
	}
}

void UTalonControlsComponent::CreateHudOverlay()
{
	if (HudRoot.IsValid()) return;
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	UGameViewportClient* Viewport = World->GetGameViewport();
	if (!Viewport) return;

	HudRoot =
		SNew(SOverlay)
		.Visibility(bShowOnScreenStatus ? EVisibility::HitTestInvisible : EVisibility::Collapsed)
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SAssignNew(FlightHudWidget, STalonFlightHud)
		];

	Viewport->AddViewportWidgetContent(HudRoot.ToSharedRef(), 10);
}

void UTalonControlsComponent::DestroyHudOverlay()
{
	if (HudRoot.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			if (UGameViewportClient* Viewport = World->GetGameViewport())
			{
				Viewport->RemoveViewportWidgetContent(HudRoot.ToSharedRef());
			}
		}
		HudRoot.Reset();
		FlightHudWidget.Reset();
	}
}

void UTalonControlsComponent::BeginPlay()
{
	Super::BeginPlay();
	bInputBound = false;
	bDefaultPawnHidden = false;
	PropellerPhaseRad = 0.0f;
	if (!ResolveComponents()) return;
	EnsureInputBound();
	HideDefaultPawnIfPresent();
	CreateHudOverlay();
	ApplySurfaces();
	UpdateDebugText();
}

void UTalonControlsComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	CleanupCameraTransition();
	DestroyHudOverlay();
	Super::EndPlay(EndPlayReason);
}

void UTalonControlsComponent::SetAileronCommand(float V) { TargetAileron = FMath::Clamp(V, -1.0f, 1.0f); }
void UTalonControlsComponent::SetElevatorCommand(float V) { TargetElevator = FMath::Clamp(V, -1.0f, 1.0f); }
void UTalonControlsComponent::SetRudderCommand(float V) { TargetRudder = FMath::Clamp(V, -1.0f, 1.0f); }
void UTalonControlsComponent::SetPropellerRPM(float RPM) { TargetPropellerRPM = FMath::Clamp(RPM, 0.0f, VisualMaxRPM) * PropellerRPMScale; }
void UTalonControlsComponent::SetThrottle(float V) { SetPropellerRPM(FMath::Clamp(V, 0.0f, 1.0f) * VisualMaxRPM); }

void UTalonControlsComponent::SetLiveFlightKinematics(
	float NorthM,
	float EastM,
	float VelNorthMps,
	float VelEastMps,
	float VelUpMps,
	float RollRateDps,
	float PitchRateDps,
	float YawRateDps)
{
	LiveNorthM = NorthM;
	LiveEastM = EastM;
	LiveVelNorthMps = VelNorthMps;
	LiveVelEastMps = VelEastMps;
	LiveVelUpMps = VelUpMps;
	LiveRollRateDps = RollRateDps;
	LivePitchRateDps = PitchRateDps;
	LiveYawRateDps = YawRateDps;
}

void UTalonControlsComponent::SetLiveFlightTelemetry(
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
	const FString& PhaseText)
{
	bLiveBridgeConnected = bConnected;
	LiveBridgePort = ListenPort;
	LiveSimTimeSec = SimTimeSec;
	LiveAirspeedKmh = AirspeedKmh;
	LiveAirspeedMps = AirspeedMps;
	LiveAltAglM = AltAglM;
	LiveLoadFactorG = LoadFactorG;
	LiveAlphaDeg = AlphaDeg;
	LiveRollDeg = RollDeg;
	LivePitchDeg = PitchDeg;
	LiveHeadingDeg = HeadingDeg;
	LiveRealPropRPM = FMath::Max(0.0f, RealPropRPM);
	LiveThrottleNorm = FMath::Clamp(ThrottleNorm, 0.0f, 1.0f);
	LivePhaseText = PhaseText.IsEmpty() ? TEXT("STANDBY") : PhaseText;

	if (bConnected)
	{
		TargetAileron = FMath::Clamp(AileronCmd, -1.0f, 1.0f);
		TargetElevator = FMath::Clamp(ElevatorCmd, -1.0f, 1.0f);
		TargetRudder = FMath::Clamp(RudderCmd, -1.0f, 1.0f);
		// Map real 0..9230 RPM onto smooth non-aliasing visual spin speed while HUD displays exact physical RPM
		const float VisualFrac = FMath::Clamp(LiveRealPropRPM / 9230.0f, 0.0f, 1.0f);
		TargetPropellerRPM = VisualFrac * VisualMaxRPM * PropellerRPMScale;
		bPropellerToggled = LiveRealPropRPM > 100.0f;
	}
}

void UTalonControlsComponent::SetSurfaceDeflectionDeg(FName SurfaceName, float Degrees)
{
	if (!HingeAileronL && !ResolveComponents()) return;
	USceneComponent* C = nullptr;
	bool bInvert = false;
	if (SurfaceName == FName(TEXT("Aileron_L"))) { C = HingeAileronL; bInvert = bInvertAileronLeft; }
	else if (SurfaceName == FName(TEXT("Aileron_R"))) { C = HingeAileronR; bInvert = bInvertAileronRight; }
	else if (SurfaceName == FName(TEXT("VTail_L"))) { C = HingeVTailL; bInvert = bInvertVTailLeft; }
	else if (SurfaceName == FName(TEXT("VTail_R"))) { C = HingeVTailR; bInvert = bInvertVTailRight; }
	if (!C) { UE_LOG(LogTemp, Error, TEXT("TalonControls: invalid surface '%s' or component not initialized"), *SurfaceName.ToString()); return; }
	ApplySurface(SurfaceName, C, Degrees, bInvert);
}

void UTalonControlsComponent::ApplySurface(FName Name, USceneComponent* C, float DownDeg, bool bInvert)
{
	if (!C) return;
	const FQuat* Base = BaseRotations.Find(
		Name == FName(TEXT("Aileron_L")) ? TalonNames::AileronL :
		Name == FName(TEXT("Aileron_R")) ? TalonNames::AileronR :
		Name == FName(TEXT("VTail_L")) ? TalonNames::VTailL : TalonNames::VTailR);
	if (!Base) return;
	const float LocalAngle = bInvert ? -DownDeg : DownDeg;
	// UE FRotator::Pitch (+deg) moves trailing edge down (negative Z) in the converted hinge frame.
	const FQuat LocalDelta = FRotator(LocalAngle, 0.0f, 0.0f).Quaternion();
	C->SetRelativeRotation((*Base * LocalDelta).Rotator());
}

void UTalonControlsComponent::ApplySurfaces()
{
	// Positive physical deflection means TE down.
	// In UE (+X nose, +Y right, +Z up), Hinge_Aileron_L / Hinge_VTail_L sit at +Y (pilot right)
	// and Hinge_Aileron_R / Hinge_VTail_R sit at -Y (pilot left).
	ApplySurface(FName(TEXT("Aileron_L")), HingeAileronL, -CurrentAileron * MaxAileronLeftDeg, bInvertAileronLeft);
	ApplySurface(FName(TEXT("Aileron_R")), HingeAileronR, CurrentAileron * MaxAileronRightDeg, bInvertAileronRight);
	const float YawMix = (bInvertRudderMix ? -1.0f : 1.0f) * CurrentRudder;
	const float LeftVTail = FMath::Clamp(-CurrentElevator * MaxVTailLeftDeg + YawMix * MaxVTailLeftDeg, -MaxVTailLeftDeg, MaxVTailLeftDeg);
	const float RightVTail = FMath::Clamp(-CurrentElevator * MaxVTailRightDeg - YawMix * MaxVTailRightDeg, -MaxVTailRightDeg, MaxVTailRightDeg);
	ApplySurface(FName(TEXT("VTail_L")), HingeVTailL, LeftVTail, bInvertVTailLeft);
	ApplySurface(FName(TEXT("VTail_R")), HingeVTailR, RightVTail, bInvertVTailRight);
}

void UTalonControlsComponent::AdvanceControls(float Dt)
{
	if (!HingeAileronL && !ResolveComponents()) return;
	CurrentAileron = FMath::FInterpConstantTo(CurrentAileron, TargetAileron, Dt, CommandSlewRate);
	CurrentElevator = FMath::FInterpConstantTo(CurrentElevator, TargetElevator, Dt, CommandSlewRate);
	CurrentRudder = FMath::FInterpConstantTo(CurrentRudder, TargetRudder, Dt, CommandSlewRate);
	CurrentPropellerRPM = FMath::FInterpConstantTo(CurrentPropellerRPM, TargetPropellerRPM, Dt, FMath::Max(1.0f, VisualMaxRPM * 2.0f));
	ApplySurfaces();
	if (PropellerPivot && !PropellerShaftAxis.IsNearlyZero() && CurrentPropellerRPM > 0.0f)
	{
		const float DeltaRad = FMath::DegreesToRadians(CurrentPropellerRPM * 6.0f * Dt);
		PropellerPhaseRad = FMath::Fmod(PropellerPhaseRad + DeltaRad, UE_TWO_PI);
		const FVector Axis = PropellerShaftAxis.GetSafeNormal();
		PropellerPivot->AddLocalRotation(FQuat(Axis, DeltaRad));
	}
	UpdateDebugText();
}

void UTalonControlsComponent::TickComponent(float Dt, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(Dt, TickType, ThisTickFunction);
	if (!bInputBound) EnsureInputBound();
	if (bHideDefaultPawn && !bDefaultPawnHidden) HideDefaultPawnIfPresent();
	if (!HudRoot.IsValid()) CreateHudOverlay();
	if (bCameraTransitionActive)
	{
		UpdateCameraTransition(Dt);
	}
	else if (ACameraActor* TransActor = TransitionCamera.Get())
	{
		// Keep one view target after the first switch. Replacing it at the endpoint is
		// the source of the final-frame pop (camera manager / post-process handoff).
		AActor* Endpoint = bTargetExternalView ? CachedExternalCamera.Get() : CachedNoseCamera.Get();
		UCameraComponent* EndpointCam = Endpoint ? Endpoint->FindComponentByClass<UCameraComponent>() : nullptr;
		UCameraComponent* TransCam = TransActor->GetCameraComponent();
		if (EndpointCam && TransCam)
		{
			FMinimalViewInfo EndpointView;
			EndpointCam->GetCameraView(0.0f, EndpointView);
			TransActor->SetActorLocationAndRotation(EndpointView.Location, EndpointView.Rotation, false, nullptr, ETeleportType::TeleportPhysics);
			TransCam->SetFieldOfView(EndpointView.FOV);
			// Keep the camera post-process stack enabled while parked. Distortion is
			// disabled by its own scalar parameters; fading the whole stack at the chase
			// endpoint also fades unrelated settings and causes a final image pop.
			TransCam->PostProcessBlendWeight = 1.0f;
		}
	}
	AdvanceControls(Dt);
}

void UTalonControlsComponent::UpdateDebugText()
{
	if (!HudRoot.IsValid() || !FlightHudWidget.IsValid()) return;
	HudRoot->SetVisibility(bShowOnScreenStatus ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
	if (!bShowOnScreenStatus) return;

	const float YawMix = (bInvertRudderMix ? -1.0f : 1.0f) * CurrentRudder;
	// Map physical pilot-left (-Y = Hinge_*_R) and pilot-right (+Y = Hinge_*_L) to top-down schematic left/right
	const float PilotRightAil = (bInvertAileronLeft ? 1.0f : -1.0f) * CurrentAileron * MaxAileronLeftDeg;
	const float PilotLeftAil = (bInvertAileronRight ? -1.0f : 1.0f) * CurrentAileron * MaxAileronRightDeg;
	const float PilotRightVTail = (bInvertVTailLeft ? -1.0f : 1.0f) * FMath::Clamp(-CurrentElevator * MaxVTailLeftDeg + YawMix * MaxVTailLeftDeg, -MaxVTailLeftDeg, MaxVTailLeftDeg);
	const float PilotLeftVTail = (bInvertVTailRight ? -1.0f : 1.0f) * FMath::Clamp(-CurrentElevator * MaxVTailRightDeg - YawMix * MaxVTailRightDeg, -MaxVTailRightDeg, MaxVTailRightDeg);

	FTalonHudTelemetry T;
	T.AileronCmd = CurrentAileron;
	T.ElevatorCmd = CurrentElevator;
	T.RudderCmd = CurrentRudder;
	T.AilLeftDeg = PilotLeftAil;
	T.AilRightDeg = PilotRightAil;
	T.VTailLeftDeg = PilotLeftVTail;
	T.VTailRightDeg = PilotRightVTail;
	T.MaxSurfaceDeg = FMath::Max(1.0f, FMath::Max(MaxAileronLeftDeg, MaxVTailLeftDeg));
	T.PropRPM = CurrentPropellerRPM;
	T.MaxPropRPM = FMath::Max(1.0f, VisualMaxRPM * PropellerRPMScale);
	T.PropPhaseRad = PropellerPhaseRad;
	T.bPropEnabled = bPropellerToggled;
	T.CameraAspectRatio = 0.0f;
	T.bCameraTestMode = false;
	T.bFlightSimMode = false;
	T.bBridgeConnected = bLiveBridgeConnected;
	T.BridgeListenPort = LiveBridgePort;
	T.SimTimeSec = LiveSimTimeSec;
	T.AirspeedKmh = LiveAirspeedKmh;
	T.AirspeedMps = LiveAirspeedMps;
	T.AltitudeAglM = LiveAltAglM;
	T.LoadFactorG = LiveLoadFactorG;
	T.AlphaDeg = LiveAlphaDeg;
	T.RollDeg = LiveRollDeg;
	T.PitchDeg = LivePitchDeg;
	T.HeadingDeg = LiveHeadingDeg;
	T.RealPropRPM = LiveRealPropRPM;
	T.ThrottleNorm = LiveThrottleNorm;
	T.NorthM = LiveNorthM;
	T.EastM = LiveEastM;
	T.VelNorthMps = LiveVelNorthMps;
	T.VelEastMps = LiveVelEastMps;
	T.VelUpMps = LiveVelUpMps;
	T.RollRateDps = LiveRollRateDps;
	T.PitchRateDps = LivePitchRateDps;
	T.YawRateDps = LiveYawRateDps;
	T.PhaseText = LivePhaseText;
	T.bIsNoseCameraActive = true;
	if (UWorld* World = GetWorld())
	{
		const FString MapName = World->GetMapName();
		T.bCameraTestMode = MapName.Contains(TEXT("L_CameraTest"));
		T.bFlightSimMode = MapName.Contains(TEXT("L_FlightTest")) || MapName.Contains(TEXT("L_TargetTrackingTest")) || MapName.Contains(TEXT("L_LockOn")) || MapName.Contains(TEXT("L_Kamikaze")) || bLiveBridgeConnected;
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (AActor* ViewTarget = PC->GetViewTarget())
			{
				T.bIsNoseCameraActive = (bCameraTransitionActive || ViewTarget == TransitionCamera.Get())
					? (!bTargetExternalView)
					: ViewTarget->ActorHasTag(FName(TEXT("NoseCameraView")));
				if (UCameraComponent* Cam = ViewTarget->FindComponentByClass<UCameraComponent>())
				{
					if (Cam->bConstrainAspectRatio && Cam->AspectRatio > 0.01f)
					{
						T.CameraAspectRatio = Cam->AspectRatio;
					}
				}
			}
		}
	}
	FlightHudWidget->SetTelemetry(T);
}

void UTalonControlsComponent::UpdateAileronTarget() { TargetAileron = FMath::Clamp((bL ? 1.0f : 0.0f) - (bJ ? 1.0f : 0.0f), -1.0f, 1.0f); }
void UTalonControlsComponent::UpdateElevatorTarget() { TargetElevator = FMath::Clamp((bI ? 1.0f : 0.0f) - (bK ? 1.0f : 0.0f), -1.0f, 1.0f); }
void UTalonControlsComponent::UpdateRudderTarget() { TargetRudder = FMath::Clamp((bO ? 1.0f : 0.0f) - (bU ? 1.0f : 0.0f), -1.0f, 1.0f); }
void UTalonControlsComponent::IPressed() { bI = true; UpdateElevatorTarget(); }
void UTalonControlsComponent::IReleased() { bI = false; UpdateElevatorTarget(); }
void UTalonControlsComponent::KPressed() { bK = true; UpdateElevatorTarget(); }
void UTalonControlsComponent::KReleased() { bK = false; UpdateElevatorTarget(); }
void UTalonControlsComponent::JPressed() { bJ = true; UpdateAileronTarget(); }
void UTalonControlsComponent::JReleased() { bJ = false; UpdateAileronTarget(); }
void UTalonControlsComponent::LPressed() { bL = true; UpdateAileronTarget(); }
void UTalonControlsComponent::LReleased() { bL = false; UpdateAileronTarget(); }
void UTalonControlsComponent::UPressed() { bU = true; UpdateRudderTarget(); }
void UTalonControlsComponent::UReleased() { bU = false; UpdateRudderTarget(); }
void UTalonControlsComponent::OPressed() { bO = true; UpdateRudderTarget(); }
void UTalonControlsComponent::OReleased() { bO = false; UpdateRudderTarget(); }
void UTalonControlsComponent::TogglePropeller() { bPropellerToggled = !bPropellerToggled; SetPropellerRPM(bPropellerToggled ? VisualMaxRPM : 0.0f); }
void UTalonControlsComponent::PPressed() { TogglePropeller(); }
void UTalonControlsComponent::ResetControls() { bI = bK = bJ = bL = bU = bO = false; TargetAileron = TargetElevator = TargetRudder = 0.0f; bPropellerToggled = false; SetPropellerRPM(0.0f); }
void UTalonControlsComponent::RPressed() { ResetControls(); }
void UTalonControlsComponent::HPressed()
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ATalonKamikazeMissionManager> It(World); It; ++It)
		{
			It->ToggleHudVisibility();
			return;
		}
		for (TActorIterator<ATalonHssFailsafeManager> It(World); It; ++It)
		{
			It->ToggleHudVisibility();
			return;
		}
		for (TActorIterator<ATalonLockOnMissionManager> It(World); It; ++It)
		{
			It->ToggleHudVisibility();
			return;
		}
		for (TActorIterator<ATalonTargetTrackingManager> It(World); It; ++It)
		{
			It->ToggleHudVisibility();
			return;
		}
	}
	bShowOnScreenStatus = !bShowOnScreenStatus;
	UpdateDebugText();
}

void UTalonControlsComponent::CPressed()
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<ATalonKamikazeMissionManager> It(World); It; ++It)
		{
			It->ToggleCameraView();
			return;
		}
		for (TActorIterator<ATalonHssFailsafeManager> It(World); It; ++It)
		{
			It->ToggleCameraView();
			return;
		}
		for (TActorIterator<ATalonLockOnMissionManager> It(World); It; ++It)
		{
			It->ToggleCameraView();
			return;
		}
		for (TActorIterator<ATalonTargetTrackingManager> It(World); It; ++It)
		{
			It->ToggleCameraView();
			return;
		}
	}
	ToggleCameraView();
}

void UTalonControlsComponent::CancelCameraTransition()
{
	CleanupCameraTransition();
}

void UTalonControlsComponent::CleanupCameraTransition()
{
	bCameraTransitionActive = false;
	if (ACameraActor* Cam = TransitionCamera.Get())
	{
		Cam->Destroy();
	}
	TransitionCamera.Reset();
	TransitionDistortionMID = nullptr;
	CachedNoseCamera.Reset();
	CachedExternalCamera.Reset();
}

void UTalonControlsComponent::UpdateCameraTransition(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	AActor* NoseActor = CachedNoseCamera.Get();
	AActor* ExtActor = CachedExternalCamera.Get();
	ACameraActor* TransActor = TransitionCamera.Get();
	if (!PC || !NoseActor || !ExtActor || !TransActor)
	{
		bCameraTransitionActive = false;
		return;
	}

	UCameraComponent* NoseCam = NoseActor->FindComponentByClass<UCameraComponent>();
	UCameraComponent* ExtCam = ExtActor->FindComponentByClass<UCameraComponent>();
	UCameraComponent* TransCam = TransActor->GetCameraComponent();
	if (!NoseCam || !ExtCam || !TransCam)
	{
		bCameraTransitionActive = false;
		return;
	}

	const float Dir = bTargetExternalView ? 1.0f : -1.0f;
	const float Step = DeltaSeconds / FMath::Max(0.05f, CameraTransitionDuration);
	CameraTransitionAlpha = FMath::Clamp(CameraTransitionAlpha + Dir * Step, 0.0f, 1.0f);

	// C2 quintic smootherstep: zero velocity AND zero acceleration at both endpoints
	const float A = CameraTransitionAlpha;
	const float S = A * A * A * (A * (A * 6.0f - 15.0f) + 10.0f);

	// Read exact rendered optical transforms & FOV (works accurately for both CineCameraComponent and CameraComponent)
	FMinimalViewInfo NoseView;
	FMinimalViewInfo ExtView;
	NoseCam->GetCameraView(0.0f, NoseView);
	ExtCam->GetCameraView(0.0f, ExtView);

	const FVector NoseLoc = NoseView.Location;
	const FQuat NoseRot = NoseView.Rotation.Quaternion();
	const FVector ExtLoc = ExtView.Location;
	const FQuat ExtRot = ExtView.Rotation.Quaternion();

	// Route the camera out in front of and above the fuselage before it moves behind the
	// aircraft. The old sin(x)^0.75 arc has an unbounded slope at its endpoints, which
	// creates a visible snap just before handoff. This polynomial arc has zero slope at
	// both ends and is symmetric, so reversing mid-transition follows the same smooth path.
	const float ArcWeight = 4.0f * S * (1.0f - S);
	FVector ArcPos = FMath::Lerp(NoseLoc, ExtLoc, S);
	ArcPos += NoseRot.GetForwardVector() * (120.0f * ArcWeight);
	ArcPos.Z += 120.0f * ArcWeight;
	const FQuat ArcRot = FQuat::Slerp(NoseRot, ExtRot, S).GetNormalized();

	// Smoothly interpolate FOV and distortion parameters. Keep the post-process stack
	// weight fixed so unrelated post-process settings cannot pop at the chase endpoint.
	const float CurFov = FMath::Lerp(NoseView.FOV, ExtView.FOV, S);
	const float DistAlpha = 1.0f - S;

	TransActor->SetActorLocationAndRotation(ArcPos, ArcRot, false, nullptr, ETeleportType::TeleportPhysics);
	TransCam->SetFieldOfView(CurFov);
	TransCam->PostProcessBlendWeight = 1.0f;

	if (TransitionDistortionMID)
	{
		TransitionDistortionMID->SetScalarParameterValue(FName(TEXT("EnableDistortion")), DistAlpha);
		TransitionDistortionMID->SetScalarParameterValue(FName(TEXT("DistortionScale")), FMath::Lerp(BaseDistortionScale, 1.0f, S));
		TransitionDistortionMID->SetScalarParameterValue(FName(TEXT("DistortionK1")), FMath::Lerp(BaseDistortionK1, 0.0f, S));
		TransitionDistortionMID->SetScalarParameterValue(FName(TEXT("DistortionK2")), FMath::Lerp(BaseDistortionK2, 0.0f, S));
	}

	// Keep TransitionCamera as the player view target. Swapping back to the endpoint
	// camera here introduces a one-frame camera-manager / post-process discontinuity.
	if (bTargetExternalView && CameraTransitionAlpha >= 1.0f)
	{
		bCameraTransitionActive = false;
	}
	else if (!bTargetExternalView && CameraTransitionAlpha <= 0.0f)
	{
		bCameraTransitionActive = false;
	}
}

bool UTalonControlsComponent::IsNoseCameraActive() const
{
	if (bCameraTransitionActive)
	{
		return !bTargetExternalView;
	}
	if (const UWorld* World = GetWorld())
	{
		if (const APlayerController* PC = World->GetFirstPlayerController())
		{
			if (const AActor* ViewTarget = PC->GetViewTarget())
			{
				if (ViewTarget == TransitionCamera.Get())
				{
					return !bTargetExternalView;
				}
				return ViewTarget->ActorHasTag(FName(TEXT("NoseCameraView")));
			}
		}
	}
	return true;
}

void UTalonControlsComponent::ToggleCameraView()
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC) return;

	AActor* NoseCamera = nullptr;
	AActor* ExternalCamera = nullptr;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Candidate = *It;
		if (Candidate->ActorHasTag(FName(TEXT("NoseCameraView")))) NoseCamera = Candidate;
		if (Candidate->ActorHasTag(FName(TEXT("TalonExternalView")))) ExternalCamera = Candidate;
	}
	if (!NoseCamera || !ExternalCamera)
	{
		UE_LOG(LogTemp, Warning, TEXT("TalonControls: camera toggle needs NoseCameraView and TalonExternalView actors in this level."));
		return;
	}

	CachedNoseCamera = NoseCamera;
	CachedExternalCamera = ExternalCamera;

	if (!bCameraTransitionActive)
	{
		const bool bCurrentlyNose = PC->GetViewTarget() == TransitionCamera.Get()
			? !bTargetExternalView
			: (PC->GetViewTarget() == NoseCamera);
		CameraTransitionAlpha = bCurrentlyNose ? 0.0f : 1.0f;
		bTargetExternalView = bCurrentlyNose;
	}
	else
	{
		// Pressing C mid-flight reverses smoothly from current position
		bTargetExternalView = !bTargetExternalView;
	}

	// Lazily spawn transient transition camera + dynamic lens distortion MID matching NoseCamera
	if (!TransitionCamera.IsValid())
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACameraActor* NewCam = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		if (!NewCam) return;
		NewCam->SetActorHiddenInGame(true);
		if (UCameraComponent* TransCam = NewCam->GetCameraComponent())
		{
			TransCam->bConstrainAspectRatio = false;
			TransCam->PostProcessBlendWeight = 1.0f;

			// Clone MI_IMX477_LensDistortion from NoseCamera if present so distortion fades continuously
			if (UCameraComponent* NoseCam = NoseCamera->FindComponentByClass<UCameraComponent>())
			{
				const TArray<FWeightedBlendable>& Blendables = NoseCam->PostProcessSettings.WeightedBlendables.Array;
				for (const FWeightedBlendable& WB : Blendables)
				{
					if (UMaterialInterface* Mat = Cast<UMaterialInterface>(WB.Object))
					{
						TransitionDistortionMID = UMaterialInstanceDynamic::Create(Mat, this);
						if (TransitionDistortionMID)
						{
							float Val = 0.0f;
							if (TransitionDistortionMID->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionScale"))), Val)) BaseDistortionScale = Val;
							if (TransitionDistortionMID->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionK1"))), Val)) BaseDistortionK1 = Val;
							if (TransitionDistortionMID->GetScalarParameterValue(FMaterialParameterInfo(FName(TEXT("DistortionK2"))), Val)) BaseDistortionK2 = Val;

							FWeightedBlendable DynWB;
							DynWB.Weight = 1.0f;
							DynWB.Object = TransitionDistortionMID;
							TransCam->PostProcessSettings.WeightedBlendables.Array.Add(DynWB);
						}
						break;
					}
				}
			}
		}
		TransitionCamera = NewCam;
	}

	bCameraTransitionActive = true;
	// Position TransitionCamera at the exact current viewpoint before switching view target (zero 1-frame flash)
	UpdateCameraTransition(0.0f);
	PC->SetViewTarget(TransitionCamera.Get());
}
