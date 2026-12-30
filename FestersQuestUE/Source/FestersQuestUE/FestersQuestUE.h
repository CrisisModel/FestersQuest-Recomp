#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogFestersQuest, Log, All);

class FFestersQuestUEModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void* FqCoreDllHandle = nullptr;
	void* Sdl3DllHandle   = nullptr;
};
