#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/FQTypes.h"
#include "fq_core.h"
#include "FQWorldRendererActor.generated.h"

class UCameraComponent;
class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UMaterialInstanceDynamic;
class UPointLightComponent;
class UPostProcessComponent;
class UProceduralMeshComponent;
class USkyLightComponent;
class UFQAudioSynthComponent;
class UFQCoreSubsystem;

/**
 * Dual-mode renderer for Fester's Quest inside Unreal Engine 5.9:
 *  - Octopath-Style HD-2D Mode: Extruded 2.5D terrain built directly from the game's live CHR tiles,
 *    selectable subtle-default camera tilt (0-35 deg), zero-flicker shadow-casting sprite cards,
 *    dynamic moonlight + muzzle flash lighting + volumetric fog + tilt-shift DoF,
 *    and true 3D UE5 corridor rendering inside buildings.
 *  - Classic 2D Mode: Crisp flicker-free 256x240 (or 2x ScaleFX/xBRZ) plane with CRT / Retro post-process filters.
 *  - Ultrawide support up to 32:9.
 */
UCLASS()
class FESTERSQUESTUE_API AFQWorldRendererActor : public AActor
{
	GENERATED_BODY()

public:
	AFQWorldRendererActor();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	void InitializeRenderer(UFQCoreSubsystem* InCoreSubsystem);
	void RefreshFromSnapshot(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings, const FVector2D& GyroLookDelta, float DeltaSeconds);

	UCameraComponent* GetActiveCamera() const { return MainCamera; }

private:
	void LoadMaterials();
	void UpdateCameraAndUltrawide(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings, const FVector2D& GyroLookDelta, float DeltaSeconds);
	void UpdatePostProcessAndFilters(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings);
	void BuildClassic2DQuad();
	void BuildHD2DTopDownGeometry(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings);
	void BuildHD2D3DCorridorGeometry(const FqFrameSnapshot& Snapshot);
	void BuildSpriteCardsGeometry(const FqFrameSnapshot& Snapshot, float TiltDegrees, bool bCorridor3D);

	// Helper to emit a textured quad into procedural mesh buffers
	static void AppendQuad(
		TArray<FVector>& Verts, TArray<int32>& Tris, TArray<FVector>& Normals,
		TArray<FVector2D>& UVs, TArray<FLinearColor>& Colors,
		const FVector& V0, const FVector& V1, const FVector& V2, const FVector& V3,
		const FVector& Normal, const FVector2D& UVMin, const FVector2D& UVMax,
		const FLinearColor& Tint, bool bFlipU = false, bool bFlipV = false);

	// Helper to emit a smooth-shaded quad with per-vertex normals (for cylindrical pillars & pipes)
	static void AppendSmoothQuad(
		TArray<FVector>& Verts, TArray<int32>& Tris, TArray<FVector>& Normals,
		TArray<FVector2D>& UVs, TArray<FLinearColor>& Colors,
		const FVector& V0, const FVector& V1, const FVector& V2, const FVector& V3,
		const FVector& N0, const FVector& N1, const FVector& N2, const FVector& N3,
		const FVector2D& UVMin, const FVector2D& UVMax, const FLinearColor& Tint);

	// Compute UV box in our 1024x256 (or 2048x512) live CHR atlas
	static void GetAtlasTileUV(int32 PpuTileIdx, int32 PaletteSet0To7, FVector2D& OutMin, FVector2D& OutMax);
	// Compute UV box in our 256x128 alpha-masked foliage atlas
	static void GetFoliageTileUV(int32 PpuTileIdx, FVector2D& OutMin, FVector2D& OutMax);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> MainCamera;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> WorldTileMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> FoliageCardMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> SpriteCardMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> Classic2DPlaneMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> Faithful2DWidePlaneMesh;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UDirectionalLightComponent> MoonLight;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UDirectionalLightComponent> FillLight;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UPointLightComponent> DynamicActionLight;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UExponentialHeightFogComponent> AtmosphereFog;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UPostProcessComponent> PostProcessComp;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UFQAudioSynthComponent> AudioSynthComp;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> HD2DTileMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FoliageCardMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> SpriteCardMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Classic2DMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Classic2DWideMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> PostProcessFilterMID;

	TWeakObjectPtr<UFQCoreSubsystem> CoreSubsystem;

	float SmoothedTiltDeg = 13.5f;
	float MuzzleFlashIntensity = 0.0f;
	FVector2D SmoothedGyroOffset = FVector2D::ZeroVector;
	FVector SmoothedPlayerLightLoc = FVector(0.0f, 0.0f, 96.0f);
	bool bMaterialsInitialized = false;

	// Track last built NES frame / visual settings so ProceduralMeshes are ONLY rebuilt when needed
	uint64 LastBuiltFrameIndex = UINT64_MAX;
	EFQVisualMode LastBuiltVisualMode = EFQVisualMode::OctopathHD2D;
	bool LastBuiltUseHD2D = false;
	int32 LastAppliedAAMethod = -1;
	bool LastBuiltExpandedCulling = false;
	float LastBuiltTiltDeg = -1.0f;
	uint8 LastBuiltGameMode = 255;

	// Reusable mesh buffers to avoid per-frame heap churn
	TArray<FVector> TileVerts;
	TArray<int32> TileTris;
	TArray<FVector> TileNormals;
	TArray<FVector2D> TileUVs;
	TArray<FLinearColor> TileColors;

	TArray<FVector> FolVerts;
	TArray<int32> FolTris;
	TArray<FVector> FolNormals;
	TArray<FVector2D> FolUVs;
	TArray<FLinearColor> FolColors;

	TArray<FVector> SprVerts;
	TArray<int32> SprTris;
	TArray<FVector> SprNormals;
	TArray<FVector2D> SprUVs;
	TArray<FLinearColor> SprColors;
};
