#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include "FileSystem/FileSystem.h"
#include "Renderer/SceneRenderer.h"
#include "Types/Uuid.h"

namespace LE
{

enum class EEditorSampleKind : uint8
{
    Lantern = 0,
    SolidGeometry,
    DirectionalLight,
    Demo,
};

struct FEditorContentGeneration
{
    FUuid Id;
    String AssetRoot;
    String ScenePath;
};

struct FEditorContentGenerationDiagnostic
{
    const char* Code = "ok";
    const char* Message = "";
    EFileSystemResult FileResult = EFileSystemResult::Success;
    FUuid GenerationId;
};

EDITORCORE_API const char* GetEditorSampleDisplayName(EEditorSampleKind Sample) noexcept;
EDITORCORE_API String GetEditorExecutableDirectory() noexcept;
EDITORCORE_API String JoinEditorPath(StringView Directory, StringView Name) noexcept;
EDITORCORE_API bool ResolveEditorContentGeneration(StringView PublicationRoot, FEditorContentGeneration& Out, FEditorContentGenerationDiagnostic& Diagnostic) noexcept;

class EDITORCORE_API FEditorShaderBundle final
{
public:
    bool Load(StringView ExecutableDirectory) noexcept;
    FSceneRenderShaders GetShaders() const noexcept;
    Span<const char> GetBaselineBasePassPixelBytes() const noexcept;

private:
    Array<uint32> BasePassVertex;
    Array<uint32> BasePassPixel;
    Array<uint32> PostProcessVertex;
    Array<uint32> PostProcessPixel;
    Array<uint32> ShadowDepthVertex;
    Array<uint32> CanvasVertex;
    Array<uint32> CanvasPixel;
    Array<uint32> OverlayVertex;
    Array<uint32> OverlayPixel;
    Array<uint32> SkyPassVertex;
    Array<uint32> SkyPassPixel;
    Array<uint32> SkyEnvBakePixel;
    Array<uint32> IBLConvolvePixel;
    Array<uint32> BRDFLUTPixel;
};

} // namespace LE
