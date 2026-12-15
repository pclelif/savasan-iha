#!/usr/bin/env python3
"""
SAS Aerospace — L_LockOnTest KTR Section 8.3 Engineering Report & Chart Generator

Reads a Lock-On Mission session directory (mission_log.csv + mission_summary.json)
and generates a publication-grade 6-panel dark-theme engineering figure (lockon_ktr_report.png):
  1. 2D Top-Down Tactical Flight Trajectories (Ownship, Rival 1 Red, Rival 2 Blue + Arena Bounds)
  2. Image-Plane Centering Errors (ex, ey) & PID Guidance Commands (Bank/Pitch)
  3. Target Distance (3D) & Apparent Frame Occupancy (% with 5% Rule / 6% Recommended Thresholds)
  4. Ownship 6-DoF Aerodynamic State (Airspeed km/h, Altitude AGL m, G-Force Load Factor Nz)
  5. Detector Quality Audit (AH-vs-HH Coverage % >= 90% & IoU vs Time)
  6. Continuous Lock-On Progress (4.0 s target) & Judge Validated Lock Events

Usage:
  Sim/.venv/bin/python Sim/tools/analyze_lockon_log.py Saved/LockOnMissionLogs/<session_dir>
  Sim/.venv/bin/python Sim/tools/analyze_lockon_log.py --latest
"""
import argparse
import csv
import glob
import json
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as patches

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_LOGS_DIR = os.path.join(ROOT, "Saved", "LockOnMissionLogs")


def find_latest_session(base_dir: str) -> str:
    cands = [
        p for p in glob.glob(os.path.join(base_dir, "*"))
        if os.path.isdir(p) and os.path.exists(os.path.join(p, "mission_summary.json"))
    ]
    if not cands:
        raise FileNotFoundError(f"No Lock-On mission sessions found in {base_dir}")
    cands.sort(key=lambda p: os.path.getmtime(os.path.join(p, "mission_summary.json")), reverse=True)
    return cands[0]


def analyze_session(session_dir: str, out_png: str = "") -> str:
    sum_path = os.path.join(session_dir, "mission_summary.json")
    csv_path = os.path.join(session_dir, "mission_log.csv")
    if not (os.path.exists(sum_path) and os.path.exists(csv_path)):
        raise FileNotFoundError(f"Missing mission_summary.json or mission_log.csv in {session_dir}")

    with open(sum_path, "r", encoding="utf-8") as f:
        summary = json.load(f)
    with open(csv_path, "r", encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        raise RuntimeError(f"Empty mission_log.csv in {session_dir}")

    ts = [float(r["t_s"]) for r in rows]
    own_n = [float(r["own_n"]) for r in rows]
    own_e = [float(r["own_e"]) for r in rows]
    own_alt = [float(r["own_alt"]) for r in rows]
    own_ias = [float(r["own_ias_kmh"]) for r in rows]
    own_nz = [float(r["own_nz"]) for r in rows]
    cmd_bank = [float(r["cmd_bank"]) for r in rows]
    own_roll = [float(r["own_roll"]) for r in rows]

    r1_n = [float(r["r1_n"]) for r in rows]
    r1_e = [float(r["r1_e"]) for r in rows]
    r1_d = [float(r["r1_dist_m"]) for r in rows]
    r1_sz = [float(r["r1_hh_size_pct"]) for r in rows]
    r2_active = any(int(r["r2_active"]) == 1 for r in rows)
    r2_d = [float(r["r2_dist_m"]) for r in rows]
    r2_sz = [float(r["r2_hh_size_pct"]) for r in rows]

    det_ex = [float(r["det_ex"]) for r in rows]
    det_ey = [float(r["det_ey"]) for r in rows]
    det_sz = [float(r["det_size_pct"]) for r in rows]
    cov = [float(r["judge_cov_pct"]) for r in rows]
    iou = [float(r["judge_iou"]) for r in rows]
    lock_s = [float(r["lock_sec"]) for r in rows]
    j_lock_s = [float(r["judge_valid_sec"]) for r in rows]

    m = summary.get("metrics", {})
    sess_id = summary.get("session_id", os.path.basename(session_dir))
    scen = summary.get("scenario", "unknown")
    det_src = summary.get("detector_source", "unknown")
    packets = summary.get("packets", [])

    plt.style.use("dark_background")
    fig, axes = plt.subplots(2, 3, figsize=(16.5, 9.2), dpi=160)
    fig.patch.set_facecolor("#0D1117")
    fig.suptitle(
        f"L_LockOnTest (KTR 8.3) · {scen} · detector={det_src} ({sess_id})\n"
        f"Det Rate {m.get('detection_rate_pct', 0):.1f}% | |ex|={m.get('mean_abs_ex', 0):.3f} |ey|={m.get('mean_abs_ey', 0):.3f} | "
        f"Cov {m.get('mean_coverage_pct', 0):.1f}% | IoU {m.get('mean_iou', 0):.2f} | "
        f"Judge Valid Auto Locks: {m.get('judge_valid_autonomous_locks', 0)} (Score: {m.get('competition_score_pts', 0)} pts)",
        color="#F6F9FC", fontsize=11, fontweight="bold", y=0.985,
    )

    for ax in axes.flat:
        ax.set_facecolor("#141B24")
        ax.grid(True, color="#263244", linewidth=0.6, alpha=0.85)
        for sp in ax.spines.values():
            sp.set_color("#334155")

    # 1. 2D Tactical Flight Trajectories + Arena Bounds
    ax1 = axes[0, 0]
    ax1.add_patch(patches.Rectangle((-400, -200), 800, 850, lw=1.2, ls="--", edgecolor="#F26A1B", facecolor="none", label="Arena Bounds"))
    ax1.plot(own_e, own_n, color="#52C4FF", lw=2.0, label="Ownship (Talon 1400)")
    ax1.plot(r1_e, r1_n, color="#FF5A5F", lw=1.8, label="Rival 1 (Red)")
    ax1.scatter([own_e[0]], [own_n[0]], c="#52C4FF", s=40, zorder=5)
    ax1.scatter([r1_e[0]], [r1_n[0]], c="#FF5A5F", s=40, zorder=5)
    ax1.set_aspect("equal", adjustable="datalim")
    ax1.set_title("2D Tactical Flight Paths (East vs North)", fontsize=9.5, fontweight="bold")
    ax1.set_xlabel("East (m)")
    ax1.set_ylabel("North (m)")
    ax1.legend(loc="best", fontsize=7.5, framealpha=0.55)

    # 2. Image-Plane Centering Error (ex, ey) & Bank Response
    ax2 = axes[0, 1]
    ax2.plot(ts, det_ex, color="#52C4FF", lw=1.6, label="Horiz Error ex")
    ax2.plot(ts, det_ey, color="#F26A1B", lw=1.5, label="Vert Error ey")
    ax2.axhspan(-0.5, 0.5, color="#FFD836", alpha=0.08, label="AV Horizontal Band (|ex|<=0.5)")
    ax2.axhline(0.0, color="#64748B", lw=0.7)
    ax2.set_ylim(-1.05, 1.05)
    ax2.set_title("IMX477 Centering Error (ex, ey)", fontsize=9.5, fontweight="bold")
    ax2.set_xlabel("Time (s)")
    ax2.set_ylabel("Normalized Image Error")
    ax2.legend(loc="upper right", fontsize=7.5, framealpha=0.55)

    # 3. Distance & Apparent Frame Size (%)
    ax3 = axes[0, 2]
    ax3.plot(ts, r1_sz, color="#FF5A5F", lw=1.8, label="Rival 1 True HH Size (%)")
    if r2_active:
        ax3.plot(ts, r2_sz, color="#4A9BFF", lw=1.6, label="Rival 2 True HH Size (%)")
    ax3.plot(ts, det_sz, color="#2ECC71", lw=1.2, ls="--", alpha=0.85, label="Detector AH Size (%)")
    ax3.axhline(5.0, color="#FFD836", lw=1.1, ls="--", label="Rule Min 5%")
    ax3.axhline(6.0, color="#2ECC71", lw=1.0, ls=":", label="Recommended 6%")
    ax3.set_title("Target Apparent Size (% Frame Span)", fontsize=9.5, fontweight="bold")
    ax3.set_xlabel("Time (s)")
    ax3.set_ylabel("Frame Span (%)")
    ax3.set_ylim(0, max(12.0, max(r1_sz + det_sz) * 1.15))
    ax3.legend(loc="upper right", fontsize=7.2, framealpha=0.55)

    # 4. Ownship 6-DoF Kinematics (Airspeed, Altitude, G-Force)
    ax4 = axes[1, 0]
    ax4.plot(ts, own_ias, color="#52C4FF", lw=1.7, label="Airspeed (km/h)")
    ax4.plot(ts, own_alt, color="#2ECC71", lw=1.5, label="Altitude AGL (m)")
    ax4b = ax4.twinx()
    ax4b.plot(ts, own_nz, color="#F26A1B", lw=1.2, alpha=0.85, label="Load Factor Nz (G)")
    ax4b.set_ylabel("G-Force (Nz)", color="#F26A1B")
    ax4.set_title("Ownship 6-DoF State (IAS, Alt, G-Force)", fontsize=9.5, fontweight="bold")
    ax4.set_xlabel("Time (s)")
    ax4.set_ylabel("km/h  /  m AGL")
    ax4.legend(loc="upper left", fontsize=7.5, framealpha=0.55)

    # 5. Judge Coverage (%) & IoU Audit
    ax5 = axes[1, 1]
    ax5.plot(ts, cov, color="#2ECC71", lw=1.7, label="AH Coverage of GT HH (%)")
    ax5.axhline(90.0, color="#FFD836", lw=1.2, ls="--", label="Sartname Min Coverage (90%)")
    ax5b = ax5.twinx()
    ax5b.plot(ts, iou, color="#52C4FF", lw=1.2, alpha=0.8, label="AH vs HH IoU")
    ax5b.set_ylim(0, 1.05)
    ax5b.set_ylabel("IoU", color="#52C4FF")
    ax5.set_ylim(0, 105)
    ax5.set_title("Sartname 6.1.1 Judge Audit (AH vs GT HH)", fontsize=9.5, fontweight="bold")
    ax5.set_xlabel("Time (s)")
    ax5.set_ylabel("HH Coverage (%)")
    ax5.legend(loc="lower right", fontsize=7.5, framealpha=0.55)

    # 6. Continuous Lock-On Progress & Packet Submission Events
    ax6 = axes[1, 2]
    ax6.plot(ts, lock_s, color="#FF5A5F", lw=1.8, label="Onboard FSM Lock Timer (s)")
    ax6.plot(ts, j_lock_s, color="#2ECC71", lw=1.6, ls="--", label="Judge Verified Valid Lock (s)")
    ax6.axhline(4.0, color="#FFD836", lw=1.2, ls=":", label="Required 4.0 s Continuous")
    for p in packets:
        t_end = float(p.get("lock_end_sim_s", 0.0))
        ok = "VALID" in str(p.get("judge_verdict", ""))
        ax6.axvline(t_end, color="#2ECC71" if ok else "#FF3B30", lw=1.4, ls="-.")
    ax6.set_ylim(0, 4.7)
    ax6.set_title("Lock-On Continuity & Submitted Packets", fontsize=9.5, fontweight="bold")
    ax6.set_xlabel("Time (s)")
    ax6.set_ylabel("Continuous Lock (s)")
    ax6.legend(loc="upper left", fontsize=7.5, framealpha=0.55)

    plt.tight_layout(rect=[0, 0, 1, 0.93])
    if not out_png:
        out_png = os.path.join(session_dir, "lockon_ktr_report.png")
    fig.savefig(out_png, dpi=160, facecolor=fig.get_facecolor())
    plt.close(fig)
    print(f"Saved KTR 8.3 Lock-On Report -> {out_png}")
    return out_png


def main():
    p = argparse.ArgumentParser(description="Analyze L_LockOnTest logs and generate KTR 8.3 charts")
    p.add_argument("session_dir", nargs="?", default="", help="Path to Saved/LockOnMissionLogs/<session>")
    p.add_argument("--latest", action="store_true", help="Pick most recent session automatically")
    p.add_argument("--out", default="", help="Optional output PNG path")
    args = p.parse_args()

    sdir = args.session_dir
    if args.latest or not sdir:
        sdir = find_latest_session(DEFAULT_LOGS_DIR)
    analyze_session(sdir, args.out)


if __name__ == "__main__":
    main()
