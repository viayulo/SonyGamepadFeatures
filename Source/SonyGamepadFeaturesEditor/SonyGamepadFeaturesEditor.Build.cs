using System.IO;
using UnrealBuildTool;

public class SonyGamepadFeaturesEditor : ModuleRules
{
	public SonyGamepadFeaturesEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange([
			"Core", "CoreUObject", "Engine", "ApplicationCore", "InputCore", "Slate", "SlateCore",
			"UnrealEd", "ToolMenus", "SonyGamepadFeatures", "AssetTools", "ContentBrowser", "PropertyEditor",
			"AssetDefinition", "AssetRegistry", "EngineAssetDefinitions", "Projects", "AudioPlatformConfiguration", "DesktopPlatform"
		]);
		PrivateIncludePaths.Add(Path.Combine(PluginDirectory, "Source", "SonyGamepadFeatures", "Internal"));
	}
}
