/*
 * Przykład 01 — Minimalny klient LibreHaptics w C11 (ABI v1.1+)
 * Tryby: --self-test | --demo | --parity-hex
 * Licencja: MIT OR Apache-2.0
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

static int run_demo(const char *host, uint16_t port) {
    LH_Client c;
    if (!lh_client_init(&c, host, port)) {
        fprintf(stderr, "Nie udalo sie zainicjalizowac gniazda UDP.\n");
        return 1;
    }

    /* 1. Ogłoszenie aktywnej gry (auto-przełączanie packs/minimal-c-demo) */
    lh_client_send_set_active_game(&c, "minimal-c-demo");

    /* 2. Pojedyncze trafienie w prawą klatkę (z jawną flagą PreferEms) */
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

    /* 3. Batch 2-pakietowy (128 B): strzał z pistoletu (ramię EMS + bark ERM) */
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

    /* 4. Efekt ciągły (ReplaceByHash | Sustained) i jego zatrzymanie (StopByHash) */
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

    printf("[C11 demo] Wyslano %llu pakietow (bledy: %llu) na %s:%u\n",
           (unsigned long long)c.tx_packets, (unsigned long long)c.tx_errors, host, (unsigned)port);
    lh_client_shutdown(&c);
    return 0;
}

#if !defined(_WIN32)
static int run_self_test(void) {
    /* 1. Wektory kontrolne FNV-1a */
    if (lh_fnv1a_hash(NULL) != 0u || lh_fnv1a_hash("") != 0u) return 10;
    if (lh_fnv1a_hash("Flashlight") != 0xE7060113u) return 11;
    if (lh_fnv1a_hash("FLASHLIGHT") != 0xE7060113u) return 12;
    if (lh_fnv1a_hash("Shotgun2x")  != 0x850757E7u) return 13;

    /* 2. Otwieramy lokalny odbiornik UDP na losowym porcie 127.0.0.1:0 */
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

    /* 3. Test ramki SetActiveGame */
    if (!lh_client_send_set_active_game(&c, "minimal-c-test")) return 30;
    uint8_t buf[256];
    ssize_t n = recv(rx, buf, sizeof(buf), 0);
    if (n != 64 || buf[0x0D] != LH_PAYLOAD_CONTROL || buf[0x24] != LH_CONTROL_SET_ACTIVE_GAME) return 31;
    if (memcmp(&buf[0x28], "minimal-c-test", 14) != 0) return 32;

    /* 4. Test kanonicznego pakietu 64 B */
    LH_EventPacket parity = build_parity_packet();
    if (!lh_client_send(&c, parity)) return 40;
    n = recv(rx, buf, sizeof(buf), 0);
    if (n != 64 || buf[0x08] != 42 || buf[0x10] != 0x11 || buf[0x3C] != 0x13 || buf[0x3F] != 0xE7) return 41;

    /* 5. Test ramki StopByHash */
    if (!lh_client_send_stop_by_hash(&c, 0x850757E7u)) return 50;
    n = recv(rx, buf, sizeof(buf), 0);
    if (n != 64 || buf[0x0D] != LH_PAYLOAD_CONTROL || buf[0x24] != LH_CONTROL_STOP_BY_HASH) return 51;
    if (buf[0x3C] != 0xE7 || buf[0x3D] != 0x57 || buf[0x3E] != 0x07 || buf[0x3F] != 0x85) return 52;

    /* 6. Test sanityzacji NaN / Infinity */
    LH_EventPacket safe = lh_make_parametric(
        LH_BUS_ENVIRONMENT, LH_ZONE_TORSO, LH_FLAG_SUPPRESS_EMS,
        NAN, INFINITY, -INFINITY, 99.0f, -5.0f, 5.0f, 1.0f, 999.0f, 0.0f, LH_WAVE_NOISE, 0u);
    if (!isfinite(safe.entry_pos[0]) || safe.spread_radius != 2.50f || safe.payload.synth.energy != 0.0f) return 60;

    lh_client_shutdown(&c);
    close(rx);
    printf("[OK] C11 self-test PASSED (ABI=64B, FNV-1a, Control, NaN guard, loopback UDP port=%u)\n", (unsigned)port);
    return 0;
}
#endif

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--parity-hex") == 0) {
        LH_EventPacket p = build_parity_packet();
        print_hex64(&p);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "--self-test") == 0) {
#if !defined(_WIN32)
        return run_self_test();
#else
        printf("Loopback --self-test w tym przykladzie jest dla POSIX.\n");
        return 0;
#endif
    }
    const char *host = (argc >= 3) ? argv[2] : LH_DEFAULT_HOST;
    uint16_t port = (argc >= 4) ? (uint16_t)atoi(argv[3]) : (uint16_t)LH_DEFAULT_PORT;
    return run_demo(host, port);
}
