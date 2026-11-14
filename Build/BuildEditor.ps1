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

    $binary = "Artifacts/Bin/EditorEngine/$Platform/x64/$Configuration/libe.EditorEngine/libe.EditorEngine"
    if ($Platform -eq 'Windows')
    {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
        $msbuild = $null
        if (Test-Path -LiteralPath $vswhere)
        {
            $msbuild = & $vswhere -latest -prerelease -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild/Current/Bin/MSBuild.exe' | Select-Object -First 1
        }

        if (-not $msbuild)
        {
            $msbuild = (Get-Command 'MSBuild.exe' -ErrorAction Stop).Source
        }

        Invoke-Checked -Command $msbuild -Arguments @(
            'libeEngine.sln', '-restore', '-m', "-p:Configuration=$Configuration", '-p:Platform=x64', '-verbosity:minimal'
        )
        $binary = Join-Path $engineRoot ($binary + '.exe')
        if ($SmokeTest)
        {
            Invoke-Checked -Command 'dotnet' -Arguments @(
                'run', '--project', 'Source/Tools/EditorSmokeTest/EditorSmokeTest.csproj', '--configuration', $Configuration,
                '--', $binary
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
        $cmakeSource = "Artifacts/Projects/EditorEngine/Linux/x64/$Configuration"
        $cmakeBuild = "Artifacts/Obj/EditorEngine/Linux/x64/$Configuration/CMake"
        Invoke-Checked -Command 'wsl' -Arguments @(
            '--cd', $linuxRoot, '--exec', 'cmake', '-S', $cmakeSource, '-B', $cmakeBuild,
            '-G', 'Unix Makefiles', "-DCMAKE_CXX_COMPILER=$LinuxCompiler"
        )
        Invoke-Checked -Command 'wsl' -Arguments @(
            '--cd', $linuxRoot, '--exec', 'cmake', '--build', $cmakeBuild, '--parallel', [string][Environment]::ProcessorCount
        )
        if ($SmokeTest)
        {
            $probe = "Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/$Configuration"
            Invoke-Checked -Command 'dotnet' -Arguments @(
                'publish', 'Source/Tools/EditorSmokeTest/EditorSmokeTest.csproj', '-r', 'linux-x64',
                '--self-contained', '-c', $Configuration, '-o', $probe, '--nologo', '--verbosity', 'minimal'
            )
            Invoke-Checked -Command 'wsl' -Arguments @('--cd', $linuxRoot, '--exec', 'chmod', '+x', "$probe/EditorSmokeTest")
            Invoke-Checked -Command 'wsl' -Arguments @('--cd', $linuxRoot, '--exec', "$probe/EditorSmokeTest", $binary)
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
