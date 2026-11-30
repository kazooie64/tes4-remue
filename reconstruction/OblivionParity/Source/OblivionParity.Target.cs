using UnrealBuildTool;
public class OblivionParityTarget : TargetRules {
    public OblivionParityTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("OblivionParity");
    }
}
