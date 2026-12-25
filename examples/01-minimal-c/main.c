/*
 * Example 01 - Minimal LibreHaptics client in C11 (ABI v1.1+)
 * Modes: --self-test | --demo | --parity-hex | --penetration-hex
 * License: MIT OR Apache-2.0
 */

#include "lh_client.h"

#include <stdio.h>
#include <stdlib.h>
#if !defined(_WIN32)
  #include <sys/time.h>
#endif

static void print_hex64(const LH_EventPacket *pkt) {
    const uint8_t *b = (const uint8_t *)pkt;
    for (int i = 0; i < LH_PACKET_SIZE_BYTES; ++i) {
        printf("%02x", (unsigned)b[i]);
    }
    printf("\n");
}

static LH_EventPacket build_parity_packet(void) {
    LH_EventPacket pkt = lh_make_parametric(
        LH_BUS_CRITICAL_IMPACT,
        LH_ZONE_TORSO,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        0.0f, 0.5f, 1.0f, 0.25f,
        1.0f, 0.75f, 128.0f, -64.0f, 120.0f,
        LH_WAVE_SINE,
        lh_fnv1a_hash("Flashlight")
    );
    pkt.sequence_id = 42u;
    return pkt;
}

static LH_EventPacket build_penetration_parity_packet(void) {
    LH_EventPacket pkt = lh_make_penetration(
        LH_BUS_CRITICAL_IMPACT,
        LH_ZONE_TORSO,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        0.25f, 0.25f, 1.0f,
        0.0f, 0.0f, -1.0f,
        0.75f, 1.0f, 0.25f
    );
    pkt.sequence_id = 43u;
    return pkt;
}

static int run_demo(const char *host, uint16_t port) {
    LH_Client c;
    if (!lh_client_init(&c, host, port)) {
        fprintf(stderr, "Failed to initialize UDP socket.\n");
        return 1;
    }

    /* 1. Announce active game (auto-switches packs/minimal-c-demo) */
    lh_client_send_set_active_game(&c, "minimal-c-demo");

    /* 2. Single hit on the right chest (with explicit PreferEms flag) */
    LH_EventPacket hit = lh_make_parametric(
        LH_BUS_CRITICAL_IMPACT,
        LH_ZONE_TORSO,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        0.35f, 0.40f, 0.94f, 0.38f,
        0.90f, 0.92f, 140.0f, -55.0f, 115.0f,
        LH_WAVE_SINE,
        lh_fnv1a_hash("DamageBullet")
    );
    lh_client_send(&c, hit);

    /* 3. Through-torso ballistic penetration (C.2 Trajectory) */
    LH_EventPacket pen = lh_make_penetration(
        LH_BUS_CRITICAL_IMPACT,
        LH_ZONE_TORSO,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        0.25f, 0.25f, 1.0f,
        0.0f, 0.0f, -1.0f,
        0.85f, 1.10f, 0.20f
    );
    lh_client_send(&c, pen);

    /* 4. 2-packet batch (128 B): pistol shot (arm EMS + shoulder ERM) */
    uint32_t usp_hash = lh_fnv1a_hash("USP");
    LH_EventPacket batch[2];
    batch[0] = lh_make_parametric(
        LH_BUS_WEAPON_RECOIL, LH_ZONE_ARM_RIGHT,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        1.40f, 0.35f, 0.25f, 0.25f,
        0.65f, 0.88f, 155.0f, -50.0f, 52.0f,
        LH_WAVE_SINE, usp_hash
    );
    batch[1] = lh_make_parametric(
        LH_BUS_WEAPON_RECOIL, LH_ZONE_TORSO,
        (uint16_t)LH_FLAG_SUPPRESS_EMS,
        0.48f, 0.58f, 0.92f, 0.38f,
        0.60f, 0.80f, 110.0f, -35.0f, 95.0f,
        LH_WAVE_SINE, usp_hash
    );
    lh_client_send_batch(&c, batch, 2u);

    /* 5. Continuous effect (ReplaceByHash | Sustained) and its stop frame (StopByHash) */
    uint32_t beam_hash = lh_fnv1a_hash("LaserBeam");
    LH_EventPacket beam = lh_make_parametric(
        LH_BUS_WEAPON_RECOIL, LH_ZONE_ARM_RIGHT,
        (uint16_t)(LH_FLAG_SUPPRESS_EMS | LH_FLAG_REPLACE_BY_HASH | LH_FLAG_SUSTAINED),
        1.40f, 0.35f, 0.25f, 0.30f,
        0.55f, 0.30f, 90.0f, 0.0f, 120.0f,
        LH_WAVE_TRIANGLE, beam_hash
    );
    lh_client_send(&c, beam);
    lh_client_send_stop_by_hash(&c, beam_hash);

    printf("[C11 demo] Sent %llu packet(s) (errors: %llu) to %s:%u\n",
           (unsigned long long)c.tx_packets, (unsigned long long)c.tx_errors, host, (unsigned)port);
    lh_client_shutdown(&c);
    return 0;
}

static int run_pure_checks(void) {
    /* 1. Canonical FNV-1a test vectors */
    if (lh_fnv1a_hash(NULL) != 0u || lh_fnv1a_hash("") != 0u) return 10;
    if (lh_fnv1a_hash("Flashlight") != 0xE7060113u) return 11;
    if (lh_fnv1a_hash("FLASHLIGHT") != 0xE7060113u) return 12;
    if (lh_fnv1a_hash("Shotgun2x")  != 0x850757E7u) return 13;

    /* 2. NaN / Infinity sanitization and Penetration flag stripping in C.1 */
    LH_EventPacket safe = lh_make_parametric(
        LH_BUS_ENVIRONMENT, LH_ZONE_TORSO, (uint16_t)(LH_FLAG_SUPPRESS_EMS | LH_FLAG_PENETRATION),
        NAN, INFINITY, -INFINITY, 99.0f, -5.0f, 5.0f, 1.0f, 999.0f, 0.0f, LH_WAVE_NOISE, 0u);
    if (!lh_is_finite_f(safe.entry_pos[0]) || safe.spread_radius != 2.50f || safe.payload.synth.energy != 0.0f) return 60;
    if ((safe.flags & LH_FLAG_PENETRATION) != 0u) return 61;

    /* 3. C.2 Penetration packet invariants (bytes 0x38..0x3F must be strictly 0) */
    LH_EventPacket pen = build_penetration_parity_packet();
    const uint8_t *pb = (const uint8_t *)&pen;
    if ((pen.flags & LH_FLAG_PENETRATION) == 0u) return 62;
    for (int i = 0x38; i < LH_PACKET_SIZE_BYTES; ++i) {
        if (pb[i] != 0u) return 63;
    }
    return 0;
}

#if !defined(_WIN32)
static int run_self_test(void) {
    int rc = run_pure_checks();
    if (rc != 0) return rc;

    /* Open a local UDP receiver on an ephemeral port (127.0.0.1:0) */
    int rx = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (rx < 0) return 20;

    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(rx, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in bind_addr;
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &bind_addr.sin_addr);
    if (bind(rx, (struct sockaddr *)&bind_addr, sizeof(bind_addr)) != 0) {
        close(rx);
        return 21;
    }

    socklen_t addr_len = sizeof(bind_addr);
    if (getsockname(rx, (struct sockaddr *)&bind_addr, &addr_len) != 0) {
        close(rx);
        return 22;
    }
    uint16_t port = ntohs(bind_addr.sin_port);

    LH_Client c;
    if (!lh_client_init(&c, "127.0.0.1", port)) {
        close(rx);
        return 23;
    }

    int err = 0;
    uint8_t buf[640];
    ssize_t n;

    /* 3. Test SetActiveGame control frame */
    if (!lh_client_send_set_active_game(&c, "minimal-c-test")) { err = 30; goto cleanup; }
    n = recv(rx, buf, sizeof(buf), 0);
    if (n != 64 || buf[0x0D] != LH_PAYLOAD_CONTROL || buf[0x24] != LH_CONTROL_SET_ACTIVE_GAME) { err = 31; goto cleanup; }
    if (memcmp(&buf[0x28], "minimal-c-test", 14) != 0) { err = 32; goto cleanup; }

    /* 4. Test canonical 64 B C.1 parity packet */
    {
        LH_EventPacket parity = build_parity_packet();
        if (!lh_client_send(&c, parity)) { err = 40; goto cleanup; }
        n = recv(rx, buf, sizeof(buf), 0);
        if (n != 64 || buf[0x08] != 42 || buf[0x10] != 0x11 || buf[0x3C] != 0x13 || buf[0x3F] != 0xE7) { err = 41; goto cleanup; }
    }

    /* 5. Test canonical 64 B C.2 Penetration packet */
    {
        LH_EventPacket pen = build_penetration_parity_packet();
        if (!lh_client_send(&c, pen)) { err = 45; goto cleanup; }
        n = recv(rx, buf, sizeof(buf), 0);
        if (n != 64 || buf[0x08] != 43 || buf[0x10] != 0x15) { err = 46; goto cleanup; }
        for (int i = 0x38; i < 64; ++i) {
            if (buf[i] != 0u) { err = 47; goto cleanup; }
        }
    }

    /* 6. Test StopByHash control frame + hash==0 guard */
    if (lh_client_send_stop_by_hash(&c, 0u)) { err = 49; goto cleanup; }
    if (!lh_client_send_stop_by_hash(&c, 0x850757E7u)) { err = 50; goto cleanup; }
    n = recv(rx, buf, sizeof(buf), 0);
    if (n != 64 || buf[0x0D] != LH_PAYLOAD_CONTROL || buf[0x24] != LH_CONTROL_STOP_BY_HASH) { err = 51; goto cleanup; }
    if (buf[0x3C] != 0xE7 || buf[0x3D] != 0x57 || buf[0x3E] != 0x07 || buf[0x3F] != 0x85) { err = 52; goto cleanup; }

    /* 7. Test auto-chunked batch (>8 packets -> 512 B + 64 B) */
    {
        LH_EventPacket many[9];
        for (int i = 0; i < 9; ++i) {
            many[i] = lh_make_parametric(
                LH_BUS_UI_FEEDBACK, LH_ZONE_TORSO, LH_FLAG_SUPPRESS_EMS,
                0.0f, 0.2f, 1.0f, 0.3f, 0.4f, 0.5f, 120.0f, 0.0f, 80.0f, LH_WAVE_SINE, 0u);
        }
        if (!lh_client_send_batch(&c, many, 9u)) { err = 70; goto cleanup; }
        ssize_t n1 = recv(rx, buf, sizeof(buf), 0);
        ssize_t n2 = recv(rx, buf, sizeof(buf), 0);
        if (n1 != 512 || n2 != 64) { err = 71; goto cleanup; }
    }

    printf("[OK] C11 self-test PASSED (ABI=64B C.1+C.2, FNV-1a, Control, chunked batch, loopback UDP port=%u)\n", (unsigned)port);

cleanup:
    lh_client_shutdown(&c);
    close(rx);
    return err;
}
#endif

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--parity-hex") == 0) {
        LH_EventPacket p = build_parity_packet();
        print_hex64(&p);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "--penetration-hex") == 0) {
        LH_EventPacket p = build_penetration_parity_packet();
        print_hex64(&p);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "--self-test") == 0) {
#if !defined(_WIN32)
        return run_self_test();
#else
        int rc = run_pure_checks();
        if (rc == 0) {
            printf("[OK] C11 pure self-test PASSED (loopback socket check is POSIX-only)\n");
        }
        return rc;
#endif
    }
    const char *host = (argc >= 3) ? argv[2] : LH_DEFAULT_HOST;
    uint16_t port = (argc >= 4) ? (uint16_t)atoi(argv[3]) : (uint16_t)LH_DEFAULT_PORT;
    return run_demo(host, port);
}
