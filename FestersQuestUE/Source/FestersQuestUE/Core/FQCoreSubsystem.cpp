#include "Core/FQCoreSubsystem.h"
#include "FestersQuestUE.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/Texture2DResource.h"
#include "TextureResource.h"

#if PLATFORM_ANDROID && USE_ANDROID_JNI
#include "Android/AndroidPlatformFile.h"
#include "Android/AndroidJavaEnv.h"
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#endif

#if FQ_CORE_DYNAMIC_LOAD && !PLATFORM_WINDOWS
#include <dlfcn.h>
#endif

#if FQ_CORE_DYNAMIC_LOAD
struct FFqDynamicApi
{
	int      (*init_from_file)(const char*, int) = nullptr;
	int      (*init_from_memory)(const uint8_t*, size_t, int) = nullptr;
	void     (*reset)(void) = nullptr;
	void     (*shutdown)(void) = nullptr;
	void     (*step_frame)(const FqInputState*) = nullptr;
	void     (*get_snapshot)(FqFrameSnapshot*) = nullptr;
	size_t   (*pull_audio_pcm)(int16_t*, size_t) = nullptr;
	void     (*set_no_flicker)(int) = nullptr;
	int      (*get_no_flicker)(void) = nullptr;
	void     (*set_expanded_ultrawide_culling)(int) = nullptr;
	int      (*get_expanded_ultrawide_culling)(void) = nullptr;
	const uint8_t* (*get_chr_rom)(size_t*) = nullptr;
	uint32_t (*get_prg_hash)(void) = nullptr;
	double   (*get_frame_seconds)(void) = nullptr;
#if FQ_DEV_BUILD
	void     (*dev_set_noclip)(int) = nullptr;
	int      (*dev_get_noclip)(void) = nullptr;
	void     (*dev_set_god_mode)(int) = nullptr;
	int      (*dev_get_god_mode)(void) = nullptr;
#endif
	bool bLoaded = false;
};
static FFqDynamicApi GDynApi;
#define FQ_CALL(Name) (GDynApi.Name)
#define FQ_HAS(Name)  (GDynApi.Name != nullptr)
#else
#define FQ_CALL(Name) (fq_##Name)
#define FQ_HAS(Name)  (true)
#endif

#if PLATFORM_ANDROID && USE_ANDROID_JNI
static bool LoadAndroidApkAssetBytes(const char* AssetName, TArray<uint8>& OutBytes)
{
	JNIEnv* Env = AndroidJavaEnv::GetJavaEnv();
	if (!Env) return false;
	jobject JavaMgr = IAndroidPlatformFile::GetPlatformPhysical().GetAssetManager();
	if (!JavaMgr) return false;
	AAssetManager* Mgr = AAssetManager_fromJava(Env, JavaMgr);
	if (!Mgr) return false;
	AAsset* Asset = AAssetManager_open(Mgr, AssetName, AASSET_MODE_BUFFER);
	if (!Asset) return false;
	const off_t Len = AAsset_getLength(Asset);
	if (Len <= 0)
	{
		AAsset_close(Asset);
		return false;
	}
	OutBytes.SetNumUninitialized(static_cast<int32>(Len));
	const int ReadBytes = AAsset_read(Asset, OutBytes.GetData(), static_cast<size_t>(Len));
	AAsset_close(Asset);
	return ReadBytes == static_cast<int>(Len);
}
#endif

static FORCEINLINE bool ColorsClose(uint32 A, uint32 B)
{
	return A == B;
}

/**
 * Fast, clean edge-aware 2x pixel upscaler (ScaleFX / xBRZ style) for crisp retro art
 * without blurring diagonal edges or losing pixel-art contrast.
 */
static void Upscale2xEdgeAware(const uint32* Src, int32 W, int32 H, uint32* Dst, bool bxBRZWeighting)
{
	const int32 DstW = W * 2;
	for (int32 y = 0; y < H; ++y)
	{
		const int32 ym1 = FMath::Max(0, y - 1);
		const int32 yp1 = FMath::Min(H - 1, y + 1);
		for (int32 x = 0; x < W; ++x)
		{
			const int32 xm1 = FMath::Max(0, x - 1);
			const int32 xp1 = FMath::Min(W - 1, x + 1);

			const uint32 E = Src[y * W + x];
			const uint32 B = Src[ym1 * W + x];
			const uint32 D = Src[y * W + xm1];
			const uint32 F = Src[y * W + xp1];
			const uint32 Hc = Src[yp1 * W + x];

			uint32 E0 = E, E1 = E, E2 = E, E3 = E;

			if (!ColorsClose(B, Hc) && !ColorsClose(D, F))
			{
				const uint32 A = Src[ym1 * W + xm1];
				const uint32 C = Src[ym1 * W + xp1];
				const uint32 G = Src[yp1 * W + xm1];
				const uint32 I = Src[yp1 * W + xp1];

				const bool bDB = ColorsClose(D, B);
				const bool bBF = ColorsClose(B, F);
				const bool bDH = ColorsClose(D, Hc);
				const bool bHF = ColorsClose(Hc, F);

				if (bxBRZWeighting)
				{
					// xBRZ-style diagonal corner smoothing preserving crisp high-contrast lines
					if (bDB && (!ColorsClose(E, A) || !ColorsClose(D, G))) E0 = D;
					if (bBF && (!ColorsClose(E, C) || !ColorsClose(F, I))) E1 = F;
					if (bDH && (!ColorsClose(E, G) || !ColorsClose(D, A))) E2 = D;
					if (bHF && (!ColorsClose(E, I) || !ColorsClose(F, C))) E3 = F;
				}
				else
				{
					// ScaleFX / EPX smooth diagonal interpolation
					if (bDB) E0 = D;
					if (bBF) E1 = F;
					if (bDH) E2 = D;
					if (bHF) E3 = F;
				}
			}

			const int32 dy = y * 2;
			const int32 dx = x * 2;
			Dst[dy * DstW + dx]           = E0;
			Dst[dy * DstW + dx + 1]       = E1;
			Dst[(dy + 1) * DstW + dx]     = E2;
			Dst[(dy + 1) * DstW + dx + 1] = E3;
		}
	}
}

/**
 * Fast integer nearest-neighbor prescaler for Sharp-Bilinear rendering:
 * Prescales each crisp NES pixel to Scale x Scale identical texels so hardware TF_Bilinear
 * stays razor-sharp inside each pixel while eliminating 100% of non-integer scrolling shimmer!
 */
static void PrescaleIntegerNearest(const uint32* Src, int32 W, int32 H, int32 Scale, uint32* Dst)
{
	const int32 DstW = W * Scale;
	const size_t RowBytes = static_cast<size_t>(DstW) * sizeof(uint32);
	for (int32 y = 0; y < H; ++y)
	{
		const uint32* SrcRow = Src + y * W;
		uint32* DstRow0 = Dst + (y * Scale) * DstW;
		if (Scale == 4)
		{
			for (int32 x = 0; x < W; ++x)
			{
				const uint32 Px = SrcRow[x];
				uint32* Out = DstRow0 + (x << 2);
				Out[0] = Px; Out[1] = Px; Out[2] = Px; Out[3] = Px;
			}
		}
		else if (Scale == 3)
		{
			for (int32 x = 0; x < W; ++x)
			{
				const uint32 Px = SrcRow[x];
				uint32* Out = DstRow0 + x * 3;
				Out[0] = Px; Out[1] = Px; Out[2] = Px;
			}
		}
		else
		{
			for (int32 x = 0; x < W; ++x)
			{
				const uint32 Px = SrcRow[x];
				for (int32 k = 0; k < Scale; ++k) DstRow0[x * Scale + k] = Px;
			}
		}
		for (int32 sy = 1; sy < Scale; ++sy)
		{
			FMemory::Memcpy(DstRow0 + sy * DstW, DstRow0, RowBytes);
		}
	}
}

void UFQCoreSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LatestSnapshot = MakeUnique<FqFrameSnapshot>();
	FMemory::Memzero(LatestSnapshot.Get(), sizeof(FqFrameSnapshot));
#if PLATFORM_ANDROID || PLATFORM_IOS
	Settings.bShowTouchControls = true;
	Settings.HudScale = 1.25f;
#endif
	LoadSettingsFromIni();
	if (EnsureCoreLibraryLoaded())
	{
		LoadRomAutoOrPath(Settings.RomPath);
	}
}

bool UFQCoreSubsystem::EnsureCoreLibraryLoaded()
{
#if FQ_CORE_DYNAMIC_LOAD
	if (GDynApi.bLoaded)
	{
		return true;
	}

	void* Handle = nullptr;
#if !PLATFORM_WINDOWS
	Handle = dlopen("libFestersQuestCore.so", RTLD_NOW);
	if (!Handle)
	{
		const FString AltPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries/Linux/libFestersQuestCore.so"));
		Handle = dlopen(TCHAR_TO_UTF8(*AltPath), RTLD_NOW);
	}
	if (!Handle)
	{
		const char* Err = dlerror();
		CoreErrorMessage = FString::Printf(
			TEXT("Missing libFestersQuestCore.so — build this APK with FestersQuestSetup.exe (%s)"),
			Err ? UTF8_TO_TCHAR(Err) : TEXT("not found"));
		UE_LOG(LogFestersQuest, Error, TEXT("%s"), *CoreErrorMessage);
		return false;
	}
	auto LoadSym = [Handle](const char* Sym) -> void* { return dlsym(Handle, Sym); };
#else
	Handle = FPlatformProcess::GetDllHandle(TEXT("FestersQuestCore.dll"));
	if (!Handle)
	{
		CoreErrorMessage = TEXT("Missing FestersQuestCore.dll — run FestersQuestSetup.exe to compile it from your ROM.");
		UE_LOG(LogFestersQuest, Error, TEXT("%s"), *CoreErrorMessage);
		return false;
	}
	auto LoadSym = [Handle](const char* Sym) -> void* { return FPlatformProcess::GetDllExport(Handle, UTF8_TO_TCHAR(Sym)); };
#endif

	DynamicCoreHandle = Handle;
	GDynApi.init_from_file                 = reinterpret_cast<decltype(GDynApi.init_from_file)>(LoadSym("fq_init_from_file"));
	GDynApi.init_from_memory               = reinterpret_cast<decltype(GDynApi.init_from_memory)>(LoadSym("fq_init_from_memory"));
	GDynApi.reset                          = reinterpret_cast<decltype(GDynApi.reset)>(LoadSym("fq_reset"));
	GDynApi.shutdown                       = reinterpret_cast<decltype(GDynApi.shutdown)>(LoadSym("fq_shutdown"));
	GDynApi.step_frame                     = reinterpret_cast<decltype(GDynApi.step_frame)>(LoadSym("fq_step_frame"));
	GDynApi.get_snapshot                   = reinterpret_cast<decltype(GDynApi.get_snapshot)>(LoadSym("fq_get_snapshot"));
	GDynApi.pull_audio_pcm                 = reinterpret_cast<decltype(GDynApi.pull_audio_pcm)>(LoadSym("fq_pull_audio_pcm"));
	GDynApi.set_no_flicker                 = reinterpret_cast<decltype(GDynApi.set_no_flicker)>(LoadSym("fq_set_no_flicker"));
	GDynApi.get_no_flicker                 = reinterpret_cast<decltype(GDynApi.get_no_flicker)>(LoadSym("fq_get_no_flicker"));
	GDynApi.set_expanded_ultrawide_culling = reinterpret_cast<decltype(GDynApi.set_expanded_ultrawide_culling)>(LoadSym("fq_set_expanded_ultrawide_culling"));
	GDynApi.get_expanded_ultrawide_culling = reinterpret_cast<decltype(GDynApi.get_expanded_ultrawide_culling)>(LoadSym("fq_get_expanded_ultrawide_culling"));
	GDynApi.get_chr_rom                    = reinterpret_cast<decltype(GDynApi.get_chr_rom)>(LoadSym("fq_get_chr_rom"));
	GDynApi.get_prg_hash                   = reinterpret_cast<decltype(GDynApi.get_prg_hash)>(LoadSym("fq_get_prg_hash"));
	GDynApi.get_frame_seconds              = reinterpret_cast<decltype(GDynApi.get_frame_seconds)>(LoadSym("fq_get_frame_seconds"));
#if FQ_DEV_BUILD
	GDynApi.dev_set_noclip                 = reinterpret_cast<decltype(GDynApi.dev_set_noclip)>(LoadSym("fq_dev_set_noclip"));
	GDynApi.dev_get_noclip                 = reinterpret_cast<decltype(GDynApi.dev_get_noclip)>(LoadSym("fq_dev_get_noclip"));
	GDynApi.dev_set_god_mode               = reinterpret_cast<decltype(GDynApi.dev_set_god_mode)>(LoadSym("fq_dev_set_god_mode"));
	GDynApi.dev_get_god_mode               = reinterpret_cast<decltype(GDynApi.dev_get_god_mode)>(LoadSym("fq_dev_get_god_mode"));
#endif

	const bool bAllOk = GDynApi.init_from_file && GDynApi.init_from_memory && GDynApi.reset &&
		GDynApi.shutdown && GDynApi.step_frame && GDynApi.get_snapshot && GDynApi.pull_audio_pcm &&
		GDynApi.set_no_flicker && GDynApi.get_no_flicker && GDynApi.set_expanded_ultrawide_culling &&
		GDynApi.get_expanded_ultrawide_culling && GDynApi.get_chr_rom && GDynApi.get_prg_hash &&
		GDynApi.get_frame_seconds;

	if (!bAllOk)
	{
		CoreErrorMessage = TEXT("libFestersQuestCore.so is missing required ABI exports. Rebuild APK with FestersQuestSetup.exe.");
		UE_LOG(LogFestersQuest, Error, TEXT("%s"), *CoreErrorMessage);
		UnloadCoreLibrary();
		return false;
	}

	GDynApi.bLoaded = true;
	CoreErrorMessage.Empty();
	UE_LOG(LogFestersQuest, Log, TEXT("Dynamically loaded FestersQuestCore library."));
	return true;
#else
	return true;
#endif
}

void UFQCoreSubsystem::UnloadCoreLibrary()
{
#if FQ_CORE_DYNAMIC_LOAD
	if (DynamicCoreHandle)
	{
#if !PLATFORM_WINDOWS
		dlclose(DynamicCoreHandle);
#else
		FPlatformProcess::FreeDllHandle(DynamicCoreHandle);
#endif
		DynamicCoreHandle = nullptr;
	}
	GDynApi = FFqDynamicApi{};
#endif
}

FString UFQCoreSubsystem::ResolveSettingsPath() const
{
#if PLATFORM_ANDROID || PLATFORM_IOS
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("fq_settings.ini"));
#else
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../fq_settings.ini")));
#endif
}

void UFQCoreSubsystem::ParseSettingsLines(const TArray<FString>& Lines)
{
	for (const FString& RawLine : Lines)
	{
		const FString Line = RawLine.TrimStartAndEnd();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT(";")) || Line.StartsWith(TEXT("[")))
		{
			continue;
		}
		FString Key, Val;
		if (!Line.Split(TEXT("="), &Key, &Val)) continue;
		Key = Key.TrimStartAndEnd();
		Val = Val.TrimStartAndEnd();

		if (Key.Equals(TEXT("VisualMode"), ESearchCase::IgnoreCase))
		{
			Settings.VisualMode = (FCString::Atoi(*Val) == 1) ? EFQVisualMode::Classic2D : EFQVisualMode::OctopathHD2D;
		}
		else if (Key.Equals(TEXT("CameraTiltDegrees"), ESearchCase::IgnoreCase))
		{
			Settings.CameraTiltDegrees = FMath::Clamp(FCString::Atof(*Val), 0.0f, 35.0f);
		}
		else if (Key.Equals(TEXT("FilterPreset"), ESearchCase::IgnoreCase))
		{
			Settings.FilterPreset = static_cast<EFQFilterPreset>(FMath::Clamp(FCString::Atoi(*Val), 0, 5));
		}
		else if (Key.Equals(TEXT("AspectMode"), ESearchCase::IgnoreCase))
		{
			Settings.AspectMode = static_cast<EFQAspectMode>(FMath::Clamp(FCString::Atoi(*Val), 0, 4));
		}
		else if (Key.Equals(TEXT("HudScale"), ESearchCase::IgnoreCase))
		{
			Settings.HudScale = FMath::Clamp(FCString::Atof(*Val), 0.5f, 3.0f);
		}
		else if (Key.Equals(TEXT("FixSpriteFlicker"), ESearchCase::IgnoreCase))
		{
			Settings.bFixSpriteFlicker = (FCString::Atoi(*Val) != 0);
		}
		else if (Key.Equals(TEXT("ExpandedUltrawideCulling"), ESearchCase::IgnoreCase))
		{
			Settings.bExpandedUltrawideCulling = (FCString::Atoi(*Val) != 0);
		}
		else if (Key.Equals(TEXT("TurboRate"), ESearchCase::IgnoreCase))
		{
			Settings.TurboRate = static_cast<EFQTurboRate>(FMath::Clamp(FCString::Atoi(*Val), 0, 4));
		}
		else if (Key.Equals(TEXT("TurboToggleB"), ESearchCase::IgnoreCase))
		{
			Settings.bTurboToggleB = (FCString::Atoi(*Val) != 0);
		}
		else if (Key.Equals(TEXT("SuppressTurboInMenu"), ESearchCase::IgnoreCase))
		{
			Settings.bSuppressTurboInMenu = (FCString::Atoi(*Val) != 0);
		}
		else if (Key.Equals(TEXT("EnableSteamControllerGyro"), ESearchCase::IgnoreCase))
		{
			Settings.bEnableSteamControllerGyro = (FCString::Atoi(*Val) != 0);
		}
		else if (Key.Equals(TEXT("EnableHDHaptics"), ESearchCase::IgnoreCase))
		{
			Settings.bEnableHDHaptics = (FCString::Atoi(*Val) != 0);
		}
		else if (Key.Equals(TEXT("ShowTouchControls"), ESearchCase::IgnoreCase))
		{
			Settings.bShowTouchControls = (FCString::Atoi(*Val) != 0);
		}
	}
}

void UFQCoreSubsystem::LoadSettingsFromIni()
{
	const FString IniPath = ResolveSettingsPath();
	TArray<FString> Lines;
	if (FPaths::FileExists(IniPath) && FFileHelper::LoadFileToStringArray(Lines, *IniPath))
	{
		ParseSettingsLines(Lines);
		UE_LOG(LogFestersQuest, Log, TEXT("Loaded settings from %s (Mode=%d Tilt=%.1f Filter=%d Aspect=%d Touch=%d)"),
			*IniPath, static_cast<int32>(Settings.VisualMode), Settings.CameraTiltDegrees,
			static_cast<int32>(Settings.FilterPreset), static_cast<int32>(Settings.AspectMode),
			Settings.bShowTouchControls ? 1 : 0);
		return;
	}

#if PLATFORM_ANDROID && USE_ANDROID_JNI
	// Fallback on first launch to pre-configured settings bundled by FestersQuestSetup.exe inside APK assets
	TArray<uint8> AssetBytes;
	if (LoadAndroidApkAssetBytes("fq_settings.ini", AssetBytes))
	{
		AssetBytes.Add(0);
		const FString IniText = UTF8_TO_TCHAR(reinterpret_cast<const char*>(AssetBytes.GetData()));
		IniText.ParseIntoArrayLines(Lines);
		ParseSettingsLines(Lines);
		UE_LOG(LogFestersQuest, Log, TEXT("Loaded bundled Android APK settings (Mode=%d Tilt=%.1f Touch=%d)"),
			static_cast<int32>(Settings.VisualMode), Settings.CameraTiltDegrees,
			Settings.bShowTouchControls ? 1 : 0);
	}
#endif
}

void UFQCoreSubsystem::SaveSettingsToIni() const
{
	const FString IniPath = ResolveSettingsPath();
	const FString Content = FString::Printf(
		TEXT("[FestersQuest]\r\n")
		TEXT("VisualMode=%d\r\n")
		TEXT("CameraTiltDegrees=%.1f\r\n")
		TEXT("FilterPreset=%d\r\n")
		TEXT("AspectMode=%d\r\n")
		TEXT("HudScale=%.2f\r\n")
		TEXT("FixSpriteFlicker=%d\r\n")
		TEXT("ExpandedUltrawideCulling=%d\r\n")
		TEXT("TurboRate=%d\r\n")
		TEXT("TurboToggleB=%d\r\n")
		TEXT("SuppressTurboInMenu=%d\r\n")
		TEXT("EnableSteamControllerGyro=%d\r\n")
		TEXT("EnableHDHaptics=%d\r\n")
		TEXT("ShowTouchControls=%d\r\n"),
		static_cast<int32>(Settings.VisualMode),
		Settings.CameraTiltDegrees,
		static_cast<int32>(Settings.FilterPreset),
		static_cast<int32>(Settings.AspectMode),
		FMath::Clamp(Settings.HudScale, 0.5f, 3.0f),
		Settings.bFixSpriteFlicker ? 1 : 0,
		Settings.bExpandedUltrawideCulling ? 1 : 0,
		static_cast<int32>(Settings.TurboRate),
		Settings.bTurboToggleB ? 1 : 0,
		Settings.bSuppressTurboInMenu ? 1 : 0,
		Settings.bEnableSteamControllerGyro ? 1 : 0,
		Settings.bEnableHDHaptics ? 1 : 0,
		Settings.bShowTouchControls ? 1 : 0);

	FFileHelper::SaveStringToFile(Content, *IniPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void UFQCoreSubsystem::Deinitialize()
{
	if (bRomLoaded)
	{
		FQ_CALL(shutdown)();
		bRomLoaded = false;
	}
	UnloadCoreLibrary();
	Super::Deinitialize();
}

FString UFQCoreSubsystem::ResolveRomPath(const FString& ExplicitRomPath) const
{
	if (!ExplicitRomPath.IsEmpty() && FPaths::FileExists(ExplicitRomPath))
	{
		return ExplicitRomPath;
	}

	const TArray<FString> Candidates = {
		FPaths::Combine(FPaths::ProjectDir(), TEXT("../Fester's Quest (USA).nes")),
		FPaths::Combine(FPaths::ProjectDir(), TEXT("Fester's Quest (USA).nes")),
		FPaths::Combine(FPaths::LaunchDir(), TEXT("Fester's Quest (USA).nes")),
		FPaths::Combine(FPaths::ProjectDir(), TEXT("../FestersQuest.nes")),
		FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Fester's Quest (USA).nes")),
		FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("festers_quest.nes")),
		FPaths::Combine(FPaths::ProjectPersistentDownloadDir(), TEXT("Fester's Quest (USA).nes")),
		FPaths::Combine(FPaths::ProjectPersistentDownloadDir(), TEXT("festers_quest.nes"))
	};

	for (const FString& Cand : Candidates)
	{
		const FString Full = FPaths::ConvertRelativePathToFull(Cand);
		if (FPaths::FileExists(Full))
		{
			return Full;
		}
	}
	return FString();
}

bool UFQCoreSubsystem::LoadRomAutoOrPath(const FString& ExplicitRomPath)
{
	if (!EnsureCoreLibraryLoaded())
	{
		return false;
	}

	bool bInitOk = false;
	FString SourceLabel;

	const FString FoundPath = ResolveRomPath(ExplicitRomPath);
	if (!FoundPath.IsEmpty())
	{
		FTCHARToUTF8 Utf8Path(*FoundPath);
		if (FQ_CALL(init_from_file)(Utf8Path.Get(), 48000))
		{
			bInitOk = true;
			SourceLabel = FoundPath;
		}
		else
		{
			UE_LOG(LogFestersQuest, Error, TEXT("fq_init_from_file failed for %s"), *FoundPath);
		}
	}

#if PLATFORM_ANDROID && USE_ANDROID_JNI
	if (!bInitOk)
	{
		TArray<uint8> RomBytes;
		const char* AssetNames[] = { "festers_quest.nes", "Fester's Quest (USA).nes" };
		for (const char* AssetName : AssetNames)
		{
			if (LoadAndroidApkAssetBytes(AssetName, RomBytes) && RomBytes.Num() > 16)
			{
				if (FQ_CALL(init_from_memory)(RomBytes.GetData(), static_cast<size_t>(RomBytes.Num()), 48000))
				{
					bInitOk = true;
					SourceLabel = FString::Printf(TEXT("apk://assets/%s"), UTF8_TO_TCHAR(AssetName));
					break;
				}
			}
		}
	}
#endif

	if (!bInitOk)
	{
		CoreErrorMessage = TEXT("No Fester's Quest (USA).nes ROM found. Build the game with FestersQuestSetup.exe.");
		UE_LOG(LogFestersQuest, Warning, TEXT("%s"), *CoreErrorMessage);
		return false;
	}

	bRomLoaded = true;
	LoadedRomPath = SourceLabel;
	CoreErrorMessage.Empty();
	TargetFrameSec = FQ_CALL(get_frame_seconds)();
	if (TargetFrameSec <= 0.005 || TargetFrameSec >= 0.1)
	{
		TargetFrameSec = 1.0 / 60.0988138974405;
	}

	FQ_CALL(set_no_flicker)(Settings.bFixSpriteFlicker ? 1 : 0);
	FQ_CALL(set_expanded_ultrawide_culling)(Settings.bExpandedUltrawideCulling ? 1 : 0);

	AccumulatorSec = 0.0;
	bAtlasDirty = true;
	AudioReadIdx.store(0, std::memory_order_relaxed);
	AudioWriteIdx.store(0, std::memory_order_relaxed);

	// Step 1 initial frame so snapshot and textures are valid immediately
	FqInputState EmptyIn{};
	FQ_CALL(step_frame)(&EmptyIn);
	FQ_CALL(get_snapshot)(LatestSnapshot.Get());
	bSnapshotValid = true;

	EnsureTextures();
	RebuildClassic2DTexture();
	RebuildFaithful2DWideTexture();
	RebuildLiveChrAtlasTexture();
	RebuildVanillaHudTexture();

	UE_LOG(LogFestersQuest, Log, TEXT("Loaded Fester's Quest ROM: %s (PRG hash 0x%08X, NoFlicker=%d)"),
		*LoadedRomPath, FQ_CALL(get_prg_hash)(), FQ_CALL(get_no_flicker)());
	return true;
}

void UFQCoreSubsystem::HardReset()
{
	if (!bRomLoaded) return;
	FQ_CALL(reset)();
	AccumulatorSec = 0.0;
	bAtlasDirty = true;
	AudioReadIdx.store(0, std::memory_order_relaxed);
	AudioWriteIdx.store(0, std::memory_order_relaxed);

	FqInputState EmptyIn{};
	FQ_CALL(step_frame)(&EmptyIn);
	FQ_CALL(get_snapshot)(LatestSnapshot.Get());
	bSnapshotValid = true;
	RebuildClassic2DTexture();
	RebuildFaithful2DWideTexture();
	RebuildLiveChrAtlasTexture();
	RebuildVanillaHudTexture();
}

void UFQCoreSubsystem::ApplySettings(const FFQSettings& NewSettings)
{
	const bool bFilterChanged = (NewSettings.FilterPreset != Settings.FilterPreset);
	const bool bPrevFaithfulWide =
		((Settings.VisualMode == EFQVisualMode::Classic2D) || (Settings.CameraTiltDegrees <= 0.05f)) &&
		(Settings.AspectMode != EFQAspectMode::Classic4x3);
	Settings = NewSettings;
	Settings.CameraTiltDegrees = FMath::Clamp(Settings.CameraTiltDegrees, 0.0f, 35.0f);

	const bool bNowFaithfulWide =
		((Settings.VisualMode == EFQVisualMode::Classic2D) || (Settings.CameraTiltDegrees <= 0.05f)) &&
		(Settings.AspectMode != EFQAspectMode::Classic4x3);

	if (bRomLoaded)
	{
		FQ_CALL(set_no_flicker)(Settings.bFixSpriteFlicker ? 1 : 0);
		FQ_CALL(set_expanded_ultrawide_culling)(Settings.bExpandedUltrawideCulling ? 1 : 0);
		if (bFilterChanged)
		{
			bAtlasDirty = true;
			EnsureTextures();
			RebuildClassic2DTexture();
			RebuildFaithful2DWideTexture();
			RebuildLiveChrAtlasTexture();
		}
		else if (bNowFaithfulWide && !bPrevFaithfulWide)
		{
			EnsureTextures();
			RebuildFaithful2DWideTexture();
		}
	}

	SaveSettingsToIni();
}

uint8 UFQCoreSubsystem::TurboRateToHz(EFQTurboRate Rate)
{
	switch (Rate)
	{
	case EFQTurboRate::Hz10: return 10;
	case EFQTurboRate::Hz15: return 15;
	case EFQTurboRate::Hz20: return 20;
	case EFQTurboRate::Hz30: return 30;
	default:                 return 0;
	}
}

#if FQ_DEV_BUILD
void UFQCoreSubsystem::SetDevNoclip(bool bEnabled)
{
	if (bRomLoaded && FQ_HAS(dev_set_noclip))
	{
		FQ_CALL(dev_set_noclip)(bEnabled ? 1 : 0);
	}
}

bool UFQCoreSubsystem::IsDevNoclipEnabled() const
{
	return bRomLoaded && FQ_HAS(dev_get_noclip) && (FQ_CALL(dev_get_noclip)() != 0);
}

void UFQCoreSubsystem::SetDevGodMode(bool bEnabled)
{
	if (bRomLoaded && FQ_HAS(dev_set_god_mode))
	{
		FQ_CALL(dev_set_god_mode)(bEnabled ? 1 : 0);
	}
}

bool UFQCoreSubsystem::IsDevGodModeEnabled() const
{
	return bRomLoaded && FQ_HAS(dev_get_god_mode) && (FQ_CALL(dev_get_god_mode)() != 0);
}
#endif

int32 UFQCoreSubsystem::TickSimulation(float DeltaSeconds, uint8 RawButtons, uint8 TurboHoldMask, bool bPausedOverlay)
{
	if (!bRomLoaded || bPausedOverlay)
	{
		return 0;
	}

	// Clamp large hitches so we never spiral of death
	const double ClampedDt = FMath::Clamp(static_cast<double>(DeltaSeconds), 0.0, 0.05);
	AccumulatorSec += ClampedDt;

	FqInputState In{};
	In.buttons = RawButtons;
	const uint8 Hz = TurboRateToHz(Settings.TurboRate);
	if (Hz > 0)
	{
		uint8 EffectiveTurbo = TurboHoldMask;
		if (Settings.bTurboToggleB && (RawButtons & FQ_BTN_B))
		{
			EffectiveTurbo |= FQ_BTN_B;
		}
		In.turbo_mask = EffectiveTurbo;
		In.turbo_hz = Hz;
		In.suppress_turbo_in_menu = Settings.bSuppressTurboInMenu ? 1 : 0;
	}

	int32 Steps = 0;
	int16 AudioTemp[2048];
	while (AccumulatorSec >= TargetFrameSec && Steps < 3)
	{
		AccumulatorSec -= TargetFrameSec;
		FQ_CALL(step_frame)(&In);
		++Steps;

		const size_t GotAudio = FQ_CALL(pull_audio_pcm)(AudioTemp, UE_ARRAY_COUNT(AudioTemp));
		if (GotAudio > 0)
		{
			PushAudioSamples(AudioTemp, static_cast<int32>(GotAudio));
		}
	}

	if (Steps > 0)
	{
		FQ_CALL(get_snapshot)(LatestSnapshot.Get());
		bSnapshotValid = true;
		EnsureTextures();
		RebuildClassic2DTexture();
		const bool bInFaithfulWide =
			((Settings.VisualMode == EFQVisualMode::Classic2D) || (Settings.CameraTiltDegrees <= 0.05f)) &&
			(Settings.AspectMode != EFQAspectMode::Classic4x3) &&
			(LatestSnapshot->game.mode == FQ_MODE_OVERWORLD || LatestSnapshot->game.mode == FQ_MODE_SEWER);
		if (bInFaithfulWide)
		{
			RebuildFaithful2DWideTexture();
		}
		RebuildLiveChrAtlasTexture();
		RebuildVanillaHudTexture();
	}

	return Steps;
}

void UFQCoreSubsystem::EnsureTextures()
{
	const bool bUse2xUpscaler = (Settings.FilterPreset == EFQFilterPreset::ScaleFXSmooth ||
	                             Settings.FilterPreset == EFQFilterPreset::xBRZStyle);
	// CrispPixel / CRT modes use Sharp-Bilinear integer prescaling (4x for 4:3, 3x for Wide) + TF_Bilinear:
	// razor-sharp pixel interiors with ZERO non-integer scrolling shimmer or pixel-width crawl!
	const int32 DesiredClassicW = bUse2xUpscaler ? (FQ_SCREEN_W * 2) : (FQ_SCREEN_W * 4);
	const int32 DesiredClassicH = bUse2xUpscaler ? (FQ_SCREEN_H * 2) : (FQ_SCREEN_H * 4);

	if (!Classic2DTexture || ClassicTexW != DesiredClassicW || ClassicTexH != DesiredClassicH)
	{
		ClassicTexW = DesiredClassicW;
		ClassicTexH = DesiredClassicH;
		Classic2DTexture = UTexture2D::CreateTransient(ClassicTexW, ClassicTexH, PF_B8G8R8A8);
		Classic2DTexture->Filter = TF_Bilinear;
		Classic2DTexture->SRGB = true;
		Classic2DTexture->NeverStream = true;
		Classic2DTexture->AddressX = TA_Clamp;
		Classic2DTexture->AddressY = TA_Clamp;
		Classic2DTexture->UpdateResource();
		ClassicScratch.SetNumZeroed(ClassicTexW * ClassicTexH);
	}

	const int32 DesiredWideW = bUse2xUpscaler ? (FaithfulWideW * 2) : (FaithfulWideW * 3);
	const int32 DesiredWideH = bUse2xUpscaler ? (FaithfulWideH * 2) : (FaithfulWideH * 3);

	if (!Faithful2DWideTexture || FaithfulWideTexW != DesiredWideW || FaithfulWideTexH != DesiredWideH)
	{
		FaithfulWideTexW = DesiredWideW;
		FaithfulWideTexH = DesiredWideH;
		Faithful2DWideTexture = UTexture2D::CreateTransient(FaithfulWideTexW, FaithfulWideTexH, PF_B8G8R8A8);
		Faithful2DWideTexture->Filter = TF_Bilinear;
		Faithful2DWideTexture->SRGB = true;
		Faithful2DWideTexture->NeverStream = true;
		Faithful2DWideTexture->AddressX = TA_Clamp;
		Faithful2DWideTexture->AddressY = TA_Clamp;
		Faithful2DWideTexture->UpdateResource();
		FaithfulWideScratchBase.SetNumZeroed(FaithfulWideW * FaithfulWideH);
		FaithfulWideBgOpaque.SetNumZeroed(FaithfulWideW * FaithfulWideH);
		FaithfulWideScratch2x.SetNumZeroed(DesiredWideW * DesiredWideH);
	}

	// Padded 16x16 tile cells (8x8 tile + 4px extruded edge gutter on every side) inside 2048x512:
	// Every UV boundary (k/2048, m/512) is bit-exact in 16-bit half-float UVs, eliminating tile seams at ALL tilt angles!
	const int32 BaseAtlasW = 2048;
	const int32 BaseAtlasH = 512;
	const int32 DesiredAtlasW = bUse2xUpscaler ? (BaseAtlasW * 2) : BaseAtlasW;
	const int32 DesiredAtlasH = bUse2xUpscaler ? (BaseAtlasH * 2) : BaseAtlasH;

	if (!LiveChrAtlasTexture || AtlasTexW != DesiredAtlasW || AtlasTexH != DesiredAtlasH)
	{
		AtlasTexW = DesiredAtlasW;
		AtlasTexH = DesiredAtlasH;
		LiveChrAtlasTexture = UTexture2D::CreateTransient(AtlasTexW, AtlasTexH, PF_B8G8R8A8);
		LiveChrAtlasTexture->Filter = bUse2xUpscaler ? TF_Bilinear : TF_Nearest;
		LiveChrAtlasTexture->SRGB = true;
		LiveChrAtlasTexture->NeverStream = true;
		LiveChrAtlasTexture->AddressX = TA_Clamp;
		LiveChrAtlasTexture->AddressY = TA_Clamp;
		LiveChrAtlasTexture->UpdateResource();
		AtlasScratchBase.SetNumZeroed(BaseAtlasW * BaseAtlasH);
		if (bUse2xUpscaler)
		{
			AtlasScratch2x.SetNumZeroed(DesiredAtlasW * DesiredAtlasH);
		}
		bAtlasDirty = true;
	}

	if (!VanillaHudTexture)
	{
		VanillaHudTexture = UTexture2D::CreateTransient(128, 16, PF_B8G8R8A8);
		VanillaHudTexture->Filter = TF_Nearest;
		VanillaHudTexture->SRGB = true;
		VanillaHudTexture->NeverStream = true;
		VanillaHudTexture->AddressX = TA_Clamp;
		VanillaHudTexture->AddressY = TA_Clamp;
		VanillaHudTexture->UpdateResource();
		VanillaHudScratch.SetNumZeroed(128 * 16);
	}

	if (!MaskedFoliageAtlasTexture)
	{
		// Padded 16x16 foliage cells (32x16 tiles = 512x256) with 4px extruded alpha-aware gutter
		MaskedFoliageAtlasTexture = UTexture2D::CreateTransient(512, 256, PF_B8G8R8A8);
		MaskedFoliageAtlasTexture->Filter = TF_Nearest;
		MaskedFoliageAtlasTexture->SRGB = true;
		MaskedFoliageAtlasTexture->NeverStream = true;
		MaskedFoliageAtlasTexture->AddressX = TA_Clamp;
		MaskedFoliageAtlasTexture->AddressY = TA_Clamp;
		MaskedFoliageAtlasTexture->UpdateResource();
		FoliageScratch.SetNumZeroed(512 * 256);
	}
}

static void UploadTextureBGRA(UTexture2D* Tex, int32 W, int32 H, const uint32* Pixels)
{
	if (!Tex || !Tex->GetResource() || !Pixels) return;
	const size_t ByteSize = static_cast<size_t>(W) * H * sizeof(uint32);
	uint8* CopyBuf = static_cast<uint8*>(FMemory::Malloc(ByteSize));
	FMemory::Memcpy(CopyBuf, Pixels, ByteSize);
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
	Tex->UpdateTextureRegions(
		0, 1, Region, static_cast<uint32>(W * sizeof(uint32)), sizeof(uint32), CopyBuf,
		[](uint8* SrcData, const FUpdateTextureRegion2D* Regions)
		{
			FMemory::Free(SrcData);
			delete Regions;
		});
}

void UFQCoreSubsystem::RebuildClassic2DTexture()
{
	if (!Classic2DTexture || !bSnapshotValid) return;

	const bool bUse2xUpscaler = (Settings.FilterPreset == EFQFilterPreset::ScaleFXSmooth ||
	                             Settings.FilterPreset == EFQFilterPreset::xBRZStyle);
	const bool bxBRZ = (Settings.FilterPreset == EFQFilterPreset::xBRZStyle);

	if (bUse2xUpscaler)
	{
		Upscale2xEdgeAware(LatestSnapshot->frame_argb, FQ_SCREEN_W, FQ_SCREEN_H, ClassicScratch.GetData(), bxBRZ);
	}
	else
	{
		PrescaleIntegerNearest(LatestSnapshot->frame_argb, FQ_SCREEN_W, FQ_SCREEN_H, 4, ClassicScratch.GetData());
	}

	UploadTextureBGRA(Classic2DTexture, ClassicTexW, ClassicTexH, ClassicScratch.GetData());
}

void UFQCoreSubsystem::RebuildFaithful2DWideTexture()
{
	if (!Faithful2DWideTexture || !bSnapshotValid) return;

	size_t ChrSize = 0;
	const uint8* ChrRom = FQ_CALL(get_chr_rom)(&ChrSize);
	if (!ChrRom || ChrSize < 8192) return;

	constexpr int32 WideW = FaithfulWideW;
	constexpr int32 WideH = FaithfulWideH;
	uint32* BaseDst = FaithfulWideScratchBase.GetData();
	uint8* BgOpaque = FaithfulWideBgOpaque.GetData();

	const uint32 UniversalBg = LatestSnapshot->palette_argb[0] | 0xFF000000u;
	uint32 BgPal[4][4];
	for (int32 p = 0; p < 4; ++p)
	{
		BgPal[p][0] = UniversalBg;
		BgPal[p][1] = LatestSnapshot->palette_argb[p * 4 + 1] | 0xFF000000u;
		BgPal[p][2] = LatestSnapshot->palette_argb[p * 4 + 2] | 0xFF000000u;
		BgPal[p][3] = LatestSnapshot->palette_argb[p * 4 + 3] | 0xFF000000u;
	}

	for (int32 i = 0; i < WideW * WideH; ++i)
	{
		BaseDst[i] = UniversalBg;
		BgOpaque[i] = 0;
	}

	// Pass 1: Pixel-exact extended background tiles (zero 3D effects, zero tile seams, full authentic NES palette!)
	const int32 BgOffset = (LatestSnapshot->bg_table != 0) ? 256 : 0;
	const uint32 BgChrBase = LatestSnapshot->chr_bank_offsets[LatestSnapshot->bg_table ? 4 : 0];
	const bool bOverworldDualChr = (BgChrBase == 0x00000u || BgChrBase == 0x01000u);
	const int32 FineX = LatestSnapshot->fine_scroll_x;
	const int32 FineY = LatestSnapshot->fine_scroll_y;
	const int32 MinGy = FMath::Max(0, FQ_EXT_PAD_TOP);
	const int32 MaxGy = FMath::Min(FQ_EXT_GRID_H - 1, FQ_EXT_PAD_TOP + 31);

	for (int32 gy = MinGy; gy <= MaxGy; ++gy)
	{
		const int32 TileY0 = (gy - FQ_EXT_PAD_TOP) * 8 - FineY;
		if (TileY0 >= WideH || TileY0 + 8 <= 0) continue;

		for (int32 gx = 0; gx < FQ_EXT_GRID_W; ++gx)
		{
			const int32 DstX0 = (gx - FQ_EXT_PAD_LEFT) * 8 - FineX + FaithfulWidePadLeftPx;
			if (DstX0 >= WideW || DstX0 + 8 <= 0) continue;

			const FqTileCell& Cell = LatestSnapshot->ext_tiles[gy * FQ_EXT_GRID_W + gx];
			if (Cell.valid == 0) continue;

			uint32 ByteOff = 0;
			if (bOverworldDualChr)
			{
				// Simultaneously supports Overworld CHR Bank 0 (abs 0..255) and CHR Bank 1 (abs 256..511) across ultrawide!
				ByteOff = (static_cast<uint32>(Cell.abs_chr_tile & 511) * 16u) % static_cast<uint32>(ChrSize);
			}
			else
			{
				const int32 Tile = (BgOffset + Cell.raw_tile) & 511;
				const int32 BankSlot = (Tile >> 6) & 7;
				ByteOff = (LatestSnapshot->chr_bank_offsets[BankSlot] + ((Tile & 63) * 16)) % static_cast<uint32>(ChrSize);
			}
			const uint8* TilePtr = ChrRom + ByteOff;
			const uint32* Pal = BgPal[Cell.palette_idx & 3];

			const int32 RStart = FMath::Max(0, -TileY0);
			const int32 REnd   = FMath::Min(8, WideH - TileY0);
			const int32 CStart = FMath::Max(0, -DstX0);
			const int32 CEnd   = FMath::Min(8, WideW - DstX0);

			for (int32 r = RStart; r < REnd; ++r)
			{
				const uint8 Lo = TilePtr[r];
				const uint8 Hi = TilePtr[r + 8];
				const int32 RowOff = (TileY0 + r) * WideW + DstX0;
				uint32* RowDst = BaseDst + RowOff;
				uint8* RowOpq  = BgOpaque + RowOff;
				for (int32 c = CStart; c < CEnd; ++c)
				{
					const int32 Bit = 7 - c;
					const uint32 Pix = ((Lo >> Bit) & 1u) | (((Hi >> Bit) & 1u) << 1);
					RowDst[c] = Pal[Pix];
					RowOpq[c] = (Pix != 0) ? 1 : 0;
				}
			}
		}
	}

	// Pass 2: All 64 OAM sprites (back-to-front OAM priority, authentic behind_bg handling, zero 8-sprite flicker!)
	// Note: top-left HEALTH HUD sprites (is_hud) are skipped here because the ultrawide Slate VanillaHudBrush anchors them cleanly at screen left.
	for (int32 i = 63; i >= 0; --i)
	{
		const FqSpriteInfo& Sp = LatestSnapshot->sprites[i];
		if (!Sp.active || Sp.is_hud) continue;

		const int32 PalBase = 16 + (Sp.palette_idx & 3) * 4;
		uint32 PalColors[4];
		PalColors[0] = 0x00000000u;
		PalColors[1] = LatestSnapshot->palette_argb[PalBase + 1] | 0xFF000000u;
		PalColors[2] = LatestSnapshot->palette_argb[PalBase + 2] | 0xFF000000u;
		PalColors[3] = LatestSnapshot->palette_argb[PalBase + 3] | 0xFF000000u;

		const int32 DstX0 = static_cast<int32>(Sp.x) + FaithfulWidePadLeftPx;
		const int32 DstY0 = static_cast<int32>(Sp.y);

		auto BlitSprite8x8 = [&](uint16 PpuTile, int32 OffsetY)
		{
			const int32 Tile = PpuTile & 511;
			const int32 BankSlot = (Tile >> 6) & 7;
			const uint32 ByteOff = (LatestSnapshot->chr_bank_offsets[BankSlot] + ((Tile & 63) * 16)) % static_cast<uint32>(ChrSize);
			const uint8* TilePtr = ChrRom + ByteOff;

			for (int32 r = 0; r < 8; ++r)
			{
				const int32 Py = DstY0 + OffsetY + r;
				if (Py < 0 || Py >= WideH) continue;
				const int32 SrcR = Sp.vflip ? (7 - r) : r;
				const uint8 Lo = TilePtr[SrcR];
				const uint8 Hi = TilePtr[SrcR + 8];
				for (int32 c = 0; c < 8; ++c)
				{
					const int32 Px = DstX0 + c;
					if (Px < 0 || Px >= WideW) continue;
					const int32 Bit = Sp.hflip ? c : (7 - c);
					const uint32 Pix = ((Lo >> Bit) & 1u) | (((Hi >> Bit) & 1u) << 1);
					if (Pix != 0)
					{
						const int32 Idx = Py * WideW + Px;
						if (!Sp.behind_bg || BgOpaque[Idx] == 0)
						{
							BaseDst[Idx] = PalColors[Pix];
						}
					}
				}
			}
		};

		if (Sp.tall_16)
		{
			const uint16 TopT = Sp.vflip ? Sp.ppu_tile_bot : Sp.ppu_tile_top;
			const uint16 BotT = Sp.vflip ? Sp.ppu_tile_top : Sp.ppu_tile_bot;
			BlitSprite8x8(TopT, 0);
			BlitSprite8x8(BotT, 8);
		}
		else
		{
			BlitSprite8x8(Sp.ppu_tile_top, 0);
		}
	}

	const bool bUse2xUpscaler = (Settings.FilterPreset == EFQFilterPreset::ScaleFXSmooth ||
	                             Settings.FilterPreset == EFQFilterPreset::xBRZStyle);
	if (bUse2xUpscaler)
	{
		Upscale2xEdgeAware(BaseDst, WideW, WideH, FaithfulWideScratch2x.GetData(), Settings.FilterPreset == EFQFilterPreset::xBRZStyle);
	}
	else
	{
		PrescaleIntegerNearest(BaseDst, WideW, WideH, 3, FaithfulWideScratch2x.GetData());
	}

	UploadTextureBGRA(Faithful2DWideTexture, FaithfulWideTexW, FaithfulWideTexH, FaithfulWideScratch2x.GetData());
}

void UFQCoreSubsystem::RebuildLiveChrAtlasTexture()
{
	if (!LiveChrAtlasTexture || !bSnapshotValid) return;

	const uint32 BgChrBase = LatestSnapshot->chr_bank_offsets[LatestSnapshot->bg_table ? 4 : 0];
	const bool bOverworldDualChr = (BgChrBase == 0x00000u || BgChrBase == 0x01000u);

	const bool bBanksChanged    = (FMemory::Memcmp(CachedChrBanks, LatestSnapshot->chr_bank_offsets, sizeof(CachedChrBanks)) != 0);
	const bool bPalChanged      = (FMemory::Memcmp(CachedPaletteRam, LatestSnapshot->palette_ram, sizeof(CachedPaletteRam)) != 0);
	const bool bFilterChanged   = (CachedAtlasFilter != Settings.FilterPreset);
	const bool bDualModeChanged = (bOverworldDualChr != bCachedOverworldDualChr);

	if (!bAtlasDirty && !bBanksChanged && !bPalChanged && !bFilterChanged && !bDualModeChanged)
	{
		return;
	}

	size_t ChrSize = 0;
	const uint8* ChrRom = FQ_CALL(get_chr_rom)(&ChrSize);
	if (!ChrRom || ChrSize < 8192) return;

	FMemory::Memcpy(CachedChrBanks, LatestSnapshot->chr_bank_offsets, sizeof(CachedChrBanks));
	FMemory::Memcpy(CachedPaletteRam, LatestSnapshot->palette_ram, sizeof(CachedPaletteRam));
	CachedAtlasFilter = Settings.FilterPreset;
	bCachedOverworldDualChr = bOverworldDualChr;
	bAtlasDirty = false;

	// Decode all 512 currently mapped CHR tiles ($0000..$1FFF) into 4x2 palette quadrants (2048x512):
	// Each tile occupies a padded 16x16 cell (8x8 tile at +4,+4 with 4px extruded edge border on all sides)
	// so GPU half-float UVs & bilinear filtering NEVER bleed across adjacent tiles!
	constexpr int32 BaseW = 2048;
	constexpr int32 BaseH = 512;
	constexpr int32 CellSize = 16;
	constexpr int32 Pad = 4;
	uint32* BaseDst = AtlasScratchBase.GetData();
	const uint32 UniversalBg = LatestSnapshot->palette_argb[0] | 0xFF000000u;

	for (int32 PalSet = 0; PalSet < 8; ++PalSet)
	{
		const bool bIsSpritePal = (PalSet >= 4);
		const int32 QuadX = (PalSet & 3) * (32 * CellSize);
		const int32 QuadY = bIsSpritePal ? (16 * CellSize) : 0;

		uint32 PalColors[4];
		PalColors[0] = bIsSpritePal ? 0x00000000u : UniversalBg;
		PalColors[1] = LatestSnapshot->palette_argb[PalSet * 4 + 1] | 0xFF000000u;
		PalColors[2] = LatestSnapshot->palette_argb[PalSet * 4 + 2] | 0xFF000000u;
		PalColors[3] = LatestSnapshot->palette_argb[PalSet * 4 + 3] | 0xFF000000u;

		for (int32 Tile = 0; Tile < 512; ++Tile)
		{
			uint32 ByteOff = 0;
			if (!bIsSpritePal && bOverworldDualChr)
			{
				// Pack BOTH Overworld BG CHR banks simultaneously into the BG atlas quadrants:
				// Tiles 0..255 = CHR Bank 0 (0x00000, West zone), Tiles 256..511 = CHR Bank 1 (0x01000, East zone)!
				ByteOff = (static_cast<uint32>(Tile) * 16u) % static_cast<uint32>(ChrSize);
			}
			else
			{
				const int32 BankSlot = (Tile >> 6) & 7; // 64 tiles per 1KB CHR bank
				ByteOff = (LatestSnapshot->chr_bank_offsets[BankSlot] + ((Tile & 63) * 16)) % static_cast<uint32>(ChrSize);
			}
			const uint8* TilePtr = ChrRom + ByteOff;

			const int32 TileCol = Tile & 31;
			const int32 TileRow = Tile >> 5;
			const int32 CellX0 = QuadX + TileCol * CellSize;
			const int32 CellY0 = QuadY + TileRow * CellSize;

			uint32 TilePix[8][8];
			for (int32 r = 0; r < 8; ++r)
			{
				const uint8 Lo = TilePtr[r];
				const uint8 Hi = TilePtr[r + 8];
				for (int32 c = 0; c < 8; ++c)
				{
					const int32 Bit = 7 - c;
					const uint32 Pix = ((Lo >> Bit) & 1u) | (((Hi >> Bit) & 1u) << 1);
					TilePix[r][c] = PalColors[Pix];
				}
			}

			// Fill 16x16 cell by clamping coordinates to [0..7] -> exact 8x8 interior + 4px extruded gutter
			for (int32 py = 0; py < CellSize; ++py)
			{
				const int32 sr = FMath::Clamp(py - Pad, 0, 7);
				uint32* RowOut = BaseDst + (CellY0 + py) * BaseW + CellX0;
				for (int32 px = 0; px < CellSize; ++px)
				{
					const int32 sc = FMath::Clamp(px - Pad, 0, 7);
					RowOut[px] = TilePix[sr][sc];
				}
			}
		}
	}

	const bool bUse2xUpscaler = (Settings.FilterPreset == EFQFilterPreset::ScaleFXSmooth ||
	                             Settings.FilterPreset == EFQFilterPreset::xBRZStyle);
	const uint32* UploadSrc = BaseDst;
	if (bUse2xUpscaler)
	{
		Upscale2xEdgeAware(BaseDst, BaseW, BaseH, AtlasScratch2x.GetData(), Settings.FilterPreset == EFQFilterPreset::xBRZStyle);
		UploadSrc = AtlasScratch2x.GetData();
	}

	UploadTextureBGRA(LiveChrAtlasTexture, AtlasTexW, AtlasTexH, UploadSrc);
	RebuildMaskedFoliageAtlasTexture();
}

void UFQCoreSubsystem::RebuildMaskedFoliageAtlasTexture()
{
	if (!MaskedFoliageAtlasTexture || !bSnapshotValid) return;

	size_t ChrSize = 0;
	const uint8* ChrRom = FQ_CALL(get_chr_rom)(&ChrSize);
	if (!ChrRom || ChrSize < 8192) return;

	// Store 512 tiles across 32x16 padded 16x16 cells (512x256) with 4px extruded alpha-aware border gutters.
	constexpr int32 FolW = 512;
	constexpr int32 FolH = 256;
	constexpr int32 CellSize = 16;
	constexpr int32 Pad = 4;
	uint32* Dst = FoliageScratch.GetData();

	const uint32 UniversalBg = LatestSnapshot->palette_argb[0] | 0xFF000000u;
	uint32 Pal2[4];
	Pal2[0] = UniversalBg;
	Pal2[1] = LatestSnapshot->palette_argb[8 + 1] | 0xFF000000u;
	Pal2[2] = LatestSnapshot->palette_argb[8 + 2] | 0xFF000000u; // Exterior lime grass color
	Pal2[3] = LatestSnapshot->palette_argb[8 + 3] | 0xFF000000u;

	const int32 BgBase = (LatestSnapshot->bg_table != 0) ? 256 : 0;

	for (int32 Tile = 0; Tile < 512; ++Tile)
	{
		const int32 BankSlot = (Tile >> 6) & 7;
		const uint32 ByteOff = (LatestSnapshot->chr_bank_offsets[BankSlot] + ((Tile & 63) * 16)) % static_cast<uint32>(ChrSize);
		const uint8* TilePtr = ChrRom + ByteOff;

		uint8 PixGrid[8][8];
		bool TransMask[8][8] = {{false}};
		for (int32 r = 0; r < 8; ++r)
		{
			const uint8 Lo = TilePtr[r];
			const uint8 Hi = TilePtr[r + 8];
			for (int32 c = 0; c < 8; ++c)
			{
				const int32 Bit = 7 - c;
				PixGrid[r][c] = static_cast<uint8>(((Lo >> Bit) & 1u) | (((Hi >> Bit) & 1u) << 1));
			}
		}

		// Determine which exterior borders carry surrounding grass pixels (Pix == 2) to key transparent
		// while preserving interior sunlit leaf highlights (Pix == 2 inside dark green canopy!).
		const int32 LocalTile = Tile - BgBase;
		if (LocalTile == 0x02)
		{
			for (int32 r = 0; r < 8; ++r)
				for (int32 c = 0; c < 8; ++c)
					TransMask[r][c] = true;
		}
		else if (LocalTile == 0x2B || LocalTile == 0x2C || LocalTile == 0x3B || LocalTile == 0x3C ||
		         LocalTile == 0x4C || LocalTile == 0x5C ||
		         LocalTile == 0x4D || LocalTile == 0x5D || LocalTile == 0x4E || LocalTile == 0x5E ||
		         LocalTile == 0x40 || LocalTile == 0x50 || LocalTile == 0x43 || LocalTile == 0x53 ||
		         LocalTile == 0x44 || LocalTile == 0x54 || LocalTile == 0x47 || LocalTile == 0x57)
		{
			// Border flood-fill ONLY from the true exterior sides of each rounded tree/bush/bench tile
			// (for park bench tiles 40/50/43/53/44/54/47/57, all color-2 pixels are exterior grass!)
			const bool bIsBenchTile =
				(LocalTile == 0x40 || LocalTile == 0x50 || LocalTile == 0x43 || LocalTile == 0x53 ||
				 LocalTile == 0x44 || LocalTile == 0x54 || LocalTile == 0x47 || LocalTile == 0x57);
			const bool bSeedTop   = bIsBenchTile || (LocalTile == 0x2C || LocalTile == 0x3C || LocalTile == 0x4D || LocalTile == 0x5D);
			const bool bSeedBot   = bIsBenchTile || (LocalTile == 0x4C || LocalTile == 0x5C || LocalTile == 0x4E || LocalTile == 0x5E);
			const bool bSeedLeft  = bIsBenchTile || (LocalTile == 0x2C || LocalTile == 0x3B || LocalTile == 0x5C || LocalTile == 0x4D || LocalTile == 0x4E);
			const bool bSeedRight = bIsBenchTile || (LocalTile == 0x3C || LocalTile == 0x2B || LocalTile == 0x4C || LocalTile == 0x5D || LocalTile == 0x5E);

			int32 Qx[64], Qy[64];
			int32 QHead = 0, QTail = 0;
			auto TrySeed = [&](int32 r, int32 c)
			{
				if (r < 0 || r >= 8 || c < 0 || c >= 8) return;
				if (!TransMask[r][c] && PixGrid[r][c] == 2)
				{
					TransMask[r][c] = true;
					Qx[QTail] = c;
					Qy[QTail] = r;
					++QTail;
				}
			};

			for (int32 k = 0; k < 8; ++k)
			{
				if (bSeedTop)   TrySeed(0, k);
				if (bSeedBot)   TrySeed(7, k);
				if (bSeedLeft)  TrySeed(k, 0);
				if (bSeedRight) TrySeed(k, 7);
			}

			while (QHead < QTail)
			{
				const int32 cc = Qx[QHead];
				const int32 rr = Qy[QHead];
				++QHead;
				TrySeed(rr - 1, cc);
				TrySeed(rr + 1, cc);
				TrySeed(rr, cc - 1);
				TrySeed(rr, cc + 1);
			}
		}

		const int32 TileCol = Tile & 31;
		const int32 TileRow = Tile >> 5;
		const int32 CellX0 = TileCol * CellSize;
		const int32 CellY0 = TileRow * CellSize;

		for (int32 py = 0; py < CellSize; ++py)
		{
			const int32 sr = FMath::Clamp(py - Pad, 0, 7);
			uint32* RowOut = Dst + (CellY0 + py) * FolW + CellX0;
			for (int32 px = 0; px < CellSize; ++px)
			{
				const int32 sc = FMath::Clamp(px - Pad, 0, 7);
				RowOut[px] = TransMask[sr][sc] ? 0x00000000u : Pal2[PixGrid[sr][sc]];
			}
		}
	}

	UploadTextureBGRA(MaskedFoliageAtlasTexture, FolW, FolH, Dst);
}

void UFQCoreSubsystem::RebuildVanillaHudTexture()
{
	if (!VanillaHudTexture || !bSnapshotValid) return;

	size_t ChrSize = 0;
	const uint8* ChrRom = FQ_CALL(get_chr_rom)(&ChrSize);
	if (!ChrRom || ChrSize < 8192) return;

	constexpr int32 HudW = 128;
	constexpr int32 HudH = 16;
	uint32* Dst = VanillaHudScratch.GetData();
	FMemory::Memzero(Dst, HudW * HudH * sizeof(uint32));

	// Blit all active vanilla NES HEALTH HUD sprites pixel-for-pixel from live OAM + CHR-ROM + live palette RAM
	for (int32 i = 63; i >= 0; --i)
	{
		const FqSpriteInfo& Sp = LatestSnapshot->sprites[i];
		if (!Sp.active || !Sp.is_hud) continue;

		const int32 PalBase = 16 + (Sp.palette_idx & 3) * 4;
		uint32 PalColors[4];
		PalColors[0] = 0x00000000u;
		PalColors[1] = LatestSnapshot->palette_argb[PalBase + 1] | 0xFF000000u;
		PalColors[2] = LatestSnapshot->palette_argb[PalBase + 2] | 0xFF000000u;
		PalColors[3] = LatestSnapshot->palette_argb[PalBase + 3] | 0xFF000000u;

		const int32 DstX0 = static_cast<int32>(Sp.x) - 22;
		const int32 DstY0 = static_cast<int32>(Sp.y) - 21;

		auto Blit8x8 = [&](uint16 PpuTile, int32 OffsetY)
		{
			const int32 Tile = PpuTile & 511;
			const int32 BankSlot = (Tile >> 6) & 7;
			const uint32 ByteOff = (LatestSnapshot->chr_bank_offsets[BankSlot] + ((Tile & 63) * 16)) % static_cast<uint32>(ChrSize);
			const uint8* TilePtr = ChrRom + ByteOff;

			for (int32 r = 0; r < 8; ++r)
			{
				const int32 Py = DstY0 + OffsetY + r;
				if (Py < 0 || Py >= HudH) continue;
				const int32 SrcR = Sp.vflip ? (7 - r) : r;
				const uint8 Lo = TilePtr[SrcR];
				const uint8 Hi = TilePtr[SrcR + 8];
				for (int32 c = 0; c < 8; ++c)
				{
					const int32 Px = DstX0 + c;
					if (Px < 0 || Px >= HudW) continue;
					const int32 Bit = Sp.hflip ? c : (7 - c);
					const uint32 Pix = ((Lo >> Bit) & 1u) | (((Hi >> Bit) & 1u) << 1);
					if (Pix != 0)
					{
						Dst[Py * HudW + Px] = PalColors[Pix];
					}
				}
			}
		};

		if (Sp.tall_16)
		{
			const uint16 TopT = Sp.vflip ? Sp.ppu_tile_bot : Sp.ppu_tile_top;
			const uint16 BotT = Sp.vflip ? Sp.ppu_tile_top : Sp.ppu_tile_bot;
			Blit8x8(TopT, 0);
			Blit8x8(BotT, 8);
		}
		else
		{
			Blit8x8(Sp.ppu_tile_top, 0);
		}
	}

	UploadTextureBGRA(VanillaHudTexture, HudW, HudH, Dst);
}

void UFQCoreSubsystem::PushAudioSamples(const int16* Samples, int32 Count)
{
	uint32 Write = AudioWriteIdx.load(std::memory_order_relaxed);
	const uint32 Read = AudioReadIdx.load(std::memory_order_acquire);
	for (int32 i = 0; i < Count; ++i)
	{
		const uint32 Next = (Write + 1) & AudioRingMask;
		if (Next == Read)
		{
			break; // Buffer full
		}
		AudioRing[Write] = Samples[i];
		Write = Next;
	}
	AudioWriteIdx.store(Write, std::memory_order_release);
}

int32 UFQCoreSubsystem::GetQueuedAudioSamples() const
{
	const uint32 Write = AudioWriteIdx.load(std::memory_order_acquire);
	const uint32 Read  = AudioReadIdx.load(std::memory_order_relaxed);
	return static_cast<int32>((Write - Read) & AudioRingMask);
}

bool UFQCoreSubsystem::PopAudioSample(int16& OutSample)
{
	const uint32 Read  = AudioReadIdx.load(std::memory_order_relaxed);
	const uint32 Write = AudioWriteIdx.load(std::memory_order_acquire);
	if (Read == Write)
	{
		return false;
	}
	OutSample = AudioRing[Read];
	AudioReadIdx.store((Read + 1) & AudioRingMask, std::memory_order_release);
	return true;
}
