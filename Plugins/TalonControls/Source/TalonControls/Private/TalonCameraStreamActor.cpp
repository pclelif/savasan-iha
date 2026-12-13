#include "TalonCameraStreamActor.h"
#include "TalonFlightBridgeActor.h"

#include "Async/Async.h"
#include "Common/TcpSocketBuilder.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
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
	constexpr uint32 kImx477StreamWidth = 1280;
	constexpr uint32 kImx477StreamHeight = 960;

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
	TAtomic<int32> ConnectedClientCount{ 0 };
	TAtomic<int32> LastJpegBytes{ 0 };

	// Render-thread-only readback ring buffer
	FReadbackSlot Slots[kNumReadbackSlots];
	int32 NextWriteSlot = 0;
	int32 NextReadSlot = 0;

	// Protected by ClientsMutex
	FCriticalSection ClientsMutex;
	TArray<FSocket*> ClientSockets;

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
	if (bStreamEnabled)
	{
		OpenServerSocket();
	}
}

void ATalonCameraStreamActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (SharedState.IsValid())
	{
		SharedState->bShuttingDown.Store(true);
		SharedState->CloseAllClients();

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

		// Wait briefly if a background JPEG encode task is finishing
		for (int32 Wait = 0; Wait < 100 && SharedState->bEncodeBusy.Load(); ++Wait)
		{
			FPlatformProcess::Sleep(0.005f);
		}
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
			if (USceneCaptureComponent2D* Cap = It->FindComponentByClass<USceneCaptureComponent2D>())
			{
				if (Cap->TextureTarget && (!RenderTarget || Cap->TextureTarget == RenderTarget))
				{
					SceneCapture = Cap;
					if (!RenderTarget)
					{
						RenderTarget = Cap->TextureTarget;
						UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: auto-bound RenderTarget '%s' (%dx%d) from actor '%s'"),
							*RenderTarget->GetName(), RenderTarget->SizeX, RenderTarget->SizeY, *It->GetName());
					}
					// Captures are driven at the stream rate below, avoiding redundant full scene renders.
					Cap->bCaptureEveryFrame = false;
					Cap->bCaptureOnMovement = false;
					break;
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

	// Keep the dedicated flight stream target at the higher sampling resolution even
	// when an older saved level still references its original 960x720 asset size.
	if (RenderTarget && RenderTarget->GetName() == TEXT("RT_IMX477_Stream") &&
		(RenderTarget->SizeX != static_cast<int32>(kImx477StreamWidth) || RenderTarget->SizeY != static_cast<int32>(kImx477StreamHeight)))
	{
		UE_LOG(LogTemp, Log, TEXT("TalonCameraStream: resizing RT_IMX477_Stream from %dx%d to %ux%u"),
			RenderTarget->SizeX, RenderTarget->SizeY, kImx477StreamWidth, kImx477StreamHeight);
		RenderTarget->ResizeTarget(kImx477StreamWidth, kImx477StreamHeight);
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

	if (!bStreamEnabled || !SharedState.IsValid() || SharedState->bShuttingDown.Load())
	{
		return;
	}

	if (!ListenSocket)
	{
		OpenServerSocket();
	}
	AcceptPendingClients();

	if (SharedState->ConnectedClientCount.Load() <= 0)
	{
		return;
	}

	if (!RenderTarget)
	{
		ResolveDependencies();
		if (!RenderTarget) return;
	}

	FTextureRenderTargetResource* RTResource = RenderTarget->GameThread_GetRenderTargetResource();
	if (!RTResource) return;

	const UWorld* World = GetWorld();
	const double NowWorld = World ? World->GetTimeSeconds() : 0.0;
	const double MinPeriod = 1.0 / static_cast<double>(FMath::Clamp(TargetFps, 1.0f, 60.0f));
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

	const double FrameTimestamp = GetCurrentFrameTimestampSec();
	const int32 Quality = FMath::Clamp(JpegQuality, 10, 100);
	// Apply linear->sRGB LUT ONLY if RenderTarget is linear (not sRGB and no TargetGamma applied by tonemapper)
	const bool bNeedsLinearToSrgb = !RenderTarget->SRGB && (RenderTarget->TargetGamma < 1.1f) && (RenderTarget->RenderTargetFormat == RTF_RGBA8);
	TSharedPtr<FStreamSharedState, ESPMode::ThreadSafe> State = SharedState;

	ENQUEUE_RENDER_COMMAND(TalonCameraReadbackStep)(
		[State, RTResource, bShouldEnqueue, FrameTimestamp, Quality, bNeedsLinearToSrgb](FRHICommandListImmediate& RHICmdList)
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
							[State, Pixels = MoveTemp(PackedPixels), W, H, RgbFormat, Ts, Quality, bNeedsLinearToSrgb]() mutable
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
