<#
.SYNOPSIS
Bootstraps BuildTool and generates editing projects without a pre-existing solution.
.EXAMPLE
./Scripts/GenerateProjects.ps1
.EXAMPLE
./Scripts/GenerateProjects.ps1 -Ide vscode -Configuration Release
.NOTES
Requires .NET 11 SDK. VS Code generation requires a matching native compiler host.
Use GenerateProjects.sh inside WSL/Linux or macOS without PowerShell.
#>
[CmdletBinding()]
param(
    [ValidateNotNullOrEmpty()]
    [string]$Target = 'EditorEngine',

    [ValidateSet('Windows', 'Linux', 'MacOS')]
    [string]$Platform = $(
        if ($IsMacOS)
        {
            'MacOS'
        }
        elseif ($IsLinux)
        {
            'Linux'
        }
        else
        {
            'Windows'
        }
    ),

    [ValidateSet('visualstudio', 'vscode', 'plan')]
    [string]$Ide = $(
        if ($IsMacOS -or $IsLinux)
        {
            'vscode'
        }
        elseif ($Platform -eq 'Windows')
        {
            'visualstudio'
        }
        else
        {
            'plan'
        }
    ),

    [ValidateSet('Debug', 'DebugGame', 'Development', 'Release')]
    [string]$Configuration = 'Development',

    [string]$Compiler = 'default'
)

$ErrorActionPreference = 'Stop'
if (-not (Get-Command dotnet -CommandType Application -ErrorAction SilentlyContinue))
{
    throw 'Install the .NET 11 SDK and make dotnet available on PATH before generating projects.'
}

$engineRoot = Split-Path -Parent $PSScriptRoot
$arguments = @(
    'run', '--project', (Join-Path $engineRoot 'Source/Tools/BuildTool/BuildTool.csproj'), '--no-launch-profile', '--',
    'generate', '--project', $engineRoot, '--target', $Target, '--platform', $Platform, '--ide', $Ide
)
if ($Ide -eq 'vscode')
{
    $arguments += @('--configuration', $Configuration, '--compiler', $Compiler)
}
elseif ($Configuration -ne 'Development' -or $Compiler -ne 'default')
{
    throw '-Configuration and -Compiler require -Ide vscode.'
}

& dotnet @arguments | Out-Host
if ($LASTEXITCODE -ne 0)
{
    throw "Project generation failed with exit code $LASTEXITCODE. See the BuildTool diagnostics above."
}
