using UnrealBuildTool;

public class BlueprintQuery : ModuleRules
{
	public BlueprintQuery(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UnrealEd", "AssetRegistry", "BlueprintGraph", "Kismet", "Json", "Slate", "SlateCore" });
	}
}
