#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TalonCameraStreamActor.generated.h"

class ATalonFlightBridgeActor;
class FSocket;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

UENUM(BlueprintType)
enum class ETalonRtpEncoder : uint8
{
	Auto         UMETA(DisplayName = "Auto (NVENC / VideoToolbox / x264)"),
	NVENC        UMETA(DisplayName = "NVIDIA NVENC (h264_nvenc)"),
	VideoToolbox UMETA(DisplayName = "Apple VideoToolbox (h264_videotoolbox)"),
	LibX264      UMETA(DisplayName = "CPU x264 (libx264)")
};

/**
 * Streams an IMX477 SceneCapture2D Render Target (e.g. RT_IMX477_Stream)
 * as a low-latency RFC 6184 H.264 RTP/UDP video stream (QGC / VLC / GStreamer / ROS 2 compatible),
 * while optionally keeping the legacy TCP JPEG server on port 5510 for existing test suites.
 *
 * Primary RTP/UDP H.264 stream (default: 192.168.56.101:5600, 640x480 @ 25 FPS, 1.5 Mbps):
 *   - Raw BGRA/RGBA GPU readback frames are piped to FFmpeg (h264_nvenc / h264_videotoolbox / libx264)
 *     with zero B-frames, 1-second GOP, periodic SPS/PPS headers, and 1200-byte RTP packets.
 *
 * Legacy TCP JPEG binary frame header (28 bytes, big-endian network byte order, zero CPU cost when idle):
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
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream", meta=(ClampMin="1.0", ClampMax="60.0")) float TargetFps = 25.0f;
	/** Target width applied to RT_IMX477_Stream (keep 4:3 for IMX477 optics: e.g. 640x480, 960x720, 1280x960). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream", meta=(ClampMin="320", ClampMax="4056")) int32 StreamWidth = 640;
	/** Target height applied to RT_IMX477_Stream (keep 4:3 for IMX477 optics: e.g. 640x480, 960x720, 1280x960). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream", meta=(ClampMin="240", ClampMax="3040")) int32 StreamHeight = 480;
	/** Disable expensive secondary-pass post-process/TAA flags on the stream SceneCapture2D while preserving lens distortion & daylight tonemapping. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") bool bOptimizeSceneCaptureShowFlags = true;

	// Primary low-latency H.264 RTP/UDP stream (QGroundControl / VLC / GStreamer / ROS 2)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") bool bEnableRtpStream = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") FString RtpTargetIp = TEXT("192.168.56.101");
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP", meta=(ClampMin="1024", ClampMax="65535")) int32 RtpTargetPort = 5600;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP", meta=(ClampMin="500", ClampMax="25000")) int32 RtpBitrateKbps = 1500;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP", meta=(ClampMin="96", ClampMax="127")) int32 RtpPayloadType = 96;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP", meta=(ClampMin="512", ClampMax="1400")) int32 RtpPacketSizeBytes = 1200;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") ETalonRtpEncoder RtpEncoder = ETalonRtpEncoder::Auto;
	/** Optional extra "ip:port" RTP targets (e.g. "127.0.0.1:5600" for simultaneous QGC/VLC via single-encode tee). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") TArray<FString> ExtraRtpTargets;
	/** Automatically mirror RTP/UDP stream to 127.0.0.1:<RtpTargetPort> (single-encode tee) for same-PC AI / VLC tests. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") bool bAlsoStreamToLocalhost = true;
	/** Optional explicit ffmpeg executable path; auto-discovered from Sim/bin, PATH, and standard install folders when empty. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") FString FfmpegExecutablePath;
	/** Write a live SDP file to Saved/talon_h264_rtp.sdp so VLC/FFplay can open the stream directly. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|RTP") bool bWriteSdpFile = true;

	// Legacy TCP JPEG server (kept optional for existing vision/mission tests; zero JPEG CPU load when no TCP client is connected)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|LegacyTCP") bool bEnableTcpStream = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|LegacyTCP") int32 ListenPort = 5510;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|LegacyTCP") bool bBindLocalhostOnly = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|LegacyTCP", meta=(ClampMin="10", ClampMax="100")) int32 JpegQuality = 60;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream|LegacyTCP") int32 MaxClients = 4;

	/** Optional explicit render target; if unset, auto-resolves the scene capture target, then RT_IMX477_Stream / RT_IMX477_Preview. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") TObjectPtr<UTextureRenderTarget2D> RenderTarget = nullptr;

	/** Optional flight bridge actor used to stamp frames with JSBSim sim time when connected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Talon|CameraStream") TObjectPtr<ATalonFlightBridgeActor> FlightBridge = nullptr;

	UFUNCTION(BlueprintPure, Category="Talon|CameraStream") int32 GetConnectedClientCount() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream") int32 GetFramesSentCount() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream") int32 GetLastJpegSizeBytes() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream|RTP") bool IsRtpStreamRunning() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream|RTP") int32 GetRtpFramesSentCount() const;
	UFUNCTION(BlueprintPure, Category="Talon|CameraStream|RTP") FString GetActiveRtpEncoderName() const;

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
