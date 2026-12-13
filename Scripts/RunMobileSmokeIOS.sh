#!/usr/bin/env bash
# Build the console sample and run it on a temporary iPhone or a supplied booted simulator.
set -euo pipefail

if [[ "${1:-}" == --help ]]; then
    echo "Usage: RunMobileSmokeIOS.sh [Development|Debug|DebugGame|Release] [booted|simulator-UDID]"
    exit 0
fi
if (( $# > 2 )); then
    echo "Too many arguments. See --help." >&2
    exit 2
fi

cd "$(dirname "${BASH_SOURCE[0]}")/.."
configuration="${1:-Development}"
simulator="${2:-}"
if [[ -x "$HOME/.dotnet/dotnet" && "$(dotnet --version 2>/dev/null || true)" != 11.* ]]; then
    export PATH="$HOME/.dotnet:$PATH"
fi
dotnet run --project Source/Tools/BuildTool -- build --project Samples/MobileSmoke --engine . \
    --target MobileSmoke --platform iOSSimulator --configuration "$configuration"

# dyld_sim can block when opening binaries under Documents in an SSH session.
directory="$(mktemp -d /tmp/libe-MobileSmoke.XXXXXXXX)"
temporary_simulator=""
cleanup()
{
    rm -f "$directory/MobileSmoke.Game"
    rmdir "$directory"
    if [[ -n "$temporary_simulator" ]]; then
        xcrun simctl shutdown "$temporary_simulator" || true
        xcrun simctl delete "$temporary_simulator"
    fi
}
trap cleanup EXIT
cp "Samples/MobileSmoke/Artifacts/Bin/MobileSmoke/iOSSimulator/arm64/$configuration/MobileSmoke.Game/MobileSmoke.Game" "$directory/"
if [[ -z "$simulator" ]]; then
    temporary_simulator="$(xcrun simctl create "libe-MobileSmoke-$$" "iPhone 17")"
    simulator="$temporary_simulator"
    xcrun simctl boot "$simulator"
    xcrun simctl bootstatus "$simulator"
fi
xcrun simctl spawn "$simulator" "$directory/MobileSmoke.Game" </dev/null
