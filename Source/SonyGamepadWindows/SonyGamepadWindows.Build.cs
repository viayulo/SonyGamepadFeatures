using System.IO;
using UnrealBuildTool;

public class SonyGamepadWindows : ModuleRules
{
	public SonyGamepadWindows(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange([
			"Core", "CoreUObject", "Engine", "ApplicationCore", "GameInputBase",
			"SonyGamepadFeatures", "SonyGamepadWindowsV4"
		]);
		PrivateIncludePaths.Add(Path.Combine(PluginDirectory, "Source", "SonyGamepadFeatures", "Internal"));
		AddEngineThirdPartyPrivateStaticDependencies(Target, "libOpus");
		PublicSystemLibraries.AddRange(["Cfgmgr32.lib", "mmdevapi.lib", "hid.lib"]);
	}
}
