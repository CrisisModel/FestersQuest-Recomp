#pragma once

#include "CoreMinimal.h"

struct FFQGamepadPollResult
{
	uint8 NesButtons = 0;         // FQ_BTN_* bitmask
	uint8 TurboHoldMask = 0;      // FQ_BTN_* mask currently held for turbo fire
	bool bToggleTurboB = false;   // Rising edge: L4 paddle or select combo
	bool bToggleVisualMode = false; // Rising edge: R5 paddle
	bool bCycleTiltAngle = false;   // Rising edge: L5 paddle
	bool bCycleFilter = false;      // Rising edge: right trackpad top tap / R3
	bool bToggleSettings = false;   // Rising edge: Guide / Back+Start
#if FQ_DEV_BUILD
	bool bDevToggleNoclip = false;  // DEV BUILD ONLY: Rising edge L3 (Left Stick Click)
	bool bDevToggleGodMode = false; // DEV BUILD ONLY: Rising edge LB + L3
#endif
	FVector2D GyroLookDelta = FVector2D::ZeroVector; // Radians/sec from Grip Sense / Gyro
	bool bControllerConnected = false;
	bool bIsSteamController = false;
	bool bSteamEnvironmentDetected = false;
	FString ControllerName;
};

/**
 * Standalone-first SDL 3.4.22 native HID gamepad manager.
 * Provides full Steam Controller (2026) support OUTSIDE of Steam:
 * dual trackpads, TMR sticks, 4 back grip paddles (L4/R4/L5/R5),
 * Grip Sense / Gyroscope, and HD haptics/rumble, plus universal support for
 * Xbox, DualSense, Switch Pro, and generic HID gamepads.
 */
class FESTERSQUESTUE_API FFQSDL3InputManager
{
public:
	FFQSDL3InputManager() = default;
	~FFQSDL3InputManager();

	bool Initialize();
	void Shutdown();

	FFQGamepadPollResult Poll(bool bEnableGyro);
	void TriggerHapticEvent(uint32 EventFlags, bool bEnableHaptics);

	bool IsInitialized() const { return bInitialized; }
	FString GetStatusSummary() const;

private:
	void RefreshActiveGamepad();

	bool bInitialized = false;
	bool bSteamEnvDetected = false;
	void* ActiveGamepad = nullptr; // SDL_Gamepad*
	uint32 ActiveInstanceId = 0;
	bool bHasGyro = false;
	bool bIsSteamPad = false;
	FString ActiveName;

	// Edge-detection latches for paddles and shortcuts
	bool bPrevL4 = false;
	bool bPrevR5 = false;
	bool bPrevL5 = false;
	bool bPrevR3 = false;
#if FQ_DEV_BUILD
	bool bPrevL3 = false;
#endif
	bool bPrevMenuCombo = false;
};
