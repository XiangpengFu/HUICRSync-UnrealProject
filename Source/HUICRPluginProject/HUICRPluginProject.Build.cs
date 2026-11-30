// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class HUICRPluginProject : ModuleRules
{
	public HUICRPluginProject(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput" });
	}
}
