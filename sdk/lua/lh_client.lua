-- LibreHaptics - single-file UDP client for LuaJIT FFI (e.g. UEVR / Unreal Engine VR)
-- Zero external libraries (native ws2_32 on Windows / libc on POSIX/Linux).
-- Safe to hot-reload in UEVR (guarded ffi.cdef). License: MIT OR Apache-2.0

local ffi = require("ffi")
local bit = require("bit")

if not pcall(ffi.sizeof, "LH_EventPacket") then
    ffi.cdef[[
    #pragma pack(push, 8)
    typedef struct {
        uint64_t target_display_time_ns; /* 0x00 */
        uint32_t sequence_id;            /* 0x08 */
        uint8_t  bus_id;                 /* 0x0C */
        uint8_t  payload_type;           /* 0x0D */
        uint8_t  zone_hint;              /* 0x0E */
        uint8_t  reserved_byte;          /* 0x0F */
        uint16_t flags;                  /* 0x10 */
        uint16_t reserved_flags;         /* 0x12 */
        float    entry_pos[3];           /* 0x14 */
        float    spread_radius;          /* 0x20 */
        union {
            struct {
                float    energy;           /* 0x24 */
                float    attack_sharpness; /* 0x28 */
                float    base_freq_hz;     /* 0x2C */
                float    freq_glide_hz;    /* 0x30 */
                float    decay_ms;         /* 0x34 */
                uint8_t  wave_shape;       /* 0x38 */
                uint8_t  reserved[3];      /* 0x39 */
                uint32_t effect_hash;      /* 0x3C */
            } synth;
            struct {
                float   exit_dir[3];       /* 0x24 */
                float   penetration_depth; /* 0x30 */
                float   exit_energy;       /* 0x34 */
                uint8_t reserved[8];       /* 0x38..0x3F */
            } trajectory;
            struct {
                uint32_t pcm_offset;       /* 0x24 */
                uint32_t sample_count;     /* 0x28 */
                uint16_t sample_rate;      /* 0x2C */
                uint8_t  bit_depth;        /* 0x2E */
                uint8_t  channels;         /* 0x2F */
                uint8_t  reserved[16];     /* 0x30 */
            } pcm_stream;
            struct {
                uint8_t control_op;        /* 0x24 */
                uint8_t reserved[3];       /* 0x25 */
                char    game_id[24];       /* 0x28..0x3F */
            } control;
            struct {
                uint8_t  control_op;       /* 0x24 */
                uint8_t  reserved[23];     /* 0x25..0x3B */
                uint32_t effect_hash;      /* 0x3C..0x3F */
            } control_stop;
        } payload;
    } LH_EventPacket;
    #pragma pack(pop)
    ]]
end

if not pcall(ffi.sizeof, "lh_sockaddr_in") then
    ffi.cdef[[
    typedef struct {
        uint16_t sin_family;
        uint16_t sin_port;
        uint32_t sin_addr;
        uint8_t  sin_zero[8];
    } lh_sockaddr_in;
    ]]
end

assert(ffi.sizeof("LH_EventPacket") == 64, "LH_EventPacket must be exactly 64 bytes")
assert(ffi.offsetof("LH_EventPacket", "spread_radius") == 0x20, "spread_radius must be at 0x20")

local is_win = (ffi.os == "Windows")
local MSG_DONTWAIT = 0
if ffi.os == "Linux" then
    MSG_DONTWAIT = 0x40
elseif ffi.os == "OSX" or ffi.os == "BSD" then
    MSG_DONTWAIT = 0x80
end

local net
if is_win then
    if not pcall(ffi.sizeof, "LH_WSADATA") then
        -- Opaque 408-byte buffer safely covers both Win32 (400 B) and Win64 (408 B) WSADATA layouts.
        pcall(ffi.cdef, [[
            typedef struct { uint8_t raw[408]; } LH_WSADATA;
            int WSAStartup(uint16_t wVersionRequested, LH_WSADATA* lpWSAData);
            int WSACleanup(void);
            uintptr_t socket(int af, int type, int protocol);
            int ioctlsocket(uintptr_t s, long cmd, uint32_t* argp);
            int sendto(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen);
            int closesocket(uintptr_t s);
            uint16_t htons(uint16_t hostshort);
            uint32_t inet_addr(const char* cp);
        ]])
    end
    net = ffi.load("ws2_32")
else
    pcall(ffi.cdef, [[
        int socket(int domain, int type, int protocol);
        long sendto(int sockfd, const void* buf, size_t len, int flags, const void* dest_addr, uint32_t addrlen);
        int close(int fd);
        uint16_t htons(uint16_t hostshort);
        int inet_pton(int af, const char* src, void* dst);
    ]])
    net = ffi.C
end

local M = {
    DEFAULT_HOST      = "127.0.0.1",
    DEFAULT_PORT      = 19800,
    PACKET_SIZE_BYTES = 64,
    MAX_BATCH_PACKETS = 8,
    MAX_GAME_ID_BYTES = 24,

    BUS = {
        CRITICAL_IMPACT = 0,
        WEAPON_RECOIL   = 1,
        ENVIRONMENT     = 2,
        PLAYER_VITALS   = 3,
        UI_FEEDBACK     = 4,
    },
    PAYLOAD = {
        PARAMETRIC = 0,
        PCM_STREAM = 1,
        LEGACY     = 2,
        CONTROL    = 3,
    },
    CONTROL_OP = {
        NONE            = 0,
        SET_ACTIVE_GAME = 1,
        STOP_BY_HASH    = 2,
    },
    ZONE = {
        TORSO      = 0,
        HEAD       = 1,
        ARM_LEFT   = 2,
        ARM_RIGHT  = 3,
        HAND_LEFT  = 4,
        HAND_RIGHT = 5,
        FEET       = 6,
    },
    WAVE = {
        SINE     = 0,
        TRIANGLE = 1,
        SQUARE   = 2,
        NOISE    = 3,
        IMPULSE  = 4,
    },
    FLAGS = {
        NONE            = 0x0000,
        ACTIVE_BRAKING  = 0x0001,
        BYPASS_LIMITER  = 0x0002,
        PENETRATION     = 0x0004,
        HEADSHOT        = 0x0008,
        PREFER_EMS      = 0x0010,
        SUPPRESS_EMS    = 0x0020,
        REPLACE_BY_HASH = 0x0040,
        STOP_BY_HASH    = 0x0080,
        SUSTAINED       = 0x0100,
        SUPPRESS_VIBRO  = 0x0200,
    },
}

local function is_finite(v)
    return type(v) == "number" and v == v and v ~= math.huge and v ~= -math.huge
end

local function clamp_finite(v, lo, hi, fallback)
    if not is_finite(v) then return fallback end
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

--- Canonical 32-bit FNV-1a hash (UTF-8, ASCII A..Z -> a..z).
--- Uses FFI uint64_t arithmetic to avoid 53-bit Lua double precision loss.
--- Test vectors: "Flashlight" -> 0xE7060113, "Shotgun2x" -> 0x850757E7.
function M.fnv1a_32(name)
    if not name or #name == 0 then return 0 end
    local h = ffi.cast("uint32_t", 2166136261)
    local prime = ffi.cast("uint64_t", 16777619)
    for i = 1, #name do
        local c = string.byte(name, i)
        if c >= 65 and c <= 90 then
            c = c + 32
        end
        local x = ffi.cast("uint32_t", bit.bxor(tonumber(h), c))
        h = ffi.cast("uint32_t", ffi.cast("uint64_t", x) * prime)
    end
    return tonumber(h)
end

--- Builds a sanitized 64-byte Parametric packet (C.1; strips FLAGS.PENETRATION).
function M.make_parametric(opts)
    opts = opts or {}
    local pkt = ffi.new("LH_EventPacket") -- FFI zero-initializes all 64 bytes automatically
    local safe_flags = bit.band(opts.flags or 0, bit.bnot(M.FLAGS.PENETRATION), 0xFFFF)
    pkt.target_display_time_ns = opts.target_display_time_ns or 0
    pkt.sequence_id            = opts.sequence_id or 0
    pkt.bus_id                 = opts.bus_id or M.BUS.CRITICAL_IMPACT
    pkt.payload_type           = M.PAYLOAD.PARAMETRIC
    pkt.zone_hint              = opts.zone_hint or M.ZONE.TORSO
    pkt.flags                  = safe_flags
    pkt.entry_pos[0]           = is_finite(opts.x) and opts.x or 0.0
    pkt.entry_pos[1]           = is_finite(opts.y) and opts.y or 0.0
    pkt.entry_pos[2]           = is_finite(opts.z) and opts.z or 1.0
    pkt.spread_radius          = clamp_finite(opts.spread_radius == nil and 0.25 or opts.spread_radius, 0.01, 2.50, 0.25)
    pkt.payload.synth.energy           = clamp_finite(opts.energy or 0.0, 0.0, 2.0, 0.0)
    pkt.payload.synth.attack_sharpness = clamp_finite(opts.sharpness == nil and 0.8 or opts.sharpness, 0.0, 1.0, 0.5)
    pkt.payload.synth.base_freq_hz     = clamp_finite(opts.base_freq_hz == nil and 120.0 or opts.base_freq_hz, 5.0, 500.0, 120.0)
    pkt.payload.synth.freq_glide_hz    = clamp_finite(opts.freq_glide_hz or 0.0, -450.0, 450.0, 0.0)
    pkt.payload.synth.decay_ms         = clamp_finite(opts.decay_ms == nil and 95.0 or opts.decay_ms, 1.0, 10000.0, 95.0)
    pkt.payload.synth.wave_shape       = opts.wave_shape or M.WAVE.SINE
    pkt.payload.synth.effect_hash      = opts.effect_hash or 0
    return pkt
end

--- Builds a sanitized 64-byte C.2 Ballistic Trajectory (Penetration) packet.
--- Sets FLAGS.PENETRATION, normalizes exit_dir, and leaves bytes 0x38..0x3F strictly zeroed.
function M.make_penetration(opts)
    opts = opts or {}
    local pkt = ffi.new("LH_EventPacket")
    local safe_x = is_finite(opts.entry_x) and opts.entry_x or 0.0
    local safe_y = is_finite(opts.entry_y) and opts.entry_y or 0.0
    local safe_z = is_finite(opts.entry_z) and opts.entry_z or 1.0

    local nx, ny, nz = 0.0, 0.0, (safe_z < 0.0) and 1.0 or -1.0
    if is_finite(opts.exit_dir_x) and is_finite(opts.exit_dir_y) and is_finite(opts.exit_dir_z) then
        local len_sq = opts.exit_dir_x * opts.exit_dir_x +
                       opts.exit_dir_y * opts.exit_dir_y +
                       opts.exit_dir_z * opts.exit_dir_z
        if is_finite(len_sq) and len_sq > 1e-6 then
            local len = math.sqrt(len_sq)
            nx = opts.exit_dir_x / len
            ny = opts.exit_dir_y / len
            nz = opts.exit_dir_z / len
        end
    end

    local safe_flags = bit.band(bit.bor(opts.flags or M.FLAGS.ACTIVE_BRAKING, M.FLAGS.PENETRATION), 0xFFFF)
    pkt.target_display_time_ns               = opts.target_display_time_ns or 0
    pkt.sequence_id                          = opts.sequence_id or 0
    pkt.bus_id                               = opts.bus_id or M.BUS.CRITICAL_IMPACT
    pkt.payload_type                         = M.PAYLOAD.PARAMETRIC
    pkt.zone_hint                            = opts.zone_hint or M.ZONE.TORSO
    pkt.flags                                = safe_flags
    pkt.entry_pos[0]                         = safe_x
    pkt.entry_pos[1]                         = safe_y
    pkt.entry_pos[2]                         = safe_z
    pkt.spread_radius                        = clamp_finite(opts.spread_radius == nil and 0.16 or opts.spread_radius, 0.01, 2.50, 0.16)
    pkt.payload.trajectory.exit_dir[0]       = nx
    pkt.payload.trajectory.exit_dir[1]       = ny
    pkt.payload.trajectory.exit_dir[2]       = nz
    pkt.payload.trajectory.penetration_depth = clamp_finite(opts.penetration_depth or 0.0, 0.0, 1.0, 0.0)
    pkt.payload.trajectory.exit_energy       = clamp_finite(opts.exit_energy or 0.0, 0.0, 2.0, 0.0)
    return pkt
end

function M.make_set_active_game(game_id)
    local pkt = ffi.new("LH_EventPacket")
    pkt.payload_type = M.PAYLOAD.CONTROL
    pkt.payload.control.control_op = M.CONTROL_OP.SET_ACTIVE_GAME
    if game_id and #game_id > 0 then
        local trimmed = game_id:match("^%s*(.-)%s*$")
        local n = math.min(#trimmed, M.MAX_GAME_ID_BYTES)
        ffi.copy(pkt.payload.control.game_id, trimmed, n)
    end
    return pkt
end

function M.make_stop_by_hash(effect_hash, as_control)
    local pkt = ffi.new("LH_EventPacket")
    if as_control == nil or as_control then
        pkt.payload_type = M.PAYLOAD.CONTROL
        pkt.payload.control_stop.control_op = M.CONTROL_OP.STOP_BY_HASH
        pkt.payload.control_stop.effect_hash = effect_hash or 0
    else
        pkt.payload_type = M.PAYLOAD.PARAMETRIC
        pkt.flags = M.FLAGS.STOP_BY_HASH
        pkt.payload.synth.effect_hash = effect_hash or 0
    end
    return pkt
end

function M.packet_to_string(pkt)
    return ffi.string(pkt, 64)
end

local Client = {}
Client.__index = Client

local function alloc_seq(self)
    local seq = self.next_seq
    self.next_seq = self.next_seq + 1
    if self.next_seq > 0xFFFFFFFF then
        self.next_seq = 1
    end
    return seq
end

function M.new(host, port)
    host = (host and #host > 0) and host:match("^%s*(.-)%s*$") or M.DEFAULT_HOST
    if #host == 0 or host:lower() == "localhost" then
        host = M.DEFAULT_HOST
    end
    port = (port and port > 0 and port <= 65535) and port or M.DEFAULT_PORT

    local self = setmetatable({
        sock = nil,
        wsa_started = false,
        dest = ffi.new("lh_sockaddr_in"),
        scratch = ffi.new("LH_EventPacket[?]", M.MAX_BATCH_PACKETS),
        next_seq = 1,
        packets_sent = 0,
        send_errors = 0,
    }, Client)

    self.dest.sin_family = 2 -- AF_INET
    self.dest.sin_port = net.htons(port)

    if is_win then
        local wsa = ffi.new("LH_WSADATA")
        if net.WSAStartup(0x0202, wsa) == 0 then
            self.wsa_started = true
            local addr = net.inet_addr(host)
            -- Reject INADDR_NONE (0xFFFFFFFF) so invalid hostnames never target 255.255.255.255
            if addr ~= 0xFFFFFFFF then
                self.dest.sin_addr = addr
                local s = net.socket(2, 2, 17) -- AF_INET, SOCK_DGRAM, IPPROTO_UDP
                if s ~= ffi.cast("uintptr_t", -1) then
                    local mode = ffi.new("uint32_t[1]", 1)
                    net.ioctlsocket(s, -2147195266, mode) -- FIONBIO = 0x8004667E
                    self.sock = s
                end
            end
            if not self.sock then
                net.WSACleanup()
                self.wsa_started = false
            end
        end
    else
        local addr_buf = ffi.new("uint32_t[1]")
        if net.inet_pton(2, host, addr_buf) == 1 then
            self.dest.sin_addr = addr_buf[0]
            local s = net.socket(2, 2, 17)
            if s >= 0 then
                self.sock = s
            end
        end
    end

    return self
end

local function send_scratch_chunk(self, count)
    local total_bytes = count * M.PACKET_SIZE_BYTES
    local flags = is_win and 0 or MSG_DONTWAIT
    local sent = tonumber(net.sendto(
        self.sock,
        ffi.cast("const char*", self.scratch),
        total_bytes,
        flags,
        self.dest,
        ffi.sizeof(self.dest)
    ))
    if sent == total_bytes then
        self.packets_sent = self.packets_sent + count
        return true
    end
    self.send_errors = self.send_errors + 1
    return false
end

--- Sends a single packet without mutating the caller's LH_EventPacket struct.
function Client:send_packet(pkt)
    if not self.sock or not pkt then
        self.send_errors = self.send_errors + 1
        return false
    end
    ffi.copy(self.scratch, pkt, M.PACKET_SIZE_BYTES)
    if self.scratch[0].sequence_id == 0 and self.scratch[0].payload_type ~= M.PAYLOAD.CONTROL then
        self.scratch[0].sequence_id = alloc_seq(self)
    end
    return send_scratch_chunk(self, 1)
end

--- Sends a Lua array of LH_EventPacket cdata (chunked into <= MAX_BATCH_PACKETS * 64 B) without mutating inputs.
function Client:send_batch(packets)
    if not self.sock or type(packets) ~= "table" or #packets == 0 then
        self.send_errors = self.send_errors + 1
        return false
    end
    local total = #packets
    local all_ok = true
    local idx = 1
    while idx <= total do
        local chunk = math.min(M.MAX_BATCH_PACKETS, total - idx + 1)
        for i = 0, chunk - 1 do
            ffi.copy(self.scratch + i, packets[idx + i], M.PACKET_SIZE_BYTES)
            if self.scratch[i].sequence_id == 0 and self.scratch[i].payload_type ~= M.PAYLOAD.CONTROL then
                self.scratch[i].sequence_id = alloc_seq(self)
            end
        end
        if not send_scratch_chunk(self, chunk) then
            all_ok = false
        end
        idx = idx + chunk
    end
    return all_ok
end

function Client:send_parametric(opts)
    return self:send_packet(M.make_parametric(opts))
end

function Client:send_penetration(opts)
    return self:send_packet(M.make_penetration(opts))
end

function Client:send_set_active_game(game_id)
    return self:send_packet(M.make_set_active_game(game_id))
end

function Client:send_stop_by_hash(effect_hash, as_control)
    if not effect_hash or effect_hash == 0 then
        return false
    end
    return self:send_packet(M.make_stop_by_hash(effect_hash, as_control))
end

function Client:close()
    if self.sock then
        if is_win then
            net.closesocket(self.sock)
        else
            net.close(self.sock)
        end
        self.sock = nil
    end
    if is_win and self.wsa_started then
        net.WSACleanup()
        self.wsa_started = false
    end
end

return M
