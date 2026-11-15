[CmdletBinding()]
param(
    [ValidateRange(16, 1048576)]
    [int]$Count = 16384,

    [ValidateRange(3, 101)]
    [int]$Samples = 9,

    [uint32]$Seed = 1729,

    [switch]$Specializations,

    [switch]$Extended,

    [switch]$Disassemble
)

$ErrorActionPreference = 'Stop'
if (-not $IsWindows)
{
    throw 'Run this comparison on Windows with the Visual Studio C++ tools and Windows SDK.'
}

if ($Specializations -and $Extended)
{
    throw 'Choose Specializations or Extended.'
}

if ($Samples % 2 -eq 0)
{
    throw 'Samples must be odd.'
}

$engineRoot = Split-Path -Parent $PSScriptRoot
Push-Location $engineRoot
try
{
    $buildArguments = @(
        'run', '--project', 'Source/Tools/BuildTool/BuildTool.csproj', '--',
        'build', '--project', '.', '--target', 'NumericsBenchmark',
        '--platform', 'Windows', '--configuration', 'Release'
    )
    & dotnet @buildArguments
    if ($LASTEXITCODE -ne 0)
    {
        throw 'Benchmark build failed.'
    }

    $resultDirectory = Join-Path $engineRoot 'Artifacts/Benchmarks/Numerics'
    New-Item -ItemType Directory -Path $resultDirectory -Force | Out-Null
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
    $resultPath = Join-Path $resultDirectory "$stamp.csv"
    $processor = (Get-CimInstance Win32_Processor | Select-Object -ExpandProperty Name) -join '; '
    "# CPU=$processor" | Set-Content -LiteralPath $resultPath -Encoding utf8
    '# BuildTool Release: /O2 /MD /DNDEBUG; MSVC default /fp:precise; x64 default ISA; no LTCG/fast-math' |
        Add-Content -LiteralPath $resultPath -Encoding utf8
    $binary = Join-Path $engineRoot 'Artifacts/Bin/NumericsBenchmark/Windows/x64/Release/libe.NumericsBenchmark/libe.NumericsBenchmark.exe'
    $benchmarkArguments = @($Count, $Samples, $Seed)
    if ($Specializations)
    {
        $benchmarkArguments += 'specializations'
    }
    elseif ($Extended)
    {
        $benchmarkArguments += 'extended'
    }

    & $binary @benchmarkArguments | Tee-Object -Variable benchmarkOutput
    $benchmarkExitCode = $LASTEXITCODE
    $benchmarkOutput | Add-Content -LiteralPath $resultPath -Encoding utf8
    if ($benchmarkExitCode -ne 0)
    {
        throw "Benchmark failed; see $resultPath"
    }

    Write-Host "Results: $resultPath"
    if ($Disassemble)
    {
        $commandPath = Join-Path $engineRoot 'Artifacts/Projects/NumericsBenchmark/Windows/x64/Release/compile_commands.json'
        $compileCommands = @(Get-Content -LiteralPath $commandPath -Raw | ConvertFrom-Json)
        $sourceName = if ($Specializations)
        {
            'Specializations.cpp'
        }
        else
        {
            'Main.cpp'
        }

        $compileCommand = $compileCommands | Where-Object { (Split-Path -Leaf $_.file) -eq $sourceName } | Select-Object -First 1
        $dumpbin = Join-Path (Split-Path -Parent $compileCommand.arguments[0]) 'dumpbin.exe'
        $assemblyPath = Join-Path $resultDirectory "$stamp.asm.txt"
        & $dumpbin /nologo /disasm:nobytes $compileCommand.output | Set-Content -LiteralPath $assemblyPath -Encoding utf8
        if ($LASTEXITCODE -ne 0)
        {
            throw 'Disassembly failed.'
        }

        Write-Host "Disassembly: $assemblyPath"
    }
}
finally
{
    Pop-Location
}
