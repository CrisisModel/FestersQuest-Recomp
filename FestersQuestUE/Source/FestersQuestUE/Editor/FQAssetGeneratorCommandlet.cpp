#include "Editor/FQAssetGeneratorCommandlet.h"
#include "FestersQuestUE.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionScreenPosition.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

static bool SaveGeneratedAsset(UObject* Asset, const FString& PackagePath)
{
	if (!Asset) return false;
	UPackage* Pkg = Asset->GetOutermost();
	Pkg->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(Asset);

	const FString Filename = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	return UPackage::SavePackage(Pkg, Asset, *Filename, SaveArgs);
}

static UMaterial* CreateOrReplaceMaterial(const FString& PackagePath, const FString& AssetName)
{
	UPackage* Pkg = CreatePackage(*PackagePath);
	Pkg->FullyLoad();
	UMaterial* Mat = NewObject<UMaterial>(Pkg, *AssetName, RF_Public | RF_Standalone);
	Mat->GetEditorOnlyData()->ExpressionCollection.Empty();
	return Mat;
}

static UTexture2D* GetDefaultWhiteTexture()
{
	UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
	if (!Tex)
	{
		Tex = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
	}
	return Tex;
}

static bool GenerateHD2DTileMaterial()
{
	const FString PkgPath = TEXT("/Game/Materials/M_FQ_HD2DTile");
	UMaterial* Mat = CreateOrReplaceMaterial(PkgPath, TEXT("M_FQ_HD2DTile"));
	Mat->MaterialDomain = MD_Surface;
	Mat->BlendMode = BLEND_Opaque;
	Mat->TwoSided = true;
	Mat->SetShadingModel(MSM_DefaultLit);

	auto* TexParam = NewObject<UMaterialExpressionTextureSampleParameter2D>(Mat);
	TexParam->ParameterName = TEXT("TileAtlas");
	TexParam->Texture = GetDefaultWhiteTexture();
	TexParam->SamplerType = SAMPLERTYPE_Color;

	auto* VertColor = NewObject<UMaterialExpressionVertexColor>(Mat);

	auto* MulBase = NewObject<UMaterialExpressionMultiply>(Mat);
	MulBase->A.Connect(0, TexParam);
	MulBase->B.Connect(0, VertColor);

	// Balanced 18% ambient lift preserves crisp authentic NES palette vibrance with rich HD-2D shadow depth
	auto* AmbConst = NewObject<UMaterialExpressionConstant>(Mat);
	AmbConst->R = 0.18f;

	auto* AmbMul = NewObject<UMaterialExpressionMultiply>(Mat);
	AmbMul->A.Connect(0, MulBase);
	AmbMul->B.Connect(0, AmbConst);

	auto* RoughConst = NewObject<UMaterialExpressionConstant>(Mat);
	RoughConst->R = 0.88f;

	auto* SpecConst = NewObject<UMaterialExpressionConstant>(Mat);
	SpecConst->R = 0.10f;

	Mat->GetExpressionCollection().AddExpression(TexParam);
	Mat->GetExpressionCollection().AddExpression(VertColor);
	Mat->GetExpressionCollection().AddExpression(MulBase);
	Mat->GetExpressionCollection().AddExpression(AmbConst);
	Mat->GetExpressionCollection().AddExpression(AmbMul);
	Mat->GetExpressionCollection().AddExpression(RoughConst);
	Mat->GetExpressionCollection().AddExpression(SpecConst);

	Mat->GetEditorOnlyData()->BaseColor.Connect(0, MulBase);
	Mat->GetEditorOnlyData()->EmissiveColor.Connect(0, AmbMul);
	Mat->GetEditorOnlyData()->Roughness.Connect(0, RoughConst);
	Mat->GetEditorOnlyData()->Specular.Connect(0, SpecConst);

	Mat->PreEditChange(nullptr);
	Mat->PostEditChange();
	return SaveGeneratedAsset(Mat, PkgPath);
}

static bool GenerateSpriteCardMaterial()
{
	const FString PkgPath = TEXT("/Game/Materials/M_FQ_SpriteCard");
	UMaterial* Mat = CreateOrReplaceMaterial(PkgPath, TEXT("M_FQ_SpriteCard"));
	Mat->MaterialDomain = MD_Surface;
	Mat->BlendMode = BLEND_Masked;
	Mat->TwoSided = true;
	Mat->OpacityMaskClipValue = 0.5f;
	Mat->SetShadingModel(MSM_DefaultLit);

	auto* TexParam = NewObject<UMaterialExpressionTextureSampleParameter2D>(Mat);
	TexParam->ParameterName = TEXT("TileAtlas");
	TexParam->Texture = GetDefaultWhiteTexture();
	TexParam->SamplerType = SAMPLERTYPE_Color;

	auto* EmissiveBoost = NewObject<UMaterialExpressionConstant>(Mat);
	EmissiveBoost->R = 0.25f;

	auto* EmissiveMul = NewObject<UMaterialExpressionMultiply>(Mat);
	EmissiveMul->A.Connect(0, TexParam);
	EmissiveMul->B.Connect(0, EmissiveBoost);

	auto* RoughConst = NewObject<UMaterialExpressionConstant>(Mat);
	RoughConst->R = 0.84f;

	auto* SpecConst = NewObject<UMaterialExpressionConstant>(Mat);
	SpecConst->R = 0.08f;

	Mat->GetExpressionCollection().AddExpression(TexParam);
	Mat->GetExpressionCollection().AddExpression(EmissiveBoost);
	Mat->GetExpressionCollection().AddExpression(EmissiveMul);
	Mat->GetExpressionCollection().AddExpression(RoughConst);
	Mat->GetExpressionCollection().AddExpression(SpecConst);

	Mat->GetEditorOnlyData()->BaseColor.Connect(0, TexParam);
	Mat->GetEditorOnlyData()->OpacityMask.Connect(4, TexParam); // Alpha channel
	Mat->GetEditorOnlyData()->EmissiveColor.Connect(0, EmissiveMul);
	Mat->GetEditorOnlyData()->Roughness.Connect(0, RoughConst);
	Mat->GetEditorOnlyData()->Specular.Connect(0, SpecConst);

	Mat->PreEditChange(nullptr);
	Mat->PostEditChange();
	return SaveGeneratedAsset(Mat, PkgPath);
}

static bool GenerateClassic2DMaterial()
{
	const FString PkgPath = TEXT("/Game/Materials/M_FQ_Classic2D");
	UMaterial* Mat = CreateOrReplaceMaterial(PkgPath, TEXT("M_FQ_Classic2D"));
	Mat->MaterialDomain = MD_Surface;
	Mat->BlendMode = BLEND_Opaque;
	Mat->TwoSided = true;
	Mat->SetShadingModel(MSM_Unlit);

	auto* TexParam = NewObject<UMaterialExpressionTextureSampleParameter2D>(Mat);
	TexParam->ParameterName = TEXT("FrameTexture");
	TexParam->Texture = GetDefaultWhiteTexture();
	TexParam->SamplerType = SAMPLERTYPE_Color;

	Mat->GetExpressionCollection().AddExpression(TexParam);
	Mat->GetEditorOnlyData()->EmissiveColor.Connect(0, TexParam);

	Mat->PreEditChange(nullptr);
	Mat->PostEditChange();
	return SaveGeneratedAsset(Mat, PkgPath);
}

static bool GeneratePostProcessFilterMaterial()
{
	const FString PkgPath = TEXT("/Game/Materials/M_FQ_PostProcessFilter");
	UMaterial* Mat = CreateOrReplaceMaterial(PkgPath, TEXT("M_FQ_PostProcessFilter"));
	Mat->MaterialDomain = MD_PostProcess;
	Mat->BlendableLocation = BL_SceneColorAfterTonemapping;

	auto* SceneTex = NewObject<UMaterialExpressionSceneTexture>(Mat);
	SceneTex->SceneTextureId = PPI_PostProcessInput0;

	auto* ScreenPos = NewObject<UMaterialExpressionScreenPosition>(Mat);

	auto* ScanParam = NewObject<UMaterialExpressionScalarParameter>(Mat);
	ScanParam->ParameterName = TEXT("ScanlineStrength");
	ScanParam->DefaultValue = 0.0f;

	auto* MaskParam = NewObject<UMaterialExpressionScalarParameter>(Mat);
	MaskParam->ParameterName = TEXT("MaskStrength");
	MaskParam->DefaultValue = 0.0f;

	auto* WarmParam = NewObject<UMaterialExpressionScalarParameter>(Mat);
	WarmParam->ParameterName = TEXT("WarmTint");
	WarmParam->DefaultValue = 0.0f;

	auto* CustomNode = NewObject<UMaterialExpressionCustom>(Mat);
	CustomNode->OutputType = CMOT_Float3;
	CustomNode->Description = TEXT("FQ_CRT_Retro_Filter");
	CustomNode->Code = TEXT(
		"float3 col = SceneCol.rgb;\n"
		"float scan = sin(UV.y * 240.0 * 3.14159265 * 2.0) * 0.5 + 0.5;\n"
		"col *= lerp(1.0, 0.72 + 0.28 * scan, Scanline);\n"
		"float px = frac(UV.x * 640.0);\n"
		"float3 mask = float3(px < 0.333 ? 1.08 : 0.88, (px >= 0.333 && px < 0.666) ? 1.08 : 0.88, px >= 0.666 ? 1.08 : 0.88);\n"
		"col *= lerp(float3(1.0, 1.0, 1.0), mask, Mask);\n"
		"float3 warm = col * float3(1.08, 1.01, 0.90);\n"
		"col = lerp(col, warm, Warm);\n"
		"return col;"
	);

	CustomNode->Inputs.Empty();
	{
		FCustomInput& In0 = CustomNode->Inputs.AddDefaulted_GetRef();
		In0.InputName = TEXT("SceneCol");
		In0.Input.Connect(0, SceneTex);

		FCustomInput& In1 = CustomNode->Inputs.AddDefaulted_GetRef();
		In1.InputName = TEXT("UV");
		In1.Input.Connect(0, ScreenPos);

		FCustomInput& In2 = CustomNode->Inputs.AddDefaulted_GetRef();
		In2.InputName = TEXT("Scanline");
		In2.Input.Connect(0, ScanParam);

		FCustomInput& In3 = CustomNode->Inputs.AddDefaulted_GetRef();
		In3.InputName = TEXT("Mask");
		In3.Input.Connect(0, MaskParam);

		FCustomInput& In4 = CustomNode->Inputs.AddDefaulted_GetRef();
		In4.InputName = TEXT("Warm");
		In4.Input.Connect(0, WarmParam);
	}

	Mat->GetExpressionCollection().AddExpression(SceneTex);
	Mat->GetExpressionCollection().AddExpression(ScreenPos);
	Mat->GetExpressionCollection().AddExpression(ScanParam);
	Mat->GetExpressionCollection().AddExpression(MaskParam);
	Mat->GetExpressionCollection().AddExpression(WarmParam);
	Mat->GetExpressionCollection().AddExpression(CustomNode);

	Mat->GetEditorOnlyData()->EmissiveColor.Connect(0, CustomNode);

	Mat->PreEditChange(nullptr);
	Mat->PostEditChange();
	return SaveGeneratedAsset(Mat, PkgPath);
}

static bool GenerateStartupMap()
{
	const FString MapPkgPath = TEXT("/Game/Maps/Main");
	const FString Filename = FPackageName::LongPackageNameToFilename(MapPkgPath, FPackageName::GetMapPackageExtension());
	if (FPaths::FileExists(Filename))
	{
		return true; // Main.umap already generated and saved
	}

	UPackage* Pkg = CreatePackage(*MapPkgPath);
	UWorld* World = UWorld::CreateWorld(EWorldType::Inactive, false, TEXT("Main"), Pkg, false);
	if (!World) return false;
	World->SetFlags(RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(World);
	Pkg->MarkPackageDirty();

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Pkg, World, *Filename, SaveArgs);
	World->DestroyWorld(false);
	return bSaved;
}
#endif

UFQAssetGeneratorCommandlet::UFQAssetGeneratorCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UFQAssetGeneratorCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	UE_LOG(LogFestersQuest, Display, TEXT("Generating Fester's Quest UE 5.9 Materials and Main.umap..."));
	const bool bOk1 = GenerateHD2DTileMaterial();
	const bool bOk2 = GenerateSpriteCardMaterial();
	const bool bOk3 = GenerateClassic2DMaterial();
	const bool bOk4 = GeneratePostProcessFilterMaterial();
	const bool bOk5 = GenerateStartupMap();

	UE_LOG(LogFestersQuest, Display, TEXT("Asset Generation Results: HD2DTile=%d SpriteCard=%d Classic2D=%d PostProcess=%d MainMap=%d"),
		bOk1, bOk2, bOk3, bOk4, bOk5);
	return (bOk1 && bOk2 && bOk3 && bOk4 && bOk5) ? 0 : 1;
#else
	return 0;
#endif
}
