using UnrealBuildTool;

public class MegaJam2026 : ModuleRules
{
	public MegaJam2026(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "Slate", "SlateCore", "Json", "ApplicationCore", "Landscape", "RenderCore", "RHI", "MediaAssets", "AudioMixer", "PhysicsCore"
		});
	}
}
