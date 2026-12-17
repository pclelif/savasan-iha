"""
Create /Game/Talon1400/BP_TargetAircraft_Blue and /Game/Talon1400/L_LockOnTest
in Unreal Engine 5.7.

- Preserves L_TalonTest, L_CameraTest, L_FlightTest, L_TargetTrackingTest,
  BP_Talon1400, BP_IMX477CameraRig, and BP_TargetAircraft completely untouched on disk.
- Preserves the physical IMX477 nose camera mount (-10 deg pitch, (42.826, 0, 0) cm) identically.
- Creates a distinct 2nd rival Blueprint (BP_TargetAircraft_Blue: Cobalt Blue + Signal Yellow)
  for TEKNOFEST 2026 multi-target lock-on switching rule testing (Sartname 6.1.1).
- Configures airborne 100 m AGL ready state, 850m x 800m competition arena corner beacons,
  ATalonFlightBridgeActor (UDP 5505 in / ROS UDP 5506 out), ATalonCameraStreamActor (TCP 5510 JPEG),
  and ATalonLockOnMissionManager (Rivals UDP 5509 in, AI/CV Detector UDP 5508 in, GT HH UDP 5507 out).
"""
import os
import traceback
import unreal

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TEMPLATE_LEVEL = "/Game/Talon1400/L_TargetTrackingTest"
OUT_LEVEL = "/Game/Talon1400/L_LockOnTest"
OLD_LEVELS = ["/Game/Talon1400/L_LockOnMission", "/Game/Talon1400/L_LockOn"]
SRC_BP = "/Game/Talon1400/BP_Talon1400"
RIVAL1_BP = "/Game/Talon1400/BP_TargetAircraft"
RIVAL2_BP = "/Game/Talon1400/BP_TargetAircraft_Blue"
MAT_DIR = "/Game/Talon1400/Materials"

OUT_DIR = os.path.join(ROOT, "Saved", "LockOnMissionBuild")
REPORT = os.path.join(OUT_DIR, "CreateLockOnMissionLevel.txt")
SHOT_DIR = os.path.join(OUT_DIR, "screenshots")
os.makedirs(SHOT_DIR, exist_ok=True)

lines = []


def log(msg):
    s = str(msg)
    lines.append(s)
    unreal.log("LOCKON_MISSION_BUILD " + s)


def hex_linear(code):
    vals = [int(code[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    lin = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in vals]
    return unreal.LinearColor(lin[0], lin[1], lin[2], 1.0)


def safe_set(obj, prop, val):
    try:
        obj.set_editor_property(prop, val)
        return True
    except Exception:
        return False


def create_or_update_master_mi(name, base_hex, roughness=0.30, metallic=0.04):
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    parent_mat = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/M_Talon_Master")
    if parent_mat is None:
        raise RuntimeError("Missing M_Talon_Master")
    path = f"{MAT_DIR}/{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        mi = unreal.EditorAssetLibrary.load_asset(path)
    else:
        mi = asset_tools.create_asset(
            name, MAT_DIR,
            unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew(),
        )
    mel.set_material_instance_parent(mi, parent_mat)
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("BaseColor"), hex_linear(base_hex))
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Roughness"), roughness)
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Metallic"), metallic)
    unreal.EditorAssetLibrary.save_loaded_asset(mi, False)
    return mi


def build_rival2_blue_blueprint(mats):
    if unreal.EditorAssetLibrary.does_asset_exist(RIVAL2_BP):
        unreal.EditorAssetLibrary.delete_asset(RIVAL2_BP)
        log("Removed previous BP_TargetAircraft_Blue before clean rebuild")

    if not unreal.EditorAssetLibrary.duplicate_asset(SRC_BP, RIVAL2_BP):
        raise RuntimeError(f"Failed to duplicate {SRC_BP} -> {RIVAL2_BP}")

    bp = unreal.EditorAssetLibrary.load_asset(RIVAL2_BP)
    if not bp:
        raise RuntimeError("Failed to load duplicated BP_TargetAircraft_Blue")

    sub = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    handles = sub.k2_gather_subobject_data_for_blueprint(bp)

    root_handle = None
    handles_to_remove = []
    mat_map = {
        "SM_Fuselage": mats["fuselage"],
        "SM_Wing_L": mats["wing"],
        "SM_Wing_R": mats["wing"],
        "SM_Tail_Static": mats["tail"],
        "SM_Aileron_L": mats["control"],
        "SM_Aileron_R": mats["control"],
        "SM_VTail_L": mats["control"],
        "SM_VTail_R": mats["control"],
        "SM_Spinner": mats["spinner"],
    }
    updated = set()

    for h in handles:
        data = sub.k2_find_subobject_data_from_handle(h)
        var_name = str(unreal.SubobjectDataBlueprintFunctionLibrary.get_variable_name(data))
        obj = unreal.SubobjectDataBlueprintFunctionLibrary.get_associated_object(data)
        if obj is None:
            continue
        cls_name = obj.get_class().get_name()

        if var_name == "DefaultSceneRoot" and root_handle is None:
            root_handle = h
        elif cls_name == "TalonControlsComponent":
            handles_to_remove.append(h)
        elif isinstance(obj, unreal.StaticMeshComponent):
            if var_name in mat_map:
                obj.set_material(0, mat_map[var_name])
                updated.add(var_name)
            safe_set(obj, "forced_lod_model", 1)
            safe_set(obj, "cast_contact_shadow", False)
            safe_set(obj, "affect_distance_field_lighting", False)

    if handles_to_remove:
        parent_h = root_handle if root_handle is not None else handles[0]
        sub.delete_subobjects(parent_h, handles_to_remove, bp)

    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    unreal.EditorAssetLibrary.save_loaded_asset(bp, False)
    log(f"Built & compiled {RIVAL2_BP} (Cobalt Blue + Signal Yellow livery on {len(updated)} meshes)")
    return bp


def spawn_cyl(actor_sub, label, loc, scale, mat, folder="Arena"):
    mesh = unreal.load_asset("/Engine/BasicShapes/Cylinder")
    a = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, loc, unreal.Rotator(0, 0, 0))
    a.set_actor_label(label)
    a.set_actor_scale3d(scale)
    a.set_folder_path(unreal.Name(folder))
    smc = a.get_component_by_class(unreal.StaticMeshComponent)
    smc.set_editor_property("static_mesh", mesh)
    if mat:
        smc.set_material(0, mat)
    smc.set_editor_property("cast_shadow", False)
    return a


try:
    if not unreal.EditorAssetLibrary.does_asset_exist(TEMPLATE_LEVEL):
        raise RuntimeError("Missing template level: " + TEMPLATE_LEVEL)
    if not unreal.EditorAssetLibrary.does_asset_exist(RIVAL1_BP):
        raise RuntimeError("Missing BP_TargetAircraft: " + RIVAL1_BP)

    # 1. Create distinct Cobalt Blue + Signal Yellow materials for Rival 2
    spinner_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Spinner")
    orange_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_ControlSurface")
    white_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Fuselage")
    lens_dist_mi = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_IMX477_LensDistortion")

    rival2_mats = {
        "fuselage": create_or_update_master_mi("MI_Target2_Fuselage", "1E62DF", roughness=0.28, metallic=0.05),
        "wing":     create_or_update_master_mi("MI_Target2_Wing",     "2C74F2", roughness=0.30, metallic=0.03),
        "tail":     create_or_update_master_mi("MI_Target2_Tail",     "246AE8", roughness=0.30, metallic=0.03),
        "control":  create_or_update_master_mi("MI_Target2_Control",  "FFD11A", roughness=0.32, metallic=0.02),
        "spinner":  spinner_mi,
    }
    rival2_bp = build_rival2_blue_blueprint(rival2_mats)
    rival1_bp = unreal.EditorAssetLibrary.load_asset(RIVAL1_BP)

    # 2. Load L_TargetTrackingTest in memory as visual template (NEVER saved back to L_TargetTrackingTest!)
    world = unreal.EditorLoadingAndSavingUtils.load_map(TEMPLATE_LEVEL)
    if not world:
        raise RuntimeError("Failed to load template map: " + TEMPLATE_LEVEL)
    log("Loaded L_TargetTrackingTest in memory as non-destructive visual template")

    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actors = list(actor_sub.get_all_level_actors())

    aircraft = None
    nose_rig = None
    nose_player_cam = None
    chase_cam = None
    bridge = None
    cam_stream = None
    sky_light = None

    removed_old = 0
    for a in actors:
        lbl = a.get_actor_label()
        if isinstance(a, unreal.TalonTargetTrackingManager):
            actor_sub.destroy_actor(a)
            removed_old += 1
            continue
        if lbl.startswith("Rival Talon 1400") or a.get_component_by_class(unreal.TalonTargetMovementComponent):
            actor_sub.destroy_actor(a)
            removed_old += 1
            continue
        if lbl == "Talon 1400":
            aircraft = a
        elif lbl == "IMX477 Nose Camera Rig":
            nose_rig = a
        elif lbl == "IMX477 Active Player Camera" or a.actor_has_tag(unreal.Name("NoseCameraView")):
            nose_player_cam = a
        elif a.actor_has_tag(unreal.Name("TalonExternalView")):
            chase_cam = a
        elif isinstance(a, unreal.TalonFlightBridgeActor):
            bridge = a
        elif isinstance(a, unreal.TalonCameraStreamActor):
            cam_stream = a
        elif isinstance(a, unreal.SkyLight):
            sky_light = a

    log(f"Cleaned template actors (removed {removed_old} TargetTracking-specific actors)")
    if not all([aircraft, nose_rig, nose_player_cam, chase_cam, bridge, cam_stream]):
        raise RuntimeError("Missing required core actors from template level")

    # 3. Configure Ownship & Flight Bridge for Airborne 100 m AGL Ready State
    #    IMPORTANT: Physical IMX477 nose camera mount (-10 deg pitch) is NOT modified!
    rt_stream = unreal.EditorAssetLibrary.load_asset("/Game/Talon1400/RT_IMX477_Stream")
    rt_fullres = unreal.EditorAssetLibrary.load_asset("/Game/Talon1400/RT_IMX477_FullResolution")

    bridge.set_editor_property("target_aircraft", aircraft)
    bridge.set_editor_property("chase_camera_actor", chase_cam)
    bridge.set_editor_property("standby_alt_cm", 10000.0)     # 100 m AGL airborne standby
    bridge.set_editor_property("standby_pitch_deg", 1.5)      # +1.5 deg level cruise trim
    bridge.set_editor_property("listen_port", 5505)
    bridge.reset_to_standby_pose()
    log("Configured ATalonFlightBridgeActor for 100 m AGL airborne standby (UDP 5505)")

    cam_stream.set_editor_property("flight_bridge", bridge)
    cam_stream.set_editor_property("render_target", rt_stream)
    cam_stream.set_editor_property("listen_port", 5510)
    cam_stream.set_editor_property("target_fps", 25.0)
    cam_stream.set_editor_property("jpeg_quality", 72)
    log("Configured ATalonCameraStreamActor (TCP 5510, 25 FPS, JPEG Q=72)")

    cap = nose_rig.get_component_by_class(unreal.SceneCaptureComponent2D)
    if cap:
        cap.set_editor_property("texture_target", rt_stream)
        cap.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
        cap.set_editor_property("capture_every_frame", False)
        cap.set_editor_property("capture_on_movement", False)
        cap.set_editor_property("always_persist_rendering_state", True)
        cap.hide_actor_components(nose_player_cam)
        # Do not hide the capture component's own actor: some UE editor builds
        # treat this as disabling the SceneCapture and leave the render target stale.

    nose_player_cam.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.PLAYER0)
    chase_cam.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.DISABLED)

    controls_comp = aircraft.get_component_by_class(unreal.TalonControlsComponent)
    if controls_comp:
        controls_comp.set_editor_property("show_on_screen_status", False)

    # 4. Spawn Rival 1 (Crimson Red) and Rival 2 (Cobalt Blue) at Airborne 100 m AGL Formation
    r1_loc = unreal.Vector(780.0, 0.0, 9885.0)       # 7.8 m ahead, 1.15 m below -> dead-center uv=(0.50,0.50) at ~7.2% size!
    r1_rot = unreal.Rotator(pitch=1.5, yaw=0.0, roll=0.0)
    rival1 = actor_sub.spawn_actor_from_class(rival1_bp.generated_class(), r1_loc, r1_rot)
    if not rival1:
        raise RuntimeError("Failed to spawn Rival 1 (BP_TargetAircraft)")
    rival1.set_actor_label("Rival 1 — Crimson Red (BP_TargetAircraft)")
    rival1.set_folder_path(unreal.Name("Aircraft"))
    rival1.tags = [unreal.Name("LockOnRival1")]
    r1_move = rival1.get_component_by_class(unreal.TalonTargetMovementComponent)
    if r1_move:
        r1_move.set_editor_property("auto_start_on_begin_play", False)
        r1_move.set_component_tick_enabled(False)

    r2_loc = unreal.Vector(1650.0, 520.0, 9950.0)    # 16.5 m ahead, 5.2 m right (optional multi-target rival)
    r2_rot = unreal.Rotator(pitch=1.5, yaw=-6.0, roll=-8.0)
    rival2 = actor_sub.spawn_actor_from_class(rival2_bp.generated_class(), r2_loc, r2_rot)
    if not rival2:
        raise RuntimeError("Failed to spawn Rival 2 (BP_TargetAircraft_Blue)")
    rival2.set_actor_label("Rival 2 — Cobalt Blue (BP_TargetAircraft_Blue)")
    rival2.set_folder_path(unreal.Name("Aircraft"))
    rival2.tags = [unreal.Name("LockOnRival2")]
    log("Spawned Rival 1 (Red) & Rival 2 (Blue) in 100 m AGL airborne formation")

    # 5. Spawn Competition Airspace Perimeter Beacons (850 m N x 800 m E: N=[-200..650]m, E=[-400..400]m)
    arena_corners = [
        ("Arena Beacon SW", -20000.0, -40000.0),
        ("Arena Beacon NW",  65000.0, -40000.0),
        ("Arena Beacon NE",  65000.0,  40000.0),
        ("Arena Beacon SE", -20000.0,  40000.0),
    ]
    for lbl, bx, by in arena_corners:
        spawn_cyl(actor_sub, lbl + " Mast", unreal.Vector(bx, by, 3000.0), unreal.Vector(1.4, 1.4, 60.0), white_mi, "Arena/Bounds")
        spawn_cyl(actor_sub, lbl + " Cap",  unreal.Vector(bx, by, 6300.0), unreal.Vector(2.8, 2.8, 6.0), orange_mi, "Arena/Bounds")
    log("Placed 4 competition airspace perimeter beacons (N=[-200..650]m, E=[-400..400]m)")

    # 6. Spawn & wire dedicated ATalonLockOnMissionManager
    mgr = actor_sub.spawn_actor_from_class(
        unreal.TalonLockOnMissionManager,
        unreal.Vector(0.0, 0.0, 0.0),
        unreal.Rotator(0, 0, 0),
    )
    mgr.set_actor_label("Lock-On Mission Manager (Multi-6DoF + AI/Judge)")
    mgr.set_folder_path(unreal.Name("LockOnMission"))
    mgr.set_editor_property("origin_world_cm", unreal.Vector(0.0, 0.0, 0.0))
    mgr.set_editor_property("main_aircraft", aircraft)
    mgr.set_editor_property("rival1_aircraft", rival1)
    mgr.set_editor_property("rival2_aircraft", rival2)
    mgr.set_editor_property("nose_camera_rig_actor", nose_rig)
    mgr.set_editor_property("nose_player_camera_actor", nose_player_cam)
    mgr.set_editor_property("flight_bridge", bridge)
    mgr.set_editor_property("stream_render_target", rt_stream)
    mgr.set_editor_property("full_res_render_target", rt_fullres)
    mgr.set_editor_property("lens_distortion_mi", lens_dist_mi)
    mgr.set_editor_property("rival_state_rx_port", 5509)
    mgr.set_editor_property("detector_rx_port", 5508)
    mgr.set_editor_property("ground_truth_tx_port", 5507)
    mgr.set_editor_property("show_hud", True)
    mgr.set_editor_property("show_reticle_overlay", True)
    mgr.set_editor_property("show_ground_truth_compare", True)
    mgr.set_editor_property("show_flight_trails", True)
    mgr.set_editor_property("preview_rival2_visible", False)
    log("Spawned & wired ATalonLockOnMissionManager (UDP 5509 rivals, UDP 5508 detector, UDP 5507 GT)")

    # 7. Flush shaders & recapture SkyLight
    if cap and rt_stream:
        cap.capture_scene()
    mgr.finish_pending_shader_compilation()
    if sky_light:
        slc = sky_light.get_component_by_class(unreal.SkyLightComponent)
        if slc:
            slc.recapture_sky()
    mgr.finish_pending_shader_compilation()

    # 8. Deterministic Verification & Visual Diagnostic Captures
    def sget(obj, *names):
        for n in names:
            if hasattr(obj, n):
                return getattr(obj, n)
            try:
                return obj.get_editor_property(n)
            except Exception:
                pass
        raise AttributeError(f"None of {names} found on {type(obj)} (attrs={[a for a in dir(obj) if not a.startswith('_')]})")

    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    snap = mgr.compute_snapshot_now()
    r1 = sget(snap, "rival1")
    r1_dist = sget(r1, "distance3dm", "distance_3d_m")
    r1_av = sget(r1, "hit_zone_av", "in_hit_zone_av")
    r1_pct = sget(r1, "b_box_max_pct", "bbox_max_pct")
    r1_uv = sget(r1, "center_uv")
    log(f"Airborne Standby Check (Rival 1, fixed -10 deg cam): dist={r1_dist:.2f}m in_av={r1_av} size={r1_pct:.2f}% uv=({r1_uv.x:.3f},{r1_uv.y:.3f})")
    if not r1_av or r1_pct < 6.0:
        raise RuntimeError(f"Rival 1 standby framing check failed: in_av={r1_av}, size={r1_pct:.2f}%")

    # Dual-rival visual check (temporarily show Rival 2 for screenshot, then restore default hidden)
    rival2.set_actor_hidden_in_game(False)
    if cap and rt_stream:
        for _ in range(3):
            cap.capture_scene()
        mgr.finish_pending_shader_compilation()
        unreal.RenderingLibrary.export_render_target(world, rt_stream, SHOT_DIR, "LockOn_NoseCam_DualRivals.png")
        log("Exported LockOn_NoseCam_DualRivals.png")

    # Air-to-air airborne overview shot (framing Ownship + Rival 1 + Rival 2 at 100 m AGL)
    if rt_stream:
        a2a_loc = unreal.Vector(420.0, -980.0, 10420.0)
        a2a_rot = unreal.MathLibrary.find_look_at_rotation(a2a_loc, unreal.Vector(820.0, 150.0, 9920.0))
        a2a_cap = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, a2a_loc, a2a_rot)
        if a2a_cap:
            cc = a2a_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
            cc.set_editor_property("texture_target", rt_stream)
            cc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            cc.set_editor_property("capture_every_frame", False)
            cc.set_editor_property("fov_angle", 62.0)
            cc.capture_scene()
            mgr.finish_pending_shader_compilation()
            unreal.RenderingLibrary.export_render_target(world, rt_stream, SHOT_DIR, "LockOn_AirToAir_Overview.png")
            a2a_cap.destroy_actor()
            log("Exported LockOn_AirToAir_Overview.png")

    # Hide Rival 2 for clean single-rival default shot & 4K Raw + YOLO verification
    rival2.set_actor_hidden_in_game(True)
    if cap and rt_stream:
        cap.capture_scene()
        mgr.finish_pending_shader_compilation()
        unreal.RenderingLibrary.export_render_target(world, rt_stream, SHOT_DIR, "LockOn_NoseCam_SingleRival.png")
        log("Exported LockOn_NoseCam_SingleRival.png")

    raw4k = mgr.capture_full_res_raw_snapshot()
    raw_sz = os.path.getsize(raw4k) if raw4k and os.path.exists(raw4k) else 0
    yolo_p = os.path.splitext(raw4k)[0] + ".txt" if raw4k else ""
    yolo_txt = open(yolo_p).read().strip() if yolo_p and os.path.exists(yolo_p) else ""
    log(f"4K Raw + YOLO check: size={raw_sz} bytes | yolo='{yolo_txt}'")
    if raw_sz < 10000 or not yolo_txt:
        raise RuntimeError(f"4K Raw + YOLO snapshot failed! size={raw_sz}, yolo='{yolo_txt}'")

    # 9. Save /Game/Talon1400/L_LockOnTest cleanly & remove old L_LockOnMission / L_LockOn if present
    if not unreal.EditorLoadingAndSavingUtils.save_map(world, OUT_LEVEL):
        raise RuntimeError("Failed to save " + OUT_LEVEL)
    for old_lvl in OLD_LEVELS:
        if unreal.EditorAssetLibrary.does_asset_exist(old_lvl):
            unreal.EditorAssetLibrary.delete_asset(old_lvl)
            log("Removed old " + old_lvl)
    log("SAVED /Game/Talon1400/L_LockOnTest successfully!")
    log("PASSED: BP_TargetAircraft_Blue & L_LockOnTest built, verified, and saved cleanly.")
except Exception as e:
    log("FAILED: " + repr(e))
    log(traceback.format_exc())
    raise
finally:
    with open(REPORT, "w") as f:
        f.write("\n".join(lines) + "\n")
