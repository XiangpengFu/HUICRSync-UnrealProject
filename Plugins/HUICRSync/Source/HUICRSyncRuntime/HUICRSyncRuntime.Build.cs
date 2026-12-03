using UnrealBuildTool;

public class HUICRSyncRuntime : ModuleRules
{
	public HUICRSyncRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"UMG",
			"SlateCore",
			"Sockets",
			"Networking",
			"StructUtils"
		});

		if (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux)
		{
			PublicDependencyModuleNames.Add("DisplayCluster");
			PublicDefinitions.Add("HUICR_WITH_NDISPLAY=1");
		}
		else
		{
			PublicDefinitions.Add("HUICR_WITH_NDISPLAY=0");
		}

		bool bHasQuestInput = Target.Platform == UnrealTargetPlatform.Android ||
			(Target.Platform == UnrealTargetPlatform.Win64 && Target.Type == TargetType.Editor);
		PrivateDefinitions.Add("HUICR_WITH_QUEST_INPUT=" + (bHasQuestInput ? "1" : "0"));
		if (bHasQuestInput)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "OculusInteraction", "OculusInteractionPrebuilts", "HeadMountedDisplay", "InputCore" });
		}

		if (Target.Platform == UnrealTargetPlatform.Android)
		{
			// MRUK's public anchor and subsystem headers include types from these private SDK dependencies.
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"MRUtilityKit", "OculusXRAnchors", "ProceduralMeshComponent", "Json", "AndroidPermission"
			});
		}
	}
}
