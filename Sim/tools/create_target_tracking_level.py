"""
Create /Game/Talon1400/BP_TargetAircraft and /Game/Talon1400/L_TargetTrackingTest
in Unreal Engine 5.7.1.

- Preserves L_TalonTest, L_CameraTest, L_FlightTest, BP_Talon1400, and BP_IMX477CameraRig untouched.
- Creates distinct rival UAV Blueprint (/Game/Talon1400/BP_TargetAircraft) with high-contrast
  crimson/charcoal/signal-yellow livery and independent UTalonTargetMovementComponent.
- Generates a sculpted 6 km x 6 km multi-octave fBm mountain-valley terrain mesh
  (/Game/Talon1400/Environment/SM_TargetRange_Terrain) with a real height/slope-blended
  natural terrain material (M_TargetRange_Terrain), volumetric clouds, sky atmosphere,
  natural daylight, paved runway, catapult launch rail, UAV hangar, GCS station, and windsock.
- Wires existing JSBSim Flight Bridge (UDP 5505 -> ROS 2 5506), IMX477 Nose Camera Rig +
  TCP JPEG Stream (port 5510), and ATalonTargetTrackingManager (exact IMX477 projection,
  CSV/JSON ground truth, synchronized raw PNG/4K export, and interactive Slate Debug Panel).
"""
import math
import os
import traceback
import unreal

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC_LEVEL = "/Game/Talon1400/L_FlightTest"
TARGET_LEVEL = "/Game/Talon1400/L_TargetTrackingTest"
SRC_BP = "/Game/Talon1400/BP_Talon1400"
TARGET_BP = "/Game/Talon1400/BP_TargetAircraft"
MAT_DIR = "/Game/Talon1400/Materials"
ENV_DIR = "/Game/Talon1400/Environment"

OUT_DIR = os.path.join(ROOT, "Saved", "TargetTrackingBuild")
REPORT = os.path.join(OUT_DIR, "CreateTargetTrackingLevel.txt")
SHOT_DIR = os.path.join(OUT_DIR, "screenshots")
os.makedirs(SHOT_DIR, exist_ok=True)

lines = []


def log(msg):
    s = str(msg)
    lines.append(s)
    unreal.log("TARGET_TRACKING_BUILD " + s)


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


def create_or_update_master_mi(name, base_hex, roughness=0.5, metallic=0.0):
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


def create_airfield_ground_mi():
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    parent_mat = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/M_CameraRange_GroundGrid")
    if parent_mat is None:
        raise RuntimeError("Missing M_CameraRange_GroundGrid")
    path = f"{MAT_DIR}/MI_TargetRange_AirfieldGround"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        mi = unreal.EditorAssetLibrary.load_asset(path)
    else:
        mi = asset_tools.create_asset(
            "MI_TargetRange_AirfieldGround", MAT_DIR,
            unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew(),
        )
    mel.set_material_instance_parent(mi, parent_mat)
    # Warm natural Anatolian airfield meadow with subtle 50 m / 200 m metric grid
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("BaseColor"), hex_linear("73805B"))
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("MinorLineColor"), hex_linear("6A7753"))
    mel.set_material_instance_vector_parameter_value(mi, unreal.Name("MajorLineColor"), hex_linear("5E6B48"))
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("MinorSpacing"), 5000.0)   # 50 m
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("MajorSpacing"), 20000.0)  # 200 m
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("FadeStart"), 20000.0)     # 200 m
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("FadeEnd"), 120000.0)      # 1.2 km
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Roughness"), 0.96)
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Specular"), 0.04)
    mel.set_material_instance_scalar_parameter_value(mi, unreal.Name("Metallic"), 0.0)
    unreal.EditorAssetLibrary.save_loaded_asset(mi, False)
    log("Saved MI_TargetRange_AirfieldGround")
    return mi


def create_natural_terrain_material():
    """
    Create M_TargetRange_Terrain using standard UE5 Material Expressions:
    world-height + slope + multi-octave world-space noise blending
    (valley olive-meadow -> warm dry steppe -> foothill sage -> rocky slope -> high mountain ridge).
    100% cross-platform (Metal SM6 / DX12 SM6 / Vulkan SM6), zero plastic glare.
    """
    mel = unreal.MaterialEditingLibrary
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    mat_path = f"{MAT_DIR}/M_TargetRange_Terrain"
    if unreal.EditorAssetLibrary.does_asset_exist(mat_path):
        mat = unreal.EditorAssetLibrary.load_asset(mat_path)
        mel.delete_all_material_expressions(mat)
    else:
        mat = asset_tools.create_asset(
            "M_TargetRange_Terrain", MAT_DIR,
            unreal.Material, unreal.MaterialFactoryNew(),
        )

    def make_const(val, x, y):
        c = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, x, y)
        c.set_editor_property("r", float(val))
        return c

    def make_color(hex_code, x, y):
        c = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, x, y)
        c.set_editor_property("constant", hex_linear(hex_code))
        return c

    def make_mask(b_r, b_g, b_b, x, y):
        m = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, x, y)
        m.set_editor_property("r", b_r)
        m.set_editor_property("g", b_g)
        m.set_editor_property("b", b_b)
        m.set_editor_property("a", False)
        return m

    def make_smoothstep(val_expr, min_val, max_val, x, y):
        ss = mel.create_material_expression(mat, unreal.MaterialExpressionSmoothStep, x, y)
        cmin = make_const(min_val, x - 180, y - 40)
        cmax = make_const(max_val, x - 180, y + 40)
        mel.connect_material_expressions(cmin, "", ss, "Min")
        mel.connect_material_expressions(cmax, "", ss, "Max")
        mel.connect_material_expressions(val_expr, "", ss, "Value")
        return ss

    # World position & world normal
    wp = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition, -1400, -240)
    wn = mel.create_material_expression(mat, unreal.MaterialExpressionVertexNormalWS, -1400, 120)

    # Height (cm) from WP.Z
    mask_z = make_mask(False, False, True, -1180, -240)
    mel.connect_material_expressions(wp, "", mask_z, "")

    # Slope = 1 - WN.Z
    mask_nz = make_mask(False, False, True, -1180, 120)
    mel.connect_material_expressions(wn, "", mask_nz, "")
    slope_expr = mel.create_material_expression(mat, unreal.MaterialExpressionOneMinus, -980, 120)
    mel.connect_material_expressions(mask_nz, "", slope_expr, "")

    # Procedural macro world-space noise (organic meadow vs dry steppe patches)
    noise_node = mel.create_material_expression(mat, unreal.MaterialExpressionNoise, -1100, -480)
    safe_set(noise_node, "scale", 0.000045)
    safe_set(noise_node, "levels", 4)
    safe_set(noise_node, "output_min", 0.0)
    safe_set(noise_node, "output_max", 1.0)
    mel.connect_material_expressions(wp, "", noise_node, "Position")

    # Biome colors (natural daylight Anatolian steppe & mountain ridges)
    col_meadow   = make_color("5D7242", -900, -640)
    col_steppe   = make_color("837F50", -900, -520)
    col_foothill = make_color("556644", -640, -340)
    col_rock     = make_color("7B7263", -420, 40)
    col_ridge    = make_color("7A838E", -200, -340)

    # 1. Lowland meadow <-> dry steppe via macro noise
    lerp_low = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -660, -560)
    mel.connect_material_expressions(col_meadow, "", lerp_low, "A")
    mel.connect_material_expressions(col_steppe, "", lerp_low, "B")
    mel.connect_material_expressions(noise_node, "", lerp_low, "Alpha")

    # 2. Lowland <-> foothill sage by altitude (8 m .. 75 m = 800 .. 7500 cm)
    alpha_mid = make_smoothstep(mask_z, 800.0, 7500.0, -700, -240)
    lerp_mid = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -420, -420)
    mel.connect_material_expressions(lerp_low, "", lerp_mid, "A")
    mel.connect_material_expressions(col_foothill, "", lerp_mid, "B")
    mel.connect_material_expressions(alpha_mid, "", lerp_mid, "Alpha")

    # 3. Blend warm limestone rock on steeper hillside slopes (slope 0.03 .. 0.22)
    alpha_rock = make_smoothstep(slope_expr, 0.03, 0.22, -620, 120)
    lerp_rock = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, -200, -140)
    mel.connect_material_expressions(lerp_mid, "", lerp_rock, "A")
    mel.connect_material_expressions(col_rock, "", lerp_rock, "B")
    mel.connect_material_expressions(alpha_rock, "", lerp_rock, "Alpha")

    # 4. Distant high mountain ridge stone tint (105 m .. 210 m = 10500 .. 21000 cm)
    alpha_peak = make_smoothstep(mask_z, 10500.0, 21000.0, -460, -20)
    lerp_final = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, 20, -140)
    mel.connect_material_expressions(lerp_rock, "", lerp_final, "A")
    mel.connect_material_expressions(col_ridge, "", lerp_final, "B")
    mel.connect_material_expressions(alpha_peak, "", lerp_final, "Alpha")

    rough_node = make_const(0.95, 20, 80)
    spec_node  = make_const(0.05, 20, 160)
    metal_node = make_const(0.0,  20, 240)

    mel.connect_material_property(lerp_final, "", unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(rough_node, "", unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(spec_node, "", unreal.MaterialProperty.MP_SPECULAR)
    mel.connect_material_property(metal_node, "", unreal.MaterialProperty.MP_METALLIC)

    safe_set(mat, "used_with_nanite", True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat, False)
    log("Created & compiled M_TargetRange_Terrain (UE5 native height + slope + noise biome shader)")
    return mat


def _hash2(ix, iy):
    n = (ix * 374761393 + iy * 668265263) ^ 0x5BF03635
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def _value_noise(x, y):
    ix = math.floor(x)
    iy = math.floor(y)
    fx = x - ix
    fy = y - iy
    ux = fx * fx * (3.0 - 2.0 * fx)
    uy = fy * fy * (3.0 - 2.0 * fy)
    a = _hash2(ix, iy)
    b = _hash2(ix + 1, iy)
    c = _hash2(ix, iy + 1)
    d = _hash2(ix + 1, iy + 1)
    return (a * (1.0 - ux) + b * ux) * (1.0 - uy) + (c * (1.0 - ux) + d * ux) * uy


def _fbm(x, y, octaves=5):
    val = 0.0
    amp = 0.5
    freq = 1.0
    norm = 0.0
    for _ in range(octaves):
        val += amp * _value_noise(x * freq, y * freq)
        norm += amp
        freq *= 2.04
        amp *= 0.48
    return val / norm


def _ridged_fbm(x, y, octaves=4):
    val = 0.0
    amp = 0.55
    freq = 1.0
    norm = 0.0
    for _ in range(octaves):
        n = _value_noise(x * freq, y * freq)
        ridge = 1.0 - abs(2.0 * n - 1.0)
        val += amp * (ridge * ridge)
        norm += amp
        freq *= 2.1
        amp *= 0.46
    return val / norm


def _smoothstep(edge0, edge1, x):
    t = max(0.0, min(1.0, (x - edge0) / max(1e-6, edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def generate_and_import_terrain_mesh(terrain_mat):
    """
    Generate a smooth 6 km x 6 km sculpted mountain-valley terrain mesh (.obj)
    with a flat 1.2 km central airfield basin and organic distant mountain ridges,
    then import into /Game/Talon1400/Environment/SM_TargetRange_Terrain.
    """
    obj_path = os.path.join(OUT_DIR, "SM_TargetRange_Terrain.obj")
    grid_n = 160       # 160x160 vertices -> 50,562 crisp triangles
    half_extent_m = 3000.0  # 6 km x 6 km

    # Compute heightfield H[j][i] in UE cm
    heights_cm = [[0.0] * grid_n for _ in range(grid_n)]
    step_m = (2.0 * half_extent_m) / (grid_n - 1)

    for j in range(grid_n):
        y_m = -half_extent_m + j * step_m
        for i in range(grid_n):
            x_m = -half_extent_m + i * step_m
            r_m = math.hypot(x_m, y_m)

            # Completely flat central airfield valley out to 620 m radius (sits at -0.35 m under runway)
            if r_m < 620.0:
                h_m = -0.35
            else:
                # Smooth basin-to-foothill transition (620 m -> 1650 m) and outer mountain range (1500 m -> 3000 m)
                foothill_blend = _smoothstep(620.0, 1550.0, r_m)
                ridge_blend = _smoothstep(1350.0, 2750.0, r_m)

                # Multi-octave rolling hills + organic mountain ridges
                roll = _fbm(x_m * 0.0011 + 4.2, y_m * 0.0011 - 2.7, octaves=5)
                ridge = _ridged_fbm(x_m * 0.00075 - 1.5, y_m * 0.00075 + 3.1, octaves=4)
                detail = _fbm(x_m * 0.0038 + 9.1, y_m * 0.0038 + 5.4, octaves=3) - 0.5

                # Keep northern flight corridor slightly lower for dramatic sweeping mountain vista
                ang = math.atan2(y_m, x_m)
                corridor_mod = 0.72 + 0.35 * (1.0 - 0.5 * (1.0 + math.cos(ang)))

                h_m = -0.35
                h_m += foothill_blend * (12.0 + 48.0 * roll) * corridor_mod
                h_m += ridge_blend * (30.0 + 165.0 * ridge * (0.55 + 0.45 * roll)) * corridor_mod
                h_m += foothill_blend * 10.0 * detail

            heights_cm[j][i] = h_m * 100.0

    # Write clean OBJ (Unreal OBJ importer maps X=x, Y=-z, Z=y when using default OBJ Y-up,
    # OR let's set import_rotation cleanly — standard OBJ is Y-up right-handed;
    # UE OBJ import maps OBJ (x, y, z) -> UE (x, -z, y) in cm if uniform scale = 1.0!
    # So writing OBJ vertex as (ue_x, ue_z, -ue_y) lands EXACTLY at UE (ue_x, ue_y, ue_z)!)
    with open(obj_path, "w") as f:
        f.write("# Talon 1400 TargetTrackingTest 6km x 6km Mountain Valley Terrain\n")
        f.write("o SM_TargetRange_Terrain\n")
        for j in range(grid_n):
            ue_y = (-half_extent_m + j * step_m) * 100.0
            for i in range(grid_n):
                ue_x = (-half_extent_m + i * step_m) * 100.0
                ue_z = heights_cm[j][i]
                # OBJ Y-up right-handed -> UE Z-up left-handed exact correspondence
                f.write(f"v {ue_x:.2f} {ue_z:.2f} {-ue_y:.2f}\n")

        for j in range(grid_n):
            v_uv = j / float(grid_n - 1)
            for i in range(grid_n):
                u_uv = i / float(grid_n - 1)
                f.write(f"vt {u_uv:.5f} {v_uv:.5f}\n")

        for j in range(grid_n - 1):
            for i in range(grid_n - 1):
                v00 = j * grid_n + i + 1
                v10 = j * grid_n + (i + 1) + 1
                v01 = (j + 1) * grid_n + i + 1
                v11 = (j + 1) * grid_n + (i + 1) + 1
                # Counter-clockwise facing +Z up in UE
                f.write(f"f {v00}/{v00} {v10}/{v10} {v11}/{v11}\n")
                f.write(f"f {v00}/{v00} {v11}/{v11} {v01}/{v01}\n")

    log(f"Generated sculpted terrain OBJ ({grid_n}x{grid_n} grid, 6km x 6km) -> {obj_path}")

    dest_asset = f"{ENV_DIR}/SM_TargetRange_Terrain"
    if unreal.EditorAssetLibrary.does_asset_exist(dest_asset) and os.environ.get("FORCE_REBUILD_TERRAIN") != "1":
        mesh = unreal.EditorAssetLibrary.load_asset(dest_asset)
        if mesh:
            mesh.set_material(0, terrain_mat)
            unreal.EditorAssetLibrary.save_loaded_asset(mesh, False)
            bounds = mesh.get_bounds()
            log(
                f"Loaded existing {dest_asset} | bounds origin=({bounds.origin.x:.0f},{bounds.origin.y:.0f},{bounds.origin.z:.0f}) "
                f"ext=({bounds.box_extent.x:.0f},{bounds.box_extent.y:.0f},{bounds.box_extent.z:.0f}) cm"
            )
            return mesh

    if unreal.EditorAssetLibrary.does_asset_exist(dest_asset):
        unreal.EditorAssetLibrary.delete_asset(dest_asset)

    # Use InterchangeManager directly (avoids headless ContentBrowser SyncBrowserToAssets crash in commandlets)
    ic_mgr = unreal.InterchangeManager.get_interchange_manager_scripted()
    src_data = unreal.InterchangeManager.create_source_data(obj_path)
    params = unreal.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    ic_mgr.import_asset(ENV_DIR, src_data, params)

    mesh = unreal.EditorAssetLibrary.load_asset(dest_asset)
    if not mesh:
        raise RuntimeError("Failed to import SM_TargetRange_Terrain from " + obj_path)

    mesh.set_material(0, terrain_mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mesh, False)
    bounds = mesh.get_bounds()
    log(
        f"Imported & saved {dest_asset} | bounds origin=({bounds.origin.x:.0f},{bounds.origin.y:.0f},{bounds.origin.z:.0f}) "
        f"ext=({bounds.box_extent.x:.0f},{bounds.box_extent.y:.0f},{bounds.box_extent.z:.0f}) cm"
    )
    return mesh


def build_rival_blueprint(target_mats):
    if unreal.EditorAssetLibrary.does_asset_exist(TARGET_BP):
        unreal.EditorAssetLibrary.delete_asset(TARGET_BP)
        log("Removed previous BP_TargetAircraft before clean rebuild")

    if not unreal.EditorAssetLibrary.duplicate_asset(SRC_BP, TARGET_BP):
        raise RuntimeError(f"Failed to duplicate {SRC_BP} -> {TARGET_BP}")

    bp = unreal.EditorAssetLibrary.load_asset(TARGET_BP)
    if not bp:
        raise RuntimeError("Failed to load duplicated BP_TargetAircraft")

    sub = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    handles = sub.k2_gather_subobject_data_for_blueprint(bp)

    root_handle = None
    handles_to_remove = []
    mat_map = {
        "SM_Fuselage": target_mats["fuselage"],
        "SM_Wing_L": target_mats["wing"],
        "SM_Wing_R": target_mats["wing"],
        "SM_Tail_Static": target_mats["tail"],
        "SM_Aileron_L": target_mats["control"],
        "SM_Aileron_R": target_mats["control"],
        "SM_VTail_L": target_mats["control"],
        "SM_VTail_R": target_mats["control"],
        "SM_Spinner": target_mats["spinner"],
    }
    updated_meshes = set()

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
                updated_meshes.add(var_name)
            # Keep full LOD0 geometry at all air-to-air distances & prevent thin-wing contact-shadow blackening
            safe_set(obj, "forced_lod_model", 1)
            safe_set(obj, "cast_contact_shadow", False)
            safe_set(obj, "affect_distance_field_lighting", False)

    if handles_to_remove:
        parent_h = root_handle if root_handle is not None else handles[0]
        removed = sub.delete_subobjects(parent_h, handles_to_remove, bp)
        log(f"Removed TalonControlsComponent from BP_TargetAircraft (removed={removed})")

    add_params = unreal.AddNewSubobjectParams()
    add_params.parent_handle = root_handle if root_handle is not None else handles[0]
    add_params.new_class = unreal.TalonTargetMovementComponent
    add_params.blueprint_context = bp
    new_handle, fail_reason = sub.add_new_subobject(add_params)
    if fail_reason and str(fail_reason):
        raise RuntimeError(f"Failed to add UTalonTargetMovementComponent: {fail_reason}")
    sub.rename_subobject(new_handle, unreal.Text("TargetMovementComponent"))

    new_data = sub.k2_find_subobject_data_from_handle(new_handle)
    move_tmpl = unreal.SubobjectDataBlueprintFunctionLibrary.get_associated_object(new_data)
    if move_tmpl:
        move_tmpl.set_editor_property("route_preset", unreal.TalonTargetRoutePreset.CLOSE_FOLLOW)
        move_tmpl.set_editor_property("cruise_speed_mps", 9.5)
        move_tmpl.set_editor_property("max_bank_angle_deg", 42.0)
        move_tmpl.set_editor_property("max_pitch_deg", 20.0)
        move_tmpl.set_editor_property("auto_start_on_begin_play", False)
        move_tmpl.set_editor_property("animate_surfaces_and_propeller", True)

    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    unreal.EditorAssetLibrary.save_loaded_asset(bp, False)
    log(f"Built & compiled {TARGET_BP} (livery updated on {len(updated_meshes)} meshes + UTalonTargetMovementComponent)")
    return bp


def spawn_mesh(actor_sub, mesh_obj_or_path, label, loc, rot, scale, mat, cast_shadow=True, folder="Environment"):
    mesh = unreal.load_asset(mesh_obj_or_path) if isinstance(mesh_obj_or_path, str) else mesh_obj_or_path
    a = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, loc, rot)
    a.set_actor_label(label)
    a.set_actor_scale3d(scale)
    if folder:
        a.set_folder_path(unreal.Name(folder))
    smc = a.get_component_by_class(unreal.StaticMeshComponent)
    smc.set_editor_property("static_mesh", mesh)
    if mat:
        smc.set_material(0, mat)
    smc.set_editor_property("cast_shadow", cast_shadow)
    return a


def spawn_box(actor_sub, label, loc, rot, scale, mat, cast_shadow=True, folder="Airfield"):
    return spawn_mesh(actor_sub, "/Engine/BasicShapes/Cube", label, loc, rot, scale, mat, cast_shadow, folder)


def spawn_cyl(actor_sub, label, loc, rot, scale, mat, cast_shadow=True, folder="Airfield"):
    return spawn_mesh(actor_sub, "/Engine/BasicShapes/Cylinder", label, loc, rot, scale, mat, cast_shadow, folder)


def spawn_cone(actor_sub, label, loc, rot, scale, mat, cast_shadow=False, folder="Environment"):
    return spawn_mesh(actor_sub, "/Engine/BasicShapes/Cone", label, loc, rot, scale, mat, cast_shadow, folder)


try:
    if not unreal.EditorAssetLibrary.does_asset_exist(SRC_LEVEL):
        raise RuntimeError("Missing reference level: " + SRC_LEVEL)
    if not unreal.EditorAssetLibrary.does_asset_exist(SRC_BP):
        raise RuntimeError("Missing BP_Talon1400: " + SRC_BP)

    # 1. Create distinct high-contrast rival livery materials + realistic range materials
    #    Rival airframe: crimson red fuselage, wings & fixed V-tail; moving control surfaces use exact main Talon orange (MI_ControlSurface).
    orange_mi     = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_ControlSurface")
    spinner_mi    = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Spinner")
    target_mats = {
        "fuselage": create_or_update_master_mi("MI_Target_Fuselage", "DF383C", roughness=0.28, metallic=0.05),
        "wing":     create_or_update_master_mi("MI_Target_Wing", "EA4246", roughness=0.30, metallic=0.03),
        "tail":     create_or_update_master_mi("MI_Target_Tail", "E23A3E", roughness=0.30, metallic=0.03),
        "control":  orange_mi,
        "spinner":  spinner_mi,
    }

    airfield_ground_mi = create_airfield_ground_mi()
    terrain_mat   = create_natural_terrain_material()
    terrain_mesh  = generate_and_import_terrain_mesh(terrain_mat)

    tree_mi       = create_or_update_master_mi("MI_Terrain_TreeCanopy", "3D5233", roughness=0.92, metallic=0.0)
    trunk_mi      = create_or_update_master_mi("MI_Terrain_TreeTrunk", "564434", roughness=0.95, metallic=0.0)
    hangar_wall   = create_or_update_master_mi("MI_Airfield_HangarWall", "D5DBE2", roughness=0.72, metallic=0.08)
    hangar_roof   = create_or_update_master_mi("MI_Airfield_HangarRoof", "3A4350", roughness=0.68, metallic=0.18)
    apron_mi      = create_or_update_master_mi("MI_Airfield_Apron", "697079", roughness=0.92, metallic=0.0)

    runway_mi     = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_FlightArena_Runway")
    marking_mi    = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_CameraRange_Marking")
    dark_mi       = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Motor")
    white_mi      = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_Fuselage")
    lens_dist_mi  = unreal.EditorAssetLibrary.load_asset(MAT_DIR + "/MI_IMX477_LensDistortion")

    # 2. Build /Game/Talon1400/BP_TargetAircraft
    target_bp = build_rival_blueprint(target_mats)

    # 3. Load L_FlightTest in memory as clean reference template (never modifies L_FlightTest on disk)
    world = unreal.EditorLoadingAndSavingUtils.load_map(SRC_LEVEL)
    if not world:
        raise RuntimeError("Failed to load " + SRC_LEVEL)
    log("Loaded L_FlightTest in memory as template for L_TargetTrackingTest")

    actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actors = list(actor_sub.get_all_level_actors())

    aircraft = None
    nose_rig = None
    nose_player_cam = None
    chase_cam = None
    bridge = None
    cam_stream = None
    floor = None
    dir_light = None
    sky_light = None
    sky_atmo = None
    height_fog = None
    pp_vol = None

    removed = 0
    for a in actors:
        lbl = a.get_actor_label()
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
        elif lbl == "Flight Arena Ground 4km":
            floor = a
        elif isinstance(a, unreal.DirectionalLight):
            dir_light = a
        elif isinstance(a, unreal.SkyLight):
            sky_light = a
        elif isinstance(a, unreal.SkyAtmosphere):
            sky_atmo = a
        elif isinstance(a, unreal.ExponentialHeightFog):
            height_fog = a
        elif isinstance(a, unreal.PostProcessVolume):
            pp_vol = a
        elif lbl.startswith("Ref Pylon") or lbl == "Runway Edge Y-660":
            actor_sub.destroy_actor(a)
            removed += 1

    log(f"Prepared template actors (removed {removed} old grey pylons)")
    if not all([aircraft, nose_rig, nose_player_cam, chase_cam, bridge, cam_stream, floor]):
        raise RuntimeError("Missing core template actors from L_FlightTest")

    # 4. Configure central 1.25 km airfield basin floor + sculpted 6 km x 6 km mountain-valley surround
    # Use M_TargetRange_Terrain (gridless world-space noise meadow/steppe) on BOTH basin & mountains for a seamless natural field!
    floor.set_actor_label("Target Range Airfield Basin 1.25km")
    floor.set_actor_location(unreal.Vector(0.0, 0.0, 0.0), False, False)
    floor.set_actor_scale3d(unreal.Vector(1260.0, 1260.0, 1.0))
    floor_smc = floor.get_component_by_class(unreal.StaticMeshComponent)
    floor_smc.set_material(0, terrain_mat)

    # NOTE: In UE Python, positional unreal.Rotator(r, p, y) is (roll, pitch, yaw)! Always use keyword args!
    # Interchange OBJ imported mountain height along -Y (bounds origin.y = -11600 cm);
    # roll=+90 deg rotates local -Y directly to world +Z up so the 6 km valley lies flat around the airfield!
    terrain_actor = spawn_mesh(
        actor_sub, terrain_mesh, "Target Range Mountain Valley 6km",
        unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(pitch=0.0, yaw=0.0, roll=90.0),
        unreal.Vector(1.0, 1.0, 1.0), terrain_mat,
        cast_shadow=True, folder="DistantTerrain",
    )
    t_orig, t_ext = terrain_actor.get_actor_bounds(False)
    log(
        f"Placed sculpted 6 km x 6 km mountain-valley terrain (roll=+90 deg) | "
        f"world bounds origin=({t_orig.x:.0f},{t_orig.y:.0f},{t_orig.z:.0f}) "
        f"ext=({t_ext.x:.0f},{t_ext.y:.0f},{t_ext.z:.0f}) cm"
    )

    # 5. Realistic Natural Daylight, SkyAtmosphere, Volumetric Clouds, Fog, and PostProcess
    if dir_light:
        dir_light.set_actor_label("Range Natural Sun Light")
        # Clear late-morning sun (44 deg elevation, angled behind-left of runway so forward hills & aircraft are richly front-lit!)
        dir_light.set_actor_rotation(unreal.Rotator(pitch=-44.0, yaw=38.0, roll=0.0), False)
        dlc = dir_light.get_component_by_class(unreal.DirectionalLightComponent)
        dlc.set_editor_property("intensity", 9.0)
        dlc.set_editor_property("light_color", unreal.Color(255, 249, 238, 255))
        dlc.set_editor_property("atmosphere_sun_light", True)
        dlc.set_editor_property("cast_shadows", True)
        dlc.set_editor_property("dynamic_shadow_distance_movable_light", 40000.0)
        dlc.set_editor_property("dynamic_shadow_cascades", 4)
        safe_set(dlc, "cast_cloud_shadows", True)
        log("Tuned DirectionalLight (44 deg natural sunlight, front-lighting flight corridor & distant ridges)")

    if sky_atmo:
        sky_atmo.set_actor_label("Range Sky Atmosphere")
        sac = sky_atmo.get_component_by_class(unreal.SkyAtmosphereComponent)
        safe_set(sac, "rayleigh_scattering_scale", 0.0331)
        safe_set(sac, "mie_scattering_scale", 0.0028)
        safe_set(sac, "mie_anisotropy", 0.80)
        safe_set(sac, "aerial_pespective_view_distance_scale", 1.0)
        log("Tuned SkyAtmosphere for crisp daylight sky")

    if sky_light:
        sky_light.set_actor_label("Range RealTime SkyLight")
        slc = sky_light.get_component_by_class(unreal.SkyLightComponent)
        safe_set(slc, "real_time_capture", True)
        safe_set(slc, "lower_hemisphere_is_solid_color", True)
        safe_set(slc, "lower_hemisphere_color", hex_linear("6E7B62"))
        safe_set(slc, "intensity", 1.85)
        log("Tuned SkyLight (real-time capture, warm ground-bounce lower hemisphere, intensity 1.85)")

    if height_fog:
        height_fog.set_actor_label("Range Aerial Height Fog")
        fc = height_fog.get_component_by_class(unreal.ExponentialHeightFogComponent)
        safe_set(fc, "fog_density", 0.00010)
        safe_set(fc, "fog_height_falloff", 0.20)
        safe_set(fc, "start_distance", 32000.0)
        safe_set(fc, "fog_max_opacity", 0.55)
        safe_set(fc, "fog_inscattering_color", hex_linear("B6D2F0"))
        log("Tuned ExponentialHeightFog for subtle distant mountain aerial perspective")

    if pp_vol:
        pp_vol.set_actor_label("Range Post Process Volume")
        pp = pp_vol.get_editor_property("settings")
        safe_set(pp, "override_bloom_intensity", True)
        safe_set(pp, "bloom_intensity", 0.08)
        safe_set(pp, "override_motion_blur_amount", True)
        safe_set(pp, "motion_blur_amount", 0.0)
        safe_set(pp, "override_ambient_occlusion_intensity", True)
        safe_set(pp, "ambient_occlusion_intensity", 0.22)
        safe_set(pp, "override_auto_exposure_bias", True)
        safe_set(pp, "auto_exposure_bias", 0.75)
        pp_vol.set_editor_property("settings", pp)
        log("Tuned PostProcessVolume (bright natural daylight, clean shadows, zero motion blur)")

    cloud_actor = actor_sub.spawn_actor_from_class(unreal.VolumetricCloud, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0, 0, 0))
    if cloud_actor:
        cloud_actor.set_actor_label("Range Volumetric Clouds")
        cloud_actor.set_folder_path(unreal.Name("Lighting"))
        vcc = cloud_actor.get_component_by_class(unreal.VolumetricCloudComponent)
        if vcc:
            safe_set(vcc, "layer_bottom_altitude", 1.6)
            safe_set(vcc, "layer_height", 5.5)
            safe_set(vcc, "tracing_start_max_distance", 350.0)
            safe_set(vcc, "tracing_max_distance", 65.0)
            cloud_mat = unreal.load_asset("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")
            if cloud_mat:
                safe_set(vcc, "material", cloud_mat)
                log("Spawned VolumetricCloud with m_SimpleVolumetricCloud_Inst (base 1.6 km)")

    # 6. Professional Airfield Infrastructure (Flush Apron, Taxiway, Hangar, GCS, Upright Telemetry Mast, Windsock)
    # Runway Launch Strip occupies X=[-2000..+18000] cm, Y=[-700..+700] cm, top Z=1.35 cm.
    # Apron occupies X=[-3800..-200] cm (36m), Y=[-4800..-2000] cm (28m), top Z=1.35 cm (zero overlap!).
    # Taxiway connects Y=-2000 flush to Y=-700 (13m span), X=[-1200..-200] cm (10m wide), top Z=1.35 cm.
    spawn_box(actor_sub, "Airfield Apron Pad", unreal.Vector(-2000.0, -3400.0, 0.60),
              unreal.Rotator(0, 0, 0), unreal.Vector(36.0, 28.0, 0.015), apron_mi, False, "Airfield/Infrastructure")
    spawn_box(actor_sub, "Airfield Taxiway Connector", unreal.Vector(-700.0, -1350.0, 0.60),
              unreal.Rotator(0, 0, 0), unreal.Vector(10.0, 13.0, 0.015), runway_mi, False, "Airfield/Infrastructure")

    # Split west runway edge line cleanly around the taxiway mouth (X=[-1200..-200] stays open!)
    spawn_box(actor_sub, "Runway Edge West South", unreal.Vector(-1600.0, -660.0, 1.55),
              unreal.Rotator(0, 0, 0), unreal.Vector(8.0, 0.22, 0.01), marking_mi, False, "Airfield/Infrastructure")
    spawn_box(actor_sub, "Runway Edge West North", unreal.Vector(8900.0, -660.0, 1.55),
              unreal.Rotator(0, 0, 0), unreal.Vector(182.0, 0.22, 0.01), marking_mi, False, "Airfield/Infrastructure")

    # Crisp Taxiway edge stripes & centerline (flush on top at Z=1.55 cm, no z-fighting)
    for tx_edge in (-1170.0, -230.0):
        spawn_box(actor_sub, f"Taxiway Edge X{int(tx_edge)}", unreal.Vector(tx_edge, -1350.0, 1.55),
                  unreal.Rotator(0, 0, 0), unreal.Vector(0.20, 12.8, 0.01), marking_mi, False, "Airfield/Infrastructure")
    spawn_box(actor_sub, "Taxiway Centerline", unreal.Vector(-700.0, -1350.0, 1.60),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.22, 12.6, 0.01), orange_mi, False, "Airfield/Infrastructure")

    # Clean Apron perimeter markings (east/north/south edges)
    spawn_box(actor_sub, "Apron Edge North", unreal.Vector(-230.0, -3400.0, 1.55),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.20, 27.6, 0.01), marking_mi, False, "Airfield/Infrastructure")
    spawn_box(actor_sub, "Apron Edge South", unreal.Vector(-3770.0, -3400.0, 1.55),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.20, 27.6, 0.01), marking_mi, False, "Airfield/Infrastructure")
    spawn_box(actor_sub, "Apron Edge West", unreal.Vector(-2000.0, -4770.0, 1.55),
              unreal.Rotator(0, 0, 0), unreal.Vector(35.6, 0.20, 0.01), marking_mi, False, "Airfield/Infrastructure")
    spawn_box(actor_sub, "Apron Edge East South", unreal.Vector(-2500.0, -2030.0, 1.55),
              unreal.Rotator(0, 0, 0), unreal.Vector(25.6, 0.20, 0.01), marking_mi, False, "Airfield/Infrastructure")

    # Modular UAV Hangar (cleanly seated on west-south apron with open staging pad in front of door)
    spawn_box(actor_sub, "UAV Hangar Body", unreal.Vector(-2650.0, -3950.0, 351.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(18.0, 14.0, 7.0), hangar_wall, True, "Airfield/Hangar")
    spawn_box(actor_sub, "UAV Hangar Roof", unreal.Vector(-2650.0, -3950.0, 726.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(19.0, 15.0, 0.65), hangar_roof, True, "Airfield/Hangar")
    spawn_box(actor_sub, "UAV Hangar Trim", unreal.Vector(-2650.0, -3240.0, 651.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(18.2, 0.25, 0.6), orange_mi, False, "Airfield/Hangar")
    spawn_box(actor_sub, "UAV Hangar Door", unreal.Vector(-2650.0, -3245.0, 261.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(11.0, 0.2, 5.2), dark_mi, False, "Airfield/Hangar")

    # Ground Control Station (GCS) Shelter (cleanly seated on north-west apron, well clear of taxiway)
    spawn_box(actor_sub, "GCS Control Shelter", unreal.Vector(-950.0, -3500.0, 151.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(6.2, 3.4, 3.0), hangar_wall, True, "Airfield/GCS")
    spawn_box(actor_sub, "GCS Roof Trim", unreal.Vector(-950.0, -3500.0, 311.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(6.4, 3.6, 0.22), hangar_roof, True, "Airfield/GCS")
    spawn_box(actor_sub, "GCS Accent Stripe", unreal.Vector(-950.0, -3325.0, 275.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(6.25, 0.12, 0.25), orange_mi, False, "Airfield/GCS")

    # Upright GCS Telemetry Antenna Mast placed cleanly in the open NW corner of the apron (plenty of clearance)
    mast_x, mast_y = -650.0, -4300.0
    spawn_box(actor_sub, "GCS Mast Base Pedestal", unreal.Vector(mast_x, mast_y, 26.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.9, 0.9, 0.5), dark_mi, True, "Airfield/GCS")
    spawn_cyl(actor_sub, "GCS Antenna Mast", unreal.Vector(mast_x, mast_y, 415.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.16, 0.16, 7.8), white_mi, True, "Airfield/GCS")
    spawn_box(actor_sub, "GCS Antenna Crossbar", unreal.Vector(mast_x, mast_y, 760.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.10, 1.80, 0.10), dark_mi, True, "Airfield/GCS")
    for wy in (-80.0, 80.0):
        spawn_cyl(actor_sub, f"GCS Omni Antenna {int(wy)}", unreal.Vector(mast_x, mast_y + wy, 825.0),
                  unreal.Rotator(0, 0, 0), unreal.Vector(0.06, 0.06, 1.35), white_mi, True, "Airfield/GCS")
        spawn_cyl(actor_sub, f"GCS Omni Tip {int(wy)}", unreal.Vector(mast_x, mast_y + wy, 895.0),
                  unreal.Rotator(0, 0, 0), unreal.Vector(0.08, 0.08, 0.12), orange_mi, False, "Airfield/GCS")
    spawn_mesh(actor_sub, "/Engine/BasicShapes/Sphere", "GCS Top Radome",
               unreal.Vector(mast_x, mast_y, 815.0), unreal.Rotator(0, 0, 0),
               unreal.Vector(0.42, 0.42, 0.32), white_mi, True, "Airfield/GCS")

    # Windsock Pole
    spawn_cyl(actor_sub, "Windsock Mast", unreal.Vector(3800.0, -2100.0, 320.0),
              unreal.Rotator(0, 0, 0), unreal.Vector(0.12, 0.12, 6.4), white_mi, True, "Airfield/Windsock")
    spawn_cyl(actor_sub, "Windsock Cone A", unreal.Vector(3800.0, -2030.0, 620.0),
              unreal.Rotator(pitch=0.0, yaw=0.0, roll=84.0), unreal.Vector(0.45, 0.45, 1.1), orange_mi, True, "Airfield/Windsock")
    spawn_cyl(actor_sub, "Windsock Cone B", unreal.Vector(3800.0, -1935.0, 610.0),
              unreal.Rotator(pitch=0.0, yaw=0.0, roll=82.0), unreal.Vector(0.36, 0.36, 0.9), white_mi, True, "Airfield/Windsock")

    # Clean flank distance markers (outside optical center so target stands out cleanly against sky)
    flank_markers = [
        ("Range Gate 100m L",  10000.0, -6500.0, 10.0),
        ("Range Gate 100m R",  10000.0,  6500.0, 10.0),
        ("Range Gate 250m L",  25000.0, -9500.0, 16.0),
        ("Range Gate 250m R",  25000.0,  9500.0, 16.0),
        ("Range Gate 450m L",  45000.0,-14000.0, 22.0),
        ("Range Gate 450m R",  45000.0, 14000.0, 22.0),
    ]
    for mlabel, mx, my, mh in flank_markers:
        spawn_cyl(actor_sub, mlabel, unreal.Vector(mx, my, mh * 50.0),
                  unreal.Rotator(0, 0, 0), unreal.Vector(0.55, 0.55, mh), white_mi, True, "Airfield/Markers")
        spawn_cyl(actor_sub, mlabel + " Cap", unreal.Vector(mx, my, mh * 100.0 + 90.0),
                  unreal.Rotator(0, 0, 0), unreal.Vector(0.85, 0.85, 1.8), orange_mi, False, "Airfield/Markers")

    # Organic perimeter pine groves (340 m - 620 m away around airfield basin edge)
    grove_centers = [
        (340.0, -240.0), (470.0, -290.0), (540.0, -170.0),
        (360.0,  260.0), (500.0,  280.0), (560.0,  150.0),
        (-180.0, -220.0), (-220.0, 210.0),
    ]
    tree_idx = 0
    for gx, gy in grove_centers:
        for k in range(5):
            ang = k * 1.2566 + gx * 0.01
            rad = 18.0 + (k % 3) * 14.0
            tx = (gx + math.cos(ang) * rad) * 100.0
            ty = (gy + math.sin(ang) * rad) * 100.0
            h_m = 9.0 + (k % 3) * 3.0
            spawn_cyl(actor_sub, f"TreeTrunk_{tree_idx:02d}", unreal.Vector(tx, ty, h_m * 22.0),
                      unreal.Rotator(0, 0, 0), unreal.Vector(0.45, 0.45, h_m * 0.44), trunk_mi, False, "Environment/Trees")
            spawn_cone(actor_sub, f"TreeCanopyA_{tree_idx:02d}", unreal.Vector(tx, ty, h_m * 62.0),
                       unreal.Rotator(0, 0, 0), unreal.Vector(h_m * 0.44, h_m * 0.44, h_m * 0.65), tree_mi, False, "Environment/Trees")
            spawn_cone(actor_sub, f"TreeCanopyB_{tree_idx:02d}", unreal.Vector(tx, ty, h_m * 92.0),
                       unreal.Rotator(0, 0, 0), unreal.Vector(h_m * 0.30, h_m * 0.30, h_m * 0.50), tree_mi, False, "Environment/Trees")
            tree_idx += 1
    log(f"Built airfield infrastructure + {tree_idx} layered perimeter conifers")

    # 7. Spawn Rival Talon 1400 (BP_TargetAircraft) at Close Follow initial pose
    rival_cls = target_bp.generated_class()
    rival_init_loc = unreal.Vector(780.0, -250.0, 330.0)   # (7.8 m N, -2.5 m E, 3.3 m AGL)
    rival_init_rot = unreal.Rotator(pitch=0.0, yaw=80.0, roll=0.0)
    rival = actor_sub.spawn_actor_from_class(rival_cls, rival_init_loc, rival_init_rot)
    if not rival:
        raise RuntimeError("Failed to spawn BP_TargetAircraft in L_TargetTrackingTest")
    rival.set_actor_label("Rival Talon 1400 (BP_TargetAircraft)")
    rival.set_folder_path(unreal.Name("Aircraft"))
    aircraft.set_folder_path(unreal.Name("Aircraft"))
    rival_move = rival.get_component_by_class(unreal.TalonTargetMovementComponent)
    if not rival_move:
        raise RuntimeError("Spawned BP_TargetAircraft is missing UTalonTargetMovementComponent!")
    rival_move.set_editor_property("route_preset", unreal.TalonTargetRoutePreset.CLOSE_FOLLOW)
    rival_move.set_editor_property("cruise_speed_mps", 9.5)
    rival_move.set_editor_property("auto_start_on_begin_play", False)
    log("Spawned Rival Talon 1400 (BP_TargetAircraft) at Close Follow start pose")

    # 8. Verify Main Aircraft, IMX477 Camera Rig, Flight Bridge, and TCP Camera Stream wiring
    rt_stream = unreal.EditorAssetLibrary.load_asset("/Game/Talon1400/RT_IMX477_Stream")
    rt_fullres = unreal.EditorAssetLibrary.load_asset("/Game/Talon1400/RT_IMX477_FullResolution")

    bridge.set_editor_property("target_aircraft", aircraft)
    bridge.set_editor_property("chase_camera_actor", chase_cam)
    bridge.reset_to_standby_pose()

    cam_stream.set_editor_property("flight_bridge", bridge)
    cam_stream.set_editor_property("render_target", rt_stream)

    cap = nose_rig.get_component_by_class(unreal.SceneCaptureComponent2D)
    if cap:
        cap.set_editor_property("texture_target", rt_stream)
        cap.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
        cap.set_editor_property("capture_every_frame", False)
        cap.set_editor_property("capture_on_movement", False)
        cap.set_editor_property("always_persist_rendering_state", True)
        cap.hide_actor_components(nose_player_cam)
        cap.hide_actor_components(nose_rig)
        # Match IMX477 SceneCapture2D exposure cleanly to natural daylight PIE viewport (no dark navy captures)
        cap_pp = cap.get_editor_property("post_process_settings")
        safe_set(cap_pp, "override_auto_exposure_bias", True)
        safe_set(cap_pp, "auto_exposure_bias", 0.95)
        safe_set(cap_pp, "override_motion_blur_amount", True)
        safe_set(cap_pp, "motion_blur_amount", 0.0)
        safe_set(cap_pp, "override_ambient_occlusion_intensity", True)
        safe_set(cap_pp, "ambient_occlusion_intensity", 0.22)
        cap.set_editor_property("post_process_settings", cap_pp)
        log(f"Verified IMX477_SceneCapture (FOV={cap.get_editor_property('fov_angle'):.2f} deg -> RT_IMX477_Stream, daylight exposure matched)")

    nose_player_cam.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.PLAYER0)
    chase_cam.set_editor_property("auto_activate_for_player", unreal.AutoReceiveInput.DISABLED)

    controls_comp = aircraft.get_component_by_class(unreal.TalonControlsComponent)
    if controls_comp:
        controls_comp.set_editor_property("show_on_screen_status", False)

    # 9. Spawn & wire ATalonTargetTrackingManager
    mgr = actor_sub.spawn_actor_from_class(
        unreal.TalonTargetTrackingManager,
        unreal.Vector(0.0, 0.0, 0.0),
        unreal.Rotator(0, 0, 0),
    )
    mgr.set_actor_label("Target Tracking Manager (GT + Debug UI)")
    mgr.set_folder_path(unreal.Name("TargetTracking"))
    mgr.set_editor_property("origin_world_cm", unreal.Vector(0.0, 0.0, 0.0))
    mgr.set_editor_property("main_aircraft", aircraft)
    mgr.set_editor_property("rival_aircraft", rival)
    mgr.set_editor_property("nose_camera_rig_actor", nose_rig)
    mgr.set_editor_property("nose_player_camera_actor", nose_player_cam)
    mgr.set_editor_property("flight_bridge", bridge)
    mgr.set_editor_property("stream_render_target", rt_stream)
    mgr.set_editor_property("full_res_render_target", rt_fullres)
    mgr.set_editor_property("lens_distortion_mi", lens_dist_mi)
    mgr.set_editor_property("log_rate_hz", 10.0)
    mgr.set_editor_property("auto_record_per_run", True)
    mgr.set_editor_property("save_synchronized_frames", False)
    mgr.set_editor_property("frame_save_every_n_samples", 5)
    mgr.set_editor_property("auto_start_scenario_on_begin_play", False)
    mgr.set_editor_property("show_hud", False)
    mgr.set_editor_property("show_debug_panel", True)
    mgr.set_editor_property("show_viewport_reticle", True)
    log("Spawned & wired ATalonTargetTrackingManager")

    # 10. Trigger initial capture to queue post-process shaders, flush all compilation, recapture SkyLight
    if cap and rt_stream:
        cap.capture_scene()
    mgr.finish_pending_shader_compilation()
    if sky_light:
        slc = sky_light.get_component_by_class(unreal.SkyLightComponent)
        if slc:
            slc.recapture_sky()
    mgr.finish_pending_shader_compilation()
    log("Finished pending shader compilation & recaptured SkyLight")

    # 11. Deterministic end-to-end verification
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    mgr.reset_scenario()
    s0 = mgr.compute_ground_truth_sample_now()

    def sget(obj, *names):
        for n in names:
            if hasattr(obj, n):
                return getattr(obj, n)
        raise AttributeError(f"None of {names} found on {type(obj)}")

    s0_dist = sget(s0, "distance3dm", "distance_3d_m")
    s0_fov = sget(s0, "fov", "in_fov")
    s0_px = sget(s0, "pixel_distorted4k")
    s0_bbox = sget(s0, "b_box_size_px4k")
    log(
        f"Initial Sample: dist={s0_dist:.2f}m in_fov={s0_fov} "
        f"px4k=({s0_px.x:.1f},{s0_px.y:.1f}) "
        f"bbox4k={s0_bbox.x:.1f}x{s0_bbox.y:.1f}px"
    )

    # Warm-up capture so TAA/EyeAdaptation settle, then export initial verification shots
    if cap and rt_stream:
        for _ in range(3):
            cap.capture_scene()
        # SceneCapture updates are queued; flush before reading the shared render target.
        # Without this, exports can contain the previous camera's frame or the target's
        # magenta clear color, which makes the saved verification images misleading.
        mgr.finish_pending_shader_compilation()
        unreal.RenderingLibrary.export_render_target(
            world, rt_stream, SHOT_DIR, "TargetTracking_NoseCam_Initial.png"
        )
        log("Exported TargetTracking_NoseCam_Initial.png")

    # Capture Chase Cam and Overview using rt_stream (1280x960, proper TargetGamma=2.2)
    if rt_stream:
        chase_cap = actor_sub.spawn_actor_from_class(
            unreal.SceneCapture2D, chase_cam.get_actor_location(), chase_cam.get_actor_rotation()
        )
        if chase_cap:
            cc = chase_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
            cc.set_editor_property("texture_target", rt_stream)
            cc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            cc.set_editor_property("capture_every_frame", False)
            cc.set_editor_property("fov_angle", 65.0)
            cc.capture_scene()
            mgr.finish_pending_shader_compilation()
            unreal.RenderingLibrary.export_render_target(
                world, rt_stream, SHOT_DIR, "TargetTracking_ChaseCam_Initial.png"
            )
            chase_cap.destroy_actor()
            log("Exported TargetTracking_ChaseCam_Initial.png")

        ov_loc = unreal.Vector(-1600.0, -1900.0, 1200.0)
        ov_rot = unreal.MathLibrary.find_look_at_rotation(ov_loc, unreal.Vector(2200.0, -400.0, 650.0))
        ov_cap = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, ov_loc, ov_rot)
        if ov_cap:
            oc = ov_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
            oc.set_editor_property("texture_target", rt_stream)
            oc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            oc.set_editor_property("capture_every_frame", False)
            oc.set_editor_property("fov_angle", 65.0)
            oc.capture_scene()
            mgr.finish_pending_shader_compilation()
            unreal.RenderingLibrary.export_render_target(
                world, rt_stream, SHOT_DIR, "TargetTracking_Overview.png"
            )
            ov_cap.destroy_actor()
            log("Exported TargetTracking_Overview.png")

        gcs_loc = unreal.Vector(650.0, -1450.0, 1600.0)
        gcs_rot = unreal.MathLibrary.find_look_at_rotation(gcs_loc, unreal.Vector(-1400.0, -2800.0, 220.0))
        gcs_cap = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, gcs_loc, gcs_rot)
        if gcs_cap:
            gc = gcs_cap.get_component_by_class(unreal.SceneCaptureComponent2D)
            gc.set_editor_property("texture_target", rt_stream)
            gc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            gc.set_editor_property("capture_every_frame", False)
            gc.set_editor_property("fov_angle", 65.0)
            gc.capture_scene()
            mgr.finish_pending_shader_compilation()
            unreal.RenderingLibrary.export_render_target(
                world, rt_stream, SHOT_DIR, "TargetTracking_GCS_Taxiway.png"
            )
            gcs_cap.destroy_actor()
            log("Exported TargetTracking_GCS_Taxiway.png")

        # Close-up verification of Rival Talon 1400 livery (red V-tail + main Talon orange moving surfaces)
        rloc = rival.get_actor_location()
        rcam_loc = rloc + unreal.Vector(-180.0, 140.0, 95.0)
        rcam_rot = unreal.MathLibrary.find_look_at_rotation(rcam_loc, rloc)
        rcap = actor_sub.spawn_actor_from_class(unreal.SceneCapture2D, rcam_loc, rcam_rot)
        if rcap:
            rc = rcap.get_component_by_class(unreal.SceneCaptureComponent2D)
            rc.set_editor_property("texture_target", rt_stream)
            rc.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
            rc.set_editor_property("capture_every_frame", False)
            rc.set_editor_property("fov_angle", 45.0)
            rc.capture_scene()
            mgr.finish_pending_shader_compilation()
            unreal.RenderingLibrary.export_render_target(
                world, rt_stream, SHOT_DIR, "TargetTracking_RivalCloseup.png"
            )
            rcap.destroy_actor()
            log("Exported TargetTracking_RivalCloseup.png")

    # Run deterministic verification across ALL FIVE repeatable scenario presets
    preset_specs = [
        ("verify_01_close_follow",   unreal.TalonTargetRoutePreset.CLOSE_FOLLOW,    120, 0.10),
        ("verify_02_approach",       unreal.TalonTargetRoutePreset.APPROACH,        120, 0.10),
        ("verify_03_lateral_pass",   unreal.TalonTargetRoutePreset.LATERAL_PASS,    120, 0.10),
        ("verify_04_distant_target", unreal.TalonTargetRoutePreset.DISTANT_TARGET,  120, 0.10),
        ("verify_05_exit_reenter",   unreal.TalonTargetRoutePreset.EXIT_AND_REENTER,140, 0.10),
    ]
    closest_frame_saved = False

    for sess_name, preset_enum, n_steps, dt in preset_specs:
        mgr.set_rival_route_preset(preset_enum)
        mgr.reset_scenario()
        mgr.start_logging(sess_name)
        in_fov_n = 0
        out_fov_n = 0
        in_av_n = 0
        min_d = 1e9
        max_d = 0.0
        min_az = 1e9
        max_az = -1e9
        max_pct = 0.0
        min_pct = 1e9

        for idx in range(n_steps):
            smp = mgr.step_scenario_deterministic(dt, True, False)
            smp_fov = sget(smp, "fov", "in_fov")
            smp_av = sget(smp, "hit_zone_av", "in_hit_zone_av")
            smp_pct = sget(smp, "b_box_max_pct", "bbox_max_pct")
            smp_dist = sget(smp, "distance3dm", "distance_3d_m")
            smp_az = sget(smp, "azimuth_deg")
            smp_px = sget(smp, "pixel_distorted4k")
            smp_bbox = sget(smp, "b_box_size_px4k")
            smp_t = sget(smp, "sim_time_sec")

            if smp_fov:
                in_fov_n += 1
                min_az = min(min_az, smp_az)
                max_az = max(max_az, smp_az)
                if smp_pct > 0.0:
                    min_pct = min(min_pct, smp_pct)
            else:
                out_fov_n += 1
            if smp_av:
                in_av_n += 1
            max_pct = max(max_pct, smp_pct)
            min_d = min(min_d, smp_dist)
            max_d = max(max_d, smp_dist)

            if (not closest_frame_saved) and preset_enum == unreal.TalonTargetRoutePreset.CLOSE_FOLLOW and smp_av and smp_dist < 10.5 and abs(smp_az) < 18.0:
                if cap and rt_stream:
                    cap.capture_scene()
                    mgr.finish_pending_shader_compilation()
                    unreal.RenderingLibrary.export_render_target(
                        world, rt_stream, SHOT_DIR, "TargetTracking_NoseCam_CenterPass.png"
                    )
                    log(
                        f"Exported TargetTracking_NoseCam_CenterPass.png "
                        f"(t={smp_t:.2f}s, dist={smp_dist:.1f}m, size={smp_pct:.1f}%, "
                        f"px4k=({smp_px.x:.1f},{smp_px.y:.1f}), bbox={smp_bbox.x:.1f}x{smp_bbox.y:.1f}px)"
                    )
                raw4k_path = mgr.capture_full_res_raw_snapshot()
                raw4k_size = os.path.getsize(raw4k_path) if raw4k_path and os.path.exists(raw4k_path) else 0
                yolo_path = os.path.splitext(raw4k_path)[0] + ".txt" if raw4k_path else ""
                yolo_txt = open(yolo_path).read().strip() if yolo_path and os.path.exists(yolo_path) else ""
                log(f"4K Raw IMX477 Capture: path={raw4k_path} size={raw4k_size} bytes | YOLO='{yolo_txt}'")
                if raw4k_size < 10000 or not yolo_txt:
                    raise RuntimeError(f"4056x3040 raw IMX477 snapshot or YOLO label failed! size={raw4k_size}, yolo='{yolo_txt}'")
                closest_frame_saved = True

        mgr.stop_logging()
        sdir = mgr.get_current_session_dir()
        csv_p = os.path.join(sdir, "ground_truth.csv")
        json_p = os.path.join(sdir, "ground_truth.json")
        if not (os.path.exists(csv_p) and os.path.exists(json_p)):
            raise RuntimeError(f"Missing CSV/JSON for {sess_name}")

        log(
            f"Preset [{sess_name}]: rows={mgr.get_logged_sample_count()} events={mgr.get_logged_event_count()} "
            f"in_fov={in_fov_n}/{n_steps} out_fov={out_fov_n} in_av={in_av_n} "
            f"dist=[{min_d:.1f}..{max_d:.1f}m] az=[{min_az:+.1f}..{max_az:+.1f}deg] "
            f"size=[{min_pct if min_pct < 1e8 else 0.0:.2f}%..{max_pct:.2f}%] locks={mgr.get_completed_lock_count()}"
        )

        # Distinct signature checks per preset
        if preset_enum == unreal.TalonTargetRoutePreset.CLOSE_FOLLOW:
            if in_fov_n < 80 or max_pct < 5.0:
                raise RuntimeError(f"CloseFollow failed signature: in_fov={in_fov_n}, max_pct={max_pct:.2f}%")
        elif preset_enum == unreal.TalonTargetRoutePreset.APPROACH:
            if (max_d - min_d) < 35.0 or max_pct < 4.5:
                raise RuntimeError(f"Approach failed signature: dist=[{min_d:.1f}..{max_d:.1f}], max_pct={max_pct:.2f}%")
        elif preset_enum == unreal.TalonTargetRoutePreset.LATERAL_PASS:
            if not (min_az < -15.0 and max_az > 15.0):
                raise RuntimeError(f"LateralPass failed signature: az=[{min_az:.1f}..{max_az:.1f}]")
        elif preset_enum == unreal.TalonTargetRoutePreset.DISTANT_TARGET:
            if min_d < 35.0 or in_fov_n < 50:
                raise RuntimeError(f"DistantTarget failed signature: min_d={min_d:.1f}, in_fov={in_fov_n}")
        elif preset_enum == unreal.TalonTargetRoutePreset.EXIT_AND_REENTER:
            if in_fov_n == 0 or out_fov_n == 0:
                raise RuntimeError(f"ExitAndReenter failed signature: in={in_fov_n}, out={out_fov_n}")

    if not closest_frame_saved:
        raise RuntimeError("Close center-pass & 4K raw capture did not trigger!")

    # Verify AIRBORNE air-to-air corridor encounter (simulating live JSBSim cruise at 100m AGL, 16.67 m/s North)
    aircraft.set_actor_location(unreal.Vector(0.0, 0.0, 10000.0), False, False)
    aircraft.set_actor_rotation(unreal.Rotator(pitch=1.5, yaw=0.0, roll=0.0), False)
    mgr.set_rival_route_preset(unreal.TalonTargetRoutePreset.CLOSE_FOLLOW)
    mgr.realign_rival_to_main_aircraft(True, 16.67)
    mgr.start_logging("verify_06_airborne_close_follow")
    air_in_av = 0
    air_min_d = 1e9
    air_max_d = 0.0
    air_max_pct = 0.0
    for k in range(80):  # 8.0 seconds of simultaneous 60 km/h airborne cruise
        aircraft.set_actor_location(unreal.Vector((k + 1) * 0.10 * 1667.0, 0.0, 10000.0), False, False)
        smp = mgr.step_scenario_deterministic(0.10, True, False)
        if sget(smp, "hit_zone_av", "in_hit_zone_av"):
            air_in_av += 1
        d = sget(smp, "distance3dm", "distance_3d_m")
        air_min_d = min(air_min_d, d)
        air_max_d = max(air_max_d, d)
        air_max_pct = max(air_max_pct, sget(smp, "b_box_max_pct", "bbox_max_pct"))
    mgr.stop_logging()
    log(
        f"Airborne Cruise Check (100m AGL, 16.7 m/s): in_av={air_in_av}/80 "
        f"dist=[{air_min_d:.1f}..{air_max_d:.1f}m] max_pct={air_max_pct:.2f}% locks={mgr.get_completed_lock_count()}"
    )
    if air_in_av < 50 or mgr.get_completed_lock_count() < 1:
        raise RuntimeError(f"Airborne CloseFollow encounter failed! in_av={air_in_av}, locks={mgr.get_completed_lock_count()}")

    # Restore standby pose + Close Follow default and verify exact repeatable reset
    bridge.reset_to_standby_pose()
    mgr.set_rival_route_preset(unreal.TalonTargetRoutePreset.CLOSE_FOLLOW)
    mgr.reset_scenario()
    s_ref = mgr.compute_ground_truth_sample_now()
    mgr.step_scenario_deterministic(1.5, False, False)
    mgr.reset_scenario()
    s_reset = mgr.compute_ground_truth_sample_now()
    pos_err = (sget(s_reset, "target_pos_ue_cm") - sget(s_ref, "target_pos_ue_cm")).length()
    t_reset = sget(s_reset, "sim_time_sec")
    log(f"Reset Repeatability Check: pos_err={pos_err:.6f} cm | sim_time={t_reset:.4f}s")
    if pos_err > 0.01 or abs(t_reset) > 1e-4:
        raise RuntimeError(f"Reset repeatability check failed! pos_err={pos_err}")

    # 12. Save /Game/Talon1400/L_TargetTrackingTest cleanly (leaving L_FlightTest untouched)
    if not unreal.EditorLoadingAndSavingUtils.save_map(world, TARGET_LEVEL):
        raise RuntimeError("Failed to save " + TARGET_LEVEL)
    log("SAVED /Game/Talon1400/L_TargetTrackingTest successfully!")
    log("PASSED: BP_TargetAircraft & L_TargetTrackingTest built, verified, and saved cleanly.")
except Exception as e:
    log("FAILED: " + repr(e))
    log(traceback.format_exc())
    raise
finally:
    with open(REPORT, "w") as f:
        f.write("\n".join(lines) + "\n")
