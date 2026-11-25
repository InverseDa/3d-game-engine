#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"
#include "Renderer/SceneRenderer.h"

namespace LE
{

String GetDemoExecutableDirectory() noexcept;
String JoinDemoPath(StringView Directory, StringView Name) noexcept;

// Keep shader words aligned and alive for the RHI descriptors that borrow them.
class FDemoShaderBundle final
{
public:
    bool Load(StringView ExecutableDirectory) noexcept;
    FSceneRenderShaders GetShaders() const noexcept;

private:
    Array<uint32> BasePassVertex;
    Array<uint32> BasePassPixel;
    Array<uint32> PostProcessVertex;
    Array<uint32> PostProcessPixel;
    Array<uint32> ShadowDepthVertex;
    Array<uint32> SkyPassVertex;
    Array<uint32> SkyPassPixel;
    Array<uint32> SkyEnvBakePixel;
    Array<uint32> IBLConvolvePixel;
    Array<uint32> BRDFLUTPixel;
};

} // namespace LE
