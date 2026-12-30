#include "Core/FQGameMode.h"
#include "Core/FQPlayerController.h"

AFQGameMode::AFQGameMode()
{
	PlayerControllerClass = AFQPlayerController::StaticClass();
	DefaultPawnClass = nullptr;
}
