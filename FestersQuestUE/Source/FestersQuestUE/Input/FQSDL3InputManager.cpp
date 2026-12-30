#include "Input/FQSDL3InputManager.h"
#include "FestersQuestUE.h"
#include "fq_core.h"
#include "HAL/PlatformMisc.h"

#if FQ_WITH_SDL3
THIRD_PARTY_INCLUDES_START
#include <SDL3/SDL.h>
THIRD_PARTY_INCLUDES_END
#endif

FFQSDL3InputManager::~FFQSDL3InputManager()
{
	Shutdown();
}

bool FFQSDL3InputManager::Initialize()
{
#if FQ_WITH_SDL3
	if (bInitialized) return true;

	// Detect if launched through Steam so we can report status / guard conflicts
	const FString SteamAppId = FPlatformMisc::GetEnvironmentVariable(TEXT("SteamAppId"));
	const FString SteamGameId = FPlatformMisc::GetEnvironmentVariable(TEXT("SteamGameId"));
	bSteamEnvDetected = !SteamAppId.IsEmpty() || !SteamGameId.IsEmpty();

	// Enable SDL 3.4+ native HID drivers for Steam Controller (2026), Steam Deck, DualSense, Switch Pro
	// completely outside of Steam!
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM_HORI, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

	if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_HAPTIC | SDL_INIT_SENSOR))
	{
		UE_LOG(LogFestersQuest, Warning, TEXT("SDL3 Gamepad/Sensor init failed: %s"), UTF8_TO_TCHAR(SDL_GetError()));
		return false;
	}

	bInitialized = true;
	RefreshActiveGamepad();
	UE_LOG(LogFestersQuest, Log, TEXT("SDL 3.4+ Standalone Controller Stack Initialized (SteamEnv=%d, Pad=%s)"),
		bSteamEnvDetected ? 1 : 0, *ActiveName);
	return true;
#else
	return false;
#endif
}

void FFQSDL3InputManager::Shutdown()
{
#if FQ_WITH_SDL3
	if (ActiveGamepad)
	{
		SDL_CloseGamepad(static_cast<SDL_Gamepad*>(ActiveGamepad));
		ActiveGamepad = nullptr;
		ActiveInstanceId = 0;
	}
	if (bInitialized)
	{
		SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_HAPTIC | SDL_INIT_SENSOR);
		bInitialized = false;
	}
#endif
}

void FFQSDL3InputManager::RefreshActiveGamepad()
{
#if FQ_WITH_SDL3
	if (ActiveGamepad)
	{
		if (SDL_GamepadConnected(static_cast<SDL_Gamepad*>(ActiveGamepad)))
		{
			return;
		}
		SDL_CloseGamepad(static_cast<SDL_Gamepad*>(ActiveGamepad));
		ActiveGamepad = nullptr;
		ActiveInstanceId = 0;
		bHasGyro = false;
		bIsSteamPad = false;
		ActiveName.Empty();
	}

	int Count = 0;
	SDL_JoystickID* Ids = SDL_GetGamepads(&Count);
	if (Ids && Count > 0)
	{
		// Prefer a Valve / Steam Controller if multiple controllers are connected
		SDL_JoystickID Chosen = Ids[0];
		for (int i = 0; i < Count; ++i)
		{
			const uint16 Vid = SDL_GetGamepadVendorForID(Ids[i]);
			if (Vid == 0x28DE) // Valve Corporation USB Vendor ID (Steam Controller 2026 / Deck)
			{
				Chosen = Ids[i];
				break;
			}
		}

		SDL_Gamepad* Pad = SDL_OpenGamepad(Chosen);
		if (Pad)
		{
			ActiveGamepad = Pad;
			ActiveInstanceId = Chosen;
			const char* NameUtf8 = SDL_GetGamepadName(Pad);
			ActiveName = NameUtf8 ? UTF8_TO_TCHAR(NameUtf8) : TEXT("Generic Gamepad");
			const uint16 Vid = SDL_GetGamepadVendor(Pad);
			bIsSteamPad = (Vid == 0x28DE) || ActiveName.Contains(TEXT("Steam"));

			bHasGyro = SDL_GamepadHasSensor(Pad, SDL_SENSOR_GYRO);
			if (bHasGyro)
			{
				SDL_SetGamepadSensorEnabled(Pad, SDL_SENSOR_GYRO, true);
			}

			UE_LOG(LogFestersQuest, Log, TEXT("Connected Controller: %s (VID=0x%04X, SteamPad=%d, Gyro=%d, Touchpads=%d)"),
				*ActiveName, Vid, bIsSteamPad ? 1 : 0, bHasGyro ? 1 : 0, SDL_GetNumGamepadTouchpads(Pad));
		}
		SDL_free(Ids);
	}
#endif
}

FFQGamepadPollResult FFQSDL3InputManager::Poll(bool bEnableGyro)
{
	FFQGamepadPollResult Res;
	Res.bSteamEnvironmentDetected = bSteamEnvDetected;

#if FQ_WITH_SDL3
	if (!bInitialized) return Res;

	// Pump SDL gamepad/joystick events without touching UE5's Win32 message queue
	SDL_UpdateGamepads();
	RefreshActiveGamepad();

	SDL_Gamepad* Pad = static_cast<SDL_Gamepad*>(ActiveGamepad);
	if (!Pad) return Res;

	Res.bControllerConnected = true;
	Res.bIsSteamController = bIsSteamPad;
	Res.ControllerName = ActiveName;

	// 1. Digital D-Pad & TMR Left Analog Stick
	uint8 Buttons = 0;
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_UP))    Buttons |= FQ_BTN_UP;
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN))  Buttons |= FQ_BTN_DOWN;
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT))  Buttons |= FQ_BTN_LEFT;
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) Buttons |= FQ_BTN_RIGHT;

	constexpr int16 StickDeadzone = 9000;
	const int16 Lx = SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_LEFTX);
	const int16 Ly = SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_LEFTY);
	if (Lx < -StickDeadzone) Buttons |= FQ_BTN_LEFT;
	if (Lx >  StickDeadzone) Buttons |= FQ_BTN_RIGHT;
	if (Ly < -StickDeadzone) Buttons |= FQ_BTN_UP;
	if (Ly >  StickDeadzone) Buttons |= FQ_BTN_DOWN;

	// 2. Face buttons:
	//    South (A) = NES A (Use selected item / enter stairs / switch weapon in menu)
	//    West (X) & East (B) = NES B (Fire gun / swing whip)
	//    North (Y), RB, RT, R4 = Hold Turbo Fire (NES B)
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_SOUTH))
	{
		Buttons |= FQ_BTN_A;
	}
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_WEST) ||
	    SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_EAST))
	{
		Buttons |= FQ_BTN_B;
	}
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_START))
	{
		Buttons |= FQ_BTN_START;
	}
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_BACK))
	{
		Buttons |= FQ_BTN_SELECT;
	}

	// 3. Dedicated Hold-to-Turbo Fire: Right Shoulder, Right Trigger, North face button, or Steam Controller R4 Paddle
	uint8 TurboMask = 0;
	const int16 RTrig = SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
	const int16 LTrig = SDL_GetGamepadAxis(Pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) ||
	    SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_NORTH) ||
	    SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1) || // Steam Controller 2026 R4
	    RTrig > 10000)
	{
		TurboMask |= FQ_BTN_B;
	}
	if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) || LTrig > 10000)
	{
		TurboMask |= FQ_BTN_A;
	}

	// 4. Steam Controller (2026) Dual Touchpads (Left = Touch D-Pad, Right = Touch Turbo / Quick Filter)
	const int NumTouchpads = SDL_GetNumGamepadTouchpads(Pad);
	if (NumTouchpads >= 1)
	{
		bool bDown = false;
		float Tx = 0.5f, Ty = 0.5f, Pressure = 0.0f;
		if (SDL_GetGamepadTouchpadFinger(Pad, 0, 0, &bDown, &Tx, &Ty, &Pressure) && bDown)
		{
			const float Dx = Tx - 0.5f;
			const float Dy = Ty - 0.5f;
			if (Dx < -0.18f) Buttons |= FQ_BTN_LEFT;
			if (Dx >  0.18f) Buttons |= FQ_BTN_RIGHT;
			if (Dy < -0.18f) Buttons |= FQ_BTN_UP;
			if (Dy >  0.18f) Buttons |= FQ_BTN_DOWN;
		}
	}
	if (NumTouchpads >= 2)
	{
		bool bDown = false;
		float Tx = 0.5f, Ty = 0.5f, Pressure = 0.0f;
		if (SDL_GetGamepadTouchpadFinger(Pad, 1, 0, &bDown, &Tx, &Ty, &Pressure) && bDown && Pressure > 0.25f)
		{
			// Right trackpad press acts as ergonomic touch Turbo Fire
			TurboMask |= FQ_BTN_B;
		}
	}

	// 5. Steam Controller (2026) Back Grip Paddles (L4/R5/L5) & Menu Shortcuts (Rising Edge)
	const bool bL4 = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1);
	const bool bR5 = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2);
	const bool bL5 = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2);
	const bool bR3 = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
	const bool bL3 = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_LEFT_STICK);
	const bool bMenuCombo = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_GUIDE) || (bL3 && bR3);

	Res.bToggleTurboB     = (bL4 && !bPrevL4);
	Res.bToggleVisualMode = (bR5 && !bPrevR5);
	Res.bCycleTiltAngle   = (bL5 && !bPrevL5);
	Res.bCycleFilter      = (bR3 && !bL3 && !bPrevR3);
	Res.bToggleSettings   = (bMenuCombo && !bPrevMenuCombo);
#if FQ_DEV_BUILD
	const bool bLB = SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
	Res.bDevToggleNoclip  = (bL3 && !bR3 && !bLB && !bPrevL3);
	Res.bDevToggleGodMode = (bL3 && !bR3 &&  bLB && !bPrevL3);
	bPrevL3 = bL3;
#endif

	bPrevL4 = bL4;
	bPrevR5 = bR5;
	bPrevL5 = bL5;
	bPrevR3 = bR3;
	bPrevMenuCombo = bMenuCombo;

	// 6. Steam Controller (2026) Grip Sense / Gyroscope
	if (bEnableGyro && bHasGyro)
	{
		float Gyro[3] = {0.0f, 0.0f, 0.0f};
		if (SDL_GetGamepadSensorData(Pad, SDL_SENSOR_GYRO, Gyro, 3))
		{
			Res.GyroLookDelta = FVector2D(Gyro[1], Gyro[0]); // Yaw, Pitch rad/s
		}
	}

	Res.NesButtons = Buttons;
	Res.TurboHoldMask = TurboMask;
#endif
	return Res;
}

void FFQSDL3InputManager::TriggerHapticEvent(uint32 EventFlags, bool bEnableHaptics)
{
#if FQ_WITH_SDL3
	if (!bEnableHaptics || !bInitialized || !ActiveGamepad) return;
	SDL_Gamepad* Pad = static_cast<SDL_Gamepad*>(ActiveGamepad);

	if (EventFlags & FQ_EVT_PLAYER_HIT)
	{
		SDL_RumbleGamepad(Pad, 0xD000, 0x9000, 180);
		SDL_RumbleGamepadTriggers(Pad, 0x8000, 0x8000, 140);
	}
	else if (EventFlags & FQ_EVT_SHOT_FIRED)
	{
		SDL_RumbleGamepad(Pad, 0x1800, 0x4500, 35);
		SDL_RumbleGamepadTriggers(Pad, 0x0000, 0x3500, 30);
	}
#endif
}

FString FFQSDL3InputManager::GetStatusSummary() const
{
	if (!bInitialized) return TEXT("SDL3 Unavailable (KB/M Only)");
	if (!ActiveGamepad) return TEXT("No Gamepad (KB/M Active)");
	return FString::Printf(TEXT("%s%s%s"),
		*ActiveName,
		bIsSteamPad ? TEXT(" [Native HID]") : TEXT(""),
		bSteamEnvDetected ? TEXT(" [Steam Guard]") : TEXT(" [Standalone]"));
}
