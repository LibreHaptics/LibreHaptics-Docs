-- LibreHaptics — jednoplikowy klient UDP dla LuaJIT FFI (np. UEVR / Unreal Engine VR)
-- Zero zewnętrznych bibliotek (natywny ws2_32 na Windows / libc na POSIX/Linux).
-- Licencja: MIT OR Apache-2.0

local ffi = require("ffi")
local bit = require("bit")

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

typedef struct {
    uint16_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t  sin_zero[8];
} lh_sockaddr_in;
]]

assert(ffi.sizeof("LH_EventPacket") == 64, "LH_EventPacket must be exactly 64 bytes")
assert(ffi.offsetof("LH_EventPacket", "spread_radius") == 0x20, "spread_radius must be at 0x20")

local is_win = (ffi.os == "Windows")
local net
if is_win then
    ffi.cdef[[
        typedef struct {
            uint16_t wVersion;
            uint16_t wHighVersion;
            char szDescription[257];
            char szSystemStatus[129];
            uint16_t iMaxSockets;
            uint16_t iMaxUdpDg;
            char* lpVendorInfo;
        } LH_WSADATA;
        int WSAStartup(uint16_t wVersionRequested, LH_WSADATA* lpWSAData);
        uintptr_t socket(int af, int type, int protocol);
        int ioctlsocket(uintptr_t s, long cmd, uint32_t* argp);
        int sendto(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen);
        int closesocket(uintptr_t s);
        uint16_t htons(uint16_t hostshort);
        uint32_t inet_addr(const char* cp);
    ]]
    net = ffi.load("ws2_32")
else
    ffi.cdef[[
        int socket(int domain, int type, int protocol);
        long sendto(int sockfd, const void* buf, size_t len, int flags, const void* dest_addr, uint32_t addrlen);
        int close(int fd);
        uint16_t htons(uint16_t hostshort);
        int inet_pton(int af, const char* src, void* dst);
    ]]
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

--- Kanoniczny 32-bitowy hash FNV-1a (UTF-8, ASCII A..Z -> a..z).
--- Używa arytmetyki uint64_t FFI, aby uniknąć utraty precyzji 53-bitowego double w Lua!
--- Wektory kontrolne: "Flashlight" -> 0xE7060113, "Shotgun2x" -> 0x850757E7.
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

function M.make_parametric(opts)
    local pkt = ffi.new("LH_EventPacket") -- FFI automatycznie zeruje wszystkie 64 bajty
    pkt.target_display_time_ns = opts.target_display_time_ns or 0
    pkt.sequence_id            = opts.sequence_id or 0
    pkt.bus_id                 = opts.bus_id or M.BUS.CRITICAL_IMPACT
    pkt.payload_type           = M.PAYLOAD.PARAMETRIC
    pkt.zone_hint              = opts.zone_hint or M.ZONE.TORSO
    pkt.flags                  = opts.flags or 0
    pkt.entry_pos[0]           = is_finite(opts.x) and opts.x or 0.0
    pkt.entry_pos[1]           = is_finite(opts.y) and opts.y or 0.0
    pkt.entry_pos[2]           = is_finite(opts.z) and opts.z or 1.0
    pkt.spread_radius          = clamp_finite(opts.spread_radius or 0.25, 0.01, 2.50, 0.25)
    pkt.payload.synth.energy           = clamp_finite(opts.energy or 0.0, 0.0, 2.0, 0.0)
    pkt.payload.synth.attack_sharpness = clamp_finite(opts.sharpness or 0.8, 0.0, 1.0, 0.5)
    pkt.payload.synth.base_freq_hz     = clamp_finite(opts.base_freq_hz or 120.0, 5.0, 500.0, 120.0)
    pkt.payload.synth.freq_glide_hz    = clamp_finite(opts.freq_glide_hz or 0.0, -450.0, 450.0, 0.0)
    pkt.payload.synth.decay_ms         = clamp_finite(opts.decay_ms or 95.0, 1.0, 10000.0, 95.0)
    pkt.payload.synth.wave_shape       = opts.wave_shape or M.WAVE.SINE
    pkt.payload.synth.effect_hash      = opts.effect_hash or 0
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

function M.make_stop_by_hash(effect_hash)
    local pkt = ffi.new("LH_EventPacket")
    pkt.payload_type = M.PAYLOAD.CONTROL
    pkt.payload.control_stop.control_op = M.CONTROL_OP.STOP_BY_HASH
    pkt.payload.control_stop.effect_hash = effect_hash or 0
    return pkt
end

function M.packet_to_string(pkt)
    return ffi.string(pkt, 64)
end

local Client = {}
Client.__index = Client

function M.new(host, port)
    host = (host and #host > 0) and host or M.DEFAULT_HOST
    port = (port and port > 0) and port or M.DEFAULT_PORT

    local self = setmetatable({
        sock = nil,
        dest = ffi.new("lh_sockaddr_in"),
        next_seq = 1,
        packets_sent = 0,
        send_errors = 0,
    }, Client)

    self.dest.sin_family = 2 -- AF_INET
    self.dest.sin_port = net.htons(port)

    if is_win then
        local wsa = ffi.new("LH_WSADATA")
        net.WSAStartup(0x0202, wsa)
        self.dest.sin_addr = net.inet_addr(host)
        local s = net.socket(2, 2, 17) -- AF_INET, SOCK_DGRAM, IPPROTO_UDP
        if s ~= ffi.cast("uintptr_t", -1) then
            local mode = ffi.new("uint32_t[1]", 1)
            net.ioctlsocket(s, -2147195266, mode) -- FIONBIO = 0x8004667E
            self.sock = s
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

function Client:send_packet(pkt)
    if not self.sock then
        self.send_errors = self.send_errors + 1
        return false
    end
    if pkt.sequence_id == 0 and pkt.payload_type ~= M.PAYLOAD.CONTROL then
        pkt.sequence_id = self.next_seq
        self.next_seq = self.next_seq + 1
    end
    local flags = is_win and 0 or 0x40 -- MSG_DONTWAIT na Linuxie
    local sent = tonumber(net.sendto(self.sock, ffi.cast("const char*", pkt), 64, flags, self.dest, ffi.sizeof(self.dest)))
    if sent == 64 then
        self.packets_sent = self.packets_sent + 1
        return true
    end
    self.send_errors = self.send_errors + 1
    return false
end

function Client:send_parametric(opts)
    return self:send_packet(M.make_parametric(opts))
end

function Client:send_set_active_game(game_id)
    return self:send_packet(M.make_set_active_game(game_id))
end

function Client:send_stop_by_hash(effect_hash)
    return self:send_packet(M.make_stop_by_hash(effect_hash))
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
end

return M
