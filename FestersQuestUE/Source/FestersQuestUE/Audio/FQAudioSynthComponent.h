#pragma once

#include "CoreMinimal.h"
#include "Components/SynthComponent.h"
#include "FQAudioSynthComponent.generated.h"

class UFQCoreSubsystem;

/**
 * Lock-free, drift-compensated audio synth component streaming 48 kHz band-limited
 * NES APU + Sunsoft DPCM slap-bass PCM directly from FestersQuestCore.
 */
UCLASS(ClassGroup = Synth, meta = (BlueprintSpawnableComponent))
class FESTERSQUESTUE_API UFQAudioSynthComponent : public USynthComponent
{
	GENERATED_BODY()

public:
	void SetCoreSubsystem(UFQCoreSubsystem* InSubsystem);

protected:
	virtual bool Init(int32& SampleRate) override;
	virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override;

private:
	TWeakObjectPtr<UFQCoreSubsystem> CoreSubsystem;
	int32 OutputSampleRate = 48000;
	double FracPos = 0.0;
	float PrevSample = 0.0f;
	float CurrSample = 0.0f;
	bool bHasPrimedSample = false;
};
