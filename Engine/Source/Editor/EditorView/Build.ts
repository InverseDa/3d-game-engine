import {
    ModuleBuild,
    OutputType,
    TargetType,
    type ModuleConfiguration,
    type Target,
} from "../../../Builder/Runtime/Api.ts";

export default class EditorViewBuild extends ModuleBuild {
    public readonly Name = "EditorView";

    public Configure(Target: Target, Configuration: ModuleConfiguration): void {
        if (Target.TargetType !== TargetType.Editor) {
            Configuration.Output = OutputType.None;
            return;
        }
        Configuration.PublicDependencies.push(
            "Application",
            "Asset",
            "AssetLoading",
            "Core",
            "EditorCore",
            "FileSystem",
            "Platform",
            "RHI",
            "Renderer",
            "Scene",
            "Spdlog",
            "World",
            "WorldRenderer",
        );
        // EditorView is the ONLY module in the engine permitted to include ImGui.
        Configuration.PrivateDependencies.push("ImGui");
    }
}
