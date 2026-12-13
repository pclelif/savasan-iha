#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonCameraStreamActor.generated.h"

class ATalonFlightBridgeActor;
class FSocket;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

/**
 * Streams an IMX477 SceneCapture2D Render Target (e.g. RT_IMX477_Stream)
 * continuously over TCP as length-prefixed JPEG frames (20-30 FPS) for ROS 2.
 *
 * Binary frame header (28 bytes, big-endian network byte order):
 *   [0..3]   4-byte magic: "TJPG"
 *   [4..7]   uint32 frame_seq
 *   [8..15]  double timestamp_sec (JSBSim sim time if bridge connected, else UE world time)
 *   [16..17] uint16 width
 *   [18..19] uint16 height
 *   [20..23] uint32 jpeg_size
 *   [24..27] uint32 flags (bit 0 = 1: IMX477 distorted stream)
 *   [28..]   jpeg_size bytes of raw JPEG image data
 */
UCLASS(Blueprintable, ClassGroup=(Talon))
class TALONCONTROLS_API ATalonCameraStreamActor : public AActor
{
	GENERATED_BODY()

public:
	ATalonCameraStreamActor();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") bool bStreamEnabled = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") int32 ListenPort = 5510;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") bool bBindLocalhostOnly = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream", meta=(ClampMin="1.0", ClampMax="60.0")) float TargetFps = 25.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream", meta=(ClampMin="10", ClampMax="100")) int32 JpegQuality = 60;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") int32 MaxClients = 4;

	/** Optional explicit render target; if unset, auto-resolves the scene capture target, then RT_IMX477_Stream / RT_IMX477_Preview. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") TObjectPtr<UTextureRenderTarget2D> RenderTarget = nullptr;

	/** Optional flight bridge actor used to stamp frames with JSBSim sim time when connected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") TObjectPtr<ATalonFlightBridgeActor> FlightBridge = nullptr;

	UFUNCTION(BlueprintPure, Category="Talon|CameraStream") int32 GetConnectedClientCount() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream") int32 GetFramesSentCount() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream") int32 GetLastJpegSizeBytes() const;

	/** One-shot helper for verifying JPEG encoding from the active Render Target to disk. */
	UFUNCTION(BlueprintCallable, Category="Talon|CameraStream") bool SaveTestJpeg(const FString& FilePath);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	struct FStreamSharedState;
	TSharedPtr<FStreamSharedState, ESPMode::ThreadSafe> SharedState;
	UPROPERTY(Transient)
	TObjectPtr<USceneCaptureComponent2D> SceneCapture = nullptr;

	FSocket* ListenSocket = nullptr;
	double LastEnqueueWorldTime = -100.0;

	void OpenServerSocket();
	void CloseServerSocket();
	void AcceptPendingClients();
	void ResolveDependencies();
	double GetCurrentFrameTimestampSec() const;
};
