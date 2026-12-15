#!/usr/bin/env python3
"""
SAS Aerospace - L_TargetTrackingTest Ground Truth Log Analyzer & Report Chart Generator

Reads a session directory containing ground_truth.json / ground_truth.csv and generates:
  1. High-resolution 4-panel engineering figure (tracking_report.png):
     - Panel 1: 3D, Horizontal & Vertical Target Distance vs Time
     - Panel 2: IMX477 Target Apparent Size (% frame) with 5% / 6% TEKNOFEST thresholds
     - Panel 3: IMX477 Image-Plane Trajectory (u, v) with AV Hit Zone ([25%..75%] x [10%..90%])
     - Panel 4: Continuous Lock-On Progress (4.0 s target) & Timestamped Scenario Events
  2. Concise terminal summary table (ready for KTR / test reports).

Usage:
  Sim/.venv/bin/python Sim/tools/analyze_tracking_log.py Saved/TargetTrackingLogs/<session_dir>
  Sim/.venv/bin/python Sim/tools/analyze_tracking_log.py --latest
"""
import argparse
import glob
import json
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as patches


ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_LOGS_DIR = os.path.join(ROOT, "Saved", "TargetTrackingLogs")


def find_latest_session(base_dir: str) -> str:
    candidates = [
        p for p in glob.glob(os.path.join(base_dir, "*"))
        if os.path.isdir(p) and os.path.exists(os.path.join(p, "ground_truth.json"))
    ]
    if not candidates:
        raise FileNotFoundError(f"No session directories with ground_truth.json found in {base_dir}")
    candidates.sort(key=lambda p: os.path.getmtime(os.path.join(p, "ground_truth.json")), reverse=True)
    return candidates[0]


def analyze_session(session_dir: str, out_png: str = "") -> str:
    json_path = os.path.join(session_dir, "ground_truth.json")
    if not os.path.exists(json_path):
        raise FileNotFoundError(f"Missing {json_path}")

    with open(json_path, "r", encoding="utf-8") as f:
        data = json.load(f)

    samples = data.get("samples", [])
    events = data.get("events", [])
    summary = data.get("summary", {})
    scenario = data.get("scenario", {})
    lock_rules = data.get("lock_on_rules", {})
    lock_min_size_pct = float(lock_rules.get("simulated_min_size_pct", lock_rules.get("recommended_size_pct", 5.0)))
    required_lock_sec = float(lock_rules.get("required_continuous_sec", 4.0))
    lock_source = lock_rules.get("geometry_source", "unspecified")
    preset = scenario.get("route_preset", "Unknown")
    sess_id = data.get("session_id", os.path.basename(session_dir))

    if not samples:
        raise RuntimeError(f"No samples in {json_path}")

    ts = [s["sim_time_sec"] for s in samples]
    d3 = [s["relative"]["distance_3d_m"] for s in samples]
    dh = [s["relative"]["distance_horiz_m"] for s in samples]
    dv = [s["relative"]["distance_vert_m"] for s in samples]
    bmax = [s["lock_on"]["bbox_max_pct"] for s in samples]
    lock_s = [s["lock_on"]["continuous_lock_sec"] for s in samples]
    in_fov = [s["camera_image"]["in_fov"] for s in samples]
    in_av = [s["lock_on"]["in_hit_zone_av"] for s in samples]

    uv_in = [(s["camera_image"]["uv"][0], s["camera_image"]["uv"][1], s["lock_on"]["lock_condition_met"])
             for s in samples if s["camera_image"]["in_fov"]]

    # Print clean summary table
    in_fov_pct = summary.get("in_fov_pct", 100.0 * sum(in_fov) / len(samples))
    in_av_pct = summary.get("in_av_pct", 100.0 * sum(in_av) / len(samples))
    print(f"\n=== Target Tracking Session Summary: {sess_id} ===")
    print(f"  Scenario Preset : {preset} ({'Airborne' if scenario.get('airborne_corridor') else 'Standby'})")
    print(f"  Samples / Events: {len(samples)} samples, {len(events)} events (duration {ts[-1]:.2f} s)")
    print(f"  Distance (3D)   : min={min(d3):.2f} m | mean={sum(d3)/len(d3):.2f} m | max={max(d3):.2f} m")
    print(f"  Visibility      : IN_FOV={in_fov_pct:.1f}% | IN_AV={in_av_pct:.1f}%")
    print(f"  Target Size (%) : max={max(bmax):.2f}% (sim threshold >= {lock_min_size_pct:.1f}%)")
    print(f"  Lock Source     : {lock_source}")
    print(f"  Oracle Locks    : {data.get('completed_lock_count', 0)} (max continuous={max(lock_s):.2f} s / {required_lock_sec:.1f} s)")
    if events:
        print(f"  Event Timeline  : " + ", ".join(f"{e['event']}@{e['sim_time_sec']:.1f}s" for e in events[:8]))

    # Plot 4-panel engineering figure
    plt.style.use("dark_background")
    fig, axes = plt.subplots(2, 2, figsize=(13.5, 8.2), dpi=160)
    fig.patch.set_facecolor("#0E1218")
    fig.suptitle(
        f"L_TargetTrackingTest  ·  {preset}  ({sess_id})\n"
        f"IN_FOV {in_fov_pct:.1f}%  |  IN_AV {in_av_pct:.1f}%  |  "
        f"Dist {min(d3):.1f}–{max(d3):.1f} m  |  Max Size {max(bmax):.1f}%  |  Oracle Locks: {data.get('completed_lock_count', 0)}",
        color="#F6F9FC", fontsize=11.5, fontweight="bold", y=0.98
    )

    for ax in axes.flat:
        ax.set_facecolor("#141A23")
        ax.grid(True, color="#2A3444", linewidth=0.6, alpha=0.8)
        for spine in ax.spines.values():
            spine.set_color("#344155")

    # Panel 1: Distances
    ax1 = axes[0, 0]
    ax1.plot(ts, d3, color="#F26A1B", lw=2.0, label="3D Distance (m)")
    ax1.plot(ts, dh, color="#52C4FF", lw=1.4, ls="--", label="Horizontal (m)")
    ax1.plot(ts, dv, color="#2ECC71", lw=1.2, alpha=0.85, label="Vertical dAlt (m)")
    ax1.axhline(0.0, color="#566378", lw=0.7)
    ax1.set_title("Target Range (3D / Horizontal / Vertical)", color="#F6F9FC", fontsize=10, fontweight="bold")
    ax1.set_xlabel("Simulation Time (s)")
    ax1.set_ylabel("Distance (m)")
    ax1.legend(loc="upper right", fontsize=8, framealpha=0.5)

    # Panel 2: Target Apparent Size (%)
    ax2 = axes[0, 1]
    ax2.plot(ts, bmax, color="#FF6B6B", lw=2.0, label="Max Span (% of frame)")
    ax2.axhline(5.0, color="#FFD836", lw=1.2, ls="--", label="2026 Rule Minimum (5%)")
    ax2.axhline(lock_min_size_pct, color="#2ECC71", lw=1.0, ls=":", label=f"Sim Lock Threshold ({lock_min_size_pct:.1f}%)")
    ax2.fill_between(ts, 0, bmax, where=[v >= lock_min_size_pct for v in bmax], color="#2ECC71", alpha=0.22)
    ax2.set_title("IMX477 Apparent Target Occupancy (%)", color="#F6F9FC", fontsize=10, fontweight="bold")
    ax2.set_xlabel("Simulation Time (s)")
    ax2.set_ylabel("Frame Span (%)")
    ax2.set_ylim(0, max(10.0, max(bmax) * 1.2))
    ax2.legend(loc="upper right", fontsize=8, framealpha=0.5)

    # Panel 3: IMX477 Image Plane UV Trajectory + AV Hit Zone
    ax3 = axes[1, 0]
    av_rect = patches.Rectangle((0.25, 0.10), 0.50, 0.80, lw=1.6, edgecolor="#FFD836", facecolor="#FFD836", alpha=0.10)
    ax3.add_patch(av_rect)
    ax3.add_patch(patches.Rectangle((0.25, 0.10), 0.50, 0.80, lw=1.6, edgecolor="#FFD836", facecolor="none", label="AV Hit Zone (50%x80%)"))
    if uv_in:
        us = [p[0] for p in uv_in]
        vs = [p[1] for p in uv_in]
        cols = ["#FF2E2E" if p[2] else "#52C4FF" for p in uv_in]
        ax3.plot(us, vs, color="#93B7D8", lw=1.0, alpha=0.65)
        ax3.scatter(us, vs, c=cols, s=16, zorder=4, label="Rival Center (red=oracle criteria met)")
        ax3.scatter([us[0]], [vs[0]], c="#2ECC71", s=55, marker="o", edgecolors="white", zorder=5, label="Start")
    ax3.set_xlim(0.0, 1.0)
    ax3.set_ylim(1.0, 0.0)  # Top-left image origin (v downward)
    ax3.set_title("IMX477 Image-Plane Trajectory (Normalized UV)", color="#F6F9FC", fontsize=10, fontweight="bold")
    ax3.set_xlabel("u (0=Left .. 1=Right)")
    ax3.set_ylabel("v (0=Top .. 1=Bottom)")
    ax3.legend(loc="lower right", fontsize=7.5, framealpha=0.55)

    # Panel 4: Continuous Lock-On Timer & Scenario Events
    ax4 = axes[1, 1]
    ax4.plot(ts, lock_s, color="#2ECC71", lw=2.2, label="Continuous Lock (s)")
    ax4.axhline(required_lock_sec, color="#FF4757", lw=1.3, ls="--", label=f"Required Lock ({required_lock_sec:.1f} s)")
    ax4.fill_between(ts, 0, lock_s, color="#2ECC71", alpha=0.18)
    for ev in events:
        et = ev["sim_time_sec"]
        ename = ev["event"]
        if ename in ("LOCK_ACHIEVED", "TARGET_EXITED_FOV", "TARGET_ENTERED_FOV", "SAFETY_SEPARATION", "AUTO_REENGAGE"):
            ec = "#2ECC71" if ename == "LOCK_ACHIEVED" else ("#FF4757" if "EXITED" in ename or "SAFETY" in ename else "#52C4FF")
            ax4.axvline(et, color=ec, lw=1.0, ls=":", alpha=0.85)
    ax4.set_title("Ground-Truth Oracle Lock & Event Timeline", color="#F6F9FC", fontsize=10, fontweight="bold")
    ax4.set_xlabel("Simulation Time (s)")
    ax4.set_ylabel("Lock Duration (s)")
    ax4.set_ylim(0, max(4.6, max(lock_s) * 1.15))
    ax4.legend(loc="upper left", fontsize=8, framealpha=0.5)

    plt.tight_layout(rect=[0, 0, 1, 0.93])
    if not out_png:
        out_png = os.path.join(session_dir, "tracking_report.png")
    fig.savefig(out_png, dpi=160, facecolor=fig.get_facecolor())
    plt.close(fig)
    print(f"  Saved Report PNG: {out_png}\n")
    return out_png


def main():
    parser = argparse.ArgumentParser(description="Analyze L_TargetTrackingTest CSV/JSON logs and plot report charts")
    parser.add_argument("session_dir", nargs="?", default="", help="Path to Saved/TargetTrackingLogs/<session>")
    parser.add_argument("--latest", action="store_true", help="Automatically pick the most recent session")
    parser.add_argument("--out", default="", help="Optional output PNG path")
    args = parser.parse_args()

    sdir = args.session_dir
    if args.latest or not sdir:
        sdir = find_latest_session(DEFAULT_LOGS_DIR)
    analyze_session(sdir, args.out)


if __name__ == "__main__":
    main()
