using UnrealBuildTool;
public class OblivionParity : ModuleRules {
    public OblivionParity(ReadOnlyTargetRules Target) : base(Target) {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        // Scenario translation units have independent file-local helpers.
        bUseUnity = false;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore", "Json", "JsonUtilities", "ProceduralMeshComponent", "RHI", "Chaos", "ImageWrapper", "SlateCore" });
        PrivateDependencyModuleNames.Add("ChaosCore");
    }
}
