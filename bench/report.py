#!/usr/bin/env python3
"""Turn the CSV files from lab-bench into plots and a summary.md.

usage: report.py RESULTS_DIR
"""

import csv
import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402

COLORS = {
    "Domain-0": "#1f77b4",
    "ecu": "#d62728",
    "udp": "#1f77b4",
    "can_gateway": "#ff7f0e",
    "vchan": "#2ca02c",
}
PHASE_COLORS = ["#f2f2f2", "#e0ecf8"]


def read_rows(path: Path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def read_column(path: Path, column: str):
    return np.array([float(r[column]) for r in read_rows(path)])


def num(value, default=np.nan):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def cdf(ax, values, label, color=None):
    v = np.sort(values)
    if v.size == 0:
        return
    ax.plot(v, np.arange(1, v.size + 1) / v.size, label=label, color=color)


def finish(fig, out: Path, name: str):
    fig.tight_layout()
    fig.savefig(out / name, dpi=130)
    plt.close(fig)
    print(f"wrote {out / name}")


def markdown_table(rows, columns, headers=None):
    headers = headers or columns
    lines = ["| " + " | ".join(headers) + " |",
             "|" + "|".join("---" for _ in columns) + "|"]
    for r in rows:
        lines.append("| " + " | ".join(str(r.get(c, "")) for c in columns) + " |")
    return "\n".join(lines)


def plot_sched(res: Path):
    rows = read_rows(res / "sched.csv")
    fig, (box, dist) = plt.subplots(1, 2, figsize=(11, 4))

    data, labels = [], []
    for r in rows:
        samples = read_column(res / f"sched_{r['scenario']}.csv", "latency_us")
        data.append(samples)
        labels.append(r["scenario"])
        cdf(dist, samples, r["scenario"])

    box.boxplot(data, labels=labels, whis=(1, 99), showfliers=False)
    box.set_ylabel("wake-up latency (us)")
    box.set_title("Timer wake-up latency (whiskers: p1-p99)")

    dist.set_xscale("log")
    dist.set_xlabel("wake-up latency (us)")
    dist.set_ylabel("fraction of samples")
    dist.set_title("CDF")
    dist.grid(True, which="both", alpha=0.3)
    dist.legend()
    finish(fig, res, "fig_sched.png")

    return "## CPU scheduling latency\n\n" + markdown_table(
        rows, ["scenario", "n", "lost", "p50_us", "p99_us", "max_us"],
        ["scenario", "samples", "missed periods", "p50 (us)", "p99 (us)", "max (us)"])


def plot_contention(res: Path):
    rows = read_rows(res / "contention.csv")
    names = [r["scenario"] for r in rows]
    x = np.arange(len(rows))
    fig, (lat, tput) = plt.subplots(1, 2, figsize=(11, 4))

    width = 0.38
    lat.bar(x - width / 2, [num(r["p50_us"]) for r in rows], width, label="p50")
    lat.bar(x + width / 2, [num(r["p99_us"]) for r in rows], width, label="p99")
    lat.set_yscale("log")
    lat.set_xticks(x)
    lat.set_xticklabels(names, rotation=15)
    lat.set_ylabel("DomU wake-up latency (us)")
    lat.set_title("DomU latency under Dom0 CPU load")
    lat.legend()

    tput.bar(x - width / 2, [num(r["domu_mops"]) for r in rows], width, label="DomU")
    tput.bar(x + width / 2, [num(r["dom0_mops"], 0) for r in rows], width, label="Dom0")
    tput.set_xticks(x)
    tput.set_xticklabels(names, rotation=15)
    tput.set_ylabel("loadgen throughput (Mops/s)")
    tput.set_title("CPU share")
    tput.legend()
    finish(fig, res, "fig_contention.png")

    return "## CPU contention\n\n" + markdown_table(
        rows, ["scenario", "dom0_pcpu", "domu_weight", "p50_us", "p99_us", "lost",
               "domu_mops", "dom0_mops"],
        ["scenario", "Dom0 pCPU", "DomU weight", "p50 (us)", "p99 (us)",
         "missed periods", "DomU Mops/s", "Dom0 Mops/s"])


def plot_netlat(res: Path):
    rows = read_rows(res / "netlat.csv")
    files = {"udp": "net_udp.csv", "can_gateway": "net_can.csv", "vchan": "net_vchan.csv"}
    fig, (dist, bars) = plt.subplots(1, 2, figsize=(11, 4))

    for path, name in files.items():
        if (res / name).exists():
            cdf(dist, read_column(res / name, "rtt_us"), path, COLORS[path])
    dist.set_xscale("log")
    dist.set_xlabel("round trip time (us)")
    dist.set_ylabel("fraction of probes")
    dist.set_title("Dom0 <-> DomU round trip")
    dist.grid(True, which="both", alpha=0.3)
    dist.legend()

    x = np.arange(len(rows))
    width = 0.38
    bars.bar(x - width / 2, [num(r["p50_us"]) for r in rows], width, label="p50")
    bars.bar(x + width / 2, [num(r["p99_us"]) for r in rows], width, label="p99")
    bars.set_xticks(x)
    bars.set_xticklabels([r["path"] for r in rows])
    bars.set_ylabel("round trip time (us)")
    bars.set_title("Percentiles")
    bars.legend()
    finish(fig, res, "fig_netlat.png")

    return "## Inter-domain latency\n\n" + markdown_table(
        rows, ["path", "n", "lost", "min_us", "p50_us", "p99_us", "max_us"],
        ["path", "probes", "lost", "min (us)", "p50 (us)", "p99 (us)", "max (us)"])


def plot_memory(res: Path):
    mem = read_rows(res / "memory.csv")
    balloon = read_rows(res / "balloon.csv")
    fig, (alloc, bal) = plt.subplots(1, 2, figsize=(11, 4))

    x = np.arange(len(mem))
    width = 0.27
    configured = [num(r["domu_mib"]) for r in mem]
    alloc.bar(x - width, configured, width, label="configured")
    alloc.bar(x, [num(r["guest_total_mib"]) for r in mem], width, label="guest MemTotal")
    alloc.bar(x + width, [num(r["guest_avail_mib"]) for r in mem], width,
              label="guest MemAvailable")
    alloc.set_xticks(x)
    alloc.set_xticklabels([f"{int(c)} MiB" for c in configured])
    alloc.set_ylabel("MiB")
    alloc.set_title("Guest memory: assigned vs visible")
    alloc.legend()

    steps = [int(r["step"]) for r in balloon]
    bal.step(steps, [num(r["target_mib"]) for r in balloon], where="mid",
             label="xl mem-set target")
    bal.plot(steps, [num(r["xl_mib"]) for r in balloon], "o-", label="xl list")
    bal.plot(steps, [num(r["guest_total_mib"]) for r in balloon], "s-",
             label="guest MemTotal")
    bal.set_xlabel("step")
    bal.set_ylabel("MiB")
    bal.set_title("Ballooning (memory=128, maxmem=256)")
    bal.legend()
    finish(fig, res, "fig_memory.png")

    text = "## Memory\n\n" + markdown_table(
        mem, ["domu_mib", "consumed_kib", "overhead_kib", "guest_total_mib",
              "guest_avail_mib"],
        ["configured (MiB)", "taken from Xen (KiB)", "overhead (KiB)",
         "guest MemTotal (MiB)", "guest MemAvailable (MiB)"])
    text += "\n\nBallooning:\n\n" + markdown_table(
        balloon, ["step", "target_mib", "xl_mib", "guest_total_mib"],
        ["step", "target (MiB)", "xl list (MiB)", "guest MemTotal (MiB)"])

    dom0_file = res / "dom0_memory.csv"
    if dom0_file.exists():
        text += "\n\nDom0 resident memory:\n\n" + markdown_table(
            read_rows(dom0_file), ["process", "rss_kib"], ["process", "KiB"])
    return text


def plot_fault(res: Path):
    rows = read_rows(res / "fault.csv")
    names = [r["scenario"] for r in rows]
    x = np.arange(len(rows))
    fig, (lat, gw) = plt.subplots(1, 2, figsize=(12, 4))

    width = 0.27
    lat.bar(x - width, [num(r["p50_us"]) for r in rows], width, label="p50")
    lat.bar(x, [num(r["p99_us"]) for r in rows], width, label="p99")
    lat.bar(x + width, [num(r["max_us"]) for r in rows], width, label="max")
    lat.set_yscale("log")
    lat.set_xticks(x)
    lat.set_xticklabels(names, rotation=20)
    lat.set_ylabel("Dom0 wake-up latency (us)")
    lat.set_title("Dom0 while the guest misbehaves")
    lat.legend()

    gw.bar(x - width, [num(r["gw_to_can"], 0) for r in rows], width,
           label="forwarded to Dom0 bus")
    gw.bar(x, [num(r["gw_drop_rate"], 0) for r in rows], width, label="dropped: rate")
    gw.bar(x + width, [num(r["gw_drop_filter"], 0) for r in rows], width,
           label="dropped: ID filter")
    gw.set_yscale("symlog")
    gw.set_xticks(x)
    gw.set_xticklabels(names, rotation=20)
    gw.set_ylabel("frames")
    gw.set_title("Gateway counters during the fault")
    gw.legend()
    finish(fig, res, "fig_fault.png")

    return "## Fault isolation\n\n" + markdown_table(
        rows, ["scenario", "p99_us", "max_us", "dom0_mem_delta_kib", "gw_to_can",
               "gw_drop_rate", "gw_drop_filter", "guest_state", "detect_ms",
               "recover_ms"],
        ["scenario", "Dom0 p99 (us)", "Dom0 max (us)", "Dom0 mem delta (KiB)",
         "to Dom0 bus", "dropped (rate)", "dropped (filter)", "guest after",
         "detected (ms)", "recovered (ms)"])


def plot_cpu(res: Path):
    rows = read_rows(res / "cpu.csv")
    phases = read_rows(res / "phases.csv") if (res / "phases.csv").exists() else []
    fig, ax = plt.subplots(figsize=(12, 4))

    for i, p in enumerate(phases):
        start, end = num(p["start_s"]), num(p["end_s"])
        ax.axvspan(start, end, color=PHASE_COLORS[i % 2], zorder=0)
        ax.text((start + end) / 2, 1.0, p["phase"], ha="center", va="bottom",
                transform=ax.get_xaxis_transform(), fontsize=8)

    # Each time the guest is recreated it gets a new domain ID. Plot those
    # separately so there's no line across the gap, but keep one legend entry.
    labelled = set()
    for domid in sorted({int(r["domid"]) for r in rows}):
        pts = [(num(r["time_s"]), num(r["cpu_pct"]), r["name"])
               for r in rows if int(r["domid"]) == domid]
        t, pct, names = zip(*pts)
        name = names[0]
        ax.plot(t, pct, color=COLORS.get(name), linewidth=0.8,
                label=None if name in labelled else name)
        labelled.add(name)

    ax.set_xlabel("time since boot (s)")
    ax.set_ylabel("CPU (% of one pCPU)")
    ax.set_title("CPU usage per domain (domstat)", pad=16)
    ax.legend(loc="upper left")
    finish(fig, res, "fig_cpu.png")

    lines = ["## CPU usage per phase", "",
             "| phase | Domain-0 mean % | ecu mean % |", "|---|---|---|"]
    for p in phases:
        name, start, end = p["phase"], num(p["start_s"]), num(p["end_s"])
        means = []
        for dom in ("Domain-0", "ecu"):
            v = [num(r["cpu_pct"]) for r in rows
                 if r["name"] == dom and start <= num(r["time_s"]) <= end]
            means.append(f"{np.mean(v):.1f}" if v else "")
        lines.append(f"| {name} | {means[0]} | {means[1]} |")
    return "\n".join(lines)


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 1
    res = Path(sys.argv[1])
    if not res.is_dir():
        print(f"{res}: not a directory", file=sys.stderr)
        return 1

    sections = ["# Benchmark results", "", f"Source: `{res}`"]
    for name, plot in [("sched.csv", plot_sched), ("contention.csv", plot_contention),
                       ("netlat.csv", plot_netlat), ("memory.csv", plot_memory),
                       ("fault.csv", plot_fault), ("cpu.csv", plot_cpu)]:
        if (res / name).exists():
            sections += ["", plot(res)]
        else:
            print(f"skipping {name}: not found")

    (res / "summary.md").write_text("\n".join(sections) + "\n")
    print(f"wrote {res / 'summary.md'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
