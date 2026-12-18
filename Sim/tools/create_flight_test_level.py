"""
Create /Game/Talon1400/L_FlightTest - Live JSBSim 6-DoF Flight Simulation Arena in UE 5.7.
- Preserves L_TalonTest, L_CameraTest, BP_Talon1400, and BP_IMX477CameraRig untouched.
- Builds a 4 km x 4 km glare-free flight test arena with 20m/100m analytic AA ground grid,
  catapult launch strip & rail (+12 deg, 2.0 m release height), and aerial spatial reference markers.
- Wires ATalonFlightBridgeActor (UDP port 5505) to BP_Talon1400 and trailing Chase Camera.
- Keeps IMX477 Nose Camera Rig (-10 deg pitch, 118 deg HFOV, <16% barrel distortion) attached to nose
  and C-key smooth arc transition active between Chase Cam and Nose Cam.
"""
import os
import json
import traceback
import unreal

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC_LEVEL = "/Game/Talon1400/L_CameraTest"
LEVEL = "/Game/Talon1400/L_FlightTest"
MAT_DIR = "/Game/Talon1400/Materials"
GRID_M_PATH = MAT_DIR + "/M_CameraRange_GroundGrid"
ARENA_GRID_MI_PATH = MAT_DIR + "/MI_FlightArena_GroundGrid"
OUT_DIR = os.path.join(ROOT, "Saved", "FlightTestBuild")
REPORT = os.path.join(OUT_DIR, "CreateFlightTestLevel.txt")
SHOT_DIR = os.path.join(OUT_DIR, "screenshots")
os.makedirs(SHOT_DIR, exist_ok=True)

lines = []
def log(msg):
    s = str(msg)
    lines.append(s)
    unreal.log("FLIGHT_TEST_BUILD " + s)

def hex_linear(code):
    vals = [int(code[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    lin = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in vals]
    return unreal.LinearColor(lin[0], lin[1], lin[2], 1.0)

def get_or_create_arena_grid_mi():
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    parent_mat = unreal.EditorAssetLibrary.load_asset(GRID_M_PATH)
    if parent_mat is None:
        raise RuntimeError("Missing parent material: " + GRID_M_PATH)
    if unreal.EditorAssetLibrary.does_asset_exist(ARENA_GRID_MI_PATH):
        mi = unreal.EditorAssetLibrary.load_asset(ARENA_GRID_MI_PATH)
    else:
        mi = asset_tools.create_asset(
            "MI_FlightArena_GroundGrid", MAT_DIR,
            unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew()
        )
    mel.set_material_instance_parent(mi, parent_mat)
    # Calm neutral grey ground with subtle 20m minor / 100m major gridlines visible from 50-100m AGL
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("BaseColor"), hex_linear("8A9099"))
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("MinorLineColor"), hex_linear("808791"))
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("MajorLineColor"), hex_linear("707884"))
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("MinorSpacing"), 2000.0)   # 20 m
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("MajorSpacing"), 10000.0)  # 100 m
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("FadeStart"), 25000.0)     # 250 m
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("FadeEnd"), 140000.0)      # 1.4 km
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Roughness"), 0.94)
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Specular"), 0.08)
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Metallic"), 0.0)
    unreal.EditorAssetLibrary.save_loaded_asset(mi, False)
    log("Saved MI_FlightArena_GroundGrid (20m/100m AA flight arena grid)")
    return mi

def spawn_box(actor_sub, label, loc, rot, scale, mat, cast_shadow=True):
    cube_mesh = unreal.load_asset("/Engine/BasicShapes/Cube")
    a = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, loc, rot)
    a.set_actor_label(label)
    a.set_actor_scale3d(scale)
    smc = a.get_component_by_class(unreal.StaticMeshComponent)
    smc.set_editor_property("static_mesh", cube_mesh)
    if mat:
        smc.set_material(0, mat)
    smc.set_editor_property("cast_shadow", cast_shadow)
    return a

def spawn_cyl(actor_sub, label, loc, rot, scale, mat, cast_shadow=True):
    cyl_mesh = unreal.load_asset("/Engine/BasicShapes/Cylinder")
    a = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, loc, rot)
    a.set_actor_label(label)
    a.set_actor_scale3d(scale)
    smc = a.get_component_by_class(unreal.StaticMeshComponent)
    smc.set_editor_property("static_mesh", cyl_mesh)
    if mat:
        smc.set_material(0, mat)
    smc.set_editor_property("cast_shadow", cast_shadow)
    return a

try:
    if not unreal.EditorAssetLibrary.does_asset_exist(SRC_LEVEL):
        raise RuntimeError("Missing source level: " + SRC_LEVEL)

    arena_grid_mi = get_or_create_arena_grid_mi()
    orange_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_ControlSurface")
    dark_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Motor")
    asphalt_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_CameraRange_Asphalt")
    marking_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_CameraRange_Marking")
    white_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Fuselage")

    # Create matte medium-dark asphalt runway material (never metallic/pitch-black!)
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    runway_mi_path = MAT_DIR + "/MI_FlightArena_Runway"
    if unreal.EditorAssetLibrary.does_asset_exist(runway_mi_path):
        runway_mi = unreal.EditorAssetLibrary.load_asset(runway_mi_path)
    else:
        runway_mi = asset_tools.create_asset(
            "MI_FlightArena_Runway", MAT_DIR,
            unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew()
        )
    mel.set_material_instance_parent(runway_mi, unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/M_Talon_Master"))
    mel.set_material_instance_vector_parameter_value(runway_mi, unreal.Name("BaseColor"), hex_linear("585F6A"))
    mel.set_material_instance_scalar_parameter_value(runway_mi, unreal.Name("Roughness"), 0.92)
    mel.set_material_instance_scalar_parameter_value(runway_mi, unreal.Name("Metallic"), 0.0)
    unreal.EditorAssetLibrary.save_loaded_asset(runway_mi, False)
    log("Saved MI_FlightArena_Runway (matte medium-dark runway asphalt #585F6A)")

    # Load L_CameraTest in memory, transform into L_FlightTest, and Save-As to LEVEL
    # (avoids duplicate_asset UWorld leak and never modifies L_CameraTest on disk)
    world = unreal.EditorLoadingAndSavingUtils.load_map(SRC_LEVEL)
    if not world:
        raise RuntimeError("Failed to load source level " + SRC_LEVEL)
    log("Loaded L_CameraTest in memory as clean template (will save-as L_FlightTest)")

    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actors = list(actor_sub.get_all_level_actors())

    # Remove close-range camera calibration targets & markers from L_FlightTest
    keep_exact = {
        "Talon 1400",
        "IMX477 Nose Camera Rig",
        "IMX477 Active Player Camera",
        "Camera Test Floor",
        "Camera Test Directional Light",
    }
    keep_classes = (
        unreal.SkyAtmosphere,
        unreal.SkyLight,
        unreal.ExponentialHeightFog,
        unreal.PostProcessVolume,
        unreal.PlayerStart,
    )
    aircraft = None
    nose_rig = None
    nose_player_cam = None
    chase_cam = None
    floor = None
    removed_count = 0

    for a in actors:
        lbl = a.get_actor_label()
        if lbl == "Talon 1400":
            aircraft = a
            continue
        if lbl == "IMX477 Nose Camera Rig":
            nose_rig = a
            continue
        if lbl == "IMX477 Active Player Camera" or a.actor_has_tag(unreal.Name("NoseCameraView")):
            nose_player_cam = a
            continue
        if a.actor_has_tag(unreal.Name("TalonExternalView")):
            chase_cam = a
            continue
        if lbl == "Camera Test Floor":
            floor = a
            continue
        if isinstance(a, keep_classes) or lbl in keep_exact:
            continue
        # Keep WorldSettings / Brush / Navigation internal actors
        cls_name = a.get_class().get_name()
        if cls_name in ("WorldSettings", "Brush", "DefaultPhysicsVolume", "GameplayDebuggerCategoryReplicator"):
            continue
        actor_sub.destroy_actor(a)
        removed_count += 1

    log(f"Cleaned {removed_count} camera-range actors from L_FlightTest")
    if not aircraft or not nose_rig or not nose_player_cam or not floor:
        raise RuntimeError(f"Missing required actors: aircraft={aircraft}, nose_rig={nose_rig}, nose_cam={nose_player_cam}, floor={floor}")

    # Expand ground plane to 4 km x 4 km flight arena (BasicShapes/Plane = 100 cm -> scale 4000 = 4 km)
    floor.set_actor_label("Flight Arena Ground 4km")
    floor.set_actor_location(unreal.Vector(0.0, 0.0, 0.0), False, False)
    floor.set_actor_scale3d(unreal.Vector(4000.0, 4000.0, 1.0))
    floor_smc = floor.get_component_by_class(unreal.StaticMeshComponent)
    floor_smc.set_material(0, arena_grid_mi)
    log("Configured Flight Arena Ground (4 km x 4 km, MI_FlightArena_GroundGrid)")

    # Stretch ExponentialHeightFog distance for open aerial visibility
    for a in actor_sub.get_all_level_actors():
        if isinstance(a, unreal.ExponentialHeightFog):
            fc = a.get_component_by_class(unreal.ExponentialHeightFogComponent)
            fc.set_editor_property("fog_density", 0.00018)
            fc.set_editor_property("start_distance", 25000.0)
            fc.set_editor_property("fog_max_opacity", 0.72)
            log("Tuned ExponentialHeightFog for 2+ km aerial flight visibility")

    # Place Talon 1400 on Catapult Standby Pose (0, 0, 200 cm, Pitch +12 deg)
    standby_loc = unreal.Vector(0.0, 0.0, 200.0)
    standby_rot = unreal.Rotator(pitch=12.0, yaw=0.0, roll=0.0)
    aircraft.set_actor_location_and_rotation(standby_loc, standby_rot, False, False)
    log("Placed Talon 1400 at catapult rail standby pose (0, 0, 200 cm; Pitch +12 deg)")

    # Verify UE Roll sign convention explicitly in logs
    r_test = unreal.MathLibrary.get_right_vector(unreal.Rotator(pitch=0.0, yaw=0.0, roll=30.0))
    log(f"UE Roll(+30) right_vector = ({r_test.x:.4f}, {r_test.y:.4f}, {r_test.z:.4f}) (negative Z confirms +Roll = right wing down)")

    # Build Runway Launch Strip (-20 m to +180 m along +X North, 14 m wide) in clean matte tarmac
    spawn_box(actor_sub, "Runway Launch Strip", unreal.Vector(8000.0, 0.0, 0.6),
              unreal.Rotator(0, 0, 0), unreal.Vector(200.0, 14.0, 0.015), runway_mi, False)
    # Runway side edge lines
    for sy in (-660.0, 660.0):
        spawn_box(actor_sub, f"Runway Edge Y{int(sy)}", unreal.Vector(8000.0, sy, 1.5),
                  unreal.Rotator(0, 0, 0), unreal.Vector(200.0, 0.22, 0.01), marking_mi, False)
    # Runway centerline dashes every 20 m
    for mx in range(10, 180, 20):
        spawn_box(actor_sub, f"Runway Centerline {mx}m", unreal.Vector(mx * 100.0, 0.0, 1.8),
                  unreal.Rotator(0, 0, 0), unreal.Vector(8.0, 0.28, 0.01), marking_mi, False)
    # Talon-orange launch threshold bars at X=0
    for sy in (-450.0, 450.0):
        spawn_box(actor_sub, f"Launch Marker Y{int(sy)}", unreal.Vector(0.0, sy, 2.0),
                  unreal.Rotator(0, 0, 0), unreal.Vector(1.8, 2.2, 0.02), orange_mi, False)

    # Build Compact Under-Belly Catapult Launch Rail (+12 deg incline, 2.0 m release height, X = -120..+35 cm so nose cam view stays 100% clear!)
    spawn_box(actor_sub, "Catapult Rail Beam", unreal.Vector(-42.0, 0.0, 168.0),
              unreal.Rotator(pitch=12.0, yaw=0.0, roll=0.0), unreal.Vector(1.65, 0.14, 0.09), dark_mi, True)
    spawn_box(actor_sub, "Catapult Rail Accent", unreal.Vector(-42.0, 0.0, 173.0),
              unreal.Rotator(pitch=12.0, yaw=0.0, roll=0.0), unreal.Vector(1.60, 0.05, 0.025), orange_mi, False)
    # Front and rear tripod support legs (kept cleanly behind X=+25 cm, reaching ground Z=0)
    spawn_cyl(actor_sub, "Catapult Support Front", unreal.Vector(24.0, 0.0, 91.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.08, 0.08, 1.82), dark_mi, True)
    spawn_cyl(actor_sub, "Catapult Support Rear", unreal.Vector(-108.0, 0.0, 77.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.08, 0.08, 1.54), dark_mi, True)

    # Spatial Flight Reference Pylons (for crisp speed, altitude & turn perception in Nose & Chase views)
    pylon_coords = [
        ("Ref Pylon N150 L",  15000.0, -3500.0, 18.0),
        ("Ref Pylon N150 R",  15000.0,  3500.0, 18.0),
        ("Ref Pylon N350 L",  35000.0, -4500.0, 28.0),
        ("Ref Pylon N350 R",  35000.0,  4500.0, 28.0),
        ("Ref Pylon N600 C",  60000.0,     0.0, 35.0),
        ("Ref Pylon NE450",   45000.0, 25000.0, 32.0),
        ("Ref Pylon E300",    20000.0, 30000.0, 26.0),
        ("Ref Pylon NW450",   45000.0,-25000.0, 32.0),
    ]
    for plabel, px, py, height_m in pylon_coords:
        h_cm = height_m * 100.0
        spawn_cyl(actor_sub, plabel, unreal.Vector(px, py, h_cm * 0.5),
                  unreal.Rotator(0, 0, 0), unreal.Vector(1.4, 1.4, height_m), white_mi, True)
        # Orange top beacon band for clear visual reference from 50m AGL
        spawn_cyl(actor_sub, plabel + " Cap", unreal.Vector(px, py, h_cm + 150.0),
                  unreal.Rotator(0, 0, 0), unreal.Vector(1.7, 1.7, 3.0), orange_mi, False)

    # Configure Trailing Chase Camera (auto-active on PIE start; press C for smooth transition to IMX477 Nose Cam)
    if chase_cam is None:
        chase_cam = actor_sub.spawn_actor_from_class(unreal.CameraActor, unreal.Vector(-340.0, 0.0, 305.0), unreal.Rotator(0, 0, 0))
        chase_cam.set_actor_label("Flight Chase Camera")
        chase_cam.set_editor_property("tags", [unreal.Name("TalonExternalView")])
    else:
        chase_cam.set_actor_label("Flight Chase Camera")
    chase_loc = unreal.Vector(-340.0, 0.0, 305.0)
    chase_target = unreal.Vector(90.0, 0.0, 212.0)
    chase_rot = unreal.MathLibrary.find_look_at_rotation(chase_loc, chase_target)
    chase_cam.set_actor_location_and_rotation(chase_loc, chase_rot, False, False)
    chase_cam_comp = chase_cam.get_component_by_class(unreal.CameraComponent)
    if chase_cam_comp:
        chase_cam_comp.set_editor_property("field_of_view", 65.0)
        chase_cam_comp.set_editor_property("constrain_aspect_ratio", False)
    chase_cam.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.DISABLED)

    # Start L_FlightTest directly in IMX477 Nose Camera (pressing C toggles to Chase Cam)
    nose_player_cam.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.PLAYER0)
    nose_tags = list(nose_player_cam.get_editor_property("tags"))
    if unreal.Name("NoseCameraView") not in nose_tags:
        nose_tags.append(unreal.Name("NoseCameraView"))
        nose_player_cam.set_editor_property("tags", nose_tags)
    log(f"Activated IMX477 Nose Camera as Player0 default (attached to: {nose_player_cam.get_attach_parent_actor().get_actor_label() if nose_player_cam.get_attach_parent_actor() else 'NONE'})")

    # Hide flight HUD by default on L_FlightTest (press H anytime to toggle HUD on/off)
    controls_comp = aircraft.get_component_by_class(unreal.TalonControlsComponent)
    if controls_comp:
        controls_comp.set_editor_property("show_on_screen_status", False)
        log("Set L_FlightTest HUD hidden by default (press H to toggle)")

    # Spawn ATalonFlightBridgeActor and wire it to Talon 1400 + Flight Chase Camera
    bridge_cls = unreal.TalonFlightBridgeActor
    bridge = actor_sub.spawn_actor_from_class(bridge_cls, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0, 0, 0))
    bridge.set_actor_label("JSBSim Flight Bridge (UDP 5505 -> ROS2 5506)")
    bridge.set_editor_property("listen_port", 5505)
    bridge.set_editor_property("bind_localhost_only", False)
    bridge.set_editor_property("origin_world_cm", unreal.Vector(0.0, 0.0, 0.0))
    bridge.set_editor_property("standby_alt_cm", 200.0)
    bridge.set_editor_property("standby_pitch_deg", 12.0)
    bridge.set_editor_property("enable_ros_telemetry_out", True)
    bridge.set_editor_property("ros_telemetry_target_ip", "192.168.56.101")
    bridge.set_editor_property("ros_telemetry_target_port", 5506)
    bridge.set_editor_property("ros_telemetry_rate_hz", 50.0)
    bridge.set_editor_property("ros_telemetry_use_enu", False)
    bridge.set_editor_property("target_aircraft", aircraft)
    bridge.set_editor_property("chase_camera_actor", chase_cam)
    log("Spawned & wired ATalonFlightBridgeActor (UDP 0.0.0.0:5505 in -> 192.168.56.101:5506 out)")

    # Create/update a 640x480 (4:3) stream target (1:1 pixel match for YOLO 640x640 letterbox).
    # ATalonCameraStreamActor exposes StreamWidth/StreamHeight for live switching (e.g. 640x480, 960x720, 1280x960).
    rt_stream_path = "/Game/Talon1400/RT_IMX477_Stream"
    if unreal.EditorAssetLibrary.does_asset_exist(rt_stream_path):
        rt_stream = unreal.EditorAssetLibrary.load_asset(rt_stream_path)
    else:
        rt_factory = unreal.TextureRenderTargetFactoryNew()
        rt_stream = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            "RT_IMX477_Stream", "/Game/Talon1400", unreal.TextureRenderTarget2D, rt_factory
        )
    rt_stream.set_editor_property("render_target_format", unreal.TextureRenderTargetFormat.RTF_RGBA8)
    rt_stream.set_editor_property("srgb", False)
    rt_stream.set_editor_property("target_gamma", 2.2)
    rt_stream.set_editor_property("size_x", 640)
    rt_stream.set_editor_property("size_y", 480)
    rt_stream.set_editor_property("address_x", unreal.TextureAddress.TA_CLAMP)
    rt_stream.set_editor_property("address_y", unreal.TextureAddress.TA_CLAMP)
    rt_stream.set_editor_property("clear_color", unreal.LinearColor(0.025, 0.025, 0.025, 1.0))
    unreal.EditorAssetLibrary.save_loaded_asset(rt_stream, False)
    log("Configured RT_IMX477_Stream (640x480, RTF_RGBA8, TargetGamma=2.2)")

    # Spawn ATalonCameraStreamActor (Primary: H.264 RTP/UDP 5600 @ 25 FPS 1.5 Mbps; Legacy TCP 5510 passive)
    cam_stream_cls = unreal.TalonCameraStreamActor
    cam_stream = actor_sub.spawn_actor_from_class(cam_stream_cls, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0, 0, 0))
    cam_stream.set_actor_label("IMX477 Camera Stream (RTP H264 5600 / Legacy TCP 5510)")
    cam_stream.set_editor_property("stream_enabled", True)
    cam_stream.set_editor_property("stream_width", 640)
    cam_stream.set_editor_property("stream_height", 480)
    cam_stream.set_editor_property("optimize_scene_capture_show_flags", True)
    cam_stream.set_editor_property("enable_rtp_stream", True)
    cam_stream.set_editor_property("rtp_target_ip", "192.168.56.101")
    cam_stream.set_editor_property("rtp_target_port", 5600)
    cam_stream.set_editor_property("rtp_bitrate_kbps", 1500)
    cam_stream.set_editor_property("enable_tcp_stream", True)
    cam_stream.set_editor_property("listen_port", 5510)
    cam_stream.set_editor_property("bind_localhost_only", False)
    cam_stream.set_editor_property("target_fps", 25.0)
    cam_stream.set_editor_property("jpeg_quality", 60)
    cam_stream.set_editor_property("flight_bridge", bridge)
    cam_stream.set_editor_property("render_target", rt_stream)
    log("Spawned & wired ATalonCameraStreamActor (RTP/UDP H.264 -> 192.168.56.101:5600 @ 25 FPS 1.5 Mbps, Legacy TCP 5510 passive, RT_IMX477_Stream 640x480)")

    # Deterministic API test of ApplyFlightPacketJson -> verify NED->UE transform -> reset to standby
    test_pkt = json.dumps({
        "t": 18.5, "n": 180.0, "e": 25.0, "alt": 50.0,
        "roll": 28.0, "pitch": 3.5, "yaw": 15.0,
        "ias_kmh": 62.8, "vt_mps": 17.44, "nz": 1.15, "alpha": 1.2,
        "rpm": 5195.0, "thr": 0.42, "ail": 0.2, "elev": -0.05, "rud": 0.0,
        "phase": "CRUISE"
    })
    ok = bridge.apply_flight_packet_json(test_pkt)
    moved_loc = aircraft.get_actor_location()
    moved_rot = aircraft.get_actor_rotation()
    log(f"Bridge JSON test ok={ok} | loc=({moved_loc.x:.1f}, {moved_loc.y:.1f}, {moved_loc.z:.1f}) cm | rot=(P={moved_rot.pitch:.1f}, Y={moved_rot.yaw:.1f}, R={moved_rot.roll:.1f})")
    if (not ok) or abs(moved_loc.x - 18000.0) > 1.0 or abs(moved_loc.y - 2500.0) > 1.0 or abs(moved_loc.z - 5000.0) > 1.0:
        raise RuntimeError("Bridge JSON NED->UE transform verification failed!")

    # Reset cleanly back to Catapult Standby Pose before saving the map
    bridge.reset_to_standby_pose()
    final_loc = aircraft.get_actor_location()
    final_rot = aircraft.get_actor_rotation()
    log(f"Reset to catapult standby: loc=({final_loc.x:.1f}, {final_loc.y:.1f}, {final_loc.z:.1f}) cm | rot=(P={final_rot.pitch:.1f}, Y={final_rot.yaw:.1f}, R={final_rot.roll:.1f})")

    # Ensure ALL editor/proxy meshes on nose_rig and nose_player_cam never occlude SceneCapture2D.
    # ATalonCameraStreamActor calls CaptureScene() at TargetFps, so per-frame capture must stay off.
    cap = nose_rig.get_component_by_class(unreal.SceneCaptureComponent2D)
    if cap:
        cap.set_editor_property("texture_target", rt_stream)
        cap.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
        cap.set_editor_property("capture_every_frame", False)
        cap.set_editor_property("capture_on_movement", False)
        cap.set_editor_property("always_persist_rendering_state", False)
        sf_list = [
            unreal.EngineShowFlagsSetting(show_flag_name="AntiAliasing", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="TemporalAA", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="Tonemapper", enabled=True),
            unreal.EngineShowFlagsSetting(show_flag_name="EyeAdaptation", enabled=True),
            unreal.EngineShowFlagsSetting(show_flag_name="PostProcessing", enabled=True),
            unreal.EngineShowFlagsSetting(show_flag_name="MotionBlur", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="Bloom", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="LensFlares", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="AmbientOcclusion", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="ScreenSpaceReflections", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="DepthOfField", enabled=False),
            unreal.EngineShowFlagsSetting(show_flag_name="VolumetricFog", enabled=False),
        ]
        cap.set_editor_property("show_flag_settings", sf_list)
        cap.hide_actor_components(nose_player_cam)
        cap.hide_actor_components(nose_rig)
        for comp in nose_rig.get_components_by_class(unreal.PrimitiveComponent):
            comp.set_editor_property("hidden_in_game", True)
            cap.hide_component(comp)
            log(f"Hid {comp.get_name()} from IMX477_SceneCapture")
        log("Configured IMX477_SceneCapture -> RT_IMX477_Stream (640x480 @ 25 FPS, lightweight ShowFlags, always_persist_rendering_state=False)")

    # Save directly as /Game/Talon1400/L_FlightTest (L_CameraTest remains untouched on disk)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    if not unreal.EditorLoadingAndSavingUtils.save_map(world, LEVEL):
        raise RuntimeError("Failed to save " + LEVEL)
    log("SAVED /Game/Talon1400/L_FlightTest successfully!")

    # Capture verification renders (Nose IMX477 camera & Chase camera preview via RT_IMX477_Preview)
    rt_prev = unreal.EditorAssetLibrary.load_asset("/Game/Talon1400/RT_IMX477_Preview")
    if rt_prev:
        cap = nose_rig.get_component_by_class(unreal.SceneCaptureComponent2D)
        if cap:
            cap.capture_scene()
            unreal.RenderingLibrary.export_render_target(
                world, rt_stream, SHOT_DIR, "FlightTest_NoseCam_Standby.png"
            )
            log("Exported FlightTest_NoseCam_Standby.png")
            jpg_path = os.path.join(SHOT_DIR, "IMX477_StreamTest.jpg")
            jpg_ok = cam_stream.save_test_jpeg(jpg_path)
            jpg_size = os.path.getsize(jpg_path) if os.path.exists(jpg_path) else 0
            log(f"ATalonCameraStreamActor.SaveTestJpeg ok={jpg_ok} size={jpg_size} bytes -> {jpg_path}")
            if (not jpg_ok) or jpg_size < 1000:
                raise RuntimeError("IMX477 JPEG encoder self-test failed!")
            tel_ok = bridge.send_ros_telemetry_now()
            log(f"ATalonFlightBridgeActor.SendRosTelemetryNow ok={tel_ok}")
        # Temporary chase capture using a transient SceneCaptureComponent2D on chase_cam (not saved!)
        chase_cap = unreal.EditorLevelLibrary.spawn_actor_from_class(
            unreal.SceneCapture2D, chase_cam.get_actor_location(), chase_cam.get_actor_rotation()
        )
        if chase_cap:
            cc = chase_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
            cc.set_editor_property("texture_target", rt_prev)
            cc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            cc.set_editor_property("fov_angle", 65.0)
            cc.capture_scene()
            unreal.RenderingLibrary.export_render_target(
                world, rt_prev, SHOT_DIR, "FlightTest_ChaseCam_Standby.png"
            )
            chase_cap.destroy_actor()
            log("Exported FlightTest_ChaseCam_Standby.png")

    log("PASSED: L_FlightTest built, verified, and saved cleanly.")
except Exception as e:
    log("FAILED: " + repr(e))
    log(traceback.format_exc())
    raise
finally:
    with open(REPORT, "w") as f:
        f.write("\n".join(lines) + "\n")
