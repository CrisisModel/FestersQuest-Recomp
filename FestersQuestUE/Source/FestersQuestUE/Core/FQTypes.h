#pragma once

#include "CoreMinimal.h"
#include "FQTypes.generated.h"

UENUM(BlueprintType)
enum class EFQVisualMode : uint8
{
	OctopathHD2D UMETA(DisplayName = "2.5D Mode"),
	Classic2D    UMETA(DisplayName = "Faithful 2D (No 3D Effects)")
};

UENUM(BlueprintType)
enum class EFQFilterPreset : uint8
{
	CrispPixel    UMETA(DisplayName = "Crisp Pixel (Nearest)"),
	CRTScanlines  UMETA(DisplayName = "CRT Scanlines"),
	CRTShadowMask UMETA(DisplayName = "CRT Aperture Grille"),
	ScaleFXSmooth UMETA(DisplayName = "ScaleFX Smooth (2x)"),
	xBRZStyle     UMETA(DisplayName = "xBRZ Edge-Aware (2x)"),
	WarmRetroCRT  UMETA(DisplayName = "Warm Retro CRT + Bloom")
};

UENUM(BlueprintType)
enum class EFQAspectMode : uint8
{
	AutoUltrawide      UMETA(DisplayName = "Auto (Up to 32:9 Ultrawide)"),
	Classic4x3         UMETA(DisplayName = "Classic 4:3"),
	Widescreen16x9     UMETA(DisplayName = "Widescreen 16:9"),
	Ultrawide21x9      UMETA(DisplayName = "Ultrawide 21:9"),
	SuperUltrawide32x9 UMETA(DisplayName = "Super Ultrawide 32:9")
};

UENUM(BlueprintType)
enum class EFQTurboRate : uint8
{
	Off  UMETA(DisplayName = "Off"),
	Hz10 UMETA(DisplayName = "10 Hz"),
	Hz15 UMETA(DisplayName = "15 Hz"),
	Hz20 UMETA(DisplayName = "20 Hz"),
	Hz30 UMETA(DisplayName = "30 Hz (Max NES)")
};

USTRUCT(BlueprintType)
struct FFQSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual")
	EFQVisualMode VisualMode = EFQVisualMode::OctopathHD2D;

	/** Subtle 2.5D camera tilt angle in degrees (0 = flat 2D, 13.5 = subtle default, up to 35). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual", meta = (ClampMin = "0.0", ClampMax = "35.0"))
	float CameraTiltDegrees = 13.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual")
	EFQFilterPreset FilterPreset = EFQFilterPreset::CrispPixel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual")
	EFQAspectMode AspectMode = EFQAspectMode::AutoUltrawide;

	/** Scale multiplier for the top-left vanilla HEALTH HUD in 2.5D / Wide modes (0.5x .. 3.0x). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual", meta = (ClampMin = "0.5", ClampMax = "3.0"))
	float HudScale = 1.0f;

	/** Fixes the NES 8-sprites-per-scanline flicker limit (ON by default). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameplay")
	bool bFixSpriteFlicker = true;

	/** Opt-in: expands enemy/bullet culling bounds in ultrawide (OFF = authentic 256px bounds). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gameplay")
	bool bExpandedUltrawideCulling = false;

	/** NMI-synchronized deterministic Turbo Fire cadence. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Controls")
	EFQTurboRate TurboRate = EFQTurboRate::Hz30;

	/** Toggleable persistent Turbo Fire on B (fire button). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Controls")
	bool bTurboToggleB = false;

	/** Automatically suppresses turbo pulses on Title and Inventory screens. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Controls")
	bool bSuppressTurboInMenu = true;

	/** Enables Steam Controller (2026) Grip Sense / Gyro subtle camera tilt & 3D corridor look (OFF by default). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Controls")
	bool bEnableSteamControllerGyro = false;

	/** Enables HD haptics / rumble on gunfire and damage events. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Controls")
	bool bEnableHDHaptics = true;

	/** Shows toggleable on-screen touch gamepad controls (ON by default on Android/mobile, OFF on desktop). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Controls")
	bool bShowTouchControls = false;

	/** Optional user-supplied path to Fester's Quest (USA).nes (auto-detected if empty). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ROM")
	FString RomPath;
};
