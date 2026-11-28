#!/usr/bin/env bash
# Generate native VS Code projects on Linux/macOS. Invoke from any working directory.
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_root="$(cd -- "$script_dir/.." && pwd)"
has_sdk()
{
    command -v dotnet >/dev/null 2>&1 || return 1
    local version
    version="$(dotnet --version 2>/dev/null)" || return 1
    [[ "${version%%.*}" =~ ^[0-9]+$ ]] && (( ${version%%.*} >= 11 ))
}

if ! has_sdk; then
    if [[ -x "${HOME}/.dotnet/dotnet" ]]; then
        export PATH="${HOME}/.dotnet:$PATH"
    fi
    if ! has_sdk; then
        printf '%s\n' 'Install the .NET 11 SDK and make dotnet available on PATH.' >&2
        exit 1
    fi
fi

target=EditorEngine
ide=vscode
configuration=Development
compiler=default
while [[ $# -gt 0 ]]; do
    case "$1" in
        --target|--ide|--configuration|--compiler)
            if [[ $# -lt 2 ]]; then
                printf 'Missing value for %s\n' "$1" >&2
                exit 1
            fi
            case "$1" in
                --target) target="$2" ;;
                --ide) ide="$2" ;;
                --configuration) configuration="$2" ;;
                --compiler) compiler="$2" ;;
            esac
            shift 2
            ;;
        --help|-h)
            printf '%s\n' 'Usage: GenerateProjects.sh [--target EditorEngine] [--ide vscode|plan] [--configuration Debug|DebugGame|Development|Release] [--compiler default|clang|gcc]'
            exit 0
            ;;
        *)
            printf 'Unknown option: %s\n' "$1" >&2
            exit 1
            ;;
    esac
done

args=(generate --project "$project_root" --target "$target" --ide "$ide")
if [[ "$ide" == vscode ]]; then
    args+=(--configuration "$configuration" --compiler "$compiler")
elif [[ "$configuration" != Development || "$compiler" != default ]]; then
    printf '%s\n' '--configuration and --compiler require --ide vscode.' >&2
    exit 1
fi
exec dotnet run --project "$project_root/Source/Tools/BuildTool/BuildTool.csproj" --no-launch-profile -- "${args[@]}"
