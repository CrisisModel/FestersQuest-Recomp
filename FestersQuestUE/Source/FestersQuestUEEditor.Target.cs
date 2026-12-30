using UnrealBuildTool;
using System.Collections.Generic;

public class FestersQuestUEEditorTarget : TargetRules
{
	public FestersQuestUEEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("FestersQuestUE");
	}
}
