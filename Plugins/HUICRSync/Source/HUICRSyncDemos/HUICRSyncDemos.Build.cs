using UnrealBuildTool;

public class HUICRSyncDemos : ModuleRules
{
	public HUICRSyncDemos(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "HUICRSyncRuntime", "UMG", "SlateCore" });
		PrivateDependencyModuleNames.AddRange(new[] { "InputCore", "Slate" });

		bool bUseISDK = Target.Platform == UnrealTargetPlatform.Android ||
			(Target.Platform == UnrealTargetPlatform.Win64 && Target.Type == TargetType.Editor);
		PrivateDefinitions.Add("WITH_ASSEMBLY_ISDK=" + (bUseISDK ? "1" : "0"));
		if (bUseISDK)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "OculusInteraction", "OculusInteractionPrebuilts", "EnhancedInput" });
		}
		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			PrivateDependencyModuleNames.Add("HeadMountedDisplay");
		}
	}
}
