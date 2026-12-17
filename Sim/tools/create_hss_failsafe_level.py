"""
Create /Game/Talon1400/Materials/M_HssZoneCylinder (+ MI_HssZone_Active, MI_HssZone_PreWarn, MI_HssZone_Inactive)
and /Game/Talon1400/L_FailsafeTest in Unreal Engine 5.7.

- Preserves L_TalonTest, L_CameraTest, L_FlightTest, L_TargetTrackingTest, and L_LockOnTest
  completely untouched on disk.
- Builds an engineering flight-simulator airspace shader (Fresnel-only silhouette rim +
  crisp ground-projected boundary band + subtle 100 m flight-altitude ring + smooth top fade +
  100% masked top/bottom caps). Center view is crystal clear (~0.6% opacity); inactive zones
  display ONLY a quiet slate-gray ground footprint ring (WallEnable = 0).
- Saves /Game/Talon1400/L_FailsafeTest and removes old /Game/Talon1400/L_HssFailsafeTest.
"""
import os
import traceback
import unreal

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TEMPLATE_LEVEL = "/Game/Talon1400/L_LockOnTest"
OUT_LEVEL = "/Game/Talon1400/L_FailsafeTest"
OLD_LEVELS = ["/Game/Talon1400/L_HssFailsafeTest"]
MAT_DIR = "/Game/Talon1400/Materials"

OUT_DIR = os.path.join(ROOT, "Saved", "HssFailsafeBuild")
REPORT = os.path.join(OUT_DIR, "CreateFailsafeLevel.txt")
os.makedirs(OUT_DIR, exist_ok=True)

lines = []


def log(msg):
    s = str(msg)
    lines.append(s)
    unreal.log("FAILSAFE_BUILD " + s)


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


def build_hss_cylinder_materials():
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    master_path = f"{MAT_DIR}/M_HssZoneCylinder"

    if unreal.EditorAssetLibrary.does_asset_exist(master_path):
        mat = unreal.EditorAssetLibrary.load_asset(master_path)
        mel.delete_all_material_expressions(mat)
    else:
        mat = asset_tools.create_asset(
            "M_HssZoneCylinder", MAT_DIR,
            unreal.Material, unreal.MaterialFactoryNew(),
        )

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)

    def make_const(val, x, y):
        c = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, x, y)
        c.set_editor_property("r", float(val))
        return c

    def make_scalar(name, val, x, y):
        p = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, x, y)
        p.set_editor_property("parameter_name", unreal.Name(name))
        p.set_editor_property("default_value", float(val))
        return p

    # 1. Emissive Color = ZoneColor * EmissiveBoost (restrained aviation tone, no neon bloom)
    col_param = mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, -460, -260)
    col_param.set_editor_property("parameter_name", unreal.Name("ZoneColor"))
    col_param.set_editor_property("default_value", hex_linear("C03A36"))

    boost_param = make_scalar("EmissiveBoost", 0.85, -460, -100)
    mul_em = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -200, -180)
    mel.connect_material_expressions(col_param, "", mul_em, "A")
    mel.connect_material_expressions(boost_param, "", mul_em, "B")
    mel.connect_material_property(mul_em, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    # 2. SideMask: 100% remove top & bottom caps (|VertexNormalWS.Z| > 0.25 -> 0.0)
    wn = mel.create_material_expression(mat, unreal.MaterialExpressionVertexNormalWS, -1200, 60)
    mask_nz = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, -1020, 60)
    mask_nz.set_editor_property("r", False)
    mask_nz.set_editor_property("g", False)
    mask_nz.set_editor_property("b", True)
    mask_nz.set_editor_property("a", False)
    mel.connect_material_expressions(wn, "", mask_nz, "")
    abs_nz = mel.create_material_expression(mat, unreal.MaterialExpressionAbs, -860, 60)
    mel.connect_material_expressions(mask_nz, "", abs_nz, "")
    mul4 = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -700, 60)
    mel.connect_material_expressions(abs_nz, "", mul4, "A")
    mel.connect_material_expressions(make_const(4.0, -860, 140), "", mul4, "B")
    inv_cap = mel.create_material_expression(mat, unreal.MaterialExpressionOneMinus, -540, 60)
    mel.connect_material_expressions(mul4, "", inv_cap, "")
    side_mask = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, -380, 60)
    mel.connect_material_expressions(inv_cap, "", side_mask, "")

    # 3. WorldPosition.Z (cm above ground)
    wp = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition, -1420, 360)
    wp_z = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, -1220, 360)
    wp_z.set_editor_property("r", False)
    wp_z.set_editor_property("g", False)
    wp_z.set_editor_property("b", True)
    wp_z.set_editor_property("a", False)
    mel.connect_material_expressions(wp, "", wp_z, "")

    # 3a. GroundBand = Clamp(1 - Z / 450, 0, 1) * 0.68 -> crisp 4.5 m ground-projected boundary ring!
    div_gnd = mel.create_material_expression(mat, unreal.MaterialExpressionDivide, -1000, 260)
    mel.connect_material_expressions(wp_z, "", div_gnd, "A")
    mel.connect_material_expressions(make_const(450.0, -1180, 300), "", div_gnd, "B")
    inv_gnd = mel.create_material_expression(mat, unreal.MaterialExpressionOneMinus, -840, 260)
    mel.connect_material_expressions(div_gnd, "", inv_gnd, "")
    clamp_gnd = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, -680, 260)
    mel.connect_material_expressions(inv_gnd, "", clamp_gnd, "")
    gnd_band = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -520, 260)
    mel.connect_material_expressions(clamp_gnd, "", gnd_band, "A")
    mel.connect_material_expressions(make_const(0.68, -680, 330), "", gnd_band, "B")

    # 3b. AltBand = Clamp(1 - |Z - 10000| / 140, 0, 1) * 0.34 -> delicate 1.4 m flight-level reference ring!
    sub_alt = mel.create_material_expression(mat, unreal.MaterialExpressionSubtract, -1020, 440)
    mel.connect_material_expressions(wp_z, "", sub_alt, "A")
    mel.connect_material_expressions(make_const(10000.0, -1180, 480), "", sub_alt, "B")
    abs_alt = mel.create_material_expression(mat, unreal.MaterialExpressionAbs, -880, 440)
    mel.connect_material_expressions(sub_alt, "", abs_alt, "")
    div_alt = mel.create_material_expression(mat, unreal.MaterialExpressionDivide, -740, 440)
    mel.connect_material_expressions(abs_alt, "", div_alt, "A")
    mel.connect_material_expressions(make_const(140.0, -880, 520), "", div_alt, "B")
    inv_alt = mel.create_material_expression(mat, unreal.MaterialExpressionOneMinus, -600, 440)
    mel.connect_material_expressions(div_alt, "", inv_alt, "")
    clamp_alt = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, -460, 440)
    mel.connect_material_expressions(inv_alt, "", clamp_alt, "")
    alt_band = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -320, 440)
    mel.connect_material_expressions(clamp_alt, "", alt_band, "A")
    mel.connect_material_expressions(make_const(0.34, -460, 520), "", alt_band, "B")

    # 3c. Fresnel Silhouette Rim * Top Sky Fade (crystal clear straight-on, crisp rim edges fading smoothly to 0 at 165 m!)
    fres = mel.create_material_expression(mat, unreal.MaterialExpressionFresnel, -1020, 620)
    safe_set(fres, "exponent", 3.2)
    safe_set(fres, "base_reflect_fraction", 0.012)

    div_top = mel.create_material_expression(mat, unreal.MaterialExpressionDivide, -1020, 760)
    mel.connect_material_expressions(wp_z, "", div_top, "A")
    mel.connect_material_expressions(make_const(16500.0, -1180, 800), "", div_top, "B")
    inv_top = mel.create_material_expression(mat, unreal.MaterialExpressionOneMinus, -860, 760)
    mel.connect_material_expressions(div_top, "", inv_top, "")
    top_fade = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, -700, 760)
    mel.connect_material_expressions(inv_top, "", top_fade, "")

    fres_fade = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -520, 660)
    mel.connect_material_expressions(fres, "", fres_fade, "A")
    mel.connect_material_expressions(top_fade, "", fres_fade, "B")
    rim_scaled = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -360, 660)
    mel.connect_material_expressions(fres_fade, "", rim_scaled, "A")
    mel.connect_material_expressions(make_const(0.42, -520, 740), "", rim_scaled, "B")

    # Combine sky features (AltBand + Fresnel Rim) gated by WallEnable (0 for Inactive -> ground ring only!)
    sky_max = mel.create_material_expression(mat, unreal.MaterialExpressionMax, -180, 540)
    mel.connect_material_expressions(alt_band, "", sky_max, "A")
    mel.connect_material_expressions(rim_scaled, "", sky_max, "B")

    wall_en = make_scalar("WallEnable", 1.0, -340, 800)
    sky_gated = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -40, 560)
    mel.connect_material_expressions(sky_max, "", sky_gated, "A")
    mel.connect_material_expressions(wall_en, "", sky_gated, "B")

    # Combine GroundBand + Gated SkyFeatures, then mask caps & multiply by ZoneOpacity
    pat_max = mel.create_material_expression(mat, unreal.MaterialExpressionMax, 100, 360)
    mel.connect_material_expressions(gnd_band, "", pat_max, "A")
    mel.connect_material_expressions(sky_gated, "", pat_max, "B")

    masked_pat = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, 240, 220)
    mel.connect_material_expressions(pat_max, "", masked_pat, "A")
    mel.connect_material_expressions(side_mask, "", masked_pat, "B")

    op_param = make_scalar("ZoneOpacity", 1.0, 100, 520)
    final_op = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, 380, 260)
    mel.connect_material_expressions(masked_pat, "", final_op, "A")
    mel.connect_material_expressions(op_param, "", final_op, "B")
    mel.connect_material_property(final_op, "", unreal.MaterialProperty.MP_OPACITY)

    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat, False)
    log("Built Fresnel-rim + ground-band capless M_HssZoneCylinder")

    def make_mi(name, color_hex, boost, opacity, wall_enable):
        path = f"{MAT_DIR}/{name}"
        if unreal.EditorAssetLibrary.does_asset_exist(path):
            mi = unreal.EditorAssetLibrary.load_asset(path)
        else:
            mi = asset_tools.create_asset(
                name, MAT_DIR,
                unreal.MaterialInstanceConstant,
                unreal.MaterialInstanceConstantFactoryNew(),
            )
        mel.set_material_instance_parent(mi, mat)
        mel.set_material_instance_vector_parameter_value(mi, unreal.Name("ZoneColor"), hex_linear(color_hex))
        mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("EmissiveBoost"), boost)
        mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("ZoneOpacity"), opacity)
        mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("WallEnable"), wall_enable)
        unreal.EditorAssetLibrary.save_loaded_asset(mi, False)
        return mi

    mi_active   = make_mi("MI_HssZone_Active",   "C23A36", 0.88, 1.00, 1.00)  # Muted aviation red, Fresnel rim + ground/100m ring
    mi_prewarn  = make_mi("MI_HssZone_PreWarn",  "C69434", 0.82, 0.85, 0.55)  # Restrained amber, subtle rim + ground ring
    mi_inactive = make_mi("MI_HssZone_Inactive", "8A96A4", 0.65, 0.58, 0.00)  # Quiet slate gray, GROUND RING ONLY!
    log("Built MI_HssZone_Active (Red), MI_HssZone_PreWarn (Amber), MI_HssZone_Inactive (Gray Ground-Only)")
    return mi_active, mi_prewarn, mi_inactive


try:
    if not unreal.EditorAssetLibrary.does_asset_exist(TEMPLATE_LEVEL):
        raise RuntimeError("Missing template level: " + TEMPLATE_LEVEL)

    mi_active, mi_prewarn, mi_inactive = build_hss_cylinder_materials()

    level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

    if not level_sub.load_level(TEMPLATE_LEVEL):
        raise RuntimeError("Failed to load template level: " + TEMPLATE_LEVEL)
    log("Loaded L_LockOnTest in memory as non-destructive visual template")

    removed = 0
    for a in list(actor_sub.get_all_level_actors()):
        cls = a.get_class().get_name()
        lbl = a.get_actor_label()
        if (
            cls in ("TalonLockOnMissionManager", "TalonTargetTrackingManager", "TalonHssFailsafeManager")
            or a.actor_has_tag(unreal.Name("LockOnRival1"))
            or a.actor_has_tag(unreal.Name("LockOnRival2"))
            or "Rival" in lbl
            or "Home_RTL" in lbl
        ):
            actor_sub.destroy_actor(a)
            removed += 1
    log(f"Cleaned template actors (removed {removed} lock-on/rival actors)")

    main_ac = None
    flight_bridge = None
    nose_cam = None
    for a in actor_sub.get_all_level_actors():
        cls = a.get_class().get_name()
        lbl = a.get_actor_label()
        if cls == "TalonFlightBridgeActor":
            flight_bridge = a
        elif a.get_component_by_class(unreal.TalonControlsComponent):
            main_ac = a
        elif lbl == "IMX477 Active Player Camera" or a.actor_has_tag(unreal.Name("NoseCameraView")):
            nose_cam = a

    if not main_ac or not flight_bridge:
        raise RuntimeError("Missing BP_Talon1400 or ATalonFlightBridgeActor in template")

    main_ac.set_actor_location(unreal.Vector(1000.0, 0.0, 10000.0), False, False)
    main_ac.set_actor_rotation(unreal.Rotator(1.5, 0.0, 0.0), False)
    ctrl_comp = main_ac.get_component_by_class(unreal.TalonControlsComponent)
    if ctrl_comp:
        safe_set(ctrl_comp, "b_show_on_screen_status", False)

    safe_set(flight_bridge, "target_aircraft", main_ac)
    safe_set(flight_bridge, "b_enable_bridge", True)
    safe_set(flight_bridge, "listen_port", 5505)
    safe_set(flight_bridge, "initial_standby_altitude_m", 100.0)
    safe_set(flight_bridge, "initial_standby_pitch_deg", 1.5)
    safe_set(flight_bridge, "b_follow_with_chase_camera", True)
    log("Configured ATalonFlightBridgeActor for 100 m AGL Failsafe arena (UDP 5505)")

    # Spawn & wire ATalonHssFailsafeManager (zero glowing alien pads!)
    hss_mgr = actor_sub.spawn_actor_from_class(unreal.TalonHssFailsafeManager, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
    hss_mgr.set_actor_label("TalonFailsafeManager")
    hss_mgr.set_folder_path(unreal.Name("Failsafe"))
    safe_set(hss_mgr, "main_aircraft", main_ac)
    safe_set(hss_mgr, "flight_bridge", flight_bridge)
    if nose_cam:
        safe_set(hss_mgr, "nose_player_camera_actor", nose_cam)
    safe_set(hss_mgr, "active_zone_material", mi_active)
    safe_set(hss_mgr, "pre_warn_zone_material", mi_prewarn)
    safe_set(hss_mgr, "inactive_zone_material", mi_inactive)
    safe_set(hss_mgr, "hss_state_rx_port", 5511)
    safe_set(hss_mgr, "b_show_hud", True)
    safe_set(hss_mgr, "b_show_flight_trails", True)
    log("Spawned & wired ATalonHssFailsafeManager (Fresnel airspace + Synthetic-Vision HUD callouts)")

    # Save ONLY to new dedicated level /Game/Talon1400/L_FailsafeTest
    ok = unreal.EditorLoadingAndSavingUtils.save_map(unreal.EditorLevelLibrary.get_editor_world(), OUT_LEVEL)
    if not ok:
        raise RuntimeError(f"Failed to save {OUT_LEVEL}")

    for old in OLD_LEVELS:
        if unreal.EditorAssetLibrary.does_asset_exist(old):
            unreal.EditorAssetLibrary.delete_asset(old)
            log(f"Removed old {old}")

    log(f"SAVED {OUT_LEVEL} successfully!")
    log("PASSED: Fresnel M_HssZoneCylinder & L_FailsafeTest built and saved cleanly.")

except Exception as exc:
    log("ERROR: " + str(exc))
    log(traceback.format_exc())
    raise
finally:
    with open(REPORT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
