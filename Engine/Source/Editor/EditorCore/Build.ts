import {
    ModuleBuild,
    OutputType,
    TargetType,
    type ModuleConfiguration,
    type Target,
} from "../../../Builder/Runtime/Api.ts";

export default class EditorCoreBuild extends ModuleBuild {
    public readonly Name = "EditorCore";

    public Configure(Target: Target, Configuration: ModuleConfiguration): void {
        if (Target.TargetType !== TargetType.Editor && Target.TargetType !== TargetType.Test) {
            Configuration.Output = OutputType.None;
            return;
        }
        Configuration.PublicDependencies.push(
            "Asset",
            "AssetFormat",
            "AssetLoading",
            "Core",
            "FileSystem",
            "Platform",
            "Reflection",
            "RHI",
            "Renderer",
            "Scene",
            "Spdlog",
            "World",
            "WorldRenderer",
        );
    }
}
