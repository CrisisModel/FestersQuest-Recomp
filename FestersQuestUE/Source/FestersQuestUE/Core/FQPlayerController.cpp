#include "Core/FQPlayerController.h"
#include "FestersQuestUE.h"
#include "Core/FQCoreSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Render/FQWorldRendererActor.h"
#include "UI/SFQOverlayWidget.h"
#include "Widgets/SWeakWidget.h"

AFQPlayerController::AFQPlayerController()
{
	bShowMouseCursor = false;
	bEnableClickEvents = false;
	bEnableMouseOverEvents = false;
}

void AFQPlayerController::BeginPlay()
{
	Super::BeginPlay();

	if (UGameInstance* GI = GetGameInstance())
	{
		CoreSubsystem = GI->GetSubsystem<UFQCoreSubsystem>();
	}

	SdlInput.Initialize();

	// Spawn our Octopath HD-2D / Classic 2D dual-mode renderer actor and lock view target to it
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	RendererActor = GetWorld()->SpawnActor<AFQWorldRendererActor>(AFQWorldRendererActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
	if (RendererActor)
	{
		RendererActor->InitializeRenderer(CoreSubsystem.Get());
		SetViewTarget(RendererActor);
	}

	// Mount ultrawide Slate HUD + Toggleable Multi-Touch Overlay + Settings Menu
	if (GEngine && GEngine->GameViewport)
	{
		OverlayWidget = SNew(SFQOverlayWidget)
			.OnSettingsChanged(FFQOnSettingsChanged::CreateUObject(this, &AFQPlayerController::ApplyUpdatedSettings))
			.OnHardReset(FFQOnHardReset::CreateUObject(this, &AFQPlayerController::TriggerHardReset))
			.OnCloseMenu(FFQOnCloseMenu::CreateUObject(this, &AFQPlayerController::ToggleSettingsMenu))
			.OnToggleMenu(FFQOnToggleMenu::CreateUObject(this, &AFQPlayerController::ToggleSettingsMenu));

		GEngine->GameViewport->AddViewportWidgetContent(SNew(SWeakWidget).PossiblyNullContent(OverlayWidget.ToSharedRef()), 50);
	}

#if PLATFORM_ANDROID || PLATFORM_IOS
	{
		FInputModeGameAndUI MobileMode;
		MobileMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		MobileMode.SetHideCursorDuringCapture(false);
		SetInputMode(MobileMode);
	}
	ShowToast(TEXT("Fester's Quest 2.5D | Tap SETTINGS or Back+Start for Settings & Touch Toggle"), 6.0f);
#elif FQ_DEV_BUILD
	ShowToast(TEXT("[DEV BUILD] F9/N/L3: Noclip | F10/G/LB+L3: God Mode | F1: Settings | F2: 2.5D/2D"), 8.0f);
#else
	ShowToast(TEXT("Fester's Quest 2.5D | F1: Settings | F2: 2.5D/2D | [/]: Tilt | F3: Filter | C/R4: Turbo"), 6.0f);
#endif
}

void AFQPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (OverlayWidget.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveAllViewportWidgets();
		OverlayWidget.Reset();
	}
	SdlInput.Shutdown();
	Super::EndPlay(EndPlayReason);
}

void AFQPlayerController::ShowToast(const FString& Message, float DurationSec)
{
	ActiveToast = Message;
	ToastTimer = DurationSec;
}

void AFQPlayerController::ToggleSettingsMenu()
{
	bSettingsMenuOpen = !bSettingsMenuOpen;
#if PLATFORM_ANDROID || PLATFORM_IOS
	bShowMouseCursor = false;
	FInputModeGameAndUI MobileMode;
	MobileMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	MobileMode.SetHideCursorDuringCapture(false);
	SetInputMode(MobileMode);
#else
	bShowMouseCursor = bSettingsMenuOpen;
	if (bSettingsMenuOpen)
	{
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(Mode);
	}
	else
	{
		SetInputMode(FInputModeGameOnly());
	}
#endif
}

void AFQPlayerController::ApplyUpdatedSettings(const FFQSettings& NewSettings)
{
	if (UFQCoreSubsystem* Core = CoreSubsystem.Get())
	{
		Core->ApplySettings(NewSettings);
	}
}

void AFQPlayerController::TriggerHardReset()
{
	if (UFQCoreSubsystem* Core = CoreSubsystem.Get())
	{
		Core->HardReset();
		if (bSettingsMenuOpen) ToggleSettingsMenu();
		ShowToast(TEXT("Hard Reset — New One-Life Run Started"), 3.0f);
	}
}

void AFQPlayerController::PollKeyboardInput(uint8& InOutButtons, uint8& InOutTurboMask)
{
	if (IsInputKeyDown(EKeys::Up) || IsInputKeyDown(EKeys::W))    InOutButtons |= FQ_BTN_UP;
	if (IsInputKeyDown(EKeys::Down) || IsInputKeyDown(EKeys::S))  InOutButtons |= FQ_BTN_DOWN;
	if (IsInputKeyDown(EKeys::Left) || IsInputKeyDown(EKeys::A))  InOutButtons |= FQ_BTN_LEFT;
	if (IsInputKeyDown(EKeys::Right) || IsInputKeyDown(EKeys::D)) InOutButtons |= FQ_BTN_RIGHT;

	if (IsInputKeyDown(EKeys::Z) || IsInputKeyDown(EKeys::J))     InOutButtons |= FQ_BTN_B;
	if (IsInputKeyDown(EKeys::X) || IsInputKeyDown(EKeys::K))     InOutButtons |= FQ_BTN_A;
	if (IsInputKeyDown(EKeys::Enter))                             InOutButtons |= FQ_BTN_START;
	if (IsInputKeyDown(EKeys::RightShift) || IsInputKeyDown(EKeys::SpaceBar)) InOutButtons |= FQ_BTN_SELECT;

	// Dedicated Hold-to-Turbo Fire keys
	if (IsInputKeyDown(EKeys::C) || IsInputKeyDown(EKeys::L) || IsInputKeyDown(EKeys::LeftShift))
	{
		InOutTurboMask |= FQ_BTN_B;
	}
}

void AFQPlayerController::PollNativeGamepadInput(
	uint8& InOutButtons,
	uint8& InOutTurboMask,
	bool& bOutToggleMenu,
	bool& bOutToggleVisualMode,
	bool& bOutCycleFilter,
	bool& bOutToggleTurboB)
{
	bOutToggleMenu = false;
	bOutToggleVisualMode = false;
	bOutCycleFilter = false;
	bOutToggleTurboB = false;

	uint8 PadButtons = 0;
	uint8 PadTurbo = 0;

	if (IsInputKeyDown(EKeys::Gamepad_DPad_Up))    PadButtons |= FQ_BTN_UP;
	if (IsInputKeyDown(EKeys::Gamepad_DPad_Down))  PadButtons |= FQ_BTN_DOWN;
	if (IsInputKeyDown(EKeys::Gamepad_DPad_Left))  PadButtons |= FQ_BTN_LEFT;
	if (IsInputKeyDown(EKeys::Gamepad_DPad_Right)) PadButtons |= FQ_BTN_RIGHT;

	const float LX = GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
	const float LY = GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
	if (LX < -0.35f) PadButtons |= FQ_BTN_LEFT;
	if (LX >  0.35f) PadButtons |= FQ_BTN_RIGHT;
	if (LY >  0.35f) PadButtons |= FQ_BTN_UP;
	if (LY < -0.35f) PadButtons |= FQ_BTN_DOWN;

	// Standard NES mapping matching SDL3 stack: X/B = Shoot (NES B), A = Use Item (NES A)
	if (IsInputKeyDown(EKeys::Gamepad_FaceButton_Left) || IsInputKeyDown(EKeys::Gamepad_FaceButton_Right))
	{
		PadButtons |= FQ_BTN_B;
	}
	if (IsInputKeyDown(EKeys::Gamepad_FaceButton_Bottom))
	{
		PadButtons |= FQ_BTN_A;
	}
	if (IsInputKeyDown(EKeys::Gamepad_Special_Right))
	{
		PadButtons |= FQ_BTN_START;
	}
	if (IsInputKeyDown(EKeys::Gamepad_Special_Left))
	{
		PadButtons |= FQ_BTN_SELECT;
	}

	// Hold-to-Turbo Fire: Y / RB / RT
	if (IsInputKeyDown(EKeys::Gamepad_FaceButton_Top) ||
		IsInputKeyDown(EKeys::Gamepad_RightShoulder) ||
		GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis) > 0.5f)
	{
		PadTurbo |= FQ_BTN_B;
	}

	// Shortcuts on Android / UE Native Gamepads
	const bool bMenuCombo = IsInputKeyDown(EKeys::Gamepad_Special_Left) && IsInputKeyDown(EKeys::Gamepad_Special_Right);
	if ((bMenuCombo && !bPrevNativeMenuCombo) || WasInputKeyJustPressed(EKeys::Android_Back))
	{
		bOutToggleMenu = true;
	}
	bPrevNativeMenuCombo = bMenuCombo;

	if (IsInputKeyDown(EKeys::Gamepad_LeftShoulder) && WasInputKeyJustPressed(EKeys::Gamepad_RightShoulder))
	{
		bOutToggleVisualMode = true;
	}
	if (WasInputKeyJustPressed(EKeys::Gamepad_RightThumbstick))
	{
		bOutCycleFilter = true;
	}
	if (WasInputKeyJustPressed(EKeys::Gamepad_LeftThumbstick))
	{
		bOutToggleTurboB = true;
	}

	if (PadButtons != 0 || PadTurbo != 0 || bOutToggleMenu || bOutToggleVisualMode || bOutCycleFilter || bOutToggleTurboB)
	{
		bNativeGamepadActive = true;
	}

	InOutButtons |= PadButtons;
	InOutTurboMask |= PadTurbo;
}

void AFQPlayerController::HandleShortcutKeys()
{
	UFQCoreSubsystem* Core = CoreSubsystem.Get();
	if (!Core) return;

	if (WasInputKeyJustPressed(EKeys::F1) || WasInputKeyJustPressed(EKeys::Escape))
	{
		ToggleSettingsMenu();
		return;
	}

	FFQSettings S = Core->GetSettings();
	bool bDirty = false;

	if (WasInputKeyJustPressed(EKeys::F2))
	{
		S.VisualMode = (S.VisualMode == EFQVisualMode::OctopathHD2D) ? EFQVisualMode::Classic2D : EFQVisualMode::OctopathHD2D;
		if (S.VisualMode == EFQVisualMode::OctopathHD2D && S.CameraTiltDegrees <= 0.05f)
		{
			S.CameraTiltDegrees = 13.5f;
		}
		bDirty = true;
		ShowToast(S.VisualMode == EFQVisualMode::OctopathHD2D ? TEXT("Visual Mode: 2.5D") : TEXT("Visual Mode: Faithful 2D (No 3D Effects)"));
	}
	if (WasInputKeyJustPressed(EKeys::LeftBracket))
	{
		S.CameraTiltDegrees = FMath::Clamp(S.CameraTiltDegrees - 2.5f, 0.0f, 35.0f);
		bDirty = true;
		ShowToast(S.CameraTiltDegrees <= 0.05f
			? TEXT("Camera Tilt: 0.0 deg (Faithful 2D — No 3D Effects)")
			: FString::Printf(TEXT("Camera Tilt: %.1f deg"), S.CameraTiltDegrees));
	}
	if (WasInputKeyJustPressed(EKeys::RightBracket))
	{
		S.CameraTiltDegrees = FMath::Clamp(S.CameraTiltDegrees + 2.5f, 0.0f, 35.0f);
		bDirty = true;
		ShowToast(FString::Printf(TEXT("Camera Tilt: %.1f deg"), S.CameraTiltDegrees));
	}
	if (WasInputKeyJustPressed(EKeys::F3))
	{
		S.FilterPreset = static_cast<EFQFilterPreset>((static_cast<uint8>(S.FilterPreset) + 1) % 6);
		bDirty = true;
		ShowToast(TEXT("Cycled Graphical Filter"));
	}
	if (WasInputKeyJustPressed(EKeys::F4))
	{
		S.AspectMode = static_cast<EFQAspectMode>((static_cast<uint8>(S.AspectMode) + 1) % 5);
		bDirty = true;
		ShowToast(TEXT("Cycled Aspect / Ultrawide Mode"));
	}
	if (WasInputKeyJustPressed(EKeys::F5))
	{
		S.bTurboToggleB = !S.bTurboToggleB;
		bDirty = true;
		ShowToast(S.bTurboToggleB ? TEXT("Turbo Fire Toggle: ON") : TEXT("Turbo Fire Toggle: OFF"));
	}
#if FQ_DEV_BUILD
	if (WasInputKeyJustPressed(EKeys::F9) || WasInputKeyJustPressed(EKeys::N))
	{
		const bool bNext = !Core->IsDevNoclipEnabled();
		Core->SetDevNoclip(bNext);
		ShowToast(bNext ? TEXT("[DEV] Noclip: ON (Walk Through Walls)") : TEXT("[DEV] Noclip: OFF"), 3.0f);
	}
	if (WasInputKeyJustPressed(EKeys::F10) || WasInputKeyJustPressed(EKeys::G))
	{
		const bool bNext = !Core->IsDevGodModeEnabled();
		Core->SetDevGodMode(bNext);
		ShowToast(bNext ? TEXT("[DEV] God Mode: ON (Invincible)") : TEXT("[DEV] God Mode: OFF"), 3.0f);
	}
#endif
	if (WasInputKeyJustPressed(EKeys::R) && (IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl)))
	{
		TriggerHardReset();
		return;
	}

	if (bDirty)
	{
		Core->ApplySettings(S);
	}
}

void AFQPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	if (ToastTimer > 0.0f)
	{
		ToastTimer -= DeltaTime;
		if (ToastTimer <= 0.0f)
		{
			ActiveToast.Empty();
		}
	}

	HandleShortcutKeys();

	UFQCoreSubsystem* Core = CoreSubsystem.Get();
	if (!Core) return;

	// Poll standalone SDL 3.4.22 (Windows/Desktop Steam Controller 2026 + all gamepads),
	// UE5 Native Gamepad (Android Bluetooth/USB/Handheld controllers), Keyboard, and Multi-Touch Overlay.
	const FFQSettings& CurSettings = Core->GetSettings();
	const FFQGamepadPollResult PadRes = SdlInput.Poll(CurSettings.bEnableSteamControllerGyro);

	uint8 CombinedButtons = PadRes.NesButtons;
	uint8 CombinedTurbo   = PadRes.TurboHoldMask;

	bool bNativeToggleMenu = false;
	bool bNativeToggleVisualMode = false;
	bool bNativeCycleFilter = false;
	bool bNativeToggleTurboB = false;
	if (!PadRes.bControllerConnected)
	{
		PollNativeGamepadInput(
			CombinedButtons, CombinedTurbo,
			bNativeToggleMenu, bNativeToggleVisualMode, bNativeCycleFilter, bNativeToggleTurboB);
	}

	if (PadRes.bToggleSettings || bNativeToggleMenu)
	{
		ToggleSettingsMenu();
	}
	if (PadRes.bToggleVisualMode || bNativeToggleVisualMode)
	{
		FFQSettings S = CurSettings;
		S.VisualMode = (S.VisualMode == EFQVisualMode::OctopathHD2D) ? EFQVisualMode::Classic2D : EFQVisualMode::OctopathHD2D;
		if (S.VisualMode == EFQVisualMode::OctopathHD2D && S.CameraTiltDegrees <= 0.05f)
		{
			S.CameraTiltDegrees = 13.5f;
		}
		Core->ApplySettings(S);
		ShowToast(S.VisualMode == EFQVisualMode::OctopathHD2D ? TEXT("Visual Mode: 2.5D") : TEXT("Visual Mode: Faithful 2D (No 3D Effects)"));
	}
	if (PadRes.bCycleTiltAngle)
	{
		FFQSettings S = CurSettings;
		if (S.CameraTiltDegrees < 8.0f)       S.CameraTiltDegrees = 13.5f;
		else if (S.CameraTiltDegrees < 18.0f) S.CameraTiltDegrees = 22.0f;
		else if (S.CameraTiltDegrees < 28.0f) S.CameraTiltDegrees = 32.0f;
		else                                  S.CameraTiltDegrees = 0.0f;
		Core->ApplySettings(S);
		ShowToast(S.CameraTiltDegrees <= 0.05f
			? TEXT("Camera Tilt: 0.0 deg (Faithful 2D — No 3D Effects)")
			: FString::Printf(TEXT("Camera Tilt: %.1f deg"), S.CameraTiltDegrees));
	}
	if (PadRes.bCycleFilter || bNativeCycleFilter)
	{
		FFQSettings S = CurSettings;
		S.FilterPreset = static_cast<EFQFilterPreset>((static_cast<uint8>(S.FilterPreset) + 1) % 6);
		Core->ApplySettings(S);
		ShowToast(TEXT("Cycled Graphical Filter"));
	}
	if (PadRes.bToggleTurboB || bNativeToggleTurboB)
	{
		FFQSettings S = CurSettings;
		S.bTurboToggleB = !S.bTurboToggleB;
		Core->ApplySettings(S);
		ShowToast(S.bTurboToggleB ? TEXT("Turbo Fire Toggle: ON") : TEXT("Turbo Fire Toggle: OFF"));
	}
#if FQ_DEV_BUILD
	if (PadRes.bDevToggleNoclip)
	{
		const bool bNext = !Core->IsDevNoclipEnabled();
		Core->SetDevNoclip(bNext);
		ShowToast(bNext ? TEXT("[DEV] Noclip: ON (Walk Through Walls)") : TEXT("[DEV] Noclip: OFF"), 3.0f);
	}
	if (PadRes.bDevToggleGodMode)
	{
		const bool bNext = !Core->IsDevGodModeEnabled();
		Core->SetDevGodMode(bNext);
		ShowToast(bNext ? TEXT("[DEV] God Mode: ON (Invincible)") : TEXT("[DEV] God Mode: OFF"), 3.0f);
	}
#endif

	PollKeyboardInput(CombinedButtons, CombinedTurbo);

	if (OverlayWidget.IsValid())
	{
		uint8 TouchButtons = 0;
		uint8 TouchTurbo = 0;
		OverlayWidget->PollTouchInput(TouchButtons, TouchTurbo);
		CombinedButtons |= TouchButtons;
		CombinedTurbo   |= TouchTurbo;
	}

	// Full Gamepad / Steam Controller + Keyboard navigation when Settings Menu is open
	if (bSettingsMenuOpen && OverlayWidget.IsValid())
	{
		const uint8 JustPressed = CombinedButtons & static_cast<uint8>(~PrevMenuButtons);
		const int32 DeltaRow = ((JustPressed & FQ_BTN_DOWN) ? 1 : 0) - ((JustPressed & FQ_BTN_UP) ? 1 : 0);
		const int32 DeltaAdj = ((JustPressed & FQ_BTN_RIGHT) ? 1 : 0) - ((JustPressed & FQ_BTN_LEFT) ? 1 : 0);
		const bool bActivate = ((JustPressed & (FQ_BTN_A | FQ_BTN_START)) != 0);
		const bool bCancel   = ((JustPressed & FQ_BTN_B) != 0);
		if (bCancel)
		{
			ToggleSettingsMenu();
		}
		else if (DeltaRow != 0 || DeltaAdj != 0 || bActivate)
		{
			OverlayWidget->NavigateMenu(DeltaRow, DeltaAdj, bActivate);
		}
		PrevMenuButtons = CombinedButtons;
	}
	else
	{
		PrevMenuButtons = CombinedButtons;
	}

	const int32 Stepped = Core->TickSimulation(DeltaTime, CombinedButtons, CombinedTurbo, bSettingsMenuOpen);
	const FqFrameSnapshot& Snap = Core->GetLatestSnapshot();

	if (Stepped > 0 && Snap.game.event_flags != FQ_EVT_NONE)
	{
		SdlInput.TriggerHapticEvent(Snap.game.event_flags, Core->GetSettings().bEnableHDHaptics);
	}

	if (RendererActor && Core->IsRomLoaded())
	{
		RendererActor->RefreshFromSnapshot(Snap, Core->GetSettings(), PadRes.GyroLookDelta, DeltaTime);
	}

	if (OverlayWidget.IsValid())
	{
		FString DisplayToast = ActiveToast;
#if FQ_DEV_BUILD
		if (DisplayToast.IsEmpty())
		{
			const bool bNC = Core->IsDevNoclipEnabled();
			const bool bGM = Core->IsDevGodModeEnabled();
			if (bNC && bGM)      DisplayToast = TEXT("[DEV] NOCLIP + GOD MODE ON");
			else if (bNC)        DisplayToast = TEXT("[DEV] NOCLIP ON (F9/N/L3)");
			else if (bGM)        DisplayToast = TEXT("[DEV] GOD MODE ON (F10/G/LB+L3)");
		}
#endif
		FString ControllerDesc = SdlInput.GetStatusSummary();
		if (!PadRes.bControllerConnected && bNativeGamepadActive)
		{
			ControllerDesc = TEXT("Android / Native Gamepad");
		}
		else if (!PadRes.bControllerConnected && Core->GetSettings().bShowTouchControls)
		{
			ControllerDesc = TEXT("Touch Controls + Gamepad Ready");
		}

		OverlayWidget->UpdateLiveStatus(
			Core->GetSettings(),
			Snap.game.health_pips,
			Snap.game.mode,
			bSettingsMenuOpen,
			ControllerDesc,
			DisplayToast,
			Core->GetVanillaHudTexture(),
			Core->GetCoreErrorMessage());
	}
}
