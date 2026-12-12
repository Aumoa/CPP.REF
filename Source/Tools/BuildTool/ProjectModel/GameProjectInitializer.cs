namespace BuildTool.ProjectModel;

internal static class GameProjectInitializer
{
    public static string Initialize(string directory, string? name)
    {
        var root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory));
        if (File.Exists(root) || (Directory.Exists(root) && Directory.EnumerateFileSystemEntries(root).Any()))
        {
            throw new InvalidOperationException($"Game initialization requires a new or empty directory: {root}");
        }

        name ??= Path.GetFileName(root);
        Manifest.ValidateName(name);
        var moduleId = name + ".Game";
        var playerTarget = name + "Player";
        var moduleDirectory = Path.Combine(root, "Source", "Game");
        var privateDirectory = Path.Combine(moduleDirectory, "Private");
        var targetDirectory = Path.Combine(root, "Targets");
        var manifestPath = Path.Combine(root, name + Manifest.Extension);

        WriteNewFile(Path.Combine(moduleDirectory, "GameModule.Module.cs"), $$"""
            using BuildTool.Rules;

            public sealed class GameModule : ModuleRules
            {
                public override ModuleDefinition Evaluate(BuildContext context) => new()
                {
                    Id = "{{moduleId}}",
                    Role = ModuleRole.Runtime,
                    GenerateReflection = true,
                    PublicIncludePaths = ["Public"],
                    PrivateIncludePaths = ["Private"],
                    TestPaths = ["Tests"],
                    PrivateDependencies = context.Target == "{{playerTarget}}" || context.TargetType == TargetType.Server
                        ? ["libe.Engine", "libe.Launch"]
                        : ["libe.Engine"],
                    ManagedReferences = ["libe.Engine"],
                };
            }
            """);
        WriteNewFile(Path.Combine(privateDirectory, "GameApplication.cpp"), $$"""
            #include "BuildConfig.h"

            #if !LIBE_EDITOR
            #include "Launch.h"

            namespace libe
            {
                ApplicationDesc GetApplicationDesc()
                {
                    return ApplicationDesc
                    {
                        .Window =
                        {
                            .Title = "{{name}}",
                        },
                    };
                }
            }
            #endif
            """);
        WriteNewFile(Path.Combine(moduleDirectory, "Scripts", "PlayerStartup.cs"), """
            using libe;

            namespace LibeGame;

            public static class PlayerStartup
            {
                public static void Start()
                {
                    new SceneActorFactory().RegisterForPlayerStartup();
                }
            }
            """);
        WriteNewFile(Path.Combine(targetDirectory, name + ".Target.json"), $$"""
            {
              "schemaVersion": 1,
              "name": "{{name}}",
              "outputKind": "WindowedExecutable",
              "entryModule": "libe.EditorEngine",
              "scriptEntryPoint": "libe.EditorStartup",
              "additionalModules": ["{{moduleId}}"],
              "startupModule": "{{moduleId}}"
            }
            """);
        WriteNewFile(Path.Combine(targetDirectory, playerTarget + ".Target.json"), $$"""
            {
              "schemaVersion": 1,
              "name": "{{playerTarget}}",
              "outputKind": "WindowedExecutable",
              "entryModule": "{{moduleId}}",
              "scriptEntryPoint": "LibeGame.PlayerStartup"
            }
            """);
        WriteNewFile(Path.Combine(targetDirectory, name + "Server.Target.json"), $$"""
            {
              "schemaVersion": 1,
              "name": "{{name}}Server",
              "type": "Server",
              "outputKind": "Executable",
              "entryModule": "{{moduleId}}",
              "scriptEntryPoint": "LibeGame.PlayerStartup"
            }
            """);
        WriteNewFile(Path.Combine(root, "ProjectSettings", "BuildSettings.yaml"), """
            version: 1
            scenes: []
            """);
        WriteNewFile(Path.Combine(root, "Assets", ".gitkeep"), "");
        WriteNewFile(Path.Combine(root, ".gitignore"), """
            /Artifacts/
            /*.sln
            /*.slnx
            /*.slnf
            /*.code-workspace
            /.vs/
            /.vscode/
            """);
        WriteNewFile(Path.Combine(root, ".gitattributes"), """
            *.sh text eol=lf
            *.libeasset binary
            *.libeasset.meta text eol=lf
            """);
        WriteProjectScripts(root, name);
        WriteNewFile(manifestPath, $$"""
            {
              "schemaVersion": 3,
              "name": "{{name}}",
              "owner": "Game",
              "playerTarget": "{{playerTarget}}"
            }
            """);
        return manifestPath;
    }

    private static void WriteProjectScripts(string root, string name)
    {
        var scripts = Path.Combine(root, "Scripts");
        WriteNewFile(Path.Combine(scripts, "GenerateProjects.ps1"), $$"""
            [CmdletBinding()]
            param(
                [ValidateNotNullOrEmpty()]
                [string]$EnginePath = $env:LIBE_ENGINE_PATH
            )

            $ErrorActionPreference = 'Stop'
            $projectRoot = Split-Path -Parent $PSScriptRoot
            if (-not $EnginePath)
            {
                $EnginePath = Join-Path (Split-Path -Parent $projectRoot) 'libeEngine'
            }
            if (-not (Test-Path -LiteralPath (Join-Path $EnginePath 'Source/Tools/BuildTool/BuildTool.csproj') -PathType Leaf))
            {
                throw "BuildTool was not found under '$EnginePath'. Specify the engine directory with -EnginePath."
            }
            if (-not (Get-Command dotnet -CommandType Application -ErrorAction SilentlyContinue))
            {
                throw 'Install the .NET 11 SDK and make dotnet available on PATH.'
            }

            $engineRoot = (Resolve-Path -LiteralPath $EnginePath).Path
            $arguments = @(
                'run', '--project', (Join-Path $engineRoot 'Source/Tools/BuildTool/BuildTool.csproj'), '--no-launch-profile', '--',
                'generate', '--project', (Join-Path $projectRoot '{{name}}.libeproj'),
                '--engine', $engineRoot, '--target', '{{name}}'
            )
            if ($IsLinux -or $IsMacOS)
            {
                $arguments += @('--ide', 'vscode', '--configuration', 'Development')
            }
            else
            {
                $arguments += @('--platform', 'Windows', '--ide', 'visualstudio')
            }

            Push-Location -LiteralPath $engineRoot
            try
            {
                & dotnet @arguments | Out-Host
                if ($LASTEXITCODE -ne 0)
                {
                    throw "Project generation failed with exit code $LASTEXITCODE. See the BuildTool diagnostics above."
                }
            }
            finally
            {
                Pop-Location
            }
            """);

        var shellScript = Path.Combine(scripts, "GenerateProjects.sh");
        WriteNewFile(shellScript, $$"""
            #!/usr/bin/env bash
            set -euo pipefail

            usage='Usage: GenerateProjects.sh [--engine-path /path/to/libeEngine]'
            if [[ $# -eq 1 && ( "$1" == --help || "$1" == -h ) ]]; then
                printf '%s\n' "$usage"
                exit 0
            fi

            script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
            project_root="$(cd -- "$script_dir/.." && pwd -P)"
            engine_path="${LIBE_ENGINE_PATH:-$(dirname -- "$project_root")/libeEngine}"
            if [[ $# -ne 0 ]]; then
                if [[ $# -ne 2 || "$1" != --engine-path || -z "$2" ]]; then
                    printf '%s\n' "$usage" >&2
                    exit 1
                fi
                engine_path="$2"
            fi
            if [[ ! -f "$engine_path/Source/Tools/BuildTool/BuildTool.csproj" ]]; then
                printf 'BuildTool was not found under %s. Set --engine-path to the engine directory.\n' "$engine_path" >&2
                exit 1
            fi
            engine_root="$(cd -- "$engine_path" && pwd -P)"

            if ! command -v dotnet >/dev/null 2>&1 && [[ -x "${HOME:-}/.dotnet/dotnet" ]]; then
                export PATH="$HOME/.dotnet:$PATH"
            fi
            if ! command -v dotnet >/dev/null 2>&1; then
                printf '%s\n' 'Install the .NET 11 SDK and make dotnet available on PATH.' >&2
                exit 1
            fi

            cd -- "$engine_root"
            exec dotnet run --project "$engine_root/Source/Tools/BuildTool/BuildTool.csproj" --no-launch-profile -- \
                generate --project "$project_root/{{name}}.libeproj" --engine "$engine_root" --target '{{name}}' \
                --ide vscode --configuration Development
            """);
        if (!OperatingSystem.IsWindows())
        {
            var mode = File.GetUnixFileMode(shellScript);
            File.SetUnixFileMode(shellScript, mode | UnixFileMode.UserExecute);
        }
    }

    private static void WriteNewFile(string path, string contents)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using var stream = new FileStream(path, FileMode.CreateNew, FileAccess.Write);
        using var writer = new StreamWriter(stream);
        if (contents.Length != 0)
        {
            writer.Write(contents.ReplaceLineEndings("\n"));
            writer.Write('\n');
        }
    }
}
