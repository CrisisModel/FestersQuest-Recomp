#include "Render/FQWorldRendererActor.h"
#include "FestersQuestUE.h"
#include "Audio/FQAudioSynthComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyLightComponent.h"
#include "Core/FQCoreSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

static constexpr float FQ_PX_SCALE = 4.0f;    // 1 NES pixel = 4 cm -> 8x8 tile = 32x32 cm
static constexpr float FQ_TILE_SIZE = 32.0f;
static const TArray<FProcMeshTangent> GEmptyProcTangents;

AFQWorldRendererActor::AFQWorldRendererActor()
{
	PrimaryActorTick.bCanEverTick = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	MainCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("MainCamera"));
	MainCamera->SetupAttachment(Root);
	MainCamera->FieldOfView = 45.0f;
	MainCamera->bConstrainAspectRatio = false;
	MainCamera->bOverrideAspectRatioAxisConstraint = true;
	MainCamera->AspectRatioAxisConstraint = EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV;

	WorldTileMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WorldTileMesh"));
	WorldTileMesh->SetupAttachment(Root);
	WorldTileMesh->SetCastShadow(true);
	WorldTileMesh->bUseAsyncCooking = false;

	FoliageCardMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("FoliageCardMesh"));
	FoliageCardMesh->SetupAttachment(Root);
	FoliageCardMesh->SetCastShadow(true);
	FoliageCardMesh->bUseAsyncCooking = false;

	SpriteCardMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SpriteCardMesh"));
	SpriteCardMesh->SetupAttachment(Root);
	SpriteCardMesh->SetCastShadow(true);
	SpriteCardMesh->bUseAsyncCooking = false;

	Classic2DPlaneMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Classic2DPlaneMesh"));
	Classic2DPlaneMesh->SetupAttachment(Root);
	Classic2DPlaneMesh->SetCastShadow(false);
	Classic2DPlaneMesh->bUseAsyncCooking = false;

	Faithful2DWidePlaneMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Faithful2DWidePlaneMesh"));
	Faithful2DWidePlaneMesh->SetupAttachment(Root);
	Faithful2DWidePlaneMesh->SetCastShadow(false);
	Faithful2DWidePlaneMesh->bUseAsyncCooking = false;

	// High 11:00 AM western overhead sunlight (Pitch -70 deg, Yaw +90 deg -> 20 deg off zenith from due West!):
	// Casts short, grounded eastward shadows directly beneath/beside sprites, houses, walls & props without long low-sun streaks.
	MoonLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("MoonLight"));
	MoonLight->SetupAttachment(Root);
	MoonLight->SetRelativeRotation(FRotator(-70.0f, 90.0f, 0.0f));
	MoonLight->SetIntensity(2.05f);
	MoonLight->SetLightColor(FLinearColor(0.98f, 0.99f, 1.0f));
	MoonLight->SetCastShadows(true);
	MoonLight->DynamicShadowDistanceMovableLight = 5800.0f;
	MoonLight->DynamicShadowCascades = 2;
	MoonLight->ShadowBias = 0.45f;
	MoonLight->ShadowSlopeBias = 0.65f;

	// Soft overhead-south sky bounce fill so strictly vertical South/East faces stay subtly readable while preserving crisp West->East contrast
	FillLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("FillLight"));
	FillLight->SetupAttachment(Root);
	FillLight->SetRelativeRotation(FRotator(-62.0f, -35.0f, 0.0f));
	FillLight->SetIntensity(0.66f);
	FillLight->SetLightColor(FLinearColor(0.78f, 0.84f, 0.98f));
	FillLight->SetCastShadows(false);

	// Grounded warm lantern + punchy muzzle flash (shadowless so moving never strobes wall shadows)
	DynamicActionLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("DynamicActionLight"));
	DynamicActionLight->SetupAttachment(Root);
	DynamicActionLight->SetIntensity(0.0f);
	DynamicActionLight->SetAttenuationRadius(380.0f);
	DynamicActionLight->bUseInverseSquaredFalloff = false;
	DynamicActionLight->LightFalloffExponent = 2.4f;
	DynamicActionLight->SetLightColor(FLinearColor(1.0f, 0.84f, 0.56f));
	DynamicActionLight->SetCastShadows(false);

	AtmosphereFog = CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("AtmosphereFog"));
	AtmosphereFog->SetupAttachment(Root);
	AtmosphereFog->SetFogDensity(0.0008f);
	AtmosphereFog->SetFogInscatteringColor(FLinearColor(0.015f, 0.022f, 0.042f));
	AtmosphereFog->SetStartDistance(1280.0f);

	PostProcessComp = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcessComp"));
	PostProcessComp->SetupAttachment(Root);
	PostProcessComp->bUnbound = true;

	AudioSynthComp = CreateDefaultSubobject<UFQAudioSynthComponent>(TEXT("AudioSynthComp"));
	AudioSynthComp->SetupAttachment(Root);
	AudioSynthComp->bAutoActivate = true;
}

void AFQWorldRendererActor::BeginPlay()
{
	Super::BeginPlay();
	BuildClassic2DQuad();
}

void AFQWorldRendererActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
}

void AFQWorldRendererActor::InitializeRenderer(UFQCoreSubsystem* InCoreSubsystem)
{
	CoreSubsystem = InCoreSubsystem;
	LoadMaterials();
	if (AudioSynthComp && InCoreSubsystem)
	{
		AudioSynthComp->SetCoreSubsystem(InCoreSubsystem);
		AudioSynthComp->Start();
	}
}

void AFQWorldRendererActor::LoadMaterials()
{
	if (bMaterialsInitialized) return;
	bMaterialsInitialized = true;

	auto TryCreateMID = [this](const TCHAR* AssetPath, const TCHAR* FallbackPath) -> UMaterialInstanceDynamic*
	{
		UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, AssetPath);
		if (!Mat && FallbackPath)
		{
			Mat = LoadObject<UMaterialInterface>(nullptr, FallbackPath);
		}
		return Mat ? UMaterialInstanceDynamic::Create(Mat, this) : nullptr;
	};

	HD2DTileMID          = TryCreateMID(TEXT("/Game/Materials/M_FQ_HD2DTile.M_FQ_HD2DTile"), TEXT("/Paper2D/OpaqueLitSpriteMaterial.OpaqueLitSpriteMaterial"));
	FoliageCardMID       = TryCreateMID(TEXT("/Game/Materials/M_FQ_SpriteCard.M_FQ_SpriteCard"), TEXT("/Paper2D/MaskedLitSpriteMaterial.MaskedLitSpriteMaterial"));
	SpriteCardMID        = TryCreateMID(TEXT("/Game/Materials/M_FQ_SpriteCard.M_FQ_SpriteCard"), TEXT("/Paper2D/MaskedLitSpriteMaterial.MaskedLitSpriteMaterial"));
	Classic2DMID         = TryCreateMID(TEXT("/Game/Materials/M_FQ_Classic2D.M_FQ_Classic2D"), TEXT("/Paper2D/OpaqueUnlitSpriteMaterial.OpaqueUnlitSpriteMaterial"));
	Classic2DWideMID     = TryCreateMID(TEXT("/Game/Materials/M_FQ_Classic2D.M_FQ_Classic2D"), TEXT("/Paper2D/OpaqueUnlitSpriteMaterial.OpaqueUnlitSpriteMaterial"));
	PostProcessFilterMID = TryCreateMID(TEXT("/Game/Materials/M_FQ_PostProcessFilter.M_FQ_PostProcessFilter"), nullptr);

	if (HD2DTileMID)
	{
		WorldTileMesh->SetMaterial(0, HD2DTileMID);
	}
	if (FoliageCardMID)
	{
		FoliageCardMesh->SetMaterial(0, FoliageCardMID);
	}
	if (SpriteCardMID)
	{
		SpriteCardMesh->SetMaterial(0, SpriteCardMID);
	}
	if (Classic2DMID)
	{
		Classic2DPlaneMesh->SetMaterial(0, Classic2DMID);
	}
	if (Classic2DWideMID)
	{
		Faithful2DWidePlaneMesh->SetMaterial(0, Classic2DWideMID);
	}
	if (PostProcessFilterMID && PostProcessComp)
	{
		PostProcessComp->Settings.WeightedBlendables.Array.Reset();
		PostProcessComp->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, PostProcessFilterMID));
	}
}

void AFQWorldRendererActor::GetAtlasTileUV(int32 PpuTileIdx, int32 PaletteSet0To7, FVector2D& OutMin, FVector2D& OutMax)
{
	// Padded atlas layout: 4 palette columns x 2 palette rows (BG top, Sprite bottom).
	// Each quadrant is 32x16 cells of 16x16 px (8x8 tile at +4,+4 with 4px extruded edge border) inside 2048x512.
	// Every UV coordinate (k/2048, m/512) is bit-exact in 16-bit half-float UVs -> ZERO tile seams at any tilt angle!
	const int32 Tile = PpuTileIdx & 511;
	const int32 Col = Tile & 31;
	const int32 Row = Tile >> 5;
	const int32 QuadX = (PaletteSet0To7 & 3);
	const int32 QuadY = (PaletteSet0To7 >= 4) ? 1 : 0;

	const float U0 = (QuadX * 512.0f + Col * 16.0f + 4.0f) / 2048.0f;
	const float V0 = (QuadY * 256.0f + Row * 16.0f + 4.0f) / 512.0f;
	OutMin = FVector2D(U0, V0);
	OutMax = FVector2D(U0 + 8.0f / 2048.0f, V0 + 8.0f / 512.0f);
}

void AFQWorldRendererActor::GetFoliageTileUV(int32 PpuTileIdx, FVector2D& OutMin, FVector2D& OutMax)
{
	// 512x256 padded foliage atlas: 32x16 cells of 16x16 px (8x8 tile at +4,+4 with 4px extruded alpha-aware gutter)
	const int32 Tile = PpuTileIdx & 511;
	const int32 Col = Tile & 31;
	const int32 Row = Tile >> 5;

	const float U0 = (Col * 16.0f + 4.0f) / 512.0f;
	const float V0 = (Row * 16.0f + 4.0f) / 256.0f;
	OutMin = FVector2D(U0, V0);
	OutMax = FVector2D(U0 + 8.0f / 512.0f, V0 + 8.0f / 256.0f);
}

void AFQWorldRendererActor::AppendQuad(
	TArray<FVector>& Verts, TArray<int32>& Tris, TArray<FVector>& Normals,
	TArray<FVector2D>& UVs, TArray<FLinearColor>& Colors,
	const FVector& V0, const FVector& V1, const FVector& V2, const FVector& V3,
	const FVector& Normal, const FVector2D& UVMin, const FVector2D& UVMax,
	const FLinearColor& Tint, bool bFlipU, bool bFlipV)
{
	const int32 Base = Verts.Num();
	Verts.Add(V0);
	Verts.Add(V1);
	Verts.Add(V2);
	Verts.Add(V3);

	Normals.Add(Normal);
	Normals.Add(Normal);
	Normals.Add(Normal);
	Normals.Add(Normal);

	const float ULeft  = bFlipU ? UVMax.X : UVMin.X;
	const float URight = bFlipU ? UVMin.X : UVMax.X;
	const float VTop   = bFlipV ? UVMax.Y : UVMin.Y;
	const float VBot   = bFlipV ? UVMin.Y : UVMax.Y;

	UVs.Add(FVector2D(ULeft,  VTop));
	UVs.Add(FVector2D(URight, VTop));
	UVs.Add(FVector2D(URight, VBot));
	UVs.Add(FVector2D(ULeft,  VBot));

	Colors.Add(Tint);
	Colors.Add(Tint);
	Colors.Add(Tint);
	Colors.Add(Tint);

	// UE5 ProceduralMeshComponent uses counter-clockwise front-facing winding (0, 2, 1) & (0, 3, 2)
	Tris.Add(Base + 0); Tris.Add(Base + 2); Tris.Add(Base + 1);
	Tris.Add(Base + 0); Tris.Add(Base + 3); Tris.Add(Base + 2);
}

void AFQWorldRendererActor::AppendSmoothQuad(
	TArray<FVector>& Verts, TArray<int32>& Tris, TArray<FVector>& Normals,
	TArray<FVector2D>& UVs, TArray<FLinearColor>& Colors,
	const FVector& V0, const FVector& V1, const FVector& V2, const FVector& V3,
	const FVector& N0, const FVector& N1, const FVector& N2, const FVector& N3,
	const FVector2D& UVMin, const FVector2D& UVMax, const FLinearColor& Tint)
{
	const int32 Base = Verts.Num();
	Verts.Add(V0); Verts.Add(V1); Verts.Add(V2); Verts.Add(V3);
	Normals.Add(N0); Normals.Add(N1); Normals.Add(N2); Normals.Add(N3);
	UVs.Add(FVector2D(UVMin.X, UVMin.Y));
	UVs.Add(FVector2D(UVMax.X, UVMin.Y));
	UVs.Add(FVector2D(UVMax.X, UVMax.Y));
	UVs.Add(FVector2D(UVMin.X, UVMax.Y));
	Colors.Add(Tint); Colors.Add(Tint); Colors.Add(Tint); Colors.Add(Tint);

	Tris.Add(Base + 0); Tris.Add(Base + 2); Tris.Add(Base + 1);
	Tris.Add(Base + 0); Tris.Add(Base + 3); Tris.Add(Base + 2);
}

void AFQWorldRendererActor::BuildClassic2DQuad()
{
	// Authentic NTSC 4:3 display aspect ratio (1280 x 960 cm -> exact 4:3 frame, matching real NES CRT proportions!)
	const float HalfH = (FQ_SCREEN_H * FQ_PX_SCALE) * 0.5f;
	const float HalfW = HalfH * (4.0f / 3.0f);

	TArray<FVector> V;
	TArray<int32> T;
	TArray<FVector> N;
	TArray<FVector2D> UV;
	TArray<FLinearColor> C;

	// Placed in X-Y ground plane so the straight-down camera views it cleanly
	AppendQuad(
		V, T, N, UV, C,
		FVector( HalfH, -HalfW, 0.0f),
		FVector( HalfH,  HalfW, 0.0f),
		FVector(-HalfH,  HalfW, 0.0f),
		FVector(-HalfH, -HalfW, 0.0f),
		FVector::UpVector,
		FVector2D(0.0f, 0.0f), FVector2D(1.0f, 1.0f),
		FLinearColor::White);

	Classic2DPlaneMesh->CreateMeshSection_LinearColor(0, V, T, N, UV, C, GEmptyProcTangents, false);

	// Seamless Faithful 2D Ultrawide quad (864x240 -> 3456 x 960 cm, covers up to 32:9 with zero 3D effects or seams!)
	const float WideHalfW = (UFQCoreSubsystem::FaithfulWideW * FQ_PX_SCALE) * 0.5f;
	const float WideHalfH = (UFQCoreSubsystem::FaithfulWideH * FQ_PX_SCALE) * 0.5f;
	V.Reset(); T.Reset(); N.Reset(); UV.Reset(); C.Reset();
	AppendQuad(
		V, T, N, UV, C,
		FVector( WideHalfH, -WideHalfW, 0.0f),
		FVector( WideHalfH,  WideHalfW, 0.0f),
		FVector(-WideHalfH,  WideHalfW, 0.0f),
		FVector(-WideHalfH, -WideHalfW, 0.0f),
		FVector::UpVector,
		FVector2D(0.0f, 0.0f), FVector2D(1.0f, 1.0f),
		FLinearColor::White);
	Faithful2DWidePlaneMesh->CreateMeshSection_LinearColor(0, V, T, N, UV, C, GEmptyProcTangents, false);
}

void AFQWorldRendererActor::RefreshFromSnapshot(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings, const FVector2D& GyroLookDelta, float DeltaSeconds)
{
	UFQCoreSubsystem* Core = CoreSubsystem.Get();
	if (!Core) return;
	LoadMaterials();

	if (HD2DTileMID && Core->GetLiveChrAtlasTexture())
	{
		HD2DTileMID->SetTextureParameterValue(TEXT("TileAtlas"), Core->GetLiveChrAtlasTexture());
		HD2DTileMID->SetTextureParameterValue(TEXT("SpriteTexture"), Core->GetLiveChrAtlasTexture());
	}
	if (FoliageCardMID && Core->GetMaskedFoliageAtlasTexture())
	{
		FoliageCardMID->SetTextureParameterValue(TEXT("TileAtlas"), Core->GetMaskedFoliageAtlasTexture());
		FoliageCardMID->SetTextureParameterValue(TEXT("SpriteTexture"), Core->GetMaskedFoliageAtlasTexture());
	}
	if (SpriteCardMID && Core->GetLiveChrAtlasTexture())
	{
		SpriteCardMID->SetTextureParameterValue(TEXT("TileAtlas"), Core->GetLiveChrAtlasTexture());
		SpriteCardMID->SetTextureParameterValue(TEXT("SpriteTexture"), Core->GetLiveChrAtlasTexture());
	}
	if (Classic2DMID && Core->GetClassic2DTexture())
	{
		Classic2DMID->SetTextureParameterValue(TEXT("FrameTexture"), Core->GetClassic2DTexture());
		Classic2DMID->SetTextureParameterValue(TEXT("SpriteTexture"), Core->GetClassic2DTexture());
	}
	if (Classic2DWideMID && Core->GetFaithful2DWideTexture())
	{
		Classic2DWideMID->SetTextureParameterValue(TEXT("FrameTexture"), Core->GetFaithful2DWideTexture());
		Classic2DWideMID->SetTextureParameterValue(TEXT("SpriteTexture"), Core->GetFaithful2DWideTexture());
	}

	const bool bForceClassic2D4x3 = (Snapshot.game.mode == FQ_MODE_TITLE_OR_INTRO ||
	                                 Snapshot.game.mode == FQ_MODE_INVENTORY_PAUSE ||
	                                 Snapshot.game.mode == FQ_MODE_BUILDING_3D ||
	                                 Snapshot.game.mode == FQ_MODE_BOSS);
	// Faithful 2D (zero 3D effects) activates when Classic2D is selected OR when Camera Tilt == 0 deg!
	const bool bFaithful2D = (Settings.VisualMode == EFQVisualMode::Classic2D) || (Settings.CameraTiltDegrees <= 0.05f);
	const bool bUseHD2D = !bForceClassic2D4x3 && !bFaithful2D;

	// Disable FXAA in Faithful 2D (0 tilt / 2D mode) so sharp pixel-art scrolling NEVER shimmers or crawls;
	// keep FXAA enabled in tilted 3D HD-2D mode to smooth diagonal building/wall edges.
	const int32 DesiredAA = bUseHD2D ? 1 : 0;
	if (DesiredAA != LastAppliedAAMethod)
	{
		if (IConsoleVariable* CVarAA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
		{
			CVarAA->Set(DesiredAA, ECVF_SetByCode);
		}
		LastAppliedAAMethod = DesiredAA;
	}
	const bool bUseFaithful2DWide = !bForceClassic2D4x3 && bFaithful2D && (Settings.AspectMode != EFQAspectMode::Classic4x3);
	const bool bUseClassic2D4x3 = !bUseHD2D && !bUseFaithful2DWide;

	const bool bNewNesFrame = (Snapshot.frame_index != LastBuiltFrameIndex);

	// Keep Fester clean without any muzzle-flash light/aura halo when shooting
	MuzzleFlashIntensity = 0.0f;
	DynamicActionLight->SetIntensity(0.0f);

	if (bUseHD2D)
	{
		MoonLight->SetIntensity(Snapshot.game.mode == FQ_MODE_SEWER ? 1.92f : 2.05f);
		FillLight->SetIntensity(Snapshot.game.mode == FQ_MODE_SEWER ? 0.60f : 0.66f);
		AtmosphereFog->SetFogDensity(Snapshot.game.mode == FQ_MODE_SEWER ? 0.0011f : 0.0007f);
	}
	else
	{
		AtmosphereFog->SetFogDensity(0.0f);
	}

	Classic2DPlaneMesh->SetVisibility(bUseClassic2D4x3);
	Faithful2DWidePlaneMesh->SetVisibility(bUseFaithful2DWide);
	WorldTileMesh->SetVisibility(bUseHD2D);
	FoliageCardMesh->SetVisibility(bUseHD2D);
	SpriteCardMesh->SetVisibility(bUseHD2D);

	// Update camera first so SmoothedTiltDeg is current before deciding whether to rebuild sprite tilt
	UpdateCameraAndUltrawide(Snapshot, Settings, GyroLookDelta, DeltaSeconds);

	const bool bNeedMeshRebuild =
		bNewNesFrame ||
		(bUseHD2D != LastBuiltUseHD2D) ||
		(Settings.VisualMode != LastBuiltVisualMode) ||
		(Settings.bExpandedUltrawideCulling != LastBuiltExpandedCulling) ||
		(Snapshot.game.mode != LastBuiltGameMode) ||
		(FMath::Abs(SmoothedTiltDeg - LastBuiltTiltDeg) > 0.08f);

	if (bUseHD2D && bNeedMeshRebuild)
	{
		BuildHD2DTopDownGeometry(Snapshot, Settings);
		BuildSpriteCardsGeometry(Snapshot, SmoothedTiltDeg, false);
		LastBuiltFrameIndex = Snapshot.frame_index;
		LastBuiltVisualMode = Settings.VisualMode;
		LastBuiltUseHD2D = true;
		LastBuiltExpandedCulling = Settings.bExpandedUltrawideCulling;
		LastBuiltTiltDeg = SmoothedTiltDeg;
		LastBuiltGameMode = Snapshot.game.mode;
	}
	else if (!bUseHD2D)
	{
		LastBuiltFrameIndex = Snapshot.frame_index;
		LastBuiltVisualMode = Settings.VisualMode;
		LastBuiltUseHD2D = false;
		LastBuiltGameMode = Snapshot.game.mode;
	}

	UpdatePostProcessAndFilters(Snapshot, Settings);
}

void AFQWorldRendererActor::BuildHD2DTopDownGeometry(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings)
{
	TileVerts.Reset();
	TileTris.Reset();
	TileNormals.Reset();
	TileUVs.Reset();
	TileColors.Reset();

	FolVerts.Reset();
	FolTris.Reset();
	FolNormals.Reset();
	FolUVs.Reset();
	FolColors.Reset();

	const int32 BgOffset = (Snapshot.bg_table != 0) ? 256 : 0;
	const uint32 BgChrBase = Snapshot.chr_bank_offsets[Snapshot.bg_table ? 4 : 0];
	const bool bOverworldDualChr = (BgChrBase == 0x00000u || BgChrBase == 0x01000u);
	const int32 BaseBg0 = bOverworldDualChr ? 0 : BgOffset;
	auto GetBgTileSlot = [&](const FqTileCell& InCell) -> int32
	{
		return bOverworldDualChr ? (static_cast<int32>(InCell.abs_chr_tile) & 511) : (BgOffset + InCell.raw_tile);
	};
	const int32 PadLeft = FQ_EXT_PAD_LEFT;
	const int32 PadTop  = FQ_EXT_PAD_TOP;
	const float FineX = static_cast<float>(Snapshot.fine_scroll_x) * FQ_PX_SCALE;
	const float FineY = static_cast<float>(Snapshot.fine_scroll_y) * FQ_PX_SCALE;

	// Precompute clean flat grass UV (for ground under alpha-masked trees & 3D kiosks) and dark apron UV
	FVector2D DarkGroundUVMin, DarkGroundUVMax, GrassUVMin, GrassUVMax;
	GetAtlasTileUV(BaseBg0 + 0x01, 0, DarkGroundUVMin, DarkGroundUVMax);
	GetAtlasTileUV(BaseBg0 + 0x02, 2, GrassUVMin, GrassUVMax);
	const FLinearColor UnexploredTint(0.035f, 0.042f, 0.065f, 1.0f);

	// Seamless dark midnight ground apron beneath deep sewer water (-24 cm) and extended horizon
	AppendQuad(
		TileVerts, TileTris, TileNormals, TileUVs, TileColors,
		FVector( 3600.0f, -4200.0f, -32.0f),
		FVector( 3600.0f,  4200.0f, -32.0f),
		FVector(-2800.0f,  4200.0f, -32.0f),
		FVector(-2800.0f, -4200.0f, -32.0f),
		FVector::UpVector, DarkGroundUVMin, DarkGroundUVMax, UnexploredTint);

	// Sewers have raised walkways with 32 px embankments dropping down into recessed water (-24 cm);
	// Overworld rivers & craters use a shallow recess (-4 cm) matching street level.
	const float WaterZ = (Snapshot.game.mode == FQ_MODE_SEWER) ? -24.0f : -4.0f;

	for (int32 gy = 0; gy < FQ_EXT_GRID_H; ++gy)
	{
		const int32 RelY = gy - PadTop;
		const float TopX = (120.0f - static_cast<float>(RelY * 8)) * FQ_PX_SCALE + FineY;
		const float BotX = TopX - FQ_TILE_SIZE;

		for (int32 gx = 0; gx < FQ_EXT_GRID_W; ++gx)
		{
			const FqTileCell& Cell = Snapshot.ext_tiles[gy * FQ_EXT_GRID_W + gx];
			const int32 RelX = gx - PadLeft;
			const float LeftY  = (static_cast<float>(RelX * 8) - 128.0f) * FQ_PX_SCALE - FineX;
			const float RightY = LeftY + FQ_TILE_SIZE;

			if (Cell.valid == 0)
			{
				// Unexplored area beyond original viewport: clean flat atmospheric midnight ground
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  0.0f),
					FVector(TopX, RightY, 0.0f),
					FVector(BotX, RightY, 0.0f),
					FVector(BotX, LeftY,  0.0f),
					FVector::UpVector, DarkGroundUVMin, DarkGroundUVMax, UnexploredTint);
				continue;
			}

			// Full-map ROM tiles (valid == 1) render at full crisp brightness across the ENTIRE ultrawide viewport!
			// Only out-of-world-bounds border continuation (valid == 2) softly vignettes into atmospheric twilight.
			auto ComputeBorderFade = [&](float PosX, float PosY) -> float
			{
				if (Cell.valid == 1) return 1.0f;
				const float MaxFadeCm = 12.0f * FQ_TILE_SIZE;
				float OutCm = 0.0f;
				if (PosY < -512.0f)      OutCm = FMath::Max(OutCm, -512.0f - PosY);
				else if (PosY > 512.0f)  OutCm = FMath::Max(OutCm, PosY - 512.0f);
				if (PosX > 480.0f)       OutCm = FMath::Max(OutCm, PosX - 480.0f);
				else if (PosX < -480.0f) OutCm = FMath::Max(OutCm, -480.0f - PosX);
				const float T = FMath::Clamp(OutCm / MaxFadeCm, 0.0f, 1.0f);
				return FMath::Lerp(0.85f, 0.38f, T * T * (3.0f - 2.0f * T));
			};

			const float FadeTL = ComputeBorderFade(TopX, LeftY);
			const float FadeTR = ComputeBorderFade(TopX, RightY);
			const float FadeBR = ComputeBorderFade(BotX, RightY);
			const float FadeBL = ComputeBorderFade(BotX, LeftY);
			const float EdgeFade = 0.25f * (FadeTL + FadeTR + FadeBR + FadeBL);

			// Due-West 45-deg directional shading for vertical facades:
			// West faces (-Y) catch full direct western light; South faces (-X) are soft neutral; East faces (+Y) sit in deep cool shadow!
			const FLinearColor WestWallTint (EdgeFade * 0.98f, EdgeFade * 0.98f, EdgeFade * 0.96f, 1.0f);
			const FLinearColor SouthWallTint(EdgeFade * 0.92f, EdgeFade * 0.93f, EdgeFade * 0.96f, 1.0f);
			const FLinearColor EastWallTint (EdgeFade * 0.68f, EdgeFade * 0.72f, EdgeFade * 0.82f, 1.0f);

			// 1. ORGANIC ALPHA-MASKED TREES & BUSHES (ZERO square cube edges or rectangular wall shadows!)
			if (Cell.tile_class == FQ_TILE_TREE)
			{
				// Lay clean seamless flat grass underneath the tree/bush
				{
					const int32 Base = TileVerts.Num();
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY,  0.0f),
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(BotX, LeftY,  0.0f),
						FVector::UpVector, GrassUVMin, GrassUVMax, FLinearColor::White);
					TileColors[Base + 0] = FLinearColor(FadeTL, FadeTL, FadeTL, 1.0f);
					TileColors[Base + 1] = FLinearColor(FadeTR, FadeTR, FadeTR, 1.0f);
					TileColors[Base + 2] = FLinearColor(FadeBR, FadeBR, FadeBR, 1.0f);
					TileColors[Base + 3] = FLinearColor(FadeBL, FadeBL, FadeBL, 1.0f);
				}

				// Stacked Volumetric Alpha-Masked 3D Foliage Layers (ZERO pixel warping, ZERO broken seams, ZERO cubical edges!)
				// Every canopy tile shares the exact same tight 5-tier height stack (8..36 cm, < 1 NES px per step) with
				// rich bottom-to-top ambient occlusion shading so forests & tree rows look plush, solid, and organic!
				const uint16 SubRole = Cell.reserved;
				FVector2D FolUVMin, FolUVMax;
				GetFoliageTileUV(BgOffset + Cell.raw_tile, FolUVMin, FolUVMax);

				if (SubRole == 0)
				{
					// Grounded tree trunk rising cleanly from grass (0.35 cm) into the shadowed lower boughs (8 cm)
					const float TopZ = 8.0f;
					const float BotZ = 0.35f;
					const FVector TrunkNorm = FVector(BotZ - TopZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();
					const int32 FBase = FolVerts.Num();
					AppendQuad(
						FolVerts, FolTris, FolNormals, FolUVs, FolColors,
						FVector(TopX, LeftY,  TopZ),
						FVector(TopX, RightY, TopZ),
						FVector(BotX, RightY, BotZ),
						FVector(BotX, LeftY,  BotZ),
						TrunkNorm, FolUVMin, FolUVMax, FLinearColor::White);
					FolColors[FBase + 0] = FLinearColor(FadeTL * 0.85f, FadeTL * 0.85f, FadeTL * 0.85f, 1.0f);
					FolColors[FBase + 1] = FLinearColor(FadeTR * 0.85f, FadeTR * 0.85f, FadeTR * 0.85f, 1.0f);
					FolColors[FBase + 2] = FLinearColor(FadeBR,         FadeBR,         FadeBR,         1.0f);
					FolColors[FBase + 3] = FLinearColor(FadeBL,         FadeBL,         FadeBL,         1.0f);
				}
				else if (SubRole == 5 || SubRole == 6)
				{
					// Plump 3-tier volumetric standalone bush (4, 9, 14 cm)
					static constexpr float BushZ[3]     = { 4.0f, 9.0f, 14.0f };
					static constexpr float BushShade[3] = { 0.56f, 0.78f, 1.00f };
					for (int32 Layer = 0; Layer < 3; ++Layer)
					{
						const float Z = BushZ[Layer];
						const float S = BushShade[Layer];
						const int32 FBase = FolVerts.Num();
						AppendQuad(
							FolVerts, FolTris, FolNormals, FolUVs, FolColors,
							FVector(TopX, LeftY,  Z),
							FVector(TopX, RightY, Z),
							FVector(BotX, RightY, Z),
							FVector(BotX, LeftY,  Z),
							FVector::UpVector, FolUVMin, FolUVMax, FLinearColor::White);
						FolColors[FBase + 0] = FLinearColor(FadeTL * S, FadeTL * S, FadeTL * S, 1.0f);
						FolColors[FBase + 1] = FLinearColor(FadeTR * S, FadeTR * S, FadeTR * S, 1.0f);
						FolColors[FBase + 2] = FLinearColor(FadeBR * S, FadeBR * S, FadeBR * S, 1.0f);
						FolColors[FBase + 3] = FLinearColor(FadeBL * S, FadeBL * S, FadeBL * S, 1.0f);
					}
				}
				else if (SubRole == 1)
				{
					// Southern lower tree-crown front edge directly above the trunk: smoothly ramps from low boughs
					// (4..14 cm at BotX) up to the full seamless 5-tier canopy (8..26 cm at TopX) so Fester NEVER
					// clips into the canopy when standing right against a tree row, with ZERO horizontal seams!
					static constexpr float FrontBotZ[5]   = { 4.0f,  6.5f,  9.0f, 11.5f, 14.0f };
					static constexpr float FrontTopZ[5]   = { 8.0f, 12.5f, 17.0f, 21.5f, 26.0f };
					static constexpr float CanopyShade[5] = { 0.48f, 0.61f, 0.74f, 0.87f, 1.00f };
					for (int32 Layer = 0; Layer < 5; ++Layer)
					{
						const float BZ = FrontBotZ[Layer];
						const float TZ = FrontTopZ[Layer];
						const float S  = CanopyShade[Layer];
						const FVector CrownNorm = FVector(BZ - TZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();
						const int32 FBase = FolVerts.Num();
						AppendQuad(
							FolVerts, FolTris, FolNormals, FolUVs, FolColors,
							FVector(TopX, LeftY,  TZ),
							FVector(TopX, RightY, TZ),
							FVector(BotX, RightY, BZ),
							FVector(BotX, LeftY,  BZ),
							CrownNorm, FolUVMin, FolUVMax, FLinearColor::White);
						FolColors[FBase + 0] = FLinearColor(FadeTL * S, FadeTL * S, FadeTL * S, 1.0f);
						FolColors[FBase + 1] = FLinearColor(FadeTR * S, FadeTR * S, FadeTR * S, 1.0f);
						FolColors[FBase + 2] = FLinearColor(FadeBR * S, FadeBR * S, FadeBR * S, 1.0f);
						FolColors[FBase + 3] = FLinearColor(FadeBL * S, FadeBL * S, FadeBL * S, 1.0f);
					}
				}
				else
				{
					// Full 5-tier volumetric tree canopy (8..26 cm): 100% unwarped pixel art, 100% seamless across all corners!
					static constexpr float CanopyZ[5]     = { 8.0f, 12.5f, 17.0f, 21.5f, 26.0f };
					static constexpr float CanopyShade[5] = { 0.48f, 0.61f, 0.74f, 0.87f, 1.00f };
					for (int32 Layer = 0; Layer < 5; ++Layer)
					{
						const float Z = CanopyZ[Layer];
						const float S = CanopyShade[Layer];
						const int32 FBase = FolVerts.Num();
						AppendQuad(
							FolVerts, FolTris, FolNormals, FolUVs, FolColors,
							FVector(TopX, LeftY,  Z),
							FVector(TopX, RightY, Z),
							FVector(BotX, RightY, Z),
							FVector(BotX, LeftY,  Z),
							FVector::UpVector, FolUVMin, FolUVMax, FLinearColor::White);
						FolColors[FBase + 0] = FLinearColor(FadeTL * S, FadeTL * S, FadeTL * S, 1.0f);
						FolColors[FBase + 1] = FLinearColor(FadeTR * S, FadeTR * S, FadeTR * S, 1.0f);
						FolColors[FBase + 2] = FLinearColor(FadeBR * S, FadeBR * S, FadeBR * S, 1.0f);
						FolColors[FBase + 3] = FLinearColor(FadeBL * S, FadeBL * S, FadeBL * S, 1.0f);
					}
				}
				continue;
			}

			// 1B. SCULPTED ALPHA-MASKED PARK BENCHES (exterior grass masked transparent + soft 2-tier grounded profile, ZERO hard box edges!)
			if (Cell.tile_class == FQ_TILE_BENCH)
			{
				// Clean seamless grass beneath the bench
				{
					const int32 Base = TileVerts.Num();
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY,  0.0f),
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(BotX, LeftY,  0.0f),
						FVector::UpVector, GrassUVMin, GrassUVMax, FLinearColor::White);
					TileColors[Base + 0] = FLinearColor(FadeTL, FadeTL, FadeTL, 1.0f);
					TileColors[Base + 1] = FLinearColor(FadeTR, FadeTR, FadeTR, 1.0f);
					TileColors[Base + 2] = FLinearColor(FadeBR, FadeBR, FadeBR, 1.0f);
					TileColors[Base + 3] = FLinearColor(FadeBL, FadeBL, FadeBL, 1.0f);
				}

				const int32 LocalRow      = static_cast<int32>(Cell.reserved & 0x03);
				const bool bIsRightCol    = (Cell.reserved & 0x04) != 0;
				const bool bBackrestWest  = (Cell.reserved & 0x10) != 0;

				// Soft contoured bench profile: gentle low seat (3.5..5 cm) + reclined backrest (5..9.5 cm),
				// smoothly tapered at north/south ends so benches sit grounded on the lawn with ZERO sharp rim!
				float ZL = 4.5f, ZR = 4.5f;
				if (!bBackrestWest)
				{
					// 1D/2D: Seat on West (left col), Backrest on East (right col, facing western light!)
					if (!bIsRightCol) { ZL = 3.5f; ZR = 5.0f; }
					else              { ZL = 5.0f; ZR = 9.5f; }
				}
				else
				{
					// 1E/2E: Backrest on West (left col), Seat on East (right col)
					if (!bIsRightCol) { ZL = 9.5f; ZR = 5.0f; }
					else              { ZL = 5.0f; ZR = 3.5f; }
				}

				const float TopScale = (LocalRow == 0) ? 0.65f : 1.0f;
				const float BotScale = (LocalRow == 3) ? 0.08f : 1.0f;

				FVector2D FolUVMin, FolUVMax;
				GetFoliageTileUV(BgOffset + Cell.raw_tile, FolUVMin, FolUVMax);

				// 2-tier stacked alpha-masked depth (grounded lower wood shadow + sculpted top seat/backrest)
				static constexpr float BenchLayerMul[2]   = { 0.48f, 1.00f };
				static constexpr float BenchLayerShade[2] = { 0.66f, 1.00f };
				for (int32 Layer = 0; Layer < 2; ++Layer)
				{
					const float Mul = BenchLayerMul[Layer];
					const float S   = BenchLayerShade[Layer];
					const FVector V0(TopX, LeftY,  ZL * TopScale * Mul);
					const FVector V1(TopX, RightY, ZR * TopScale * Mul);
					const FVector V2(BotX, RightY, ZR * BotScale * Mul);
					const FVector V3(BotX, LeftY,  ZL * BotScale * Mul);
					const FVector BenchNorm = FVector::CrossProduct(V1 - V0, V2 - V0).GetSafeNormal();

					const int32 FBase = FolVerts.Num();
					AppendQuad(
						FolVerts, FolTris, FolNormals, FolUVs, FolColors,
						V0, V1, V2, V3,
						BenchNorm, FolUVMin, FolUVMax, FLinearColor::White);
					FolColors[FBase + 0] = FLinearColor(FadeTL * S, FadeTL * S, FadeTL * S, 1.0f);
					FolColors[FBase + 1] = FLinearColor(FadeTR * S, FadeTR * S, FadeTR * S, 1.0f);
					FolColors[FBase + 2] = FLinearColor(FadeBR * S, FadeBR * S, FadeBR * S, 1.0f);
					FolColors[FBase + 3] = FLinearColor(FadeBL * S, FadeBL * S, FadeBL * S, 1.0f);
				}
				continue;
			}

			// 2. TRUE 3D HOT DOG STAND KIOSK BUILDING (overhanging awning roof + steeply angled 3D storefront + closed wood side walls!)
			if (Cell.tile_class == FQ_TILE_KIOSK)
			{
				// Clean grass beneath the kiosk footprint
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  0.0f),
					FVector(TopX, RightY, 0.0f),
					FVector(BotX, RightY, 0.0f),
					FVector(BotX, LeftY,  0.0f),
					FVector::UpVector, GrassUVMin, GrassUVMax, FLinearColor(EdgeFade, EdgeFade, EdgeFade, 1.0f));

				const int32 LocalRow = static_cast<int32>(Cell.reserved & 0x0F);
				const bool bIsLeft   = (Cell.reserved & 0x10) != 0;
				const bool bIsRight  = (Cell.reserved & 0x20) != 0;

				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);

				// Row 0 = raised pitched striped metal awning roof (58 -> 52 cm);
				// Rows 1..5 = steeply pitched 3D storefront ("HOT DOGS" sign, windows, counter) from 52 cm down to 0 cm!
				float TopZ = 0.0f, BotZ = 0.0f;
				if (LocalRow == 0)
				{
					TopZ = 58.0f;
					BotZ = 52.0f;
				}
				else
				{
					const float T0 = static_cast<float>(6 - LocalRow) / 5.0f;
					const float T1 = static_cast<float>(5 - LocalRow) / 5.0f;
					TopZ = 52.0f * T0;
					BotZ = 52.0f * T1;
				}

				const FVector KioskNorm = FVector(BotZ - TopZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  TopZ),
					FVector(TopX, RightY, TopZ),
					FVector(BotX, RightY, BotZ),
					FVector(BotX, LeftY,  BotZ),
					KioskNorm, UVMin, UVMax, FLinearColor(EdgeFade, EdgeFade, EdgeFade, 1.0f));

				// Back roof wall on Row 0 + closed 3D wooden left (West-lit!) & right (East-shaded!) side panels
				FVector2D WoodUVMin, WoodUVMax;
				GetAtlasTileUV(BaseBg0 + 0x6B, 0, WoodUVMin, WoodUVMax);
				const FLinearColor KioskWestTint(EdgeFade * 0.78f, EdgeFade * 0.70f, EdgeFade * 0.58f, 1.0f);
				const FLinearColor KioskEastTint(EdgeFade * 0.38f, EdgeFade * 0.34f, EdgeFade * 0.32f, 1.0f);

				if (LocalRow == 0)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, RightY, TopZ),
						FVector(TopX, LeftY,  TopZ),
						FVector(TopX, LeftY,  0.0f),
						FVector(TopX, RightY, 0.0f),
						FVector(1.0f, 0.0f, 0.0f), WoodUVMin, WoodUVMax, KioskEastTint);
				}
				if (bIsLeft)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY, TopZ),
						FVector(BotX, LeftY, BotZ),
						FVector(BotX, LeftY, 0.0f),
						FVector(TopX, LeftY, 0.0f),
						FVector(0.0f, -1.0f, 0.0f), WoodUVMin, WoodUVMax, KioskWestTint);
				}
				if (bIsRight)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, RightY, BotZ),
						FVector(TopX, RightY, TopZ),
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(0.0f, 1.0f, 0.0f), WoodUVMin, WoodUVMax, KioskEastTint);
				}
				continue;
			}

			// 3. SEWER RAISED-PLATFORM EMBANKMENTS (vertical/sloped stone sides going DOWN from walkway 0 cm into water!)
			if (Cell.tile_class == FQ_TILE_EMBANKMENT)
			{
				const int32 TileRow    = static_cast<int32>(Cell.reserved & 0x0F);
				const int32 TotalTiles = FMath::Max(1, static_cast<int32>((Cell.reserved >> 4) & 0x0F));
				const bool bWestDrop   = (Cell.reserved & 0x100) != 0;
				const bool bEastDrop   = (Cell.reserved & 0x200) != 0;

				const float TopZ = WaterZ * (static_cast<float>(TileRow) / static_cast<float>(TotalTiles));
				const float BotZ = WaterZ * (static_cast<float>(TileRow + 1) / static_cast<float>(TotalTiles));
				const FVector EmbNorm = FVector(BotZ - TopZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();

				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);

				const FLinearColor EmbFaceTint(EdgeFade * 0.90f, EdgeFade * 0.92f, EdgeFade * 0.96f, 1.0f);
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  TopZ),
					FVector(TopX, RightY, TopZ),
					FVector(BotX, RightY, BotZ),
					FVector(BotX, LeftY,  BotZ),
					EmbNorm, UVMin, UVMax, EmbFaceTint);

				// Close vertical West/East drop-off cheeks where the raised embankment meets water beside it,
				// OR seal inner recess walls where an adjoining raised walkway sits at Z = 0 beside the descending embankment!
				const uint8 EmbLeftClass  = (gx > 0) ? Snapshot.ext_tiles[gy * FQ_EXT_GRID_W + (gx - 1)].tile_class : FQ_TILE_WATER;
				const uint8 EmbRightClass = (gx + 1 < FQ_EXT_GRID_W) ? Snapshot.ext_tiles[gy * FQ_EXT_GRID_W + (gx + 1)].tile_class : FQ_TILE_WATER;

				if (bWestDrop)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY, TopZ),
						FVector(BotX, LeftY, BotZ),
						FVector(BotX, LeftY, WaterZ),
						FVector(TopX, LeftY, WaterZ),
						FVector(0.0f, -1.0f, 0.0f), UVMin, UVMax, WestWallTint * 0.78f);
				}
				else if (EmbLeftClass == FQ_TILE_GROUND || EmbLeftClass == FQ_TILE_DOORWAY)
				{
					const FLinearColor InnerEastTint(EdgeFade * 0.22f, EdgeFade * 0.24f, EdgeFade * 0.30f, 1.0f);
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, LeftY, 0.0f),
						FVector(TopX, LeftY, 0.0f),
						FVector(TopX, LeftY, TopZ),
						FVector(BotX, LeftY, BotZ),
						FVector(0.0f, 1.0f, 0.0f), DarkGroundUVMin, DarkGroundUVMax, InnerEastTint);
				}

				if (bEastDrop)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, RightY, BotZ),
						FVector(TopX, RightY, TopZ),
						FVector(TopX, RightY, WaterZ),
						FVector(BotX, RightY, WaterZ),
						FVector(0.0f, 1.0f, 0.0f), UVMin, UVMax, EastWallTint * 0.72f);
				}
				else if (EmbRightClass == FQ_TILE_GROUND || EmbRightClass == FQ_TILE_DOORWAY)
				{
					const FLinearColor InnerWestTint(EdgeFade * 0.54f, EdgeFade * 0.56f, EdgeFade * 0.60f, 1.0f);
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(BotX, RightY, BotZ),
						FVector(TopX, RightY, TopZ),
						FVector(0.0f, -1.0f, 0.0f), DarkGroundUVMin, DarkGroundUVMax, InnerWestTint);
				}
				continue;
			}

			// 4. VERTICAL WALL-FRONT FACES (Overworld stone garden walls 9A/9B/9C & Sewer pipe wall fronts 20..23:
			// descending steeply from the flat +24 cm wall top down to 0 cm ground with closed West/East end cheeks!)
			if (Cell.tile_class == FQ_TILE_WALL_FRONT)
			{
				const int32 LocalRow = static_cast<int32>(Cell.reserved & 0x03);
				const bool bWestEnd  = (Cell.reserved & 0x10) != 0;
				const bool bEastEnd  = (Cell.reserved & 0x20) != 0;

				const float TopZ = (LocalRow == 0) ? 24.0f : 12.0f;
				const float BotZ = (LocalRow == 0) ? 12.0f : 0.0f;
				const FVector FrontNorm = FVector(BotZ - TopZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();

				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);

				const FLinearColor FrontTint(EdgeFade * 0.88f, EdgeFade * 0.90f, EdgeFade * 0.94f, 1.0f);
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  TopZ),
					FVector(TopX, RightY, TopZ),
					FVector(BotX, RightY, BotZ),
					FVector(BotX, LeftY,  BotZ),
					FrontNorm, UVMin, UVMax, FrontTint);

				if (bWestEnd)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY, TopZ),
						FVector(BotX, LeftY, BotZ),
						FVector(BotX, LeftY, 0.0f),
						FVector(TopX, LeftY, 0.0f),
						FVector(0.0f, -1.0f, 0.0f), UVMin, UVMax, WestWallTint);
				}
				if (bEastEnd)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, RightY, BotZ),
						FVector(TopX, RightY, TopZ),
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(0.0f, 1.0f, 0.0f), UVMin, UVMax, EastWallTint);
				}
				continue;
			}

			// 5. TRUE UPRIGHT 3D HOUSES, MANORS & OFFICE BUILDINGS (grounded at Z = 0 cm foundation, steeply rising
			// upright facade to roof eaves, pitched gabled roof or flat concrete roof, plus closed West/East/North walls!)
			if (Cell.tile_class == FQ_TILE_HOUSE)
			{
				const int32 Arch         = static_cast<int32>(Cell.reserved & 0x03);        // 0=Wood, 1=Manor, 2=Concrete
				const int32 Part         = static_cast<int32>((Cell.reserved >> 2) & 0x07); // 0=Facade, 1=FrontRoof, 2=Ridge, 3=BackRoof, 4=FlatRoof
				const int32 TileRow      = static_cast<int32>((Cell.reserved >> 5) & 0x1F);
				const bool bWestEdge     = (Cell.reserved & 0x0400) != 0;
				const bool bEastEdge     = (Cell.reserved & 0x0800) != 0;
				const bool bNorthEdge    = (Cell.reserved & 0x1000) != 0;
				const bool bSouthThresh  = (Cell.reserved & 0x2000) != 0;

				float EaveZ = 128.0f, PeakZ = 154.0f, BackZ = 122.0f;
				int32 FacTiles = 12, RoofTiles = 8;
				if (Arch == 1)      { EaveZ = 148.0f; PeakZ = 178.0f; BackZ = 142.0f; FacTiles = 16; RoofTiles = 10; }
				else if (Arch == 2) { EaveZ = 156.0f; PeakZ = 156.0f; BackZ = 156.0f; FacTiles = 20; RoofTiles = 1; }

				float TopZ = EaveZ, BotZ = EaveZ;
				if (Part == 0) // Upright front facade rising steeply from 0 cm foundation up to EaveZ!
				{
					const float T0 = FMath::Clamp(static_cast<float>(FacTiles - TileRow) / static_cast<float>(FacTiles), 0.0f, 1.0f);
					const float T1 = FMath::Clamp(static_cast<float>(FacTiles - (TileRow + 1)) / static_cast<float>(FacTiles), 0.0f, 1.0f);
					TopZ = EaveZ * T0;
					BotZ = EaveZ * T1;
				}
				else if (Part == 1) // Pitched front roof descending from PeakZ down to EaveZ
				{
					const float T0 = FMath::Clamp(static_cast<float>(RoofTiles - TileRow) / static_cast<float>(RoofTiles), 0.0f, 1.0f);
					const float T1 = FMath::Clamp(static_cast<float>(RoofTiles - (TileRow + 1)) / static_cast<float>(RoofTiles), 0.0f, 1.0f);
					TopZ = FMath::Lerp(EaveZ, PeakZ, T0);
					BotZ = FMath::Lerp(EaveZ, PeakZ, T1);
				}
				else if (Part == 2) // Roof peak ridge (2 tiles: gentle A-frame crown)
				{
					if (TileRow == 0) { TopZ = PeakZ;        BotZ = PeakZ + 4.0f; }
					else              { TopZ = PeakZ + 4.0f; BotZ = PeakZ;        }
				}
				else if (Part == 3) // Back (North) roof slope descending from PeakZ toward BackZ
				{
					const float T0 = FMath::Clamp(static_cast<float>(TileRow) / 2.0f, 0.0f, 1.0f);
					const float T1 = FMath::Clamp(static_cast<float>(TileRow + 1) / 2.0f, 0.0f, 1.0f);
					TopZ = FMath::Lerp(BackZ, PeakZ, T0);
					BotZ = FMath::Lerp(BackZ, PeakZ, T1);
				}
				else // Part == 4: Flat concrete office rooftop
				{
					TopZ = EaveZ;
					BotZ = EaveZ;
				}

				const FVector HouseNorm = FVector(BotZ - TopZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();
				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);

				const FLinearColor FaceTint(EdgeFade, EdgeFade, EdgeFade, 1.0f);
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  TopZ),
					FVector(TopX, RightY, TopZ),
					FVector(BotX, RightY, BotZ),
					FVector(BotX, LeftY,  BotZ),
					HouseNorm, UVMin, UVMax, FaceTint);

				// Side & back wall texture matched to building material using exact Bank 0 raw CHR tile IDs
				FVector2D SideUVMin, SideUVMax;
				const bool bIsBrickBase = (Part == 0 && TileRow >= FacTiles - 2);
				if (bIsBrickBase)
				{
					GetAtlasTileUV(BaseBg0 + 0xA8, 0, SideUVMin, SideUVMax); // Brick foundation
				}
				else if (Arch == 0)
				{
					GetAtlasTileUV(BaseBg0 + 0x9C, 0, SideUVMin, SideUVMax); // Brown wooden clapboard
				}
				else if (Arch == 1)
				{
					GetAtlasTileUV(BaseBg0 + 0x9C, 3, SideUVMin, SideUVMax); // Grey manor clapboard
				}
				else
				{
					GetAtlasTileUV(BaseBg0 + 0x02, 3, SideUVMin, SideUVMax); // Smooth grey concrete
				}

				const FLinearColor HouseWestTint = (Arch == 0)
					? FLinearColor(EdgeFade * 0.84f, EdgeFade * 0.76f, EdgeFade * 0.64f, 1.0f)
					: WestWallTint;
				const FLinearColor HouseEastTint = (Arch == 0)
					? FLinearColor(EdgeFade * 0.42f, EdgeFade * 0.38f, EdgeFade * 0.36f, 1.0f)
					: EastWallTint;

				// Closed West-lit gable/side wall down to Z = 0 cm
				if (bWestEdge)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY, TopZ),
						FVector(BotX, LeftY, BotZ),
						FVector(BotX, LeftY, 0.0f),
						FVector(TopX, LeftY, 0.0f),
						FVector(0.0f, -1.0f, 0.0f), SideUVMin, SideUVMax, HouseWestTint);
				}
				// Closed East-shaded gable/side wall down to Z = 0 cm (casts tall upright shadow eastward!)
				if (bEastEdge)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, RightY, BotZ),
						FVector(TopX, RightY, TopZ),
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(0.0f, 1.0f, 0.0f), SideUVMin, SideUVMax, HouseEastTint);
				}
				// Closed North back wall down to Z = 0 cm
				if (bNorthEdge)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, RightY, TopZ),
						FVector(TopX, LeftY,  TopZ),
						FVector(TopX, LeftY,  0.0f),
						FVector(TopX, RightY, 0.0f),
						FVector(1.0f, 0.0f, 0.0f), SideUVMin, SideUVMax, HouseEastTint);
				}
				// Closed vertical front-door threshold down to Z = 0 cm walkable porch (zero gap under door!)
				if (bSouthThresh && BotZ > 0.5f)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, LeftY,  BotZ),
						FVector(BotX, RightY, BotZ),
						FVector(BotX, RightY, 0.0f),
						FVector(BotX, LeftY,  0.0f),
						FVector(-1.0f, 0.0f, 0.0f), SideUVMin, SideUVMax, SouthWallTint * 0.80f);
				}
				continue;
			}

			// 6. SMOOTH UNIFORM CYLINDRICAL STONE PILLARS (Bank 1: 6D/6E/6F vertical N-S & 5D/5E/5F/70 horizontal E-W)
			// Constant-radius 8-segment half-cylinder with smooth analytical vertex normals and solid semicircular end caps
			// (ZERO pinching or crushing at the top/bottom ends, ZERO kinks along the fluted barrel!)
			if (Cell.tile_class == FQ_TILE_PILLAR)
			{
				const bool bHorizontal = (Cell.reserved & 0x01) != 0;
				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);
				const FLinearColor CylTint(EdgeFade, EdgeFade, EdgeFade, 1.0f);
				constexpr int32 Subdiv = 4;

				// Clean uniform grey stone UV for sealed semicircular end caps (no dirt/shadow smearing!)
				FVector2D CapUVMin, CapUVMax;
				GetAtlasTileUV(BgOffset + 0xA2, Cell.palette_idx & 3, CapUVMin, CapUVMax);
				const FVector2D SolidStoneUVMin(FMath::Lerp(CapUVMin.X, CapUVMax.X, 0.30f), FMath::Lerp(CapUVMin.Y, CapUVMax.Y, 0.40f));
				const FVector2D SolidStoneUVMax(FMath::Lerp(CapUVMin.X, CapUVMax.X, 0.70f), FMath::Lerp(CapUVMin.Y, CapUVMax.Y, 0.70f));

				if (!bHorizontal)
				{
					// Vertical (North-South) fluted stone cylinder across 2 tiles wide (u in [0..1]) x 6 tiles long
					const int32 LocalRow   = static_cast<int32>((Cell.reserved >> 1) & 0x07);
					const bool bIsRightCol = (Cell.reserved & 0x10) != 0;
					const float UBase      = bIsRightCol ? 0.5f : 0.0f;
					constexpr float CylR   = 16.0f;

					for (int32 s = 0; s < Subdiv; ++s)
					{
						const float F0 = static_cast<float>(s) / static_cast<float>(Subdiv);
						const float F1 = static_cast<float>(s + 1) / static_cast<float>(Subdiv);
						const float U0 = UBase + F0 * 0.5f;
						const float U1 = UBase + F1 * 0.5f;

						const float Y0 = FMath::Lerp(LeftY, RightY, F0);
						const float Y1 = FMath::Lerp(LeftY, RightY, F1);

						const float Sin0 = FMath::Sin(PI * U0);
						const float Cos0 = FMath::Cos(PI * U0);
						const float Sin1 = FMath::Sin(PI * U1);
						const float Cos1 = FMath::Cos(PI * U1);

						// Constant cylinder height along the entire length -> perfectly straight, unwarped flutes!
						const float Z0 = CylR * Sin0;
						const float Z1 = CylR * Sin1;

						const FVector N0 = FVector(0.0f, -Cos0, FMath::Max(0.18f, Sin0)).GetSafeNormal();
						const FVector N1 = FVector(0.0f, -Cos1, FMath::Max(0.18f, Sin1)).GetSafeNormal();

						const FVector2D SubUVMin(FMath::Lerp(UVMin.X, UVMax.X, F0), UVMin.Y);
						const FVector2D SubUVMax(FMath::Lerp(UVMin.X, UVMax.X, F1), UVMax.Y);

						AppendSmoothQuad(
							TileVerts, TileTris, TileNormals, TileUVs, TileColors,
							FVector(TopX, Y0, Z0), FVector(TopX, Y1, Z1),
							FVector(BotX, Y1, Z1), FVector(BotX, Y0, Z0),
							N0, N1, N1, N0, SubUVMin, SubUVMax, CylTint);

						// Sealed semicircular North back cap at Row 0 TopX (keeps full cylinder volume & crisp shadow)
						if (LocalRow == 0)
						{
							AppendQuad(
								TileVerts, TileTris, TileNormals, TileUVs, TileColors,
								FVector(TopX, Y1, Z1),   FVector(TopX, Y0, Z0),
								FVector(TopX, Y0, 0.0f), FVector(TopX, Y1, 0.0f),
								FVector(1.0f, 0.0f, 0.0f), SolidStoneUVMin, SolidStoneUVMax, EastWallTint * 0.85f);
						}
						// Sealed semicircular South front rim at Row 5 BotX (solid round cylinder base!)
						if (LocalRow == 5)
						{
							AppendQuad(
								TileVerts, TileTris, TileNormals, TileUVs, TileColors,
								FVector(BotX, Y0, Z0),   FVector(BotX, Y1, Z1),
								FVector(BotX, Y1, 0.0f), FVector(BotX, Y0, 0.0f),
								FVector(-1.0f, 0.0f, 0.0f), SolidStoneUVMin, SolidStoneUVMax, SouthWallTint * 0.82f);
						}
					}
				}
				else
				{
					// Horizontal (East-West) stone cylinder pipe across 2 tiles tall (v in [0..1])
					const bool bIsBotRow  = (Cell.reserved & 0x02) != 0;
					const bool bIsWestCap = (Cell.reserved & 0x04) != 0;
					const bool bIsEastCap = (Cell.reserved & 0x08) != 0;
					const float VBase     = bIsBotRow ? 0.5f : 0.0f;
					constexpr float CylR  = 16.0f;

					for (int32 s = 0; s < Subdiv; ++s)
					{
						const float F0 = static_cast<float>(s) / static_cast<float>(Subdiv);
						const float F1 = static_cast<float>(s + 1) / static_cast<float>(Subdiv);
						const float V0 = VBase + F0 * 0.5f;
						const float V1 = VBase + F1 * 0.5f;

						const float X0 = FMath::Lerp(TopX, BotX, F0);
						const float X1 = FMath::Lerp(TopX, BotX, F1);

						const float Sin0 = FMath::Sin(PI * V0);
						const float Cos0 = FMath::Cos(PI * V0);
						const float Sin1 = FMath::Sin(PI * V1);
						const float Cos1 = FMath::Cos(PI * V1);

						const float Z0 = CylR * Sin0;
						const float Z1 = CylR * Sin1;

						const FVector N0 = FVector(Cos0, 0.0f, FMath::Max(0.18f, Sin0)).GetSafeNormal();
						const FVector N1 = FVector(Cos1, 0.0f, FMath::Max(0.18f, Sin1)).GetSafeNormal();

						const FVector2D SubUVMin(UVMin.X, FMath::Lerp(UVMin.Y, UVMax.Y, F0));
						const FVector2D SubUVMax(UVMax.X, FMath::Lerp(UVMin.Y, UVMax.Y, F1));

						AppendSmoothQuad(
							TileVerts, TileTris, TileNormals, TileUVs, TileColors,
							FVector(X0, LeftY, Z0), FVector(X0, RightY, Z0),
							FVector(X1, RightY, Z1), FVector(X1, LeftY, Z1),
							N0, N0, N1, N1, SubUVMin, SubUVMax, CylTint);

						if (bIsWestCap)
						{
							AppendQuad(
								TileVerts, TileTris, TileNormals, TileUVs, TileColors,
								FVector(X0, LeftY, Z0),   FVector(X1, LeftY, Z1),
								FVector(X1, LeftY, 0.0f), FVector(X0, LeftY, 0.0f),
								FVector(0.0f, -1.0f, 0.0f), SolidStoneUVMin, SolidStoneUVMax, WestWallTint * 0.90f);
						}
						if (bIsEastCap)
						{
							AppendQuad(
								TileVerts, TileTris, TileNormals, TileUVs, TileColors,
								FVector(X1, RightY, Z1),   FVector(X0, RightY, Z0),
								FVector(X0, RightY, 0.0f), FVector(X1, RightY, 0.0f),
								FVector(0.0f, 1.0f, 0.0f), SolidStoneUVMin, SolidStoneUVMax, EastWallTint * 0.85f);
						}
					}
				}
				continue;
			}

			// 7. BRIDGE GUARDRAILS (Bank 0: 78/7A West rail & 7C/7D/7E East rail)
			// Flat road beneath + sleek narrow raised steel guardrail beam (Z = 4.5..10 cm) on discrete posts!
			if (Cell.tile_class == FQ_TILE_GUARDRAIL)
			{
				const bool bIsEastSide = (Cell.reserved & 0x01) != 0;
				const bool bNorthCap   = (Cell.reserved & 0x02) != 0;
				const bool bSouthCap   = (Cell.reserved & 0x04) != 0;

				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);

				// Flat road & painted rail shadow underneath at Z = 0 cm
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  0.0f),
					FVector(TopX, RightY, 0.0f),
					FVector(BotX, RightY, 0.0f),
					FVector(BotX, LeftY,  0.0f),
					FVector::UpVector, UVMin, UVMax, FLinearColor(EdgeFade, EdgeFade, EdgeFade, 1.0f));

				// Exact pixel column range of the metal rail itself (West Tile 09: px 3..6; East Tile 37/59: px 0..5)
				const float PxStart = bIsEastSide ? 0.0f : 3.0f;
				const float PxEnd   = bIsEastSide ? 5.0f : 6.0f;
				const float RailY0  = LeftY + PxStart * FQ_PX_SCALE;
				const float RailY1  = LeftY + PxEnd   * FQ_PX_SCALE;

				const FVector2D TopUVMin(FMath::Lerp(UVMin.X, UVMax.X, PxStart / 8.0f), UVMin.Y);
				const FVector2D TopUVMax(FMath::Lerp(UVMin.X, UVMax.X, PxEnd   / 8.0f), UVMax.Y);

				// Clean uniform metallic steel UV strip (pure steel-grey pixels, ZERO black shadow zebra stripes!)
				const float SteelU0 = bIsEastSide ? (0.25f / 8.0f) : (4.25f / 8.0f);
				const float SteelU1 = bIsEastSide ? (1.75f / 8.0f) : (5.75f / 8.0f);
				const FVector2D SteelUVMin(FMath::Lerp(UVMin.X, UVMax.X, SteelU0), UVMin.Y);
				const FVector2D SteelUVMax(FMath::Lerp(UVMin.X, UVMax.X, SteelU1), UVMax.Y);

				constexpr float BeamTopZ = 10.0f;
				constexpr float BeamBotZ = 4.5f;

				// Raised horizontal steel guardrail beam (top, west, east, and north/south end caps)
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, RailY0, BeamTopZ),
					FVector(TopX, RailY1, BeamTopZ),
					FVector(BotX, RailY1, BeamTopZ),
					FVector(BotX, RailY0, BeamTopZ),
					FVector::UpVector, TopUVMin, TopUVMax, FLinearColor(EdgeFade, EdgeFade, EdgeFade, 1.0f));

				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, RailY0, BeamTopZ),
					FVector(BotX, RailY0, BeamTopZ),
					FVector(BotX, RailY0, BeamBotZ),
					FVector(TopX, RailY0, BeamBotZ),
					FVector(0.0f, -1.0f, 0.0f), SteelUVMin, SteelUVMax, WestWallTint);

				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(BotX, RailY1, BeamTopZ),
					FVector(TopX, RailY1, BeamTopZ),
					FVector(TopX, RailY1, BeamBotZ),
					FVector(BotX, RailY1, BeamBotZ),
					FVector(0.0f, 1.0f, 0.0f), SteelUVMin, SteelUVMax, EastWallTint);

				if (bNorthCap)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, RailY1, BeamTopZ),
						FVector(TopX, RailY0, BeamTopZ),
						FVector(TopX, RailY0, 0.0f),
						FVector(TopX, RailY1, 0.0f),
						FVector(1.0f, 0.0f, 0.0f), SteelUVMin, SteelUVMax, EastWallTint);
				}
				if (bSouthCap)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, RailY0, BeamTopZ),
						FVector(BotX, RailY1, BeamTopZ),
						FVector(BotX, RailY1, 0.0f),
						FVector(BotX, RailY0, 0.0f),
						FVector(-1.0f, 0.0f, 0.0f), SteelUVMin, SteelUVMax, SouthWallTint);
				}

				// Discrete steel guardrail support post centered in each tile segment (Z = 4.5 down to 0 cm)
				const float PostMidX = 0.5f * (TopX + BotX);
				const float PostX0   = PostMidX + 4.0f;
				const float PostX1   = PostMidX - 4.0f;
				const float PostY0   = RailY0 + 2.0f;
				const float PostY1   = RailY1 - 2.0f;
				const FLinearColor PostWestTint(EdgeFade * 0.68f, EdgeFade * 0.70f, EdgeFade * 0.74f, 1.0f);
				const FLinearColor PostEastTint(EdgeFade * 0.36f, EdgeFade * 0.38f, EdgeFade * 0.44f, 1.0f);
				const FLinearColor PostSouthTint(EdgeFade * 0.52f, EdgeFade * 0.54f, EdgeFade * 0.60f, 1.0f);

				AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(PostX0, PostY0, BeamBotZ), FVector(PostX1, PostY0, BeamBotZ),
					FVector(PostX1, PostY0, 0.0f),     FVector(PostX0, PostY0, 0.0f),
					FVector(0.0f, -1.0f, 0.0f), SteelUVMin, SteelUVMax, PostWestTint);
				AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(PostX1, PostY1, BeamBotZ), FVector(PostX0, PostY1, BeamBotZ),
					FVector(PostX0, PostY1, 0.0f),     FVector(PostX1, PostY1, 0.0f),
					FVector(0.0f, 1.0f, 0.0f), SteelUVMin, SteelUVMax, PostEastTint);
				AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(PostX1, PostY0, BeamBotZ), FVector(PostX1, PostY1, BeamBotZ),
					FVector(PostX1, PostY1, 0.0f),     FVector(PostX1, PostY0, 0.0f),
					FVector(-1.0f, 0.0f, 0.0f), SteelUVMin, SteelUVMax, PostSouthTint);
				continue;
			}

			// 8. UPRIGHT 3D ROADSIDE TRAFFIC LIGHT (Bank 0: 80/81/82)
			// Flat asphalt beneath + grounded pedestal (0..32 cm) + slender metal pole (32..48 cm) + slim 3D signal head (48..96 cm)!
			if (Cell.tile_class == FQ_TILE_TRAFFICLIGHT)
			{
				const int32 LocalRow   = static_cast<int32>(Cell.reserved & 0x07);
				const bool bIsRightCol = (Cell.reserved & 0x08) != 0;

				// Seamless flat asphalt road (Col 0 = Tile 01, Col 1 = Tile 13 road edge) underneath at Z = 0 cm
				FVector2D RoadUVMin, RoadUVMax;
				GetAtlasTileUV(BaseBg0 + (bIsRightCol ? 0x13 : 0x01), 3, RoadUVMin, RoadUVMax);
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  0.0f),
					FVector(TopX, RightY, 0.0f),
					FVector(BotX, RightY, 0.0f),
					FVector(BotX, LeftY,  0.0f),
					FVector::UpVector, RoadUVMin, RoadUVMax, FLinearColor(EdgeFade, EdgeFade, EdgeFade, 1.0f));

				// Row 3 Right Col is pure flat road (no pole pixels); nothing else to extrude!
				if (LocalRow == 3 && bIsRightCol)
				{
					continue;
				}

				FVector2D UVMin, UVMax;
				GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);
				FVector2D MetalUVMin, MetalUVMax;
				GetAtlasTileUV(BaseBg0 + 0x01, 3, MetalUVMin, MetalUVMax); // Clean uniform dark-grey steel

				// Steep upright elevation profile: Z = 0 cm at pedestal base (Row 5 BotX) -> 96 cm at signal top (Row 0 TopX)
				const float TopZ = static_cast<float>(6 - LocalRow) * 16.0f;
				const float BotZ = static_cast<float>(5 - LocalRow) * 16.0f;
				const FVector FaceNorm = FVector(BotZ - TopZ, 0.0f, FQ_TILE_SIZE).GetSafeNormal();
				const FLinearColor LightFaceTint(EdgeFade, EdgeFade, EdgeFade, 1.0f);
				const FLinearColor SteelWest(EdgeFade * 0.88f, EdgeFade * 0.90f, EdgeFade * 0.94f, 1.0f);
				const FLinearColor SteelEast(EdgeFade * 0.36f, EdgeFade * 0.38f, EdgeFade * 0.46f, 1.0f);
				const FLinearColor SteelDark(EdgeFade * 0.28f, EdgeFade * 0.30f, EdgeFade * 0.36f, 1.0f);

				float PxStart = 0.0f, PxEnd = 8.0f;
				float DepthZ = 14.0f;
				bool bGroundedBase = false;

				if (LocalRow >= 4) // Pedestal base (Rows 4..5, px 0..12 across both cols)
				{
					PxStart = 0.0f;
					PxEnd   = bIsRightCol ? 4.0f : 8.0f;
					bGroundedBase = true;
				}
				else if (LocalRow == 3) // Slim freestanding upright metal pole (Col 0 px 4.5..7.5 only!)
				{
					PxStart = 4.5f;
					PxEnd   = 7.5f;
					DepthZ  = 10.0f;
				}
				else // Slim 3D signal light housing box (Rows 0..2, px 1..12 across both cols)
				{
					PxStart = bIsRightCol ? 0.0f : 1.0f;
					PxEnd   = bIsRightCol ? 4.0f : 8.0f;
					DepthZ  = 14.0f;
				}

				const float Y0 = LeftY + PxStart * FQ_PX_SCALE;
				const float Y1 = LeftY + PxEnd   * FQ_PX_SCALE;
				const FVector2D SubUVMin(FMath::Lerp(UVMin.X, UVMax.X, PxStart / 8.0f), UVMin.Y);
				const FVector2D SubUVMax(FMath::Lerp(UVMin.X, UVMax.X, PxEnd   / 8.0f), UVMax.Y);

				// Front textured face (crisp ROM traffic light lenses / pole / pedestal!)
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, Y0, TopZ), FVector(TopX, Y1, TopZ),
					FVector(BotX, Y1, BotZ), FVector(BotX, Y0, BotZ),
					FaceNorm, SubUVMin, SubUVMax, LightFaceTint);

				const float BackTopZ = bGroundedBase ? 0.0f : (TopZ - DepthZ);
				const float BackBotZ = bGroundedBase ? 0.0f : (BotZ - DepthZ);

				// West side face (on left edge of each part)
				if (!bIsRightCol)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, Y0, TopZ),     FVector(BotX, Y0, BotZ),
						FVector(BotX, Y0, BackBotZ), FVector(TopX, Y0, BackTopZ),
						FVector(0.0f, -1.0f, 0.0f), MetalUVMin, MetalUVMax, SteelWest);
				}
				// East side face (on right edge of each part — also Col 0 for the narrow pole!)
				if (bIsRightCol || LocalRow == 3)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, Y1, BotZ),     FVector(TopX, Y1, TopZ),
						FVector(TopX, Y1, BackTopZ), FVector(BotX, Y1, BackBotZ),
						FVector(0.0f, 1.0f, 0.0f), MetalUVMin, MetalUVMax, SteelEast);
				}
				// Top caps (top of signal box Row 0 + top of pedestal cabinet Row 4)
				if (LocalRow == 0 || LocalRow == 4)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, Y1, TopZ),     FVector(TopX, Y0, TopZ),
						FVector(TopX, Y0, BackTopZ), FVector(TopX, Y1, BackTopZ),
						FVector(1.0f, 0.0f, 0.0f), MetalUVMin, MetalUVMax, SteelEast);
				}
				// Underside of signal head (Row 2) overhanging the thin pole
				if (LocalRow == 2)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, Y0, BotZ),     FVector(BotX, Y1, BotZ),
						FVector(BotX, Y1, BackBotZ), FVector(BotX, Y0, BackBotZ),
						FVector(-1.0f, 0.0f, 0.0f), MetalUVMin, MetalUVMax, SteelDark);
				}
				// Back face for suspended pole & signal head (airtight silhouette & crisp cast shadow!)
				if (!bGroundedBase)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, Y1, BackTopZ), FVector(TopX, Y0, BackTopZ),
						FVector(BotX, Y0, BackBotZ), FVector(BotX, Y1, BackBotZ),
						-FaceNorm, MetalUVMin, MetalUVMax, SteelDark);
				}
				continue;
			}

			float ZHeight = 0.0f;
			switch (Cell.tile_class)
			{
			case FQ_TILE_WATER:     ZHeight = WaterZ; break;
			case FQ_TILE_LOW_PROP:  ZHeight = 6.0f;  break;
			case FQ_TILE_WALL:      ZHeight = 24.0f; break;
			case FQ_TILE_TALL_WALL: ZHeight = 36.0f; break;
			case FQ_TILE_DOORWAY:   ZHeight = 0.0f;  break; // Sewer stairs & manhole covers sit flat with the ground!
			default:                ZHeight = 0.0f;  break;
			}

			FVector2D UVMin, UVMax;
			GetAtlasTileUV(GetBgTileSlot(Cell), Cell.palette_idx & 3, UVMin, UVMax);

			// Top face with smooth per-vertex peripheral fade (zero banding on asphalt/grass!)
			{
				const int32 Base = TileVerts.Num();
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY,  ZHeight),
					FVector(TopX, RightY, ZHeight),
					FVector(BotX, RightY, ZHeight),
					FVector(BotX, LeftY,  ZHeight),
					FVector::UpVector, UVMin, UVMax, FLinearColor::White);
				TileColors[Base + 0] = FLinearColor(FadeTL, FadeTL, FadeTL, 1.0f);
				TileColors[Base + 1] = FLinearColor(FadeTR, FadeTR, FadeTR, 1.0f);
				TileColors[Base + 2] = FLinearColor(FadeBR, FadeBR, FadeBR, 1.0f);
				TileColors[Base + 3] = FLinearColor(FadeBL, FadeBL, FadeBL, 1.0f);
			}

			// Sunken basin inner rim for water/pits so walkways & banks drop cleanly into the water (West-lit!)
			if (ZHeight < -0.5f)
			{
				const FLinearColor BasinSouthTint(EdgeFade * 0.36f, EdgeFade * 0.38f, EdgeFade * 0.44f, 1.0f);
				const FLinearColor BasinEastFaceTint(EdgeFade * 0.18f, EdgeFade * 0.20f, EdgeFade * 0.26f, 1.0f); // Faces East (in western shadow!)
				const FLinearColor BasinWestFaceTint(EdgeFade * 0.54f, EdgeFade * 0.56f, EdgeFade * 0.60f, 1.0f); // Faces West (catches western light!)

				const uint8 NorthClass = (gy > 0) ? Snapshot.ext_tiles[(gy - 1) * FQ_EXT_GRID_W + gx].tile_class : FQ_TILE_WATER;
				const uint8 LeftClass  = (gx > 0) ? Snapshot.ext_tiles[gy * FQ_EXT_GRID_W + (gx - 1)].tile_class : FQ_TILE_WATER;
				const uint8 RightClass = (gx + 1 < FQ_EXT_GRID_W) ? Snapshot.ext_tiles[gy * FQ_EXT_GRID_W + (gx + 1)].tile_class : FQ_TILE_WATER;

				const bool bNorthIsHigher = (NorthClass != FQ_TILE_WATER && NorthClass != FQ_TILE_EMBANKMENT);
				const bool bLeftIsHigher  = (LeftClass  != FQ_TILE_WATER && LeftClass  != FQ_TILE_EMBANKMENT);
				const bool bRightIsHigher = (RightClass != FQ_TILE_WATER && RightClass != FQ_TILE_EMBANKMENT);

				if (bNorthIsHigher)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, LeftY,  0.0f),
						FVector(TopX, RightY, 0.0f),
						FVector(TopX, RightY, ZHeight),
						FVector(TopX, LeftY,  ZHeight),
						FVector(-1.0f, 0.0f, 0.0f), DarkGroundUVMin, DarkGroundUVMax, BasinSouthTint);
				}
				if (bLeftIsHigher)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, LeftY, 0.0f),
						FVector(TopX, LeftY, 0.0f),
						FVector(TopX, LeftY, ZHeight),
						FVector(BotX, LeftY, ZHeight),
						FVector(0.0f, 1.0f, 0.0f), DarkGroundUVMin, DarkGroundUVMax, BasinEastFaceTint);
				}
				if (bRightIsHigher)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(TopX, RightY, 0.0f),
						FVector(BotX, RightY, 0.0f),
						FVector(BotX, RightY, ZHeight),
						FVector(TopX, RightY, ZHeight),
						FVector(0.0f, -1.0f, 0.0f), DarkGroundUVMin, DarkGroundUVMax, BasinWestFaceTint);
				}
			}

			// Extruded vertical facades for walls/props (Western-lit left side, neutral front, cool-shaded right side!)
			if (ZHeight > 1.0f)
			{
				const bool bSouthIsWallFront = (gy + 1 < FQ_EXT_GRID_H) &&
					(Snapshot.ext_tiles[(gy + 1) * FQ_EXT_GRID_W + gx].tile_class == FQ_TILE_WALL_FRONT) &&
					(FMath::Abs(ZHeight - 24.0f) < 0.5f);

				// South-facing front wall (skip when a dedicated descending FQ_TILE_WALL_FRONT already connects cleanly!)
				if (!bSouthIsWallFront)
				{
					AppendQuad(
						TileVerts, TileTris, TileNormals, TileUVs, TileColors,
						FVector(BotX, LeftY,  ZHeight),
						FVector(BotX, RightY, ZHeight),
						FVector(BotX, RightY, 0.0f),
						FVector(BotX, LeftY,  0.0f),
						FVector(-1.0f, 0.0f, 0.0f), UVMin, UVMax, SouthWallTint);
				}

				// West-facing left side wall (catches direct western light!)
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(TopX, LeftY, ZHeight),
					FVector(BotX, LeftY, ZHeight),
					FVector(BotX, LeftY, 0.0f),
					FVector(TopX, LeftY, 0.0f),
					FVector(0.0f, -1.0f, 0.0f), UVMin, UVMax, WestWallTint);

				// East-facing right side wall (shaded away from western light!)
				AppendQuad(
					TileVerts, TileTris, TileNormals, TileUVs, TileColors,
					FVector(BotX, RightY, ZHeight),
					FVector(TopX, RightY, ZHeight),
					FVector(TopX, RightY, 0.0f),
					FVector(BotX, RightY, 0.0f),
					FVector(0.0f, 1.0f, 0.0f), UVMin, UVMax, EastWallTint);
			}
		}
	}

	WorldTileMesh->CreateMeshSection_LinearColor(0, TileVerts, TileTris, TileNormals, TileUVs, TileColors, GEmptyProcTangents, false);
	FoliageCardMesh->CreateMeshSection_LinearColor(0, FolVerts, FolTris, FolNormals, FolUVs, FolColors, GEmptyProcTangents, false);
}

void AFQWorldRendererActor::BuildHD2D3DCorridorGeometry(const FqFrameSnapshot& Snapshot)
{
	// True 3D First-Person Indoor Building Corridor textured directly with the game's live CHR tiles!
	TileVerts.Reset();
	TileTris.Reset();
	TileNormals.Reset();
	TileUVs.Reset();
	TileColors.Reset();

	const int32 BgOffset = (Snapshot.bg_table != 0) ? 256 : 0;
	const uint32 BgChrBase = Snapshot.chr_bank_offsets[Snapshot.bg_table ? 4 : 0];
	const bool bOverworldDualChr = (Snapshot.game.mode == FQ_MODE_OVERWORLD) &&
	                               (BgChrBase == 0x00000u || BgChrBase == 0x01000u);
	auto GetBgTileSlot = [&](const FqTileCell& InCell) -> int32
	{
		return bOverworldDualChr ? (static_cast<int32>(InCell.abs_chr_tile) & 511) : (BgOffset + InCell.raw_tile);
	};
	const int32 PadLeft = FQ_EXT_PAD_LEFT;
	const int32 PadTop  = FQ_EXT_PAD_TOP;

	// Sample representative wall/floor tiles straight from the live indoor screen's CHR layout
	const FqTileCell& WallSample  = Snapshot.ext_tiles[(PadTop + 14) * FQ_EXT_GRID_W + (PadLeft + 5)];
	const FqTileCell& FloorSample = Snapshot.ext_tiles[(PadTop + 25) * FQ_EXT_GRID_W + (PadLeft + 16)];
	const FqTileCell& FarSample   = Snapshot.ext_tiles[(PadTop + 14) * FQ_EXT_GRID_W + (PadLeft + 16)];

	FVector2D WallUVMin, WallUVMax, FloorUVMin, FloorUVMax, FarUVMin, FarUVMax;
	GetAtlasTileUV(BgOffset + WallSample.raw_tile,  WallSample.palette_idx & 3,  WallUVMin,  WallUVMax);
	GetAtlasTileUV(BgOffset + FloorSample.raw_tile, FloorSample.palette_idx & 3, FloorUVMin, FloorUVMax);
	GetAtlasTileUV(BgOffset + FarSample.raw_tile,   FarSample.palette_idx & 3,   FarUVMin,   FarUVMax);

	const float HalfW = 190.0f;
	const float CeilZ = 260.0f;
	const int32 Segments = 6;
	const float SegLen = 140.0f;

	for (int32 s = 0; s < Segments; ++s)
	{
		const float X0 = -120.0f + s * SegLen;
		const float X1 = X0 + SegLen;

		// Floor & Ceiling
		AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
			FVector(X1, -HalfW, 0.0f), FVector(X1, HalfW, 0.0f), FVector(X0, HalfW, 0.0f), FVector(X0, -HalfW, 0.0f),
			FVector::UpVector, FloorUVMin, FloorUVMax, FLinearColor(0.85f, 0.85f, 0.9f, 1.0f));

		AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
			FVector(X0, -HalfW, CeilZ), FVector(X0, HalfW, CeilZ), FVector(X1, HalfW, CeilZ), FVector(X1, -HalfW, CeilZ),
			FVector::DownVector, WallUVMin, WallUVMax, FLinearColor(0.45f, 0.48f, 0.58f, 1.0f));

		// Left & Right Corridor Walls (respecting live corridor wall bitmask on near segments)
		const bool bLeftOpen  = (s == 2) && ((Snapshot.game.dungeon_walls & 2) == 0);
		const bool bRightOpen = (s == 2) && ((Snapshot.game.dungeon_walls & 4) == 0);

		if (!bLeftOpen)
		{
			AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
				FVector(X0, -HalfW, CeilZ), FVector(X1, -HalfW, CeilZ), FVector(X1, -HalfW, 0.0f), FVector(X0, -HalfW, 0.0f),
				FVector(0.0f, 1.0f, 0.0f), WallUVMin, WallUVMax, FLinearColor::White);
		}
		if (!bRightOpen)
		{
			AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
				FVector(X1, HalfW, CeilZ), FVector(X0, HalfW, CeilZ), FVector(X0, HalfW, 0.0f), FVector(X1, HalfW, 0.0f),
				FVector(0.0f, -1.0f, 0.0f), WallUVMin, WallUVMax, FLinearColor::White);
		}
	}

	// Far Wall (if blocked ahead)
	if (Snapshot.game.dungeon_walls & 1)
	{
		const float FarX = -120.0f + Segments * SegLen;
		AppendQuad(TileVerts, TileTris, TileNormals, TileUVs, TileColors,
			FVector(FarX, -HalfW, CeilZ), FVector(FarX, HalfW, CeilZ), FVector(FarX, HalfW, 0.0f), FVector(FarX, -HalfW, 0.0f),
			FVector(-1.0f, 0.0f, 0.0f), FarUVMin, FarUVMax, FLinearColor::White);
	}

	WorldTileMesh->CreateMeshSection_LinearColor(0, TileVerts, TileTris, TileNormals, TileUVs, TileColors, GEmptyProcTangents, false);
	FoliageCardMesh->CreateMeshSection_LinearColor(0, FolVerts, FolTris, FolNormals, FolUVs, FolColors, GEmptyProcTangents, false);
}

void AFQWorldRendererActor::BuildSpriteCardsGeometry(const FqFrameSnapshot& Snapshot, float TiltDegrees, bool bCorridor3D)
{
	SprVerts.Reset();
	SprTris.Reset();
	SprNormals.Reset();
	SprUVs.Reset();
	SprColors.Reset();

	// Stand sprites cleanly upright (Tilt + 18 deg) with exact cosine height compensation (1/cos(Stand - Tilt))
	// so projected vertical pixel size stays 1:1 with ZERO wobbling/foreshortening, shadows stay grounded at feet,
	// and Fester NEVER clips into tree canopies when standing right against them!
	const float ClampedTilt = FMath::Clamp(TiltDegrees, 0.0f, 35.0f);
	const float StandDeg = FMath::Clamp(ClampedTilt + 18.0f, 18.0f, 52.0f);
	const float StandRad = FMath::DegreesToRadians(StandDeg);
	const float TiltRad  = FMath::DegreesToRadians(ClampedTilt);
	const float HeightComp = 1.0f / FMath::Max(0.75f, FMath::Cos(StandRad - TiltRad));
	const float UnitUpZ   = FMath::Sin(StandRad);
	const float UnitBackX = FMath::Cos(StandRad);
	const float UpZ   = UnitUpZ * HeightComp;
	const float BackX = UnitBackX * HeightComp;

	// Exact unit vector toward the tilted camera (shifting overlays along this ray gives ZERO pixel drift!)
	const float CamDirX = -FMath::Sin(TiltRad);
	const float CamDirZ =  FMath::Cos(TiltRad);

	// Cluster adjacent same-palette grid-aligned OAM sprites into coherent metasprites (Fester, enemies, power-ups)
	// so multi-tile characters stand as ONE seamless solid card without passing bullets/neighbors ever merging in!
	int32 ClusterId[64];
	int32 ClusterBottomY[64];
	int32 ClusterMinX[64], ClusterMaxX[64], ClusterMinY[64], ClusterMaxY[64];
	int32 ClusterCount[64];
	for (int32 i = 0; i < 64; ++i)
	{
		const FqSpriteInfo& S = Snapshot.sprites[i];
		const int32 SH = S.tall_16 ? 16 : 8;
		ClusterId[i]      = i;
		ClusterBottomY[i] = S.y + SH;
		ClusterMinX[i]    = S.x;
		ClusterMaxX[i]    = S.x + 8;
		ClusterMinY[i]    = S.y;
		ClusterMaxY[i]    = S.y + SH;
		ClusterCount[i]   = (S.active && !S.is_hud) ? 1 : 0;
	}

	auto FindRoot = [&](int32 Idx) -> int32
	{
		while (ClusterId[Idx] != Idx)
		{
			ClusterId[Idx] = ClusterId[ClusterId[Idx]];
			Idx = ClusterId[Idx];
		}
		return Idx;
	};

	// Distinguish Fester's body tiles (0x10..0x4F) and ground item pickup tiles (0xE2..0xE6, 0xF2..0xF6:
	// WHIP, GUN, $, KEY, POTION/BULB) so pickups and nearby blue enemies NEVER merge with Fester or jump into the air!
	auto IsFesterBodyTile = [](uint16 PpuTile) -> bool
	{
		const int32 T = PpuTile & 0xFF;
		return (T >= 0x10 && T <= 0x4F);
	};
	auto IsItemPickupTile = [](uint16 PpuTile) -> bool
	{
		const int32 T = PpuTile & 0xFF;
		return (T >= 0xE2 && T <= 0xE6) || (T >= 0xF2 && T <= 0xF6);
	};

	if (!bCorridor3D)
	{
		for (int32 i = 0; i < 64; ++i)
		{
			const FqSpriteInfo& A = Snapshot.sprites[i];
			if (!A.active || A.is_hud) continue;
			const int32 AH = A.tall_16 ? 16 : 8;
			const bool bAFester = IsFesterBodyTile(A.ppu_tile_top);
			const bool bAPickup = IsItemPickupTile(A.ppu_tile_top);
			for (int32 j = i + 1; j < 64; ++j)
			{
				const FqSpriteInfo& B = Snapshot.sprites[j];
				if (!B.active || B.is_hud) continue;
				if (A.behind_bg != B.behind_bg || A.palette_idx != B.palette_idx) continue;
				if (bAFester != IsFesterBodyTile(B.ppu_tile_top)) continue;
				if (bAPickup != IsItemPickupTile(B.ppu_tile_top)) continue;
				const int32 BH = B.tall_16 ? 16 : 8;
				const int32 Dx = FMath::Abs(A.x - B.x);
				const int32 Dy = FMath::Abs(A.y - B.y);
				// Exact 8x8 / 8x16 metasprite grid contact prevents passing projectiles or other entities from snapping FootY
				const bool bHorizNeighbor = (Dx == 8 && Dy == 0);
				const bool bVertNeighbor  = (Dx == 0 && (Dy == AH || Dy == BH));
				if (bHorizNeighbor || bVertNeighbor)
				{
					const int32 RA = FindRoot(i);
					const int32 RB = FindRoot(j);
					if (RA != RB)
					{
						ClusterId[RB]      = RA;
						ClusterBottomY[RA] = FMath::Max(ClusterBottomY[RA], ClusterBottomY[RB]);
						ClusterMinX[RA]    = FMath::Min(ClusterMinX[RA], ClusterMinX[RB]);
						ClusterMaxX[RA]    = FMath::Max(ClusterMaxX[RA], ClusterMaxX[RB]);
						ClusterMinY[RA]    = FMath::Min(ClusterMinY[RA], ClusterMinY[RB]);
						ClusterMaxY[RA]    = FMath::Max(ClusterMaxY[RA], ClusterMaxY[RB]);
						ClusterCount[RA]  += ClusterCount[RB];
					}
				}
			}
		}
	}

	// Identify Fester's body cluster (Palette 0, >=4 tiles, closest to player_screen_x/y)
	int32 FesterRoot = -1;
	int32 BestFesterDist = 999999;
	if (!bCorridor3D)
	{
		for (int32 i = 0; i < 64; ++i)
		{
			const FqSpriteInfo& S = Snapshot.sprites[i];
			if (!S.active || S.is_hud || S.palette_idx != 0) continue;
			const int32 R = FindRoot(i);
			if (R != i || ClusterCount[R] < 4) continue;
			const int32 CX = (ClusterMinX[R] + ClusterMaxX[R]) / 2;
			const int32 CY = (ClusterMinY[R] + ClusterMaxY[R]) / 2;
			const int32 Dist = FMath::Abs(CX - Snapshot.game.player_screen_x) + FMath::Abs(CY - Snapshot.game.player_screen_y);
			if (Dist < 36 && Dist < BestFesterDist)
			{
				BestFesterDist = Dist;
				FesterRoot = R;
			}
		}
	}

	// One-way FootY inheritance & camera-ray front offset for held weapons (Fester's gun when facing down/left/right!)
	// and multi-palette overlay sprites so weapons/overlays NEVER disappear behind a character's tilted body card!
	int32 EffectiveFootY[64];
	float FrontOffsetCm[64];
	for (int32 i = 0; i < 64; ++i)
	{
		const int32 R = FindRoot(i);
		EffectiveFootY[i] = ClusterBottomY[R];
		FrontOffsetCm[i]  = 0.0f;
	}

	if (!bCorridor3D)
	{
		for (int32 i = 0; i < 64; ++i)
		{
			const FqSpriteInfo& S = Snapshot.sprites[i];
			if (!S.active || S.is_hud) continue;
			// Item pickups on the ground must NEVER inherit Fester's or an enemy's FootY!
			if (IsItemPickupTile(S.ppu_tile_top)) continue;
			const int32 R = FindRoot(i);
			if (R == FesterRoot) continue;

			const int32 SMinX = ClusterMinX[R], SMaxX = ClusterMaxX[R];
			const int32 SMinY = ClusterMinY[R], SMaxY = ClusterMaxY[R];

			// 1. Fester's held weapon (gun facing down/left/right, whip, or downward muzzle flash/shot)
			if (FesterRoot >= 0 && ClusterCount[R] <= 2)
			{
				const bool bOverlapsFester =
					(SMaxX > ClusterMinX[FesterRoot] && SMinX < ClusterMaxX[FesterRoot] &&
					 SMaxY > ClusterMinY[FesterRoot] && SMinY < ClusterMaxY[FesterRoot]);
				const bool bTouchesFesterSide =
					(S.palette_idx == 1) &&
					(SMaxX == ClusterMinX[FesterRoot] || SMinX == ClusterMaxX[FesterRoot]) &&
					(SMinY >= ClusterMinY[FesterRoot] + 4 && SMaxY <= ClusterMaxY[FesterRoot] - 2);

				if (bOverlapsFester && S.palette_idx == 1)
				{
					// Fester's gun when facing down: anchor at Fester's FootY and place cleanly in front of coat!
					// (Also eliminates original NES 30Hz OAM-reversal gun flicker!)
					EffectiveFootY[i] = ClusterBottomY[FesterRoot];
					FrontOffsetCm[i]  = 0.50f;
					continue;
				}
				if (bTouchesFesterSide)
				{
					// Fester's gun when facing left/right: lift to exact hand height on Fester's tilted plane!
					EffectiveFootY[i] = ClusterBottomY[FesterRoot];
					FrontOffsetCm[i]  = 0.25f;
					continue;
				}
				if (bOverlapsFester && ClusterCount[R] == 1 && SMaxY <= ClusterBottomY[FesterRoot])
				{
					// Single-tile shot/projectile emerging from Fester's barrel when firing downward
					EffectiveFootY[i] = ClusterBottomY[FesterRoot];
					FrontOffsetCm[i]  = 0.70f;
					continue;
				}
			}

			// 2. General multi-palette character/boss overlay protection (small overlay inside larger body cluster)
			if (ClusterCount[R] <= 2)
			{
				for (int32 b = 0; b < 64; ++b)
				{
					const FqSpriteInfo& B = Snapshot.sprites[b];
					if (!B.active || B.is_hud || B.behind_bg != S.behind_bg) continue;
					const int32 RB = FindRoot(b);
					if (RB != b || RB == R || RB == FesterRoot || ClusterCount[RB] < 4) continue;
					const bool bOverlapsBody =
						(SMaxX > ClusterMinX[RB] && SMinX < ClusterMaxX[RB] &&
						 SMaxY > ClusterMinY[RB] && SMinY < ClusterMaxY[RB]);
					if (bOverlapsBody && ClusterBottomY[R] < ClusterBottomY[RB])
					{
						EffectiveFootY[i] = ClusterBottomY[RB];
						FrontOffsetCm[i]  = 0.40f;
						break;
					}
				}
			}
		}
	}

	// Draw back-to-front (slot 63 -> 0) for all 64 OAM sprites (ZERO 8-sprite flicker!)
	for (int32 i = 63; i >= 0; --i)
	{
		const FqSpriteInfo& Sp = Snapshot.sprites[i];
		if (!Sp.active || Sp.is_hud) continue;

		const int32 PalSet = 4 + (Sp.palette_idx & 3);
		const float TieBreakZ = (63 - i) * 0.0005f;

		if (bCorridor3D)
		{
			const float DepthX = 240.0f + (63 - i) * 0.02f;
			const float LeftY  = (static_cast<float>(Sp.x) - 128.0f) * 2.2f;
			const float RightY = LeftY + 8.0f * 2.2f;
			const float TopZ   = (240.0f - static_cast<float>(Sp.y)) * 1.1f;
			const float BotZ   = TopZ - (Sp.tall_16 ? 16.0f : 8.0f) * 1.1f;

			FVector2D UVMin, UVMax;
			GetAtlasTileUV(Sp.ppu_tile_top, PalSet, UVMin, UVMax);
			AppendQuad(SprVerts, SprTris, SprNormals, SprUVs, SprColors,
				FVector(DepthX, LeftY,  TopZ),
				FVector(DepthX, RightY, TopZ),
				FVector(DepthX, RightY, BotZ),
				FVector(DepthX, LeftY,  BotZ),
				FVector(-1.0f, 0.0f, 0.0f), UVMin, UVMax, FLinearColor::White, Sp.hflip != 0, Sp.vflip != 0);
			continue;
		}

		// Seamless clustered metasprite card anchored deterministically at its feet (immune to 60 Hz OAM slot shuffling!)
		const int32 FootY   = EffectiveFootY[i];
		const float FwdCm   = FrontOffsetCm[i];
		const int32 SpH     = Sp.tall_16 ? 16 : 8;
		const float LeftY   = (static_cast<float>(Sp.x) - 128.0f) * FQ_PX_SCALE;
		const float RightY  = LeftY + FQ_TILE_SIZE;

		const float AnchorX = (120.0f - static_cast<float>(FootY)) * FQ_PX_SCALE + FwdCm * CamDirX;
		const float AnchorZ = (Sp.behind_bg ? 1.0f : 2.5f) + (static_cast<float>(FootY) / 240.0f) * 0.25f + TieBreakZ + FwdCm * CamDirZ;
		const float HeightAboveFootCm = static_cast<float>(FootY - (Sp.y + SpH)) * FQ_PX_SCALE;

		auto EmitTileCard = [&](int32 TileSlot, float ExtraHeightCm, bool bFlipV)
		{
			const float H0   = HeightAboveFootCm + ExtraHeightCm;
			const float H1   = H0 + FQ_TILE_SIZE;
			const float BotX = AnchorX + H0 * BackX;
			const float BotZ = AnchorZ + H0 * UpZ;
			const float TopX = AnchorX + H1 * BackX;
			const float TopZ = AnchorZ + H1 * UpZ;

			FVector2D UVMin, UVMax;
			GetAtlasTileUV(TileSlot, PalSet, UVMin, UVMax);
			AppendQuad(SprVerts, SprTris, SprNormals, SprUVs, SprColors,
				FVector(TopX, LeftY,  TopZ),
				FVector(TopX, RightY, TopZ),
				FVector(BotX, RightY, BotZ),
				FVector(BotX, LeftY,  BotZ),
				FVector(-UnitUpZ, 0.0f, UnitBackX), UVMin, UVMax, FLinearColor::White, Sp.hflip != 0, bFlipV);
		};

		if (Sp.tall_16)
		{
			const int32 TopTile = Sp.vflip ? Sp.ppu_tile_bot : Sp.ppu_tile_top;
			const int32 BotTile = Sp.vflip ? Sp.ppu_tile_top : Sp.ppu_tile_bot;
			EmitTileCard(BotTile, 0.0f, Sp.vflip != 0);
			EmitTileCard(TopTile, FQ_TILE_SIZE, Sp.vflip != 0);
		}
		else
		{
			EmitTileCard(Sp.ppu_tile_top, 0.0f, Sp.vflip != 0);
		}
	}

	SpriteCardMesh->CreateMeshSection_LinearColor(0, SprVerts, SprTris, SprNormals, SprUVs, SprColors, GEmptyProcTangents, false);
}

void AFQWorldRendererActor::UpdateCameraAndUltrawide(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings, const FVector2D& GyroLookDelta, float DeltaSeconds)
{
	const bool bForceClassic2D4x3 = (Snapshot.game.mode == FQ_MODE_TITLE_OR_INTRO ||
	                                 Snapshot.game.mode == FQ_MODE_INVENTORY_PAUSE ||
	                                 Snapshot.game.mode == FQ_MODE_BUILDING_3D ||
	                                 Snapshot.game.mode == FQ_MODE_BOSS);
	const bool bFaithful2D = (Settings.VisualMode == EFQVisualMode::Classic2D) || (Settings.CameraTiltDegrees <= 0.05f);
	const bool bUseHD2D = !bForceClassic2D4x3 && !bFaithful2D;

	// Disable FXAA in Faithful 2D (0 tilt / 2D mode) so sharp pixel-art scrolling NEVER shimmers or crawls;
	// keep FXAA enabled in tilted 3D HD-2D mode to smooth diagonal building/wall edges.
	const int32 DesiredAA = bUseHD2D ? 1 : 0;
	if (DesiredAA != LastAppliedAAMethod)
	{
		if (IConsoleVariable* CVarAA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
		{
			CVarAA->Set(DesiredAA, ECVF_SetByCode);
		}
		LastAppliedAAMethod = DesiredAA;
	}
	const bool bAllowWide = !bForceClassic2D4x3;

	// Smoothly interpolate user-selected camera tilt angle (default subtle 13.5 deg, range 0..35 deg; 0 deg snaps cleanly to Faithful 2D)
	if (!bUseHD2D)
	{
		SmoothedTiltDeg = 0.0f;
	}
	else
	{
		SmoothedTiltDeg = FMath::FInterpTo(SmoothedTiltDeg, FMath::Clamp(Settings.CameraTiltDegrees, 0.0f, 35.0f), DeltaSeconds, 8.0f);
	}

	// Subtle Steam Controller Grip Sense / Gyro offset (only in HD-2D mode)
	if (bUseHD2D && Settings.bEnableSteamControllerGyro)
	{
		SmoothedGyroOffset.X = FMath::Clamp(SmoothedGyroOffset.X + GyroLookDelta.X * DeltaSeconds * 8.0f, -6.0f, 6.0f);
		SmoothedGyroOffset.Y = FMath::Clamp(SmoothedGyroOffset.Y + GyroLookDelta.Y * DeltaSeconds * 8.0f, -4.0f, 4.0f);
		SmoothedGyroOffset = FMath::Vector2DInterpTo(SmoothedGyroOffset, FVector2D::ZeroVector, DeltaSeconds, 3.5f);
	}
	else
	{
		SmoothedGyroOffset = FVector2D::ZeroVector;
	}

	// Ultrawide aspect constraint policy (works identically for BOTH HD-2D and Faithful 2D!).
	// First-person 3D hallways, indoor family rooms, boss rooms, pause & title stay strictly locked to 4:3!
	switch (Settings.AspectMode)
	{
	case EFQAspectMode::Classic4x3:
		MainCamera->bConstrainAspectRatio = true;
		MainCamera->AspectRatio = 4.0f / 3.0f;
		break;
	case EFQAspectMode::Widescreen16x9:
		MainCamera->bConstrainAspectRatio = true;
		MainCamera->AspectRatio = 16.0f / 9.0f;
		break;
	case EFQAspectMode::Ultrawide21x9:
		MainCamera->bConstrainAspectRatio = true;
		MainCamera->AspectRatio = 21.0f / 9.0f;
		break;
	case EFQAspectMode::SuperUltrawide32x9:
		MainCamera->bConstrainAspectRatio = true;
		MainCamera->AspectRatio = 32.0f / 9.0f;
		break;
	default: // AutoUltrawide
		MainCamera->bConstrainAspectRatio = !bAllowWide; // Menus/hallways/bosses stay 4:3; gameplay fills monitor up to 32:9 in HD-2D & Faithful 2D!
		MainCamera->AspectRatio = 4.0f / 3.0f;
		break;
	}

	if (bForceClassic2D4x3)
	{
		MainCamera->bConstrainAspectRatio = true;
		MainCamera->AspectRatio = 4.0f / 3.0f;
	}

	// Exact camera distance so 240 NES vertical pixels (960 cm) fill screen height at any aspect ratio
	// Note: UE5's FieldOfView is horizontal FOV at the effective aspect ratio; compute exact vertical FOV!
	float EffectiveAspect = 16.0f / 9.0f;
	if (MainCamera->bConstrainAspectRatio)
	{
		EffectiveAspect = MainCamera->AspectRatio;
	}
	else if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		const FIntPoint VPSize = GEngine->GameViewport->Viewport->GetSizeXY();
		if (VPSize.X > 0 && VPSize.Y > 0)
		{
			EffectiveAspect = static_cast<float>(VPSize.X) / static_cast<float>(VPSize.Y);
		}
	}

	const float DesiredVertFovDeg = 42.0f;
	const float TanHalfV = FMath::Tan(FMath::DegreesToRadians(DesiredVertFovDeg * 0.5f));
	const float HorizFovDeg = FMath::RadiansToDegrees(2.0f * FMath::Atan(TanHalfV * EffectiveAspect));
	MainCamera->FieldOfView = FMath::Clamp(HorizFovDeg, 35.0f, 130.0f);

	const float HalfH = (FQ_SCREEN_H * FQ_PX_SCALE) * 0.5f;
	const float Dist = HalfH / TanHalfV;

	if (!bUseHD2D)
	{
		MainCamera->SetRelativeLocation(FVector(0.0f, 0.0f, Dist));
		MainCamera->SetRelativeRotation(FRotator(-90.0f, 0.0f, 0.0f));
		return;
	}

	const float TiltRad = FMath::DegreesToRadians(SmoothedTiltDeg);
	// Frame the 240p HD-2D playfield edge-to-edge cleanly under exact 42-deg vertical FOV
	const float TiltDist = Dist * FMath::Lerp(0.96f, 0.86f, FMath::Clamp(SmoothedTiltDeg / 35.0f, 0.0f, 1.0f));
	const float CamX = -TiltDist * FMath::Sin(TiltRad);
	const float CamZ =  TiltDist * FMath::Cos(TiltRad);
	MainCamera->SetRelativeLocation(FVector(CamX, 0.0f, CamZ));
	MainCamera->SetRelativeRotation(FRotator(-(90.0f - SmoothedTiltDeg) + SmoothedGyroOffset.Y * 0.5f, SmoothedGyroOffset.X * 0.5f, 0.0f));
}

void AFQWorldRendererActor::UpdatePostProcessAndFilters(const FqFrameSnapshot& Snapshot, const FFQSettings& Settings)
{
	if (!PostProcessComp) return;

	const bool bForceClassic2D4x3 = (Snapshot.game.mode == FQ_MODE_TITLE_OR_INTRO ||
	                                 Snapshot.game.mode == FQ_MODE_INVENTORY_PAUSE ||
	                                 Snapshot.game.mode == FQ_MODE_BUILDING_3D ||
	                                 Snapshot.game.mode == FQ_MODE_BOSS);
	const bool bFaithful2D = (Settings.VisualMode == EFQVisualMode::Classic2D) || (Settings.CameraTiltDegrees <= 0.05f);
	const bool bUseHD2D = !bForceClassic2D4x3 && !bFaithful2D;

	// Disable FXAA in Faithful 2D (0 tilt / 2D mode) so sharp pixel-art scrolling NEVER shimmers or crawls;
	// keep FXAA enabled in tilted 3D HD-2D mode to smooth diagonal building/wall edges.
	const int32 DesiredAA = bUseHD2D ? 1 : 0;
	if (DesiredAA != LastAppliedAAMethod)
	{
		if (IConsoleVariable* CVarAA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
		{
			CVarAA->Set(DesiredAA, ECVF_SetByCode);
		}
		LastAppliedAAMethod = DesiredAA;
	}

	// Lock Manual Exposure calibrated so lit HD-2D surfaces match authentic NES color brightness without clipping!
	FPostProcessSettings& PP = PostProcessComp->Settings;
	PP.bOverride_AutoExposureMethod = true;
	PP.AutoExposureMethod = AEM_Manual;
	PP.bOverride_AutoExposureBias = true;
	PP.AutoExposureBias = bUseHD2D ? 0.30f : 0.0f;
	PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	PP.AutoExposureApplyPhysicalCameraExposure = false;

	// Octopath-style Tilt-Shift Depth of Field: stays 100% razor-sharp at default subtle 13.5 deg tilt,
	// then engages smoothly when the camera angle is lowered (>= 15 deg) to softly blur the extended far horizon!
	const bool bUseTiltShift = bUseHD2D && (SmoothedTiltDeg >= 15.0f);
	PP.bOverride_DepthOfFieldFocalDistance = bUseTiltShift;
	PP.bOverride_DepthOfFieldFstop = bUseTiltShift;
	PP.bOverride_DepthOfFieldSensorWidth = bUseTiltShift;
	if (bUseTiltShift)
	{
		const float Dist = MainCamera->GetRelativeLocation().Size();
		const float T = FMath::Clamp((SmoothedTiltDeg - 15.0f) / 20.0f, 0.0f, 1.0f);
		PP.DepthOfFieldFocalDistance = Dist;
		PP.DepthOfFieldSensorWidth = 36.0f;
		PP.DepthOfFieldFstop = FMath::Lerp(4.2f, 1.4f, T);
	}

	PP.bOverride_BloomIntensity = true;
	PP.bOverride_BloomThreshold = true;
	PP.BloomThreshold = 1.35f;
	PP.BloomIntensity = (Settings.FilterPreset == EFQFilterPreset::WarmRetroCRT) ? 0.45f : (bUseHD2D ? 0.16f : 0.0f);

	PP.bOverride_VignetteIntensity = true;
	PP.VignetteIntensity = bUseHD2D ? 0.20f : 0.0f;

	if (PostProcessFilterMID)
	{
		float ScanlineStrength = 0.0f;
		float MaskStrength = 0.0f;
		float WarmTint = 0.0f;

		switch (Settings.FilterPreset)
		{
		case EFQFilterPreset::CRTScanlines:
			ScanlineStrength = 0.30f;
			MaskStrength = 0.08f;
			break;
		case EFQFilterPreset::CRTShadowMask:
			ScanlineStrength = 0.24f;
			MaskStrength = 0.28f;
			break;
		case EFQFilterPreset::WarmRetroCRT:
			ScanlineStrength = 0.34f;
			MaskStrength = 0.22f;
			WarmTint = 0.22f;
			break;
		default:
			break;
		}

		const bool bFilterActive = (ScanlineStrength > 0.0f || MaskStrength > 0.0f || WarmTint > 0.0f);
		if (PostProcessComp->Settings.WeightedBlendables.Array.Num() > 0)
		{
			PostProcessComp->Settings.WeightedBlendables.Array[0].Weight = bFilterActive ? 1.0f : 0.0f;
		}
		PostProcessFilterMID->SetScalarParameterValue(TEXT("ScanlineStrength"), ScanlineStrength);
		PostProcessFilterMID->SetScalarParameterValue(TEXT("MaskStrength"), MaskStrength);
		PostProcessFilterMID->SetScalarParameterValue(TEXT("WarmTint"), WarmTint);
	}
}
