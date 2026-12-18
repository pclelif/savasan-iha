"""
talon 1400 — ros 2 bridge node (unreal engine 5.7 -> ros 2 humble / jazzy)

receives:
  - primary: rtp/udp h.264 camera stream from unreal (default 0.0.0.0:5600, RFC 6184 PT=96)
  - legacy:  tcp jpeg camera stream from unreal (optional: -p camera_transport:=tcp_jpeg, port 5510)
  - udp json 6-dof flight telemetry from unreal (default 0.0.0.0:5506)

publishes (all camera + standard REP-103 ENU/FLU sensor & state topics):
  - /camera/image_raw             (sensor_msgs/msg/Image, bgr8 — primary decoded stream in rtp_h264 mode)
  - /camera/image_raw/compressed  (sensor_msgs/msg/CompressedImage, jpeg — auto-encoded when subscribed, e.g. rqt_image_view)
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

run on ubuntu 24.04 ros 2 jazzy vm (VirtualBox Host-Only 192.168.56.101):
  python3 Sim/ros2_unreal_bridge_node.py --ros-args -p camera_transport:=rtp_h264 -p rtp_port:=5600 -p tel_port:=5506

legacy tcp jpeg fallback:
  python3 Sim/ros2_unreal_bridge_node.py --ros-args -p camera_transport:=tcp_jpeg -p unreal_host:=192.168.56.1 -p cam_port:=5510 -p tel_port:=5506
"""
from array import array
import json
import math
import os
import socket
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rtp_camera_receiver import RtpH264Receiver, encode_bgr_to_jpeg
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
from rclpy.qos import HistoryPolicy, QoSProfile, ReliabilityPolicy, qos_profile_sensor_data
from sensor_msgs.msg import (
    CameraInfo,
    CompressedImage,
    FluidPressure,
    Image,
    Imu,
    MagneticField,
    NavSatFix,
    NavSatStatus,
)
from std_msgs.msg import Float32, String

HEADER_FMT = "!4sIdHHII"
HEADER_SIZE = struct.calcsize(HEADER_FMT)  # 28 bytes
DEG_TO_RAD = math.pi / 180.0


def _bytes_to_uint8_array(data: bytes) -> array:
    return array("B", data)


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
        # Camera transport parameters (default: low-latency H.264 RTP/UDP on port 5600)
        self.declare_parameter("camera_transport", "rtp_h264")  # "rtp_h264" or "tcp_jpeg"
        self.declare_parameter("rtp_port", 5600)
        self.declare_parameter("rtp_bind", "0.0.0.0")
        self.declare_parameter("rtp_payload_type", 96)
        self.declare_parameter("rtp_jitter_ms", 15)
        self.declare_parameter("rtp_decoder", "auto")  # "auto", "gi", "gst-cli", "ffmpeg"
        self.declare_parameter("rtp_width", 640)
        self.declare_parameter("rtp_height", 480)
        self.declare_parameter("publish_raw", True)
        # "auto" = only encode/publish /camera/image_raw/compressed when someone subscribes (e.g. rqt_image_view)
        self.declare_parameter("compressed_mode", "auto")  # "auto", "always", "never"
        self.declare_parameter("compressed_jpeg_quality", 85)

        # Legacy TCP JPEG parameters (used when camera_transport == "tcp_jpeg")
        self.declare_parameter("unreal_host", "192.168.56.1")
        self.declare_parameter("cam_port", 5510)

        # Telemetry & frames
        self.declare_parameter("tel_port", 5506)
        self.declare_parameter("camera_frame_id", "imx477_camera_optical_frame")
        self.declare_parameter("world_frame_id", "odom")
        self.declare_parameter("body_frame_id", "base_link")
        self.declare_parameter("enable_sensor_noise", True)
        self.declare_parameter("enable_pitot", False)
        self.declare_parameter("sensor_noise_seed", 42)

        self.camera_transport = self.get_parameter("camera_transport").get_parameter_value().string_value.strip().lower()
        self.rtp_port = self.get_parameter("rtp_port").get_parameter_value().integer_value
        self.rtp_bind = self.get_parameter("rtp_bind").get_parameter_value().string_value
        self.rtp_payload_type = self.get_parameter("rtp_payload_type").get_parameter_value().integer_value
        self.rtp_jitter_ms = self.get_parameter("rtp_jitter_ms").get_parameter_value().integer_value
        self.rtp_decoder = self.get_parameter("rtp_decoder").get_parameter_value().string_value
        self.rtp_width = self.get_parameter("rtp_width").get_parameter_value().integer_value
        self.rtp_height = self.get_parameter("rtp_height").get_parameter_value().integer_value
        self.publish_raw = self.get_parameter("publish_raw").get_parameter_value().bool_value
        self.compressed_mode = self.get_parameter("compressed_mode").get_parameter_value().string_value.strip().lower()
        self.compressed_jpeg_quality = self.get_parameter("compressed_jpeg_quality").get_parameter_value().integer_value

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

        # Latest-frame-only QoS for camera topics to prevent DDS queue buildup
        cam_qos = QoSProfile(
            reliability=ReliabilityPolicy.BEST_EFFORT,
            history=HistoryPolicy.KEEP_LAST,
            depth=1,
        )
        self.pub_img_raw = self.create_publisher(Image, "/camera/image_raw", cam_qos)
        self.pub_img = self.create_publisher(CompressedImage, "/camera/image_raw/compressed", cam_qos)
        self.pub_info = self.create_publisher(CameraInfo, "/camera/camera_info", cam_qos)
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
        self._warned_no_jpeg_encoder = False
        self._comp_cond = threading.Condition()
        self._comp_pending = None  # (w, h, bgr_bytes, stamp)
        self._comp_stats_lock = threading.Lock()
        self._comp_frames_win = 0
        self._comp_ms_sum = 0.0
        self._camera_info_cache = {}  # (w, h) -> CameraInfo template

        cam_target = self._camera_loop_tcp if self.camera_transport in ("tcp", "tcp_jpeg") else self._camera_loop_rtp
        self.cam_thread = threading.Thread(target=cam_target, daemon=True)
        self.comp_thread = threading.Thread(target=self._compressed_loop, daemon=True)
        self.tel_thread = threading.Thread(target=self._telemetry_loop, daemon=True)
        self.cam_thread.start()
        self.comp_thread.start()
        self.tel_thread.start()

        if self.camera_transport in ("tcp", "tcp_jpeg"):
            cam_desc = f"tcp_jpeg={self.unreal_host}:{self.cam_port}"
        else:
            cam_desc = (
                f"rtp_h264={self.rtp_bind}:{self.rtp_port} (pt={self.rtp_payload_type}, "
                f"jitter={self.rtp_jitter_ms}ms, decoder={self.rtp_decoder}, "
                f"raw={self.publish_raw}, compressed={self.compressed_mode})"
            )
        self.get_logger().info(
            f"talon_unreal_bridge started | cam={cam_desc} | "
            f"udp tel=0.0.0.0:{self.tel_port} | sensor_noise={enable_noise} (seed={noise_seed}) | "
            f"pitot={self.enable_pitot}"
        )

    def _should_publish_compressed(self) -> bool:
        if self.compressed_mode == "always":
            return True
        if self.compressed_mode == "never":
            return False
        return self.pub_img.get_subscription_count() > 0

    def _get_camera_info_msg(self, w: int, h: int, stamp) -> CameraInfo:
        info = self._camera_info_cache.get((w, h))
        if info is None:
            info = make_imx477_camera_info(w, h, stamp, self.camera_frame_id)
            self._camera_info_cache[(w, h)] = info
        else:
            info.header.stamp = stamp
        return info

    def _enqueue_compressed_frame(self, w: int, h: int, bgr_bytes: bytes, stamp) -> None:
        with self._comp_cond:
            self._comp_pending = (w, h, bgr_bytes, stamp)
            self._comp_cond.notify()

    def _compressed_loop(self):
        comp_msg = CompressedImage()
        comp_msg.header.frame_id = self.camera_frame_id
        comp_msg.format = "jpeg"
        while not self.stop_evt.is_set() and rclpy.ok():
            with self._comp_cond:
                while self._comp_pending is None and not self.stop_evt.is_set():
                    self._comp_cond.wait(timeout=0.25)
                if self.stop_evt.is_set() or not rclpy.ok():
                    break
                item = self._comp_pending
                self._comp_pending = None

            if item is None:
                continue
            w, h, bgr_bytes, stamp = item
            t0 = time.perf_counter()
            jpeg_bytes = encode_bgr_to_jpeg(bgr_bytes, w, h, self.compressed_jpeg_quality)
            if jpeg_bytes:
                comp_msg.header.stamp = stamp
                comp_msg.data = _bytes_to_uint8_array(jpeg_bytes)
                self.pub_img.publish(comp_msg)
                dt_ms = (time.perf_counter() - t0) * 1000.0
                with self._comp_stats_lock:
                    self._comp_frames_win += 1
                    self._comp_ms_sum += dt_ms
            elif not self._warned_no_jpeg_encoder:
                self.get_logger().warn(
                    "Cannot publish /camera/image_raw/compressed: neither OpenCV (cv2) nor Pillow is installed."
                )
                self._warned_no_jpeg_encoder = True

    def _camera_loop_rtp(self):
        receiver = RtpH264Receiver(
            port=self.rtp_port,
            bind_address=self.rtp_bind,
            payload_type=self.rtp_payload_type,
            jitter_ms=self.rtp_jitter_ms,
            decoder=self.rtp_decoder,
            expected_width=self.rtp_width,
            expected_height=self.rtp_height,
            logger=self.get_logger(),
        )
        raw_msg = Image()
        raw_msg.header.frame_id = self.camera_frame_id
        raw_msg.encoding = "bgr8"
        raw_msg.is_bigendian = 0

        stats_t0 = time.perf_counter()
        rx_frames_win = 0
        raw_pub_ms_sum = 0.0
        last_w = 0
        last_h = 0

        while not self.stop_evt.is_set() and rclpy.ok():
            try:
                for w, h, bgr_bytes in receiver.iter_frames(self.stop_evt):
                    if self.stop_evt.is_set() or not rclpy.ok():
                        break
                    stamp = self.get_clock().now().to_msg()
                    last_w, last_h = w, h

                    if self.publish_raw:
                        t_pub0 = time.perf_counter()
                        raw_msg.header.stamp = stamp
                        raw_msg.height = h
                        raw_msg.width = w
                        raw_msg.step = w * 3
                        raw_msg.data = _bytes_to_uint8_array(bgr_bytes)
                        self.pub_img_raw.publish(raw_msg)
                        raw_pub_ms_sum += (time.perf_counter() - t_pub0) * 1000.0

                    if self._should_publish_compressed():
                        self._enqueue_compressed_frame(w, h, bgr_bytes, stamp)

                    self.pub_info.publish(self._get_camera_info_msg(w, h, stamp))
                    rx_frames_win += 1

                    now = time.perf_counter()
                    elapsed = now - stats_t0
                    if elapsed >= 5.0:
                        rx_fps = rx_frames_win / elapsed
                        avg_raw_ms = raw_pub_ms_sum / max(1, rx_frames_win)
                        with self._comp_stats_lock:
                            comp_frames = self._comp_frames_win
                            comp_ms_sum = self._comp_ms_sum
                            self._comp_frames_win = 0
                            self._comp_ms_sum = 0.0
                        comp_fps = comp_frames / elapsed
                        avg_comp_ms = comp_ms_sum / max(1, comp_frames) if comp_frames > 0 else 0.0
                        self.get_logger().info(
                            f"[cam-stats] backend={receiver.active_backend} | {last_w}x{last_h} | "
                            f"rx={rx_fps:.1f} fps | raw_pub={avg_raw_ms:.1f} ms (subs={self.pub_img_raw.get_subscription_count()}) | "
                            f"comp={comp_fps:.1f} fps/{avg_comp_ms:.1f} ms (subs={self.pub_img.get_subscription_count()})"
                        )
                        stats_t0 = now
                        rx_frames_win = 0
                        raw_pub_ms_sum = 0.0
            except Exception as exc:
                if not self.stop_evt.is_set() and rclpy.ok():
                    self.get_logger().warn(f"rtp h.264 camera receiver restarting ({exc})")
                    time.sleep(1.5)

    def _camera_loop_tcp(self):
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
                    msg.data = _bytes_to_uint8_array(jpeg_bytes)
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
        with self._comp_cond:
            self._comp_cond.notify_all()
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
