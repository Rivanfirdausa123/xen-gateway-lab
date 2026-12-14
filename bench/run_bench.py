#!/usr/bin/env python3
"""Boot the lab in bench mode, wait until the tests are done, then plot.

Dom0 writes its CSV files straight into the results directory over the
virtio-9p share. The serial console output ends up in console.log next to them.
"""

import argparse
import os
import subprocess
import sys
import time
from pathlib import Path

TOP = Path(__file__).resolve().parent.parent


def parse_args():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--results", default=time.strftime("results/%Y%m%d-%H%M%S"),
                   help="output directory (default: results/<timestamp>)")
    p.add_argument("--duration", type=int, default=10,
                   help="seconds per measurement inside the VM (default: 10)")
    p.add_argument("--count", type=int, default=5000,
                   help="probes per latency test (default: 5000)")
    p.add_argument("--timeout", type=int, default=1800,
                   help="give up after this many seconds (default: 1800)")
    p.add_argument("--no-report", action="store_true",
                   help="skip plotting")
    return p.parse_args()


def run_vm(results: Path, args) -> int:
    env = dict(os.environ)
    env["DOM0_EXTRA"] = f"labduration={args.duration} labcount={args.count}"
    cmd = [str(TOP / "scripts" / "run-vm.sh"), "bench", str(results)]

    print(f"booting the lab, console log: {results / 'console.log'}")
    with open(results / "console.log", "wb") as log:
        proc = subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + args.timeout
        for line in proc.stdout:
            log.write(line)
            text = line.decode(errors="replace")
            if text.startswith("[bench"):
                print(text, end="", flush=True)
            if time.monotonic() > deadline:
                proc.kill()
                print("timeout, VM stopped", file=sys.stderr)
                break
        return proc.wait()


def main():
    args = parse_args()
    results = Path(args.results).resolve()
    results.mkdir(parents=True, exist_ok=True)

    rc = run_vm(results, args)
    if not (results / "fault.csv").exists():
        print(f"the suite did not finish (qemu exit {rc}); see {results / 'console.log'}",
              file=sys.stderr)
        return 1

    if not args.no_report:
        subprocess.run([sys.executable, str(TOP / "bench" / "report.py"), str(results)],
                       check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
