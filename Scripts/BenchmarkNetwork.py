"""Build and run isolated loopback server/client pairs. Requires Python 3.9+."""

import argparse
import csv
from datetime import datetime, timezone
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
TARGET = "NetworkBenchmark"


def measure(binary, clients, actors, ticks, budget, mode):
    common = [str(clients), str(actors)]
    # The server keeps its ephemeral socket open while handing the port to the driver.
    with subprocess.Popen([binary, "server", *common, str(ticks), str(budget), mode],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as server:
        try:
            port = server.stdout.readline().strip()
            if not port.isdecimal():
                raise RuntimeError("Server failed to publish its loopback port")
            driver = subprocess.run([binary, "clients", *common, port], stdout=subprocess.PIPE,
                                    text=True, timeout=75 + ticks / 10, check=True)
            output = server.communicate(input="\n", timeout=10)[0]
            if server.returncode:
                raise RuntimeError(f"Server failed ({server.returncode})")
        finally:
            if server.poll() is None:
                server.kill()

    row, = csv.DictReader(output.splitlines())
    return dict(clients=clients, actors=actors, ticks=ticks, budget=budget, mode=mode,
                **row, batches_received_incl_warmup=int(driver.stdout))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clients", type=int, nargs="+", default=[4, 16], help="1..32")
    parser.add_argument("--actors", type=int, nargs="+", default=[64, 256], help="1..1024")
    parser.add_argument("--ticks", type=int, default=150, help="measured ticks after warmup (30..18000)")
    parser.add_argument("--mode", nargs="+", choices=["full", "quantized"], default=["quantized"])
    parser.add_argument("--budget", type=int, help="maximum transforms per client per tick")
    parser.add_argument("--skip-build", action="store_true", help="use the existing Release executable")
    args = parser.parse_args()
    if not (all(1 <= n <= 32 for n in args.clients) and all(1 <= n <= 1024 for n in args.actors)
            and 30 <= args.ticks <= 18000 and (args.budget is None or args.budget > 0)):
        parser.error("Invalid load. See --help for supported ranges.")

    platform = {"win32": "Windows", "linux": "Linux"}.get(sys.platform)
    if not platform:
        parser.error("Run on Windows or Linux x64.")
    if not args.skip_build:
        subprocess.run(["dotnet", "run", "--project", "Source/Tools/BuildTool/BuildTool.csproj", "--",
                        "build", "--project", ".", "--target", TARGET, "--platform", platform,
                        "--configuration", "Release"], cwd=ROOT, check=True)

    name = "libe." + TARGET
    binary = ROOT / "Artifacts" / "Bin" / TARGET / platform / "x64" / "Release" / name / name
    if platform == "Windows":
        binary = Path(str(binary) + ".exe")
    directory = ROOT / "Artifacts" / "Benchmarks" / "Network"
    directory.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S-%f")
    path = directory / f"{platform}-{stamp}.csv"
    print(path, flush=True)
    with path.open("x", newline="", encoding="utf-8") as output:
        writer = None
        for clients in args.clients:
            for actors in args.actors:
                budget = min(args.budget or actors, actors)
                for mode in args.mode:
                    print(f"{clients} clients, {actors} actors, {mode}, budget {budget}", flush=True)
                    row = measure(binary, clients, actors, args.ticks, budget, mode)
                    if writer is None:
                        writer = csv.DictWriter(output, fieldnames=row.keys())
                        writer.writeheader()
                    writer.writerow(row)
                    output.flush()
                    print(f"  {row['hz']} Hz, p95 {row['p95_ms']} ms, {row['overruns']} overruns, "
                          f"mean wake delay {row['wake_late_ms']} ms, "
                          f"{row['peak_mib']} MiB peak, {row['tx_bytes_s']} B/s sent, "
                          f"{row['batches_received_incl_warmup']}/{row['batches_sent_incl_warmup']} batches received",
                          flush=True)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"Benchmark failed. {error}")
