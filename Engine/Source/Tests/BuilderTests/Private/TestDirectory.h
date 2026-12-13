#pragma once

#include "Containers/Array.h"
#include "Containers/String.h"

namespace LE
{

// Each fixture owns a fresh directory. Only explicitly registered files and
// empty directories are removed, even when a test returns early.
class FTestDirectory
{
public:
    FTestDirectory();
    ~FTestDirectory();
    FTestDirectory(const FTestDirectory&) = delete;
    FTestDirectory& operator=(const FTestDirectory&) = delete;

    bool IsValid() const { return !Root.IsEmpty(); }
    StringView GetRoot() const { return Root.View(); }
    bool CreateSubdirectory(StringView RelativePath);
    String FilePath(StringView RelativePath);

private:
    String Root;
    Array<String> Directories;
    Array<String> Files;
};

} // namespace LE
