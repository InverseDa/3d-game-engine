# Cooked asset format

`AssetFormat` defines the binary `.leasset` files consumed by the runtime. The importer rebuilds these files from version-controlled source data and stable asset identities. All lengths are byte counts. Unsigned integers use little-endian 32-bit fields, float fields use IEEE-754 binary32 in little-endian order, and UUIDs use 16 bytes in canonical UUID order. Fields are packed explicitly.

| Offset | Field |
|---|---|
| 0 | Four magic bytes `LEAS` |
| 4 | Payload version, checked against the logical asset type |
| 8 | Logical asset type UUID |
| 24 | Persistent asset UUID |
| 40 | Virtual path length |
| 44 | Payload length |
| 48 | Canonical UTF-8 virtual path, with no terminator, followed immediately by payload |

Both UUIDs must be non-nil. Path bytes must already match the `FSoftAssetPath` canonical spelling and use only ASCII so catalogs can check case aliases consistently. The format rejects path segments ending in a dot and the case-insensitive Windows stems `CON`, `PRN`, `AUX`, `NUL`, `COM1` through `COM9`, and `LPT1` through `LPT9`. Physical source and mount directories can use Unicode.

The file has no trailing padding. The complete file is capped at 128 MiB and the path at 1,024 bytes, so catalog readers can inspect at most 1,072 prefix bytes with the full file length. Header inspection borrows path bytes from the prefix and validates the declared payload length. Typed decoding checks the expected type and validates its payload separately.

| Type | Stable type UUID | v1 payload | v2 payload | v3 payload | v4 payload |
|---|---|---|---|---|---|
| Mesh | `a2000000-0000-4000-8000-000000000001` | Vertex count, index count, packed XYZ positions, packed zero-based indices | Vertex count, index count, packed XYZ positions, one packed UV pair per vertex, packed zero-based indices | Vertex count, index count, flags, packed XYZ positions, optional packed UV pairs, packed XYZ normals, packed zero-based indices | As v3 with packed XYZW tangents between normals and indices |
| Material | `a2000000-0000-4000-8000-000000000002` | Three finite non-negative floats in linear RGB order | The same RGB followed by one non-nil Base Color texture Asset UUID | Texture flags, PBR factors and packed texture UUIDs | Unsupported |
| CPU texture | `a2000000-0000-4000-8000-000000000003` | Width, height, tightly packed RGBA8 bytes in row order | Unsupported | Unsupported | Unsupported |

Mesh v3 uses a 12-byte payload header. The two counts and flags are three unsigned 32-bit integers. Flags bit 0 marks a UV plane with one pair per vertex. All other bits must be zero. The normal plane is required and contains one finite normal per vertex. Squared length may differ from 1 by at most `1e-4`. Mesh v1/v2 decode with an empty normal array.

Mesh positions and UVs must be finite. UVs use a top-left origin and may extend outside the unit square. The vertex count is between 1 and 1,000,000. The index count is a positive multiple of three up to 3,000,000. Each index is less than the vertex count. The decoder derives the local axis-aligned bounding box from all positions. CPU texture dimensions each range from 1 to 4,096, with exactly four bytes per pixel and no row padding. Importing PPM supplies an opaque alpha channel.

Mesh v4 keeps the v3 header and UV flag. Bit 1 is required and marks one tangent per vertex. The remaining bits must be zero. The squared length of XYZ must be within `1e-4` of 1, and W must be +1 or −1 for handedness. Meshes with normals and no tangents encode as v3. Positions with optional UVs and no normals encode as v1 or v2 respectively.

Material v3 starts with a 44-byte header. A 32-bit texture mask precedes ten floats in this order — Base Color RGB, metallic factor, roughness factor, normal scale, occlusion strength and emissive RGB. Color channels and normal scale must be finite and non-negative. Metallic, roughness and occlusion strength are in [0, 1]. Bits 0 through 4 correspond to Base Color, MetallicRoughness, Normal, Occlusion and Emissive. Each set bit contributes one non-nil UUID in ascending bit order. Higher bits must be zero.

The writer uses material v3 when a non-Base-Color texture is present or a PBR factor differs from its default. The defaults are metallic 0, roughness 1, normal scale 1, occlusion strength 1 and black emissive. Otherwise a plain color uses v1 and a color with a Base Color texture uses v2. CPU textures stay at v1. Reimport retains the asset UUID, type and path.

Encode and decode preserve the caller's output on error. Decode rejects unsupported versions, malformed lengths, type mismatches and invalid payloads. Encoding the same ID, canonical path, and payload values produces identical bytes. Runtime handles and GPU resources are created after decoding.
