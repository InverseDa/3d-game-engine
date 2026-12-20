#pragma once

#include "Scene/Scene.h"

namespace LE
{

// Indices into FScene::GetEntities(), valid until the scene changes structurally.
struct EDITORCORE_API FEditorHierarchy
{
    static constexpr uint32 None = ~uint32{0};
    struct FNode
    {
        uint32 Parent = None;
        uint32 FirstChild = None;
        uint32 NextSibling = None;
    };

    bool Build(const FScene& Scene) noexcept;

    Array<FNode> Nodes;
    uint32 FirstRoot = None;
};

} // namespace LE
