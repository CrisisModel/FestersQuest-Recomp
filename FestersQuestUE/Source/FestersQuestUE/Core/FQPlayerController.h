#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Core/FQTypes.h"
#include "Input/FQSDL3InputManager.h"
#include "FQPlayerController.generated.h"

class AFQWorldRendererActor;
class SFQOverlayWidget;
class UFQCoreSubsystem;

UCLASS()
class FESTERSQUESTUE_API AFQPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AFQPlayerController();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void PlayerTick(float DeltaTime) override;

private:
	void PollKeyboardInput(uint8& InOutButtons, uint8& InOutTurboMask);
	void PollNativeGamepadInput(uint8& InOutButtons, uint8& InOutTurboMask, bool& bOutToggleMenu, bool& bOutToggleVisualMode, bool& bOutCycleFilter, bool& bOutToggleTurboB);
	void HandleShortcutKeys();
	void ToggleSettingsMenu();
	void ApplyUpdatedSettings(const FFQSettings& NewSettings);
	void TriggerHardReset();
	void ShowToast(const FString& Message, float DurationSec = 3.0f);

	UPROPERTY(Transient)
	TObjectPtr<AFQWorldRendererActor> RendererActor = nullptr;

	TWeakObjectPtr<UFQCoreSubsystem> CoreSubsystem;
	FFQSDL3InputManager SdlInput;
	TSharedPtr<SFQOverlayWidget> OverlayWidget;

	bool bSettingsMenuOpen = false;
	bool bPrevNativeMenuCombo = false;
	bool bNativeGamepadActive = false;
	uint8 PrevMenuButtons = 0;
	FString ActiveToast;
	float ToastTimer = 0.0f;
};
