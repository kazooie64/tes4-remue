using UnrealBuildTool;
public class OblivionParityEditorTarget : TargetRules {
    public OblivionParityEditorTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("OblivionParity");
    }
}
