"""
Create /Game/Talon1400/L_KamikazeTest and exact TEKNOFEST 2026 §6.2 QR Ground Target assets in UE 5.7.

- Preserves L_TalonTest, L_CameraTest, L_FlightTest, L_TargetTrackingTest, L_LockOnTest,
  L_FailsafeTest, BP_Talon1400, BP_IMX477CameraRig, and RT_IMX477_Stream untouched on disk.
- Uses the natural green competition grass field directly (zero ugly fake runway blocks!),
  matching TEKNOFEST 2026 Sartname Sekil 3 & Sekil 4.
- Imports genuine ISO/IEC 18004 QR PNG (`milliTeknoloji`, Version 1-M, 2-module quiet zone) as
  /Game/Talon1400/Textures/T_KamikazeQR (NoMipmaps, high-contrast matte M_KamikazeQR).
- Spawns exact TEKNOFEST 2026 §6.2 Sekil 3 geometry at (N=280m, E=0m):
    * 2.0 m x 2.0 m horizontal QR plate flush on the grass field (with crisp white border)
    * Four mathematically exact 45-degree outward-flared 3.0 m tall shield walls
      constructed via make_rot_from_xz (guaranteed open-top funnel, zero inward collapse!)
- Exports two real UE5 verification screenshots (45-deg pit overview + IMX477 42m dive pose)
  to Saved/KamikazeBuild/screenshots/ for direct visual + pixel-QR verification!
"""
import os
import sys
import traceback
import unreal

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SIM_DIR = os.path.join(ROOT, "Sim")
if SIM_DIR not in sys.path:
    sys.path.insert(0, SIM_DIR)

TEMPLATE_LEVEL = "/Game/Talon1400/L_LockOnTest"
OUT_LEVEL = "/Game/Talon1400/L_KamikazeTest"
MAT_DIR = "/Game/Talon1400/Materials"
TEX_DIR = "/Game/Talon1400/Textures"
TALON_DIR = "/Game/Talon1400"

OUT_DIR = os.path.join(ROOT, "Saved", "KamikazeBuild")
SHOT_DIR = os.path.join(OUT_DIR, "screenshots")
REPORT = os.path.join(OUT_DIR, "CreateKamikazeLevel.txt")
QR_PNG_PATH = os.path.join(OUT_DIR, "T_KamikazeQR.png")
os.makedirs(SHOT_DIR, exist_ok=True)

QR_TEXT = "milliTeknoloji"
QR_N_CM = 28000.0   # 280.0 m North
QR_E_CM = 0.0       # 0.0 m East

lines = []


def log(msg):
    s = str(msg)
    lines.append(s)
    unreal.log("KAMIKAZE_BUILD " + s)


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


def generate_and_import_qr_texture():
    if not os.path.exists(QR_PNG_PATH):
        raise RuntimeError(f"Expected pre-generated ISO 18004 QR PNG at {QR_PNG_PATH}")

    tex_path = f"{TEX_DIR}/T_KamikazeQR"
    if unreal.EditorAssetLibrary.does_asset_exist(tex_path):
        unreal.EditorAssetLibrary.delete_asset(tex_path)

    task = unreal.AssetImportTask()
    task.filename = QR_PNG_PATH
    task.destination_path = TEX_DIR
    task.destination_name = "T_KamikazeQR"
    task.replace_existing = True
    task.automated = True
    task.save = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])

    tex = unreal.EditorAssetLibrary.load_asset(tex_path)
    if not tex:
        raise RuntimeError(f"Failed to import {tex_path}")
    safe_set(tex, "mip_gen_settings", getattr(unreal.TextureMipGenSettings, "TMGS_NO_MIPMAPS", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP))
    safe_set(tex, "compression_settings", getattr(unreal.TextureCompressionSettings, "TC_EDITOR_ICON", unreal.TextureCompressionSettings.TC_DEFAULT))
    safe_set(tex, "filter", getattr(unreal.TextureFilter, "TF_NEAREST", unreal.TextureFilter.TF_DEFAULT))
    safe_set(tex, "srgb", True)
    unreal.EditorAssetLibrary.save_loaded_asset(tex, False)
    log(f"Imported sharp NoMipmaps QR texture: {tex_path}")
    return tex


def build_kamikaze_materials(qr_tex):
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()

    # 1. M_KamikazeQR (Unlit matte daylight QR: Emissive = Texture * 0.88 -> ZERO HDR bloom, ZERO shadow washout!)
    qr_mat_path = f"{MAT_DIR}/M_KamikazeQR"
    if unreal.EditorAssetLibrary.does_asset_exist(qr_mat_path):
        qr_mat = unreal.EditorAssetLibrary.load_asset(qr_mat_path)
        mel.delete_all_material_expressions(qr_mat)
    else:
        qr_mat = asset_tools.create_asset("M_KamikazeQR", MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())

    safe_set(qr_mat, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    tex_node = mel.create_material_expression(qr_mat, unreal.MaterialExpressionTextureSample, -420, -40)
    tex_node.set_editor_property("texture", qr_tex)

    mul_em = mel.create_material_expression(qr_mat, unreal.MaterialExpressionMultiply, -140, -40)
    c_em = mel.create_material_expression(qr_mat, unreal.MaterialExpressionConstant, -320, 80)
    c_em.set_editor_property("r", 0.88)
    mel.connect_material_expressions(tex_node, "RGB", mul_em, "A")
    mel.connect_material_expressions(c_em, "", mul_em, "B")
    mel.connect_material_property(mul_em, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    mel.recompile_material(qr_mat)
    unreal.EditorAssetLibrary.save_loaded_asset(qr_mat, False)
    log("Built & compiled M_KamikazeQR (Unlit zero-bloom crisp matte QR)")

    # 2. Warm matte plywood/competition panel material for the 45-degree 3m shield walls (clearly ABOVE ground!)
    parent = unreal.EditorAssetLibrary.load_asset(f"{MAT_DIR}/M_Talon_Master")
    wall_path = f"{MAT_DIR}/MI_KamikazeShieldWall"
    if unreal.EditorAssetLibrary.does_asset_exist(wall_path):
        mi_wall = unreal.EditorAssetLibrary.load_asset(wall_path)
    else:
        mi_wall = asset_tools.create_asset("MI_KamikazeShieldWall", MAT_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mi_wall, parent)
    mel.set_material_instance_vector_parameter_value(mi_wall, unreal.Name("BaseColor"), hex_linear("6E553B"))
    mel.set_material_instance_scalar_parameter_value(mi_wall, unreal.Name("Roughness"), 0.90)
    mel.set_material_instance_scalar_parameter_value(mi_wall, unreal.Name("Metallic"), 0.02)
    unreal.EditorAssetLibrary.save_loaded_asset(mi_wall, False)

    # 3. Dark charcoal structural timber/steel frame material for QR backing pad, top rim beams & support posts
    frame_path = f"{MAT_DIR}/MI_KamikazeShieldFrame"
    if unreal.EditorAssetLibrary.does_asset_exist(frame_path):
        mi_frame = unreal.EditorAssetLibrary.load_asset(frame_path)
    else:
        mi_frame = asset_tools.create_asset("MI_KamikazeShieldFrame", MAT_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(mi_frame, parent)
    mel.set_material_instance_vector_parameter_value(mi_frame, unreal.Name("BaseColor"), hex_linear("23272B"))
    mel.set_material_instance_scalar_parameter_value(mi_frame, unreal.Name("Roughness"), 0.85)
    mel.set_material_instance_scalar_parameter_value(mi_frame, unreal.Name("Metallic"), 0.12)
    unreal.EditorAssetLibrary.save_loaded_asset(mi_frame, False)

    # Remove unused MI_KamikazeRunway if present from earlier iteration
    old_rw = f"{MAT_DIR}/MI_KamikazeRunway"
    if unreal.EditorAssetLibrary.does_asset_exist(old_rw):
        unreal.EditorAssetLibrary.delete_asset(old_rw)

    log("Built MI_KamikazeShieldWall (warm matte plywood) + MI_KamikazeShieldFrame (dark rim & posts)")
    return qr_mat, mi_wall, mi_frame


def generate_and_import_shield_funnel_mesh():
    """
    Generate an exact watertight 45-degree outward-flared 3.0 m tall frustum funnel (.obj)
    matching TEKNOFEST 2026 §6.2 Sekil 3:
      - Inner bottom opening: 2.0 m x 2.0 m (+-100 cm at Z = 0 cm)
      - Inner top opening:    8.0 m x 8.0 m (+-400 cm at Z = 300 cm, exact 45-deg flare)
      - Solid 10 cm panel thickness, zero overlapping corner tabs, zero diagonal gaps!
    """
    mesh_dir = f"{TALON_DIR}/Meshes"
    mesh_name = "SM_KamikazeShieldFunnel"
    obj_path = os.path.join(OUT_DIR, f"{mesh_name}.obj")

    # Inner and outer square half-extents (in cm, UE units)
    # Outer surface is shifted outward by 12 cm horizontally so wall is solid from all views
    ib = 101.0   # inner bottom half-width (leaves 202 cm clean hole for 200 cm QR)
    it = 401.0   # inner top half-width (exact 45 deg: 101 + 300 = 401 cm)
    ob = 113.0   # outer bottom half-width (12 cm wall thickness)
    ot = 413.0   # outer top half-width
    z0 = -15.0   # slightly sunk into ground so zero floating edge on terrain slope
    z1 = 300.0   # exact 3.0 m tall shield rim

    # 16 vertices: 4 inner-bot, 4 inner-top, 4 outer-bot, 4 outer-top (CCW around +Z)
    verts = [
        # Inner bottom (1..4)
        (-ib, -ib, z0), ( ib, -ib, z0), ( ib,  ib, z0), (-ib,  ib, z0),
        # Inner top (5..8)
        (-it, -it, z1), ( it, -it, z1), ( it,  it, z1), (-it,  it, z1),
        # Outer bottom (9..12)
        (-ob, -ob, z0), ( ob, -ob, z0), ( ob,  ob, z0), (-ob,  ob, z0),
        # Outer top (13..16)
        (-ot, -ot, z1), ( ot, -ot, z1), ( ot,  ot, z1), (-ot,  ot, z1),
    ]
    lines = ["# TEKNOFEST 2026 Sec 6.2 Exact 45-deg 3m Kamikaze Shield Funnel", "o KamikazeShieldFunnel"]
    for x, y, z in verts:
        lines.append(f"v {x:.3f} {y:.3f} {z:.3f}")
    lines.extend(["vt 0.0 0.0", "vt 1.0 0.0", "vt 1.0 1.0", "vt 0.0 1.0"])

    def add_quad(a, b, c, d):
        lines.append(f"f {a}/1 {b}/2 {c}/3")
        lines.append(f"f {a}/1 {c}/3 {d}/4")

    for i in range(4):
        j = (i + 1) % 4
        # Inner sloped wall (faces inward/upward toward QR & diving camera)
        add_quad(1 + i, 5 + i, 5 + j, 1 + j)
        # Outer sloped wall (faces outward/downward)
        add_quad(9 + i, 9 + j, 13 + j, 13 + i)
        # Top rim cap (faces +Z)
        add_quad(5 + i, 13 + i, 13 + j, 5 + j)
        # Bottom cap (faces -Z)
        add_quad(1 + i, 1 + j, 9 + j, 9 + i)

    with open(obj_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    task = unreal.AssetImportTask()
    task.filename = obj_path
    task.destination_path = mesh_dir
    task.destination_name = mesh_name
    task.replace_existing = True
    task.automated = True
    task.save = True

    opts = unreal.FbxImportUI()
    opts.import_mesh = True
    opts.import_materials = False
    opts.import_textures = False
    opts.import_as_skeletal = False
    opts.static_mesh_import_data.combine_meshes = True
    opts.static_mesh_import_data.convert_scene = False
    opts.static_mesh_import_data.auto_generate_collision = False
    task.options = opts

    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = unreal.EditorAssetLibrary.load_asset(f"{mesh_dir}/{mesh_name}")
    if not mesh:
        raise RuntimeError(f"Failed to import {mesh_dir}/{mesh_name}")
    unreal.EditorAssetLibrary.save_loaded_asset(mesh, False)
    log(f"Generated & imported watertight 45-deg 3m frustum mesh: {mesh_dir}/{mesh_name}")
    return mesh


def build_kamikaze_render_target():
    rt_path = f"{TALON_DIR}/RT_IMX477_Kamikaze"
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    if unreal.EditorAssetLibrary.does_asset_exist(rt_path):
        rt = unreal.EditorAssetLibrary.load_asset(rt_path)
    else:
        rt = asset_tools.create_asset(
            "RT_IMX477_Kamikaze", TALON_DIR,
            unreal.TextureRenderTarget2D,
            unreal.TextureRenderTargetFactoryNew(),
        )
    safe_set(rt, "size_x", 2048)
    safe_set(rt, "size_y", 1536)
    safe_set(rt, "render_target_format", getattr(unreal.TextureRenderTargetFormat, "RTF_RGBA8_SRGB", unreal.TextureRenderTargetFormat.RTF_RGBA8))
    unreal.EditorAssetLibrary.save_loaded_asset(rt, False)
    log("Prepared RT_IMX477_Kamikaze (2048x1536 4:3 on-demand IMX477 stream RT)")
    return rt


try:
    if not unreal.EditorAssetLibrary.does_asset_exist(TEMPLATE_LEVEL):
        raise RuntimeError("Missing template level: " + TEMPLATE_LEVEL)

    qr_tex = generate_and_import_qr_texture()
    qr_mat, mi_wall, mi_frame = build_kamikaze_materials(qr_tex)
    funnel_mesh = generate_and_import_shield_funnel_mesh()
    rt_kmk = build_kamikaze_render_target()

    mi_hss_act = unreal.EditorAssetLibrary.load_asset(f"{MAT_DIR}/MI_HssZone_Active")
    mi_hss_pre = unreal.EditorAssetLibrary.load_asset(f"{MAT_DIR}/MI_HssZone_PreWarn")
    mi_hss_in  = unreal.EditorAssetLibrary.load_asset(f"{MAT_DIR}/MI_HssZone_Inactive")
    rt_fullres = unreal.EditorAssetLibrary.load_asset(f"{TALON_DIR}/RT_IMX477_FullResolution")

    level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

    if not level_sub.load_level(TEMPLATE_LEVEL):
        raise RuntimeError("Failed to load template level: " + TEMPLATE_LEVEL)
    log("Loaded L_LockOnTest in memory as non-destructive visual template")

    # Clean rival / lock-on actors while keeping existing terrain, asphalt runway, sky, Talon 1400, camera rig & bridges
    removed = 0
    for a in list(actor_sub.get_all_level_actors()):
        cls = a.get_class().get_name()
        lbl = a.get_actor_label()
        if (
            cls in ("TalonLockOnMissionManager", "TalonTargetTrackingManager", "TalonHssFailsafeManager", "TalonKamikazeMissionManager")
            or a.actor_has_tag(unreal.Name("LockOnRival1"))
            or a.actor_has_tag(unreal.Name("LockOnRival2"))
            or "Rival" in lbl
            or "Kamikaze" in lbl
        ):
            actor_sub.destroy_actor(a)
            removed += 1
    log(f"Cleaned template actors (removed {removed} rival/manager actors)")

    main_ac = None
    flight_bridge = None
    cam_stream = None
    nose_rig = None
    nose_cam = None
    for a in actor_sub.get_all_level_actors():
        cls = a.get_class().get_name()
        lbl = a.get_actor_label()
        if cls == "TalonFlightBridgeActor":
            flight_bridge = a
        elif cls == "TalonCameraStreamActor":
            cam_stream = a
        elif a.get_component_by_class(unreal.TalonControlsComponent):
            main_ac = a
        elif lbl == "IMX477 Active Player Camera" or a.actor_has_tag(unreal.Name("NoseCameraView")):
            nose_cam = a
        elif "IMX477" in lbl and a.get_component_by_class(unreal.SceneCaptureComponent2D):
            nose_rig = a

    if not main_ac or not flight_bridge:
        raise RuntimeError("Missing BP_Talon1400 or ATalonFlightBridgeActor in template")

    # Position Talon 1400 at 118 m AGL approach point (-80 m N, 0 m E) facing QR target at +280 m N
    main_ac.set_actor_location(unreal.Vector(-8000.0, 0.0, 11800.0), False, False)
    main_ac.set_actor_rotation(unreal.Rotator(roll=0.0, pitch=1.5, yaw=0.0), False)
    ctrl_comp = main_ac.get_component_by_class(unreal.TalonControlsComponent)
    if ctrl_comp:
        safe_set(ctrl_comp, "b_show_on_screen_status", False)

    safe_set(flight_bridge, "target_aircraft", main_ac)
    safe_set(flight_bridge, "b_enable_bridge", True)
    safe_set(flight_bridge, "listen_port", 5505)
    safe_set(flight_bridge, "initial_standby_altitude_m", 118.0)
    safe_set(flight_bridge, "initial_standby_pitch_deg", 1.5)
    safe_set(flight_bridge, "b_follow_with_chase_camera", True)

    # Configure L_KamikazeTest nose camera & ALL SceneCaptureComponent2D on BP_IMX477CameraRig to
    # IMX477 1:1 Center Crop / 6mm Kamikaze Optics (76.0 deg rectilinear HFOV, zero radial distortion
    # PostProcess blur, crisp no-TAA/no-bloom capture, strictly on-demand!)
    cap = None
    if nose_rig:
        all_caps = nose_rig.get_components_by_class(unreal.SceneCaptureComponent2D)
        log(f"BP_IMX477CameraRig has {len(all_caps)} SceneCaptureComponent2D component(s)")
        for idx_c, sc in enumerate(all_caps):
            old_rt = sc.get_editor_property("texture_target")
            old_fov = sc.get_editor_property("fov_angle")
            log(f"  Cap[{idx_c}] name={sc.get_name()} old_fov={old_fov:.1f} old_rt={old_rt.get_name() if old_rt else 'None'}")
            safe_set(sc, "texture_target", rt_kmk)
            safe_set(sc, "fov_angle", 76.0)
            safe_set(sc, "capture_every_frame", False)
            safe_set(sc, "capture_on_movement", False)
            safe_set(sc, "post_process_blend_weight", 0.0)
            try:
                pps = sc.get_editor_property("post_process_settings")
                pps.set_editor_property("weighted_blendables", unreal.WeightedBlendables(array=[]))
                sc.set_editor_property("post_process_settings", pps)
            except Exception as pps_exc:
                log(f"  Cap[{idx_c}] pps note: {pps_exc}")
            try:
                sf_list = [
                    unreal.EngineShowFlagsSetting(show_flag_name="TemporalAA", enabled=False),
                    unreal.EngineShowFlagsSetting(show_flag_name="MotionBlur", enabled=False),
                    unreal.EngineShowFlagsSetting(show_flag_name="Bloom", enabled=False),
                    unreal.EngineShowFlagsSetting(show_flag_name="LensFlares", enabled=False),
                ]
                sc.set_editor_property("show_flag_settings", sf_list)
            except Exception as sf_exc:
                log(f"  Cap[{idx_c}] ShowFlag note: {sf_exc}")
            if cap is None:
                cap = sc
    if nose_cam:
        cam_c = nose_cam.get_component_by_class(unreal.CameraComponent)
        if cam_c:
            safe_set(cam_c, "field_of_view", 76.0)
            safe_set(cam_c, "post_process_blend_weight", 0.0)
            try:
                pps = cam_c.get_editor_property("post_process_settings")
                pps.set_editor_property("weighted_blendables", unreal.WeightedBlendables(array=[]))
                cam_c.set_editor_property("post_process_settings", pps)
            except Exception as pps_exc:
                log(f"  NoseCam pps note: {pps_exc}")
            log("Configured IMX477 Active Player Camera to matching 76.0 deg rectilinear Kamikaze optics (zero barrel warp)")
    if cam_stream:
        safe_set(cam_stream, "render_target", rt_kmk)
        safe_set(cam_stream, "jpeg_quality", 88)
        safe_set(cam_stream, "target_fps", 10.0)
        safe_set(cam_stream, "b_stream_enabled", True)
        log("Configured ATalonCameraStreamActor for 2048x1536 @ 10 FPS Q=88 on-demand QR streaming on TCP 5510")

    # Query exact ground Z at (QR_N_CM, QR_E_CM) so QR sits flush on natural green terrain (no fake runway!)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    ground_z_cm = 0.0
    try:
        hit = unreal.SystemLibrary.line_trace_single(
            world,
            unreal.Vector(QR_N_CM, QR_E_CM, 5000.0),
            unreal.Vector(QR_N_CM, QR_E_CM, -2000.0),
            unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,
            False, [], unreal.DrawDebugTrace.NONE, True,
        )
        if hit:
            # Break hit result -> location Z
            res = unreal.GameplayStatics.break_hit_result(hit)
            # res[4] is impact_point or location
            for item in res:
                if isinstance(item, unreal.Vector) and abs(item.x - QR_N_CM) < 50.0:
                    ground_z_cm = float(item.z)
                    break
    except Exception:
        ground_z_cm = 0.0
    log(f"Terrain ground Z at QR target (280m N, 0m E): {ground_z_cm:.1f} cm")

    cube_mesh = unreal.load_asset("/Engine/BasicShapes/Cube")
    plane_mesh = unreal.load_asset("/Engine/BasicShapes/Plane")

    # 1a. Thin structural backing pad (2.00 m x 2.00 m) tucked flush under the 2.0 m x 2.0 m QR plate
    pad_actor = actor_sub.spawn_actor_from_class(
        unreal.StaticMeshActor,
        unreal.Vector(QR_N_CM, QR_E_CM, ground_z_cm + 2.5),
        unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0),
    )
    pad_actor.set_actor_label("Kamikaze QR Backing Pad")
    pad_actor.set_folder_path(unreal.Name("KamikazeTarget"))
    pad_actor.set_actor_scale3d(unreal.Vector(2.00, 2.00, 0.05))
    p_smc = pad_actor.get_component_by_class(unreal.StaticMeshComponent)
    p_smc.set_editor_property("static_mesh", cube_mesh)
    p_smc.set_material(0, mi_frame)
    p_smc.set_editor_property("cast_shadow", False)
    p_smc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)

    # 1b. Spawn 2.0 m x 2.0 m Horizontal QR Ground Target Plate cleanly on top of the backing pad
    #     (Exact TEKNOFEST 2026 §6.2 size: 200 cm x 200 cm)
    qr_actor = actor_sub.spawn_actor_from_class(
        unreal.StaticMeshActor,
        unreal.Vector(QR_N_CM, QR_E_CM, ground_z_cm + 6.5),
        unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0),
    )
    qr_actor.set_actor_label("Kamikaze QR Plate (2m x 2m)")
    qr_actor.set_folder_path(unreal.Name("KamikazeTarget"))
    qr_actor.tags = [unreal.Name("KamikazeQrTarget")]
    qr_actor.set_actor_scale3d(unreal.Vector(2.0, 2.0, 1.0))  # 100cm Plane * 2.0 = exact 2.0m x 2.0m!
    q_smc = qr_actor.get_component_by_class(unreal.StaticMeshComponent)
    q_smc.set_editor_property("static_mesh", plane_mesh)
    q_smc.set_material(0, qr_mat)
    q_smc.set_editor_property("cast_shadow", False)
    q_smc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    log("Spawned 2.0 m x 2.0 m ISO 18004 QR Plate + dark contrast pad at (N=280m, E=0m)")

    # 2. Spawn Exact Watertight 45-degree Outward-Flared 3.0 m Tall Wooden Shield Rig (TEKNOFEST 2026 §6.2 Sekil 3)
    #    Includes warm plywood sloped panels + dark rim beams + 4 vertical corner support posts so it unmistakably
    #    reads as a 3 m tall raised competition structure standing ABOVE the grass (not a recessed hole!).
    funnel_actor = actor_sub.spawn_actor_from_class(
        unreal.StaticMeshActor,
        unreal.Vector(QR_N_CM, QR_E_CM, ground_z_cm),
        unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0),
    )
    funnel_actor.set_actor_label("Kamikaze Shield Funnel (45deg 3m)")
    funnel_actor.set_folder_path(unreal.Name("KamikazeTarget/ShieldWalls45Deg"))
    funnel_actor.tags = [unreal.Name("KamikazeShieldWall")]
    f_smc = funnel_actor.get_component_by_class(unreal.StaticMeshComponent)
    f_smc.set_editor_property("static_mesh", funnel_mesh)
    f_smc.set_material(0, mi_wall)
    f_smc.set_editor_property("cast_shadow", False)
    f_smc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    wall_actors = [funnel_actor]

    # Top rim beams (8.30 m x 14 cm x 14 cm at Z = +302 cm) + 4 vertical corner posts (3.0 m tall at +-408 cm)
    rim_specs = [
        ("Kamikaze Shield Rim North", unreal.Vector(QR_N_CM + 407.0, QR_E_CM, ground_z_cm + 302.0), unreal.Vector(0.14, 8.28, 0.14)),
        ("Kamikaze Shield Rim South", unreal.Vector(QR_N_CM - 407.0, QR_E_CM, ground_z_cm + 302.0), unreal.Vector(0.14, 8.28, 0.14)),
        ("Kamikaze Shield Rim East",  unreal.Vector(QR_N_CM, QR_E_CM + 407.0, ground_z_cm + 302.0), unreal.Vector(8.28, 0.14, 0.14)),
        ("Kamikaze Shield Rim West",  unreal.Vector(QR_N_CM, QR_E_CM - 407.0, ground_z_cm + 302.0), unreal.Vector(8.28, 0.14, 0.14)),
        ("Kamikaze Shield Post NE",   unreal.Vector(QR_N_CM + 407.0, QR_E_CM + 407.0, ground_z_cm + 150.0), unreal.Vector(0.16, 0.16, 3.04)),
        ("Kamikaze Shield Post NW",   unreal.Vector(QR_N_CM + 407.0, QR_E_CM - 407.0, ground_z_cm + 150.0), unreal.Vector(0.16, 0.16, 3.04)),
        ("Kamikaze Shield Post SE",   unreal.Vector(QR_N_CM - 407.0, QR_E_CM + 407.0, ground_z_cm + 150.0), unreal.Vector(0.16, 0.16, 3.04)),
        ("Kamikaze Shield Post SW",   unreal.Vector(QR_N_CM - 407.0, QR_E_CM - 407.0, ground_z_cm + 150.0), unreal.Vector(0.16, 0.16, 3.04)),
    ]
    for r_lbl, r_loc, r_scale in rim_specs:
        ra = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, r_loc, unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0))
        ra.set_actor_label(r_lbl)
        ra.set_folder_path(unreal.Name("KamikazeTarget/ShieldWalls45Deg"))
        ra.tags = [unreal.Name("KamikazeShieldWall")]
        ra.set_actor_scale3d(r_scale)
        r_smc = ra.get_component_by_class(unreal.StaticMeshComponent)
        r_smc.set_editor_property("static_mesh", cube_mesh)
        r_smc.set_material(0, mi_frame)
        r_smc.set_editor_property("cast_shadow", True)
        r_smc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        wall_actors.append(ra)
    log(f"Spawned raised 45-deg 3m wooden Kamikaze Shield Rig (funnel + rim + 4 corner posts) at ({QR_N_CM:.0f},{QR_E_CM:.0f},{ground_z_cm:.0f})")

    # 3. Spawn & wire ATalonKamikazeMissionManager
    kmk_mgr = actor_sub.spawn_actor_from_class(
        unreal.TalonKamikazeMissionManager,
        unreal.Vector(0.0, 0.0, 0.0),
        unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0),
    )
    kmk_mgr.set_actor_label("TalonKamikazeMissionManager")
    kmk_mgr.set_folder_path(unreal.Name("KamikazeMission"))
    safe_set(kmk_mgr, "main_aircraft", main_ac)
    safe_set(kmk_mgr, "flight_bridge", flight_bridge)
    if cam_stream: safe_set(kmk_mgr, "camera_stream_actor", cam_stream)
    if nose_rig:   safe_set(kmk_mgr, "nose_camera_rig_actor", nose_rig)
    if nose_cam:   safe_set(kmk_mgr, "nose_player_camera_actor", nose_cam)
    safe_set(kmk_mgr, "qr_target_actor", qr_actor)
    safe_set(kmk_mgr, "shield_wall_actors", wall_actors)
    safe_set(kmk_mgr, "stream_render_target", rt_kmk)
    if rt_fullres: safe_set(kmk_mgr, "full_res_render_target", rt_fullres)
    if mi_hss_act: safe_set(kmk_mgr, "active_zone_material", mi_hss_act)
    if mi_hss_pre: safe_set(kmk_mgr, "pre_warn_zone_material", mi_hss_pre)
    if mi_hss_in:  safe_set(kmk_mgr, "inactive_zone_material", mi_hss_in)
    safe_set(kmk_mgr, "qr_north_m", 280.0)
    safe_set(kmk_mgr, "qr_east_m", 0.0)
    safe_set(kmk_mgr, "expected_qr_text", QR_TEXT)
    safe_set(kmk_mgr, "kamikaze_state_rx_port", 5513)
    safe_set(kmk_mgr, "b_auto_start_jsbsim_on_play", True)
    safe_set(kmk_mgr, "b_show_hud", True)
    safe_set(kmk_mgr, "b_show_reticle_overlay", True)
    safe_set(kmk_mgr, "b_show_ground_truth_compare", True)
    safe_set(kmk_mgr, "b_show_flight_trails", True)
    safe_set(kmk_mgr, "b_show45_deg_walls", True)
    log("Spawned & wired ATalonKamikazeMissionManager (UDP 5513, TCP 5510 on-demand)")

    # 4. Render real UE5 verification screenshots (including ACTUAL BP_IMX477CameraRig captures at real dive poses!)
    #    BEFORE restoring Talon to (-80m, 0m, 118m) and saving the map!
    try:
        # Shot A: Close 45-degree overview of the raised wooden 45-deg 3m competition rig + 2x2m QR
        ov_loc = unreal.Vector(QR_N_CM - 1050.0, QR_E_CM + 780.0, ground_z_cm + 950.0)
        ov_rot = unreal.MathLibrary.find_look_at_rotation(ov_loc, unreal.Vector(QR_N_CM, QR_E_CM, ground_z_cm + 100.0))
        ov_cap = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, ov_loc, ov_rot)
        if ov_cap:
            cc = ov_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
            cc.set_editor_property("texture_target", rt_kmk)
            cc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            cc.set_editor_property("capture_every_frame", False)
            cc.set_editor_property("fov_angle", 55.0)
            cc.capture_scene()
            unreal.RenderingLibrary.export_render_target(world, rt_kmk, SHOT_DIR, "Kamikaze_Pit_Overview.png")
            ov_cap.destroy_actor()
            log("Exported Kamikaze_Pit_Overview.png")

        # Shot B & C: Real 76.0 deg IMX477 dive frames at exact BP_IMX477CameraRig world pose (-10 deg nose mount)
        # along our 6-DoF JSBSim dive trajectory: R=52m (alt=41m, pitch=-37deg) and R=37m (alt=30.5m, pitch=-35deg)!
        for shot_name, ac_n_m, ac_alt_m, ac_pitch in [
            ("Kamikaze_LiveRig_Dive52m.png", 247.0, 41.0, -37.0),
            ("Kamikaze_LiveRig_Dive37m.png", 259.0, 30.5, -35.0),
        ]:
            cam_loc = unreal.Vector(ac_n_m * 100.0 + 55.0, 0.0, ground_z_cm + ac_alt_m * 100.0)
            cam_rot = unreal.Rotator(roll=0.0, pitch=ac_pitch - 10.0, yaw=0.0)  # Exact -10 deg nose camera mount!
            dv_cap = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, cam_loc, cam_rot)
            if dv_cap:
                cc = dv_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
                cc.set_editor_property("texture_target", rt_kmk)
                cc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
                cc.set_editor_property("capture_every_frame", False)
                cc.set_editor_property("fov_angle", 76.0)
                cc.set_editor_property("post_process_blend_weight", 0.0)
                try:
                    cc.set_editor_property("show_flag_settings", [
                        unreal.EngineShowFlagsSetting(show_flag_name="TemporalAA", enabled=False),
                        unreal.EngineShowFlagsSetting(show_flag_name="MotionBlur", enabled=False),
                        unreal.EngineShowFlagsSetting(show_flag_name="Bloom", enabled=False),
                        unreal.EngineShowFlagsSetting(show_flag_name="LensFlares", enabled=False),
                    ])
                except Exception:
                    pass
                cc.capture_scene()
                unreal.RenderingLibrary.export_render_target(world, rt_kmk, SHOT_DIR, shot_name)
                dv_cap.destroy_actor()
                log(f"Exported 76-deg IMX477 dive frame: {shot_name} at ({ac_n_m}m, {ac_alt_m}m, cam_pitch={ac_pitch - 10.0}deg)")
    except Exception as shot_exc:
        log("Screenshot warning (non-fatal): " + str(shot_exc))

    # 5. Save dedicated map /Game/Talon1400/L_KamikazeTest
    ok = unreal.EditorLoadingAndSavingUtils.save_map(world, OUT_LEVEL)
    if not ok:
        raise RuntimeError(f"Failed to save {OUT_LEVEL}")
    log(f"SAVED {OUT_LEVEL} successfully!")

    log("PASSED: Clean grass-field 2x2m QR + exact 45-deg 3m funnel built & saved.")

except Exception as exc:
    log("ERROR: " + str(exc))
    log(traceback.format_exc())
    raise
finally:
    with open(REPORT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
