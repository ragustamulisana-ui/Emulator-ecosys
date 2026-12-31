-- =============================================================================
-- MyROM Tester v8 (Tahap C — Open-World / PowerVR GE8320 Verification ROM)
-- Standalone source ROM — pack with pack_myrom.py or load folder in Dev Mode.
-- =============================================================================
local ffi = require("ffi")
local math3d = require("scripts.math3d")

ffi.cdef[[
  int  myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t count);
  void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count);
]]

-- Button bitmasks (matches EngineBridge / VirtualGamepadOverlay / luajit_bridge.cpp)
local BTN_A      = 1
local BTN_B      = 2
local BTN_X      = 4
local BTN_Y      = 8
local BTN_START  = 1024
local BTN_SELECT = 2048

-- World & instancing constants
local TREE_COUNT = 224
local tree_buf   = ffi.new("float[?]", TREE_COUNT * 20)
local tree_meta  = {}

-- GPU handles
local mesh_ground = nil
local mesh_box    = nil
local mesh_tree0  = nil
local mesh_tree1  = nil
local fx_burst_id = 0

-- Reusable matrices (zero per-frame table garbage)
local mat_ground = math3d.identity()
local mat_tmp    = math3d.identity()
local mat_player = math3d.identity()
local mat_marker = math3d.identity()

-- Runtime test state
local quality_order = { "low", "balanced", "high" }
local quality_idx   = 2
local auto_scale    = false
local target_fps    = 60
local shadows_on    = true
local culling_on    = true
local keep_screen   = true
local panel_open    = false
local render_scale  = 1.0

-- Player state (feet-anchored capsule for phys.move_and_slide)
local player = {
    x = 0.0, y = 0.0, z = 8.0,
    vy = 0.0,
    yaw = 0.0,
    radius = 0.42,
    height = 1.65,
    step_h = 0.48,
    grounded = true,
    hit_wall = false,
    hit_tag = "-",
    dash_timer = 0.0,
}

-- Orbit camera state
local cam = {
    yaw = 0.0,
    pitch = 0.36,
    dist = 13.5,
}

-- Raycast target beacon
local beacon = {
    active = false,
    x = 0.0, y = 0.0, z = 0.0,
    tag = "none",
    dist = 0.0,
    pulse = 0.0,
}

-- Static AABB obstacles (visual + PhysWorld stay strictly synced)
local obstacles = {
    -- Central pedestal
    { cx = 0.0,  cy = 0.5,  cz = 0.0,  sx = 3.2, sy = 1.0, sz = 3.2, r = 0.32, g = 0.68, b = 0.85, tag = "pedestal" },
    -- Low step-up stairs toward pedestal (tests step_height=0.48)
    { cx = 0.0,  cy = 0.18, cz = 2.4,  sx = 2.6, sy = 0.36, sz = 1.4, r = 0.55, g = 0.62, b = 0.68, tag = "step_1" },
    { cx = 0.0,  cy = 0.36, cz = 1.85, sx = 2.6, sy = 0.72, sz = 0.9, r = 0.62, g = 0.68, b = 0.74, tag = "step_2" },
    -- Side walls & pillars (tests wall sliding + shadows)
    { cx = -7.5, cy = 1.4,  cz = -2.0, sx = 1.6, sy = 2.8, sz = 7.0, r = 0.72, g = 0.42, b = 0.38, tag = "west_wall" },
    { cx =  7.5, cy = 1.6,  cz = -2.0, sx = 2.2, sy = 3.2, sz = 2.2, r = 0.82, g = 0.68, b = 0.28, tag = "gold_pillar" },
    { cx =  7.5, cy = 1.0,  cz =  3.5, sx = 2.8, sy = 2.0, sz = 2.8, r = 0.44, g = 0.52, b = 0.82, tag = "east_block" },
    { cx = -4.2, cy = 0.75, cz = -6.5, sx = 3.6, sy = 1.5, sz = 1.6, r = 0.36, g = 0.78, b = 0.58, tag = "north_crate" },
    { cx =  3.5, cy = 2.2,  cz = -7.5, sx = 1.8, sy = 4.4, sz = 1.8, r = 0.74, g = 0.38, b = 0.68, tag = "tall_tower" },
}

-- Extra sphere collider marker (visually rendered as glowing orb box)
local orb_pos = { x = -3.8, y = 1.1, z = 4.2, r = 1.05 }

local elapsed = 0.0
local hud_timer = 0.0
local prompt_timer = 6.0
local prompt_visible = true
local screen_iw = 960
local screen_ih = 540
local last_check_summary = "Siap"

-- Deterministic pseudo-random helper so tree layout stays consistent across runs
local rng_state = 2463534242
local function next_rand()
    local x = rng_state
    x = (x * 1103515245 + 12345) % 2147483648
    rng_state = x
    return x / 2147483648.0
end

local function build_tree_layout()
    tree_meta = {}
    local placed = 0
    local attempts = 0
    while placed < TREE_COUNT and attempts < 4000 do
        attempts = attempts + 1
        local ang = next_rand() * math.pi * 2.0
        local dist = 12.5 + next_rand() * 34.0
        local tx = math.cos(ang) * dist
        local tz = math.sin(ang) * dist
        local scale = 0.78 + next_rand() * 0.55
        local yaw = next_rand() * math.pi * 2.0
        local tint = 0.85 + next_rand() * 0.25
        placed = placed + 1
        tree_meta[placed] = {
            x = tx, z = tz,
            scale = scale, yaw = yaw,
            phase = next_rand() * math.pi * 2.0,
            r = math.min(1.0, 0.88 * tint),
            g = math.min(1.0, 1.00 * tint),
            b = math.min(1.0, 0.90 * tint),
        }
    end
end

local function upload_trees(time_s)
    if not mesh_tree0 then return end
    for i = 1, #tree_meta do
        local tr = tree_meta[i]
        local sway = math.sin(time_s * 1.3 + tr.phase) * 0.03
        local base = (i - 1) * 20
        math3d.write_instance(
            tree_buf, base,
            tr.x, 0.0, tr.z,
            tr.yaw + sway,
            tr.scale, tr.scale, tr.scale,
            tr.r, tr.g, tr.b, 1.0
        )
    end
    ffi.C.myengine_update_instance_buffer_ffi(mesh_tree0, tree_buf, #tree_meta * 20, #tree_meta)
end

local function apply_quality(preset_name)
    for i, name in ipairs(quality_order) do
        if name == preset_name then quality_idx = i end
    end
    gfx.set_quality_preset(preset_name)
    if preset_name == "low" then
        shadows_on = false
        render_scale = 0.75
    elseif preset_name == "balanced" then
        shadows_on = true
        render_scale = 0.90
    else
        shadows_on = true
        render_scale = 1.00
    end
    ui.toast("Preset: " .. preset_name:upper())
    print("[v8] quality_preset -> " .. preset_name)
end

local function update_lod_state()
    if not mesh_tree0 then return end
    if culling_on and mesh_tree1 then
        gfx.set_frustum_culling(true)
        gfx.set_instance_cull_radius(mesh_tree0, 2.4, 72.0)
        gfx.set_lod_chain(mesh_tree0, mesh_tree1, 20.0, 72.0)
    else
        gfx.set_frustum_culling(false)
        gfx.set_instance_cull_radius(mesh_tree0, 0.0, 0.0)
        gfx.set_lod_chain(mesh_tree0, 0, 0.0, 0.0)
    end
end

local function save_state(slot)
    slot = slot or "slot1"
    local payload = string.format(
        '{"x":%.2f,"y":%.2f,"z":%.2f,"yaw":%.2f,"preset":"%s"}',
        player.x, player.y, player.z, cam.yaw, quality_order[quality_idx]
    )
    local ok = sys.save_json(slot, payload)
    local slots = sys.list_saves()
    local msg = string.format("Save %s: %s (total=%d)", slot, ok and "OK" or "GAGAL", #slots)
    ui.toast(msg)
    print("[v8] " .. msg .. " -> [" .. table.concat(slots, ", ") .. "]")
end

local function load_state(slot)
    slot = slot or "slot1"
    local raw = sys.load_json(slot)
    if not raw then
        ui.toast("Slot " .. slot .. " kosong")
        return
    end
    local x = tonumber(raw:match('"x":([%-%.%d]+)'))
    local y = tonumber(raw:match('"y":([%-%.%d]+)'))
    local z = tonumber(raw:match('"z":([%-%.%d]+)'))
    local yw = tonumber(raw:match('"yaw":([%-%.%d]+)'))
    local pr = raw:match('"preset":"([%a]+)"')
    if x and y and z then
        player.x, player.y, player.z, player.vy = x, y, z, 0.0
    end
    if yw then cam.yaw = yw end
    if pr then apply_quality(pr) end
    ui.toast("Loaded " .. slot)
    print("[v8] loaded " .. slot .. ": " .. raw)
end

local function delete_state(slot)
    slot = slot or "slot1"
    local ok = sys.delete_save(slot)
    local slots = sys.list_saves()
    local msg = string.format("Del %s: %s (sisa=%d)", slot, ok and "OK" or "GAGAL", #slots)
    ui.toast(msg)
    print("[v8] " .. msg)
end

local function run_self_check()
    local lines = {}
    local function chk(name, cond, detail)
        local tag = cond and "OK" or "FAIL"
        local line = string.format("[%s] %s%s", tag, name, detail and (" (" .. tostring(detail) .. ")") or "")
        lines[#lines + 1] = line
        print("[CHECK] " .. line)
    end

    local ver = engine.get_version()
    local api = engine.get_api_level()
    local p = sys.get_platform_info()
    local caps = engine.get_capabilities()
    local files = vfs.list_dir("")
    local rom_sz = vfs.get_file_size("rom.json")
    local st = sys.get_memory_stats()

    chk("engine.version", ver ~= nil, ver .. " API=" .. tostring(api))
    chk("platform", p ~= nil, tostring(p.gpu) .. " " .. tostring(p.screen_w) .. "x" .. tostring(p.screen_h))
    chk("cap.astc_ktx", caps.astc_ktx == true, tostring(caps.astc_ktx))
    chk("cap.instance_culling", caps.instance_culling == true, tostring(caps.instance_culling))
    chk("cap.lod_chain", caps.lod_chain == true, tostring(caps.lod_chain))
    chk("cap.phys_world", caps.phys_world == true, tostring(caps.phys_world))
    chk("cap.screen_to_ray", caps.screen_to_ray == true, tostring(caps.screen_to_ray))
    chk("cap.dynamic_render_scale", caps.dynamic_render_scale == true, tostring(caps.dynamic_render_scale))
    chk("cap.vfs_listing", #files >= 4, "files=" .. tostring(#files) .. ", rom.json=" .. tostring(rom_sz) .. "B")

    -- Quick physics raycast test down onto ground
    local hit, dist, _, _, _, _, _, _, tag = phys.raycast(0, 5, 0, 0, -1, 0, 20)
    chk("phys.raycast", hit == true, string.format("hit=%s tag=%s d=%.2f", tostring(hit), tostring(tag), dist or 0))

    -- Save/list/load/delete smoke test
    local saved_ok = sys.save_json("_selftest", '{"ok":true}')
    local listed = sys.list_saves()
    local found = false
    for _, s in ipairs(listed) do if s == "_selftest" then found = true end end
    local del_ok = sys.delete_save("_selftest")
    chk("multi_slot_save", saved_ok and found and del_ok, "slots=" .. tostring(#listed))

    chk("memory", st ~= nil, string.format("RSS=%.1fMB Lua=%dKB", (st.rss_kb or 0) / 1024, st.lua_heap_kb or 0))

    last_check_summary = string.format("v%s | %d files | %s", tostring(ver), #files, hit and "PHYS OK" or "PHYS FAIL")
    ui.toast("Self-check selesai! Lihat Terminal Log")
end

local function rebuild_panel()
    if not panel_open then
        ui.set_screen({
            type = "box",
            width = "fill",
            height = "fill",
            children = {
                {
                    id = "btn_open_menu",
                    type = "button",
                    text = "UJI v8",
                    variant = "tonal",
                    bg = "#0F172A",
                    color = "#2EE6A6",
                    align = "top_end",
                    margin_top = 56,
                    margin_end = 10,
                }
            }
        })
        return
    end

    ui.set_screen({
        type = "box",
        width = "fill",
        height = "fill",
        children = {
            {
                type = "card",
                align = "center_end",
                width = 280,
                padding = 12,
                margin_top = 56,
                margin_end = 12,
                margin_bottom = 12,
                bg = "#E60B1220",
                border_color = "#1E293B",
                radius = 16,
                children = {
                    {
                        type = "row",
                        width = "fill",
                        align = "space_between",
                        valign = "center",
                        children = {
                            { type = "text", text = "MyROM Tester v8", size = 14, weight = "bold", color = "#2EE6A6" },
                            { id = "btn_close_menu", type = "button", text = "TUTUP", variant = "outlined", color = "#CBD5E1" },
                        }
                    },
                    { type = "divider" },
                    {
                        type = "scroll",
                        direction = "vertical",
                        gap = 8,
                        children = {
                            { type = "text", text = "Preset Kualitas (" .. last_check_summary .. "):", size = 11, color = "#94A3B8" },
                            {
                                type = "row",
                                gap = 6,
                                children = {
                                    { id = "q_low", type = "button", text = "LOW", variant = (quality_order[quality_idx] == "low") and "filled" or "outlined" },
                                    { id = "q_bal", type = "button", text = "BAL", variant = (quality_order[quality_idx] == "balanced") and "filled" or "outlined" },
                                    { id = "q_hi",  type = "button", text = "HIGH", variant = (quality_order[quality_idx] == "high") and "filled" or "outlined" },
                                }
                            },
                            {
                                id = "sl_scale",
                                type = "slider",
                                label = "Render Scale",
                                min = 0.55,
                                max = 1.0,
                                value = render_scale,
                                color = "#2EE6A6",
                            },
                            { id = "tg_auto_scale", type = "toggle", label = "Auto Render Scale", checked = auto_scale },
                            { id = "tg_fps60",      type = "toggle", label = "Target 60 FPS (off=30)", checked = (target_fps >= 60) },
                            { id = "tg_shadows",    type = "toggle", label = "Shadow Map 512", checked = shadows_on },
                            { id = "tg_cull",       type = "toggle", label = "Culling + LOD Chain", checked = culling_on },
                            { id = "tg_awake",      type = "toggle", label = "Keep Screen On", checked = keep_screen },
                            { type = "divider" },
                            {
                                type = "row",
                                gap = 6,
                                children = {
                                    { id = "btn_save", type = "button", text = "SAVE", variant = "tonal", bg = "#134E4A", color = "#5EEAD4" },
                                    { id = "btn_load", type = "button", text = "LOAD", variant = "tonal", bg = "#1E3A8A", color = "#93C5FD" },
                                    { id = "btn_del",  type = "button", text = "DEL",  variant = "tonal", bg = "#4C1D24", color = "#FDA4AF" },
                                }
                            },
                            {
                                type = "row",
                                gap = 6,
                                children = {
                                    { id = "btn_burst", type = "button", text = "FX BURST", variant = "outlined", color = "#FCD34D" },
                                    { id = "btn_gc",    type = "button", text = "CLEAN GPU", variant = "outlined", color = "#38BDF8" },
                                }
                            },
                            { id = "btn_check", type = "button", text = "JALANKAN SELF-CHECK", bg = "#2EE6A6", color = "#052E16" },
                        }
                    }
                }
            }
        }
    })
end

local function handle_ui_event(id, event, value)
    if id == "btn_open_menu" and event == "click" then
        panel_open = true
        rebuild_panel()
    elseif id == "btn_close_menu" and event == "click" then
        panel_open = false
        rebuild_panel()
    elseif id == "q_low" and event == "click" then
        apply_quality("low")
        rebuild_panel()
    elseif id == "q_bal" and event == "click" then
        apply_quality("balanced")
        rebuild_panel()
    elseif id == "q_hi" and event == "click" then
        apply_quality("high")
        rebuild_panel()
    elseif id == "sl_scale" and event == "change" then
        local v = tonumber(value)
        if v then
            render_scale = math.max(0.55, math.min(1.0, v))
            gfx.set_render_scale(render_scale, auto_scale, target_fps)
        end
    elseif id == "tg_auto_scale" and event == "toggle" then
        auto_scale = (value == "true")
        gfx.set_render_scale(render_scale, auto_scale, target_fps)
        ui.toast("Auto Scale: " .. (auto_scale and "ON" or "OFF"))
    elseif id == "tg_fps60" and event == "toggle" then
        target_fps = (value == "true") and 60 or 30
        sys.set_target_fps(target_fps)
        gfx.set_render_scale(render_scale, auto_scale, target_fps)
        ui.toast("Target FPS: " .. tostring(target_fps))
    elseif id == "tg_shadows" and event == "toggle" then
        shadows_on = (value == "true")
        gfx.enable_shadows(shadows_on, 512, 28.0)
        ui.toast("Shadows: " .. (shadows_on and "ON" or "OFF"))
    elseif id == "tg_cull" and event == "toggle" then
        culling_on = (value == "true")
        update_lod_state()
        ui.toast("Culling + LOD: " .. (culling_on and "ON" or "OFF"))
    elseif id == "tg_awake" and event == "toggle" then
        keep_screen = (value == "true")
        sys.set_keep_screen_on(keep_screen)
        ui.toast("Keep Screen On: " .. (keep_screen and "ON" or "OFF"))
    elseif id == "btn_save" and event == "click" then
        save_state("slot1")
    elseif id == "btn_load" and event == "click" then
        load_state("slot1")
    elseif id == "btn_del" and event == "click" then
        delete_state("slot1")
    elseif id == "btn_burst" and event == "click" then
        if fx_burst_id > 0 then
            fx.burst(fx_burst_id, player.x, player.y + 1.0, player.z, 36)
        end
        sys.vibrate(25)
    elseif id == "btn_gc" and event == "click" then
        gfx.clear_unused_resources()
        collectgarbage("collect")
        ui.toast("Cleanup GPU & Lua GC selesai")
    elseif id == "btn_check" and event == "click" then
        run_self_check()
    end
end

function on_init()
    print("=== MyROM Tester v8 Init ===")
    print("Engine v" .. tostring(engine.get_version()) .. " (API " .. tostring(engine.get_api_level()) .. ")")

    local p = sys.get_platform_info()
    screen_iw = p.internal_w or 960
    screen_ih = p.internal_h or 540
    print(string.format("GPU: %s | %s | Screen %dx%d | Internal %dx%d | ASTC=%s",
        tostring(p.gpu), tostring(p.gl_version),
        p.screen_w or 0, p.screen_h or 0,
        p.internal_w or 0, p.internal_h or 0,
        tostring(p.astc)))

    -- Load 3D GLB assets
    local err
    mesh_ground, err = gfx.create_instanced_mesh("models/ground.glb", 1)
    if not mesh_ground then print("ground.glb error: " .. tostring(err)) end
    if mesh_ground then
        gfx.set_material_state(mesh_ground, { cast_shadow = false, receive_shadow = true, double_sided = false })
    end

    mesh_box, err = gfx.create_instanced_mesh("models/box.glb", 1)
    if not mesh_box then print("box.glb error: " .. tostring(err)) end

    mesh_tree0, err = gfx.create_instanced_mesh("models/tree_lod0.glb", TREE_COUNT)
    if not mesh_tree0 then print("tree_lod0.glb error: " .. tostring(err)) end

    mesh_tree1, err = gfx.create_instanced_mesh("models/tree_lod1.glb", TREE_COUNT)
    if not mesh_tree1 then print("tree_lod1.glb error: " .. tostring(err)) end

    -- Setup PhysWorld colliders matching visuals
    phys.create_world()
    phys.add_collider("plane", { normal = { 0, 1, 0 }, d = 0.0 }, "ground", 1)
    for _, ob in ipairs(obstacles) do
        phys.add_collider("aabb", {
            center = { ob.cx, ob.cy, ob.cz },
            size = { ob.sx, ob.sy, ob.sz },
            tag = ob.tag,
        })
    end
    phys.add_collider("sphere", { center = { orb_pos.x, orb_pos.y, orb_pos.z }, radius = orb_pos.r, tag = "orb" })

    -- Trees + LOD chain + frustum/distance culling
    build_tree_layout()
    upload_trees(0.0)
    update_lod_state()

    -- Atmosphere, Sun Disc, Shadows & Post-FX
    gfx.set_sky_gradient(0.08, 0.22, 0.44, 0.42, 0.68, 0.78, 0.14, 0.24, 0.20)
    gfx.set_sun_disc(0.45, 0.62, 0.55, 3.2, 1.0, 0.94, 0.76, 0.45)
    gfx.set_light_dir(0.45, 0.78, 0.52)
    gfx.set_sun_color(1.0, 0.96, 0.88)
    gfx.set_ambient_color(0.32, 0.38, 0.46)
    gfx.set_fog(0.36, 0.58, 0.68, 22.0, 74.0)
    gfx.enable_shadows(shadows_on, 512, 28.0)
    gfx.set_post_fx({ bloom = true, bloom_intensity = 0.75, cas_sharpness = 0.45, vignette = 0.18, exposure = 1.02, saturation = 1.06 })

    -- Native 3D Particle Emitter
    fx_burst_id = fx.create_emitter({
        tex_id = 0,
        max_particles = 128,
        emit_rate = 0.0,
        life_min = 0.45,
        life_max = 1.1,
        size_start = 0.30,
        size_end = 0.04,
        speed_min = 1.5,
        speed_max = 4.2,
        spread = 1.2,
        gravity = -4.5,
        color_start = { 0.25, 0.96, 0.72, 0.95 },
        color_end = { 0.98, 0.82, 0.25, 0.0 },
        additive = true,
        active = true,
    })

    sys.set_keep_screen_on(keep_screen)
    sys.set_target_fps(target_fps)

    ui.on_event(handle_ui_event)
    rebuild_panel()
    run_self_check()
    ui.prompt("Geser layar=kamera | Tap=raycast 3D | START=Menu")
end

function on_update(dt)
    if dt > 0.05 then dt = 0.05 end
    elapsed = elapsed + dt
    beacon.pulse = beacon.pulse + dt * 4.0

    -- Auto-hide hint prompt after a few seconds or on first interaction
    if prompt_visible then
        prompt_timer = prompt_timer - dt
        if prompt_timer <= 0.0 then
            prompt_visible = false
            ui.prompt("")
        end
    end

    -- Orbit camera via free-screen drag & pinch zoom
    local dx_cam, dy_cam = input.get_camera_drag()
    if prompt_visible and (math.abs(dx_cam) > 0.002 or math.abs(dy_cam) > 0.002) then
        prompt_visible = false
        ui.prompt("")
    end
    cam.yaw = cam.yaw - dx_cam * 4.2
    cam.pitch = math.max(0.14, math.min(1.18, cam.pitch + dy_cam * 3.2))
    local pz = input.get_pinch_zoom()
    if math.abs(pz) > 0.0001 then
        cam.dist = math.max(6.0, math.min(30.0, cam.dist - pz * 18.0))
    end

    -- Player movement relative to camera yaw
    local lx, ly = input.get_left_stick()
    local speed = 6.2
    if input.is_button_pressed(BTN_B) then
        player.dash_timer = 0.22
        if fx_burst_id > 0 then fx.burst(fx_burst_id, player.x, player.y + 0.6, player.z, 18) end
        sys.vibrate(20)
    end
    if player.dash_timer > 0.0 then
        player.dash_timer = player.dash_timer - dt
        speed = 13.5
    end

    local fwd_x = -math.sin(cam.yaw)
    local fwd_z = -math.cos(cam.yaw)
    local right_x = math.cos(cam.yaw)
    local right_z = -math.sin(cam.yaw)
    local mv_x = right_x * lx + fwd_x * (-ly)
    local mv_z = right_z * lx + fwd_z * (-ly)
    local mv_len = math.sqrt(mv_x * mv_x + mv_z * mv_z)
    if mv_len > 1.0 then
        mv_x, mv_z = mv_x / mv_len, mv_z / mv_len
    end
    if mv_len > 0.08 then
        player.yaw = math.atan2(mv_x, mv_z)
    end

    -- Jump & gravity
    if input.is_button_pressed(BTN_A) and player.grounded then
        player.vy = 8.4
        player.grounded = false
        sys.vibrate(15)
    end
    player.vy = player.vy - 20.0 * dt

    local nx, ny, nz, hit_g, hit_w, hit_tag = phys.move_and_slide(
        player.x, player.y, player.z,
        mv_x * speed * dt, player.vy * dt, mv_z * speed * dt,
        player.radius, player.height, player.step_h
    )
    player.x = math.max(-44.0, math.min(44.0, nx))
    player.y = ny
    player.z = math.max(-44.0, math.min(44.0, nz))
    if hit_g and player.vy < 0.0 then player.vy = 0.0 end
    player.grounded = hit_g
    player.hit_wall = hit_w
    player.hit_tag = (hit_tag and hit_tag ~= "") and hit_tag or "-"

    -- Quick action buttons
    if input.is_button_pressed(BTN_X) then
        quality_idx = (quality_idx % #quality_order) + 1
        apply_quality(quality_order[quality_idx])
        if panel_open then rebuild_panel() end
    end
    if input.is_button_pressed(BTN_Y) then
        save_state("slot1")
    end
    if input.is_button_pressed(BTN_START) then
        panel_open = not panel_open
        rebuild_panel()
    end
    if input.is_button_pressed(BTN_SELECT) then
        run_self_check()
    end

    -- Update camera LookAt + Perspective
    local target_x = player.x
    local target_y = player.y + 1.15
    local target_z = player.z
    local horiz = math.cos(cam.pitch) * cam.dist
    local cx = target_x + math.sin(cam.yaw) * horiz
    local cy = target_y + math.sin(cam.pitch) * cam.dist
    local cz = target_z + math.cos(cam.yaw) * horiz
    gfx.set_view_proj_3d(cx, cy, cz, target_x, target_y, target_z, 54.0, 0.2, 160.0)
    if shadows_on then
        gfx.set_shadow_focus(player.x, player.y, player.z, 28.0)
    end

    -- Screen tap -> 3D ray -> PhysWorld raycast
    local tapped, tx, ty = input.get_tap()
    if tapped then
        if prompt_visible then
            prompt_visible = false
            ui.prompt("")
        end
        local ox, oy, oz, rdx, rdy, rdz = gfx.screen_to_ray(tx, ty)
        local hit, dist, hx, hy, hz, _, _, _, rtag = phys.raycast(ox, oy, oz, rdx, rdy, rdz, 120.0)
        if hit then
            beacon.active = true
            beacon.x, beacon.y, beacon.z = hx, hy, hz
            beacon.tag = (rtag and rtag ~= "") and rtag or "surface"
            beacon.dist = dist
            if fx_burst_id > 0 then fx.burst(fx_burst_id, hx, hy + 0.15, hz, 24) end
            ui.toast(string.format("Ray hit: %s (%.1fm)", beacon.tag, dist))
            print(string.format("[RAY] tap(%.2f,%.2f) -> %s @ (%.1f,%.1f,%.1f) d=%.2f", tx, ty, beacon.tag, hx, hy, hz, dist))
        else
            ui.toast("Ray: langit (miss)")
        end
    end

    -- Gentle wind sway on trees (throttled to ~30 Hz CPU writes to stay easy on Helio P35)
    upload_trees(elapsed)

    -- Orbiting dynamic point light above central pedestal
    gfx.set_point_lights({
        {
            x = math.cos(elapsed * 1.1) * 4.2,
            y = 3.0 + math.sin(elapsed * 2.0) * 0.4,
            z = math.sin(elapsed * 1.1) * 4.2,
            r = 1.0, g = 0.85, b = 0.45,
            radius = 14.0,
            intensity = 1.4,
        },
        {
            x = orb_pos.x, y = orb_pos.y + 0.5, z = orb_pos.z,
            r = 0.25, g = 0.90, b = 0.98,
            radius = 9.0,
            intensity = 1.0,
        },
    })

    -- Update native Compose top HUD every ~0.2s
    hud_timer = hud_timer + dt
    if hud_timer >= 0.2 then
        hud_timer = 0.0
        local st = sys.get_memory_stats()
        local p = sys.get_platform_info()
        screen_iw = (p and p.internal_w) or screen_iw
        screen_ih = (p and p.internal_h) or screen_ih
        ui.set_hud({
            position = "top_center",
            compact = true,
            theme = "dark",
            alpha = 0.78,
            tool = culling_on and "CULL ON" or "CULL OFF",
            inst = tostring(st.instances or 0),
            tris = tostring(st.triangles or 0),
            dr = tostring(st.draw_calls or 0),
        })
    end
end

function on_draw()
    -- Ground
    if mesh_ground then
        gfx.draw_mesh(mesh_ground, mat_ground, 0, 0, 1.0, 1.0, 1.0, 1.0)
    end

    -- Static obstacles (match PhysWorld colliders)
    if mesh_box then
        for _, ob in ipairs(obstacles) do
            math3d.trs(mat_tmp, ob.cx, ob.cy, ob.cz, 0.0, ob.sx, ob.sy, ob.sz)
            gfx.draw_mesh(mesh_box, mat_tmp, 0, 0, ob.r, ob.g, ob.b, 1.0)
        end
        -- Sphere collider visual marker (rotating diamond-ish cube)
        math3d.trs(mat_tmp, orb_pos.x, orb_pos.y + math.sin(elapsed * 2.4) * 0.12, orb_pos.z, elapsed * 1.2, 1.4, 1.4, 1.4)
        gfx.draw_mesh(mesh_box, mat_tmp, 0, 0, 0.20, 0.88, 0.98, 1.0)

        -- Player capsule visual stand-in (feet anchored at player.y)
        math3d.trs(mat_player, player.x, player.y + 0.82, player.z, player.yaw, 0.72, 1.64, 0.72)
        local pr, pg, pb = 0.20, 0.92, 0.65
        if player.hit_wall then pr, pg, pb = 0.98, 0.45, 0.36 end
        gfx.draw_mesh(mesh_box, mat_player, 0, 0, pr, pg, pb, 1.0)

        -- Raycast target beacon
        if beacon.active then
            local s = 0.42 + math.sin(beacon.pulse) * 0.10
            math3d.trs(mat_marker, beacon.x, beacon.y + s * 0.5 + 0.05, beacon.z, beacon.pulse * 0.6, s, s * 1.8, s)
            gfx.draw_mesh(mesh_box, mat_marker, 0, 0, 1.0, 0.86, 0.28, 1.0)
        end
    end

    -- 224 instanced trees (C++ frustum/distance culling + automatic LOD0 -> LOD1)
    if mesh_tree0 then
        gfx.draw_instanced(mesh_tree0, 0, 0, #tree_meta)
    end

end

function on_draw_glow()
    -- Subtle center glow reticle (auto-centered for adaptive aspect resolution)
    gfx.draw_sprite(0, screen_iw * 0.5 - 3, screen_ih * 0.5 - 3, 6, 6, 0.22, 0.94, 0.72, 0.45)
end

function on_pause()
    print("[v8] on_pause()")
end

function on_resume()
    print("[v8] on_resume()")
end
