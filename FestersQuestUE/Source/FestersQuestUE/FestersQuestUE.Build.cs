using UnrealBuildTool;
using System.IO;

public class FestersQuestUE : ModuleRules
{
	public FestersQuestUE(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"ApplicationCore",
			"Slate",
			"SlateCore",
			"UMG",
			"RenderCore",
			"RHI",
			"AudioMixer",
			"SignalProcessing",
			"ProceduralMeshComponent"
		});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"UnrealEd",
				"AssetRegistry"
			});
		}

		string RepoRoot = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", ".."));
		PublicIncludePaths.Add(ModuleDirectory);

		// 1. Headless statically recompiled Fester's Quest Core (nesrecomp C ABI)
		bool bDevBuild = System.Environment.GetEnvironmentVariable("FQ_DEV_BUILD") == "1";
		PublicDefinitions.Add(bDevBuild ? "FQ_DEV_BUILD=1" : "FQ_DEV_BUILD=0");

		string FqCoreInclude = Path.Combine(RepoRoot, "recomp", "core_api");
		string FqCoreBinDir  = bDevBuild
			? Path.Combine(RepoRoot, "recomp", "build_standalone", "dev", "Release")
			: Path.Combine(RepoRoot, "recomp", "build_standalone", "Release");
		PublicIncludePaths.Add(FqCoreInclude);

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string FqLib = Path.Combine(FqCoreBinDir, "FestersQuestCore.lib");
			string FqDll = Path.Combine(FqCoreBinDir, "FestersQuestCore.dll");
			PublicAdditionalLibraries.Add(FqLib);
			PublicDelayLoadDLLs.Add("FestersQuestCore.dll");
			RuntimeDependencies.Add("$(BinaryOutputDir)/FestersQuestCore.dll", FqDll);
			PublicDefinitions.Add("FQ_CORE_DYNAMIC_LOAD=0");

			// 2. Official SDL 3.4.22 Win64 SDK for standalone Steam Controller (2026) native HID
			string SdlRoot   = Path.Combine(RepoRoot, "third_party", "sdl3", "SDL3-3.4.22");
			string SdlInc    = Path.Combine(SdlRoot, "include");
			string SdlLibDir = Path.Combine(SdlRoot, "lib", "x64");
			PublicIncludePaths.Add(SdlInc);
			PublicAdditionalLibraries.Add(Path.Combine(SdlLibDir, "SDL3.lib"));
			PublicDelayLoadDLLs.Add("SDL3.dll");
			RuntimeDependencies.Add("$(BinaryOutputDir)/SDL3.dll", Path.Combine(SdlLibDir, "SDL3.dll"));
			PublicDefinitions.Add("FQ_WITH_SDL3=1");
		}
		else if (Target.Platform == UnrealTargetPlatform.Android)
		{
			// Clean-room Android Base APK loads libFestersQuestCore.so dynamically via dlopen at runtime
			// (injected and signed locally by FestersQuestSetup.exe from the user's ROM).
			PublicDefinitions.Add("FQ_CORE_DYNAMIC_LOAD=1");
			PublicDefinitions.Add("FQ_WITH_SDL3=0");
			PublicSystemLibraries.Add("android");
		}
		else
		{
			PublicDefinitions.Add("FQ_CORE_DYNAMIC_LOAD=1");
			PublicDefinitions.Add("FQ_WITH_SDL3=0");
		}
	}
}
