using UnrealBuildTool;
using System.Collections.Generic;

public class TunnelWarTarget : TargetRules
{
	public TunnelWarTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("TunnelWar");
	}
}
