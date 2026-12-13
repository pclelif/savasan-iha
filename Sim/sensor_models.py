"""
SAS Aerospace - Talon 1400 Synthetic Avionics Sensor Suite & Coordinate Utilities

Generates deterministic, configurable synthetic sensor measurements from JSBSim /
Unreal Engine 6-DoF ground-truth telemetry packets:
  - 6-axis IMU (accelerometer + gyroscope, FRD & ROS 2 REP-103 FLU frames)
  - GNSS / GPS (geodetic lat/lon/alt_msl + NED velocity)
  - Barometric altimeter (static pressure Pa + ISA derived altitude)
  - 3-axis Magnetometer (Earth field rotated into body frame)
  - Optional Pitot / differential airspeed sensor (disabled by default until
    physical pitot hardware is confirmed on the airframe)

[ASSUMPTION] Noise/bias defaults below are generic autopilot-grade placeholders
(not tied to any unconfirmed chip model) until physical avionics bench
characterization logs replace them.
"""
from dataclasses import dataclass
import math
import random
from typing import Any, Dict, Tuple

G0 = 9.80665
EARTH_R_M = 6371000.0
ISA_P0_PA = 101325.0
ISA_RHO0 = 1.225
DEG_TO_RAD = math.pi / 180.0
RAD_TO_DEG = 180.0 / math.pi

# [ASSUMPTION] Nominal IGRF Earth magnetic field at Ankara test origin (39.9208 N, 32.8541 E) in Tesla
# B_N = 25.1 uT, B_E = 2.6 uT (~+5.9 deg decl), B_D = 40.3 uT (~58 deg incl), |B| ~ 47.5 uT
ANKARA_MAG_NED_TESLA = (25.1e-6, 2.6e-6, 40.3e-6)


@dataclass
class SensorNoiseConfig:
    """Configurable synthetic sensor noise parameters ([ASSUMPTION] generic autopilot-grade defaults)."""
    enable_noise: bool = True
    enable_pitot: bool = False  # [NEEDS_VERIFICATION] Disabled by default until external pitot tube is confirmed on airframe
    seed: int = 42
    # IMU (generic MEMS class [ASSUMPTION])
    accel_noise_mps2: float = 0.08
    accel_bias_rw_mps2_sqrts: float = 0.002
    gyro_noise_rads: float = 0.0025
    gyro_bias_rw_rads_sqrts: float = 5.0e-5
    # GNSS (generic multi-constellation receiver [ASSUMPTION])
    gps_horiz_sigma_m: float = 0.8
    gps_vert_sigma_m: float = 1.5
    gps_vel_sigma_mps: float = 0.08
    # Barometer (generic onboard baro [ASSUMPTION])
    baro_noise_pa: float = 1.5
    baro_bias_rw_pa_sqrts: float = 0.05
    # Optional Pitot (only active when enable_pitot=True [ASSUMPTION])
    pitot_noise_pa: float = 1.2
    # Magnetometer (generic 3-axis compass, Tesla [ASSUMPTION])
    mag_noise_tesla: float = 0.35e-6


def isa_pressure_pa(alt_m: float) -> float:
    return ISA_P0_PA * ((1.0 - 2.25577e-5 * max(-500.0, alt_m)) ** 5.25588)


def isa_alt_from_pressure_pa(pressure_pa: float) -> float:
    p = max(1000.0, pressure_pa)
    return (1.0 - (p / ISA_P0_PA) ** (1.0 / 5.25588)) / 2.25577e-5


def euler_deg_to_quat_zyx(roll_deg: float, pitch_deg: float, yaw_deg: float) -> Tuple[float, float, float, float]:
    """Intrinsic Z(yaw)-Y(pitch)-X(roll) aerospace Euler angles (deg) -> quaternion (qx, qy, qz, qw)."""
    r = math.radians(roll_deg) * 0.5
    p = math.radians(pitch_deg) * 0.5
    y = math.radians(yaw_deg) * 0.5
    cr, sr = math.cos(r), math.sin(r)
    cp, sp = math.cos(p), math.sin(p)
    cy, sy = math.cos(y), math.sin(y)
    qw = cr * cp * cy + sr * sp * sy
    qx = sr * cp * cy - cr * sp * sy
    qy = cr * sp * cy + sr * cp * sy
    qz = cr * cp * sy - sr * sp * cy
    return qx, qy, qz, qw


def ned_attitude_to_enu_flu_quat(roll_deg: float, pitch_deg: float, yaw_deg: float) -> Tuple[float, float, float, float]:
    """
    Convert aerospace NED/FRD attitude (roll right+, pitch nose-up+, yaw clockwise from North)
    into ROS 2 REP-103 ENU/FLU quaternion (qx, qy, qz, qw):
      - World ENU: +X East, +Y North, +Z Up
      - Body FLU:  +X Forward, +Y Left, +Z Up
    Mapping:
      yaw_enu = 90 deg - yaw_ned  (CCW from East)
      pitch_flu = -pitch_ned      (right-hand rotation about +Y Left: nose up is negative)
      roll_flu = +roll_ned        (right-hand rotation about +X Forward: right wing down is positive)
    """
    yaw_enu_deg = 90.0 - yaw_deg
    pitch_flu_deg = -pitch_deg
    roll_flu_deg = roll_deg
    return euler_deg_to_quat_zyx(roll_flu_deg, pitch_flu_deg, yaw_enu_deg)


def rotate_ned_to_body_frd(vec_ned: Tuple[float, float, float], roll_deg: float, pitch_deg: float, yaw_deg: float) -> Tuple[float, float, float]:
    """Rotate a 3D vector from world NED into aircraft body FRD frame."""
    phi = math.radians(roll_deg)
    theta = math.radians(pitch_deg)
    psi = math.radians(yaw_deg)
    cp, sp = math.cos(phi), math.sin(phi)
    ct, st = math.cos(theta), math.sin(theta)
    cy, sy = math.cos(psi), math.sin(psi)

    vn, ve, vd = vec_ned
    # R_ned_to_body = Rx(phi) * Ry(theta) * Rz(psi)
    bx = (ct * cy) * vn + (ct * sy) * ve + (-st) * vd
    by = (sp * st * cy - cp * sy) * vn + (sp * st * sy + cp * cy) * ve + (sp * ct) * vd
    bz = (cp * st * cy + sp * sy) * vn + (cp * st * sy - sp * cy) * ve + (cp * ct) * vd
    return bx, by, bz


def extract_canonical_state(pkt: Dict[str, Any]) -> Dict[str, float]:
    """
    Normalize a telemetry packet from either JSBSim (port 5505) or Unreal (port 5506)
    into canonical NED + Body FRD physical quantities.
    """
    coord_frame = str(pkt.get("coord_frame", "ned")).lower()
    if "n" in pkt and "e" in pkt and "alt" in pkt:
        # Direct JSBSim packet (port 5505)
        north_m = float(pkt.get("n", 0.0))
        east_m = float(pkt.get("e", 0.0))
        alt_agl_m = float(pkt.get("alt", 0.0))
        vn_mps = float(pkt.get("vn", 0.0))
        ve_mps = float(pkt.get("ve", 0.0))
        vu_mps = float(pkt.get("vu", 0.0))
    elif coord_frame == "enu":
        east_m = float(pkt.get("x", 0.0))
        north_m = float(pkt.get("y", 0.0))
        alt_agl_m = float(pkt.get("alt_agl", pkt.get("z", 0.0)))
        ve_mps = float(pkt.get("vx", 0.0))
        vn_mps = float(pkt.get("vy", 0.0))
        vu_mps = float(pkt.get("climb_mps", pkt.get("vz", 0.0)))
    else:
        # True NED packet (port 5506): x=North, y=East, z=-AltAGL (Down), with explicit alt_agl fallback
        north_m = float(pkt.get("x", 0.0))
        east_m = float(pkt.get("y", 0.0))
        if "alt_agl" in pkt:
            alt_agl_m = float(pkt["alt_agl"])
        else:
            alt_agl_m = -float(pkt.get("z", 0.0))
        vn_mps = float(pkt.get("vx", 0.0))
        ve_mps = float(pkt.get("vy", 0.0))
        if "climb_mps" in pkt:
            vu_mps = float(pkt["climb_mps"])
        else:
            vu_mps = -float(pkt.get("vz", 0.0))

    vt_mps = float(pkt.get("vt_mps", float(pkt.get("ias_kmh", 0.0)) / 3.6))
    baro_pa = float(pkt.get("baro_pa", isa_pressure_pa(alt_agl_m)))
    qbar_pa = float(pkt.get("qbar_pa", 0.5 * ISA_RHO0 * vt_mps * vt_mps))

    return {
        "sim_time": float(pkt.get("sim_time", pkt.get("t", 0.0))),
        "north_m": north_m,
        "east_m": east_m,
        "down_m": -alt_agl_m,
        "alt_agl_m": alt_agl_m,
        "alt_msl_m": float(pkt.get("alt_msl", alt_agl_m)),
        "lat_deg": float(pkt.get("lat", 39.9208)),
        "lon_deg": float(pkt.get("lon", 32.8541)),
        "origin_lat_deg": float(pkt.get("origin_lat", 39.9208)),
        "origin_lon_deg": float(pkt.get("origin_lon", 32.8541)),
        "vn_mps": vn_mps,
        "ve_mps": ve_mps,
        "vd_mps": -vu_mps,
        "vu_mps": vu_mps,
        "u_mps": float(pkt.get("u_mps", pkt.get("u", vt_mps))),
        "v_mps": float(pkt.get("v_mps", pkt.get("v", 0.0))),
        "w_mps": float(pkt.get("w_mps", pkt.get("w", 0.0))),
        "roll_deg": float(pkt.get("roll", 0.0)),
        "pitch_deg": float(pkt.get("pitch", 0.0)),
        "yaw_deg": float(pkt.get("yaw", 0.0)),
        "p_dps": float(pkt.get("p_dps", 0.0)),
        "q_dps": float(pkt.get("q_dps", 0.0)),
        "r_dps": float(pkt.get("r_dps", 0.0)),
        "nx_g": float(pkt.get("nx", 0.0)),
        "ny_g": float(pkt.get("ny", 0.0)),
        "nz_g": float(pkt.get("nz", 1.0)),
        "vt_mps": vt_mps,
        "alpha_deg": float(pkt.get("alpha", 0.0)),
        "beta_deg": float(pkt.get("beta", 0.0)),
        "baro_pa": baro_pa,
        "qbar_pa": qbar_pa,
        "rpm": float(pkt.get("rpm", 0.0)),
        "thr": float(pkt.get("thr", 0.0)),
        "ail": float(pkt.get("ail", 0.0)),
        "elev": float(pkt.get("elev", 0.0)),
        "rud": float(pkt.get("rud", 0.0)),
        "ail_l_deg": float(pkt.get("ail_l_deg", 0.0)),
        "ail_r_deg": float(pkt.get("ail_r_deg", 0.0)),
        "vtail_l_deg": float(pkt.get("vtail_l_deg", 0.0)),
        "vtail_r_deg": float(pkt.get("vtail_r_deg", 0.0)),
        "thrust_n": float(pkt.get("thrust_n", 0.0)),
        "power_w": float(pkt.get("power_w", 0.0)),
    }


class SyntheticSensorSuite:
    """Stateful deterministic synthetic avionics sensor generator."""

    def __init__(self, cfg: SensorNoiseConfig = None):
        self.cfg = cfg or SensorNoiseConfig()
        self.rng = random.Random(self.cfg.seed)
        self.accel_bias_frd = [0.0, 0.0, 0.0]
        self.gyro_bias_frd = [0.0, 0.0, 0.0]
        self.baro_bias_pa = 0.0
        self.last_sim_time = None

    def reset(self):
        self.rng = random.Random(self.cfg.seed)
        self.accel_bias_frd = [0.0, 0.0, 0.0]
        self.gyro_bias_frd = [0.0, 0.0, 0.0]
        self.baro_bias_pa = 0.0
        self.last_sim_time = None

    def _gauss(self, sigma: float) -> float:
        if not self.cfg.enable_noise or sigma <= 0.0:
            return 0.0
        return self.rng.gauss(0.0, sigma)

    def sample(self, pkt: Dict[str, Any]) -> Dict[str, Any]:
        s = extract_canonical_state(pkt)
        sim_t = s["sim_time"]
        if self.last_sim_time is None or sim_t < self.last_sim_time - 0.05:
            dt = 0.02
        else:
            dt = max(1e-4, min(0.5, sim_t - self.last_sim_time))
        self.last_sim_time = sim_t
        sqrt_dt = math.sqrt(dt)

        # Update slow bias random walks
        if self.cfg.enable_noise:
            for i in range(3):
                self.accel_bias_frd[i] += self.rng.gauss(0.0, self.cfg.accel_bias_rw_mps2_sqrts * sqrt_dt)
                self.gyro_bias_frd[i] += self.rng.gauss(0.0, self.cfg.gyro_bias_rw_rads_sqrts * sqrt_dt)
            self.baro_bias_pa += self.rng.gauss(0.0, self.cfg.baro_bias_rw_pa_sqrts * sqrt_dt)

        # 1. IMU specific force (FRD: level 1G flight -> az = -9.80665 m/s^2)
        ax_frd = s["nx_g"] * G0 + self.accel_bias_frd[0] + self._gauss(self.cfg.accel_noise_mps2)
        ay_frd = s["ny_g"] * G0 + self.accel_bias_frd[1] + self._gauss(self.cfg.accel_noise_mps2)
        az_frd = -s["nz_g"] * G0 + self.accel_bias_frd[2] + self._gauss(self.cfg.accel_noise_mps2)

        # IMU angular rates (FRD rad/s)
        gx_frd = s["p_dps"] * DEG_TO_RAD + self.gyro_bias_frd[0] + self._gauss(self.cfg.gyro_noise_rads)
        gy_frd = s["q_dps"] * DEG_TO_RAD + self.gyro_bias_frd[1] + self._gauss(self.cfg.gyro_noise_rads)
        gz_frd = s["r_dps"] * DEG_TO_RAD + self.gyro_bias_frd[2] + self._gauss(self.cfg.gyro_noise_rads)

        # ROS 2 REP-103 FLU equivalents (+X fwd, +Y left, +Z up)
        ax_flu, ay_flu, az_flu = ax_frd, -ay_frd, -az_frd
        gx_flu, gy_flu, gz_flu = gx_frd, -gy_frd, -gz_frd

        # 2. GNSS / GPS
        dn_m = self._gauss(self.cfg.gps_horiz_sigma_m)
        de_m = self._gauss(self.cfg.gps_horiz_sigma_m)
        du_m = self._gauss(self.cfg.gps_vert_sigma_m)
        lat_rad = math.radians(s["lat_deg"])
        cos_lat = max(0.01, math.cos(lat_rad))
        gps_lat = s["lat_deg"] + (dn_m / EARTH_R_M) * RAD_TO_DEG
        gps_lon = s["lon_deg"] + (de_m / (EARTH_R_M * cos_lat)) * RAD_TO_DEG
        gps_alt_msl = s["alt_msl_m"] + du_m
        gps_vn = s["vn_mps"] + self._gauss(self.cfg.gps_vel_sigma_mps)
        gps_ve = s["ve_mps"] + self._gauss(self.cfg.gps_vel_sigma_mps)
        gps_vd = s["vd_mps"] + self._gauss(self.cfg.gps_vel_sigma_mps)

        # 3. Barometer
        baro_pa = max(1000.0, s["baro_pa"] + self.baro_bias_pa + self._gauss(self.cfg.baro_noise_pa))
        baro_alt_m = isa_alt_from_pressure_pa(baro_pa)

        # 4. Magnetometer (Tesla)
        mx_true, my_true, mz_true = rotate_ned_to_body_frd(
            ANKARA_MAG_NED_TESLA, s["roll_deg"], s["pitch_deg"], s["yaw_deg"]
        )
        mx_frd = mx_true + self._gauss(self.cfg.mag_noise_tesla)
        my_frd = my_true + self._gauss(self.cfg.mag_noise_tesla)
        mz_frd = mz_true + self._gauss(self.cfg.mag_noise_tesla)
        mx_flu, my_flu, mz_flu = mx_frd, -my_frd, -mz_frd

        out: Dict[str, Any] = {
            "sim_time": round(sim_t, 4),
            "noise_enabled": self.cfg.enable_noise,
            "imu_frd": {
                "ax_mps2": round(ax_frd, 4),
                "ay_mps2": round(ay_frd, 4),
                "az_mps2": round(az_frd, 4),
                "gx_rads": round(gx_frd, 5),
                "gy_rads": round(gy_frd, 5),
                "gz_rads": round(gz_frd, 5),
            },
            "imu_flu": {
                "ax_mps2": round(ax_flu, 4),
                "ay_mps2": round(ay_flu, 4),
                "az_mps2": round(az_flu, 4),
                "gx_rads": round(gx_flu, 5),
                "gy_rads": round(gy_flu, 5),
                "gz_rads": round(gz_flu, 5),
            },
            "gps": {
                "lat_deg": round(gps_lat, 7),
                "lon_deg": round(gps_lon, 7),
                "alt_msl_m": round(gps_alt_msl, 3),
                "vn_mps": round(gps_vn, 3),
                "ve_mps": round(gps_ve, 3),
                "vd_mps": round(gps_vd, 3),
            },
            "baro": {
                "pressure_pa": round(baro_pa, 2),
                "alt_m": round(baro_alt_m, 3),
            },
            "mag_frd": {
                "bx_t": round(mx_frd, 9),
                "by_t": round(my_frd, 9),
                "bz_t": round(mz_frd, 9),
            },
            "mag_flu": {
                "bx_t": round(mx_flu, 9),
                "by_t": round(my_flu, 9),
                "bz_t": round(mz_flu, 9),
            },
        }

        # 5. Optional Pitot / Airspeed (only emitted when explicitly enabled)
        if self.cfg.enable_pitot:
            qbar_pa = max(0.0, s["qbar_pa"] + self._gauss(self.cfg.pitot_noise_pa))
            pitot_ias_mps = math.sqrt(max(0.0, 2.0 * qbar_pa / ISA_RHO0))
            out["pitot"] = {
                "diff_pressure_pa": round(qbar_pa, 2),
                "ias_mps": round(pitot_ias_mps, 3),
            }

        return out
