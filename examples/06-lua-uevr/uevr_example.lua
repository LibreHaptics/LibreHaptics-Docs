-- Przykład 06 — LuaJIT FFI + projekcja Unreal Engine (LH Z-up, centymetry) -> TCS
-- Tryby: --self-test | --demo | --parity-hex
-- Licencja: MIT OR Apache-2.0

local script_dir = debug.getinfo(1, "S").source:match("@(.*/)") or "./"
package.path = script_dir .. "../../sdk/lua/?.lua;" .. package.path

local lh = require("lh_client")
local bit = require("bit")

--- Projekcja Unreal Engine (lewoskrętny Z-up, yaw=0° -> +X przód, yaw=+90° -> +Y prawo, cm) -> TCS
local function project_unreal_to_tcs(dx_cm, dy_cm, dz_cm, yaw_deg)
    local rad = math.rad(yaw_deg)
    local cy, sy = math.cos(rad), math.sin(rad)
    -- fwd = (cy, sy, 0), right = (-sy, cy, 0)
    local local_fwd   =  dx_cm * cy + dy_cm * sy
    local local_right = -dx_cm * sy + dy_cm * cy
    local len = math.sqrt(local_fwd * local_fwd + local_right * local_right)
    local ux = (len > 1e-3) and (local_right / len) or 0.0
    local uz = (len > 1e-3) and (local_fwd   / len) or 1.0
    local ty = (dz_cm * 0.01) / 0.30
    if ty < -0.85 then ty = -0.85 elseif ty > 0.85 then ty = 0.85 end
    return ux, ty, uz
end

local function to_hex(str)
    return (str:gsub(".", function(c) return string.format("%02x", string.byte(c)) end))
end

local function build_parity_packet()
    return lh.make_parametric({
        sequence_id   = 42,
        bus_id        = lh.BUS.CRITICAL_IMPACT,
        zone_hint     = lh.ZONE.TORSO,
        flags         = bit.bor(lh.FLAGS.ACTIVE_BRAKING, lh.FLAGS.PREFER_EMS),
        x             = 0.0,
        y             = 0.5,
        z             = 1.0,
        spread_radius = 0.25,
        energy        = 1.0,
        sharpness     = 0.75,
        base_freq_hz  = 128.0,
        freq_glide_hz = -64.0,
        decay_ms      = 120.0,
        wave_shape    = lh.WAVE.SINE,
        effect_hash   = lh.fnv1a_32("Flashlight"),
    })
end

local mode = arg[1] or "--demo"

if mode == "--parity-hex" then
    print(to_hex(lh.packet_to_string(build_parity_packet())))
    os.exit(0)
end

if mode == "--self-test" then
    assert(lh.fnv1a_32("") == 0, "empty hash")
    assert(lh.fnv1a_32("Flashlight") == 0xE7060113, "Flashlight hash mismatch")
    assert(lh.fnv1a_32("FLASHLIGHT") == 0xE7060113, "lowercase fold mismatch")
    assert(lh.fnv1a_32("Shotgun2x")  == 0x850757E7, "Shotgun2x hash mismatch")

    -- Test projekcji Unreal Engine (yaw=0°: +X przód, +Y prawo; yaw=90°: +Y przód, -X prawo)
    local fx, _, fz = project_unreal_to_tcs(200, 0, 0, 0)
    local rx, _, rz = project_unreal_to_tcs(0, 200, 0, 0)
    local r90x, _, r90z = project_unreal_to_tcs(-200, 0, 0, 90)
    assert(math.abs(fz - 1.0) < 0.01 and math.abs(fx) < 0.01, "UE front")
    assert(math.abs(rx - 1.0) < 0.01 and math.abs(rz) < 0.01, "UE right")
    assert(math.abs(r90x - 1.0) < 0.01 and math.abs(r90z) < 0.01, "UE right yaw=90")

    local set_game = lh.packet_to_string(lh.make_set_active_game("uevr-demo"))
    assert(#set_game == 64 and string.byte(set_game, 14) == 3 and string.byte(set_game, 37) == 1)
    assert(set_game:sub(41, 49) == "uevr-demo")

    local stop = lh.packet_to_string(lh.make_stop_by_hash(0x850757E7))
    assert(#stop == 64 and string.byte(stop, 14) == 3 and string.byte(stop, 37) == 2)
    assert(string.byte(stop, 61) == 0xE7 and string.byte(stop, 64) == 0x85)

    -- Test wysyłki nieblokującej (na port docelowy bez crasha)
    local client = lh.new("127.0.0.1", tonumber(arg[2]) or 19800)
    client:send_set_active_game("uevr-demo")
    client:send_packet(build_parity_packet())
    client:close()

    print("[OK] LuaJIT FFI self-test PASSED (ABI=64B, FNV-1a, UE LH Z-up projection, Control)")
    os.exit(0)
end

-- Tryb --demo (wysyłka na 127.0.0.1:19800)
local host = arg[2] or lh.DEFAULT_HOST
local port = tonumber(arg[3]) or lh.DEFAULT_PORT
local client = lh.new(host, port)
client:send_set_active_game("uevr-demo")
local ux, ty, uz = project_unreal_to_tcs(150, 120, 10, 0)
client:send_parametric({
    bus_id        = lh.BUS.CRITICAL_IMPACT,
    zone_hint     = lh.ZONE.TORSO,
    flags         = bit.bor(lh.FLAGS.ACTIVE_BRAKING, lh.FLAGS.PREFER_EMS),
    x = ux, y = ty, z = uz, spread_radius = 0.40,
    energy = 0.90, sharpness = 0.90,
    base_freq_hz = 135.0, freq_glide_hz = -45.0, decay_ms = 115.0,
    wave_shape = lh.WAVE.SINE, effect_hash = lh.fnv1a_32("DamageBullet"),
})
print(string.format("[LuaJIT demo] Wyslano %d pakietow na %s:%d", client.packets_sent, host, port))
client:close()
