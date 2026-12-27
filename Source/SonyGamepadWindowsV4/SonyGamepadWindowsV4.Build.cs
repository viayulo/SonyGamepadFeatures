using System;
using System.IO;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

public class SonyGamepadWindowsV4 : ModuleRules
{
	public SonyGamepadWindowsV4(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(["Core", "CoreUObject", "Engine", "SonyGamepadFeatures"]);
		PrivateIncludePaths.Add(Path.Combine(PluginDirectory, "Source", "SonyGamepadFeatures", "Internal"));

		// Never let the helper's <GameInput.h> resolve to the engine's v3 header.
		string Headers = Path.Combine(ModuleDirectory, "ThirdParty", "Microsoft.GameInput", "4.1.327");
		bool EnableV4 = Target.Architecture != UnrealArch.Arm64 &&
			Environment.GetEnvironmentVariable("SONY_GAMEPAD_V3_ONLY") != "1" &&
			File.Exists(Path.Combine(Headers, "GameInput.h")) && File.Exists(Path.Combine(Headers, "DualSenseHelper.h"));
		PrivateDefinitions.Add("WITH_SONY_GAMEINPUT_V4=" + (EnableV4 ? "1" : "0"));
		if (EnableV4)
		{
			PrivateIncludePaths.Add(Headers);
		}
		else if (Target.Architecture != UnrealArch.Arm64)
		{
			Logger.LogWarning("SonyGamepadFeatures is building in GameInput v3 compatibility mode. Check SONY_GAMEPAD_V3_ONLY and the pinned headers.");
		}
	}
}
