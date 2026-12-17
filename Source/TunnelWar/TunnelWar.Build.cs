using UnrealBuildTool;

public class TunnelWar : ModuleRules
{
	public TunnelWar(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"ProceduralMeshComponent",
			"PhysicsCore",
			"Slate",
			"SlateCore",
			"Json",
			"RenderCore",
			"RHI"
		});
	}
}
