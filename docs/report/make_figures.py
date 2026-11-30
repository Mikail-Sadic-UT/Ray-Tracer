#!/usr/bin/env python3
"""Generate the report figures from the archived Vista CSVs."""

import argparse
import csv
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch


DATA = Path(__file__).resolve().parents[1] / "data"


def read_csv(filename):
    with (DATA / filename).open(newline="") as stream:
        return [
            row for row in csv.DictReader(stream)
            if row["bvh"] == "lbvh" and row["width"] == "1920"
            and row["height"] == "1080" and row["num_lights"] == "1"
        ]


def save(fig, output, name):
    fig.savefig(output / f"{name}.png", dpi=200, bbox_inches="tight", pad_inches=0.08)
    plt.close(fig)


def architecture(output):
    fig, ax = plt.subplots(figsize=(7.2, 3.4))
    ax.set(xlim=(0, 10), ylim=(0, 5))
    ax.axis("off")

    def box(x, y, width, height, label):
        ax.add_patch(FancyBboxPatch((x, y), width, height, boxstyle="round,pad=0.05",
                                    facecolor="white", edgecolor="black", linewidth=1))
        ax.text(x + width / 2, y + height / 2, label, ha="center", va="center", fontsize=8)

    def arrow(start, end, label="", label_xy=None):
        ax.annotate("", xy=end, xytext=start, arrowprops={"arrowstyle": "->", "color": "black"})
        if label:
            ax.text(*label_xy, label, ha="center", va="center", fontsize=8)

    box(0.2, 4.05, 3.2, 0.7, "Main CPU thread\nLoad scene, select backend")
    box(0.2, 2.78, 3.2, 0.7, "OpenMP build team\nBounds, LBVH, layout")
    box(0.2, 1.47, 3.2, 0.7, "Host buffers\nScene, flat BVH, camera")
    box(0.2, 0.15, 3.2, 0.7, "OpenMP render team\nDynamic tile scheduling")
    box(6.6, 4.05, 3.2, 0.7, "Main CPU thread\nAllocate, copy, launch, wait")
    box(6.6, 2.78, 3.2, 0.7, "GPU default stream\nDevice scene and BVH")
    box(6.6, 1.47, 3.2, 0.7, "CUDA threads · one per pixel\nWrite device RGB and AOVs")
    box(6.6, 0.15, 3.2, 0.7, "Host image\nRGB and optional AOVs")
    arrow((1.8, 4.05), (1.8, 3.48), "Scene", (2.38, 3.77))
    arrow((1.8, 2.78), (1.8, 2.17), "Join", (2.32, 2.47))
    arrow((1.8, 1.47), (1.8, 0.85), "CPU path", (2.59, 1.16))
    arrow((3.4, 0.50), (6.6, 0.50), "Write pixels, then join", (5, 0.76))
    arrow((3.4, 1.81), (6.6, 4.40), "CUDA path", (4.48, 3.44))
    arrow((8.2, 4.05), (8.2, 3.48), "H→D copy", (9.05, 3.77))
    arrow((8.2, 2.78), (8.2, 2.17), "Launch", (8.93, 2.47))
    arrow((8.2, 1.47), (8.2, 0.85), "Wait, then D→H copy", (9.7, 1.16))
    save(fig, output, "architecture")


def cpu_scaling(sweep, output):
    fig, ax = plt.subplots(figsize=(6.4, 3.25), layout="constrained")
    for quantity, label, marker in (("T_br", "Build and render", "s"),
                                    ("T_frame", "Prepared frame", "o")):
        points = sorted(
            (int(row["render_threads"]), float(row["median_ms"])) for row in sweep
            if row["backend"] == "cpu" and row["scene"] == "bench_1m_s1"
            and row["quantity"] == quantity and row["build_threads"] == row["render_threads"]
        )
        threads, times = zip(*points)
        ax.plot(threads, [times[0] / time for time in times], marker=marker, label=label)
    ax.plot([1, 72], [1, 72], "--", color="0.4", label="Ideal")
    ax.set(xlabel="OpenMP threads (build = render)", ylabel="Speedup over one thread (×)",
           xlim=(0, 76), ylim=(0, 76), xticks=[1, 8, 16, 32, 48, 64, 72])
    ax.grid(alpha=0.22)
    ax.legend(loc="upper left")
    save(fig, output, "figure-1-cpu-scaling")


def input_size(final, output):
    fig, axes = plt.subplots(1, 3, figsize=(7.25, 2.95), sharey=True, layout="constrained")
    for ax, quantity, title in zip(
        axes, ("T_br", "T_frame", "T_app"), ("Build and render", "Prepared frame", "Cold process")
    ):
        for role, label, marker in (
            ("one_core", "One CPU thread", "o"), ("cpu_star", "Multicore CPU", "s"),
            ("gpu_star", "CPU + CUDA", "^"),
        ):
            points = sorted(
                (int(row["num_primitives"]), float(row["median_ms"])) for row in final
                if row["quantity"] == quantity and role in row["roles"].split()
            )
            sizes, times = zip(*points)
            ax.plot(sizes, times, label=label, marker=marker)
        ax.set(xscale="log", yscale="log", title=title, xlabel="Primitives",
               ylim=(0.4, 4000), xticks=[10000, 100000, 1000000], xticklabels=["10K", "100K", "1M"])
        ax.grid(alpha=0.22)
    axes[0].set_ylabel("Median elapsed time (ms)")
    axes[2].legend(loc="lower right", fontsize=8)
    save(fig, output, "figure-2-input-size")


def gpu_phases(final, output):
    fig, axes = plt.subplots(2, 1, figsize=(7.2, 3.4), layout="constrained")
    phases = [
        ("Scene load and arguments", "#b9c8d8", ("args_ms", "load_ms")),
        ("CUDA initialization", "#8e9db0", ("cuda_init_ms",)),
        ("CPU build and layout", "#50799c", ("bounds_ms", "build_ms", "layout_ms")),
        ("Device allocation", "#bfa770", ("alloc_ms",)),
        ("Host to device", "#dfc892", ("upload_ms",)),
        ("Render interval", "#456a51", ("render_ms",)),
        ("Device to host", "#90ae98", ("download_ms",)),
        ("Unattributed", "#d8d8d8", ("unattributed_ms",)),
    ]
    handles = {}
    for ax, quantity, label in zip(axes, ("T_app", "T_br"), ("Cold process", "Build and render")):
        row = next(row for row in final if row["scene"] == "bench_1m_s1" and
                   row["quantity"] == quantity and row["backend"] == "cuda" and
                   row["build_threads"] == "72")
        left = 0
        for name, color, keys in phases:
            duration = sum(float(row[key] or 0) for key in keys)
            if duration:
                handles[name] = ax.barh(0, duration, left=left, color=color, edgecolor="white",
                                        linewidth=0.5, height=0.5, label=name)
                left += duration
        ax.set(xlabel="Elapsed time (ms)", title=label, yticks=[], xlim=(0, left * 1.065))
        ax.text(left + 0.008 * left, 0, f"{left:.1f}", va="center", fontsize=8)
    fig.legend([handles[name] for name, *_ in phases], [name for name, *_ in phases],
               loc="lower center", bbox_to_anchor=(0.5, -0.18), ncols=4, frameon=False, fontsize=8)
    save(fig, output, "figure-3-gpu-phases")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).parent / "figures")
    output = parser.parse_args().output
    output.mkdir(parents=True, exist_ok=True)
    final = read_csv("vista-final-kernel-1176636.csv")
    architecture(output)
    cpu_scaling(read_csv("vista-core-1175084.csv"), output)
    input_size(final, output)
    gpu_phases(final, output)
    tuning(output)
    extra_workloads(output)
    transfers(output)


def tuning(output):
    before = read_csv("vista-final-dev-1176602.csv")
    after = read_csv("vista-final-kernel-1176636.csv")
    def build_time(rows):
        return float(next(row["median_ms"] for row in rows
                          if row["scene"] == "bench_1m_s1" and row["backend"] == "cuda"
                          and row["quantity"] == "T_br" and row["build_threads"] == "72"))

    # Nsight summaries record a 12-launch mean and single-launch occupancy.
    profiles = []
    for filename in ("vista-profile-dev-1176602.txt", "vista-profile-kernel-1176636.txt"):
        section = (DATA / filename).read_text().split("== bench_1m_s1")[1]
        kernel_line = next(line for line in section.splitlines() if "megakernel<" in line)
        occupancy = next(line for line in section.splitlines() if "Achieved Occupancy" in line)
        profiles.append((float(kernel_line.split()[3]) / 1e6, float(occupancy.split()[-1])))
    fig, axes = plt.subplots(1, 3, figsize=(7.2, 2.45), layout="constrained")
    values = ([p[0] for p in profiles], [build_time(before), build_time(after)],
              [p[1] for p in profiles])
    for ax, times, title, unit in zip(
        axes, values, ("Kernel", "Build and render", "Achieved occupancy"),
        ("Time (ms)", "Time (ms)", "Occupancy (%)")
    ):
        bars = ax.bar(["Before", "After"], times, color=["#8e9db0", "#456a51"], width=0.6)
        ax.bar_label(bars, fmt="%.2f", padding=3, fontsize=9)
        ax.set(title=title, ylabel=unit, ylim=(0, max(times) * 1.24))
    save(fig, output, "figure-4-kernel-tuning")


def extra_workloads(output):
    rows = []
    for filename in ("vista-extra-1175084.csv", "vista-extra-1175611.csv"):
        with (DATA / filename).open(newline="") as stream:
            rows.extend(row for row in csv.DictReader(stream)
                        if row["quantity"] == "T_frame" and row["width"] == "3840")
    scenes = ["showcase", "balls", "dragon_gold", "dragon_green", "map_crew"]
    fig, axes = plt.subplots(1, 2, figsize=(7.2, 3.1), layout="constrained",
                             gridspec_kw={"width_ratios": [1.7, 1]})
    for backend, label, offset, color in (
        ("cpu", "CPU, 72 threads", -0.18, "#8e9db0"),
        ("cuda", "CUDA", 0.18, "#456a51"),
    ):
        times = [float(next(row["median_ms"] for row in rows
                            if row["scene"] == scene and row["backend"] == backend))
                 for scene in scenes]
        bars = axes[0].barh([i + offset for i in range(len(scenes))], times,
                            height=0.34, label=label, color=color)
        axes[0].bar_label(bars, fmt="%.1f", padding=2, fontsize=8)
    axes[0].set(yticks=range(len(scenes)),
                yticklabels=["Showcase", "Balls", "Dragon gold", "Dragon green", "Map + crew"],
                xlabel="Prepared frame (ms)", xlim=(0, 132), title="4K stills")
    axes[0].invert_yaxis()
    axes[0].legend(fontsize=8, loc="upper center", bbox_to_anchor=(0.5, -0.20),
                   ncols=2, frameon=False)
    with (DATA / "vista-extra-walks-1175084.csv").open(newline="") as stream:
        walks = list(csv.DictReader(stream))
    for backend, offset, color in (("cpu", -0.18, "#8e9db0"), ("cuda", 0.18, "#456a51")):
        times = [float(next(row["total_ms"] for row in walks
                            if row["backend"] == backend and row["width"] == width)) / 1000
                 for width in ("1920", "3840")]
        bars = axes[1].barh([i + offset for i in range(2)], times, height=0.34, color=color)
        axes[1].bar_label(bars, fmt="%.1f", padding=2, fontsize=8)
    axes[1].set(yticks=[0, 1], yticklabels=["1080p", "4K"], xlabel="Render + download (s)",
                xlim=(0, 68), title="House, 240 frames")
    axes[1].invert_yaxis()
    save(fig, output, "figure-b1-extra-workloads")


def transfers(output):
    fig, ax = plt.subplots(figsize=(6.2, 2.2), layout="constrained")
    rows = []
    for filename, threads in (("laptop-run1-core.csv", "8"), ("vista-core-1175084.csv", "72")):
        rows.append(next(row for row in read_csv(filename)
                         if row["scene"] == "bench_1m_s1" and row["quantity"] == "T_br"
                         and row["backend"] == "cuda" and row["build_threads"] == threads))
    left = [0, 0]
    for key, label, color in (("alloc_ms", "Allocation", "#8e9db0"),
                               ("upload_ms", "Upload", "#50799c"),
                               ("download_ms", "Download", "#456a51")):
        times = [float(row[key]) for row in rows]
        ax.barh([0, 1], times, left=left, label=label, color=color)
        left = [a + b for a, b in zip(left, times)]
    for i, total in enumerate(left):
        ax.text(total + 0.15, i, f"{total:.2f}", va="center", fontsize=9)
    ax.set(yticks=[0, 1], yticklabels=["Laptop · PCIe", "Vista · NVLink-C2C"],
           xlabel="Allocation + transfers (ms)", xlim=(0, 13))
    ax.invert_yaxis()
    ax.legend(loc="lower right", fontsize=8)
    save(fig, output, "figure-b2-transfers")


if __name__ == "__main__":
    main()
