using UnrealBuildTool;

public class SonyGamepadFeatures : ModuleRules
{
	public SonyGamepadFeatures(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(["Core", "CoreUObject", "Engine"]);
		PrivateDependencyModuleNames.AddRange(["ApplicationCore", "InputCore", "InputDevice", "EnhancedInput", "Slate", "SlateCore"]);
	}
}
