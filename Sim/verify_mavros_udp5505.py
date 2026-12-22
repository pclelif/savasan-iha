#!/usr/bin/env python3
"""
UDP 5505 MAVROS/ArduPlane -> Unreal Engine Telemetry Validator & Mock Sender.

Modes:
  1. Live validator (run BEFORE pressing Play in UE, or proxy via --port 5515 --forward 127.0.0.1:5505):
       python3 Sim/verify_mavros_udp5505.py
       python3 Sim/verify_mavros_udp5505.py --port 5515 --forward 127.0.0.1:5505

  2. Mock MAVROS sender (test UE L_FlightTest end-to-end immediately):
       python3 Sim/verify_mavros_udp5505.py --mock-flight --target 127.0.0.1:5505

  3. Self-test (verify validator checks):
       python3 Sim/verify_mavros_udp5505.py --self-test
"""

import argparse
import json
import math
import socket
import sys
import time
from typing import Dict, List, Optional, Tuple


REQUIRED_KEYS = ("n", "e", "alt", "roll", "pitch", "yaw")
RECOMMENDED_KEYS = ("t", "vn", "ve", "vu", "vt_mps", "nz", "thr", "rpm", "ail", "elev", "rud", "phase")


def _is_finite_num(val) -> bool:
    return isinstance(val, (int, float)) and not isinstance(val, bool) and math.isfinite(val)


def inspect_packet(pkt: Dict, prev_t: Optional[float] = None) -> Tuple[List[str], List[str]]:
    """Return (errors, warnings) for a single UDP 5505 JSON telemetry packet."""
    errors: List[str] = []
    warnings: List[str] = []

    missing_req = [k for k in REQUIRED_KEYS if k not in pkt]
    if missing_req:
        errors.append(f"Eksik zorunlu alanlar: {', '.join(missing_req)}")

    for k in REQUIRED_KEYS + ("vn", "ve", "vu", "t", "nz", "thr", "rpm", "vt_mps", "ias_kmh"):
        if k in pkt and not _is_finite_num(pkt[k]):
            errors.append(f"Geçersiz sayısal değer: {k}={pkt[k]!r}")

    missing_rec = [k for k in RECOMMENDED_KEYS if k not in pkt]
    if missing_rec:
        warnings.append(f"Eksik önerilen alanlar: {', '.join(missing_rec)}")

    if "alt" in pkt and _is_finite_num(pkt["alt"]) and pkt["alt"] < -2.0:
        warnings.append(f"alt={pkt['alt']:.2f} m negatif! NED Z ters çevrilmemiş olabilir (+Yukarı olmalı)")

    if "nz" in pkt and _is_finite_num(pkt["nz"]) and pkt["nz"] < -0.5:
        warnings.append(f"nz={pkt['nz']:.2f} G negatif! Düz uçuşta +1.0 G olmalı")

    if "t" in pkt and _is_finite_num(pkt["t"]):
        t_val = float(pkt["t"])
        if t_val > 1.0e8:
            warnings.append("t Unix epoch (~1.7e9) geliyor (UE artık otomatik 0'a normalize ediyor)")
        if prev_t is not None and (t_val - prev_t) < -0.05:
            warnings.append(f"t geriye gitti ({prev_t:.3f} -> {t_val:.3f}), UE bunu reset/teleport sayar")

    if "thr" in pkt and _is_finite_num(pkt["thr"]) and pkt["thr"] > 0.1:
        rpm_val = pkt.get("rpm", 0.0)
        if not _is_finite_num(rpm_val) or rpm_val <= 1.0:
            warnings.append("thr>0.1 ama rpm=0/yok (UE thr*9230 fallback kullanacak)")

    if "yaw" in pkt and _is_finite_num(pkt["yaw"]):
        if abs(pkt["yaw"]) <= 3.15 and "roll" in pkt and abs(pkt["roll"]) < 1.6 and "pitch" in pkt and abs(pkt["pitch"]) < 1.6:
            # Only a soft hint; could genuinely be near North/level
            pass

    return errors, warnings


def run_listen(bind_ip: str, port: int, forward: Optional[str]) -> int:
    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        rx.bind((bind_ip, port))
    except OSError as exc:
        print(f"[HATA] {bind_ip}:{port} dinlenemedi: {exc}", file=sys.stderr)
        print("       UE şu an Play modundaysa 5505'i tutuyor olabilir. Proxy için --port 5515 --forward 127.0.0.1:5505 kullanın.", file=sys.stderr)
        return 1
    rx.settimeout(0.5)

    tx = None
    fwd_addr = None
    if forward:
        host, p_str = forward.rsplit(":", 1)
        fwd_addr = (host, int(p_str))
        tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    print(f"[DİNLİYOR] UDP {bind_ip}:{port}" + (f" -> yönlendirme {fwd_addr[0]}:{fwd_addr[1]}" if fwd_addr else ""))
    print("MAVROS/ArduPlane paketleri bekleniyor... (Çıkmak için Ctrl+C)")

    pkt_count = 0
    window_count = 0
    last_print = time.monotonic()
    last_rx = None
    prev_t = None
    last_pkt = None
    last_sender = None
    last_errors: List[str] = []
    last_warnings: List[str] = []
    max_gap = 0.0

    try:
        while True:
            now = time.monotonic()
            try:
                data, addr = rx.recvfrom(8192)
            except socket.timeout:
                if last_rx is not None and (now - last_rx) > 0.75:
                    print(f"[UYARI] {now - last_rx:.1f} s boyunca paket gelmedi (UE 0.75 s sonra STANDBY'a düşer)")
                    last_rx = now
                continue

            if tx and fwd_addr:
                tx.sendto(data, fwd_addr)

            if last_rx is not None:
                max_gap = max(max_gap, now - last_rx)
            last_rx = now
            last_sender = addr
            pkt_count += 1
            window_count += 1

            try:
                pkt = json.loads(data.decode("utf-8"))
            except Exception as exc:
                print(f"[HATA] Geçersiz JSON ({addr[0]}:{addr[1]}): {exc}")
                continue

            last_errors, last_warnings = inspect_packet(pkt, prev_t=prev_t)
            if "t" in pkt and _is_finite_num(pkt["t"]):
                prev_t = float(pkt["t"])
            last_pkt = pkt

            if (now - last_print) >= 1.0:
                hz = window_count / max(now - last_print, 1e-3)
                status = "HATA" if last_errors else ("UYARI" if last_warnings or hz < 15.0 else "OK")
                n = last_pkt.get("n", 0.0)
                e = last_pkt.get("e", 0.0)
                alt = last_pkt.get("alt", 0.0)
                r = last_pkt.get("roll", 0.0)
                p = last_pkt.get("pitch", 0.0)
                y = last_pkt.get("yaw", 0.0)
                vt = last_pkt.get("vt_mps", last_pkt.get("ias_kmh", 0.0) / 3.6)
                nz = last_pkt.get("nz", 1.0)
                thr = last_pkt.get("thr", 0.0)
                rpm = last_pkt.get("rpm", 0.0)
                phase = last_pkt.get("phase", "-")

                print(
                    f"[{status}] {last_sender[0]} | {hz:5.1f} Hz (maxGap {max_gap*1000:4.0f}ms) | "
                    f"NEAlt=({n:6.1f}, {e:6.1f}, {alt:5.1f}m) | RPY=({r:5.1f}, {p:5.1f}, {y:5.1f}) | "
                    f"V={vt:4.1f}m/s NZ={nz:4.2f}G THR={thr*100:3.0f}% RPM={rpm:5.0f} | {phase}"
                )
                if hz < 15.0:
                    print(f"       -> Düşük paket hızı ({hz:.1f} Hz); akıcı görüntü için 50-100 Hz önerilir")
                for msg in last_errors:
                    print(f"       -> [HATA] {msg}")
                for msg in last_warnings:
                    print(f"       -> [UYARI] {msg}")

                window_count = 0
                max_gap = 0.0
                last_print = now
    except KeyboardInterrupt:
        print(f"\nDurduruldu. Toplam alınan paket: {pkt_count}")
    finally:
        rx.close()
        if tx:
            tx.close()
    return 0


def run_mock_flight(target: str, rate_hz: float, duration_sec: float, use_epoch_t: bool) -> int:
    host, p_str = target.rsplit(":", 1)
    addr = (host, int(p_str))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    period = 1.0 / max(1.0, rate_hz)

    print(f"[MOCK MAVROS] {addr[0]}:{addr[1]} hedefine {rate_hz:.0f} Hz test uçuşu gönderiliyor ({duration_sec:.0f}s)...")
    t0_mono = time.monotonic()
    t0_wall = time.time()
    radius = 85.0
    speed = 18.0
    omega = speed / radius
    sent = 0

    try:
        while True:
            elapsed = time.monotonic() - t0_mono
            if duration_sec > 0 and elapsed >= duration_sec:
                break

            angle = omega * elapsed
            n = radius * math.sin(angle)
            e = radius * (1.0 - math.cos(angle))
            alt = 65.0 + 10.0 * math.sin(0.25 * elapsed)
            vn = speed * math.cos(angle)
            ve = speed * math.sin(angle)
            vu = 2.5 * math.cos(0.25 * elapsed)
            yaw = math.degrees(math.atan2(ve, vn)) % 360.0
            pitch = math.degrees(math.atan2(vu, speed))
            roll = 21.0
            phase = "FBWB" if elapsed < 10.0 else ("AUTO" if elapsed < 25.0 else "RTL")

            pkt = {
                "t": (t0_wall + elapsed) if use_epoch_t else elapsed,
                "n": round(n, 3),
                "e": round(e, 3),
                "alt": round(alt, 3),
                "alt_msl": round(850.0 + alt, 3),
                "lat": round(39.9208 + n / 111320.0, 7),
                "lon": round(32.8541 + e / (111320.0 * math.cos(math.radians(39.9208))), 7),
                "origin_lat": 39.9208,
                "origin_lon": 32.8541,
                "vn": round(vn, 3),
                "ve": round(ve, 3),
                "vu": round(vu, 3),
                "roll": round(roll, 2),
                "pitch": round(pitch, 2),
                "yaw": round(yaw, 2),
                "p_dps": 0.0,
                "q_dps": round(0.8 * math.cos(0.25 * elapsed), 2),
                "r_dps": round(math.degrees(omega), 2),
                "vt_mps": round(speed, 2),
                "ias_kmh": round(speed * 3.6, 2),
                "nx": 0.02,
                "ny": 0.0,
                "nz": round(1.0 / math.cos(math.radians(roll)), 3),
                "baro_pa": 100500.0,
                "qbar_pa": round(0.5 * 1.225 * speed * speed, 2),
                "thr": 0.58,
                "rpm": 5350.0,
                "ail": 0.14,
                "elev": 0.08,
                "rud": 0.04,
                "phase": phase,
            }
            sock.sendto(json.dumps(pkt, separators=(",", ":")).encode("utf-8"), addr)
            sent += 1

            next_t = t0_mono + sent * period
            sleep_s = next_t - time.monotonic()
            if sleep_s > 0:
                time.sleep(sleep_s)
    except KeyboardInterrupt:
        pass
    finally:
        sock.close()
    print(f"[MOCK MAVROS] Tamamlandı. Gönderilen paket: {sent}")
    return 0


def run_self_test() -> int:
    good = {
        "t": 1.25, "n": 50.0, "e": -10.0, "alt": 80.0,
        "vn": 17.0, "ve": 0.0, "vu": 0.5,
        "roll": 5.0, "pitch": 2.0, "yaw": 90.0,
        "vt_mps": 17.0, "nz": 1.02, "thr": 0.6, "rpm": 5500.0,
        "ail": 0.1, "elev": 0.0, "rud": 0.0, "phase": "FBWB",
    }
    err, warn = inspect_packet(good, prev_t=1.20)
    assert not err and not warn, f"Good packet failed: err={err}, warn={warn}"

    bad_sign = dict(good, alt=-45.0, nz=-1.0, t=1797597572.5, rpm=0.0)
    err, warn = inspect_packet(bad_sign, prev_t=1797597572.4)
    assert not err and len(warn) == 4, f"Expected 4 sign/epoch/rpm warnings, got err={err} warn={warn}"

    bad_nan = dict(good, alt=float("nan"))
    err, _ = inspect_packet(bad_nan)
    assert err, "Expected NaN error"

    print("PASS: verify_mavros_udp5505 self-test (3/3)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="UDP 5505 MAVROS -> UE Telemetry Validator & Mock Sender")
    parser.add_argument("--bind", default="0.0.0.0", help="Listen IP (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=5505, help="Listen UDP port (default: 5505)")
    parser.add_argument("--forward", default=None, help="Optional forward target host:port (e.g. 127.0.0.1:5505)")
    parser.add_argument("--mock-flight", action="store_true", help="Send a mock MAVROS flight to UE")
    parser.add_argument("--target", default="127.0.0.1:5505", help="Target host:port for --mock-flight")
    parser.add_argument("--rate", type=float, default=60.0, help="Send rate Hz for --mock-flight")
    parser.add_argument("--duration", type=float, default=30.0, help="Duration seconds for --mock-flight (0=infinite)")
    parser.add_argument("--epoch-t", action="store_true", help="Send Unix epoch timestamps in --mock-flight to test UE rebasing")
    parser.add_argument("--self-test", action="store_true", help="Run built-in unit self-test")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()
    if args.mock_flight:
        return run_mock_flight(args.target, args.rate, args.duration, args.epoch_t)
    return run_listen(args.bind, args.port, args.forward)


if __name__ == "__main__":
    raise SystemExit(main())
