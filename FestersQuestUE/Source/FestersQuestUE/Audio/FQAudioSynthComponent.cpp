#include "Audio/FQAudioSynthComponent.h"
#include "Core/FQCoreSubsystem.h"

void UFQAudioSynthComponent::SetCoreSubsystem(UFQCoreSubsystem* InSubsystem)
{
	CoreSubsystem = InSubsystem;
}

bool UFQAudioSynthComponent::Init(int32& SampleRate)
{
	NumChannels = 1;
	OutputSampleRate = (SampleRate > 0) ? SampleRate : 48000;
	SampleRate = OutputSampleRate;
	FracPos = 0.0;
	PrevSample = 0.0f;
	CurrSample = 0.0f;
	bHasPrimedSample = false;
	return true;
}

int32 UFQAudioSynthComponent::OnGenerateAudio(float* OutAudio, int32 NumSamples)
{
	UFQCoreSubsystem* Sub = CoreSubsystem.Get();
	if (!Sub)
	{
		FMemory::Memzero(OutAudio, sizeof(float) * NumSamples);
		return NumSamples;
	}

	// Dynamic fractional drift compensation keeps buffer latency centered around ~1600 samples (~33ms)
	// so the 60.0988 Hz NES clock never crackles or drifts on 60/120/144/240 Hz monitors.
	const int32 Queued = Sub->GetQueuedAudioSamples();
	const double BaseRatio = 48000.0 / static_cast<double>(OutputSampleRate);
	const double TargetFill = 1600.0;
	const double Error = FMath::Clamp((static_cast<double>(Queued) - TargetFill) / 8000.0, -0.005, 0.005);
	const double StepRatio = BaseRatio * (1.0 + Error);

	for (int32 i = 0; i < NumSamples; ++i)
	{
		if (!bHasPrimedSample)
		{
			int16 S = 0;
			if (Sub->PopAudioSample(S))
			{
				PrevSample = static_cast<float>(S) / 32768.0f;
				CurrSample = PrevSample;
				bHasPrimedSample = true;
			}
			else
			{
				OutAudio[i] = 0.0f;
				continue;
			}
		}

		FracPos += StepRatio;
		while (FracPos >= 1.0)
		{
			FracPos -= 1.0;
			PrevSample = CurrSample;
			int16 S = 0;
			if (Sub->PopAudioSample(S))
			{
				CurrSample = static_cast<float>(S) / 32768.0f;
			}
			else
			{
				// Graceful decay on rare underrun instead of harsh pop
				CurrSample *= 0.96f;
				break;
			}
		}

		OutAudio[i] = FMath::Lerp(PrevSample, CurrSample, static_cast<float>(FracPos));
	}

	return NumSamples;
}
