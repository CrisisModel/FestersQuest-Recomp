using UnrealBuildTool;
using System.Collections.Generic;

public class FestersQuestUETarget : TargetRules
{
	public FestersQuestUETarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("FestersQuestUE");
	}
}
