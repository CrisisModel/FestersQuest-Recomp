#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "FQAssetGeneratorCommandlet.generated.h"

/**
 * Generates and saves the compiled UE 5.9 Materials (HD-2D Tile, Masked Lit Sprite Card,
 * Classic 2D Unlit, and CRT/Retro Post-Process Filter) plus the default Main.umap level.
 */
UCLASS()
class FESTERSQUESTUE_API UFQAssetGeneratorCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UFQAssetGeneratorCommandlet();
	virtual int32 Main(const FString& Params) override;
};
