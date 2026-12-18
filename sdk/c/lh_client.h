/**
 * LibreHaptics single-file non-blocking UDP client (ABI v1.1+, C11 / C++17)
 * License: MIT OR Apache-2.0
 *
 * Usage:
 *   #include "lh_client.h"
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
            /* C.1 Parametric (payload_type = 0) */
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

            /* C.2 Trajectory (flags & LH_FLAG_PENETRATION) */
            struct {
                float   exit_dir[3];       /* 0x24 */
                float   penetration_depth; /* 0x30 */
                float   exit_energy;       /* 0x34 */
                uint8_t reserved[8];       /* 0x38 */
            } trajectory;

            /* C.3 PcmStream (payload_type = 1, Desktop / Core PCVR) */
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

    /* Compile-time ABI layout verification */
    #if defined(__cplusplus) && __cplusplus >= 201103L
    #define LH_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
    #elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    #define LH_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
    #else
    #define LH_STATIC_ASSERT(cond, msg)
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
    LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.control.control_op) == 0x24, "control_op offset must be 0x24");
    LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.control.data.game_id) == 0x28, "game_id offset must be 0x28");
    LH_STATIC_ASSERT(offsetof(LH_EventPacket, payload.control.data.stop.effect_hash) == 0x3C, "control stop hash offset must be 0x3C");

    static inline float lh_sanitize_clamp(float v, float lo, float hi, float fallback) {
        if (!isfinite(v)) return fallback;
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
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

    /** Builds a sanitized, zero-initialized Parametric packet (variant C.1). */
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
        pkt.flags = flags;
        pkt.entry_pos[0] = isfinite(x) ? x : 0.0f;
        pkt.entry_pos[1] = isfinite(y) ? y : 0.0f;
        pkt.entry_pos[2] = isfinite(z) ? z : 1.0f;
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
            while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\t' ||
                start[len - 1] == '\r' || start[len - 1] == '\n')) {
                --len;
                }
                if (len > LH_MAX_GAME_ID_BYTES) {
                    len = LH_MAX_GAME_ID_BYTES;
                }
                if (len > 0) {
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
    } LH_Client;

    /** Initializes a non-blocking UDP socket (host == NULL -> "127.0.0.1", port == 0 -> 19800). */
    static inline bool lh_client_init(LH_Client *c, const char *host, uint16_t port) {
        if (!c) return false;
        memset(c, 0, sizeof(*c));
        c->sock = LH_INVALID_SOCKET;
        c->next_seq = 1u;

        const char *target_host = (host && host[0]) ? host : LH_DEFAULT_HOST;
        if (strcmp(target_host, "localhost") == 0) {
            target_host = LH_DEFAULT_HOST;
        }
        uint16_t target_port = (port != 0) ? port : (uint16_t)LH_DEFAULT_PORT;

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
        #else
        int flags = fcntl(s, F_GETFL, 0);
        if (flags >= 0) {
            (void)fcntl(s, F_SETFL, flags | O_NONBLOCK);
        }
        #endif

        c->sock = s;
        c->initialized = true;
        return true;
    }

    static inline void lh_client_shutdown(LH_Client *c) {
        if (!c) return;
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

    /** Sends a batch of 1..count packets (N * 64 B) in one non-blocking UDP datagram without mutating caller input. */
    static inline bool lh_client_send_batch(LH_Client *c, const LH_EventPacket *packets, size_t count) {
        if (!c || !c->initialized || !packets || count == 0) return false;
        if (count > LH_MAX_BATCH_PACKETS) count = LH_MAX_BATCH_PACKETS;

        LH_EventPacket tmp[LH_MAX_BATCH_PACKETS];
        size_t total_bytes = count * LH_PACKET_SIZE_BYTES;
        memcpy(tmp, packets, total_bytes);

        for (size_t i = 0; i < count; ++i) {
            if (tmp[i].sequence_id == 0u && tmp[i].payload_type != (uint8_t)LH_PAYLOAD_CONTROL) {
                tmp[i].sequence_id = c->next_seq++;
            }
        }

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

    static inline bool lh_client_send(LH_Client *c, LH_EventPacket pkt) {
        return lh_client_send_batch(c, &pkt, 1u);
    }

    static inline bool lh_client_send_set_active_game(LH_Client *c, const char *game_id) {
        LH_EventPacket pkt = lh_make_set_active_game(game_id);
        return lh_client_send_batch(c, &pkt, 1u);
    }

    static inline bool lh_client_send_stop_by_hash(LH_Client *c, uint32_t effect_hash) {
        LH_EventPacket pkt = lh_make_stop_by_hash(effect_hash, true);
        return lh_client_send_batch(c, &pkt, 1u);
    }

    #ifdef __cplusplus
}
#endif

#endif /* LH_CLIENT_H */
