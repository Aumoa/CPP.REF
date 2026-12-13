"""Exercise Launch and UDP replication with three independent processes. Python 3.9+."""

import argparse
import asyncio
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "Tests" / "DedicatedServer"


def executable(platform, role, build, package=False):
    target = "Probe" + role
    module = "Probe." + role
    if build:
        subprocess.run(["dotnet", "run", "--project", "Source/Tools/BuildTool/BuildTool.csproj", "--",
                        "package" if package else "build", "--project", PROJECT, "--engine", ROOT, "--target", target,
                        "--platform", platform, "--configuration", "Release"], cwd=ROOT, check=True)
    name = module + (".exe" if platform == "Windows" else "")
    output = "Packages" if package else "Bin"
    return PROJECT / "Artifacts" / output / target / platform / "x64" / "Release" / module / name


def check_package(directory):
    # Startup may succeed even if a declared assembly has not yet been loaded.
    managed = directory / "Managed"
    try:
        manifest = json.loads((managed / "Probe.Server.deps.json").read_text(encoding="utf-8"))
        libraries = manifest["targets"][manifest["runtimeTarget"]["name"]]
    except (ValueError, KeyError, TypeError) as error:
        raise RuntimeError(f"Invalid managed dependency manifest. {error}") from error
    for library in libraries.values():
        for assembly in library.get("runtime", {}):
            if not (managed / assembly).is_file():
                raise RuntimeError(f"Missing managed dependency {assembly}")

    module = directory / "Probe.Server"
    assets = module / "GameContent" / "Assets"
    scene = assets / "Game" / "Startup.libeasset"
    with scene.open("rb") as stream:
        if stream.read(3) != b"LSC":
            raise RuntimeError("Expected a cooked startup scene")
    # Only the startup scene and its mesh belong in this server's asset set.
    expected = {scene, assets / "Engine" / "Meshes" / "Primitives" / "Box.libeasset"}
    actual = set(assets.rglob("*.libeasset"))
    if actual != expected:
        difference = sorted(str(path.relative_to(assets)) for path in actual ^ expected)
        raise RuntimeError(f"Unexpected or missing server assets {difference}")
    if (module / "Shaders").exists():
        raise RuntimeError("Unexpected shaders in the server package")
    if any(directory.rglob("*.pdb")):
        raise RuntimeError("Unexpected PDB in the release package")
    files = [path for path in directory.rglob("*") if path.is_file()]
    print(f"Server package contains {len(files)} files, {sum(path.stat().st_size for path in files)} bytes", flush=True)


async def run(server, client, deployment_cwd=None, scenario="RequestExit"):
    children = []

    async def start(binary, *args, env=None):
        child = await asyncio.create_subprocess_exec(str(binary), *args, cwd=deployment_cwd or PROJECT, env=env,
                                                     stdout=asyncio.subprocess.PIPE)
        children.append(child)
        return child

    async def finish(child):
        output, _ = await child.communicate()
        if child.returncode:
            raise RuntimeError(f"Process {child.pid} exited with {child.returncode}")
        return output.decode().strip()

    async def launch(env):
        host = await start(server, env=env)
        if (await host.stdout.readline()).strip() != b"startup":
            raise RuntimeError("Managed startup did not complete")
        ready = (await host.stdout.readline()).decode().split()
        if len(ready) != 2 or ready[0] != "begin" or not ready[1].isdecimal() or not 0 < int(ready[1]) <= 65535:
            raise RuntimeError(f"Expected BeginPlay and a loopback port, got {ready!r}")
        return host, ready[1]

    try:
        env = os.environ.copy()
        if deployment_cwd:
            # Only the installed runtime and system libraries should be needed on the target machine.
            env["PATH"] = ""
            for key in ("LD_LIBRARY_PATH", "DOTNET_ADDITIONAL_DEPS", "DOTNET_SHARED_STORE", "DOTNET_STARTUP_HOOKS",
                        "DISPLAY", "WAYLAND_DISPLAY"):
                env.pop(key, None)
        env.pop("LIBE_PROBE_SIGTERM", None)
        env.pop("LIBE_PROBE_CRASH", None)
        env.pop("LIBE_PROBE_RESTART", None)
        restart = scenario == "Restart"
        if scenario == "SIGTERM":
            env["LIBE_PROBE_SIGTERM"] = "1"
        if restart:
            env["LIBE_PROBE_RESTART"] = "0"
        host, port = await launch(env)
        args = [port, "--restart"] if restart else [port]
        peers = [await start(client, *args) for _ in range(2)]
        if restart or scenario == "SIGTERM":
            if (await host.stdout.readline()).strip() != b"stop":
                raise RuntimeError("Server did not reach the shutdown barrier")
        if restart:
            lost_at = asyncio.get_running_loop().time()
            host.kill()
            output, _ = await host.communicate()
            expected = 1 if sys.platform == "win32" else -signal.SIGKILL
            if host.returncode != expected or output:
                raise RuntimeError(f"Expected abrupt server loss, got {host.returncode} and {output!r}")
            # Keep both clients alive and the port vacant until both sessions expire.
            reports = await asyncio.gather(*(peer.stdout.readline() for peer in peers))
            elapsed = asyncio.get_running_loop().time() - lost_at
            if sorted(line.strip() for line in reports) != [b"timeout observer", b"timeout owner"]:
                raise RuntimeError(f"Expected both clients to time out and release their replicas, got {reports!r}")
            env["LIBE_PROBE_RESTART"] = port
            host, rebound = await launch(env)
            if rebound != port:
                raise RuntimeError(f"Server changed port from {port} to {rebound}")
        elif scenario == "SIGTERM":
            host.terminate()
        ended, *roles = await asyncio.gather(finish(host), *(finish(peer) for peer in peers))
        if sorted(roles) != ["observer", "owner"]:
            raise RuntimeError(f"Expected one returning owner and one observer, got {roles!r}")
        result = ended.split()
        # The owner sees four revisions across two sessions, each at two distinct tick positions.
        if len(result) != 2 or result[0] != "end" or not result[1].isdecimal() or int(result[1]) < 8:
            raise RuntimeError(f"Missing or invalid EndPlay result {ended!r}")
        if restart:
            print(f"Restart passed on port {port}, both clients timed out in {elapsed:.2f}s and reconnected, "
                  f"new server ran {result[1]} ticks")
        else:
            print(f"{scenario} passed in {result[1]} ticks, owner reconnected, observer stayed connected, all processes exited")
    finally:
        for child in children:
            if child.returncode is None:
                try:
                    child.kill()
                except ProcessLookupError:
                    pass
        await asyncio.gather(*(child.wait() for child in children))


def exercise(server, client, deployment_cwd=None):
    scenarios = ["RequestExit", "Restart"]
    if sys.platform == "linux":
        scenarios.append("SIGTERM")
    for scenario in scenarios:
        asyncio.run(asyncio.wait_for(run(server, client, deployment_cwd, scenario), timeout=30))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--skip-build", action="store_true", help="use existing Release binaries")
    parser.add_argument("--package", action="store_true", help="test a relocated Release server package")
    args = parser.parse_args()
    platform = {"win32": "Windows", "linux": "Linux"}.get(sys.platform)
    if not platform:
        parser.error("Run on Windows or Linux x64.")
    server = executable(platform, "Server", not args.skip_build, package=args.package)
    client = executable(platform, "Client", not args.skip_build)
    if not args.package:
        exercise(server, client)
        return

    tests = PROJECT / "Artifacts" / "Tests"
    tests.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="Server deployment ", dir=tests) as temporary:
        root = Path(temporary)
        deployed = shutil.copytree(server.parent.parent, root / "Server")
        check_package(deployed)
        cwd = root / "Working Directory"
        cwd.mkdir()
        exercise(deployed / server.parent.name / server.name, client, cwd)


if __name__ == "__main__":
    try:
        main()
    except asyncio.TimeoutError:
        sys.exit("Dedicated server test timed out after 30 seconds.")
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"Dedicated server test failed. {error}")
