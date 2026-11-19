<#
.SYNOPSIS
Bootstraps BuildTool and generates the editing projects without a pre-existing solution.
.EXAMPLE
./Scripts/GenerateProjects.ps1
.EXAMPLE
./Scripts/GenerateProjects.ps1 -Target Core
.EXAMPLE
./Scripts/GenerateProjects.ps1 -Platform Linux
.NOTES
Requires PowerShell and the .NET 11 SDK on PATH. The first run restores NuGet packages.
Windows generates the root .slnx; Linux generates build plans and preserves that solution.
#>
[CmdletBinding()]
param(
    [ValidateNotNullOrEmpty()]
    [string]$Target = 'EditorEngine',

    [ValidateSet('Windows', 'Linux')]
    [string]$Platform = 'Windows'
)

$ErrorActionPreference = 'Stop'
if (-not (Get-Command dotnet -CommandType Application -ErrorAction SilentlyContinue))
{
    throw 'Install the .NET 11 SDK and make dotnet available on PATH before generating projects.'
}

$engineRoot = Split-Path -Parent $PSScriptRoot
Push-Location $engineRoot
try
{
    # dotnet run restores and builds the tracked tool projects without needing a solution.
    & dotnet run --project 'Source/Tools/BuildTool/BuildTool.csproj' --no-launch-profile -- `
        generate --project . --target $Target --platform $Platform | Out-Host
    if ($LASTEXITCODE -ne 0)
    {
        throw "Project generation failed with exit code $LASTEXITCODE. See the BuildTool diagnostics above."
    }
}
finally
{
    Pop-Location
}
