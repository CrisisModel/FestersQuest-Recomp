#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Core/FQTypes.h"
#include "fq_core.h"
#include "FQCoreSubsystem.generated.h"

class UTexture2D;

/**
 * Manages the headless statically recompiled FestersQuestCore DLL at exact 60.0988 Hz NTSC cadence.
 * Deliberately exposes NO save states to preserve Fester's Quest's authentic one-life/one-try spirit.
 */
UCLASS()
class FESTERSQUESTUE_API UFQCoreSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category = "FestersQuest")
	bool LoadRomAutoOrPath(const FString& ExplicitRomPath);

	UFUNCTION(BlueprintCallable, Category = "FestersQuest")
	void HardReset();

	UFUNCTION(BlueprintCallable, Category = "FestersQuest")
	void ApplySettings(const FFQSettings& NewSettings);

	UFUNCTION(BlueprintPure, Category = "FestersQuest")
	const FFQSettings& GetSettings() const { return Settings; }

	FFQSettings& GetMutableSettings() { return Settings; }

	UFUNCTION(BlueprintPure, Category = "FestersQuest")
	bool IsRomLoaded() const { return bRomLoaded; }

	UFUNCTION(BlueprintPure, Category = "FestersQuest")
	FString GetLoadedRomPath() const { return LoadedRomPath; }

	UFUNCTION(BlueprintPure, Category = "FestersQuest")
	FString GetCoreErrorMessage() const { return CoreErrorMessage; }

	/** Advance simulation using fixed NTSC timestep; returns number of NES frames stepped. */
	int32 TickSimulation(float DeltaSeconds, uint8 RawButtons, uint8 TurboHoldMask, bool bPausedOverlay);

	const FqFrameSnapshot& GetLatestSnapshot() const { return *LatestSnapshot; }

	/** Live flicker-free Classic 2D 4:3 texture (native 256x240 or 2x filtered 512x480). */
	UTexture2D* GetClassic2DTexture() const { return Classic2DTexture; }

	/** Live flicker-free Faithful 2D Ultrawide texture (native 864x240 or 2x filtered 1728x480) — zero 3D effects! */
	UTexture2D* GetFaithful2DWideTexture() const { return Faithful2DWideTexture; }

	/** Live decoded RGBA CHR tile atlas (2048x512 padded 16x16 cells, or 4096x1024 when 2x filtered) for Octopath HD-2D. */
	UTexture2D* GetLiveChrAtlasTexture() const { return LiveChrAtlasTexture; }

	/** Live pixel-exact vanilla NES HEALTH HUD sprite strip (128x16 RGBA, nearest-neighbor) for ultrawide overlay. */
	UTexture2D* GetVanillaHudTexture() const { return VanillaHudTexture; }

	/** Live alpha-masked foliage atlas (512x256 padded 16x16 cells) decoding BG Palette 2 tree/bush tiles. */
	UTexture2D* GetMaskedFoliageAtlasTexture() const { return MaskedFoliageAtlasTexture; }

	static constexpr int32 FaithfulWideW = 864; // 304 px left + 256 px native + 304 px right (3.60:1 > 32:9!)
	static constexpr int32 FaithfulWideH = 240;
	static constexpr int32 FaithfulWidePadLeftPx = 304;

	/** Thread-safe lock-free PCM audio ring buffer helpers for UFQAudioSynthComponent. */
	int32 GetQueuedAudioSamples() const;
	bool PopAudioSample(int16& OutSample);

	/** Static helper to convert active EFQTurboRate enum to Hz value. */
	static uint8 TurboRateToHz(EFQTurboRate Rate);

#if FQ_DEV_BUILD
	/** DEV BUILD ONLY: Noclip & God Mode toggles (not compiled into the main build). */
	void SetDevNoclip(bool bEnabled);
	bool IsDevNoclipEnabled() const;
	void SetDevGodMode(bool bEnabled);
	bool IsDevGodModeEnabled() const;
#endif

private:
	bool EnsureCoreLibraryLoaded();
	void UnloadCoreLibrary();
	FString ResolveRomPath(const FString& ExplicitRomPath) const;
	FString ResolveSettingsPath() const;
	void ParseSettingsLines(const TArray<FString>& Lines);
	void LoadSettingsFromIni();
	void SaveSettingsToIni() const;
	void EnsureTextures();
	void RebuildClassic2DTexture();
	void RebuildFaithful2DWideTexture();
	void RebuildLiveChrAtlasTexture();
	void RebuildMaskedFoliageAtlasTexture();
	void RebuildVanillaHudTexture();
	void PushAudioSamples(const int16* Samples, int32 Count);

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Classic2DTexture = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Faithful2DWideTexture = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LiveChrAtlasTexture = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> MaskedFoliageAtlasTexture = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> VanillaHudTexture = nullptr;

	FFQSettings Settings;
	bool bRomLoaded = false;
	FString LoadedRomPath;
	FString CoreErrorMessage;
	void* DynamicCoreHandle = nullptr;

	double AccumulatorSec = 0.0;
	double TargetFrameSec = 1.0 / 60.0988138974405;

	TUniquePtr<FqFrameSnapshot> LatestSnapshot;
	bool bSnapshotValid = false;

	int32 ClassicTexW = 0;
	int32 ClassicTexH = 0;
	int32 FaithfulWideTexW = 0;
	int32 FaithfulWideTexH = 0;
	int32 AtlasTexW = 0;
	int32 AtlasTexH = 0;

	TArray<uint32> ClassicScratch;
	TArray<uint32> FaithfulWideScratchBase;
	TArray<uint32> FaithfulWideScratch2x;
	TArray<uint8>  FaithfulWideBgOpaque;
	TArray<uint32> AtlasScratchBase;
	TArray<uint32> AtlasScratch2x;
	TArray<uint32> FoliageScratch;
	TArray<uint32> VanillaHudScratch;

	uint32 CachedChrBanks[8] = {0};
	uint8  CachedPaletteRam[32] = {0};
	EFQFilterPreset CachedAtlasFilter = EFQFilterPreset::CrispPixel;
	bool bCachedOverworldDualChr = false;
	bool bAtlasDirty = true;

	// Lock-free single-producer / single-consumer ring buffer for 48 kHz mono PCM
	static constexpr uint32 AudioRingSize = 16384; // Power of 2 (~341ms max)
	static constexpr uint32 AudioRingMask = AudioRingSize - 1;
	int16 AudioRing[AudioRingSize] = {0};
	std::atomic<uint32> AudioWriteIdx{0};
	std::atomic<uint32> AudioReadIdx{0};
};
