"""Crash the packaged Release ProbeServer and resolve the fault from its dump. Python 3.9+."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile

from TestDedicatedServer import PROJECT, check_package, executable


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest().upper()


def find_symbols(package, platform):
    root = PROJECT / "Artifacts" / "Symbols" / "ProbeServer" / platform / "x64" / "Release"
    files = {path.relative_to(package).as_posix(): sha256(path) for path in package.rglob("*") if path.is_file()}
    name = "Probe.Server.pdb" if platform == "Windows" else "Probe.Server.debug"
    relative = "Probe.Server/" + name
    for path in root.glob("*/manifest.json"):
        if sha256(path) != path.parent.name:
            continue
        manifest = json.loads(path.read_bytes())
        if files == manifest["Package"]:
            symbols = path.parent / relative
            if sha256(symbols) == manifest["Symbols"][relative]:
                print(f"Verified archive {path.parent.name}", flush=True)
                return symbols
    raise RuntimeError("No verified native symbols match this package")


def crash(server, work):
    # Keep credentials, debugger settings and library overrides out of the child and its dump.
    env = {key: os.environ[key] for key in ("SystemRoot", "WINDIR", "HOME", "DOTNET_ROOT", "DOTNET_ROOT_X64")
           if key in os.environ}
    env.update(PATH="", LIBE_PROBE_CRASH="1", TEMP=str(work), TMP=str(work))
    if sys.platform == "win32":
        dump = work / "Probe.dmp"
        expected = 0xC000001D  # EXCEPTION_ILLEGAL_INSTRUCTION
    else:
        dump = work / "Probe.core"
        env.update(DOTNET_DbgEnableMiniDump="1", DOTNET_DbgMiniDumpType="1", DOTNET_DbgMiniDumpName=str(dump))
        expected = -signal.SIGILL
    result = subprocess.run([server], cwd=work, env=env, timeout=30, capture_output=True)
    lines = result.stdout.splitlines()
    if (result.returncode != expected or len(lines) < 2 or lines[0] != b"startup" or
            not lines[1].startswith(b"begin ") or any(line.startswith(b"end ") for line in lines) or
            not dump.is_file() or dump.stat().st_size == 0):
        raise RuntimeError(f"Unexpected server exit {result.returncode} or missing dump. {result.stdout!r} {result.stderr!r}")
    reason = "EXCEPTION_ILLEGAL_INSTRUCTION" if sys.platform == "win32" else "SIGILL"
    print(f"Expected {reason}, collected {dump.stat().st_size} bytes", flush=True)
    return dump


def resolve_windows(server, dump, symbols):
    import ctypes as c

    # Read the exception PC and the ASLR base from this x64 minidump, not a live process.
    data = dump.read_bytes()
    signature, _, count, directory = struct.unpack_from("<4sIII", data)
    if signature != b"MDMP":
        raise RuntimeError("Invalid minidump signature")
    streams = {}
    for index in range(count):
        kind, _, offset = struct.unpack_from("<III", data, directory + 12 * index)
        streams[kind] = offset
    # ExceptionStream begins with the thread ID and padding before MINIDUMP_EXCEPTION.
    code, pc = struct.unpack_from("<I12xQ", data, streams[6] + 8)
    if code != 0xC000001D:
        raise RuntimeError(f"Unexpected minidump exception {code:#x}")
    modules = streams[4]  # ModuleListStream
    for index in range(struct.unpack_from("<I", data, modules)[0]):
        base, size, name = struct.unpack_from("<QI8xI", data, modules + 4 + 108 * index)
        if base <= pc < base + size:
            length = struct.unpack_from("<I", data, name)[0]
            image = data[name + 4:name + 4 + length].decode("utf-16-le")
            if Path(image).name.lower() == server.name.lower():
                break
    else:
        raise RuntimeError("Fault address is outside the packaged server")

    class Line(c.Structure):
        _fields_ = [("size", c.c_uint32), ("key", c.c_void_p), ("number", c.c_uint32),
                    ("file", c.c_wchar_p), ("address", c.c_uint64)]

    # Load the archived PDB directly, bypassing the original build path embedded in the PE.
    dbg = c.WinDLL("dbghelp", use_last_error=True)
    session = c.c_void_p(1)
    dbg.SymLoadModuleExW.restype = c.c_uint64
    dbg.SymSetOptions(0x10 | 0x200 | 0x80000)  # LOAD_LINES, FAIL_CRITICAL_ERRORS, NO_PROMPTS
    if not dbg.SymInitializeW(session, str(symbols.parent), False):
        raise c.WinError(c.get_last_error())
    try:
        if dbg.SymLoadModuleExW(session, None, str(symbols), None, c.c_uint64(base), size, None, 0) != base:
            raise c.WinError(c.get_last_error())
        line = Line(c.sizeof(Line))
        displacement = c.c_uint32()
        if not dbg.SymGetLineFromAddrW64(session, c.c_uint64(pc), c.byref(displacement), c.byref(line)):
            raise c.WinError(c.get_last_error())
        return f"{Path(line.file).name}:{line.number}"
    finally:
        dbg.SymCleanup(session)


def resolve_linux(server, dump, symbols):
    # Only the postmortem debugger gets the sidecar. The server ran without it.
    shutil.copyfile(symbols, server.parent / symbols.name)
    output = subprocess.check_output([
        "gdb", "-nx", "-batch", "-iex", "set debuginfod enabled off", "-iex", "set auto-load off",
        "-ex", "bt 30", str(server), str(dump)
    ], env={**os.environ, "LC_ALL": "C"}, text=True, stderr=subprocess.STDOUT, timeout=30)
    # createdump snapshots the process while the .NET signal handler waits for its helper.
    frame = re.search(r"<signal handler called>\s*\n#\d+\s+[^\n]*probe::Simulation::Tick\b[^\n]*/(Server\.cpp:\d+)",
                      output)
    if not frame:
        raise RuntimeError(f"Missing faulting Tick frame in core dump\n{output}")
    return frame.group(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--skip-build", action="store_true", help="use the existing Release server package")
    parser.add_argument("--keep-dump", action="store_true", help="retain the dump locally under Artifacts/Tests")
    args = parser.parse_args()
    platform = {"win32": "Windows", "linux": "Linux"}.get(sys.platform)
    if not platform or struct.calcsize("P") != 8:
        parser.error("Use 64-bit Python on Windows or Linux x64.")
    if platform == "Linux" and not shutil.which("gdb"):
        parser.error("Linux postmortem analysis requires GDB.")
    binary = executable(platform, "Server", not args.skip_build, package=True)
    tests = PROJECT / "Artifacts" / "Tests"
    tests.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="Server crash ", dir=tests) as temporary:
        work = Path(temporary)
        package = shutil.copytree(binary.parent.parent, work / "Server")
        check_package(package)
        symbols = find_symbols(package, platform)
        server = package / binary.parent.name / binary.name
        dump = crash(server, work)
        if args.keep_dump:
            saved = Path(tempfile.mkdtemp(prefix="Crash-", dir=tests)) / dump.name
            dump = dump.rename(saved)
            print(f"Retained private dump at {dump}", flush=True)

        resolve = resolve_linux if platform == "Linux" else resolve_windows
        location = resolve(server, dump, symbols)
        source = PROJECT / "Source" / "Server" / "Private" / "Server.cpp"
        trap = "__builtin_trap();" if platform == "Linux" else "__ud2();"
        lines = [line.strip() for line in source.read_text(encoding="utf-8").splitlines()]
        number = lines.index(trap) + 1
        if location != f"{source.name}:{number}":
            raise RuntimeError(f"Expected the fault at {source.name}:{number}, got {location}")
        print(f"Resolved the fault to probe::Simulation::Tick at {location}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError, ValueError, KeyError, struct.error) as error:
        sys.exit(f"Server crash test failed. {error}")
