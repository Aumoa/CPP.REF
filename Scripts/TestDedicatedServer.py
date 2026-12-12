"""Exercise Launch and UDP replication with three independent processes. Python 3.9+."""

import argparse
import asyncio
import os
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "Tests" / "DedicatedServer"


def executable(platform, role, build):
    target = "Probe" + role
    module = "Probe." + role
    if build:
        subprocess.run(["dotnet", "run", "--project", "Source/Tools/BuildTool/BuildTool.csproj", "--",
                        "build", "--project", PROJECT, "--engine", ROOT, "--target", target,
                        "--platform", platform, "--configuration", "Release"], cwd=ROOT, check=True)
    name = module + (".exe" if platform == "Windows" else "")
    return PROJECT / "Artifacts" / "Bin" / target / platform / "x64" / "Release" / module / name


async def run(server, client, signal=False):
    children = []

    async def start(binary, *args, env=None):
        child = await asyncio.create_subprocess_exec(str(binary), *args, cwd=PROJECT, env=env,
                                                     stdout=asyncio.subprocess.PIPE)
        children.append(child)
        return child

    async def finish(child):
        output, _ = await child.communicate()
        if child.returncode:
            raise RuntimeError(f"Process {child.pid} exited with {child.returncode}")
        return output.decode().strip()

    try:
        env = os.environ.copy()
        env.pop("LIBE_PROBE_SIGTERM", None)
        if signal:
            env["LIBE_PROBE_SIGTERM"] = "1"
        host = await start(server, env=env)
        if (await host.stdout.readline()).strip() != b"startup":
            raise RuntimeError("Managed startup did not complete")
        ready = (await host.stdout.readline()).decode().split()
        if len(ready) != 2 or ready[0] != "begin" or not ready[1].isdecimal() or not 0 < int(ready[1]) <= 65535:
            raise RuntimeError(f"Expected BeginPlay and a loopback port, got {ready!r}")
        await start(client, ready[1])
        await start(client, ready[1])
        if signal:
            if (await host.stdout.readline()).strip() != b"stop":
                raise RuntimeError("Server did not reach the shutdown barrier")
            host.terminate()
        ended, *roles = await asyncio.gather(*(finish(child) for child in children))
        if sorted(roles) != ["observer", "owner"]:
            raise RuntimeError(f"Expected one returning owner and one observer, got {roles!r}")
        result = ended.split()
        # The owner sees four revisions across two sessions, each at two distinct tick positions.
        if len(result) != 2 or result[0] != "end" or not result[1].isdecimal() or int(result[1]) < 8:
            raise RuntimeError(f"Missing or invalid EndPlay result {ended!r}")
        shutdown = "SIGTERM" if signal else "RequestExit"
        print(f"{shutdown} passed in {result[1]} ticks, owner reconnected, observer stayed connected, all processes exited")
    finally:
        for child in children:
            if child.returncode is None:
                try:
                    child.kill()
                except ProcessLookupError:
                    pass
        await asyncio.gather(*(child.wait() for child in children))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--skip-build", action="store_true", help="use existing Release binaries")
    args = parser.parse_args()
    platform = {"win32": "Windows", "linux": "Linux"}.get(sys.platform)
    if not platform:
        parser.error("Run on Windows or Linux x64.")
    server = executable(platform, "Server", not args.skip_build)
    client = executable(platform, "Client", not args.skip_build)
    asyncio.run(asyncio.wait_for(run(server, client), timeout=30))
    if platform == "Linux":
        asyncio.run(asyncio.wait_for(run(server, client, signal=True), timeout=30))


if __name__ == "__main__":
    try:
        main()
    except asyncio.TimeoutError:
        sys.exit("Dedicated server test timed out after 30 seconds.")
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"Dedicated server test failed. {error}")
