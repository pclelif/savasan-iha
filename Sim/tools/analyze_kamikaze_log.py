#!/usr/bin/env python3
"""
SAS Aerospace — KTR §8.3.4 Kamikaze Mission 6-Panel Engineering Chart Generator

Reads `telemetry.csv` & `summary.json` from Saved/KamikazeMissionLogs/<session>/
and produces `ktr_8_3_kamikaze_report.png` (6 high-DPI publication panels):
  1. Top-Down Tactical Track (Runway, 2x2m QR + 45 deg pit, optional HSS zones, Dive/Read/Pull-Up)
  2. Altitude & Dive Profile vs Time (100 m min dive start, 30 m pull-up, 20 m floor, dive shading)
  3. Airspeed (25-30 m/s KTR 4.2.2 band) & Load Factor Nz (1.93 g KTR 4.2.4, 2.8 g limit)
  4. Pitch / Roll Attitude & Elevator / Throttle Commands (gradual pull-up proof)
  5. Image-Plane Centering Errors (ex, ey) & QR AV Full-Containment / Decode Timeline
  6. Official TEKNOFEST 2026 §6.2 Judge Audit & Fidelity Boundaries Scorecard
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

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SIM_DIR = os.path.dirname(TOOLS_DIR)
ROOT = os.path.dirname(SIM_DIR)
LOG_ROOT = os.path.join(ROOT, "Saved", "KamikazeMissionLogs")


def find_latest_session(log_root: str = LOG_ROOT) -> str:
    dirs = sorted(
        [d for d in glob.glob(os.path.join(log_root, "kamikaze_*")) if os.path.isdir(d)],
        key=os.path.getmtime,
    )
    if not dirs:
        raise FileNotFoundError(f"No kamikaze mission logs found under {log_root}")
    return dirs[-1]


def generate_kamikaze_chart(session_dir: str, out_png: str | None = None) -> str:
    csv_path = os.path.join(session_dir, "telemetry.csv")
    sum_path = os.path.join(session_dir, "summary.json")
    if not os.path.exists(csv_path) or not os.path.exists(sum_path):
        raise FileNotFoundError(f"Missing telemetry.csv or summary.json in {session_dir}")

    with open(sum_path, "r", encoding="utf-8") as f:
        summary = json.load(f)

    rows = []
    with open(csv_path, "r", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            rows.append(r)
    if not rows:
        raise RuntimeError(f"Empty telemetry.csv in {session_dir}")

    t = np.array([float(r["t"]) for r in rows])
    n = np.array([float(r["n"]) for r in rows])
    e = np.array([float(r["e"]) for r in rows])
    alt = np.array([float(r["alt"]) for r in rows])
    vt = np.array([float(r["vt_mps"]) for r in rows])
    roll = np.array([float(r["roll"]) for r in rows])
    pitch = np.array([float(r["pitch"]) for r in rows])
    nz = np.array([float(r["nz"]) for r in rows])
    elev = np.array([float(r["elev"]) for r in rows])
    thr = np.array([float(r["thr"]) for r in rows])
    ex = np.array([float(r["det_ex"]) for r in rows])
    ey = np.array([float(r["det_ey"]) for r in rows])
    det_flag = np.array([int(r["det_detected"]) for r in rows])
    dec_flag = np.array([int(r["det_decoded"]) for r in rows])
    gt_av = np.array([int(r["gt_full_av"]) for r in rows])
    states = [r["fsm_state"] for r in rows]

    qr_info = summary.get("qr_target", {})
    qr_n = float(qr_info.get("north_m", 280.0))
    qr_e = float(qr_info.get("east_m", 0.0))
    walls_on = bool(qr_info.get("walls_45deg_3m_enabled", True))
    j = summary.get("judge", {})

    plt.rcParams.update({
        "figure.facecolor": "#0E131B",
        "axes.facecolor": "#141C27",
        "axes.edgecolor": "#2C3A4E",
        "axes.labelcolor": "#DCE5F2",
        "text.color": "#DCE5F2",
        "xtick.color": "#9FB0C8",
        "ytick.color": "#9FB0C8",
        "grid.color": "#243042",
        "grid.alpha": 0.65,
        "font.size": 9,
    })

    fig, axes = plt.subplots(2, 3, figsize=(18.5, 10.5), dpi=150)
    fig.subplots_adjust(left=0.055, right=0.975, top=0.90, bottom=0.07, wspace=0.34, hspace=0.30)

    mode_lbl = "HEADLESS SYNTH-IMX477 PIXEL QR" if summary.get("headless") else f"LIVE UE5 ({summary.get('detector_mode', 'vision').upper()})"
    verdict_tag = "PASS (+300)" if j.get("valid_kamikaze") else f"NO PASS ({j.get('total_score', 0):+.0f})"
    fig.suptitle(
        f"SAS Aerospace Talon 1400 — KTR §8.3.4 Kamikaze QR Dive Verification  |  "
        f"{summary.get('scenario')}  |  {mode_lbl}  |  {verdict_tag}",
        fontsize=12.5,
        fontweight="bold",
        color="#F2F6FC",
        y=0.96,
    )

    # Identify dive & pull-up masks
    dive_mask = np.array([s in ("DIVING", "QR_CONFIRMED") for s in states])
    pull_mask = np.array([s in ("PULL_UP", "ABORT_PULL_UP") for s in states])

    # ------------------------------------------------------------------
    # Panel 1: 2D Top-Down Tactical Track
    # ------------------------------------------------------------------
    ax = axes[0, 0]
    ax.set_title("1. Tactical Ground Track (NED)", fontweight="bold")
    # Runway strip
    ax.add_patch(patches.Rectangle((qr_e - 18.0, qr_n - 180.0), 36.0, 360.0, color="#2A333E", alpha=0.65, label="Airstrip"))
    # QR target + 45 deg pit footprint
    if walls_on:
        ax.add_patch(patches.Rectangle((qr_e - 4.0, qr_n - 4.0), 8.0, 8.0, fill=False, edgecolor="#F5A623", lw=1.6, ls="--", label="45° Shield Pit (8x8m)"))
    ax.scatter([qr_e], [qr_n], s=95, marker="s", color="#FFFFFF", edgecolor="#FF3B30", lw=1.8, zorder=6, label="2x2m QR Target")

    ax.plot(e, n, color="#4DA6FF", lw=1.8, label="Flight Track")
    if np.any(dive_mask):
        ax.plot(e[dive_mask], n[dive_mask], color="#FF5C5C", lw=2.8, label="Dive Phase")
    if np.any(pull_mask):
        ax.plot(e[pull_mask], n[pull_mask], color="#39D98A", lw=2.6, label="Pull-Up")
    if np.any(dec_flag > 0):
        ax.scatter(e[dec_flag > 0], n[dec_flag > 0], s=32, color="#FFD60A", zorder=7, label="QR Decoded")
    ax.set_xlabel("East (m)")
    ax.set_ylabel("North (m)")
    ax.grid(True)
    ax.axis("equal")
    ax.legend(loc="upper right", fontsize=7.5, framealpha=0.8)

    # ------------------------------------------------------------------
    # Panel 2: Altitude & Dive Profile vs Time
    # ------------------------------------------------------------------
    ax = axes[0, 1]
    ax.set_title("2. Altitude Profile & Competition Gates", fontweight="bold")
    ax.plot(t, alt, color="#5EC2FF", lw=2.2, label="Alt AGL (m)")
    ax.axhline(100.0, color="#FFD60A", ls="--", lw=1.3, label="Min Dive Start (100 m)")
    ax.axhline(30.0, color="#FF9F1C", ls=":", lw=1.3, label="KTR Pull-Up (30 m)")
    ax.axhline(20.0, color="#FF453A", ls="--", lw=1.2, label="Safety Floor (20 m)")
    if np.any(dive_mask):
        ax.fill_between(t, 0, np.max(alt) + 15, where=dive_mask, color="#FF453A", alpha=0.12, label="DIVING")
    if np.any(pull_mask):
        ax.fill_between(t, 0, np.max(alt) + 15, where=pull_mask, color="#39D98A", alpha=0.14, label="PULL_UP")
    if np.any(dec_flag > 0):
        ax.scatter(t[dec_flag > 0], alt[dec_flag > 0], s=28, color="#FFD60A", zorder=6, label="QR Read")
    ax.set_xlabel("Sim Time (s)")
    ax.set_ylabel("Altitude AGL (m)")
    ax.set_ylim(0, max(135.0, float(np.max(alt)) + 12.0))
    ax.grid(True)
    ax.legend(loc="upper right", fontsize=7.2, framealpha=0.8)

    # ------------------------------------------------------------------
    # Panel 3: Airspeed & Structural Load Factor Nz (G-Force)
    # ------------------------------------------------------------------
    ax = axes[0, 2]
    ax.set_title("3. Airspeed (KTR 4.2.2) & Load Factor Nz (KTR 4.2.4)", fontweight="bold")
    ax.axhspan(25.0, 30.0, color="#4DA6FF", alpha=0.10, label="KTR Dive Speed (25-30 m/s)")
    l1, = ax.plot(t, vt, color="#4DA6FF", lw=2.0, label="Airspeed (m/s)")
    ax.set_xlabel("Sim Time (s)")
    ax.set_ylabel("Airspeed (m/s)", color="#4DA6FF")
    ax.set_ylim(10.0, max(34.0, float(np.max(vt)) + 3.0))
    ax.grid(True)

    ax2 = ax.twinx()
    l2, = ax2.plot(t, nz, color="#FF7B54", lw=2.0, label="Load Factor Nz (g)")
    l3 = ax2.axhline(1.93, color="#FFD60A", ls=":", lw=1.2, label="KTR 4.2.4 Nominal (1.93 g)")
    l4 = ax2.axhline(2.80, color="#FF453A", ls="--", lw=1.3, label="KTR 8.3.4 Limit (2.80 g)")
    ax2.set_ylabel("Load Factor Nz (g)", color="#FF7B54")
    ax2.set_ylim(-0.2, max(3.2, float(np.max(nz)) + 0.4))
    lines = [l1, l2, l3, l4]
    ax.legend(lines, [l.get_label() for l in lines], loc="upper right", fontsize=7.2, framealpha=0.8)

    # ------------------------------------------------------------------
    # Panel 4: Attitude & Control Surfaces
    # ------------------------------------------------------------------
    ax = axes[1, 0]
    ax.set_title("4. Dive/Pull-Up Attitude & Control Outputs", fontweight="bold")
    ax.plot(t, pitch, color="#5EC2FF", lw=2.0, label="Pitch θ (deg)")
    ax.plot(t, roll, color="#B084F5", lw=1.4, alpha=0.85, label="Roll φ (deg)")
    ax.axhline(-30.0, color="#FF9F1C", ls=":", lw=1.0, alpha=0.7)
    ax.axhline(-45.0, color="#FF453A", ls=":", lw=1.0, alpha=0.7)
    ax.set_xlabel("Sim Time (s)")
    ax.set_ylabel("Angle (deg)")
    ax.grid(True)

    ax4 = ax.twinx()
    ax4.plot(t, elev, color="#39D98A", lw=1.3, ls="--", alpha=0.85, label="Elevator cmd")
    ax4.plot(t, thr, color="#FFD60A", lw=1.3, ls="-.", alpha=0.85, label="Throttle cmd")
    ax4.set_ylabel("Norm Cmd [-1..+1]")
    ax4.set_ylim(-1.05, 1.15)
    h1, lb1 = ax.get_legend_handles_labels()
    h2, lb2 = ax4.get_legend_handles_labels()
    ax.legend(h1 + h2, lb1 + lb2, loc="lower right", fontsize=7.2, framealpha=0.8)

    # ------------------------------------------------------------------
    # Panel 5: Visual Servoing Errors (ex, ey) & QR Decode Timeline
    # ------------------------------------------------------------------
    ax = axes[1, 1]
    ax.set_title("5. Image-Plane PID Errors (ex, ey) & QR Reads", fontweight="bold")
    vis_idx = det_flag > 0
    if np.any(vis_idx):
        ax.plot(t[vis_idx], ex[vis_idx], "o-", ms=2.5, lw=1.4, color="#5EC2FF", label="ex (horiz norm)")
        ax.plot(t[vis_idx], ey[vis_idx], "o-", ms=2.5, lw=1.4, color="#FF9F1C", label="ey (vert norm)")
    ax.axhspan(-0.5, 0.5, color="#39D98A", alpha=0.08, label="AV Horiz Band (±0.5)")
    if np.any(gt_av > 0):
        ax.scatter(t[gt_av > 0], np.full(int(np.sum(gt_av > 0)), -0.88), s=16, color="#39D98A", marker="s", label="GT Fully in AV")
    if np.any(dec_flag > 0):
        ax.scatter(t[dec_flag > 0], np.full(int(np.sum(dec_flag > 0)), 0.88), s=26, color="#FFD60A", marker="^", label="Pixel QR Decoded")
    ax.set_xlabel("Sim Time (s)")
    ax.set_ylabel("Normalized Error [-1..+1]")
    ax.set_ylim(-1.05, 1.05)
    ax.grid(True)
    ax.legend(loc="lower right", fontsize=7.2, framealpha=0.8)

    # ------------------------------------------------------------------
    # Panel 6: Official TEKNOFEST 2026 §6.2 Scorecard & Fidelity Boundaries
    # ------------------------------------------------------------------
    ax = axes[1, 2]
    ax.axis("off")
    ax.set_title("6. TEKNOFEST 2026 §6.2 Judge Audit & Boundaries", fontweight="bold")

    pkt_txt = "None submitted"
    if summary.get("packets"):
        p0 = summary["packets"][0]
        pkt_txt = (
            f"qrMetni='{p0.get('qrMetni')}' (CRC {p0.get('qr_checksum')})\n"
            f"  Delay={p0.get('packet_delay_ms', 0):.0f}ms | 2s Win AV={p0.get('window_frames_gt_full_av')}, Dec={p0.get('window_frames_decoded_match')}\n"
            f"  Verdict: {p0.get('judge_reason')}"
        )

    lines_txt = [
        f"Scenario       : {summary.get('scenario')}",
        f"45° 3m Walls   : {'ENABLED (2026 Sartname)' if walls_on else 'DISABLED (Open Runway)'}",
        f"Wind / Seed    : {summary.get('wind_east_mps', 0):.1f} m/s E  |  seed={summary.get('seed')}",
        f"Final FSM      : {summary.get('fsm_final_state')}",
        "--------------------------------------------------",
        f"Dive Start Alt : {summary.get('dive_start_alt_m', 0):.2f} m  (Rule >= 100.0 m)",
        f"Min Alt AGL    : {j.get('min_alt_agl_m', 0):.2f} m  (Floor 20.0 m, Breach {j.get('floor_breach_sec', 0):.2f}s)",
        f"Max Dive Pitch : {j.get('max_dive_pitch_deg', 0):.1f}°  |  Max Speed: {j.get('max_dive_speed_mps', 0):.1f} m/s",
        f"Peak Load Nz   : {j.get('max_nz_g', 0):.2f} g  (KTR 4.2.4: {j.get('ktr_424_theoretical_n_r80', 0):.2f}g, Lim 2.80g)",
        f"QR Reads / Txt : {summary.get('total_successful_reads', 0)} frames  |  {summary.get('confirmed_qr_text') or 'NONE'}",
        f"HSS Violation  : {j.get('hss_violation_sec', 0):.2f} s  ({j.get('hss_penalty_pts', 0):+.0f} pts)",
        f"JUDGE SCORE    : {j.get('total_score', 0):+.1f} pts  ({'VALID KAMIKAZE' if j.get('valid_kamikaze') else 'NO AWARD'})",
        "--------------------------------------------------",
        f"Packet: {pkt_txt}",
        "--------------------------------------------------",
        "FIDELITY BOUNDARIES (Anti-Faking Notice):",
        "• JSBSim talon1400.xml aero/inertia tagged [ASSUMPTION].",
        "• Sim QR decode range does NOT prove physical lens MTF.",
        "• GT QR corners used ONLY for judge audit, never detector.",
    ]
    ax.text(
        0.02, 0.96, "\n".join(lines_txt),
        transform=ax.transAxes,
        va="top", ha="left",
        family="monospace",
        fontsize=7.6,
        color="#E6EEF8",
        bbox=dict(boxstyle="round,pad=0.55", facecolor="#101823", edgecolor="#314259", lw=1.2),
    )

    out_png = out_png or os.path.join(session_dir, "ktr_8_3_kamikaze_report.png")
    fig.savefig(out_png, dpi=150)
    plt.close(fig)
    return out_png


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate KTR §8.3.4 Kamikaze 6-panel chart")
    parser.add_argument("--session", default="", help="Session directory path")
    parser.add_argument("--latest", action="store_true", help="Analyze latest Kamikaze session")
    parser.add_argument("--out", default="", help="Output PNG path")
    args = parser.parse_args()

    sdir = args.session if args.session else find_latest_session()
    out = generate_kamikaze_chart(sdir, args.out or None)
    print(f"[KTR 8.3.4] Saved Kamikaze chart -> {out}")


if __name__ == "__main__":
    main()
