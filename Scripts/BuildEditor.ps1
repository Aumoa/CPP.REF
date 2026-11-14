[CmdletBinding()]
param(
    [ValidateSet('Windows', 'Linux')]
    [string]$Platform = 'Windows',

    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',

    [string]$LinuxCompiler = 'clang++',
    [switch]$SmokeTest,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
if ($SmokeTest -and $Run)
{
    throw 'Choose either -SmokeTest or -Run.'
}

function Invoke-Checked
{
    param([string]$Command, [string[]]$Arguments)

    & $Command @Arguments | Out-Host
    if ($LASTEXITCODE -ne 0)
    {
        throw "$Command failed with exit code $LASTEXITCODE."
    }
}

$engineRoot = Split-Path -Parent $PSScriptRoot
Push-Location $engineRoot
try
{
    Invoke-Checked -Command 'dotnet' -Arguments @(
        'run', '--project', 'Source/Tools/BuildTool/BuildTool.csproj', '--',
        'generate', '--project', '.', '--target', 'EditorEngine', '--platform', $Platform
    )

    $captures = "Artifacts/Tests/EditorSmokeTest/$Platform/$Configuration"
    $binary = "Artifacts/Bin/EditorEngine/$Platform/x64/$Configuration/libe.EditorEngine/libe.EditorEngine"
    if ($Platform -eq 'Windows')
    {
        Invoke-Checked -Command 'dotnet' -Arguments @(
            'run', '--project', 'Source/Tools/BuildTool/BuildTool.csproj', '--',
            'build', '--project', '.', '--target', 'EditorEngine', '--platform', 'Windows', '--configuration', $Configuration
        )
        $binary = Join-Path $engineRoot ($binary + '.exe')
        if ($SmokeTest)
        {
            Invoke-Checked -Command 'dotnet' -Arguments @(
                'run', '--project', 'Source/Tools/EditorSmokeTest/EditorSmokeTest.csproj', '--configuration', $Configuration,
                '--', $binary, (Join-Path $engineRoot $captures)
            )
        }
        elseif ($Run)
        {
            Start-Process -FilePath $binary -Wait
        }
    }
    else
    {
        $linuxRoot = & wsl --exec wslpath -u $engineRoot
        if ($LASTEXITCODE -ne 0)
        {
            throw 'Cannot resolve the repository path in the default WSL distribution.'
        }

        $linuxRoot = $linuxRoot.Trim()
        $builder = "Artifacts/Bin/Tools/BuildTool/Linux/x64/$Configuration"
        Invoke-Checked -Command 'dotnet' -Arguments @(
            'publish', 'Source/Tools/BuildTool/BuildTool.csproj', '-r', 'linux-x64',
            '--self-contained', '-c', $Configuration, '-o', $builder, '--nologo', '--verbosity', 'minimal'
        )
        Invoke-Checked -Command 'wsl' -Arguments @('--cd', $linuxRoot, '--exec', 'chmod', '+x', "$builder/BuildTool")
        Invoke-Checked -Command 'wsl' -Arguments @(
            '--cd', $linuxRoot, '--exec', "$builder/BuildTool", 'build', '--project', '.',
            '--target', 'EditorEngine', '--platform', 'Linux', '--configuration', $Configuration, '--compiler', $LinuxCompiler
        )
        if ($SmokeTest)
        {
            $probe = "Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/$Configuration"
            Invoke-Checked -Command 'dotnet' -Arguments @(
                'publish', 'Source/Tools/EditorSmokeTest/EditorSmokeTest.csproj', '-r', 'linux-x64',
                '--self-contained', '-c', $Configuration, '-o', $probe, '--nologo', '--verbosity', 'minimal'
            )
            Invoke-Checked -Command 'wsl' -Arguments @('--cd', $linuxRoot, '--exec', 'chmod', '+x', "$probe/EditorSmokeTest")
            Invoke-Checked -Command 'wsl' -Arguments @('--cd', $linuxRoot, '--exec', "$probe/EditorSmokeTest", $binary, "$linuxRoot/$captures")
        }
        elseif ($Run)
        {
            Invoke-Checked -Command 'wsl' -Arguments @('--cd', $linuxRoot, '--exec', $binary)
        }
    }
}
finally
{
    Pop-Location
}
