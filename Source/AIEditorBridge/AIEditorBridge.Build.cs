using UnrealBuildTool;

public class AIEditorBridge : ModuleRules
{
    public AIEditorBridge(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "Json", "UnrealEd", "Niagara",
            "NiagaraCore", "NiagaraShader", "RHI", "RenderCore", "AssetRegistry"
        });
    }
}
