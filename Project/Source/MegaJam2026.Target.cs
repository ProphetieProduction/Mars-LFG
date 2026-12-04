using UnrealBuildTool;

public class MegaJam2026Target : TargetRules
{
	public MegaJam2026Target(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("MegaJam2026");
	}
}
