import {
    ModuleBuild,
    OutputType,
    TargetType,
    type ModuleConfiguration,
    type Target,
} from "../../../Builder/Runtime/Api.ts";

export default class ImGuiBuild extends ModuleBuild {
    public readonly Name = "ImGui";
    public override readonly ThirdParty = true;

    public Configure(Target: Target, Configuration: ModuleConfiguration): void {
        if (Target.TargetType !== TargetType.Editor) {
            Configuration.Output = OutputType.None;
            return;
        }
        Configuration.Output = OutputType.Lib;
        Configuration.IncludePaths.push("[module.SourceRoot]/include");
        Configuration.Defines.IMGUI_DISABLE_OBSOLETE_FUNCTIONS = "1";
        Configuration.ExportDefines.IMGUI_DISABLE_OBSOLETE_FUNCTIONS = "1";
    }
}
