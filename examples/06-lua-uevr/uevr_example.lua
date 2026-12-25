-- Example 06 - LuaJIT FFI + Unreal Engine projection (LH Z-up, centimeters) -> TCS
-- Modes: --self-test | --demo | --parity-hex | --penetration-hex
-- License: MIT OR Apache-2.0

local script_dir = debug.getinfo(1, "S").source:match("@(.*[/\\])") or "./"
package.path = script_dir .. "../../sdk/lua/?.lua;" .. package.path

local lh = require("lh_client")
local ffi = require("ffi")
local bit = require("bit")

--- Unreal Engine projection (left-handed Z-up, yaw=0 deg -> +X forward, yaw=+90 deg -> +Y right, cm) -> TCS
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

local function build_penetration_parity_packet()
    return lh.make_penetration({
        sequence_id       = 43,
        bus_id            = lh.BUS.CRITICAL_IMPACT,
        zone_hint         = lh.ZONE.TORSO,
        flags             = bit.bor(lh.FLAGS.ACTIVE_BRAKING, lh.FLAGS.PREFER_EMS),
        entry_x           = 0.25,
        entry_y           = 0.25,
        entry_z           = 1.0,
        exit_dir_x        = 0.0,
        exit_dir_y        = 0.0,
        exit_dir_z        = -1.0,
        penetration_depth = 0.75,
        exit_energy       = 1.0,
        spread_radius     = 0.25,
    })
end

local function run_posix_loopback_test()
    pcall(ffi.cdef, [[
        int bind(int sockfd, const void* addr, uint32_t addrlen);
        int getsockname(int sockfd, void* addr, uint32_t* addrlen);
        long recv(int sockfd, void* buf, size_t len, int flags);
        uint16_t ntohs(uint16_t netshort);
    ]])
    local rx = ffi.C.socket(2, 2, 17)
    assert(rx >= 0, "failed to create loopback rx socket")

    local addr = ffi.new("lh_sockaddr_in")
    addr.sin_family = 2
    addr.sin_port = 0
    local ip_buf = ffi.new("uint32_t[1]")
    assert(ffi.C.inet_pton(2, "127.0.0.1", ip_buf) == 1)
    addr.sin_addr = ip_buf[0]
    assert(ffi.C.bind(rx, addr, ffi.sizeof(addr)) == 0, "failed to bind 127.0.0.1:0")

    local addr_len = ffi.new("uint32_t[1]", ffi.sizeof(addr))
    assert(ffi.C.getsockname(rx, addr, addr_len) == 0)
    local port = tonumber(ffi.C.ntohs(addr.sin_port))
    assert(port > 0, "invalid ephemeral port")

    local recv_buf = ffi.new("uint8_t[512]")
    local client = lh.new("127.0.0.1", port)

    -- 1. SetActiveGame
    assert(client:send_set_active_game("uevr-demo"))
    local n = tonumber(ffi.C.recv(rx, recv_buf, 512, 0))
    assert(n == 64 and recv_buf[0x0D] == lh.PAYLOAD.CONTROL and recv_buf[0x24] == lh.CONTROL_OP.SET_ACTIVE_GAME)

    -- 2. Single send without mutating caller's packet
    local reusable = lh.make_parametric({
        bus_id = lh.BUS.WEAPON_RECOIL, zone_hint = lh.ZONE.TORSO,
        flags = lh.FLAGS.SUPPRESS_EMS, x = 0.0, y = 0.2, z = 1.0,
        spread_radius = 0.3, energy = 0.7,
    })
    assert(reusable.sequence_id == 0)
    assert(client:send_packet(reusable))
    assert(reusable.sequence_id == 0, "send_packet must not mutate caller packet")
    n = tonumber(ffi.C.recv(rx, recv_buf, 512, 0))
    assert(n == 64 and recv_buf[0x08] == 1)

    -- 3. 2-packet batch (128 B)
    local p1 = lh.make_parametric({
        bus_id = lh.BUS.WEAPON_RECOIL, zone_hint = lh.ZONE.ARM_RIGHT,
        flags = bit.bor(lh.FLAGS.ACTIVE_BRAKING, lh.FLAGS.PREFER_EMS),
        x = 1.40, y = 0.35, z = 0.25, spread_radius = 0.28, energy = 0.85,
    })
    local p2 = lh.make_parametric({
        bus_id = lh.BUS.WEAPON_RECOIL, zone_hint = lh.ZONE.TORSO,
        flags = lh.FLAGS.SUPPRESS_EMS,
        x = 0.48, y = 0.58, z = 0.92, spread_radius = 0.55, energy = 0.70,
    })
    assert(client:send_batch({ p1, p2 }))
    assert(p1.sequence_id == 0 and p2.sequence_id == 0, "send_batch must not mutate caller packets")
    n = tonumber(ffi.C.recv(rx, recv_buf, 512, 0))
    assert(n == 128 and recv_buf[0x08] == 2 and recv_buf[0x48] == 3)

    -- 4. C.2 Penetration packet + StopByHash(0) guard
    assert(not client:send_stop_by_hash(0))
    assert(client:send_packet(build_penetration_parity_packet()))
    n = tonumber(ffi.C.recv(rx, recv_buf, 512, 0))
    assert(n == 64 and recv_buf[0x10] == 0x15)
    for i = 0x38, 0x3F do
        assert(recv_buf[i] == 0, "C.2 trailing bytes must be 0")
    end

    client:close()
    ffi.C.close(rx)
    return port
end

local mode = arg[1] or "--demo"

if mode == "--parity-hex" then
    print(to_hex(lh.packet_to_string(build_parity_packet())))
    os.exit(0)
end

if mode == "--penetration-hex" then
    print(to_hex(lh.packet_to_string(build_penetration_parity_packet())))
    os.exit(0)
end

if mode == "--self-test" then
    assert(lh.fnv1a_32("") == 0, "empty hash")
    assert(lh.fnv1a_32("Flashlight") == 0xE7060113, "Flashlight hash mismatch")
    assert(lh.fnv1a_32("FLASHLIGHT") == 0xE7060113, "lowercase fold mismatch")
    assert(lh.fnv1a_32("Shotgun2x")  == 0x850757E7, "Shotgun2x hash mismatch")

    -- Test Unreal Engine projection (yaw=0 deg: +X forward, +Y right; yaw=90 deg: +Y forward, -X right)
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

    local pen = lh.packet_to_string(build_penetration_parity_packet())
    assert(#pen == 64 and string.byte(pen, 17) == 0x15)
    assert(pen:sub(57, 64) == string.rep("\0", 8), "C.2 bytes 0x38..0x3F must be 0")

    if ffi.os ~= "Windows" then
        local port = run_posix_loopback_test()
        print(string.format("[OK] LuaJIT FFI self-test PASSED (ABI=64B C.1+C.2, FNV-1a, UE LH Z-up, batch=128B, port=%d)", port))
    else
        print("[OK] LuaJIT FFI pure self-test PASSED (ABI=64B C.1+C.2, FNV-1a, UE LH Z-up, Control)")
    end
    os.exit(0)
end

-- --demo mode (sends to 127.0.0.1:19800)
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
print(string.format("[LuaJIT demo] Sent %d packet(s) to %s:%d", client.packets_sent, host, port))
client:close()
