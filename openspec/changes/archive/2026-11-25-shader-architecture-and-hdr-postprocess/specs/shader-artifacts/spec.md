# Shader Artifacts Delta

## MODIFIED Requirements

### Requirement: Stage shader artifacts with their target variant

The Game and Editor build SHALL compile Vulkan shaders from the standalone `Engine/Shaders/` root (organized into `Common/`, `Contracts/`, `Shading/`, and `Passes/`) and stage `BasePassVS`, `BasePassPS`, `ShadowDepthVS`, `PostProcessVS`, and `PostProcessPS` in the corresponding executable's `Shaders/Vulkan` directory. Each shader artifact SHALL track its entry source and transitive relative includes within `Engine/Shaders/`. A failed compile SHALL preserve the previous valid artifact.

#### Scenario: Rebuild only shaders affected by a shared include
- **WHEN** a developer changes a shared include under `Engine/Shaders/Contracts/` or `Engine/Shaders/Shading/` and rebuilds the same target
- **THEN** only the shaders that transitively consume the include are recompiled, unrelated shader outputs are retained, and a following unchanged build does no shader work

#### Scenario: Reject an include that escapes Engine/Shaders
- **WHEN** a shader source references a relative include that resolves outside `Engine/Shaders/`
- **THEN** the build fails with a diagnostic identifying the offending source and include without overwriting the previous valid artifact

#### Scenario: Report a shader compile failure
- **WHEN** a shader input fails compilation
- **THEN** the build identifies the source and compiler failure and preserves the destination artifact
