#!/usr/bin/env python3
"""
SAS Aerospace — KTR Section 8.3 HSS & Failsafe 6-Panel Report Plotter.

Generates a clean dark-theme engineering figure (`hss_ktr_report.png`) directly from
`Saved/HssFailsafeLogs/<session>/telemetry.csv` & `summary.json`:
  1. Top-Down 2D Competition Arena Map (Arena bounds, Active HSS red cylinders, Home RTL orbit, 6-DoF Flight Trajectory)
  2. Minimum Clearance Distance to Nearest Active HSS Zone (d - R_z) vs Time + Violation Counter
  3. Altitude AGL (with [35..165 m] Vertical Geofence) & Airspeed IAS
  4. Attitude (Roll/Pitch) & Structural Load Factor Nz (G-Force)
  5. Control Surface Deflections (Aileron, Elevator, Rudder, Throttle) — shows coordinated turns & exact TERMINATE
  6. Failsafe State & Competition Penalty Audit Timeline
"""
from __future__ import annotations

import argparse
import csv
import glob
import json
import os
import sys
from typing import List

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as patches
import numpy as np

SIM_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(SIM_DIR)

BG = "#0B0F17"
PANEL = "#121824"
GRID = "#263248"
TEXT = "#E8EEF7"
MUTED = "#98A7BE"
ORANGE = "#F26A1B"
CYAN = "#52C4FF"
RED = "#FF4D52"
AMBER = "#FFC107"
GREEN = "#2ECC71"
PURPLE = "#B388FF"


def find_latest_session() -> str:
    root = os.path.join(ROOT, "Saved", "HssFailsafeLogs")
    dirs = sorted(glob.glob(os.path.join(root, "hss_*")), key=os.path.getmtime)
    if not dirs:
        raise FileNotFoundError(f"No HSS logs found in {root}")
    return dirs[-1]


def generate_hss_report(session_dir: str) -> str:
    csv_path = os.path.join(session_dir, "telemetry.csv")
    sum_path = os.path.join(session_dir, "summary.json")
    with open(sum_path, "r", encoding="utf-8") as f:
        summary = json.load(f)

    rows = []
    with open(csv_path, "r", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            rows.append(r)

    t = np.array([float(r["t_s"]) for r in rows])
    n = np.array([float(r["n_m"]) for r in rows])
    e = np.array([float(r["e_m"]) for r in rows])
    alt = np.array([float(r["alt_m"]) for r in rows])
    ias = np.array([float(r["ias_mps"]) * 3.6 for r in rows])
    roll = np.array([float(r["roll_deg"]) for r in rows])
    pitch = np.array([float(r["pitch_deg"]) for r in rows])
    nz = np.array([float(r["nz_g"]) for r in rows])
    ail = np.array([float(r["ail_cmd"]) for r in rows])
    elev = np.array([float(r["elev_cmd"]) for r in rows])
    rud = np.array([float(r["rud_cmd"]) for r in rows])
    thr = np.array([float(r["thr_cmd"]) for r in rows])
    clr = np.array([float(r["nearest_active_clearance_m"]) for r in rows])
    viol = np.array([float(r["hss_violation_sec"]) for r in rows])
    pen = np.array([float(r["total_penalty_pts"]) for r in rows])
    modes: List[str] = [r["failsafe_mode"] for r in rows]

    plt.rcParams.update({
        "figure.facecolor": BG, "axes.facecolor": PANEL, "axes.edgecolor": GRID,
        "axes.labelcolor": TEXT, "xtick.color": MUTED, "ytick.color": MUTED,
        "text.color": TEXT, "grid.color": GRID, "grid.alpha": 0.45,
        "legend.facecolor": PANEL, "legend.edgecolor": GRID,
    })

    fig, axes = plt.subplots(2, 3, figsize=(17.5, 9.6), dpi=150)
    m = summary["metrics"]
    fig.suptitle(
        f"SAS Aerospace Talon 1400 — HSS & Failsafe 6-DoF Report ({summary['scenario']} · seed={summary['seed']} · wind={summary['wind_mps']} m/s)\n"
        f"Physics: JSBSim 6-DoF | Zones: Mock Server | HSS Violation: {m['hss_violation_sec']:.2f}s (Min Clear: {m['min_active_clearance_m']} m) | Penalty: {m['total_penalty_pts']:.1f} pts",
        fontsize=12.5, fontweight="bold", color=TEXT, y=0.98,
    )

    # Panel 1: 2D Top-Down Competition Arena Map
    ax = axes[0, 0]
    ax.set_title("1. Arena Map, HSS Zones & 6-DoF Trajectory (NED)", fontsize=10.5, color=ORANGE, fontweight="bold")
    arena_rect = patches.Rectangle((-400, -200), 800, 850, lw=1.6, ec=ORANGE, fc="none", ls="--", label="Arena Bounds")
    ax.add_patch(arena_rect)
    # Home RTL orbit
    home_circ = patches.Circle((0, 0), 65.0, lw=1.2, ec=GREEN, fc="none", ls=":", label="Home RTL Orbit")
    ax.add_patch(home_circ)
    ax.scatter([0], [0], c=GREEN, s=45, marker="^", zorder=5)

    for idx, z in enumerate(summary.get("zones", [])):
        col = RED if z.get("type", "HSS") == "HSS" else PURPLE
        c = patches.Circle((z["e"], z["n"]), z["radius_m"], lw=1.8, ec=col, fc=col, alpha=0.28, label=("Active HSS Zone" if idx == 0 else None))
        ax.add_patch(c)
        c_safe = patches.Circle((z["e"], z["n"]), z["radius_m"] + 68.0, lw=0.9, ec=AMBER, fc="none", ls=":", alpha=0.55)
        ax.add_patch(c_safe)
        ax.text(z["e"], z["n"], f"{z['id']}\nR={z['radius_m']:.0f}m", color=TEXT, fontsize=7.5, ha="center", va="center", fontweight="bold")

    # Color trajectory segments by mode
    ax.plot(e, n, color=CYAN, lw=1.8, label="6-DoF Track", zorder=4)
    avoid_mask = np.array([md in ("HSS_AVOID", "PRE_WARN_REROUTE") for md in modes])
    rtl_mask = np.array([md == "RTL_FAILSAFE" for md in modes])
    term_mask = np.array([md == "FLIGHT_TERMINATE" for md in modes])
    if np.any(avoid_mask):
        ax.scatter(e[avoid_mask], n[avoid_mask], c=AMBER, s=9, label="HSS Avoid", zorder=5)
    if np.any(rtl_mask):
        ax.scatter(e[rtl_mask], n[rtl_mask], c=GREEN, s=11, label="RTL Failsafe", zorder=5)
    if np.any(term_mask):
        ax.scatter(e[term_mask], n[term_mask], c=RED, s=14, label="Terminate", zorder=6)
    ax.scatter([e[0]], [n[0]], c="white", s=40, zorder=6)
    ax.set_xlabel("East (m)")
    ax.set_ylabel("North (m)")
    ax.set_aspect("equal", adjustable="box")
    ax.set_xlim(-430, 430)
    ax.set_ylim(-230, 680)
    ax.grid(True)
    ax.legend(fontsize=7.2, loc="lower left")

    # Panel 2: Distance to Nearest Active HSS Zone (d - R) & Violation Time
    ax = axes[0, 1]
    ax.set_title("2. Clearance to Nearest Active HSS Zone (d - R)", fontsize=10.5, color=ORANGE, fontweight="bold")
    clr_plot = np.where(clr < 900.0, clr, np.nan)
    ax.plot(t, clr_plot, color=CYAN, lw=2.0, label="Clearance d - R (m)")
    ax.axhline(0.0, color=RED, lw=1.5, ls="--", label="Zone Boundary (0 m)")
    ax.axhline(68.0, color=AMBER, lw=1.0, ls=":", label="KTR 5 Avoidance Margin")
    ax.fill_between(t, np.minimum(clr_plot, 0.0), 0.0, where=np.nan_to_num(clr_plot, nan=1.0) < 0.0, color=RED, alpha=0.35)
    ax.set_xlabel("Time (s)")
    ax.set_ylabel("Clearance (m)")
    ax.grid(True)
    ax2 = ax.twinx()
    ax2.plot(t, viol, color=RED, lw=1.5, ls="-.", label="Violation (s)")
    ax2.set_ylabel("Cumulative Violation (s)", color=RED)
    ax2.set_ylim(-0.5, max(5.0, float(np.max(viol)) + 2.0))
    ax.legend(fontsize=7.5, loc="upper right")

    # Panel 3: Altitude AGL & Vertical Geofence + Airspeed
    ax = axes[0, 2]
    ax.set_title("3. Altitude AGL (Vertical Fence) & Airspeed", fontsize=10.5, color=ORANGE, fontweight="bold")
    ax.plot(t, alt, color=CYAN, lw=2.0, label="Altitude AGL (m)")
    ax.axhline(35.0, color=RED, lw=1.2, ls="--", label="Min/Max Alt Fence (35-165 m)")
    ax.axhline(165.0, color=RED, lw=1.2, ls="--")
    ax.set_xlabel("Time (s)")
    ax.set_ylabel("Altitude AGL (m)", color=CYAN)
    ax.grid(True)
    ax3 = ax.twinx()
    ax3.plot(t, ias, color=AMBER, lw=1.6, alpha=0.9, label="Airspeed (km/h)")
    ax3.set_ylabel("Airspeed IAS (km/h)", color=AMBER)
    ax.legend(fontsize=7.5, loc="lower left")

    # Panel 4: Roll, Pitch & Structural Load Factor Nz
    ax = axes[1, 0]
    ax.set_title("4. Coordinated Turn Attitude & Load Factor (G)", fontsize=10.5, color=ORANGE, fontweight="bold")
    ax.plot(t, roll, color=CYAN, lw=1.7, label="Roll (deg)")
    ax.plot(t, pitch, color=GREEN, lw=1.5, label="Pitch (deg)")
    ax.set_xlabel("Time (s)")
    ax.set_ylabel("Angle (deg)")
    ax.grid(True)
    ax4 = ax.twinx()
    ax4.plot(t, nz, color=ORANGE, lw=1.6, ls="--", label="Load Factor Nz (G)")
    ax4.set_ylabel("Nz (G)", color=ORANGE)
    ax.legend(fontsize=7.5, loc="upper left")

    # Panel 5: Control Surfaces & Throttle
    ax = axes[1, 1]
    ax.set_title("5. Control Surfaces & Throttle Commands", fontsize=10.5, color=ORANGE, fontweight="bold")
    ax.plot(t, ail, color=CYAN, lw=1.4, label="Aileron")
    ax.plot(t, elev, color=GREEN, lw=1.4, label="Elevator")
    ax.plot(t, rud, color=PURPLE, lw=1.3, label="Rudder")
    ax.plot(t, thr, color=ORANGE, lw=1.8, label="Throttle")
    ax.set_ylim(-1.15, 1.15)
    ax.set_xlabel("Time (s)")
    ax.set_ylabel("Normalized Cmd [-1..+1]")
    ax.grid(True)
    ax.legend(fontsize=7.5, loc="lower left", ncol=2)

    # Panel 6: Failsafe State & Penalty Timeline
    ax = axes[1, 2]
    ax.set_title("6. Failsafe State & Competition Penalty Audit", fontsize=10.5, color=ORANGE, fontweight="bold")
    mode_map = {
        "AUTONOMOUS_PATROL": 0, "MANUAL_FLIGHT": 0,
        "PRE_WARN_REROUTE": 1, "HSS_AVOID": 2,
        "GEOFENCE_RECOVERY": 3, "TARGET_LOST_SEARCH": 4,
        "RTL_FAILSAFE": 5, "SIM_WATCHDOG_HOLD": 6, "FLIGHT_TERMINATE": 7,
    }
    mode_y = np.array([mode_map.get(md, 0) for md in modes])
    ax.step(t, mode_y, where="post", color=AMBER, lw=2.0, label="Active Safety Mode")
    ax.set_yticks([0, 1, 2, 3, 4, 5, 6, 7])
    ax.set_yticklabels(["PATROL", "PRE-WARN", "HSS AVOID", "GEOFENCE", "TGT LOST", "RTL", "WATCHDOG", "TERMINATE"], fontsize=7.5)
    ax.set_xlabel("Time (s)")
    ax.grid(True)
    ax6 = ax.twinx()
    ax6.plot(t, pen, color=RED, lw=1.6, ls="--", label="Total Penalty (pts)")
    ax6.set_ylabel("Penalty (pts)", color=RED)
    ax6.set_ylim(min(-10.0, float(np.min(pen)) - 10.0), 5.0)
    ax.legend(fontsize=7.5, loc="upper left")

    plt.tight_layout(rect=[0, 0, 1, 0.93])
    out_png = os.path.join(session_dir, "hss_ktr_report.png")
    fig.savefig(out_png, facecolor=BG)
    plt.close(fig)
    print(f"Saved KTR 8.3 HSS & Failsafe Report -> {out_png}")
    return out_png


def main():
    p = argparse.ArgumentParser()
    p.add_argument("session_dir", nargs="?", default=None)
    p.add_argument("--latest", action="store_true")
    args = p.parse_args()
    target = find_latest_session() if (args.latest or not args.session_dir) else args.session_dir
    generate_hss_report(target)


if __name__ == "__main__":
    main()
