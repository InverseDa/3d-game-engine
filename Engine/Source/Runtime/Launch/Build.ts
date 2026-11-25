import {
    ModuleBuild,
    TargetType,
    type ModuleConfiguration,
    type Target,
} from "../../../Builder/Runtime/Api.ts";

export default class LaunchBuild extends ModuleBuild {
    public readonly Name = "Launch";

    public Configure(Target: Target, Configuration: ModuleConfiguration): void {
        if (Target.TargetType === TargetType.Editor) {
            Configuration.PublicDependencies.push("Core", "EditorView");
            Configuration.Defines.LIMITLESS_EDITOR_TARGET = "1";
            return;
        }
        Configuration.PublicDependencies.push("Core", "DemoApplication");
        Configuration.Defines.LIMITLESS_EDITOR_TARGET = "0";
    }
}
