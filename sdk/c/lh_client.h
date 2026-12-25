/**
 * LibreHaptics single-file non-blocking UDP + optional SHM client (ABI v1.1+, C11 / C++17)
 * License: MIT OR Apache-2.0
 *
 * Usage:
 *   #include "lh_client.h"
 *
 * Optional Shared Memory (Windows / Proton / Linux):
 *   Compile with -DLH_ENABLE_SHM to attach to the 128 KB lock-free ring buffer
 *   on loopback (127.0.0.1 / localhost) when targeting port 19800 or when
 *   LH_SHM_PATH is set, with automatic UDP fallback.
 *
 * Defensive modding guarantees:
 *   - Zero external dependencies (POSIX sockets or WinSock2)
 *   - Zero background threads
 *   - Zero heap allocations
 *   - Non-blocking socket (O_NONBLOCK / MSG_DONTWAIT / FIONBIO)
 *   - Silent error isolation when LibreHaptics Player is not running
 */

#ifndef LH_CLIENT_H
#define LH_CLIENT_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef LH_ENABLE_SHM
#include <windows.h>
#endif
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET ((DWORD)0x9800000Cu)
#endif
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
typedef SOCKET lh_socket_t;
#define LH_INVALID_SOCKET INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef LH_ENABLE_SHM
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#endif
typedef int lh_socket_t;
#define LH_INVALID_SOCKET (-1)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define LH_DEFAULT_HOST        "127.0.0.1"
#define LH_DEFAULT_PORT        19800
#define LH_PACKET_SIZE_BYTES   64
#define LH_MAX_BATCH_PACKETS   8
#define LH_MAX_GAME_ID_BYTES   24

#ifdef LH_ENABLE_SHM
#define LH_SHM_WINDOWS_NAME         "Local\\LH_SharedHapticInterface_v1"
#define LH_SHM_PROTON_PATH          "Z:\\dev\\shm\\librehaptics_loom_v1"
#define LH_SHM_POSIX_PATH           "/dev/shm/librehaptics_loom_v1"
#define LH_SHM_TOTAL_BYTES          131072u
#define LH_SHM_HEADER_BYTES         256u
#define LH_SHM_RING_OFFSET          256u
#define LH_SHM_RING_CAPACITY        1020u
#define LH_SHM_MAGIC                0x4D4F4F4Cu /* 'LOOM' */
#define LH_SHM_PROTOCOL_VERSION     0x00010000u
#define LH_SHM_PROTOCOL_MAJOR_MASK  0xFFFF0000u
#define LH_SHM_RETRY_INTERVAL_MS    3000u
#define LH_SHM_STAT_INTERVAL_MS     500u
#endif

#define LH_FNV1A_OFFSET_BASIS  2166136261u
#define LH_FNV1A_PRIME         16777619u

typedef enum {
    LH_BUS_CRITICAL_IMPACT = 0,
    LH_BUS_WEAPON_RECOIL   = 1,
    LH_BUS_ENVIRONMENT     = 2,
    LH_BUS_PLAYER_VITALS   = 3,
    LH_BUS_UI_FEEDBACK     = 4
} LH_BusID;

typedef enum {
    LH_PAYLOAD_PARAMETRIC  = 0,
    LH_PAYLOAD_PCM_STREAM  = 1,
    LH_PAYLOAD_LEGACY      = 2,
    LH_PAYLOAD_CONTROL     = 3
} LH_PayloadType;

typedef enum {
    LH_CONTROL_NONE            = 0,
    LH_CONTROL_SET_ACTIVE_GAME = 1,
    LH_CONTROL_STOP_BY_HASH    = 2
} LH_ControlOp;

typedef enum {
    LH_ZONE_TORSO      = 0,
    LH_ZONE_HEAD       = 1,
    LH_ZONE_ARM_LEFT   = 2,
    LH_ZONE_ARM_RIGHT  = 3,
    LH_ZONE_HAND_LEFT  = 4,
    LH_ZONE_HAND_RIGHT = 5,
    LH_ZONE_FEET       = 6
} LH_ZoneHint;

typedef enum {
    LH_WAVE_SINE     = 0,
    LH_WAVE_TRIANGLE = 1,
    LH_WAVE_SQUARE   = 2,
    LH_WAVE_NOISE    = 3,
    LH_WAVE_IMPULSE  = 4
} LH_WaveShape;

typedef enum {
    LH_FLAG_NONE            = 0,
    LH_FLAG_ACTIVE_BRAKING  = 1 << 0, /* 0x0001 */
    LH_FLAG_BYPASS_LIMITER  = 1 << 1, /* 0x0002 */
    LH_FLAG_PENETRATION     = 1 << 2, /* 0x0004 */
    LH_FLAG_HEADSHOT        = 1 << 3, /* 0x0008 */
    LH_FLAG_PREFER_EMS      = 1 << 4, /* 0x0010 */
    LH_FLAG_SUPPRESS_EMS    = 1 << 5, /* 0x0020 */
    LH_FLAG_REPLACE_BY_HASH = 1 << 6, /* 0x0040 */
    LH_FLAG_STOP_BY_HASH    = 1 << 7, /* 0x0080 */
    LH_FLAG_SUSTAINED       = 1 << 8, /* 0x0100 */
    LH_FLAG_SUPPRESS_VIBRO  = 1 << 9  /* 0x0200 */
} LH_Flags;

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
    float    entry_pos[3];           /* 0x14 (X, Y, Z in TCS) */
    float    spread_radius;          /* 0x20 [0.01 .. 2.50] m */

    union {
        /* C.1 Parametric (payload_type = 0, without LH_FLAG_PENETRATION) */
        struct {
            float    energy;           /* 0x24 [0.0 .. 2.0] */
            float    attack_sharpness; /* 0x28 [0.0 .. 1.0] */
            float    base_freq_hz;     /* 0x2C [5.0 .. 500.0] */
            float    freq_glide_hz;    /* 0x30 [-450.0 .. +450.0] */
            float    decay_ms;         /* 0x34 [1.0 .. 10000.0] */
            uint8_t  wave_shape;       /* 0x38 LH_WaveShape */
            uint8_t  reserved[3];      /* 0x39 */
            uint32_t effect_hash;      /* 0x3C FNV-1a 32-bit (lowercase ASCII) */
        } synth;

        /* C.2 Trajectory (payload_type = 0, flags & LH_FLAG_PENETRATION; 0x38..0x3F must be 0) */
        struct {
            float   exit_dir[3];       /* 0x24 normalized exit direction */
            float   penetration_depth; /* 0x30 [0.0 .. 1.0] */
            float   exit_energy;       /* 0x34 [0.0 .. 2.0] */
            uint8_t reserved[8];       /* 0x38..0x3F must remain strictly 0 */
        } trajectory;

        /* C.3 PcmStream (payload_type = 1, reserved/currently ignored on Desktop v0.6.0) */
        struct {
            uint32_t pcm_offset;       /* 0x24 */
            uint32_t sample_count;     /* 0x28 */
            uint16_t sample_rate;      /* 0x2C */
            uint8_t  bit_depth;        /* 0x2E */
            uint8_t  channels;         /* 0x2F */
            uint8_t  reserved[16];     /* 0x30 */
        } pcm_stream;

        /* C.4 Control (payload_type = 3, ABI v1.1+) */
        struct {
            uint8_t  control_op;       /* 0x24 LH_ControlOp */
            uint8_t  reserved[3];      /* 0x25 */
            union {
                char game_id[LH_MAX_GAME_ID_BYTES]; /* 0x28..0x3F SetActiveGame */
                struct {
                    uint8_t  pad[20];               /* 0x28..0x3B */
                    uint32_t effect_hash;           /* 0x3C..0x3F StopByHash */
                } stop;
            } data;
        } control;
    } payload;
} LH_EventPacket;
#pragma pack(pop)

/* Compile-time ABI layout verification (C++11+, C11+, and C99 typedef fallback) */
#define LH_CONCAT2(a, b) a##b
#define LH_CONCAT(a, b)  LH_CONCAT2(a, b)
#if defined(__cplusplus) && __cplusplus >= 201103L
#define LH_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define LH_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#else
#define LH_STATIC_ASSERT(cond, msg) typedef char LH_CONCAT(lh_static_assert_, __LINE__)[(cond) ? 1 : -1]
#endif

LH_STATIC_ASSERT(sizeof(LH_EventPacket) == LH_PACKET_SIZE_BYTES, "LH_EventPacket must be exactly 64 bytes");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, sequence_id) == 0x08, "sequence_id offset must be 0x08");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, bus_id) == 0x0C, "bus_id offset must be 0x0C");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload_type) == 0x0D, "payload_type offset must be 0x0D");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, zone_hint) == 0x0E, "zone_hint offset must be 0x0E");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, flags) == 0x10, "flags offset must be 0x10");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, entry_pos) == 0x14, "entry_pos offset must be 0x14");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, spread_radius) == 0x20, "spread_radius offset must be 0x20");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.synth.energy) == 0x24, "energy offset must be 0x24");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.synth.decay_ms) == 0x34, "decay_ms offset must be 0x34");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.synth.wave_shape) == 0x38, "wave_shape offset must be 0x38");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.synth.effect_hash) == 0x3C, "effect_hash offset must be 0x3C");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.trajectory.exit_dir) == 0x24, "exit_dir offset must be 0x24");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.trajectory.penetration_depth) == 0x30, "penetration_depth offset must be 0x30");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.trajectory.exit_energy) == 0x34, "exit_energy offset must be 0x34");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.trajectory.reserved) == 0x38, "trajectory.reserved offset must be 0x38");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.control.control_op) == 0x24, "control_op offset must be 0x24");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.control.data.game_id) == 0x28, "game_id offset must be 0x28");
LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.control.data.stop.effect_hash) == 0x3C, "control stop hash offset must be 0x3C");

#ifdef LH_ENABLE_SHM
#pragma pack(push, 8)
typedef struct {
    uint32_t protocol_version; /* 0x00 */
    uint32_t magic_signature;  /* 0x04 */
    uint32_t ring_head;        /* 0x08 */
    uint32_t ring_tail;        /* 0x0C */
    uint32_t ring_capacity;    /* 0x10 */
    uint32_t dropped_packets;  /* 0x14 */
    uint32_t pcm_write_head;   /* 0x18 */
    uint8_t  reserved[228];    /* 0x1C..0xFF */
} LH_IPCHeader;
#pragma pack(pop)
LH_STATIC_ASSERT(sizeof(LH_IPCHeader) == LH_SHM_HEADER_BYTES, "LH_IPCHeader must be 256 bytes");
LH_STATIC_ASSERT(offsetof(LH_IPCHeader, magic_signature) == 0x04, "magic_signature offset must be 0x04");
LH_STATIC_ASSERT(offsetof(LH_IPCHeader, ring_head) == 0x08, "ring_head offset must be 0x08");
LH_STATIC_ASSERT(offsetof(LH_IPCHeader, ring_tail) == 0x0C, "ring_tail offset must be 0x0C");
LH_STATIC_ASSERT(offsetof(LH_IPCHeader, ring_capacity) == 0x10, "ring_capacity offset must be 0x10");
#endif

/* IEEE-754 bit-level finiteness check (immune to -ffast-math and C++ <cmath> overloads) */
static inline bool lh_is_finite_f(float v) {
    uint32_t bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static inline float lh_sanitize_clamp(float v, float lo, float hi, float fallback) {
    if (!lh_is_finite_f(v)) return fallback;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline bool lh_ascii_ieq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

/**
 * Canonical 32-bit FNV-1a hash (UTF-8, ASCII A..Z -> a..z).
 * Test vectors: "Flashlight" -> 0xE7060113, "Shotgun2x" -> 0x850757E7, "" -> 0.
 */
static inline uint32_t lh_fnv1a_hash(const char *name) {
    if (!name || !name[0]) return 0u;
    uint32_t hash = LH_FNV1A_OFFSET_BASIS;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c + 32);
        }
        hash ^= (uint32_t)c;
        hash *= LH_FNV1A_PRIME;
    }
    return hash;
}

/** Builds a sanitized, zero-initialized Parametric packet (variant C.1; strips LH_FLAG_PENETRATION). */
static inline LH_EventPacket lh_make_parametric(
    uint8_t  bus_id,
    uint8_t  zone_hint,
    uint16_t flags,
    float    x,
    float    y,
    float    z,
    float    spread_radius,
    float    energy,
    float    attack_sharpness,
    float    base_freq_hz,
    float    freq_glide_hz,
    float    decay_ms,
    uint8_t  wave_shape,
    uint32_t effect_hash)
{
    LH_EventPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.bus_id = bus_id;
    pkt.payload_type = (uint8_t)LH_PAYLOAD_PARAMETRIC;
    pkt.zone_hint = zone_hint;
    pkt.flags = (uint16_t)(flags & ~(uint16_t)LH_FLAG_PENETRATION);
    pkt.entry_pos[0] = lh_is_finite_f(x) ? x : 0.0f;
    pkt.entry_pos[1] = lh_is_finite_f(y) ? y : 0.0f;
    pkt.entry_pos[2] = lh_is_finite_f(z) ? z : 1.0f;
    pkt.spread_radius = lh_sanitize_clamp(spread_radius, 0.01f, 2.50f, 0.25f);
    pkt.payload.synth.energy = lh_sanitize_clamp(energy, 0.0f, 2.0f, 0.0f);
    pkt.payload.synth.attack_sharpness = lh_sanitize_clamp(attack_sharpness, 0.0f, 1.0f, 0.5f);
    pkt.payload.synth.base_freq_hz = lh_sanitize_clamp(base_freq_hz, 5.0f, 500.0f, 120.0f);
    pkt.payload.synth.freq_glide_hz = lh_sanitize_clamp(freq_glide_hz, -450.0f, 450.0f, 0.0f);
    pkt.payload.synth.decay_ms = lh_sanitize_clamp(decay_ms, 1.0f, 10000.0f, 95.0f);
    pkt.payload.synth.wave_shape = wave_shape;
    pkt.payload.synth.effect_hash = effect_hash;
    return pkt;
}

/**
 * Builds a sanitized C.2 Ballistic Trajectory (Penetration) packet matching LH_EventPacket.CreatePenetration.
 * Always sets LH_FLAG_PENETRATION, normalizes exit_dir (falling back to (0, 0, entry_z < 0 ? 1 : -1)),
 * and keeps union bytes 0x38..0x3F strictly zeroed as required by BallisticTrajectorySolver.
 */
static inline LH_EventPacket lh_make_penetration(
    uint8_t  bus_id,
    uint8_t  zone_hint,
    uint16_t flags,
    float    entry_x,
    float    entry_y,
    float    entry_z,
    float    exit_dx,
    float    exit_dy,
    float    exit_dz,
    float    penetration_depth,
    float    exit_energy,
    float    spread_radius)
{
    LH_EventPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    float safe_x = lh_is_finite_f(entry_x) ? entry_x : 0.0f;
    float safe_y = lh_is_finite_f(entry_y) ? entry_y : 0.0f;
    float safe_z = lh_is_finite_f(entry_z) ? entry_z : 1.0f;

    float nx = 0.0f;
    float ny = 0.0f;
    float nz = (safe_z < 0.0f) ? 1.0f : -1.0f;
    if (lh_is_finite_f(exit_dx) && lh_is_finite_f(exit_dy) && lh_is_finite_f(exit_dz)) {
        float len_sq = exit_dx * exit_dx + exit_dy * exit_dy + exit_dz * exit_dz;
        if (lh_is_finite_f(len_sq) && len_sq > 1e-6f) {
            float len = sqrtf(len_sq);
            nx = exit_dx / len;
            ny = exit_dy / len;
            nz = exit_dz / len;
        }
    }

    pkt.bus_id = bus_id;
    pkt.payload_type = (uint8_t)LH_PAYLOAD_PARAMETRIC;
    pkt.zone_hint = zone_hint;
    pkt.flags = (uint16_t)(flags | (uint16_t)LH_FLAG_PENETRATION);
    pkt.entry_pos[0] = safe_x;
    pkt.entry_pos[1] = safe_y;
    pkt.entry_pos[2] = safe_z;
    pkt.spread_radius = lh_sanitize_clamp(spread_radius, 0.01f, 2.50f, 0.16f);
    pkt.payload.trajectory.exit_dir[0] = nx;
    pkt.payload.trajectory.exit_dir[1] = ny;
    pkt.payload.trajectory.exit_dir[2] = nz;
    pkt.payload.trajectory.penetration_depth = lh_sanitize_clamp(penetration_depth, 0.0f, 1.0f, 0.0f);
    pkt.payload.trajectory.exit_energy = lh_sanitize_clamp(exit_energy, 0.0f, 2.0f, 0.0f);
    return pkt;
}

/** Builds a 64-byte Control.SetActiveGame frame (max 24 UTF-8 bytes, trimmed). */
static inline LH_EventPacket lh_make_set_active_game(const char *game_id) {
    LH_EventPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.payload_type = (uint8_t)LH_PAYLOAD_CONTROL;
    pkt.payload.control.control_op = (uint8_t)LH_CONTROL_SET_ACTIVE_GAME;
    if (game_id) {
        const char *start = game_id;
        while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
            ++start;
        }
        size_t len = strlen(start);
        while (len > 0u && (start[len - 1u] == ' ' || start[len - 1u] == '\t' ||
                            start[len - 1u] == '\r' || start[len - 1u] == '\n')) {
            --len;
        }
        if (len > (size_t)LH_MAX_GAME_ID_BYTES) {
            len = (size_t)LH_MAX_GAME_ID_BYTES;
        }
        if (len > 0u) {
            memcpy(pkt.payload.control.data.game_id, start, len);
        }
    }
    return pkt;
}

/** Builds a 64-byte frame stopping voices by effect_hash (canonical: as_control = true). */
static inline LH_EventPacket lh_make_stop_by_hash(uint32_t effect_hash, bool as_control) {
    LH_EventPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    if (as_control) {
        pkt.payload_type = (uint8_t)LH_PAYLOAD_CONTROL;
        pkt.payload.control.control_op = (uint8_t)LH_CONTROL_STOP_BY_HASH;
        pkt.payload.control.data.stop.effect_hash = effect_hash;
    } else {
        pkt.payload_type = (uint8_t)LH_PAYLOAD_PARAMETRIC;
        pkt.flags = (uint16_t)LH_FLAG_STOP_BY_HASH;
        pkt.payload.synth.effect_hash = effect_hash;
    }
    return pkt;
}

typedef struct {
    lh_socket_t        sock;
    struct sockaddr_in dest;
    uint32_t           next_seq;
    uint64_t           tx_packets;
    uint64_t           tx_errors;
    bool               initialized;
#if defined(_WIN32)
    bool               wsa_started;
#endif
#ifdef LH_ENABLE_SHM
    void              *shm_view;
#if defined(_WIN32)
    HANDLE             shm_map;
#else
    dev_t              shm_dev;
    ino_t              shm_ino;
    char               shm_path[512];
    uint64_t           last_shm_stat_ms;
#endif
    uint32_t           shm_capacity;
    uint64_t           last_shm_try_ms;
    uint64_t           shm_tx_packets;
    bool               shm_enabled;
    bool               shm_file_backed;
    char               last_game_id[LH_MAX_GAME_ID_BYTES + 1];
    bool               has_last_game_id;
#endif
} LH_Client;

#ifdef LH_ENABLE_SHM
static inline uint64_t lh_shm_now_ms(void) {
#if defined(_WIN32)
    return (uint64_t)GetTickCount64();
#elif defined(CLOCK_MONOTONIC) && (defined(__APPLE__) || defined(__ANDROID__) || defined(_GNU_SOURCE) || (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 199309L))
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    }
    return 0u;
#else
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) == TIME_UTC) {
        return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
    }
    return 0u;
#endif
}

static inline bool lh_shm_has_env_path(void) {
#if defined(_WIN32)
    char env_buf[512];
    DWORD n = GetEnvironmentVariableA("LH_SHM_PATH", env_buf, (DWORD)sizeof(env_buf));
    if (n == 0u || n >= (DWORD)sizeof(env_buf)) return false;
    for (DWORD i = 0; i < n; ++i) {
        if (env_buf[i] != ' ' && env_buf[i] != '\t' && env_buf[i] != '\r' && env_buf[i] != '\n') {
            return true;
        }
    }
    return false;
#else
    const char *env_path = getenv("LH_SHM_PATH");
    if (!env_path) return false;
    while (*env_path == ' ' || *env_path == '\t' || *env_path == '\r' || *env_path == '\n') {
        ++env_path;
    }
    return *env_path != '\0';
#endif
}

static inline uint32_t lh_shm_atomic_load_u32(uint32_t *ptr) {
#if defined(_WIN32)
    return (uint32_t)InterlockedCompareExchange((volatile LONG *)ptr, 0, 0);
#else
    return __atomic_load_n(ptr, __ATOMIC_ACQUIRE);
#endif
}

static inline void lh_shm_atomic_store_release_u32(uint32_t *ptr, uint32_t val) {
#if defined(_WIN32)
    MemoryBarrier();
    InterlockedExchange((volatile LONG *)ptr, (LONG)val);
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(ptr, val, __ATOMIC_RELEASE);
#endif
}

static inline void lh_client_close_shm(LH_Client *c) {
    if (!c) return;
#if defined(_WIN32)
    if (c->shm_view) {
        UnmapViewOfFile(c->shm_view);
        c->shm_view = NULL;
    }
    if (c->shm_map) {
        CloseHandle(c->shm_map);
        c->shm_map = NULL;
    }
#else
    if (c->shm_view) {
        munmap(c->shm_view, (size_t)LH_SHM_TOTAL_BYTES);
        c->shm_view = NULL;
    }
    c->shm_dev = 0;
    c->shm_ino = 0;
    c->shm_path[0] = '\0';
    c->last_shm_stat_ms = 0u;
#endif
    c->shm_capacity = 0u;
    c->shm_file_backed = false;
}

static inline bool lh_shm_push_slots(LH_Client *c, const LH_EventPacket *packets, size_t count) {
    uint8_t *base = (uint8_t *)c->shm_view;
    LH_IPCHeader *hdr = (LH_IPCHeader *)base;
    uint32_t cap = c->shm_capacity;
    uint32_t head = lh_shm_atomic_load_u32(&hdr->ring_head);
    uint32_t tail = lh_shm_atomic_load_u32(&hdr->ring_tail);
    uint32_t used = head - tail;
    if (used >= cap || (uint32_t)count > (cap - used)) {
        return false; /* Ring full: fall back to UDP without overwriting unread slots */
    }
    for (size_t i = 0; i < count; ++i) {
        uint32_t slot = (head + (uint32_t)i) % cap;
        uint8_t *dst = base + LH_SHM_RING_OFFSET + ((size_t)slot * (size_t)LH_PACKET_SIZE_BYTES);
        memcpy(dst, &packets[i], (size_t)LH_PACKET_SIZE_BYTES);
    }
    lh_shm_atomic_store_release_u32(&hdr->ring_head, head + (uint32_t)count);
    return true;
}

static inline bool lh_client_try_open_shm(LH_Client *c) {
    if (!c || !c->shm_enabled) return false;
    if (c->shm_view) return true;

    uint64_t now_ms = lh_shm_now_ms();
    if (c->last_shm_try_ms != 0u && now_ms >= c->last_shm_try_ms &&
        (now_ms - c->last_shm_try_ms) < (uint64_t)LH_SHM_RETRY_INTERVAL_MS) {
        return false;
    }
    c->last_shm_try_ms = (now_ms > 0u) ? now_ms : 1u;

#if defined(_WIN32)
    bool file_backed = false;
    HANDLE hMap = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, LH_SHM_WINDOWS_NAME);
    if (!hMap) {
        char env_buf[512];
        DWORD env_len = GetEnvironmentVariableA("LH_SHM_PATH", env_buf, (DWORD)sizeof(env_buf));
        const char *shm_path = LH_SHM_PROTON_PATH;
        if (env_len > 0u && env_len < (DWORD)sizeof(env_buf)) {
            char *s = env_buf;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
            size_t slen = strlen(s);
            while (slen > 0u && (s[slen - 1u] == ' ' || s[slen - 1u] == '\t' ||
                                 s[slen - 1u] == '\r' || s[slen - 1u] == '\n')) {
                s[--slen] = '\0';
            }
            if (slen > 0u) shm_path = s;
        }

        HANDLE hFile = CreateFileA(
            shm_path,
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            NULL);
        if (hFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER file_size;
            if (GetFileSizeEx(hFile, &file_size) &&
                file_size.QuadPart >= (LONGLONG)LH_SHM_TOTAL_BYTES) {
                hMap = CreateFileMappingA(
                    hFile, NULL, PAGE_READWRITE, 0u, (DWORD)LH_SHM_TOTAL_BYTES, NULL);
                if (hMap) {
                    file_backed = true;
                }
            }
            CloseHandle(hFile);
        }
    }
    if (!hMap) return false;

    void *view = MapViewOfFile(hMap, FILE_MAP_READ | FILE_MAP_WRITE, 0u, 0u, (SIZE_T)LH_SHM_TOTAL_BYTES);
    if (!view) {
        CloseHandle(hMap);
        return false;
    }

    LH_IPCHeader *hdr = (LH_IPCHeader *)view;
    uint32_t magic = lh_shm_atomic_load_u32(&hdr->magic_signature);
    uint32_t proto = lh_shm_atomic_load_u32(&hdr->protocol_version);
    uint32_t cap = lh_shm_atomic_load_u32(&hdr->ring_capacity);
    if (magic != LH_SHM_MAGIC ||
        (proto & LH_SHM_PROTOCOL_MAJOR_MASK) != (LH_SHM_PROTOCOL_VERSION & LH_SHM_PROTOCOL_MAJOR_MASK) ||
        cap == 0u || cap > LH_SHM_RING_CAPACITY) {
        UnmapViewOfFile(view);
        CloseHandle(hMap);
        return false;
    }

    c->shm_map = hMap;
    c->shm_view = view;
    c->shm_capacity = cap;
    c->shm_file_backed = file_backed;
    return true;
#else
    const char *env_path = getenv("LH_SHM_PATH");
    char trimmed_env[512];
    const char *shm_path = LH_SHM_POSIX_PATH;
    if (env_path) {
        while (*env_path == ' ' || *env_path == '\t' || *env_path == '\r' || *env_path == '\n') {
            ++env_path;
        }
        size_t slen = strlen(env_path);
        while (slen > 0u && (env_path[slen - 1u] == ' ' || env_path[slen - 1u] == '\t' ||
                             env_path[slen - 1u] == '\r' || env_path[slen - 1u] == '\n')) {
            --slen;
        }
        if (slen > 0u && slen < sizeof(trimmed_env)) {
            memcpy(trimmed_env, env_path, slen);
            trimmed_env[slen] = '\0';
            shm_path = trimmed_env;
        }
    }

    int open_flags = O_RDWR;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
    int fd = open(shm_path, open_flags);
    if (fd < 0) return false;

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < (off_t)LH_SHM_TOTAL_BYTES) {
        close(fd);
        return false;
    }

    void *view = mmap(NULL, (size_t)LH_SHM_TOTAL_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (view == MAP_FAILED) return false;

    LH_IPCHeader *hdr = (LH_IPCHeader *)view;
    uint32_t magic = lh_shm_atomic_load_u32(&hdr->magic_signature);
    uint32_t proto = lh_shm_atomic_load_u32(&hdr->protocol_version);
    uint32_t cap = lh_shm_atomic_load_u32(&hdr->ring_capacity);
    if (magic != LH_SHM_MAGIC ||
        (proto & LH_SHM_PROTOCOL_MAJOR_MASK) != (LH_SHM_PROTOCOL_VERSION & LH_SHM_PROTOCOL_MAJOR_MASK) ||
        cap == 0u || cap > LH_SHM_RING_CAPACITY) {
        munmap(view, (size_t)LH_SHM_TOTAL_BYTES);
        return false;
    }

    c->shm_view = view;
    c->shm_capacity = cap;
    c->shm_file_backed = true;
    c->shm_dev = st.st_dev;
    c->shm_ino = st.st_ino;
    c->last_shm_stat_ms = now_ms;
    size_t plen = strlen(shm_path);
    if (plen >= sizeof(c->shm_path)) plen = sizeof(c->shm_path) - 1u;
    memcpy(c->shm_path, shm_path, plen);
    c->shm_path[plen] = '\0';
    return true;
#endif
}

static inline bool lh_client_try_write_shm(LH_Client *c, const LH_EventPacket *packets, size_t count) {
    if (!c || !c->shm_enabled || !packets || count == 0u) return false;

    bool just_opened = false;
    if (!c->shm_view) {
        if (!lh_client_try_open_shm(c)) return false;
        just_opened = true;
    }

#if !defined(_WIN32)
    /* Periodically verify the backing file inode so SIGKILL + file replacement detaches cleanly */
    if (!just_opened && c->shm_path[0] != '\0') {
        uint64_t now_ms = lh_shm_now_ms();
        if (now_ms >= c->last_shm_stat_ms &&
            (now_ms - c->last_shm_stat_ms) >= (uint64_t)LH_SHM_STAT_INTERVAL_MS) {
            c->last_shm_stat_ms = now_ms;
            struct stat st;
#if defined(__APPLE__) || defined(__ANDROID__) || defined(_GNU_SOURCE) || (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200112L)
            int rc = lstat(c->shm_path, &st);
#else
            int rc = stat(c->shm_path, &st);
#endif
            if (rc != 0 || !S_ISREG(st.st_mode) ||
                st.st_dev != c->shm_dev || st.st_ino != c->shm_ino ||
                st.st_size < (off_t)LH_SHM_TOTAL_BYTES) {
                lh_client_close_shm(c);
                c->last_shm_try_ms = now_ms;
                return false;
            }
        }
    }
#endif

    LH_IPCHeader *hdr = (LH_IPCHeader *)c->shm_view;

    /* Verify magic on every write so Player restarts immediately detach and fall back to UDP */
    if (lh_shm_atomic_load_u32(&hdr->magic_signature) != LH_SHM_MAGIC) {
        lh_client_close_shm(c);
        c->last_shm_try_ms = lh_shm_now_ms();
        return false;
    }

    uint32_t cap = c->shm_capacity;
    if (cap == 0u || cap > LH_SHM_RING_CAPACITY) {
        lh_client_close_shm(c);
        c->last_shm_try_ms = lh_shm_now_ms();
        return false;
    }

    /* Re-announce active game when SHM attaches late or after a Player restart */
    if (just_opened && c->has_last_game_id) {
        bool already_set_game = (packets[0].payload_type == (uint8_t)LH_PAYLOAD_CONTROL &&
                                 packets[0].payload.control.control_op == (uint8_t)LH_CONTROL_SET_ACTIVE_GAME);
        if (!already_set_game) {
            LH_EventPacket announce = lh_make_set_active_game(c->last_game_id);
            (void)lh_shm_push_slots(c, &announce, 1u);
        }
    }

    if (!lh_shm_push_slots(c, packets, count)) {
        return false;
    }
    c->shm_tx_packets += (uint64_t)count;
    return true;
}
#endif

/**
 * Initializes a non-blocking UDP socket.
 * When compiled with -DLH_ENABLE_SHM, attaches to the 128 KB SHM ring only when targeting
 * loopback (127.0.0.1 / localhost) AND either port == LH_DEFAULT_PORT (19800) or LH_SHM_PATH is set.
 */
static inline bool lh_client_init(LH_Client *c, const char *host, uint16_t port) {
    if (!c) return false;
    memset(c, 0, sizeof(*c));
    c->sock = LH_INVALID_SOCKET;
    c->next_seq = 1u;

    const char *target_host = (host && host[0]) ? host : LH_DEFAULT_HOST;
    if (lh_ascii_ieq(target_host, "localhost")) {
        target_host = LH_DEFAULT_HOST;
    }
    uint16_t target_port = (port != 0u) ? port : (uint16_t)LH_DEFAULT_PORT;

#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    c->wsa_started = true;
#endif

    c->dest.sin_family = AF_INET;
    c->dest.sin_port = htons(target_port);
    if (inet_pton(AF_INET, target_host, &c->dest.sin_addr) != 1) {
#if defined(_WIN32)
        WSACleanup();
        c->wsa_started = false;
#endif
        return false;
    }

    lh_socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == LH_INVALID_SOCKET) {
#if defined(_WIN32)
        WSACleanup();
        c->wsa_started = false;
#endif
        return false;
    }

#if defined(_WIN32)
    u_long mode = 1;
    ioctlsocket(s, FIONBIO, &mode);
    BOOL new_behavior = FALSE;
    DWORD bytes_returned = 0;
    (void)WSAIoctl(s, SIO_UDP_CONNRESET, &new_behavior, (DWORD)sizeof(new_behavior),
                   NULL, 0, &bytes_returned, NULL, NULL);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);
    }
#endif

    c->sock = s;
#ifdef LH_ENABLE_SHM
    c->shm_enabled = (strcmp(target_host, LH_DEFAULT_HOST) == 0) &&
                     (target_port == (uint16_t)LH_DEFAULT_PORT || lh_shm_has_env_path());
    if (c->shm_enabled) {
        (void)lh_client_try_open_shm(c);
    }
#endif
    c->initialized = true;
    return true;
}

static inline void lh_client_shutdown(LH_Client *c) {
    if (!c) return;
#ifdef LH_ENABLE_SHM
    lh_client_close_shm(c);
#endif
    if (c->sock != LH_INVALID_SOCKET) {
#if defined(_WIN32)
        closesocket(c->sock);
#else
        close(c->sock);
#endif
        c->sock = LH_INVALID_SOCKET;
    }
#if defined(_WIN32)
    if (c->wsa_started) {
        WSACleanup();
        c->wsa_started = false;
    }
#endif
    c->initialized = false;
}

static inline bool lh_client_send_batch_chunk(LH_Client *c, const LH_EventPacket *packets, size_t count) {
    LH_EventPacket tmp[LH_MAX_BATCH_PACKETS];
    size_t total_bytes = count * (size_t)LH_PACKET_SIZE_BYTES;
    memcpy(tmp, packets, total_bytes);

    for (size_t i = 0; i < count; ++i) {
        if (tmp[i].sequence_id == 0u && tmp[i].payload_type != (uint8_t)LH_PAYLOAD_CONTROL) {
            uint32_t seq = c->next_seq++;
            if (c->next_seq == 0u) c->next_seq = 1u;
            tmp[i].sequence_id = seq;
        }
    }

#ifdef LH_ENABLE_SHM
    if (c->shm_enabled && lh_client_try_write_shm(c, tmp, count)) {
        c->tx_packets += (uint64_t)count;
        return true;
    }
#endif

#if defined(_WIN32)
    int sent = sendto(c->sock, (const char *)tmp, (int)total_bytes, 0,
                      (const struct sockaddr *)&c->dest, (int)sizeof(c->dest));
#else
    int send_flags = 0;
#ifdef MSG_DONTWAIT
    send_flags |= MSG_DONTWAIT;
#endif
    ssize_t sent = sendto(c->sock, (const void *)tmp, total_bytes, send_flags,
                          (const struct sockaddr *)&c->dest, (socklen_t)sizeof(c->dest));
#endif
    if (sent >= 0 && (size_t)sent == total_bytes) {
        c->tx_packets += (uint64_t)count;
        return true;
    }
    c->tx_errors++;
    return false;
}

/** Sends 1..count packets (chunked into <= LH_MAX_BATCH_PACKETS * 64 B) over SHM or non-blocking UDP. */
static inline bool lh_client_send_batch(LH_Client *c, const LH_EventPacket *packets, size_t count) {
    if (!c || !c->initialized || !packets || count == 0u) return false;
    bool all_ok = true;
    size_t offset = 0u;
    while (offset < count) {
        size_t chunk = count - offset;
        if (chunk > (size_t)LH_MAX_BATCH_PACKETS) {
            chunk = (size_t)LH_MAX_BATCH_PACKETS;
        }
        if (!lh_client_send_batch_chunk(c, packets + offset, chunk)) {
            all_ok = false;
        }
        offset += chunk;
    }
    return all_ok;
}

static inline bool lh_client_send(LH_Client *c, LH_EventPacket pkt) {
    return lh_client_send_batch(c, &pkt, 1u);
}

static inline bool lh_client_send_set_active_game(LH_Client *c, const char *game_id) {
    if (!c || !c->initialized) return false;
    LH_EventPacket pkt = lh_make_set_active_game(game_id);
#ifdef LH_ENABLE_SHM
    size_t len = 0u;
    while (len < (size_t)LH_MAX_GAME_ID_BYTES && pkt.payload.control.data.game_id[len] != '\0') {
        ++len;
    }
    if (len > 0u) {
        memcpy(c->last_game_id, pkt.payload.control.data.game_id, len);
        c->last_game_id[len] = '\0';
        c->has_last_game_id = true;
    } else {
        c->last_game_id[0] = '\0';
        c->has_last_game_id = false;
    }
#endif
    return lh_client_send_batch(c, &pkt, 1u);
}

static inline bool lh_client_send_stop_by_hash(LH_Client *c, uint32_t effect_hash) {
    if (!c || !c->initialized || effect_hash == 0u) return false;
    LH_EventPacket pkt = lh_make_stop_by_hash(effect_hash, true);
    return lh_client_send_batch(c, &pkt, 1u);
}

#ifdef __cplusplus
}
#endif

#endif /* LH_CLIENT_H */
