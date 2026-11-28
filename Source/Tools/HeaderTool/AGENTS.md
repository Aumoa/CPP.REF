# HeaderTool

- Keep HeaderTool bootstrappable from its tracked C# project without generated bindings or an IDE solution. Put tool tests in the sibling `HeaderTool.Tests` project.
- Read the [reflection and bindings guide](../../../Docs/AgentGuides/Reflection.md) before changing parsing, metadata or binding generation. Scan configured public and private header paths. Preserve deterministic output, module-scoped Assembly and Type metadata, and the hand-written Object root exception.
- When changing generated inputs or output layout, consult the [build contract](../../../Docs/AgentGuides/Build.md) for BuildTool scheduling and project-free compilation.
