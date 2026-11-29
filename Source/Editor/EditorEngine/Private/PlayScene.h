#pragma once

#include "SceneFile.h"

#include "Scene.h"

namespace libe
{
    // Returns an empty scene handle and the unsupported type if an authored object cannot be copied.
    SharedPtr<Scene> CreatePlayScene(const Scene& source, String& unsupportedType,
        const ScriptActorConstructor& constructor);
}
