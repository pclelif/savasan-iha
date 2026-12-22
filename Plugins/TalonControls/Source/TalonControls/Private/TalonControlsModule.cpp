#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "TalonKamikazeMissionManager.h"
#include "TalonLockOnMissionManager.h"
#include "TalonTargetTrackingManager.h"

/**
 * Optional CLI-driven single-shot 4K AI sample exporter (active ONLY when -TalonCapture4K is passed).
 * Waits until the rival UAV or QR target is cleanly framed in bright daylight, exports one 4K raw PNG +
 * YOLO/metadata label via the manager's real Capture API, and exits cleanly. Zero overhead otherwise.
 */
class FTalonControlsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const TCHAR* Cmd = FCommandLine::Get();
		if (!FParse::Param(Cmd, TEXT("TalonCapture4K")))
		{
			return;
		}
		FParse::Value(Cmd, TEXT("TalonCaptureDelay="), MinDelaySec);
		FParse::Value(Cmd, TEXT("TalonCaptureTimeout="), MaxTimeoutSec);

		UE_LOG(LogTemp, Log, TEXT("TalonCapture4K: waiting for framed target (minDelay=%.1fs, timeout=%.1fs)"),
			MinDelaySec, MaxTimeoutSec);

		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FTalonControlsModule::OnTick));
	}

	virtual void ShutdownModule() override
	{
		if (TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
			TickerHandle.Reset();
		}
	}

private:
	float MinDelaySec = 3.0f;
	float MaxTimeoutSec = 35.0f;
	double ElapsedSec = 0.0;
	bool bStartedTracking = false;
	bool bDone = false;
	FTSTicker::FDelegateHandle TickerHandle;

	UWorld* FindGameWorld() const
	{
		if (!GEngine) return nullptr;
		for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
		{
			if (Ctx.World() && Ctx.World()->IsGameWorld() && Ctx.World()->HasBegunPlay())
			{
				return Ctx.World();
			}
		}
		return nullptr;
	}

	bool OnTick(float DeltaTime)
	{
		if (bDone) return false;
		UWorld* World = FindGameWorld();
		if (!World) return true;

		ElapsedSec += FMath::Clamp(static_cast<double>(DeltaTime), 0.0, 0.1);

		// Auto-start L_TargetTrackingTest scenario so rival flies into the AV zone
		if (!bStartedTracking && ElapsedSec >= 1.0)
		{
			for (TActorIterator<ATalonTargetTrackingManager> It(World); It; ++It)
			{
				It->StartScenario();
				bStartedTracking = true;
				break;
			}
		}

		if (ElapsedSec < static_cast<double>(MinDelaySec))
		{
			return true;
		}

		const bool bTimedOut = ElapsedSec >= static_cast<double>(MaxTimeoutSec);

		for (TActorIterator<ATalonLockOnMissionManager> It(World); It; ++It)
		{
			const FTalonLockOnSnapshot S = It->GetLatestSnapshot();
			const bool bFramed = (S.Rival1.bInHitZoneAV && S.Rival1.BBoxMaxPct >= 5.5f)
				|| (S.Rival2.bActive && S.Rival2.bInHitZoneAV && S.Rival2.BBoxMaxPct >= 5.5f);
			if (bFramed || bTimedOut)
			{
				const FString Saved = It->CaptureFullResRawSnapshot();
				UE_LOG(LogTemp, Log, TEXT("TalonCapture4K [LockOn]: saved=%s (R1=%.1f%%, R2=%.1f%%, t=%.1fs)"),
					*Saved, S.Rival1.BBoxMaxPct, S.Rival2.BBoxMaxPct, ElapsedSec);
				bDone = true;
				FPlatformMisc::RequestExit(false);
				return false;
			}
			return true;
		}

		for (TActorIterator<ATalonKamikazeMissionManager> It(World); It; ++It)
		{
			const FTalonKamikazeSnapshot S = It->GetLatestSnapshot();
			const bool bFramed = S.bGtInFrame && S.bGtClear && S.bGtFullAv && S.SlantRangeM > 18.0f && S.SlantRangeM < 46.0f;
			if (bFramed || bTimedOut)
			{
				const bool bOk = It->Capture4KRawAndQrLabel();
				UE_LOG(LogTemp, Log, TEXT("TalonCapture4K [Kamikaze]: ok=%d (range=%.1fm, elev=%.1fdeg, t=%.1fs)"),
					bOk ? 1 : 0, S.SlantRangeM, S.ElevationDeg, ElapsedSec);
				bDone = true;
				FPlatformMisc::RequestExit(false);
				return false;
			}
			return true;
		}

		for (TActorIterator<ATalonTargetTrackingManager> It(World); It; ++It)
		{
			const FTalonTargetGroundTruthSample S = It->GetLatestSample();
			const bool bFramed = S.bInHitZoneAV && S.BBoxMaxPct >= 6.0f;
			if (bFramed || bTimedOut)
			{
				const FString Saved = It->CaptureFullResRawSnapshot();
				UE_LOG(LogTemp, Log, TEXT("TalonCapture4K [TargetTracking]: saved=%s (size=%.1f%%, dist=%.1fm, t=%.1fs)"),
					*Saved, S.BBoxMaxPct, S.Distance3DM, ElapsedSec);
				bDone = true;
				FPlatformMisc::RequestExit(false);
				return false;
			}
			return true;
		}

		if (bTimedOut)
		{
			bDone = true;
			FPlatformMisc::RequestExit(false);
			return false;
		}
		return true;
	}
};

IMPLEMENT_MODULE(FTalonControlsModule, TalonControls)
