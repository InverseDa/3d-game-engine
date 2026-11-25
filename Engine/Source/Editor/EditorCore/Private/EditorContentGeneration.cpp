#include "EditorCore/EditorContentGeneration.h"

#include "CoreMinimal.h"
#include "Logger/Log.h"

#if PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#elif PLATFORM_MAC
#include <mach-o/dyld.h>
#endif

namespace LE
{

LE_DECLARE_LOG_CATEGORY(LogEditor);

namespace
{

constexpr char PointerPrefixText[] = "{\"generation\":\"";
constexpr char PointerSuffixText[] = "\"}\n";
constexpr StringView PointerPrefix{PointerPrefixText, sizeof(PointerPrefixText) - 1};
constexpr StringView PointerSuffix{PointerSuffixText, sizeof(PointerSuffixText) - 1};
constexpr std::size_t PointerSize = PointerPrefix.Size() + FUuid::CanonicalStringLength + PointerSuffix.Size();
constexpr char SceneFileName[] = "Scene.json";

constexpr std::size_t MaxShaderBytes = 16 * 1024 * 1024;
constexpr std::size_t SpirvHeaderWords = 5;
constexpr uint32 SpirvMagic = 0x07230203u;
constexpr uint32 SpirvEntryPointOpcode = 15;
constexpr uint32 SpirvVertexModel = 0;
constexpr uint32 SpirvFragmentModel = 4;
constexpr const char* VertexEntryPoint = "MainVS";
constexpr const char* FragmentEntryPoint = "MainPS";

bool ReportFileFailure(FEditorContentGenerationDiagnostic& Diagnostic, const char* Code, EFileSystemResult Result) noexcept
{
    Diagnostic.Code = Code;
    Diagnostic.Message = DescribeFileSystemResult(Result);
    Diagnostic.FileResult = Result;
    return false;
}

String ParentDirectory(StringView Path) noexcept
{
    for (std::size_t Index = Path.Size(); Index > 0; --Index)
    {
        if (Path[Index - 1] == '/' || Path[Index - 1] == '\\')
        {
            return String(Path.Substr(0, Index - 1));
        }
    }
    return {};
}

uint32 DecodeLittleEndianWord(const uint8* Bytes) noexcept
{
    return static_cast<uint32>(Bytes[0]) |
           (static_cast<uint32>(Bytes[1]) << 8) |
           (static_cast<uint32>(Bytes[2]) << 16) |
           (static_cast<uint32>(Bytes[3]) << 24);
}

const char* FindShaderValidationFailure(Span<const uint8> Bytes, Span<const uint32> Words,
                                        uint32 ExecutionModel, StringView EntryPoint) noexcept
{
    const uint32 Version = Words[1];
    if (Words[0] != SpirvMagic || Version < 0x00010000u || Version > 0x00010600u ||
        (Version & 0xffu) != 0 || Words[3] == 0 || Words[4] != 0)
    {
        return "invalid SPIR-V header";
    }

    bool bFoundEntryPoint = false;
    for (std::size_t Offset = SpirvHeaderWords; Offset < Words.Size();)
    {
        const uint32 Instruction = Words[Offset];
        const std::size_t WordCount = Instruction >> 16;
        if (WordCount == 0 || WordCount > Words.Size() - Offset)
        {
            return "invalid SPIR-V instruction length";
        }
        if ((Instruction & 0xffffu) == SpirvEntryPointOpcode)
        {
            if (WordCount < 4 || Words[Offset + 2] == 0 || Words[Offset + 2] >= Words[3])
            {
                return "invalid SPIR-V entry point declaration";
            }
            const char* const Name = reinterpret_cast<const char*>(Bytes.Data() + (Offset + 3) * sizeof(uint32));
            const std::size_t Capacity = (WordCount - 3) * sizeof(uint32);
            std::size_t Length = 0;
            while (Length < Capacity && Name[Length] != '\0')
            {
                ++Length;
            }
            if (Length == Capacity)
            {
                return "invalid SPIR-V entry point name";
            }
            bFoundEntryPoint |= Words[Offset + 1] == ExecutionModel && StringView(Name, Length) == EntryPoint;
        }
        Offset += WordCount;
    }
    return bFoundEntryPoint ? nullptr : "expected SPIR-V stage and entry point not present";
}

bool LoadShaderFile(StringView Directory, StringView FileName, uint32 ExecutionModel,
                    StringView EntryPoint, Array<uint32>& OutWords) noexcept
{
    const String Path = JoinEditorPath(Directory, FileName);
    Array<uint8> Bytes;
    const EFileSystemResult Result = ReadContentFile(Path.View(), MaxShaderBytes, Bytes);
    if (Result != EFileSystemResult::Success)
    {
        LE_LOG(LogEditor, Error, "Could not read packaged shader '{}': {}.", Path.Data(), DescribeFileSystemResult(Result));
        return false;
    }
    if (Bytes.Size() <= SpirvHeaderWords * sizeof(uint32) || Bytes.Size() % sizeof(uint32) != 0)
    {
        LE_LOG(LogEditor, Error, "Invalid packaged shader '{}': invalid SPIR-V byte length ({} bytes).", Path.Data(), Bytes.Size());
        return false;
    }

    Array<uint32> Words;
    if (!Words.TryResize(Bytes.Size() / sizeof(uint32)))
    {
        LE_LOG(LogEditor, Error, "Could not allocate aligned bytecode for packaged shader '{}'.", Path.Data());
        return false;
    }
    for (std::size_t Index = 0; Index < Words.Size(); ++Index)
    {
        Words[Index] = DecodeLittleEndianWord(Bytes.Data() + Index * sizeof(uint32));
    }
    if (const char* Failure = FindShaderValidationFailure(Bytes.AsSpan(), Words.AsSpan(), ExecutionModel, EntryPoint))
    {
        LE_LOG(LogEditor, Error, "Invalid packaged shader '{}': {}.", Path.Data(), Failure);
        return false;
    }

    LE_LOG(LogEditor, Info, "Loaded packaged shader: '{}' ({} bytes).", Path.Data(), Bytes.Size());
    OutWords = std::move(Words);
    return true;
}

FSceneShaderBytecode DescribeShader(const Array<uint32>& Words, StringView EntryPoint) noexcept
{
    return {{reinterpret_cast<const char*>(Words.Data()), Words.Size() * sizeof(uint32)}, EntryPoint};
}

} // namespace

const char* GetEditorSampleDisplayName(const EEditorSampleKind Sample) noexcept
{
    switch (Sample)
    {
    case EEditorSampleKind::Lantern:
        return "Lantern";
    case EEditorSampleKind::SolidGeometry:
        return "SolidGeometry";
    case EEditorSampleKind::DirectionalLight:
        return "DirectionalLight";
    case EEditorSampleKind::Demo:
        return "Demo";
    }
    return "Unknown";
}

String GetEditorExecutableDirectory() noexcept
{
#if PLATFORM_WINDOWS
    Array<wchar_t> ModulePath;
    if (!ModulePath.TryResize(32768))
    {
        return {};
    }
    const DWORD PathLength = GetModuleFileNameW(nullptr, ModulePath.Data(), static_cast<DWORD>(ModulePath.Size()));
    if (PathLength == 0 || PathLength >= ModulePath.Size())
    {
        return {};
    }

    const int SourceLength = static_cast<int>(PathLength);
    const int ByteCount = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, ModulePath.Data(), SourceLength, nullptr, 0, nullptr, nullptr);
    Array<char> Utf8;
    if (ByteCount <= 0 || !Utf8.TryResize(static_cast<std::size_t>(ByteCount)) ||
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, ModulePath.Data(), SourceLength, Utf8.Data(), ByteCount, nullptr, nullptr) != ByteCount)
    {
        return {};
    }
    return ParentDirectory(StringView(Utf8.Data(), Utf8.Size()));
#elif PLATFORM_MAC
    uint32 BufferSize = 0;
    _NSGetExecutablePath(nullptr, &BufferSize);
    Array<char> Buffer;
    if (BufferSize == 0 || !Buffer.TryResize(BufferSize) || _NSGetExecutablePath(Buffer.Data(), &BufferSize) != 0)
    {
        return {};
    }
    return ParentDirectory(StringView(Buffer.Data()));
#else
    return {};
#endif
}

String JoinEditorPath(StringView Directory, StringView Name) noexcept
{
    String Result(Directory);
    if (!Directory.IsEmpty() && Directory[Directory.Size() - 1] != '/' && Directory[Directory.Size() - 1] != '\\')
    {
        Result.Append("/");
    }
    Result.Append(Name);
    return Result;
}

bool ResolveEditorContentGeneration(const StringView PublicationRoot, FEditorContentGeneration& Out, FEditorContentGenerationDiagnostic& Diagnostic) noexcept
{
    Diagnostic = {};
    String PointerPath;
    if (const auto Result = ResolveContentFile(PublicationRoot, "current.json", PointerPath); Result != EFileSystemResult::Success)
    {
        return ReportFileFailure(Diagnostic, "generation_pointer_unreadable", Result);
    }

    Array<uint8> PointerBytes;
    if (const auto Result = ReadContentFile(PointerPath.View(), PointerSize, PointerBytes); Result != EFileSystemResult::Success)
    {
        const char* const Code = Result == EFileSystemResult::LimitExceeded ? "generation_pointer_invalid" : "generation_pointer_unreadable";
        return ReportFileFailure(Diagnostic, Code, Result);
    }

    const StringView Pointer(reinterpret_cast<const char*>(PointerBytes.Data()), PointerBytes.Size());
    if (Pointer.Size() != PointerSize || Pointer.Substr(0, PointerPrefix.Size()) != PointerPrefix ||
        Pointer.Substr(PointerPrefix.Size() + FUuid::CanonicalStringLength, PointerSuffix.Size()) != PointerSuffix)
    {
        Diagnostic.Code = "generation_pointer_invalid";
        Diagnostic.Message = "current.json is not in the published generation format";
        return false;
    }

    const StringView PublishedId = Pointer.Substr(PointerPrefix.Size(), FUuid::CanonicalStringLength);
    FUuid Id;
    if (!FUuid::TryParse(PublishedId, Id) || !Id.IsValid())
    {
        Diagnostic.Code = "generation_pointer_invalid";
        Diagnostic.Message = "current.json does not contain a canonical non-nil generation UUID";
        return false;
    }
    Diagnostic.GenerationId = Id;

    String RelativeScenePath;
    if (!RelativeScenePath.TryAssign("generations/") || !RelativeScenePath.TryAppend(PublishedId) ||
        !RelativeScenePath.TryAppend("/") || !RelativeScenePath.TryAppend(SceneFileName))
    {
        return ReportFileFailure(Diagnostic, "generation_out_of_memory", EFileSystemResult::OutOfMemory);
    }
    String ScenePath(Out.ScenePath.GetAllocator());
    if (const auto Result = ResolveContentFile(PublicationRoot, RelativeScenePath.View(), ScenePath); Result != EFileSystemResult::Success)
    {
        return ReportFileFailure(Diagnostic, "generation_layout_invalid", Result);
    }

    String AssetRoot(Out.AssetRoot.GetAllocator());
    const auto DirectorySize = ScenePath.Size() - (sizeof(SceneFileName) - 1);
    if (!AssetRoot.TryAssign(ScenePath.View().Substr(0, DirectorySize)) || !AssetRoot.TryAppend("Assets"))
    {
        return ReportFileFailure(Diagnostic, "generation_out_of_memory", EFileSystemResult::OutOfMemory);
    }
    Out.Id = Id;
    Out.ScenePath.Swap(ScenePath);
    Out.AssetRoot.Swap(AssetRoot);
    return true;
}

bool FEditorShaderBundle::Load(const StringView ExecutableDirectory) noexcept
{
    const String ShaderDirectory = JoinEditorPath(ExecutableDirectory, "Shaders/Vulkan");
    FEditorShaderBundle Candidate;
    if (!LoadShaderFile(ShaderDirectory.View(), "BasePassVS.spv", SpirvVertexModel, VertexEntryPoint, Candidate.BasePassVertex) ||
        !LoadShaderFile(ShaderDirectory.View(), "BasePassPS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.BasePassPixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "PostProcessVS.spv", SpirvVertexModel, VertexEntryPoint, Candidate.PostProcessVertex) ||
        !LoadShaderFile(ShaderDirectory.View(), "PostProcessPS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.PostProcessPixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "ShadowDepthVS.spv", SpirvVertexModel, VertexEntryPoint, Candidate.ShadowDepthVertex) ||
        !LoadShaderFile(ShaderDirectory.View(), "CanvasVS.spv", SpirvVertexModel, VertexEntryPoint, Candidate.CanvasVertex) ||
        !LoadShaderFile(ShaderDirectory.View(), "CanvasPS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.CanvasPixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "OverlayVS.spv", SpirvVertexModel, VertexEntryPoint, Candidate.OverlayVertex) ||
        !LoadShaderFile(ShaderDirectory.View(), "OverlayPS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.OverlayPixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "SkyPassVS.spv", SpirvVertexModel, VertexEntryPoint, Candidate.SkyPassVertex) ||
        !LoadShaderFile(ShaderDirectory.View(), "SkyPassPS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.SkyPassPixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "SkyEnvBakePS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.SkyEnvBakePixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "IBLConvolvePS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.IBLConvolvePixel) ||
        !LoadShaderFile(ShaderDirectory.View(), "BRDFLUTPS.spv", SpirvFragmentModel, FragmentEntryPoint, Candidate.BRDFLUTPixel))
    {
        return false;
    }
    *this = std::move(Candidate);
    return true;
}

FSceneRenderShaders FEditorShaderBundle::GetShaders() const noexcept
{
    FSceneRenderShaders Shaders{};
    Shaders.BasePassVertex = DescribeShader(BasePassVertex, VertexEntryPoint);
    Shaders.BasePassPixel = DescribeShader(BasePassPixel, FragmentEntryPoint);
    Shaders.PostProcessVertex = DescribeShader(PostProcessVertex, VertexEntryPoint);
    Shaders.PostProcessPixel = DescribeShader(PostProcessPixel, FragmentEntryPoint);
    Shaders.ShadowDepthVertex = DescribeShader(ShadowDepthVertex, VertexEntryPoint);
    Shaders.CanvasVertex = DescribeShader(CanvasVertex, VertexEntryPoint);
    Shaders.CanvasPixel = DescribeShader(CanvasPixel, FragmentEntryPoint);
    Shaders.OverlayVertex = DescribeShader(OverlayVertex, VertexEntryPoint);
    Shaders.OverlayPixel = DescribeShader(OverlayPixel, FragmentEntryPoint);
    Shaders.SkyPassVertex = DescribeShader(SkyPassVertex, VertexEntryPoint);
    Shaders.SkyPassPixel = DescribeShader(SkyPassPixel, FragmentEntryPoint);
    Shaders.SkyEnvBakePixel = DescribeShader(SkyEnvBakePixel, FragmentEntryPoint);
    Shaders.IBLConvolvePixel = DescribeShader(IBLConvolvePixel, FragmentEntryPoint);
    Shaders.BRDFLUTPixel = DescribeShader(BRDFLUTPixel, FragmentEntryPoint);
    return Shaders;
}

Span<const char> FEditorShaderBundle::GetBaselineBasePassPixelBytes() const noexcept
{
    return {reinterpret_cast<const char*>(BasePassPixel.Data()), BasePassPixel.Size() * sizeof(uint32)};
}

} // namespace LE
