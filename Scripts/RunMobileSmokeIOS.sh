#!/usr/bin/env bash
# Run the console sample or UIKit app on a temporary iPhone or a supplied booted simulator.
set -euo pipefail

if [[ "${1:-}" == --help ]]; then
    echo "Usage: RunMobileSmokeIOS.sh [Development|Debug|DebugGame|Release] [booted|simulator-UDID]"
    echo "       RunMobileSmokeIOS.sh --app [booted|simulator-UDID]"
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
game=(--project Samples/MobileSmoke --engine . --platform iOSSimulator)
if [[ "$configuration" == --app ]]; then
    dotnet run --project Source/Tools/BuildTool -- package "${game[@]}" --target MobileSmokeApp
else
    dotnet run --project Source/Tools/BuildTool -- build "${game[@]}" --target MobileSmoke --configuration "$configuration"
fi

directory=""
temporary_simulator=""
cleanup()
{
    if [[ -n "$directory" ]]; then
        rm -f "$directory/MobileSmoke.Game"
        rmdir "$directory"
    fi
    if [[ -n "$temporary_simulator" ]]; then
        xcrun simctl shutdown "$temporary_simulator" || true
        xcrun simctl delete "$temporary_simulator"
    fi
}
trap cleanup EXIT
if [[ -z "$simulator" ]]; then
    temporary_simulator="$(xcrun simctl create "libe-MobileSmoke-$$" "iPhone 17")"
    simulator="$temporary_simulator"
    xcrun simctl boot "$simulator"
    xcrun simctl bootstatus "$simulator"
fi

if [[ "$configuration" == --app ]]; then
    artifacts="$PWD/Samples/MobileSmoke/Artifacts"
    bundle="$artifacts/Packages/MobileSmokeApp/iOSSimulator/arm64/Development/MobileSmokeApp.app"
    xcrun simctl install "$simulator" "$bundle"
    capture="$artifacts/Tests/MobileSmokeApp/iOSSimulator"
    mkdir -p "$capture"
    log="$capture/render.log"
    : > "$log"
    xcrun simctl launch --terminate-running-process --stderr="$log" "$simulator" dev.libe.mobilesmoke
    for ((attempt = 0; attempt < 150; ++attempt)); do
        if grep -q 'libe Redraw' "$log"; then
            cat "$log"
            # Let the simulator finish the launch transition before capturing the compositor.
            sleep 1
            xcrun simctl io "$simulator" screenshot "$capture/frame.png"
            exit 0
        fi
        sleep 0.1
    done
    cat "$log" >&2
    echo "MobileSmokeApp did not present a frame within 15 seconds." >&2
    exit 1
else
    # dyld_sim can block when opening binaries under Documents in an SSH session.
    directory="$(mktemp -d /tmp/libe-MobileSmoke.XXXXXXXX)"
    cp "Samples/MobileSmoke/Artifacts/Bin/MobileSmoke/iOSSimulator/arm64/$configuration/MobileSmoke.Game/MobileSmoke.Game" "$directory/"
    xcrun simctl spawn "$simulator" "$directory/MobileSmoke.Game" </dev/null
fi
