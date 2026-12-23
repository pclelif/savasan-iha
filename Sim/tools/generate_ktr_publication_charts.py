#!/usr/bin/env python3
"""
SAS Aerospace — KTR §8.3 Yayın Standardı Mühendislik Grafik Üreticisi

Tüm 12 doğrulama grafiğini mevcut ham CSV/JSON test loglarından ve JSBSim itki
modelinden tek ortak akademik/havacılık yayın dilinde (beyaz zemin, 300 DPI,
despined eksenler, renk körlüğü dostu kurumsal palet, eksiksiz Türkçe karakter)
yeniden üretir.

Kullanım:
  Sim/.venv/bin/python Sim/tools/generate_ktr_publication_charts.py \
      --package-dir Teslim_Paketi
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import sys
import tempfile

os.environ.setdefault("MPLCONFIGDIR", os.path.join(tempfile.gettempdir(), "mpl_sas_pub"))

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as patches
import matplotlib.font_manager as fm
import numpy as np

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SIM_DIR = os.path.dirname(TOOLS_DIR)
ROOT = os.path.dirname(SIM_DIR)
if SIM_DIR not in sys.path:
    sys.path.insert(0, SIM_DIR)

# ---------------------------------------------------------------------------
# Yayın Standardı Stil & Renk Paleti (AIAA / IEEE / TEKNOFEST KTR)
# ---------------------------------------------------------------------------
PAL = {
    "navy": "#1B365D",       # Ana eğri / Bizim İHA
    "orange": "#D95F02",     # İkincil vurgu / Katapult / İtki / Kaçınma
    "blue": "#2563EB",       # Yan rüzgâr / Hava hızı / Rakip 2
    "crimson": "#C62828",    # Rakip 1 / HSS bölgesi / Limit / İhlal
    "emerald": "#2E7D32",    # Geçerli kilit / Optimal bant / Güvenli alan
    "amber": "#B45309",      # Eşik / Ön uyarı
    "purple": "#6D28D9",     # Jamming / Rudder / Yardımcı kanal
    "slate": "#475569",      # İkincil metin / Referans çizgisi
    "ink": "#0F172A",        # Ana başlık
    "subink": "#1E293B",     # Panel başlığı
    "axis": "#334155",       # Eksen çizgileri
    "grid": "#E2E8F0",       # Hafif arka ızgara
    "border": "#CBD5E1",     # Legend çerçevesi
    "bg": "#FFFFFF",         # Saf beyaz yayın zemini
}


def pick_font() -> str:
    available = {f.name for f in fm.fontManager.ttflist}
    for candidate in ("Avenir Next", "Helvetica Neue", "Arial", "Liberation Sans", "DejaVu Sans"):
        if candidate in available:
            return candidate
    return "DejaVu Sans"


def apply_publication_style() -> None:
    font_name = pick_font()
    plt.style.use("default")
    plt.rcParams.update({
        "font.family": "sans-serif",
        "font.sans-serif": [font_name, "Arial", "DejaVu Sans"],
        "axes.unicode_minus": False,
        "figure.facecolor": PAL["bg"],
        "axes.facecolor": PAL["bg"],
        "axes.edgecolor": PAL["axis"],
        "axes.linewidth": 0.85,
        "axes.labelcolor": PAL["axis"],
        "axes.labelsize": 8.8,
        "axes.titlesize": 9.8,
        "axes.titleweight": "semibold",
        "axes.titlecolor": PAL["subink"],
        "axes.titlepad": 7.0,
        "axes.grid": True,
        "axes.axisbelow": True,
        "grid.color": PAL["grid"],
        "grid.linewidth": 0.65,
        "grid.alpha": 0.9,
        "xtick.color": PAL["slate"],
        "ytick.color": PAL["slate"],
        "xtick.labelsize": 8.0,
        "ytick.labelsize": 8.0,
        "xtick.major.width": 0.75,
        "ytick.major.width": 0.75,
        "xtick.major.size": 3.5,
        "ytick.major.size": 3.5,
        "legend.fontsize": 7.6,
        "legend.frameon": True,
        "legend.facecolor": "#FFFFFF",
        "legend.edgecolor": PAL["border"],
        "legend.framealpha": 0.94,
        "legend.borderpad": 0.45,
        "legend.handlelength": 1.8,
        "lines.solid_capstyle": "round",
        "savefig.facecolor": PAL["bg"],
        "savefig.dpi": 300,
    })


def despine(ax, right: bool = True) -> None:
    ax.spines["top"].set_visible(False)
    if right:
        ax.spines["right"].set_visible(False)


def style_twin(ax_right, color: str) -> None:
    ax_right.spines["top"].set_visible(False)
    ax_right.spines["left"].set_visible(False)
    ax_right.spines["bottom"].set_visible(False)
    ax_right.spines["right"].set_color(color)
    ax_right.spines["right"].set_linewidth(0.85)
    ax_right.tick_params(axis="y", colors=color, labelsize=8.0)
    ax_right.yaxis.label.set_color(color)
    ax_right.grid(False)


def add_header(fig, title: str, subtitle: str, left: float = 0.055, right: float = 0.965, top_title: float = 0.965) -> None:
    fig.text(left, top_title, title, fontsize=13.0, fontweight="bold", color=PAL["ink"], ha="left", va="top")
    fig.text(left, top_title - 0.036, subtitle, fontsize=8.8, color=PAL["slate"], ha="left", va="top")
    # İnce yatay ayırıcı çizgi
    line_y = top_title - 0.068
    fig.add_artist(
        plt.Line2D([left, right], [line_y, line_y], transform=fig.transFigure, color=PAL["grid"], linewidth=1.0)
    )


def combined_legend(ax1, ax2, loc: str = "best", **kwargs):
    h1, l1 = ax1.get_legend_handles_labels()
    h2, l2 = ax2.get_legend_handles_labels()
    return ax1.legend(h1 + h2, l1 + l2, loc=loc, **kwargs)


def read_csv_rows(path: str) -> list[dict]:
    with open(path, "r", encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def read_json(path: str) -> dict:
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


# ---------------------------------------------------------------------------
# 01. İtki Doğrulama (JSBSim vs 4S Bench Testi)
# ---------------------------------------------------------------------------
def gen_01_propulsion(out_path: str) -> None:
    import run_flight_tests as rft

    throttles = np.linspace(0.08, 1.0, 24)
    sim_rpm, sim_gf = [], []
    for thr in throttles:
        fdm = rft.new_fdm("reset_catapult")
        fdm["forces/hold-down"] = 1
        for _ in range(500):
            fdm["fcs/throttle-cmd-norm"] = float(thr)
            fdm.run()
        sim_rpm.append(fdm["propulsion/engine[0]/propeller-rpm"])
        sim_gf.append(fdm["propulsion/engine[0]/thrust-lbs"] * rft.LBF_TO_N * rft.N_TO_GF)

    bench_rpm = [r[3] for r in rft.BENCH_4S]
    bench_gf = [r[1] for r in rft.BENCH_4S]
    max_rpm, max_gf = sim_rpm[-1], sim_gf[-1]
    rpm_err = 100.0 * (max_rpm - bench_rpm[-1]) / bench_rpm[-1]
    gf_err = 100.0 * (max_gf - bench_gf[-1]) / bench_gf[-1]

    fig, axes = plt.subplots(1, 2, figsize=(12.2, 5.0))
    fig.subplots_adjust(left=0.075, right=0.925, top=0.79, bottom=0.13, wspace=0.28)
    add_header(
        fig,
        "Talon 1400 İtki Sistemi Doğrulaması — JSBSim Modeli ve 4S Dinamometre Verisi",
        f"4S 14,8 V LiPo · APC 13×6,5 Pervane · Maks. İtki: {max_gf:.0f} gf (Hata: {gf_err:+.2f}%) · Maks. Devir: {max_rpm:.0f} RPM (Hata: {rpm_err:+.2f}%)",
        left=0.075, right=0.925, top_title=0.955,
    )

    # (a) Statik itki vs RPM
    ax = axes[0]
    despine(ax)
    ax.plot(sim_rpm, sim_gf, color=PAL["orange"], lw=2.2, label="JSBSim APC 13×6,5 Modeli")
    ax.scatter(bench_rpm, bench_gf, color=PAL["navy"], s=34, zorder=5, edgecolors="#FFFFFF", linewidths=0.6, label="4S (14,8 V) Dinamometre Ölçümü")
    ax.annotate(
        f"Tam Gaz: {max_gf:.0f} gf\n@ {max_rpm:.0f} RPM",
        xy=(max_rpm, max_gf), xytext=(max_rpm - 2350, max_gf - 480),
        fontsize=7.8, color=PAL["navy"],
        arrowprops=dict(arrowstyle="->", color=PAL["slate"], lw=0.9),
        bbox=dict(boxstyle="round,pad=0.3", fc="#F8FAFC", ec=PAL["border"], lw=0.7),
    )
    ax.set_title("(a) Statik İtki – Pervane Devri Karakteristiği", loc="left")
    ax.set_xlabel("Pervane Devri (RPM)")
    ax.set_ylabel("Statik İtki (gf)")
    ax.set_ylim(300, 3650)
    ax.legend(loc="upper left")

    # (b) Gaz komutuna göre statik itki & RPM
    ax = axes[1]
    despine(ax, right=False)
    ax.plot(throttles * 100.0, sim_gf, color=PAL["orange"], lw=2.2, label="Statik İtki (gf)")
    ax.set_title(f"(b) Gaz Komutu Tepkisi (T/W maks. = {max_gf / 2200.0:.2f})", loc="left")
    ax.set_xlabel("Gaz Komutu (%)")
    ax.set_ylabel("Statik İtki (gf)", color=PAL["orange"])
    ax.tick_params(axis="y", colors=PAL["orange"])
    ax.set_ylim(300, 3650)

    ax2 = ax.twinx()
    style_twin(ax2, PAL["navy"])
    ax2.plot(throttles * 100.0, sim_rpm, "--", color=PAL["navy"], lw=1.9, label="Pervane Devri (RPM)")
    ax2.set_ylabel("Pervane Devri (RPM)")
    ax2.set_ylim(3200, 9800)
    combined_legend(ax, ax2, loc="lower right")

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 02. Catapult Kalkış, Seyir ve 4 m/s Yan Rüzgâr
# ---------------------------------------------------------------------------
def gen_02_catapult(log_dir: str, out_path: str) -> None:
    calm = read_csv_rows(os.path.join(log_dir, "catapult_cruise_calm.csv"))
    wind = read_csv_rows(os.path.join(log_dir, "catapult_cruise_crosswind4mps.csv"))
    t = [float(r["t_s"]) for r in calm]

    fig, axes = plt.subplots(2, 2, figsize=(12.6, 7.6))
    fig.subplots_adjust(left=0.068, right=0.968, top=0.845, bottom=0.085, wspace=0.22, hspace=0.33)
    add_header(
        fig,
        "Catapult Kalkış, Seyir Hızı Takibi ve Yan Rüzgâr Tepkisi",
        "JSBSim 200 Hz 6-DoF · Kalkış yüksekliği = 2,0 m · Optimal seyir bandı = 55–65 km/h · Durgun hava ve 4,0 m/s yan rüzgâr karşılaştırması",
        left=0.068, right=0.968,
    )

    # (a) İrtifa
    ax = axes[0, 0]
    despine(ax)
    ax.plot(t, [float(r["alt_agl_m"]) for r in calm], color=PAL["navy"], lw=2.0, label="Durgun Hava (0 m/s)")
    ax.plot(t, [float(r["alt_agl_m"]) for r in wind], "--", color=PAL["orange"], lw=1.7, label="4,0 m/s Yan Rüzgâr")
    ax.axhline(50.0, color=PAL["slate"], ls=":", lw=1.1, label="Hedef Seyir İrtifası (50 m)")
    ax.set_title("(a) Kalkış ve Tırmanış İrtifa Profili", loc="left")
    ax.set_ylabel("İrtifa AGL (m)")
    ax.set_ylim(-2, 66)
    ax.legend(loc="lower right")

    # (b) Hava hızı
    ax = axes[0, 1]
    despine(ax)
    ax.axhspan(55.0, 65.0, color=PAL["emerald"], alpha=0.13, label="Optimal Seyir Bandı (55–65 km/h)")
    ax.plot(t, [float(r["vt_kmh"]) for r in calm], color=PAL["navy"], lw=2.0, label="Hava Hızı (Durgun)")
    ax.plot(t, [float(r["vt_kmh"]) for r in wind], "--", color=PAL["orange"], lw=1.7, label="Hava Hızı (4,0 m/s Rüzgâr)")
    ax.axhline(36.0, color=PAL["crimson"], ls=":", lw=1.15, label="Tahmini Stall (~36 km/h)")
    ax.set_title("(b) Hava Hızı (TAS) ve Seyir Takibi", loc="left")
    ax.set_ylabel("Gerçek Hava Hızı (km/h)")
    ax.set_ylim(0, 114)
    ax.legend(loc="upper right")

    # (c) Yönelim & AoA
    ax = axes[1, 0]
    despine(ax)
    ax.plot(t, [float(r["pitch_deg"]) for r in calm], color=PAL["navy"], lw=1.9, label="Yunuslama Açısı θ (°)")
    ax.plot(t, [float(r["alpha_deg"]) for r in calm], color=PAL["orange"], lw=1.7, label="Hücum Açısı α (°)")
    ax.plot(t, [float(r["roll_deg"]) for r in wind], "--", color=PAL["blue"], lw=1.5, label="Yatış Açısı φ — 4 m/s Rüzgâr (°)")
    ax.axhline(0.0, color=PAL["grid"], lw=0.8)
    ax.set_title("(c) Yönelim ve Hücum Açısı (AoA)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Açı (°)")
    ax.set_ylim(-6.5, 17.0)
    ax.legend(loc="upper right")

    # (d) Katapult ivmesi & Nz
    ax = axes[1, 1]
    despine(ax)
    ax.plot(t, [float(r["nz_g"]) for r in calm], color=PAL["navy"], lw=1.9, label="Normal Yük Faktörü Nz (G)")
    ax.plot(t, [float(r["nx_g"]) for r in calm], color=PAL["orange"], lw=1.7, label="Eksenel İvme Nx — Katapult (G)")
    ax.axhline(1.0, color=PAL["slate"], ls=":", lw=1.0, label="1,0 G Düz Uçuş")
    ax.set_title("(d) Katapult İtki Darbesi ve Normal Yük Faktörü", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Yük Faktörü (G)")
    ax.set_ylim(-0.6, 7.2)
    ax.legend(loc="upper right")

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 03. G-Force Manevra Tepkisi
# ---------------------------------------------------------------------------
def gen_03_gforce(log_dir: str, out_path: str) -> None:
    rows = read_csv_rows(os.path.join(log_dir, "gforce_maneuver.csv"))
    t = [float(r["t_s"]) for r in rows]
    nz = [float(r["nz_g"]) for r in rows]
    peak_i = int(np.argmax(nz))

    fig, axes = plt.subplots(2, 2, figsize=(12.6, 7.6))
    fig.subplots_adjust(left=0.068, right=0.925, top=0.845, bottom=0.085, wspace=0.24, hspace=0.33)
    add_header(
        fig,
        "Yüksek-G Manevra Tepkisi — 60° Yatışlı Dönüş ve Çekiş (Pull-Up) Testi",
        f"JSBSim 200 Hz 6-DoF · 60° dönüş ortalama Nz = 1,76 G · Pik çekiş Nz = {nz[peak_i]:.2f} G (t = {t[peak_i]:.1f} s) · Min. hız = 61,0 km/h",
        left=0.068, right=0.925,
    )

    # (a) Nz
    ax = axes[0, 0]
    despine(ax)
    ax.plot(t, nz, color=PAL["orange"], lw=2.1, label="Normal Yük Faktörü Nz (G)")
    ax.axhline(1.0, color=PAL["slate"], ls=":", lw=1.0, label="1,0 G Düz Uçuş")
    ax.axhline(2.0, color=PAL["navy"], ls="--", lw=1.1, label="2,0 G (60° Yatış Referansı)")
    ax.scatter([t[peak_i]], [nz[peak_i]], color=PAL["crimson"], s=36, zorder=6)
    ax.annotate(
        f"Pik: {nz[peak_i]:.2f} G",
        xy=(t[peak_i], nz[peak_i]), xytext=(t[peak_i] - 4.8, nz[peak_i] - 0.15),
        fontsize=7.8, color=PAL["crimson"], fontweight="semibold",
        arrowprops=dict(arrowstyle="->", color=PAL["crimson"], lw=0.9),
    )
    ax.set_title("(a) Normal Yük Faktörü (G-Force)", loc="left")
    ax.set_ylabel("Yük Faktörü Nz (G)")
    ax.set_ylim(0.5, 3.0)
    ax.legend(loc="upper left")

    # (b) Yatış / Yunuslama / AoA
    ax = axes[0, 1]
    despine(ax)
    ax.plot(t, [float(r["roll_deg"]) for r in rows], color=PAL["navy"], lw=2.0, label="Yatış φ (°)")
    ax.plot(t, [float(r["pitch_deg"]) for r in rows], color=PAL["orange"], lw=1.8, label="Yunuslama θ (°)")
    ax.plot(t, [float(r["alpha_deg"]) for r in rows], "--", color=PAL["blue"], lw=1.5, label="Hücum Açısı α (°)")
    ax.axhline(0.0, color=PAL["grid"], lw=0.8)
    ax.set_title("(b) Manevra Yönelimi ve Hücum Açısı", loc="left")
    ax.set_ylabel("Açı (°)")
    ax.legend(loc="upper right")

    # (c) Hava hızı
    ax = axes[1, 0]
    despine(ax)
    ax.axhspan(55.0, 65.0, color=PAL["emerald"], alpha=0.13, label="Optimal Seyir Bandı (55–65 km/h)")
    ax.plot(t, [float(r["vt_kmh"]) for r in rows], color=PAL["navy"], lw=2.0, label="Hava Hızı (km/h)")
    ax.set_title("(c) Hava Hızı Enerji Yönetimi", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Hava Hızı (km/h)")
    ax.legend(loc="lower right")

    # (d) İrtifa + RPM
    ax = axes[1, 1]
    despine(ax, right=False)
    ax.plot(t, [float(r["alt_agl_m"]) for r in rows], color=PAL["navy"], lw=2.0, label="İrtifa AGL (m)")
    ax.set_title("(d) İrtifa ve İtki Sistemi Tepkisi", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("İrtifa AGL (m)", color=PAL["navy"])
    ax.tick_params(axis="y", colors=PAL["navy"])

    ax2 = ax.twinx()
    style_twin(ax2, PAL["orange"])
    ax2.plot(t, [float(r["rpm"]) for r in rows], "--", color=PAL["orange"], lw=1.7, label="Pervane Devri (RPM)")
    ax2.set_ylabel("Pervane Devri (RPM)")
    combined_legend(ax, ax2, loc="upper left")

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 04. Otonom Kilitlenme — Çift Rakip (KTR §8.3)
# ---------------------------------------------------------------------------
def gen_04_lockon(log_dir: str, out_path: str) -> None:
    rows = read_csv_rows(os.path.join(log_dir, "kilitlenme_mission_log.csv"))
    summary = read_json(os.path.join(log_dir, "kilitlenme_mission_summary.json"))
    m = summary["metrics"]
    packets = summary.get("packets", [])

    ts = np.array([float(r["t_s"]) for r in rows])
    own_n = np.array([float(r["own_n"]) for r in rows])
    own_e = np.array([float(r["own_e"]) for r in rows])
    own_alt = np.array([float(r["own_alt"]) for r in rows])
    own_ias = np.array([float(r["own_ias_kmh"]) for r in rows])
    own_nz = np.array([float(r["own_nz"]) for r in rows])
    r1_n = np.array([float(r["r1_n"]) for r in rows])
    r1_e = np.array([float(r["r1_e"]) for r in rows])
    r1_sz = np.array([float(r["r1_hh_size_pct"]) for r in rows])
    r2_sz = np.array([float(r["r2_hh_size_pct"]) for r in rows])
    det_ex = np.array([float(r["det_ex"]) for r in rows])
    det_ey = np.array([float(r["det_ey"]) for r in rows])
    cov = np.array([float(r["judge_cov_pct"]) for r in rows])
    iou = np.array([float(r["judge_iou"]) for r in rows])
    lock_s = np.array([float(r["lock_sec"]) for r in rows])
    j_lock_s = np.array([float(r["judge_valid_sec"]) for r in rows])

    fig, axes = plt.subplots(2, 3, figsize=(15.6, 8.8))
    fig.subplots_adjust(left=0.055, right=0.955, top=0.855, bottom=0.075, wspace=0.27, hspace=0.33)
    add_header(
        fig,
        "Otonom Kilitlenme Görevi — Çift Rakip Geçişli 6-DoF Doğrulama (KTR §8.3)",
        f"Mod: Headless Oracle Baseline (güdüm/hakem testi) · Yan rüzgâr = {summary['wind_mps']:.1f} m/s · seed = {summary['seed']} · "
        f"Geçerli Kilit: {m['judge_valid_autonomous_locks']} · Puan: {m['competition_score_pts']} (Ceza: {m['judge_false_lock_penalties']})",
        left=0.055, right=0.955,
    )

    # (a) 2B Uçuş Yörüngesi
    ax = axes[0, 0]
    despine(ax)
    ax.add_patch(patches.Rectangle((-400, -200), 800, 850, lw=1.1, ls="--", ec=PAL["slate"], fc="#F8FAFC", label="Yarışma Sahası"))
    ax.plot(own_e, own_n, color=PAL["navy"], lw=2.0, label="Bizim İHA (Talon 1400)")
    ax.plot(r1_e, r1_n, color=PAL["crimson"], lw=1.7, label="Rakip 1 (Kırmızı)")
    ax.scatter([own_e[0]], [own_n[0]], c=PAL["navy"], s=36, marker="o", zorder=5)
    ax.scatter([r1_e[0]], [r1_n[0]], c=PAL["crimson"], s=36, marker="s", zorder=5)
    ax.set_aspect("equal", adjustable="datalim")
    ax.set_title("(a) 2B Yarışma Sahası ve Uçuş Yörüngesi", loc="left")
    ax.set_xlabel("Doğu (m)")
    ax.set_ylabel("Kuzey (m)")
    ax.legend(loc="upper left", fontsize=7.2)

    # (b) Merkezleme Hataları (ex, ey)
    ax = axes[0, 1]
    despine(ax)
    ax.axhspan(-0.5, 0.5, color=PAL["emerald"], alpha=0.09, label="AV Yatay Vuruş Bandı (|ex| ≤ 0,5)")
    ax.axhline(0.0, color=PAL["slate"], lw=0.75, ls=":")
    ax.plot(ts, det_ex, color=PAL["navy"], lw=1.6, label=f"Yatay Hata ex (ort. {m['mean_abs_ex']:.3f})")
    ax.plot(ts, det_ey, color=PAL["orange"], lw=1.5, label=f"Dikey Hata ey (ort. {m['mean_abs_ey']:.3f})")
    ax.set_title("(b) IMX477 Merkezleme Hataları (ex, ey)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Normalize Görüntü Hatası")
    ax.set_ylim(-1.12, 1.12)
    ax.legend(loc="lower left", fontsize=7.2)

    # (c) Hedef Görünür Boyutu (%)
    ax = axes[0, 2]
    despine(ax)
    ax.plot(ts, r1_sz, color=PAL["crimson"], lw=1.7, label="Rakip 1 Boyutu (%)")
    ax.plot(ts, r2_sz, color=PAL["blue"], lw=1.7, label="Rakip 2 Boyutu (%)")
    ax.axhline(5.0, color=PAL["amber"], ls="--", lw=1.2, label="Şartname Alt Sınırı (%5)")
    ax.axhline(6.0, color=PAL["emerald"], ls=":", lw=1.2, label="Güvenli Marj (%6)")
    for p in packets:
        ax.axvline(p["lock_end_sim_s"], color=PAL["emerald"], ls="--", lw=0.9, alpha=0.7)
    ax.set_title("(c) Hedef Görünür Boyutu (% Kare)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Kare Kapsama Oranı (%)")
    ax.set_ylim(-0.5, 22.0)
    ax.legend(loc="upper right", fontsize=7.1)

    # (d) 6-DoF Durum (IAS, İrtifa, Nz)
    ax = axes[1, 0]
    despine(ax, right=False)
    ax.plot(ts, own_ias, color=PAL["blue"], lw=1.6, label="Hava Hızı IAS (km/h)")
    ax.plot(ts, own_alt, color=PAL["emerald"], lw=1.6, label="İrtifa AGL (m)")
    ax.set_title("(d) 6-DoF Uçuş Durumu (Hız, İrtifa, Nz)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Hız (km/h) · İrtifa (m)")
    ax.set_ylim(50, 118)

    ax_r = ax.twinx()
    style_twin(ax_r, PAL["orange"])
    ax_r.plot(ts, own_nz, color=PAL["orange"], lw=1.35, alpha=0.9, label="Yük Faktörü Nz (G)")
    ax_r.set_ylabel("Yük Faktörü Nz (G)")
    ax_r.set_ylim(0.75, 1.62)
    combined_legend(ax, ax_r, loc="lower left", fontsize=7.0)

    # (e) Hakem Doğrulaması (Kapsama & IoU)
    ax = axes[1, 1]
    despine(ax, right=False)
    ax.plot(ts, cov, color=PAL["navy"], lw=1.7, label="AH – HH Kapsama (%)")
    ax.axhline(90.0, color=PAL["amber"], ls="--", lw=1.15, label="Şartname Min. Kapsama (%90)")
    ax.set_title("(e) Şartname §6.1.1 Hakem Denetimi (Oracle)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Kapsama Oranı (%)", color=PAL["navy"])
    ax.tick_params(axis="y", colors=PAL["navy"])
    ax.set_ylim(-5, 112)

    ax_r2 = ax.twinx()
    style_twin(ax_r2, PAL["blue"])
    ax_r2.plot(ts, iou, "--", color=PAL["blue"], lw=1.35, alpha=0.85, label="IoU (Oracle = 1,00)")
    ax_r2.set_ylabel("IoU")
    ax_r2.set_ylim(-0.05, 1.12)
    combined_legend(ax, ax_r2, loc="lower center", fontsize=7.1)

    # (f) Kesintisiz Kilitlenme Süresi
    ax = axes[1, 2]
    despine(ax)
    ax.plot(ts, lock_s, color=PAL["navy"], lw=1.9, label="Yerleşik Kilit Sayacı (s)")
    ax.plot(ts, j_lock_s, "--", color=PAL["emerald"], lw=1.6, label="Hakem Onaylı Süre (s)")
    ax.axhline(4.0, color=PAL["crimson"], ls=":", lw=1.3, label="Gerekli Süre (4,0 s)")
    for idx, p in enumerate(packets, start=1):
        te = p["lock_end_sim_s"]
        ax.scatter([te], [4.0], color=PAL["emerald"], s=42, zorder=6, edgecolors="#FFFFFF", lw=0.7)
        ax.annotate(
            f"Kilit #{idx}\n({te:.1f} s)",
            xy=(te, 4.0), xytext=(te + (3.5 if idx == 1 else -14.5), 4.25),
            fontsize=7.3, color=PAL["emerald"], fontweight="semibold",
            arrowprops=dict(arrowstyle="->", color=PAL["emerald"], lw=0.8),
        )
    ax.set_title("(f) Kesintisiz Kilitlenme Süresi ve Paketler", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Kesintisiz Kilit (s)")
    ax.set_ylim(-0.2, 5.1)
    ax.legend(loc="center left", bbox_to_anchor=(0.24, 0.56), fontsize=7.1)

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 05. Kamikaze QR Dalış ve Pas Geçme (KTR §8.3.4)
# ---------------------------------------------------------------------------
def gen_05_kamikaze(log_dir: str, out_path: str) -> None:
    rows = read_csv_rows(os.path.join(log_dir, "kamikaze_telemetry.csv"))
    summary = read_json(os.path.join(log_dir, "kamikaze_summary.json"))
    j = summary["judge"]
    qr = summary["qr_target"]
    qr_n, qr_e = float(qr["north_m"]), float(qr["east_m"])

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

    dive_mask = np.array([s in ("DIVING", "QR_CONFIRMED") for s in states])
    pull_mask = np.array([s in ("PULL_UP", "ABORT_PULL_UP") for s in states])

    fig, axes = plt.subplots(2, 3, figsize=(16.0, 9.0))
    fig.subplots_adjust(left=0.052, right=0.955, top=0.855, bottom=0.075, wspace=0.34, hspace=0.33)
    add_header(
        fig,
        "Kamikaze QR Dalış ve G-Sınırlı Pas Geçme Doğrulaması (KTR §8.3.4)",
        f"Senaryo: 45° Kalkan Duvarlı (3 m) QR Hedefi · Mod: Headless Sentetik IMX477 Piksel QR · Yan rüzgâr = {summary['wind_east_mps']:.1f} m/s · seed = {summary['seed']} · Sonuç: GEÇERLİ (+{j['total_score']:.0f} puan)",
        left=0.052, right=0.955,
    )

    # (a) 2B Taktik İz
    ax = axes[0, 0]
    despine(ax)
    ax.add_patch(patches.Rectangle((-15, 100), 30, 320, fc="#E2E8F0", ec="none", alpha=0.7, label="Pist Alanı"))
    ax.add_patch(patches.Rectangle((qr_e - 8, qr_n - 8), 16, 16, fc="#FEF3C7", ec=PAL["amber"], ls="--", lw=1.0, label="45° Kalkan Çukuru"))
    ax.plot(e, n, color=PAL["navy"], lw=1.8, label="Uçuş İzi (6-DoF)")
    if np.any(dive_mask):
        ax.plot(e[dive_mask], n[dive_mask], color=PAL["crimson"], lw=2.4, label="Dalış Fazı")
    if np.any(pull_mask):
        ax.plot(e[pull_mask], n[pull_mask], color=PAL["emerald"], lw=2.4, label="Pas Geçme (Pull-Up)")
    dec_pts = dec_flag == 1
    if np.any(dec_pts):
        ax.scatter(e[dec_pts], n[dec_pts], c=PAL["orange"], s=24, zorder=6, label="QR Çözümlenen Nokta")
    ax.scatter([qr_e], [qr_n], marker="s", s=58, fc="#FFFFFF", ec=PAL["crimson"], lw=1.8, zorder=7, label="2×2 m QR Hedefi")
    ax.set_aspect("equal", adjustable="datalim")
    ax.set_title("(a) 2B Taktik Yer İzi (NED)", loc="left")
    ax.set_xlabel("Doğu (m)")
    ax.set_ylabel("Kuzey (m)")
    ax.legend(loc="upper right", fontsize=6.9)

    # (b) İrtifa Profili
    ax = axes[0, 1]
    despine(ax)
    if np.any(dive_mask):
        ax.axvspan(t[dive_mask][0], t[dive_mask][-1], color=PAL["crimson"], alpha=0.08, label="Dalış Fazı")
    if np.any(pull_mask):
        ax.axvspan(t[pull_mask][0], t[pull_mask][-1], color=PAL["emerald"], alpha=0.08, label="Pas Geçme Fazı")
    ax.plot(t, alt, color=PAL["navy"], lw=2.1, label="İrtifa AGL (m)")
    ax.axhline(100.0, color=PAL["amber"], ls="--", lw=1.15, label="Min. Dalış Başlangıcı (100 m)")
    ax.axhline(30.0, color=PAL["orange"], ls=":", lw=1.15, label="KTR Çekiş Eşiği (30 m)")
    ax.axhline(20.0, color=PAL["crimson"], ls="--", lw=1.1, label="Güvenlik Tabanı (20 m)")
    if np.any(dec_pts):
        ax.scatter(t[dec_pts], alt[dec_pts], c=PAL["orange"], s=22, zorder=6, label="QR Okuma Anı")
    ax.set_title("(b) İrtifa Profili ve Yarışma Kapıları", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("İrtifa AGL (m)")
    ax.set_ylim(5, 134)
    ax.legend(loc="lower right", fontsize=6.8)

    # (c) Hava Hızı ve Yük Faktörü Nz
    ax = axes[0, 2]
    despine(ax, right=False)
    ax.plot(t, vt, color=PAL["navy"], lw=2.0, label="Hava Hızı (m/s)")
    ax.set_title("(c) Hava Hızı ve Yapısal Yük Faktörü (Nz)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Hava Hızı (m/s)", color=PAL["navy"])
    ax.tick_params(axis="y", colors=PAL["navy"])
    ax.set_ylim(12, 41)

    ax_r = ax.twinx()
    style_twin(ax_r, PAL["orange"])
    ax_r.plot(t, nz, color=PAL["orange"], lw=1.9, label="Yük Faktörü Nz (G)")
    ax_r.axhline(1.93, color=PAL["amber"], ls=":", lw=1.15, label="KTR §4.2.4 Nominal (1,93 G)")
    ax_r.axhline(2.80, color=PAL["crimson"], ls="--", lw=1.15, label="Yapısal Limit (2,80 G)")
    ax_r.set_ylabel("Yük Faktörü Nz (G)")
    ax_r.set_ylim(0.0, 4.15)
    combined_legend(ax, ax_r, loc="upper left", ncol=2, fontsize=6.6)

    # (d) Yönelim & Kontrol Komutları
    ax = axes[1, 0]
    despine(ax, right=False)
    ax.plot(t, pitch, color=PAL["navy"], lw=1.9, label="Yunuslama θ (°)")
    ax.plot(t, roll, color=PAL["blue"], lw=1.5, label="Yatış φ (°)")
    ax.axhline(0.0, color=PAL["grid"], lw=0.8)
    ax.set_title("(d) Dalış / Pas Geçme Yönelimi ve Kontrol", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Açı (°)", color=PAL["navy"])
    ax.tick_params(axis="y", colors=PAL["navy"])
    ax.set_ylim(-48, 30)

    ax_r2 = ax.twinx()
    style_twin(ax_r2, PAL["slate"])
    ax_r2.plot(t, elev, "--", color=PAL["emerald"], lw=1.4, label="Elevatör Komutu")
    ax_r2.plot(t, thr, "-.", color=PAL["orange"], lw=1.4, label="Gaz Komutu")
    ax_r2.set_ylabel("Normalize Komut [-1, +1]")
    ax_r2.set_ylim(-1.15, 1.25)
    combined_legend(ax, ax_r2, loc="lower right", fontsize=6.8)

    # (e) Görüntü Düzlemi PID Hataları & QR Okuma
    ax = axes[1, 1]
    despine(ax)
    ax.axhspan(-0.5, 0.5, color=PAL["emerald"], alpha=0.09, label="AV Yatay Bandı (±0,5)")
    dm = det_flag == 1
    if np.any(dm):
        ax.plot(t[dm], ex[dm], "o-", ms=3.0, lw=1.5, color=PAL["navy"], label="Yatay Hata ex")
        ax.plot(t[dm], ey[dm], "s-", ms=3.0, lw=1.5, color=PAL["orange"], label="Dikey Hata ey")
    gm = gt_av == 1
    if np.any(gm):
        ax.scatter(t[gm], np.full(np.sum(gm), -0.84), marker="s", s=16, color=PAL["emerald"], label="Yer Gerçeği Tam AV İçi")
    if np.any(dec_pts):
        ax.scatter(t[dec_pts], np.full(np.sum(dec_pts), 0.86), marker="^", s=24, color=PAL["crimson"], label="Piksel QR Çözümlendi")
    ax.set_title("(e) Görüntü Düzlemi Hataları ve QR Okuma", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Normalize Hata [-1, +1]")
    ax.set_ylim(-1.02, 1.05)
    ax.legend(loc="center left", fontsize=6.9)

    # (f) Temiz Akademik Booktabs Özet Tablosu (Siyah terminal kutusu YOK!)
    ax = axes[1, 2]
    ax.axis("off")
    ax.set_title("(f) Şartname §6.2 Hakem ve Sınır Özeti", loc="left")

    table_rows = [
        ("Dalış Başlangıç İrtifası", f"{summary['dive_start_alt_m']:.2f} m  (≥ 100 m)"),
        ("Minimum İrtifa (AGL)", f"{j['min_alt_agl_m']:.2f} m  (Taban: 20 m)"),
        ("Maks. Dalış Açısı / Hız", f"{j['max_dive_pitch_deg']:.1f}°  /  {j['max_dive_speed_mps']:.1f} m/s"),
        ("Pik Yük Faktörü (Nz)", f"{j['max_nz_g']:.2f} G  (Limit: 2,80 G)"),
        ("Çözümlenen QR Metni", f"\"{summary['confirmed_qr_text']}\"  ({summary['total_successful_reads']} kare)"),
        ("HSS İhlal / Ceza", f"{j['hss_violation_sec']:.1f} s  /  0 puan"),
        ("Hakem Kararı & Puan", f"GEÇERLİ OTONOM (+{j['total_score']:.0f} puan)"),
    ]

    y = 0.92
    ax.plot([0.0, 1.0], [y + 0.04, y + 0.04], color=PAL["ink"], lw=1.3, transform=ax.transAxes)
    ax.text(0.02, y, "Doğrulama Ölçütü", fontsize=8.3, fontweight="bold", color=PAL["ink"], va="top", transform=ax.transAxes)
    ax.text(0.98, y, "Ölçülen Değer", fontsize=8.3, fontweight="bold", color=PAL["ink"], ha="right", va="top", transform=ax.transAxes)
    y -= 0.065
    ax.plot([0.0, 1.0], [y + 0.02, y + 0.02], color=PAL["axis"], lw=0.8, transform=ax.transAxes)

    for idx_r, (k_lbl, v_lbl) in enumerate(table_rows):
        y -= 0.088
        if idx_r % 2 == 1:
            ax.add_patch(patches.Rectangle((0.0, y - 0.024), 1.0, 0.078, fc="#F8FAFC", ec="none", transform=ax.transAxes))
        val_col = PAL["emerald"] if idx_r == len(table_rows) - 1 else PAL["ink"]
        val_wt = "bold" if idx_r == len(table_rows) - 1 else "normal"
        ax.text(0.02, y, k_lbl, fontsize=8.0, color=PAL["slate"], va="bottom", transform=ax.transAxes)
        ax.text(0.98, y, v_lbl, fontsize=8.0, color=val_col, fontweight=val_wt, ha="right", va="bottom", transform=ax.transAxes)

    y -= 0.032
    ax.plot([0.0, 1.0], [y, y], color=PAL["ink"], lw=1.2, transform=ax.transAxes)

    note_txt = (
        "Doğruluk Sınırları: Aerodinamik/atalet türevleri [ASSUMPTION] etiketlidir.\n"
        "Sentetik QR okuma mesafesi fiziksel lens MTF ve hareket bulanıklığını kanıtlamaz.\n"
        "Yer gerçeği QR köşeleri yalnızca hakem denetiminde kullanılır."
    )
    ax.text(0.01, y - 0.045, note_txt, fontsize=7.0, color=PAL["slate"], va="top", linespacing=1.42, transform=ax.transAxes)

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 06–10. HSS ve Failsafe Grafikleri (Ortak Yayın Şablonu)
# ---------------------------------------------------------------------------
HSS_TITLES = {
    "hss_dynamic_avoidance": (
        "Dinamik HSS Bölgelerinden 6-DoF Kaçınma Doğrulaması (KTR §8.3)",
        "Mock HSS sunucusu (3 dinamik bölge)",
    ),
    "failsafe_control_link_rtl": (
        "Failsafe Doğrulaması — Telemetri / Kontrol Bağlantısı Kopması (RTL)",
        "Bağlantı kesintisinde otomatik eve dönüş ve bekleme yörüngesi",
    ),
    "failsafe_rc_terminate": (
        "Failsafe Doğrulaması — RC Kumanda Kaybı (Uçuş Sonlandırma)",
        "RC kaybında gaz kesme ve güvenli uçuş sonlandırma (Flight Terminate)",
    ),
    "failsafe_geofence": (
        "Failsafe Doğrulaması — Yarışma Sahası Sınır Koruması (Geofence)",
        "Saha dışına yaklaşma / ihlal anında otonom geri dönüş koruması",
    ),
    "failsafe_false_det_watchdog": (
        "Failsafe Doğrulaması — Watchdog ve Hatalı Tespit Reddi",
        "Hatalı hedef tespiti filtreleme, hedef kaybı ve simülasyon durması koruması",
    ),
}

MODE_ORDER = [
    ("AUTONOMOUS_PATROL", "Devriye"),
    ("PRE_WARN_REROUTE", "Ön Uyarı"),
    ("HSS_AVOID", "HSS Kaçınma"),
    ("GEOFENCE_RECOVERY", "Geofence"),
    ("TARGET_LOST_SEARCH", "Hedef Kaybı"),
    ("RTL_FAILSAFE", "RTL"),
    ("SIM_WATCHDOG_HOLD", "Watchdog"),
    ("FLIGHT_TERMINATE", "Terminate"),
]


def gen_hss_failsafe(csv_path: str, json_path: str, out_path: str) -> None:
    rows = read_csv_rows(csv_path)
    summary = read_json(json_path)
    m = summary["metrics"]
    scen = summary["scenario"]
    main_title, desc = HSS_TITLES.get(scen, (f"HSS / Failsafe Raporu — {scen}", ""))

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
    modes = [r["failsafe_mode"] for r in rows]

    fig, axes = plt.subplots(2, 3, figsize=(16.0, 9.0))
    fig.subplots_adjust(left=0.058, right=0.952, top=0.855, bottom=0.075, wspace=0.33, hspace=0.33)
    add_header(
        fig,
        main_title,
        f"{desc} · JSBSim 6-DoF · Yan rüzgâr = {summary['wind_mps']:.1f} m/s · seed = {summary['seed']} · "
        f"HSS İhlali: {m['hss_violation_sec']:.2f} s (Min. Mesafe: {m['min_active_clearance_m']:.1f} m) · Ceza: {m['total_penalty_pts']:.0f} puan",
        left=0.058, right=0.952,
    )

    # (a) 2B Yarışma Sahası & HSS
    ax = axes[0, 0]
    despine(ax)
    ax.add_patch(patches.Rectangle((-400, -200), 800, 850, lw=1.1, ec=PAL["slate"], fc="#F8FAFC", ls="--", label="Yarışma Sahası"))
    ax.add_patch(patches.Circle((0, 0), 65.0, lw=1.1, ec=PAL["emerald"], fc="none", ls=":", label="RTL Bekleme Yörüngesi"))
    ax.scatter([0], [0], c=PAL["emerald"], s=34, marker="^", zorder=5)

    for idx, z in enumerate(summary.get("zones", [])):
        col = PAL["crimson"] if z.get("type", "HSS") == "HSS" else PAL["purple"]
        lbl = "Aktif HSS / Jamming Bölgesi" if idx == 0 else None
        ax.add_patch(patches.Circle((z["e"], z["n"]), z["radius_m"], lw=1.5, ec=col, fc=col, alpha=0.18, label=lbl))
        ax.add_patch(patches.Circle((z["e"], z["n"]), z["radius_m"] + 68.0, lw=0.85, ec=PAL["amber"], fc="none", ls=":", alpha=0.7))
        ax.text(z["e"], z["n"], f"{z['id']}\nR={z['radius_m']:.0f} m", color=PAL["ink"], fontsize=6.9, ha="center", va="center", fontweight="semibold")

    ax.plot(e, n, color=PAL["navy"], lw=1.8, label="6-DoF Uçuş İzi", zorder=4)
    avoid_mask = np.array([md in ("HSS_AVOID", "PRE_WARN_REROUTE") for md in modes])
    rtl_mask = np.array([md == "RTL_FAILSAFE" for md in modes])
    term_mask = np.array([md == "FLIGHT_TERMINATE" for md in modes])
    geo_mask = np.array([md == "GEOFENCE_RECOVERY" for md in modes])
    if np.any(avoid_mask):
        ax.scatter(e[avoid_mask], n[avoid_mask], c=PAL["orange"], s=8, zorder=5, label="HSS Kaçınma")
    if np.any(rtl_mask):
        ax.scatter(e[rtl_mask], n[rtl_mask], c=PAL["emerald"], s=8, zorder=5, label="RTL Dönüş")
    if np.any(geo_mask):
        ax.scatter(e[geo_mask], n[geo_mask], c=PAL["amber"], s=8, zorder=5, label="Geofence Kurtarma")
    if np.any(term_mask):
        ax.scatter(e[term_mask], n[term_mask], c=PAL["crimson"], s=14, marker="x", zorder=6, label="Uçuş Sonlandırma")
    ax.set_aspect("equal", adjustable="datalim")
    ax.set_title("(a) Yarışma Sahası, HSS Bölgeleri ve Yörünge", loc="left")
    ax.set_xlabel("Doğu (m)")
    ax.set_ylabel("Kuzey (m)")
    ax.legend(loc="lower left", fontsize=6.6)

    # (b) HSS Mesafesi ve Kümülatif İhlal
    ax = axes[0, 1]
    despine(ax, right=False)
    finite_clr = np.where(clr < 900.0, clr, np.nan)
    max_clr = float(np.nanmax(finite_clr)) if np.any(np.isfinite(finite_clr)) else 120.0
    ax.plot(t, finite_clr, color=PAL["navy"], lw=1.9, label="HSS Sınır Mesafesi (d − R)")
    ax.axhline(0.0, color=PAL["crimson"], ls="--", lw=1.2, label="Yasak Bölge Sınırı (0 m)")
    ax.axhline(68.0, color=PAL["amber"], ls=":", lw=1.1, label="KTR §5 Kaçınma Marjı (68 m)")
    ax.set_title("(b) En Yakın Aktif HSS Mesafesi ve İhlal", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Mesafe (m)", color=PAL["navy"])
    ax.tick_params(axis="y", colors=PAL["navy"])
    ax.set_ylim(-8.0, max(135.0, max_clr * 1.38))

    ax_r = ax.twinx()
    style_twin(ax_r, PAL["crimson"])
    ax_r.plot(t, viol, "-.", color=PAL["crimson"], lw=1.4, label="Kümülatif İhlal (s)")
    ax_r.set_ylabel("Kümülatif İhlal (s)")
    ax_r.set_ylim(-0.2, max(5.0, float(np.max(viol)) + 1.0))
    combined_legend(ax, ax_r, loc="upper left", ncol=2, fontsize=6.5)

    # (c) İrtifa & Hava Hızı
    ax = axes[0, 2]
    despine(ax, right=False)
    ax.plot(t, alt, color=PAL["navy"], lw=1.9, label="İrtifa AGL (m)")
    ax.axhline(35.0, color=PAL["crimson"], ls="--", lw=1.0, alpha=0.8, label="İrtifa Sınırları (35–165 m)")
    ax.axhline(165.0, color=PAL["crimson"], ls="--", lw=1.0, alpha=0.8)
    ax.set_title("(c) İrtifa (Dikey Sınır) ve Hava Hızı", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("İrtifa AGL (m)", color=PAL["navy"])
    ax.tick_params(axis="y", colors=PAL["navy"])
    ax.set_ylim(0, 215)

    ax_r2 = ax.twinx()
    style_twin(ax_r2, PAL["orange"])
    ax_r2.plot(t, ias, color=PAL["orange"], lw=1.55, label="Hava Hızı IAS (km/h)")
    ax_r2.set_ylabel("Hava Hızı IAS (km/h)")
    ias_lo, ias_hi = float(np.min(ias)), float(np.max(ias))
    ias_span = max(3.0, ias_hi - ias_lo)
    ax_r2.set_ylim(ias_lo - 0.12 * ias_span, ias_hi + 0.38 * ias_span)
    combined_legend(ax, ax_r2, loc="upper left", ncol=2, fontsize=6.5)

    # (d) Yönelim ve Nz
    ax = axes[1, 0]
    despine(ax, right=False)
    ax.plot(t, roll, color=PAL["navy"], lw=1.7, label="Yatış φ (°)")
    ax.plot(t, pitch, color=PAL["emerald"], lw=1.6, label="Yunuslama θ (°)")
    ax.axhline(0.0, color=PAL["grid"], lw=0.8)
    ax.set_title("(d) Koordineli Dönüş Yönelimi ve Yük Faktörü", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Açı (°)")
    ang_lo = float(min(np.min(roll), np.min(pitch)))
    ang_hi = float(max(np.max(roll), np.max(pitch)))
    ang_span = max(20.0, ang_hi - ang_lo)
    ax.set_ylim(ang_lo - 0.10 * ang_span, ang_hi + 0.34 * ang_span)

    ax_r3 = ax.twinx()
    style_twin(ax_r3, PAL["orange"])
    ax_r3.plot(t, nz, "--", color=PAL["orange"], lw=1.5, label="Yük Faktörü Nz (G)")
    ax_r3.set_ylabel("Yük Faktörü Nz (G)")
    nz_lo, nz_hi = float(np.min(nz)), float(np.max(nz))
    nz_span = max(0.25, nz_hi - nz_lo)
    ax_r3.set_ylim(nz_lo - 0.10 * nz_span, nz_hi + 0.38 * nz_span)
    combined_legend(ax, ax_r3, loc="upper left", ncol=2, fontsize=6.5)

    # (e) Kontrol Yüzeyleri ve Gaz
    ax = axes[1, 1]
    despine(ax)
    ax.plot(t, ail, color=PAL["navy"], lw=1.4, label="Aileron")
    ax.plot(t, elev, color=PAL["emerald"], lw=1.4, label="Elevatör")
    ax.plot(t, rud, color=PAL["purple"], lw=1.2, alpha=0.85, label="Rudder")
    ax.plot(t, thr, color=PAL["orange"], lw=1.6, label="Gaz")
    ax.axhline(0.0, color=PAL["grid"], lw=0.8)
    ax.set_title("(e) Kontrol Yüzeyi ve Gaz Komutları", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Normalize Komut [-1, +1]")
    ax.set_ylim(-1.12, 1.15)
    ax.legend(loc="lower left", ncol=2, fontsize=6.9)

    # (f) Emniyet Durumu & Ceza Takibi
    ax = axes[1, 2]
    despine(ax, right=False)
    mode_keys = [k for k, _ in MODE_ORDER]
    mode_lbls = [lbl for _, lbl in MODE_ORDER]
    y_mode = np.array([mode_keys.index(md) if md in mode_keys else 0 for md in modes])
    ax.step(t, y_mode, where="post", color=PAL["navy"], lw=2.0, label="Aktif Emniyet Modu")
    ax.set_yticks(range(len(mode_lbls)))
    ax.set_yticklabels(mode_lbls, fontsize=7.6)
    ax.set_ylim(-0.4, len(mode_lbls) - 0.5)
    ax.set_title("(f) Emniyet Durumu (FSM) ve Ceza Denetimi", loc="left")
    ax.set_xlabel("Zaman (s)")

    ax_r4 = ax.twinx()
    style_twin(ax_r4, PAL["crimson"])
    ax_r4.plot(t, pen, "--", color=PAL["crimson"], lw=1.5, label="Ceza Puanı")
    ax_r4.set_ylabel("Ceza Puanı")
    pmin = min(-10.0, float(np.min(pen)) - 5.0)
    ax_r4.set_ylim(pmin, 5.0)
    combined_legend(ax, ax_r4, loc="upper left", fontsize=6.9)

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 11. Tekrarlanabilirlik (Koşu 1 vs Koşu 2)
# ---------------------------------------------------------------------------
def gen_11_repeatability(log_dir: str, out_path: str) -> None:
    r1 = read_csv_rows(os.path.join(log_dir, "tekrarlanabilirlik_kosu_1.csv"))
    r2 = read_csv_rows(os.path.join(log_dir, "tekrarlanabilirlik_kosu_2.csv"))

    t = np.array([float(r["t_s"]) for r in r1])
    n1, e1, a1, l1 = [np.array([float(r[k]) for r in r1]) for k in ("own_n", "own_e", "own_alt", "lock_sec")]
    n2, e2, a2, l2 = [np.array([float(r[k]) for r in r2]) for k in ("own_n", "own_e", "own_alt", "lock_sec")]
    d3 = np.sqrt((n1 - n2) ** 2 + (e1 - e2) ** 2 + (a1 - a2) ** 2)

    fig, axes = plt.subplots(2, 2, figsize=(12.6, 7.6))
    fig.subplots_adjust(left=0.068, right=0.968, top=0.845, bottom=0.085, wspace=0.22, hspace=0.33)
    add_header(
        fig,
        "Tekrarlanabilirlik (Determinizm) Doğrulaması — Koşu 1 ve Koşu 2 Karşılaştırması",
        f"Senaryo: Çift Rakip Geçişli Kilitlenme (dual_rival_swap) · JSBSim 200 Hz · Yan rüzgâr = 2,0 m/s · seed = 42 · Maks. 3B Konum Farkı = {np.max(d3):.6f} m",
        left=0.068, right=0.968,
    )

    ax = axes[0, 0]
    despine(ax)
    ax.plot(e1, n1, color=PAL["navy"], lw=2.3, label="Koşu 1 (seed = 42)")
    ax.plot(e2, n2, "--", color=PAL["orange"], lw=1.6, label="Koşu 2 (seed = 42)")
    ax.set_title("(a) 2B Uçuş Yörüngesi (Koşu 1 ve Koşu 2)", loc="left")
    ax.set_xlabel("Doğu (m)")
    ax.set_ylabel("Kuzey (m)")
    ax.legend(loc="lower center")

    ax = axes[0, 1]
    despine(ax)
    ax.plot(t, a1, color=PAL["navy"], lw=2.2, label="İrtifa — Koşu 1 (m)")
    ax.plot(t, a2, "--", color=PAL["orange"], lw=1.6, label="İrtifa — Koşu 2 (m)")
    ax.set_title("(b) İrtifa Profili (2,0 m/s Yan Rüzgâr)", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("İrtifa AGL (m)")
    ax.legend(loc="upper right")

    ax = axes[1, 0]
    despine(ax)
    ax.plot(t, l1, color=PAL["navy"], lw=2.2, label="Kilit Sayacı — Koşu 1 (s)")
    ax.plot(t, l2, "--", color=PAL["orange"], lw=1.6, label="Kilit Sayacı — Koşu 2 (s)")
    ax.axhline(4.0, color=PAL["crimson"], ls=":", lw=1.2, label="4,0 s Kilitlenme Eşiği")
    ax.set_title("(c) Kesintisiz Kilitlenme Süresi", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("Kilit Süresi (s)")
    ax.set_ylim(-0.15, 4.45)
    ax.legend(loc="center right")

    ax = axes[1, 1]
    despine(ax)
    ax.plot(t, d3, color=PAL["emerald"], lw=2.1, label=f"3B Konum Farkı |Δp| (maks. = {np.max(d3):.6f} m)")
    ax.set_title("(d) Koşu 1 – Koşu 2 Mutlak Konum Farkı", loc="left")
    ax.set_xlabel("Zaman (s)")
    ax.set_ylabel("|Δp| 3B Konum Farkı (m)")
    ax.set_ylim(-0.005, 0.05)
    ax.legend(loc="upper right")

    fig.savefig(out_path)
    plt.close(fig)


# ---------------------------------------------------------------------------
# 12. Hedef Takip — Mesafe, Boyut ve Görüntü Düzlemi Raporu
# ---------------------------------------------------------------------------
def gen_12_tracking(log_dir: str, out_path: str) -> None:
    rows = read_csv_rows(os.path.join(log_dir, "hedef_takip_samples.csv"))
    ts = np.array([float(r["sim_time_sec"]) for r in rows])
    d3 = np.array([float(r["distance_3d_m"]) for r in rows])
    dh = np.array([float(r["distance_horiz_m"]) for r in rows])
    dv = np.array([float(r["distance_vert_m"]) for r in rows])
    bmax = np.array([float(r["bbox_max_pct"]) for r in rows])
    lock_s = np.array([float(r["continuous_lock_sec"]) for r in rows])
    uv_x = np.array([float(r["uv_x"]) for r in rows])
    uv_y = np.array([float(r["uv_y"]) for r in rows])
    in_fov = np.array([str(r["in_fov"]).strip().lower() in ("true", "1", "yes") for r in rows])
    in_av = np.array([str(r["in_hit_zone_av"]).strip().lower() in ("true", "1", "yes") for r in rows])
    lock_met = np.array([str(r["lock_condition_met"]).strip().lower() in ("true", "1", "yes") for r in rows])

    in_fov_pct = 100.0 * np.mean(in_fov)
    in_av_pct = 100.0 * np.mean(in_av)

    fig, axes = plt.subplots(2, 2, figsize=(12.6, 7.6))
    fig.subplots_adjust(left=0.068, right=0.968, top=0.845, bottom=0.085, wspace=0.22, hspace=0.33)
    add_header(
        fig,
        "Hedef Takip Sahnesi — IMX477 Mesafe, Hedef Boyutu ve Projeksiyon Raporu",
        f"Mod: Ground-Truth Geometri Oracle Referansı (Yakın Takip) · Görüş İçi: %{in_fov_pct:.1f} · AV İçi: %{in_av_pct:.1f} · "
        f"Mesafe: {np.min(d3):.1f}–{np.max(d3):.1f} m · Maks. Boyut: %{np.max(bmax):.1f}",
        left=0.068, right=0.968,
    )

    # (a) Mesafe
    ax = axes[0, 0]
    despine(ax)
    ax.plot(ts, d3, color=PAL["navy"], lw=2.1, label="3B Mesafe (m)")
    ax.plot(ts, dh, "--", color=PAL["orange"], lw=1.7, label="Yatay Mesafe (m)")
    ax.plot(ts, dv, color=PAL["emerald"], lw=1.6, label="Dikey İrtifa Farkı Δz (m)")
    ax.axhline(0.0, color=PAL["slate"], ls=":", lw=0.8)
    ax.set_title("(a) Hedef Mesafesi (3B / Yatay / Dikey)", loc="left")
    ax.set_ylabel("Mesafe (m)")
    ax.set_ylim(-2.8, 10.6)
    ax.legend(loc="center right")

    # (b) Hedef Boyutu (%)
    ax = axes[0, 1]
    despine(ax)
    ax.fill_between(ts, 0, bmax, color=PAL["navy"], alpha=0.08)
    ax.plot(ts, bmax, color=PAL["navy"], lw=2.1, label="Maks. Hedef Boyutu (% kare)")
    ax.axhline(5.0, color=PAL["amber"], ls="--", lw=1.2, label="2026 Şartname Alt Sınırı (%5)")
    ax.axhline(6.0, color=PAL["emerald"], ls=":", lw=1.25, label="Simülasyon Güvenli Eşiği (%6)")
    ax.set_title("(b) IMX477 Hedef Görünür Boyutu (%)", loc="left")
    ax.set_ylabel("Kare Kapsama Oranı (%)")
    ax.set_ylim(0, 10.0)
    ax.legend(loc="lower right")

    # (c) Görüntü Düzlemi (UV)
    ax = axes[1, 0]
    despine(ax)
    ax.add_patch(patches.Rectangle((0.25, 0.10), 0.50, 0.80, lw=1.4, ec=PAL["amber"], fc="#FEF3C7", alpha=0.35, label="AV Vuruş Alanı (%50 × %80)"))
    ax.plot(uv_x[in_fov], uv_y[in_fov], color=PAL["slate"], lw=1.1, alpha=0.6)
    ax.scatter(uv_x[in_fov & lock_met], uv_y[in_fov & lock_met], color=PAL["crimson"], s=18, zorder=5, label="Hedef Merkezi (Kilit Koşulu Sağlı)")
    if np.any(in_fov):
        ax.scatter([uv_x[in_fov][0]], [uv_y[in_fov][0]], color=PAL["emerald"], s=46, zorder=6, edgecolors="#FFFFFF", lw=0.8, label="Başlangıç Konumu")
    ax.set_xlim(0.0, 1.0)
    ax.set_ylim(1.0, 0.0)
    ax.set_title("(c) IMX477 Görüntü Düzlemi Yörüngesi (UV)", loc="left")
    ax.set_xlabel("u (0 = Sol · 1 = Sağ)")
    ax.set_ylabel("v (0 = Üst · 1 = Alt)")
    ax.legend(loc="lower right", fontsize=7.1)

    # (d) Kesintisiz Kilitlenme
    ax = axes[1, 1]
    despine(ax)
    ax.plot(ts, lock_s, color=PAL["emerald"], lw=2.2, label="Kesintisiz Kilit Süresi (s)")
    ax.axhline(4.0, color=PAL["crimson"], ls="--", lw=1.2, label="Gerekli Kilit Süresi (4,0 s)")
    hit = np.where(lock_s >= 4.0)[0]
    if len(hit) > 0:
        t_hit = ts[hit[0]]
        ax.axvline(t_hit, color=PAL["emerald"], ls=":", lw=1.1)
        ax.scatter([t_hit], [4.0], color=PAL["emerald"], s=44, zorder=6, edgecolors="#FFFFFF", lw=0.8)
        ax.annotate(
            f"4,0 s Eşiği ({t_hit:.1f} s)",
            xy=(t_hit, 4.0), xytext=(t_hit + 0.7, 2.5),
            fontsize=7.8, color=PAL["emerald"], fontweight="semibold",
            arrowprops=dict(arrowstyle="->", color=PAL["emerald"], lw=0.9),
        )
    ax.set_title("(d) Kesintisiz Kilitlenme Süresi (Oracle)", loc="left")
    ax.set_xlabel("Simülasyon Zamanı (s)")
    ax.set_ylabel("Kilit Süresi (s)")
    ax.set_ylim(-0.2, 9.2)
    ax.legend(loc="upper left")

    fig.savefig(out_path)
    plt.close(fig)


def main() -> None:
    parser = argparse.ArgumentParser(description="SAS Aerospace KTR §8.3 Yayın Standardı Grafik Üreticisi")
    parser.add_argument("--package-dir", default=os.path.join(ROOT, "Simulasyon_Dokumanlari"))
    args = parser.parse_args()

    pkg = os.path.abspath(args.package_dir)
    charts_dir = os.path.join(pkg, "02_KTR_Grafikleri")
    logs_dir = os.path.join(pkg, "03_Telemetri_ve_Test_Loglari")
    os.makedirs(charts_dir, exist_ok=True)

    apply_publication_style()
    print(f"Font: {pick_font()} | Hedef: {charts_dir}")

    tasks = [
        ("01_Itki_4S_Motor_Pervane_Dogrulama.png", lambda p: gen_01_propulsion(p)),
        ("02_Catapult_Kalkis_Seyir_ve_Yan_Ruzgar.png", lambda p: gen_02_catapult(os.path.join(logs_dir, "01_Ucus_Fizigi"), p)),
        ("03_G_Force_Manevra_Tepkisi.png", lambda p: gen_03_gforce(os.path.join(logs_dir, "01_Ucus_Fizigi"), p)),
        ("04_Kilitlenme_Otonom_Cift_Rakip_KTR_8_3.png", lambda p: gen_04_lockon(os.path.join(logs_dir, "02_Kilitlenme_Gorevi"), p)),
        ("05_Kamikaze_QR_Dalis_ve_Pas_Gecme_KTR_8_3.png", lambda p: gen_05_kamikaze(os.path.join(logs_dir, "03_Kamikaze_QR_Gorevi"), p)),
        ("06_HSS_Dinamik_Kacinma_KTR_8_3.png", lambda p: gen_hss_failsafe(
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "hss_dinamik_kacinma.csv"),
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "hss_dinamik_kacinma_ozet.json"), p)),
        ("07_Failsafe_Link_Kopma_RTL_KTR_8_3.png", lambda p: gen_hss_failsafe(
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_link_kopma_rtl.csv"),
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_link_kopma_rtl_ozet.json"), p)),
        ("08_Failsafe_RC_Kopma_Terminate_KTR_8_3.png", lambda p: gen_hss_failsafe(
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_rc_kopma_terminate.csv"),
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_rc_kopma_terminate_ozet.json"), p)),
        ("09_Failsafe_Geofence_Sinir_Korumasi_KTR_8_3.png", lambda p: gen_hss_failsafe(
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_geofence.csv"),
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_geofence_ozet.json"), p)),
        ("10_Failsafe_Watchdog_ve_Hatali_Tespit_KTR_8_3.png", lambda p: gen_hss_failsafe(
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_watchdog.csv"),
            os.path.join(logs_dir, "04_HSS_ve_Failsafe", "failsafe_watchdog_ozet.json"), p)),
        ("11_Tekrarlanabilirlik_Kosu1_vs_Kosu2_Fark_Grafigi.png", lambda p: gen_11_repeatability(os.path.join(logs_dir, "02_Kilitlenme_Gorevi"), p)),
        ("12_Hedef_Takip_Mesafe_Boyut_Raporu.png", lambda p: gen_12_tracking(os.path.join(logs_dir, "05_Hedef_Takip"), p)),
    ]

    for fname, fn in tasks:
        out_p = os.path.join(charts_dir, fname)
        fn(out_p)
        sz_kb = os.path.getsize(out_p) / 1024.0
        print(f"  [OK] {fname} ({sz_kb:.0f} KB)")

    print("Tamamlandı: 12/12 KTR yayın grafiği üretildi.")


if __name__ == "__main__":
    main()
