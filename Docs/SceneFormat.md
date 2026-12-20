# Scene v1 through v5

A scene file is a UTF-8 JSON document. Change the text directly and keep it in version control. Keep entity and asset UUIDs stable when editing an existing entity or asset. To add a new entity, assign a new non-nil lowercase UUID.

```json
{
  "version": 1,
  "entities": [
    {
      "id": "20000000-0000-4000-8000-000000000001",
      "transform": {
        "translation": [0, 0, 0],
        "rotation": [0, 0, 0, 1],
        "scale": [1, 1, 1]
      }
    },
    {
      "id": "20000000-0000-4000-8000-000000000002",
      "parent": "20000000-0000-4000-8000-000000000001",
      "transform": {
        "translation": [1, 0, 0],
        "rotation": [0, 0, 0, 1],
        "scale": [1, 1, 1]
      },
      "mesh": {
        "mesh": "62fdc991-27a8-4a81-a077-647b47fd1f7b",
        "material": "62fdc991-27a8-4a81-a077-647b47fd1f7c",
        "debugName": "Triangle",
        "sortKey": "0"
      }
    },
    {
      "id": "20000000-0000-4000-8000-000000000003",
      "transform": {
        "translation": [0, 0, 3],
        "rotation": [0, 0, 0, 1],
        "scale": [1, 1, 1]
      },
      "camera": {
        "debugName": "Camera",
        "verticalFieldOfViewRadians": 1.05,
        "nearPlane": 0.1,
        "farPlane": 100,
        "priority": 0,
        "active": true
      }
    },
    {
      "id": "20000000-0000-4000-8000-000000000004"
    }
  ]
}
```

Top-level `version` and `entities` are required. The accepted versions are `1`, `2`, `3`, `4` and `5`. An empty `entities` array is valid. Every entity requires only `id`. To omit a component or parent, omit the entire property. A present component requires every listed field.

| Field | Value |
| --- | --- |
| `id` | Unique entity UUID for the scene. |
| `name` | Optional from v4. A display name independent of component debug names. Use 1–1,024 UTF-8 bytes without ASCII control characters. Omit the field to clear it. Names may repeat. |
| `parent` | UUID of another entity in the same scene. A parent and child both need transforms, and the hierarchy must be acyclic. |
| `transform` | Local translation and scale use `[x, y, z]`. Rotation uses a nonzero quaternion `[x, y, z, w]`. Values must be finite float32 values. World normalizes the rotation when applying the transform. |
| `mesh` | `mesh` and `material` are persistent Asset IDs. `debugName` is a string. `sortKey` is a quoted decimal integer from `"0"` through `"18446744073709551615"`, without leading zeros. The string form preserves all 64 bits in editors that use double-precision JSON numbers. |
| `camera` | `debugName` is a string. `verticalFieldOfViewRadians` must be between 0 and π, exclusive. `nearPlane` is positive and `farPlane` is larger. `priority` is a signed 32-bit integer and `active` is a boolean. The active camera selected for rendering requires a valid World transform. |
| `directionalLight` | Scene v2 or later. The object requires `direction`, a finite nonzero world-space ray direction `[x, y, z]`, `color`, a linear RGB triplet with each channel in [0, 1], `intensity`, a finite scalar in [0, 16], and `active`, a boolean. A scene may have one active directional light and any number of inactive directional lights. All authored light values are validated, including inactive lights. |
| `skyAtmosphere` | Scene v3 or later. `rayleighScattering`, `mieScattering` and `groundAlbedo` are triplets with channels in [0, 1]. `mieAnisotropy` is in [−0.99, 0.99], `atmosphereHeightKm` in [1, 200], `sunDiscIntensity` in [0, 1000], and `skyLuminanceFactor` in [0, 32]. `active` is a boolean. |
| `skyLight` | Scene v3 or later. `sourceMode` is `"captureAtmosphere"` or `"specifiedColor"`. `tintColor` is a triplet with channels in [0, 1], `intensity` is in [0, 32], `lowerHemisphereLuminance` is in [0, 4], and `active` is a boolean. |

A scene can have at most one active component of each sky type. All numerical values must be finite, even on inactive components. The [Lantern preview rig](../Engine/Content/Examples/Lantern/PreviewRig.json) shows both sky components alongside a directional light.

In a Scene v2 or later document, add this object to `entities` or edit the component on its existing entity by UUID.

```json
{
  "id": "8a0a5d74-17ef-48e0-a46b-f7105518e707",
  "directionalLight": {
    "direction": [0, 0, -4],
    "color": [1, 0.5, 0.25],
    "intensity": 0.5,
    "active": true
  }
}
```

This light travels along world −Z, so a +Z surface normal faces it. The light needs no transform. Entity position, rotation, scale, and parent transforms have no effect on its direction. Rendering derives a unit direction, and saving preserves the authored direction length. With an active light of intensity 0, direct diffuse light is zero on meshes with authored normals.

A mesh in v5 can add a nonempty `materialOverrides` object alongside `material`, for example `{"baseColor":[1,0.25,0.1],"roughness":0.35}`. Omitted fields inherit the current material. The optional fields `baseColor` and `emissive` are nonnegative linear RGB triples. `metallic`, `roughness` and `occlusionStrength` range from 0 to 1, and `normalScale` is nonnegative. All values must be finite. Remove the object to inherit every field. Texture references remain on the base material.

The decoder accepts keys in any order and rejects unknown or duplicate keys, trailing commas, comments, malformed UTF-8, embedded NUL, invalid IDs, and unsupported versions. The limits are 64 MiB per scene, 65,536 entities, and 1,024 UTF-8 bytes per decoded debug name. JSON number tokens are limited to 127 bytes. The writer uses two-space indentation, fixed field order, and ascending entity UUID order, so repeated saves of the same document are reproducible. Any material override requires v5. Without overrides, an entity with a name requires v4. For unnamed scenes the writer chooses v3 if either sky component is present. Otherwise it chooses v2 for a directional light or v1 when all three component types are absent. Disabled components still count.

Run `SceneTool check SCENE.json MOUNT ABSOLUTE_ASSET_ROOT` to validate the document, hierarchy, and mounted asset references without a window or changes to the source. For example, use mount `Game` and the absolute path to the generated content's `Assets` directory. Invalid light fields report the file and relevant entity and field. Invalid mesh data, including corrupt mesh v3 normals or v4 tangents, reports the referring entity and asset ID. Game then checks whether the world transform of each illuminated mesh can supply a normal matrix. The sample mesh and material can be rebuilt using the asset import commands. [AssetImport.md](AssetImport.md)
