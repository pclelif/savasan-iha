#include "TalonCameraStreamActor.h"
#include "TalonFlightBridgeActor.h"

#include "Async/Async.h"
#include "Common/TcpSocketBuilder.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RHI.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "TextureResource.h"

namespace
{
	constexpr int32 kNumReadbackSlots = 2;
	constexpr uint32 kDefaultImx477StreamWidth = 640;
	constexpr uint32 kDefaultImx477StreamHeight = 480;
	constexpr double kRtpRetryCooldownSec = 5.0;
	constexpr double kRtpStatsLogIntervalSec = 5.0;
	constexpr int32 kRtpPipeChunkBytes = 65536;

	uint32 SanitizeEvenDimension(int32 Value, int32 MinVal, int32 MaxVal, uint32 Fallback)
	{
		if (Value <= 0)
		{
			return Fallback;
		}
		int32 Clamped = FMath::Clamp(Value, MinVal, MaxVal);
		Clamped &= ~1; // H.264 yuv420p requires even width/height
		return static_cast<uint32>(FMath::Max(MinVal, Clamped));
	}

	void ApplyStreamSceneCaptureOptimizations(USceneCaptureComponent2D* Cap)
	{
		if (!Cap)
		{
			return;
		}
		// Keep EyeAdaptation / rendering state persistent so SceneCapture2D matches the bright
		// natural daylight PIE viewport instead of resetting to dark underexposed navy skies!
		Cap->bAlwaysPersistRenderingState = true;
		Cap->ShowFlags.SetTemporalAA(false);
		Cap->ShowFlags.SetMotionBlur(false);
		Cap->ShowFlags.SetBloom(false);
		Cap->ShowFlags.SetLensFlares(false);
		Cap->PostProcessBlendWeight = 1.0f;
		Cap->PostProcessSettings.bOverride_VignetteIntensity = true;
		Cap->PostProcessSettings.VignetteIntensity = 0.0f;
		Cap->PostProcessSettings.bOverride_MotionBlurAmount = true;
		Cap->PostProcessSettings.MotionBlurAmount = 0.0f;
		Cap->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Cap->PostProcessSettings.AutoExposureMethod = EAutoExposureMethod::AEM_Basic;
		Cap->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
		Cap->PostProcessSettings.AutoExposureMinBrightness = 1.0f;
		Cap->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
		Cap->PostProcessSettings.AutoExposureMaxBrightness = 1.0f;
		Cap->PostProcessSettings.bOverride_AutoExposureBias = true;
		Cap->PostProcessSettings.AutoExposureBias = 1.85f;

		static const TCHAR* OptionalDisableFlags[] = {
			TEXT("AmbientOcclusion"),
			TEXT("ScreenSpaceReflections"),
			TEXT("DepthOfField"),
			TEXT("VolumetricFog"),
		};
		for (const TCHAR* FlagName : OptionalDisableFlags)
		{
			const int32 FlagIdx = FEngineShowFlags::FindIndexByName(FlagName);
			if (FlagIdx != INDEX_NONE)
			{
				Cap->ShowFlags.SetSingleFlag(static_cast<uint32>(FlagIdx), false);
			}
		}
	}

	struct FRtpStreamConfig
	{
		bool bEnabled = false;
		FString TargetIp;
		int32 TargetPort = 5600;
		int32 Fps = 25;
		int32 BitrateKbps = 1500;
		int32 PayloadType = 96;
		int32 PacketSizeBytes = 1200;
		ETalonRtpEncoder EncoderPref = ETalonRtpEncoder::Auto;
		TArray<FString> ExtraTargets;
		FString ExplicitFfmpegPath;
		bool bWriteSdpFile = true;
		FString SdpOutputPath;

		bool IsSameStreamParams(const FRtpStreamConfig& Other) const
		{
			return TargetIp == Other.TargetIp
				&& TargetPort == Other.TargetPort
				&& Fps == Other.Fps
				&& BitrateKbps == Other.BitrateKbps
				&& PayloadType == Other.PayloadType
				&& PacketSizeBytes == Other.PacketSizeBytes
				&& EncoderPref == Other.EncoderPref
				&& ExtraTargets == Other.ExtraTargets
				&& ExplicitFfmpegPath == Other.ExplicitFfmpegPath
				&& bWriteSdpFile == Other.bWriteSdpFile;
		}
	};

	const TCHAR* GetEncoderCodecName(ETalonRtpEncoder Enc)
	{
		switch (Enc)
		{
		case ETalonRtpEncoder::NVENC:        return TEXT("h264_nvenc");
		case ETalonRtpEncoder::VideoToolbox: return TEXT("h264_videotoolbox");
		case ETalonRtpEncoder::LibX264:      return TEXT("libx264");
		default:                             return TEXT("libx264");
		}
	}

	TArray<ETalonRtpEncoder> BuildEncoderCandidates(ETalonRtpEncoder Pref)
	{
		TArray<ETalonRtpEncoder> Out;
		if (Pref != ETalonRtpEncoder::Auto)
		{
			Out.Add(Pref);
			return Out;
		}
#if PLATFORM_MAC
		Out.Add(ETalonRtpEncoder::VideoToolbox);
		Out.Add(ETalonRtpEncoder::LibX264);
#else
		Out.Add(ETalonRtpEncoder::NVENC);
		Out.Add(ETalonRtpEncoder::LibX264);
#endif
		return Out;
	}

	FString ResolveFfmpegExecutable(const FString& ExplicitPath)
	{
		const FString Trimmed = ExplicitPath.TrimStartAndEnd();
		if (!Trimmed.IsEmpty() && FPaths::FileExists(Trimmed))
		{
			return FPaths::ConvertRelativePathToFull(Trimmed);
		}

#if PLATFORM_WINDOWS
		const FString ExeName = TEXT("ffmpeg.exe");
		const TCHAR* PathSep = TEXT(";");
#else
		const FString ExeName = TEXT("ffmpeg");
		const TCHAR* PathSep = TEXT(":");
#endif

		// 1. Project-local Sim/bin or Tools/ffmpeg/bin
		const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		TArray<FString> Candidates;
		Candidates.Add(FPaths::Combine(ProjectDir, TEXT("Sim/bin"), ExeName));
		Candidates.Add(FPaths::Combine(ProjectDir, TEXT("Tools/ffmpeg/bin"), ExeName));

		// 2. PATH environment variable entries
		const FString EnvPath = FPlatformMisc::GetEnvironmentVariable(TEXT("PATH"));
		if (!EnvPath.IsEmpty())
		{
			TArray<FString> PathDirs;
			EnvPath.ParseIntoArray(PathDirs, PathSep, true);
			for (const FString& Dir : PathDirs)
			{
				const FString CleanDir = Dir.TrimStartAndEnd().TrimQuotes();
				if (!CleanDir.IsEmpty())
				{
					Candidates.Add(FPaths::Combine(CleanDir, ExeName));
				}
			}
		}

		// 3. Common platform install locations
#if PLATFORM_WINDOWS
		Candidates.Add(TEXT("C:/ffmpeg/bin/ffmpeg.exe"));
		Candidates.Add(TEXT("C:/Program Files/ffmpeg/bin/ffmpeg.exe"));
		Candidates.Add(TEXT("C:/ProgramData/chocolatey/bin/ffmpeg.exe"));
		const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
		if (!LocalAppData.IsEmpty())
		{
			Candidates.Add(FPaths::Combine(LocalAppData, TEXT("Microsoft/WinGet/Links/ffmpeg.exe")));
		}
#elif PLATFORM_MAC
		Candidates.Add(TEXT("/opt/homebrew/bin/ffmpeg"));
		Candidates.Add(TEXT("/usr/local/bin/ffmpeg"));
		Candidates.Add(TEXT("/usr/bin/ffmpeg"));
#else
		Candidates.Add(TEXT("/usr/bin/ffmpeg"));
		Candidates.Add(TEXT("/usr/local/bin/ffmpeg"));
#endif

		for (const FString& Candidate : Candidates)
		{
			if (FPaths::FileExists(Candidate))
			{
				return FPaths::ConvertRelativePathToFull(Candidate);
			}
		}
		return FString();
	}

	bool ParseHostPortPair(const FString& Spec, FString& OutHost, int32& OutPort)
	{
		FString Trimmed = Spec.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			return false;
		}
		int32 ColonIdx = INDEX_NONE;
		if (!Trimmed.FindLastChar(TEXT(':'), ColonIdx) || ColonIdx <= 0 || ColonIdx >= Trimmed.Len() - 1)
		{
			return false;
		}
		const FString Host = Trimmed.Left(ColonIdx).TrimStartAndEnd();
		const FString PortStr = Trimmed.Mid(ColonIdx + 1).TrimStartAndEnd();
		if (Host.IsEmpty() || !PortStr.IsNumeric())
		{
			return false;
		}
		const int32 Port = FCString::Atoi(*PortStr);
		if (Port < 1024 || Port > 65535)
		{
			return false;
		}
		OutHost = Host;
		OutPort = Port;
		return true;
	}

	void WriteFallbackSdpFile(const FString& SdpPath, const FString& TargetIp, int32 TargetPort, int32 PayloadType)
	{
		const FString SdpContent = FString::Printf(
			TEXT("v=0\n")
			TEXT("o=- 0 0 IN IP4 127.0.0.1\n")
			TEXT("s=Talon1400 IMX477 H264 RTP\n")
			TEXT("c=IN IP4 %s\n")
			TEXT("t=0 0\n")
			TEXT("m=video %d RTP/AVP %d\n")
			TEXT("a=rtpmap:%d H264/90000\n")
			TEXT("a=fmtp:%d packetization-mode=1\n"),
			*TargetIp, TargetPort, PayloadType, PayloadType, PayloadType);
		FFileHelper::SaveStringToFile(SdpContent, *SdpPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	FString BuildFfmpegRtpArgs(
		const FRtpStreamConfig& Cfg,
		int32 Width,
		int32 Height,
		ERGBFormat RgbFormat,
		ETalonRtpEncoder Encoder,
		TArray<FString>& OutDestinations)
	{
		OutDestinations.Reset();
		const FString PrimaryHost = Cfg.TargetIp.TrimStartAndEnd();
		const int32 PrimaryPort = FMath::Clamp(Cfg.TargetPort, 1024, 65535);
		const int32 Fps = FMath::Clamp(Cfg.Fps, 1, 60);
		const int32 BitrateKbps = FMath::Clamp(Cfg.BitrateKbps, 500, 25000);
		const int32 BufSizeKbps = FMath::Max(250, BitrateKbps / 2);
		const int32 GopFrames = FMath::Max(1, Fps); // ~1 keyframe/sec for instant mid-flight join (QGC/VLC/ROS 2)
		const int32 PayloadType = FMath::Clamp(Cfg.PayloadType, 96, 127);
		const int32 PktSize = FMath::Clamp(Cfg.PacketSizeBytes, 512, 1400);
		const TCHAR* InputPixFmt = (RgbFormat == ERGBFormat::RGBA) ? TEXT("rgba") : TEXT("bgra");

		OutDestinations.Add(FString::Printf(TEXT("rtp://%s:%d?pkt_size=%d"), *PrimaryHost, PrimaryPort, PktSize));
		for (const FString& ExtraSpec : Cfg.ExtraTargets)
		{
			FString ExtraHost;
			int32 ExtraPort = 0;
			if (ParseHostPortPair(ExtraSpec, ExtraHost, ExtraPort))
			{
				const FString ExtraUrl = FString::Printf(TEXT("rtp://%s:%d?pkt_size=%d"), *ExtraHost, ExtraPort, PktSize);
				if (!OutDestinations.Contains(ExtraUrl))
				{
					OutDestinations.Add(ExtraUrl);
				}
			}
		}

		FString EncoderArgs;
		switch (Encoder)
		{
		case ETalonRtpEncoder::NVENC:
			EncoderArgs = FString::Printf(
				TEXT("-c:v h264_nvenc -preset p1 -tune ull -zerolatency 1 -profile:v baseline -pix_fmt yuv420p ")
				TEXT("-rc cbr -b:v %dk -maxrate %dk -bufsize %dk -g %d -bf 0 -forced-idr 1 -bsf:v dump_extra"),
				BitrateKbps, BitrateKbps, BufSizeKbps, GopFrames);
			break;
		case ETalonRtpEncoder::VideoToolbox:
			EncoderArgs = FString::Printf(
				TEXT("-c:v h264_videotoolbox -realtime 1 -allow_sw 1 -profile:v baseline -pix_fmt yuv420p ")
				TEXT("-b:v %dk -maxrate %dk -bufsize %dk -g %d -bf 0 -bsf:v dump_extra"),
				BitrateKbps, BitrateKbps, BufSizeKbps, GopFrames);
			break;
		case ETalonRtpEncoder::LibX264:
		default:
			EncoderArgs = FString::Printf(
				TEXT("-c:v libx264 -preset ultrafast -tune zerolatency -profile:v baseline -pix_fmt yuv420p ")
				TEXT("-b:v %dk -maxrate %dk -bufsize %dk -g %d -keyint_min %d -bf 0 ")
				TEXT("-x264-params repeat-headers=1:scenecut=0:intra-refresh=0"),
				BitrateKbps, BitrateKbps, BufSizeKbps, GopFrames, GopFrames);
			break;
		}

		FString OutputArgs;
		if (OutDestinations.Num() == 1)
		{
			FString SdpArg;
			if (Cfg.bWriteSdpFile && !Cfg.SdpOutputPath.IsEmpty())
			{
				SdpArg = FString::Printf(TEXT(" -sdp_file \"%s\""), *Cfg.SdpOutputPath);
			}
			OutputArgs = FString::Printf(
				TEXT("-payload_type %d -flush_packets 1%s -f rtp \"%s\""),
				PayloadType, *SdpArg, *OutDestinations[0]);
		}
		else
		{
			TArray<FString> Slaves;
			Slaves.Reserve(OutDestinations.Num());
			for (const FString& Url : OutDestinations)
			{
				Slaves.Add(FString::Printf(TEXT("[f=rtp:payload_type=%d:flush_packets=1]%s"), PayloadType, *Url));
			}
			const FString TeeTarget = FString::Join(Slaves, TEXT("|"));
			OutputArgs = FString::Printf(TEXT("-f tee \"%s\""), *TeeTarget);
		}

		return FString::Printf(
			TEXT("-hide_banner -loglevel warning -nostats -fflags nobuffer -flags low_delay ")
			TEXT("-f rawvideo -pix_fmt %s -s %dx%d -r %d -i pipe:0 -an %s %s"),
			InputPixFmt, Width, Height, Fps, *EncoderArgs, *OutputArgs);
	}

	FORCEINLINE void WriteBE16(uint8* Dst, uint16 Val)
	{
		Dst[0] = static_cast<uint8>((Val >> 8) & 0xFF);
		Dst[1] = static_cast<uint8>(Val & 0xFF);
	}

	FORCEINLINE void WriteBE32(uint8* Dst, uint32 Val)
	{
		Dst[0] = static_cast<uint8>((Val >> 24) & 0xFF);
		Dst[1] = static_cast<uint8>((Val >> 16) & 0xFF);
		Dst[2] = static_cast<uint8>((Val >> 8) & 0xFF);
		Dst[3] = static_cast<uint8>(Val & 0xFF);
	}

	FORCEINLINE void WriteBE64Double(uint8* Dst, double Val)
	{
		uint64 Bits = 0;
		FMemory::Memcpy(&Bits, &Val, sizeof(double));
		for (int32 i = 0; i < 8; ++i)
		{
			Dst[i] = static_cast<uint8>((Bits >> (56 - i * 8)) & 0xFF);
		}
	}

	const uint8* GetLinearToSrgbLut()
	{
		static uint8 Lut[256];
		static bool bInit = false;
		if (!bInit)
		{
			for (int32 i = 0; i < 256; ++i)
			{
				const float Lin = static_cast<float>(i) / 255.0f;
				const float Srgb = (Lin <= 0.0031308f)
					? (Lin * 12.92f)
					: (1.055f * FMath::Pow(Lin, 1.0f / 2.4f) - 0.055f);
				Lut[i] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Srgb * 255.0f), 0, 255));
			}
			bInit = true;
		}
		return Lut;
	}

	bool SendAllBytes(FSocket* Sock, const uint8* Data, int32 TotalLen, const TAtomic<bool>& bShuttingDown, ESocketErrors& OutError, int32& OutSent)
	{
		OutError = SE_NO_ERROR;
		OutSent = 0;
		if (!Sock || TotalLen <= 0)
		{
			return false;
		}
		ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		constexpr double kStallTimeoutSec = 8.0;
		double LastProgressSec = FPlatformTime::Seconds();
		int32 SentSoFar = 0;
		while (SentSoFar < TotalLen)
		{
			if (bShuttingDown.Load())
			{
				OutSent = SentSoFar;
				return false;
			}
			int32 BytesSent = 0;
			const bool bOk = Sock->Send(Data + SentSoFar, TotalLen - SentSoFar, BytesSent);
			if (bOk && BytesSent > 0)
			{
				SentSoFar += BytesSent;
				LastProgressSec = FPlatformTime::Seconds();
				continue;
			}

			const ESocketErrors Err = SocketSub ? SocketSub->GetLastErrorCode() : SE_NO_ERROR;
			const bool bWouldBlock = (bOk && BytesSent == 0) || Err == SE_EWOULDBLOCK || Err == SE_EINTR || Err == SE_NO_ERROR;
			if (!bWouldBlock)
			{
				OutError = Err;
				OutSent = SentSoFar;
				return false;
			}

			if ((FPlatformTime::Seconds() - LastProgressSec) >= kStallTimeoutSec)
			{
				OutError = SE_ETIMEDOUT;
				OutSent = SentSoFar;
				return false;
			}

			// Wait for the kernel TCP send buffer to drain over LAN/Tailscale without burning CPU
			if (!Sock->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(25)))
			{
				FPlatformProcess::Sleep(0.002f);
			}
		}
		OutSent = SentSoFar;
		return true;
	}
}

struct ATalonCameraStreamActor::FStreamSharedState
{
	struct FReadbackSlot
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		bool bInFlight = false;
		int32 Width = 0;
		int32 Height = 0;
		EPixelFormat Format = PF_Unknown;
		double TimestampSec = 0.0;
	};

	TAtomic<bool> bShuttingDown{ false };
	TAtomic<bool> bEncodeBusy{ false };
	TAtomic<uint32> FrameSeq{ 0 };
	TAtomic<uint32> RtpFrameSeq{ 0 };
	TAtomic<bool> bRtpRunning{ false };
	TAtomic<int32> ConnectedClientCount{ 0 };
	TAtomic<int32> LastJpegBytes{ 0 };

	// Render-thread-only readback ring buffer
	FReadbackSlot Slots[kNumReadbackSlots];
	int32 NextWriteSlot = 0;
	int32 NextReadSlot = 0;

	// Protected by ClientsMutex
	FCriticalSection ClientsMutex;
	TArray<FSocket*> ClientSockets;

	// RTP FFmpeg child process state (accessed from background frame worker & EndPlay)
	FCriticalSection RtpProcMutex;
	FProcHandle RtpProcHandle;
	void* RtpStdinWritePipe = nullptr;
	void* RtpStderrReadPipe = nullptr;
	FRtpStreamConfig ActiveRtpConfig;
	int32 ActiveRtpWidth = 0;
	int32 ActiveRtpHeight = 0;
	ERGBFormat ActiveRtpFormat = ERGBFormat::BGRA;
	TArray<ETalonRtpEncoder> EncoderCandidates;
	int32 CandidateIndex = 0;
	int32 SessionFramesWritten = 0;
	int32 StatsWindowFrames = 0;
	double StatsWindowStartSec = 0.0;
	double LastRtpRetrySec = -100.0;
	bool bLoggedMissingFfmpeg = false;
	FString ActiveEncoderName;
	FString RtpStderrBuffer;

	bool CanAttemptRtpNow(double NowSec)
	{
		if (bRtpRunning.Load())
		{
			return true;
		}
		FScopeLock Lock(&RtpProcMutex);
		return (NowSec - LastRtpRetrySec) >= kRtpRetryCooldownSec;
	}

	FString GetActiveEncoderNameCopy()
	{
		FScopeLock Lock(&RtpProcMutex);
		return ActiveEncoderName;
	}

	void DrainRtpStderrLocked()
	{
		if (!RtpStderrReadPipe)
		{
			return;
		}
		const FString Chunk = FPlatformProcess::ReadPipe(RtpStderrReadPipe);
		if (!Chunk.IsEmpty())
		{
			RtpStderrBuffer += Chunk;
			if (RtpStderrBuffer.Len() > 2048)
			{
				RtpStderrBuffer = RtpStderrBuffer.Right(2048);
			}
		}
	}

	void TerminateRtpProcessOnly()
	{
		FScopeLock Lock(&RtpProcMutex);
		if (RtpProcHandle.IsValid() && FPlatformProcess::IsProcRunning(RtpProcHandle))
		{
			FPlatformProcess::TerminateProc(RtpProcHandle, true);
		}
		bRtpRunning.Store(false);
	}

	void CloseRtpSessionLocked()
	{
		DrainRtpStderrLocked();
		if (RtpStdinWritePipe)
		{
			FPlatformProcess::ClosePipe(nullptr, RtpStdinWritePipe);
			RtpStdinWritePipe = nullptr;
		}
		if (RtpProcHandle.IsValid())
		{
			if (FPlatformProcess::IsProcRunning(RtpProcHandle))
			{
				FPlatformProcess::TerminateProc(RtpProcHandle, true);
			}
			FPlatformProcess::CloseProc(RtpProcHandle);
			RtpProcHandle.Reset();
		}
		if (RtpStderrReadPipe)
		{
			FPlatformProcess::ClosePipe(RtpStderrReadPipe, nullptr);
			RtpStderrReadPipe = nullptr;
		}
		bRtpRunning.Store(false);
		ActiveEncoderName.Reset();
		SessionFramesWritten = 0;
		StatsWindowFrames = 0;
		StatsWindowStartSec = 0.0;
	}

	void CloseRtpSession()
	{
		FScopeLock Lock(&RtpProcMutex);
		CloseRtpSessionLocked();
	}

	bool StartRtpSessionLocked(const FRtpStreamConfig& Cfg, int32 W, int32 H, ERGBFormat RgbFormat)
	{
		CloseRtpSessionLocked();

		const FString TargetIp = Cfg.TargetIp.TrimStartAndEnd();
		if (TargetIp.IsEmpty())
		{
			LastRtpRetrySec = FPlatformTime::Seconds();
			return false;
		}

		const FString FfmpegPath = ResolveFfmpegExecutable(Cfg.ExplicitFfmpegPath);
		if (FfmpegPath.IsEmpty())
		{
			if (!bLoggedMissingFfmpeg)
			{
				UE_LOG(LogTemp, Warning,
					TEXT("TalonCameraStream: RTP/UDP H.264 stream enabled (%s:%d) but 'ffmpeg' was not found. ")
					TEXT("Install FFmpeg (Windows: 'winget install Gyan.FFmpeg' or place ffmpeg.exe in Sim/bin; macOS: 'brew install ffmpeg') ")
					TEXT("or set FfmpegExecutablePath. Legacy TCP 5510 remains available."),
					*TargetIp, Cfg.TargetPort);
				bLoggedMissingFfmpeg = true;
			}
			LastRtpRetrySec = FPlatformTime::Seconds();
			return false;
		}
		bLoggedMissingFfmpeg = false;

		if (EncoderCandidates.Num() == 0 || !ActiveRtpConfig.IsSameStreamParams(Cfg) ||
			ActiveRtpWidth != W || ActiveRtpHeight != H || ActiveRtpFormat != RgbFormat)
		{
			EncoderCandidates = BuildEncoderCandidates(Cfg.EncoderPref);
			CandidateIndex = 0;
		}

		if (CandidateIndex >= EncoderCandidates.Num())
		{
			CandidateIndex = 0;
			LastRtpRetrySec = FPlatformTime::Seconds();
			return false;
		}

		const ETalonRtpEncoder ChosenEncoder = EncoderCandidates[CandidateIndex];
		TArray<FString> Destinations;
		const FString Args = BuildFfmpegRtpArgs(Cfg, W, H, RgbFormat, ChosenEncoder, Destinations);

		if (Cfg.bWriteSdpFile && !Cfg.SdpOutputPath.IsEmpty() && Destinations.Num() > 1)
		{
			WriteFallbackSdpFile(Cfg.SdpOutputPath, TargetIp, Cfg.TargetPort, Cfg.PayloadType);
		}

		void* StdinReadChild = nullptr;
		void* StdinWriteParent = nullptr;
		// bWritePipeLocal = true -> StdinReadChild is inheritable by ffmpeg; StdinWriteParent stays parent-local.
		if (!FPlatformProcess::CreatePipe(StdinReadChild, StdinWriteParent, true))
		{
			UE_LOG(LogTemp, Error, TEXT("TalonCameraStream: failed to create FFmpeg stdin pipe"));
			LastRtpRetrySec = FPlatformTime::Seconds();
			return false;
		}

		void* StderrReadParent = nullptr;
		void* StderrWriteChild = nullptr;
		// bWritePipeLocal = false -> StderrWriteChild is inheritable by ffmpeg; StderrReadParent stays parent-local.
		if (!FPlatformProcess::CreatePipe(StderrReadParent, StderrWriteChild, false))
		{
			FPlatformProcess::ClosePipe(StdinReadChild, StdinWriteParent);
			UE_LOG(LogTemp, Error, TEXT("TalonCameraStream: failed to create FFmpeg stderr pipe"));
			LastRtpRetrySec = FPlatformTime::Seconds();
			return false;
		}

		uint32 ProcId = 0;
		RtpProcHandle = FPlatformProcess::CreateProc(
			*FfmpegPath,
			*Args,
			false,
			true,
			true,
			&ProcId,
			0,
			nullptr,
			StderrWriteChild,
			StdinReadChild);

		// Close child-side pipe endpoints in parent so EOF/exit is detected cleanly.
		FPlatformProcess::ClosePipe(StdinReadChild, nullptr);
		FPlatformProcess::ClosePipe(nullptr, StderrWriteChild);

		if (!RtpProcHandle.IsValid())
		{
			FPlatformProcess::ClosePipe(nullptr, StdinWriteParent);
			FPlatformProcess::ClosePipe(StderrReadParent, nullptr);
			UE_LOG(LogTemp, Error, TEXT("TalonCameraStream: failed to launch FFmpeg at '%s'"), *FfmpegPath);
			LastRtpRetrySec = FPlatformTime::Seconds();
			return false;
		}

		RtpStdinWritePipe = StdinWriteParent;
		RtpStderrReadPipe = StderrReadParent;
		ActiveRtpConfig = Cfg;
		ActiveRtpWidth = W;
		ActiveRtpHeight = H;
		ActiveRtpFormat = RgbFormat;
		ActiveEncoderName = GetEncoderCodecName(ChosenEncoder);
		RtpStderrBuffer.Reset();
		SessionFramesWritten = 0;
		StatsWindowFrames = 0;
		StatsWindowStartSec = FPlatformTime::Seconds();
		bRtpRunning.Store(true);

		UE_LOG(LogTemp, Log,
			TEXT("TalonCameraStream: started RTP/UDP H.264 stream (%dx%d @ %d FPS, %d kbps, encoder=%s, dest=%s, pid=%u)"),
			W, H, Cfg.Fps, Cfg.BitrateKbps, *ActiveEncoderName, *FString::Join(Destinations, TEXT(", ")), ProcId);
		return true;
	}

	bool SendFrameToRtp(const uint8* PixelData, int32 DataLen, int32 W, int32 H, ERGBFormat RgbFormat, const FRtpStreamConfig& Cfg)
	{
		if (bShuttingDown.Load() || !Cfg.bEnabled || !PixelData || DataLen <= 0)
		{
			return false;
		}

		FScopeLock Lock(&RtpProcMutex);
		if (bShuttingDown.Load())
		{
			return false;
		}

		const bool bParamsChanged = !ActiveRtpConfig.IsSameStreamParams(Cfg)
			|| ActiveRtpWidth != W
			|| ActiveRtpHeight != H
			|| ActiveRtpFormat != RgbFormat;
		const bool bProcExited = bRtpRunning.Load()
			&& (!RtpProcHandle.IsValid() || !FPlatformProcess::IsProcRunning(RtpProcHandle));
		const bool bNeedsStart = !bRtpRunning.Load() || bParamsChanged || bProcExited;

		if (bNeedsStart)
		{
			const double NowSec = FPlatformTime::Seconds();
			if (bProcExited && !bParamsChanged)
			{
				DrainRtpStderrLocked();
				const bool bEarlyExit = (SessionFramesWritten < 5);
				const FString ErrMsg = RtpStderrBuffer.TrimStartAndEnd();
				const FString FailedEnc = ActiveEncoderName;
				CloseRtpSessionLocked();

				if (bEarlyExit && (CandidateIndex + 1) < EncoderCandidates.Num())
				{
					++CandidateIndex;
					UE_LOG(LogTemp, Warning, TEXT("TalonCameraStream: RTP encoder '%s' exited early (%s); falling back to '%s'"),
						*FailedEnc, *ErrMsg, GetEncoderCodecName(EncoderCandidates[CandidateIndex]));
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("TalonCameraStream: FFmpeg RTP process exited (encoder=%s, err=%s); retrying in %.0fs"),
						*FailedEnc, *ErrMsg, kRtpRetryCooldownSec);
					CandidateIndex = 0;
					LastRtpRetrySec = NowSec;
					return false;
				}
			}

			if (!bRtpRunning.Load() && !bParamsChanged && (NowSec - LastRtpRetrySec) < kRtpRetryCooldownSec && CandidateIndex == 0)
			{
				return false;
			}
			if (!StartRtpSessionLocked(Cfg, W, H, RgbFormat))
			{
				return false;
			}
		}

		DrainRtpStderrLocked();

		int32 Offset = 0;
		bool bWriteOk = true;
		while (Offset < DataLen)
		{
			if (bShuttingDown.Load())
			{
				return false;
			}
			const int32 ToWrite = FMath::Min(kRtpPipeChunkBytes, DataLen - Offset);
			int32 Written = 0;
			if (!FPlatformProcess::WritePipe(RtpStdinWritePipe, PixelData + Offset, ToWrite, &Written) || Written <= 0)
			{
				bWriteOk = false;
				break;
			}
			Offset += Written;
		}

		DrainRtpStderrLocked();

		if (!bWriteOk)
		{
			const bool bEarlyFailure = (SessionFramesWritten < 5);
			const FString FailedEnc = ActiveEncoderName;
			const FString ErrMsg = RtpStderrBuffer.TrimStartAndEnd();
			CloseRtpSessionLocked();

			if (bEarlyFailure && (CandidateIndex + 1) < EncoderCandidates.Num())
			{
				++CandidateIndex;
				UE_LOG(LogTemp, Warning, TEXT("TalonCameraStream: RTP encoder '%s' failed (%s); falling back to '%s'"),
					*FailedEnc, *ErrMsg, GetEncoderCodecName(EncoderCandidates[CandidateIndex]));
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("TalonCameraStream: RTP pipe write failed (encoder=%s, err=%s); retrying in %.0fs"),
					*FailedEnc, *ErrMsg, kRtpRetryCooldownSec);
				CandidateIndex = 0;
				LastRtpRetrySec = FPlatformTime::Seconds();
			}
			return false;
		}

		++SessionFramesWritten;
		++StatsWindowFrames;
		const uint32 TotalSent = RtpFrameSeq.IncrementExchange() + 1;
		const double NowStatsSec = FPlatformTime::Seconds();
		if (StatsWindowStartSec > 0.0 && (NowStatsSec - StatsWindowStartSec) >= kRtpStatsLogIntervalSec)
		{
			const double Elapsed = NowStatsSec - StatsWindowStartSec;
			const double ActualFps = static_cast<double>(StatsWindowFrames) / FMath::Max(0.001, Elapsed);
			UE_LOG(LogTemp, Log,
				TEXT("TalonCameraStream [RTP stats]: %.1f fps | %dx%d | %d kbps | encoder=%s | total_frames=%u"),
				ActualFps, W, H, Cfg.BitrateKbps, *ActiveEncoderName, TotalSent);
			StatsWindowFrames = 0;
			StatsWindowStartSec = NowStatsSec;
		}
		return true;
	}

	void CloseAllClients()
	{
		FScopeLock Lock(&ClientsMutex);
		ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		for (FSocket* Client : ClientSockets)
		{
			if (Client)
			{
				Client->Close();
				if (SocketSub)
				{
					SocketSub->DestroySocket(Client);
				}
			}
		}
		ClientSockets.Empty();
		ConnectedClientCount.Store(0);
	}

	void BroadcastPacket(const uint8* Data, int32 Len)
	{
		FScopeLock Lock(&ClientsMutex);
		if (bShuttingDown.Load() || ClientSockets.Num() == 0)
		{
			return;
		}
		ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		for (int32 i = ClientSockets.Num() - 1; i >= 0; --i)
		{
			FSocket* Client = ClientSockets[i];
			ESocketErrors SendErr = SE_NO_ERROR;
			int32 BytesSent = 0;
			const bool bOk = Client
				&& (Client->GetConnectionState() != SCS_ConnectionError)
				&& SendAllBytes(Client, Data, Len, bShuttingDown, SendErr, BytesSent);
			if (!bOk)
			{
				const TCHAR* ErrStr = SocketSub ? SocketSub->GetSocketError(SendErr) : TEXT("unknown");
				UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: client disconnected (sent %d/%d bytes, err=%s)"),
					BytesSent, Len, ErrStr);
				if (Client)
				{
					Client->Close();
					if (SocketSub)
					{
						SocketSub->DestroySocket(Client);
					}
				}
				ClientSockets.RemoveAtSwap(i);
			}
		}
		ConnectedClientCount.Store(ClientSockets.Num());
	}
};

ATalonCameraStreamActor::ATalonCameraStreamActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	// Tick after physics/flight bridge so camera frame matches latest aircraft pose
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
}

void ATalonCameraStreamActor::BeginPlay()
{
	Super::BeginPlay();
	// Preload ImageWrapper on Game Thread so background encode tasks never touch module loading
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	SharedState = MakeShared<FStreamSharedState, ESPMode::ThreadSafe>();
	LastEnqueueWorldTime = -100.0;
	ResolveDependencies();
	if (bStreamEnabled && bEnableTcpStream)
	{
		OpenServerSocket();
	}
	if (bStreamEnabled && bEnableRtpStream)
	{
		UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: RTP/UDP H.264 stream armed -> %s:%d (%.1f FPS, %d kbps)"),
			*RtpTargetIp, RtpTargetPort, TargetFps, RtpBitrateKbps);
	}
}

void ATalonCameraStreamActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (SharedState.IsValid())
	{
		SharedState->bShuttingDown.Store(true);
		SharedState->CloseAllClients();
		// Terminate FFmpeg child first so any in-progress WritePipe unblocks immediately without racing handle closure.
		SharedState->TerminateRtpProcessOnly();

		TSharedPtr<FStreamSharedState, ESPMode::ThreadSafe> StateToClean = SharedState;
		ENQUEUE_RENDER_COMMAND(TalonCameraReadbackCleanup)(
			[StateToClean](FRHICommandListImmediate& RHICmdList)
			{
				for (int32 i = 0; i < kNumReadbackSlots; ++i)
				{
					StateToClean->Slots[i].Readback.Reset();
					StateToClean->Slots[i].bInFlight = false;
				}
			});
		FlushRenderingCommands();

		// Wait briefly if a background frame worker is finishing
		for (int32 Wait = 0; Wait < 100 && SharedState->bEncodeBusy.Load(); ++Wait)
		{
			FPlatformProcess::Sleep(0.005f);
		}
		SharedState->CloseRtpSession();
		SharedState.Reset();
	}

	CloseServerSocket();
	Super::EndPlay(EndPlayReason);
}

void ATalonCameraStreamActor::ResolveDependencies()
{
	UWorld* World = GetWorld();

	if (!FlightBridge && World)
	{
		for (TActorIterator<ATalonFlightBridgeActor> It(World); It; ++It)
		{
			FlightBridge = *It;
			break;
		}
	}

	if (World)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TArray<USceneCaptureComponent2D*> Caps;
			It->GetComponents<USceneCaptureComponent2D>(Caps);
			for (USceneCaptureComponent2D* Cap : Caps)
			{
				if (!Cap)
				{
					continue;
				}
				if (Cap->TextureTarget && (!RenderTarget || Cap->TextureTarget == RenderTarget))
				{
					if (!SceneCapture)
					{
						SceneCapture = Cap;
						if (!RenderTarget)
						{
							RenderTarget = Cap->TextureTarget;
							UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: auto-bound RenderTarget '%s' (%dx%d) from actor '%s'"),
								*RenderTarget->GetName(), RenderTarget->SizeX, RenderTarget->SizeY, *It->GetName());
						}
					}
					// Captures are driven at TargetFps below, avoiding redundant full scene renders.
					Cap->bCaptureEveryFrame = false;
					Cap->bCaptureOnMovement = false;
					if (bOptimizeSceneCaptureShowFlags)
					{
						ApplyStreamSceneCaptureOptimizations(Cap);
					}
				}
				else if (Cap->bCaptureEveryFrame)
				{
					UE_LOG(LogTemp, Warning,
						TEXT("TalonCameraStream: detected another active SceneCaptureComponent2D '%s' on actor '%s' with bCaptureEveryFrame=true (may add extra GPU pass)"),
						*Cap->GetName(), *It->GetName());
				}
			}
		}
	}

	if (!RenderTarget)
	{
		RenderTarget = LoadObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Talon1400/RT_IMX477_Stream.RT_IMX477_Stream"));
		if (!RenderTarget)
		{
			RenderTarget = LoadObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Talon1400/RT_IMX477_Preview.RT_IMX477_Preview"));
		}
		if (RenderTarget)
		{
			UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: loaded default RenderTarget '%s' (%dx%d, sRGB=%d)"),
				*RenderTarget->GetName(), RenderTarget->SizeX, RenderTarget->SizeY, RenderTarget->SRGB ? 1 : 0);
		}
	}

	// Apply configurable stream resolution to RT_IMX477_Stream (leaves RT_IMX477_Kamikaze & FullResolution untouched).
	if (RenderTarget && RenderTarget->GetName() == TEXT("RT_IMX477_Stream"))
	{
		const uint32 DesiredW = SanitizeEvenDimension(StreamWidth, 320, 4056, kDefaultImx477StreamWidth);
		const uint32 DesiredH = SanitizeEvenDimension(StreamHeight, 240, 3040, kDefaultImx477StreamHeight);
		if (RenderTarget->SizeX != static_cast<int32>(DesiredW) || RenderTarget->SizeY != static_cast<int32>(DesiredH))
		{
			UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: resizing RT_IMX477_Stream from %dx%d to %ux%u"),
				RenderTarget->SizeX, RenderTarget->SizeY, DesiredW, DesiredH);
			RenderTarget->ResizeTarget(DesiredW, DesiredH);
		}
	}

	if (SceneCapture && bOptimizeSceneCaptureShowFlags)
	{
		UE_LOG(LogTemp, Log,
			TEXT("TalonCameraStream: optimized SceneCapture '%s' (bCaptureEveryFrame=false, bAlwaysPersistRenderingState=false, TAA/MotionBlur/Bloom/LensFlares/AO/SSR/DOF/VolumetricFog disabled)"),
			*SceneCapture->GetName());
	}

	if (!SceneCapture && World)
	{
		UE_LOG(LogTemp, Warning, TEXT("TalonCameraStream: no SceneCaptureComponent2D found for the active RenderTarget; stream will read the target without triggering captures"));
	}
}

void ATalonCameraStreamActor::OpenServerSocket()
{
	CloseServerSocket();

	const FIPv4Address BindAddr = bBindLocalhostOnly ? FIPv4Address::InternalLoopback : FIPv4Address::Any;
	const uint16 Port = static_cast<uint16>(FMath::Clamp(ListenPort, 1024, 65535));
	const FIPv4Endpoint Endpoint(BindAddr, Port);

	ListenSocket = FTcpSocketBuilder(TEXT("TalonIMX477TcpServer"))
		.AsReusable()
		.AsNonBlocking()
		.BoundToEndpoint(Endpoint)
		.Listening(8)
		.WithSendBufferSize(131072)
		.Build();

	if (ListenSocket)
	{
		UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: TCP JPEG server listening on %s:%d (target %.1f FPS, Q=%d)"),
			*BindAddr.ToString(), Port, TargetFps, JpegQuality);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("TalonCameraStream: failed to bind TCP port %d"), Port);
	}
}

void ATalonCameraStreamActor::CloseServerSocket()
{
	if (ListenSocket)
	{
		ListenSocket->Close();
		if (ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			SocketSub->DestroySocket(ListenSocket);
		}
		ListenSocket = nullptr;
	}
}

void ATalonCameraStreamActor::AcceptPendingClients()
{
	if (!ListenSocket || !SharedState.IsValid()) return;

	bool bHasPending = false;
	while (ListenSocket->HasPendingConnection(bHasPending) && bHasPending)
	{
		TSharedRef<FInternetAddr> RemoteAddr = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
		FSocket* NewClient = ListenSocket->Accept(*RemoteAddr, TEXT("TalonIMX477TcpClient"));
		if (!NewClient) break;

		NewClient->SetNoDelay(true);
		NewClient->SetNonBlocking(true);
		int32 ActualSendBuf = 0;
		NewClient->SetSendBufferSize(131072, ActualSendBuf);

		FScopeLock Lock(&SharedState->ClientsMutex);
		if (SharedState->ClientSockets.Num() >= FMath::Max(1, MaxClients))
		{
			// Drop oldest client to keep fresh connection alive
			FSocket* Oldest = SharedState->ClientSockets[0];
			SharedState->ClientSockets.RemoveAt(0);
			if (Oldest)
			{
				Oldest->Close();
				if (ISocketSubsystem* SocketSub = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
				{
					SocketSub->DestroySocket(Oldest);
				}
			}
		}
		SharedState->ClientSockets.Add(NewClient);
		SharedState->ConnectedClientCount.Store(SharedState->ClientSockets.Num());
		UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: accepted TCP client %s (active=%d)"),
			*RemoteAddr->ToString(true), SharedState->ClientSockets.Num());
	}
}

double ATalonCameraStreamActor::GetCurrentFrameTimestampSec() const
{
	if (FlightBridge && FlightBridge->IsBridgeConnected())
	{
		return static_cast<double>(FlightBridge->GetLatestSimTimeSec());
	}
	return GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
}

void ATalonCameraStreamActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!SharedState.IsValid() || SharedState->bShuttingDown.Load())
	{
		return;
	}

	if (!bStreamEnabled)
	{
		if (SharedState->bRtpRunning.Load() && !SharedState->bEncodeBusy.Load())
		{
			SharedState->CloseRtpSession();
		}
		return;
	}

	if (bEnableTcpStream)
	{
		if (!ListenSocket)
		{
			OpenServerSocket();
		}
		AcceptPendingClients();
	}
	else if (ListenSocket)
	{
		SharedState->CloseAllClients();
		CloseServerSocket();
	}

	if (!bEnableRtpStream && SharedState->bRtpRunning.Load() && !SharedState->bEncodeBusy.Load())
	{
		SharedState->CloseRtpSession();
	}

	const bool bHasTcpClients = bEnableTcpStream && (SharedState->ConnectedClientCount.Load() > 0);
	const bool bRtpActive = bEnableRtpStream && !RtpTargetIp.TrimStartAndEnd().IsEmpty()
		&& SharedState->CanAttemptRtpNow(FPlatformTime::Seconds());

	if (!bHasTcpClients && !bRtpActive)
	{
		return;
	}

	if (!RenderTarget)
	{
		ResolveDependencies();
		if (!RenderTarget) return;
	}

	// Support live StreamWidth/StreamHeight changes in Details during PIE on RT_IMX477_Stream
	if (RenderTarget->GetName() == TEXT("RT_IMX477_Stream"))
	{
		const uint32 DesiredW = SanitizeEvenDimension(StreamWidth, 320, 4056, kDefaultImx477StreamWidth);
		const uint32 DesiredH = SanitizeEvenDimension(StreamHeight, 240, 3040, kDefaultImx477StreamHeight);
		if (RenderTarget->SizeX != static_cast<int32>(DesiredW) || RenderTarget->SizeY != static_cast<int32>(DesiredH))
		{
			UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: live resizing RT_IMX477_Stream from %dx%d to %ux%u"),
				RenderTarget->SizeX, RenderTarget->SizeY, DesiredW, DesiredH);
			RenderTarget->ResizeTarget(DesiredW, DesiredH);
		}
	}

	FTextureRenderTargetResource* RTResource = RenderTarget->GameThread_GetRenderTargetResource();
	if (!RTResource) return;

	const UWorld* World = GetWorld();
	const double NowWorld = World ? World->GetTimeSeconds() : 0.0;
	const float ClampedFps = FMath::Clamp(TargetFps, 1.0f, 60.0f);
	const double MinPeriod = 1.0 / static_cast<double>(ClampedFps);
	const bool bShouldEnqueue = (NowWorld - LastEnqueueWorldTime) >= MinPeriod;
	if (bShouldEnqueue)
	{
		// Advance by MinPeriod rather than snapping to NowWorld so 25 FPS stays accurate at 60 FPS
		if (LastEnqueueWorldTime < 0.0 || (NowWorld - LastEnqueueWorldTime) > (MinPeriod * 2.0))
		{
			LastEnqueueWorldTime = NowWorld;
		}
		else
		{
			LastEnqueueWorldTime += MinPeriod;
		}
		if (!SceneCapture)
		{
			ResolveDependencies();
		}
		if (SceneCapture && SceneCapture->TextureTarget == RenderTarget)
		{
			SceneCapture->CaptureScene();
		}
	}

	FRtpStreamConfig RtpCfg;
	RtpCfg.bEnabled = bEnableRtpStream && !RtpTargetIp.TrimStartAndEnd().IsEmpty();
	if (RtpCfg.bEnabled)
	{
		RtpCfg.TargetIp = RtpTargetIp.TrimStartAndEnd();
		RtpCfg.TargetPort = FMath::Clamp(RtpTargetPort, 1024, 65535);
		RtpCfg.Fps = FMath::RoundToInt(ClampedFps);
		RtpCfg.BitrateKbps = FMath::Clamp(RtpBitrateKbps, 500, 25000);
		RtpCfg.PayloadType = FMath::Clamp(RtpPayloadType, 96, 127);
		RtpCfg.PacketSizeBytes = FMath::Clamp(RtpPacketSizeBytes, 512, 1400);
		RtpCfg.EncoderPref = RtpEncoder;
		RtpCfg.ExtraTargets = ExtraRtpTargets;
		if (bAlsoStreamToLocalhost && RtpCfg.TargetIp != TEXT("127.0.0.1"))
		{
			RtpCfg.ExtraTargets.AddUnique(FString::Printf(TEXT("127.0.0.1:%d"), RtpCfg.TargetPort));
		}
		RtpCfg.ExplicitFfmpegPath = FfmpegExecutablePath;
		RtpCfg.bWriteSdpFile = bWriteSdpFile;
		if (bWriteSdpFile)
		{
			RtpCfg.SdpOutputPath = FPaths::ConvertRelativePathToFull(
				FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("talon_h264_rtp.sdp")));
		}
	}

	const bool bTcpEnabled = bEnableTcpStream;
	const double FrameTimestamp = GetCurrentFrameTimestampSec();
	const int32 Quality = FMath::Clamp(JpegQuality, 10, 100);
	// Apply linear->sRGB LUT ONLY if RenderTarget is linear (not sRGB and no TargetGamma applied by tonemapper)
	const bool bNeedsLinearToSrgb = !RenderTarget->SRGB && (RenderTarget->TargetGamma < 1.1f) && (RenderTarget->RenderTargetFormat == RTF_RGBA8);
	TSharedPtr<FStreamSharedState, ESPMode::ThreadSafe> State = SharedState;

	ENQUEUE_RENDER_COMMAND(TalonCameraReadbackStep)(
		[State, RTResource, bShouldEnqueue, FrameTimestamp, Quality, bNeedsLinearToSrgb, bTcpEnabled, RtpCfg = MoveTemp(RtpCfg)](FRHICommandListImmediate& RHICmdList) mutable
		{
			if (State->bShuttingDown.Load())
			{
				return;
			}

			// 1. Harvest ready readback slot if background encoder is idle
			FStreamSharedState::FReadbackSlot& ReadSlot = State->Slots[State->NextReadSlot];
			if (ReadSlot.bInFlight && ReadSlot.Readback.IsValid() && ReadSlot.Readback->IsReady() && !State->bEncodeBusy.Load())
			{
				int32 RowPitchPixels = 0;
				int32 BufferHeight = 0;
				void* MappedPtr = ReadSlot.Readback->Lock(RowPitchPixels, &BufferHeight);
				if (MappedPtr && ReadSlot.Width > 0 && ReadSlot.Height > 0 && RowPitchPixels >= ReadSlot.Width)
				{
					const int32 W = ReadSlot.Width;
					const int32 H = ReadSlot.Height;
					const EPixelFormat Fmt = ReadSlot.Format;
					const double Ts = ReadSlot.TimestampSec;

					TArray<uint8> PackedPixels;
					ERGBFormat RgbFormat = ERGBFormat::BGRA;
					bool bSupported = true;

					if (Fmt == PF_B8G8R8A8 || Fmt == PF_R8G8B8A8)
					{
						RgbFormat = (Fmt == PF_B8G8R8A8) ? ERGBFormat::BGRA : ERGBFormat::RGBA;
						PackedPixels.SetNumUninitialized(W * H * 4);
						const uint8* SrcBytes = static_cast<const uint8*>(MappedPtr);
						const int32 SrcStride = RowPitchPixels * 4;
						const int32 DstStride = W * 4;
						for (int32 y = 0; y < H; ++y)
						{
							FMemory::Memcpy(PackedPixels.GetData() + y * DstStride, SrcBytes + y * SrcStride, DstStride);
						}
					}
					else if (Fmt == PF_FloatRGBA)
					{
						RgbFormat = ERGBFormat::BGRA;
						PackedPixels.SetNumUninitialized(W * H * 4);
						const FFloat16Color* SrcF16 = static_cast<const FFloat16Color*>(MappedPtr);
						uint8* Dst = PackedPixels.GetData();
						for (int32 y = 0; y < H; ++y)
						{
							const FFloat16Color* Row = SrcF16 + y * RowPitchPixels;
							for (int32 x = 0; x < W; ++x)
							{
								const FColor C = FLinearColor(Row[x]).ToFColor(true);
								const int32 Idx = (y * W + x) * 4;
								Dst[Idx + 0] = C.B;
								Dst[Idx + 1] = C.G;
								Dst[Idx + 2] = C.R;
								Dst[Idx + 3] = 255;
							}
						}
					}
					else
					{
						bSupported = false;
					}

					ReadSlot.Readback->Unlock();
					ReadSlot.bInFlight = false;
					State->NextReadSlot = (State->NextReadSlot + 1) % kNumReadbackSlots;

					if (bSupported && PackedPixels.Num() == W * H * 4)
					{
						State->bEncodeBusy.Store(true);
						AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
							[State, Pixels = MoveTemp(PackedPixels), W, H, RgbFormat, Ts, Quality, bNeedsLinearToSrgb, bTcpEnabled, RtpCfg = MoveTemp(RtpCfg)]() mutable
							{
								if (!State->bShuttingDown.Load())
								{
									if (bNeedsLinearToSrgb)
									{
										const uint8* Lut = GetLinearToSrgbLut();
										uint8* Ptr = Pixels.GetData();
										const int32 Count = Pixels.Num();
										for (int32 i = 0; i < Count; i += 4)
										{
											Ptr[i + 0] = Lut[Ptr[i + 0]];
											Ptr[i + 1] = Lut[Ptr[i + 1]];
											Ptr[i + 2] = Lut[Ptr[i + 2]];
											Ptr[i + 3] = 255;
										}
									}

									// Primary output: low-latency H.264 RTP/UDP stream via FFmpeg
									if (RtpCfg.bEnabled)
									{
										State->SendFrameToRtp(Pixels.GetData(), Pixels.Num(), W, H, RgbFormat, RtpCfg);
									}

									// Optional legacy TCP JPEG output: only encode when a TCP client is actively connected
									if (bTcpEnabled && State->ConnectedClientCount.Load() > 0)
									{
										IImageWrapperModule* ImageWrapperModule = FModuleManager::GetModulePtr<IImageWrapperModule>(FName("ImageWrapper"));
										TSharedPtr<IImageWrapper> JpegWrapper = ImageWrapperModule ? ImageWrapperModule->CreateImageWrapper(EImageFormat::JPEG) : nullptr;
										if (JpegWrapper.IsValid() && JpegWrapper->SetRaw(Pixels.GetData(), Pixels.Num(), W, H, RgbFormat, 8))
										{
											const TArray64<uint8>& JpegBytes = JpegWrapper->GetCompressed(Quality);
											if (JpegBytes.Num() > 0 && JpegBytes.Num() <= INT32_MAX - 28)
											{
												const uint32 Seq = State->FrameSeq.IncrementExchange() + 1;
												const uint32 JpegSize = static_cast<uint32>(JpegBytes.Num());
												const int32 PacketLen = 28 + static_cast<int32>(JpegSize);

												TArray<uint8> Packet;
												Packet.SetNumUninitialized(PacketLen);
												uint8* Hdr = Packet.GetData();
												Hdr[0] = 'T'; Hdr[1] = 'J'; Hdr[2] = 'P'; Hdr[3] = 'G';
												WriteBE32(Hdr + 4, Seq);
												WriteBE64Double(Hdr + 8, Ts);
												WriteBE16(Hdr + 16, static_cast<uint16>(W));
												WriteBE16(Hdr + 18, static_cast<uint16>(H));
												WriteBE32(Hdr + 20, JpegSize);
												WriteBE32(Hdr + 24, 1u); // bit 0 = IMX477 distorted stream
												FMemory::Memcpy(Hdr + 28, JpegBytes.GetData(), JpegSize);

												State->LastJpegBytes.Store(static_cast<int32>(JpegSize));
												State->BroadcastPacket(Packet.GetData(), PacketLen);
											}
										}
									}
								}
								State->bEncodeBusy.Store(false);
							});
					}
				}
				else
				{
					if (MappedPtr)
					{
						ReadSlot.Readback->Unlock();
					}
					ReadSlot.bInFlight = false;
					State->NextReadSlot = (State->NextReadSlot + 1) % kNumReadbackSlots;
				}
			}

			// 2. Enqueue a fresh GPU copy if capture interval elapsed and write slot is free
			if (bShouldEnqueue)
			{
				FStreamSharedState::FReadbackSlot& WriteSlot = State->Slots[State->NextWriteSlot];
				if (!WriteSlot.bInFlight)
				{
					FRHITexture* SrcTex = RTResource->GetRenderTargetTexture();
					if (SrcTex)
					{
						if (!WriteSlot.Readback.IsValid())
						{
							const FName RbName = (State->NextWriteSlot == 0)
								? FName(TEXT("TalonIMX477Readback_0"))
								: FName(TEXT("TalonIMX477Readback_1"));
							WriteSlot.Readback = MakeUnique<FRHIGPUTextureReadback>(RbName);
						}
						const FIntVector TexSize = SrcTex->GetSizeXYZ();
						WriteSlot.Width = TexSize.X;
						WriteSlot.Height = TexSize.Y;
						WriteSlot.Format = SrcTex->GetFormat();
						WriteSlot.TimestampSec = FrameTimestamp;
						WriteSlot.Readback->EnqueueCopy(RHICmdList, SrcTex);
						WriteSlot.bInFlight = true;
						State->NextWriteSlot = (State->NextWriteSlot + 1) % kNumReadbackSlots;
					}
				}
			}
		});
}

int32 ATalonCameraStreamActor::GetConnectedClientCount() const
{
	return SharedState.IsValid() ? SharedState->ConnectedClientCount.Load() : 0;
}

int32 ATalonCameraStreamActor::GetFramesSentCount() const
{
	return SharedState.IsValid() ? static_cast<int32>(SharedState->FrameSeq.Load()) : 0;
}

int32 ATalonCameraStreamActor::GetLastJpegSizeBytes() const
{
	return SharedState.IsValid() ? SharedState->LastJpegBytes.Load() : 0;
}

bool ATalonCameraStreamActor::IsRtpStreamRunning() const
{
	return SharedState.IsValid() ? SharedState->bRtpRunning.Load() : false;
}

int32 ATalonCameraStreamActor::GetRtpFramesSentCount() const
{
	return SharedState.IsValid() ? static_cast<int32>(SharedState->RtpFrameSeq.Load()) : 0;
}

FString ATalonCameraStreamActor::GetActiveRtpEncoderName() const
{
	return SharedState.IsValid() ? SharedState->GetActiveEncoderNameCopy() : FString();
}

bool ATalonCameraStreamActor::SaveTestJpeg(const FString& FilePath)
{
	if (!RenderTarget)
	{
		ResolveDependencies();
	}
	if (!RenderTarget)
	{
		UE_LOG(LogTemp, Error, TEXT("TalonCameraStream::SaveTestJpeg: RenderTarget is null"));
		return false;
	}

	FTextureRenderTargetResource* RTResource = RenderTarget->GameThread_GetRenderTargetResource();
	if (!RTResource)
	{
		return false;
	}

	TArray<FColor> Pixels;
	FReadSurfaceDataFlags ReadFlags(RCM_UNorm);
	ReadFlags.SetLinearToGamma(!RenderTarget->SRGB && (RenderTarget->TargetGamma < 1.1f));
	if (!RTResource->ReadPixels(Pixels, ReadFlags))
	{
		UE_LOG(LogTemp, Error, TEXT("TalonCameraStream::SaveTestJpeg: ReadPixels failed"));
		return false;
	}

	const int32 W = RenderTarget->SizeX;
	const int32 H = RenderTarget->SizeY;
	if (Pixels.Num() != W * H)
	{
		return false;
	}

	IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	TSharedPtr<IImageWrapper> JpegWrapper = ImageWrapperModule.CreateImageWrapper(EImageFormat::JPEG);
	if (!JpegWrapper.IsValid() || !JpegWrapper->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), W, H, ERGBFormat::BGRA, 8))
	{
		return false;
	}

	const TArray64<uint8>& JpegBytes = JpegWrapper->GetCompressed(FMath::Clamp(JpegQuality, 10, 100));
	if (JpegBytes.Num() <= 0)
	{
		return false;
	}

	const bool bSaved = FFileHelper::SaveArrayToFile(TArrayView<const uint8>(JpegBytes.GetData(), static_cast<int32>(JpegBytes.Num())), *FilePath);
	UE_LOG(LogTemp, Log, TEXT("TalonCameraStream::SaveTestJpeg: %s (%d bytes, %dx%d, ok=%d)"),
		*FilePath, static_cast<int32>(JpegBytes.Num()), W, H, bSaved ? 1 : 0);
	return bSaved;
}
