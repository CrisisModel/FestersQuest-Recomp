#include "FestersQuestUE.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY(LogFestersQuest);

static void* LoadCompanionDll(const TCHAR* DllName, const FString& FallbackRelativePath)
{
	const FString BinDir = FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries/Win64"));
	const FString PrimaryPath = FPaths::Combine(BinDir, DllName);
	if (FPaths::FileExists(PrimaryPath))
	{
		return FPlatformProcess::GetDllHandle(*PrimaryPath);
	}

	const FString FallbackPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), FallbackRelativePath));
	if (FPaths::FileExists(FallbackPath))
	{
		return FPlatformProcess::GetDllHandle(*FallbackPath);
	}

	return FPlatformProcess::GetDllHandle(DllName);
}

void FFestersQuestUEModule::StartupModule()
{
#if PLATFORM_WINDOWS
	FqCoreDllHandle = LoadCompanionDll(TEXT("FestersQuestCore.dll"), TEXT("../recomp/build_standalone/Release/FestersQuestCore.dll"));
	if (!FqCoreDllHandle)
	{
		UE_LOG(LogFestersQuest, Warning, TEXT("Failed to preload FestersQuestCore.dll - ensure recomp/build_standalone/Release is built."));
	}
#if FQ_WITH_SDL3
	Sdl3DllHandle = LoadCompanionDll(TEXT("SDL3.dll"), TEXT("../third_party/sdl3/SDL3-3.4.22/lib/x64/SDL3.dll"));
	if (!Sdl3DllHandle)
	{
		UE_LOG(LogFestersQuest, Warning, TEXT("Failed to preload SDL3.dll - standalone Steam Controller 2026 HID will be unavailable."));
	}
#endif
#endif
}

void FFestersQuestUEModule::ShutdownModule()
{
	if (Sdl3DllHandle)
	{
		FPlatformProcess::FreeDllHandle(Sdl3DllHandle);
		Sdl3DllHandle = nullptr;
	}
	if (FqCoreDllHandle)
	{
		FPlatformProcess::FreeDllHandle(FqCoreDllHandle);
		FqCoreDllHandle = nullptr;
	}
}

IMPLEMENT_PRIMARY_GAME_MODULE(FFestersQuestUEModule, FestersQuestUE, "FestersQuestUE");
