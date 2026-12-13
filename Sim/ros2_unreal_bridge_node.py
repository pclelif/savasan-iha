"""
talon 1400 — ros 2 bridge node (unreal engine 5.7 -> ros 2 humble / jazzy)

receives:
  - tcp jpeg camera stream from unreal (default host:5510, 28-byte 'TJPG' header + jpeg)
  - udp json 6-dof flight telemetry from unreal (default 0.0.0.0:5506)

publishes (all camera + standard REP-103 ENU/FLU sensor & state topics):
  - /camera/image_raw/compressed  (sensor_msgs/msg/CompressedImage, jpeg)
  - /camera/camera_info           (sensor_msgs/msg/CameraInfo, scaled imx477)
  - /talon/pose                   (geometry_msgs/msg/PoseStamped, world ENU / body FLU)
  - /talon/odom                   (nav_msgs/msg/Odometry, ENU pose + FLU linear & angular vel)
  - /talon/imu                    (sensor_msgs/msg/Imu, body FLU gyro + accel + orientation)
  - /talon/gps/fix                (sensor_msgs/msg/NavSatFix, geodetic WGS84 lat/lon/alt_msl)
  - /talon/baro/pressure          (sensor_msgs/msg/FluidPressure, static Pa)
  - /talon/mag                    (sensor_msgs/msg/MagneticField, body FLU Tesla)
  - /talon/airspeed               (std_msgs/msg/Float32, OPTIONAL: only published if -p enable_pitot:=true)
  - /talon/sensors_json           (std_msgs/msg/String, full synthetic sensor snapshot)
  - /talon/telemetry_json         (std_msgs/msg/String, raw Unreal UDP 5506 JSON)

run on ubuntu ros 2 machine (example with tailscale ip):
  python3 ros2_unreal_bridge_node.py --ros-args -p unreal_host:=100.x.y.z -p cam_port:=5510 -p tel_port:=5506
"""
import json
import math
import os
import socket
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sensor_models import (
    SensorNoiseConfig,
    SyntheticSensorSuite,
    extract_canonical_state,
    ned_attitude_to_enu_flu_quat,
)

import rclpy
from geometry_msgs.msg import PoseStamped
from nav_msgs.msg import Odometry
from rclpy.node import Node
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import (
    CameraInfo,
    CompressedImage,
    FluidPressure,
    Imu,
    MagneticField,
    NavSatFix,
    NavSatStatus,
)
from std_msgs.msg import Float32, String

HEADER_FMT = "!4sIdHHII"
HEADER_SIZE = struct.calcsize(HEADER_FMT)  # 28 bytes
DEG_TO_RAD = math.pi / 180.0


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray(n)
    view = memoryview(buf)
    got = 0
    while got < n:
        chunk = sock.recv_into(view[got:], n - got)
        if chunk == 0:
            raise ConnectionError("tcp stream closed")
        got += chunk
    return bytes(buf)


def make_imx477_camera_info(width: int, height: int, stamp, frame_id: str) -> CameraInfo:
    # scaled from IMX477_Calibration.yaml (4056x3040, fx=fy=1218.545, cx=2028, cy=1520)
    sx = width / 4056.0
    sy = height / 3040.0
    fx = 1218.545 * sx
    fy = 1218.545 * sy
    cx = 2028.0 * sx
    cy = 1520.0 * sy

    info = CameraInfo()
    info.header.stamp = stamp
    info.header.frame_id = frame_id
    info.width = width
    info.height = height
    info.distortion_model = "plumb_bob"
    info.d = [-0.24, 0.06, 0.0, 0.0, 0.0]
    info.k = [fx, 0.0, cx, 0.0, fy, cy, 0.0, 0.0, 1.0]
    info.r = [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0]
    info.p = [fx, 0.0, cx, 0.0, 0.0, fy, cy, 0.0, 0.0, 0.0, 1.0, 0.0]
    return info


class TalonUnrealBridgeNode(Node):
    def __init__(self):
        super().__init__("talon_unreal_bridge")
        self.declare_parameter("unreal_host", "127.0.0.1")
        self.declare_parameter("cam_port", 5510)
        self.declare_parameter("tel_port", 5506)
        self.declare_parameter("camera_frame_id", "imx477_camera_optical_frame")
        self.declare_parameter("world_frame_id", "odom")
        self.declare_parameter("body_frame_id", "base_link")
        self.declare_parameter("enable_sensor_noise", True)
        self.declare_parameter("enable_pitot", False)
        self.declare_parameter("sensor_noise_seed", 42)

        self.unreal_host = self.get_parameter("unreal_host").get_parameter_value().string_value
        self.cam_port = self.get_parameter("cam_port").get_parameter_value().integer_value
        self.tel_port = self.get_parameter("tel_port").get_parameter_value().integer_value
        self.camera_frame_id = self.get_parameter("camera_frame_id").get_parameter_value().string_value
        self.world_frame_id = self.get_parameter("world_frame_id").get_parameter_value().string_value
        self.body_frame_id = self.get_parameter("body_frame_id").get_parameter_value().string_value
        enable_noise = self.get_parameter("enable_sensor_noise").get_parameter_value().bool_value
        self.enable_pitot = self.get_parameter("enable_pitot").get_parameter_value().bool_value
        noise_seed = self.get_parameter("sensor_noise_seed").get_parameter_value().integer_value

        self.sensor_cfg = SensorNoiseConfig(
            enable_noise=enable_noise,
            enable_pitot=self.enable_pitot,
            seed=noise_seed,
        )
        self.sensors = SyntheticSensorSuite(self.sensor_cfg)

        self.pub_img = self.create_publisher(CompressedImage, "/camera/image_raw/compressed", qos_profile_sensor_data)
        self.pub_info = self.create_publisher(CameraInfo, "/camera/camera_info", qos_profile_sensor_data)
        self.pub_pose = self.create_publisher(PoseStamped, "/talon/pose", qos_profile_sensor_data)
        self.pub_odom = self.create_publisher(Odometry, "/talon/odom", qos_profile_sensor_data)
        self.pub_imu = self.create_publisher(Imu, "/talon/imu", qos_profile_sensor_data)
        self.pub_gps = self.create_publisher(NavSatFix, "/talon/gps/fix", qos_profile_sensor_data)
        self.pub_baro = self.create_publisher(FluidPressure, "/talon/baro/pressure", qos_profile_sensor_data)
        self.pub_mag = self.create_publisher(MagneticField, "/talon/mag", qos_profile_sensor_data)
        self.pub_ias = (
            self.create_publisher(Float32, "/talon/airspeed", qos_profile_sensor_data)
            if self.enable_pitot else None
        )
        self.pub_sensors_json = self.create_publisher(String, "/talon/sensors_json", 10)
        self.pub_tel = self.create_publisher(String, "/talon/telemetry_json", 10)

        self.stop_evt = threading.Event()
        self.cam_thread = threading.Thread(target=self._camera_loop, daemon=True)
        self.tel_thread = threading.Thread(target=self._telemetry_loop, daemon=True)
        self.cam_thread.start()
        self.tel_thread.start()

        self.get_logger().info(
            f"talon_unreal_bridge started | tcp cam={self.unreal_host}:{self.cam_port} | "
            f"udp tel=0.0.0.0:{self.tel_port} | sensor_noise={enable_noise} (seed={noise_seed}) | "
            f"pitot={self.enable_pitot}"
        )

    def _camera_loop(self):
        while not self.stop_evt.is_set() and rclpy.ok():
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sock.settimeout(3.0)
            try:
                sock.connect((self.unreal_host, self.cam_port))
                sock.settimeout(3.0)
                self.get_logger().info(f"connected to unreal tcp camera {self.unreal_host}:{self.cam_port}")
                while not self.stop_evt.is_set() and rclpy.ok():
                    hdr = recv_exact(sock, HEADER_SIZE)
                    magic, seq, ts, w, h, jpeg_size, flags = struct.unpack(HEADER_FMT, hdr)
                    if magic != b"TJPG" or jpeg_size == 0 or jpeg_size > 10 * 1024 * 1024:
                        raise ValueError("invalid tjpg frame header")
                    jpeg_bytes = recv_exact(sock, jpeg_size)

                    stamp = self.get_clock().now().to_msg()
                    msg = CompressedImage()
                    msg.header.stamp = stamp
                    msg.header.frame_id = self.camera_frame_id
                    msg.format = "jpeg"
                    msg.data = list(jpeg_bytes)
                    self.pub_img.publish(msg)
                    self.pub_info.publish(make_imx477_camera_info(w, h, stamp, self.camera_frame_id))
            except Exception as exc:
                self.get_logger().warn(f"tcp camera reconnecting ({exc})")
                time.sleep(1.0)
            finally:
                sock.close()

    def _telemetry_loop(self):
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind(("0.0.0.0", self.tel_port))
        sock.settimeout(0.25)
        try:
            while not self.stop_evt.is_set() and rclpy.ok():
                try:
                    data, _ = sock.recvfrom(8192)
                except socket.timeout:
                    continue
                raw = data.decode("utf-8", errors="ignore")
                self.pub_tel.publish(String(data=raw))
                try:
                    pkt = json.loads(raw)
                    self._publish_state_and_sensors(pkt)
                except Exception as exc:
                    self.get_logger().debug(f"telemetry parse error: {exc}")
        finally:
            sock.close()

    def _publish_state_and_sensors(self, pkt: dict):
        stamp = self.get_clock().now().to_msg()
        s = extract_canonical_state(pkt)
        sens = self.sensors.sample(pkt)

        # REP-103 ENU world position (+X East, +Y North, +Z Up) & FLU orientation
        qx, qy, qz, qw = ned_attitude_to_enu_flu_quat(s["roll_deg"], s["pitch_deg"], s["yaw_deg"])

        # 1. Ground-truth PoseStamped (/talon/pose)
        pose = PoseStamped()
        pose.header.stamp = stamp
        pose.header.frame_id = self.world_frame_id
        pose.pose.position.x = s["east_m"]
        pose.pose.position.y = s["north_m"]
        pose.pose.position.z = s["alt_agl_m"]
        pose.pose.orientation.x = qx
        pose.pose.orientation.y = qy
        pose.pose.orientation.z = qz
        pose.pose.orientation.w = qw
        self.pub_pose.publish(pose)

        # 2. Ground-truth Odometry (/talon/odom): ENU pose + FLU body linear & angular velocity
        odom = Odometry()
        odom.header.stamp = stamp
        odom.header.frame_id = self.world_frame_id
        odom.child_frame_id = self.body_frame_id
        odom.pose.pose = pose.pose
        odom.twist.twist.linear.x = s["u_mps"]
        odom.twist.twist.linear.y = -s["v_mps"]
        odom.twist.twist.linear.z = -s["w_mps"]
        odom.twist.twist.angular.x = s["p_dps"] * DEG_TO_RAD
        odom.twist.twist.angular.y = -s["q_dps"] * DEG_TO_RAD
        odom.twist.twist.angular.z = -s["r_dps"] * DEG_TO_RAD
        self.pub_odom.publish(odom)

        # 3. Synthetic IMU (/talon/imu, REP-103 FLU)
        imu = Imu()
        imu.header.stamp = stamp
        imu.header.frame_id = self.body_frame_id
        imu.orientation.x = qx
        imu.orientation.y = qy
        imu.orientation.z = qz
        imu.orientation.w = qw
        imu_flu = sens["imu_flu"]
        imu.angular_velocity.x = imu_flu["gx_rads"]
        imu.angular_velocity.y = imu_flu["gy_rads"]
        imu.angular_velocity.z = imu_flu["gz_rads"]
        imu.linear_acceleration.x = imu_flu["ax_mps2"]
        imu.linear_acceleration.y = imu_flu["ay_mps2"]
        imu.linear_acceleration.z = imu_flu["az_mps2"]
        g_var = self.sensor_cfg.gyro_noise_rads ** 2
        a_var = self.sensor_cfg.accel_noise_mps2 ** 2
        imu.orientation_covariance = [0.001, 0.0, 0.0, 0.0, 0.001, 0.0, 0.0, 0.0, 0.003]
        imu.angular_velocity_covariance = [g_var, 0.0, 0.0, 0.0, g_var, 0.0, 0.0, 0.0, g_var]
        imu.linear_acceleration_covariance = [a_var, 0.0, 0.0, 0.0, a_var, 0.0, 0.0, 0.0, a_var]
        self.pub_imu.publish(imu)

        # 4. Synthetic GNSS / GPS (/talon/gps/fix)
        gps_msg = NavSatFix()
        gps_msg.header.stamp = stamp
        gps_msg.header.frame_id = self.body_frame_id
        gps_msg.status.status = NavSatStatus.STATUS_FIX
        gps_msg.status.service = NavSatStatus.SERVICE_GPS
        gps = sens["gps"]
        gps_msg.latitude = gps["lat_deg"]
        gps_msg.longitude = gps["lon_deg"]
        gps_msg.altitude = gps["alt_msl_m"]
        h_var = self.sensor_cfg.gps_horiz_sigma_m ** 2
        v_var = self.sensor_cfg.gps_vert_sigma_m ** 2
        gps_msg.position_covariance = [h_var, 0.0, 0.0, 0.0, h_var, 0.0, 0.0, 0.0, v_var]
        gps_msg.position_covariance_type = NavSatFix.COVARIANCE_TYPE_DIAGONAL_KNOWN
        self.pub_gps.publish(gps_msg)

        # 5. Synthetic Barometer (/talon/baro/pressure)
        baro = FluidPressure()
        baro.header.stamp = stamp
        baro.header.frame_id = self.body_frame_id
        baro.fluid_pressure = sens["baro"]["pressure_pa"]
        baro.variance = self.sensor_cfg.baro_noise_pa ** 2
        self.pub_baro.publish(baro)

        # 6. Synthetic Magnetometer (/talon/mag, FLU Tesla)
        mag = MagneticField()
        mag.header.stamp = stamp
        mag.header.frame_id = self.body_frame_id
        mag_flu = sens["mag_flu"]
        mag.magnetic_field.x = mag_flu["bx_t"]
        mag.magnetic_field.y = mag_flu["by_t"]
        mag.magnetic_field.z = mag_flu["bz_t"]
        m_var = self.sensor_cfg.mag_noise_tesla ** 2
        mag.magnetic_field_covariance = [m_var, 0.0, 0.0, 0.0, m_var, 0.0, 0.0, 0.0, m_var]
        self.pub_mag.publish(mag)

        # 7. Optional Pitot Airspeed (/talon/airspeed) & full sensors JSON
        if self.pub_ias is not None and "pitot" in sens:
            self.pub_ias.publish(Float32(data=float(sens["pitot"]["ias_mps"])))
        self.pub_sensors_json.publish(String(data=json.dumps(sens, separators=(",", ":"))))

    def destroy_node(self):
        self.stop_evt.set()
        super().destroy_node()


def main():
    rclpy.init()
    node = TalonUnrealBridgeNode()
    try:
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == "__main__":
    main()
