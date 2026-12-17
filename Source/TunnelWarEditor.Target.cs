using UnrealBuildTool;
using System.Collections.Generic;

public class TunnelWarEditorTarget : TargetRules
{
	public TunnelWarEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("TunnelWar");
		ExtraModuleNames.Add("TunnelWarEditor");
	}
}
