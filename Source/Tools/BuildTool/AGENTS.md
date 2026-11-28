# BuildTool

- Read the [build contract](../../../Docs/AgentGuides/Build.md) before changing rule evaluation, task scheduling, project generation or external game integration. Bootstrap BuildTool without generated bindings or an IDE solution.
- Keep tool bootstrap, reflection and bindings generation, native and managed compilation, and product assembly under BuildTool orchestration. Native IDE projects dispatch builds through BuildTool. Keep host tool outputs separate from artifacts partitioned by target, platform, architecture and configuration.
- Use focused tests in the sibling `BuildTool.Tests` project. Follow the [test scope and build cost guidance](../../../Docs/AgentGuides/Build.md#test-scope-and-build-cost) to choose between in-process evaluation, direct native probes and CLI tests.
