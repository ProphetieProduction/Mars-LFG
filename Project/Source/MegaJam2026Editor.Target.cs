using UnrealBuildTool;

public class MegaJam2026EditorTarget : TargetRules
{
	public MegaJam2026EditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("MegaJam2026");
	}
}
