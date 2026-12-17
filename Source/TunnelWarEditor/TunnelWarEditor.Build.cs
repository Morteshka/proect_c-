using UnrealBuildTool;

public class TunnelWarEditor : ModuleRules
{
	public TunnelWarEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UnrealEd", "AssetTools", "Json", "AnimationBlueprintLibrary", "ImageWrapper", "ImageCore" });
	}
}
