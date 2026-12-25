/*
 * Example 02 - Realistic FPS core in C++17 (modeled after standalone-CSVR)
 * Demonstrates RH Z-up -> pure TCS cylinder projection, ERM weapon classes, batches,
 * C.2 ballistic penetration, independent debouncers, and post-mortem suppression.
 * Modes: --self-test | --demo | --parity-hex | --penetration-hex
 * License: MIT OR Apache-2.0
 */

#include "lh_client.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#if !defined(_WIN32)
  #include <sys/time.h>
#endif

namespace fps_lh {

struct Vec3 {
    float x, y, z;
};

enum class WeaponClass {
    Glock18,
    MP5Navy,
    AK47,
    AWP
};

enum class PickupKind {
    BuyEquip = 0,
    Armor    = 1,
    Weapon   = 2,
    Ammo     = 3,
    Count    = 4
};

/* Projects a right-handed Z-up world (GoldSrc / Quake / Source: yaw=0 -> +X forward, +Y left)
 * onto the pure TCS torso cylinder (X: -L/+R, Y: -down/+up, Z: -back/+chest). */
inline Vec3 project_rh_zup_to_tcs(Vec3 source_world, Vec3 chest_world, float yaw_deg, float half_torso_units = 18.0f) {
    float dx = source_world.x - chest_world.x;
    float dy = source_world.y - chest_world.y;
    float dz = source_world.z - chest_world.z;

    float rad = yaw_deg * 0.017453292519943295f;
    float cy = std::cos(rad);
    float sy = std::sin(rad);

    // fwd = (cy, sy, 0), right = (sy, -cy, 0) (because +Y points left!)
    float local_fwd   = dx * cy + dy * sy;
    float local_right = dx * sy - dy * cy;
    float len = std::sqrt(local_fwd * local_fwd + local_right * local_right);

    float ux = (len > 1e-4f) ? (local_right / len) : 0.0f;
    float uz = (len > 1e-4f) ? (local_fwd   / len) : 1.0f;
    float ty = lh_sanitize_clamp(dz / half_torso_units, -0.85f, 0.85f, 0.0f);
    return Vec3{ ux, ty, uz };
}

class FpsHapticsCore {
public:
    bool init(const char *host, uint16_t port) {
        reset_state();
        bool ok = lh_client_init(&client_, host, port);
        if (ok) {
            lh_client_send_set_active_game(&client_, "fps-cpp-example");
        }
        return ok;
    }

    void shutdown() {
        lh_client_shutdown(&client_);
    }

    void reset_state() {
        is_dead_ = false;
        for (double &t : last_pickup_ms_) t = -1e9;
    }

    bool on_round_start() {
        is_dead_ = false;
        LH_EventPacket pkt = lh_make_parametric(
            LH_BUS_UI_FEEDBACK, LH_ZONE_TORSO, LH_FLAG_SUPPRESS_EMS,
            0.0f, 0.35f, 0.90f, 0.55f,
            0.40f, 0.55f, 120.0f, 30.0f, 100.0f,
            LH_WAVE_SINE, lh_fnv1a_hash("RoundStart"));
        return lh_client_send(&client_, pkt);
    }

    bool on_weapon_fire(WeaponClass weap, bool is_left_hand, bool two_handed) {
        if (is_dead_) return false;

        const char *tag = "Glock18";
        float arm_energy = 0.58f, shoulder_energy = 0.52f, off_energy = 0.0f;
        float spread = 0.36f, freq = 158.0f, glide = -50.0f, arm_decay = 50.0f;
        bool bypass = false;

        switch (weap) {
            case WeaponClass::Glock18:
                tag = "Glock18"; arm_energy = 0.58f; shoulder_energy = 0.52f;
                spread = 0.36f; freq = 158.0f; glide = -50.0f; arm_decay = 50.0f;
                break;
            case WeaponClass::MP5Navy:
                tag = "MP5Navy"; arm_energy = 0.68f; shoulder_energy = 0.80f; off_energy = 0.56f;
                spread = 0.58f; freq = 138.0f; glide = -45.0f; arm_decay = 56.0f;
                break;
            case WeaponClass::AK47:
                tag = "AK47"; arm_energy = 0.98f; shoulder_energy = 0.98f; off_energy = 0.72f;
                spread = 0.84f; freq = 86.0f; glide = -38.0f; arm_decay = 72.0f;
                break;
            case WeaponClass::AWP:
                tag = "AWP"; arm_energy = 1.40f; shoulder_energy = 1.18f; off_energy = 0.90f;
                spread = 1.22f; freq = 40.0f; glide = -18.0f; arm_decay = 145.0f;
                bypass = true;
                break;
        }

        float torso_decay = std::fmax(92.0f, arm_decay * 1.75f);
        uint32_t hash = lh_fnv1a_hash(tag);
        float side = is_left_hand ? -1.0f : 1.0f;
        uint8_t dom_zone = is_left_hand ? LH_ZONE_ARM_LEFT : LH_ZONE_ARM_RIGHT;
        uint8_t off_zone = is_left_hand ? LH_ZONE_ARM_RIGHT : LH_ZONE_ARM_LEFT;
        uint16_t extra = bypass ? (uint16_t)LH_FLAG_BYPASS_LIMITER : 0u;

        LH_EventPacket batch[3];
        size_t count = 0;

        // 1. Dominant arm (EMS)
        batch[count++] = lh_make_parametric(
            LH_BUS_WEAPON_RECOIL, dom_zone,
            (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS | extra),
            side * 1.40f, 0.35f, 0.25f, 0.28f,
            arm_energy, 0.92f, freq, glide, arm_decay, LH_WAVE_SINE, hash);

        // 2. Shoulder / chest on vest (vibro ERM, decay >= 92 ms)
        batch[count++] = lh_make_parametric(
            LH_BUS_WEAPON_RECOIL, LH_ZONE_TORSO,
            (uint16_t)(LH_FLAG_SUPPRESS_EMS | extra),
            side * 0.48f, 0.58f, 0.92f, spread,
            shoulder_energy, 0.88f, freq * 0.85f, glide * 0.8f, torso_decay, LH_WAVE_SINE, hash);

        // 3. Stabilizing support arm (for 2H weapons)
        if (two_handed && off_energy > 0.0f) {
            batch[count++] = lh_make_parametric(
                LH_BUS_WEAPON_RECOIL, off_zone,
                (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS | extra),
                -side * 1.40f, 0.35f, 0.25f, 0.28f,
                off_energy, 0.85f, freq, glide, arm_decay * 0.85f, LH_WAVE_SINE, hash);
        }

        return lh_client_send_batch(&client_, batch, count);
    }

    bool on_bullet_damage(Vec3 attacker_world, Vec3 chest_world, float yaw_deg,
                          float damage, int remaining_hp, bool is_headshot) {
        if (is_dead_ || damage <= 0.0f) return false;

        Vec3 tcs = project_rh_zup_to_tcs(attacker_world, chest_world, yaw_deg);
        float energy = lh_sanitize_clamp(0.45f + damage / 45.0f, 0.45f, 1.45f, 0.7f);

        bool sent = false;
        if (is_headshot) {
            // 2-packet batch: head + upper chest/collarbone for vest-only players
            uint32_t h = lh_fnv1a_hash("DamageHeadshot");
            LH_EventPacket batch[2];
            batch[0] = lh_make_parametric(
                LH_BUS_CRITICAL_IMPACT, LH_ZONE_HEAD,
                (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_HEADSHOT | LH_FLAG_PREFER_EMS),
                tcs.x * 0.5f, 1.35f, tcs.z * 0.5f, 0.50f,
                energy, 0.98f, 190.0f, -80.0f, 110.0f, LH_WAVE_TRIANGLE, h);
            batch[1] = lh_make_parametric(
                LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
                (uint16_t)LH_FLAG_SUPPRESS_EMS,
                tcs.x * 0.35f, 0.82f, tcs.z * 0.85f, 0.68f,
                energy * 0.88f, 0.90f, 95.0f, -40.0f, 135.0f, LH_WAVE_SINE, h);
            sent = lh_client_send_batch(&client_, batch, 2u);
        } else {
            // Single pure cylinder packet (do not duplicate lateral flank hits!)
            LH_EventPacket pkt = lh_make_parametric(
                LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
                (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
                tcs.x, tcs.y, tcs.z, 0.38f,
                energy, 0.92f, 140.0f, -55.0f, 115.0f,
                LH_WAVE_SINE, lh_fnv1a_hash("DamageBullet"));
            sent = lh_client_send(&client_, pkt);
        }

        if (remaining_hp <= 0) {
            is_dead_ = true;
            LH_EventPacket death = lh_make_parametric(
                LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
                (uint16_t)(LH_FLAG_BYPASS_LIMITER | LH_FLAG_SUPPRESS_EMS),
                0.0f, 0.0f, 0.0f, 2.00f,
                1.20f, 0.40f, 35.0f, -20.0f, 480.0f,
                LH_WAVE_SINE, lh_fnv1a_hash("PlayerDeath"));
            lh_client_send(&client_, death);
        }
        return sent;
    }

    /* High-caliber through-body ballistic hit using ABI v1.1 C.2 Trajectory */
    bool on_sniper_penetration(Vec3 attacker_world, Vec3 chest_world, float yaw_deg,
                               float depth, float exit_energy) {
        if (is_dead_) return false;
        Vec3 entry = project_rh_zup_to_tcs(attacker_world, chest_world, yaw_deg);
        // Bullet travels from attacker into torso -> exit vector points opposite entry (X, Z)
        LH_EventPacket pkt = lh_make_penetration(
            LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
            (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
            entry.x, entry.y, entry.z,
            -entry.x, 0.0f, -entry.z,
            depth, exit_energy, 0.20f);
        return lh_client_send(&client_, pkt);
    }

    bool on_flashbang() {
        if (is_dead_) return false;
        uint32_t h = lh_fnv1a_hash("Flashbang");
        LH_EventPacket batch[3];
        batch[0] = lh_make_parametric(
            LH_BUS_CRITICAL_IMPACT, LH_ZONE_HEAD,
            (uint16_t)(LH_FLAG_HEADSHOT | LH_FLAG_SUPPRESS_EMS),
            -0.45f, 1.35f, 0.40f, 0.55f,
            0.95f, 0.85f, 220.0f, -60.0f, 220.0f, LH_WAVE_NOISE, h);
        batch[1] = lh_make_parametric(
            LH_BUS_CRITICAL_IMPACT, LH_ZONE_HEAD,
            (uint16_t)(LH_FLAG_HEADSHOT | LH_FLAG_SUPPRESS_EMS),
            0.45f, 1.35f, 0.40f, 0.55f,
            0.95f, 0.85f, 220.0f, -60.0f, 220.0f, LH_WAVE_NOISE, h);
        // 3rd layer: upper-chest shockwave for players without a head strap
        batch[2] = lh_make_parametric(
            LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
            (uint16_t)LH_FLAG_SUPPRESS_EMS,
            0.0f, 0.72f, 0.75f, 0.95f,
            0.78f, 0.70f, 70.0f, -30.0f, 240.0f, LH_WAVE_NOISE, h);
        return lh_client_send_batch(&client_, batch, 3u);
    }

    /* Independent debouncers per pickup category (120 ms) */
    bool on_pickup(PickupKind kind, double now_ms) {
        size_t idx = static_cast<size_t>(kind);
        if (is_dead_ || idx >= static_cast<size_t>(PickupKind::Count)) return false;
        if ((now_ms - last_pickup_ms_[idx]) < 120.0) return false;
        last_pickup_ms_[idx] = now_ms;

        static const char *const kTags[4] = { "BuyEquip", "PickupArmor", "PickupWeapon", "PickupAmmo" };
        LH_EventPacket pkt = lh_make_parametric(
            LH_BUS_UI_FEEDBACK, LH_ZONE_TORSO, LH_FLAG_SUPPRESS_EMS,
            0.0f, 0.25f, 0.95f, 0.42f,
            0.44f, 0.65f, 160.0f, 25.0f, 95.0f,
            LH_WAVE_SINE, lh_fnv1a_hash(kTags[idx]));
        return lh_client_send(&client_, pkt);
    }

    uint64_t tx_packets() const { return client_.tx_packets; }

private:
    LH_Client client_{};
    bool is_dead_ = false;
    double last_pickup_ms_[4]{ -1e9, -1e9, -1e9, -1e9 };
};

} // namespace fps_lh

static LH_EventPacket build_parity_packet() {
    LH_EventPacket p = lh_make_parametric(
        LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        0.0f, 0.5f, 1.0f, 0.25f,
        1.0f, 0.75f, 128.0f, -64.0f, 120.0f,
        LH_WAVE_SINE, lh_fnv1a_hash("Flashlight"));
    p.sequence_id = 42u;
    return p;
}

static LH_EventPacket build_penetration_parity_packet() {
    LH_EventPacket p = lh_make_penetration(
        LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO,
        (uint16_t)(LH_FLAG_ACTIVE_BRAKING | LH_FLAG_PREFER_EMS),
        0.25f, 0.25f, 1.0f,
        0.0f, 0.0f, -1.0f,
        0.75f, 1.0f, 0.25f);
    p.sequence_id = 43u;
    return p;
}

static int run_pure_math_checks() {
    using namespace fps_lh;
    // Test RH Z-up -> TCS projection (yaw = 0 deg: +X forward, +Y left)
    Vec3 origin{0, 0, 0};
    auto f = project_rh_zup_to_tcs({100, 0, 0}, origin, 0.0f);
    auto b = project_rh_zup_to_tcs({-100, 0, 0}, origin, 0.0f);
    auto l = project_rh_zup_to_tcs({0, 100, 0}, origin, 0.0f);
    auto r = project_rh_zup_to_tcs({0, -100, 0}, origin, 0.0f);
    if (std::fabs(f.z - 1.0f) > 0.01f || std::fabs(b.z + 1.0f) > 0.01f) return 10;
    if (std::fabs(l.x + 1.0f) > 0.01f || std::fabs(r.x - 1.0f) > 0.01f) return 11;

    // yaw = 90 deg (player faces +Y -> right is +X!)
    auto r90 = project_rh_zup_to_tcs({100, 0, 0}, origin, 90.0f);
    if (std::fabs(r90.x - 1.0f) > 0.01f || std::fabs(r90.z) > 0.01f) return 12;

    // C.2 Penetration packet layout check
    LH_EventPacket pen = build_penetration_parity_packet();
    if ((pen.flags & LH_FLAG_PENETRATION) == 0u) return 13;
    const auto *pb = reinterpret_cast<const uint8_t *>(&pen);
    for (int i = 0x38; i < 64; ++i) {
        if (pb[i] != 0u) return 14;
    }
    return 0;
}

#if !defined(_WIN32)
namespace {

struct ScopedFd {
    int fd = -1;
    ~ScopedFd() {
        if (fd >= 0) close(fd);
    }
};

struct ScopedCore {
    fps_lh::FpsHapticsCore &core;
    ~ScopedCore() { core.shutdown(); }
};

} // namespace

static std::vector<LH_EventPacket> recv_batch(int rx) {
    uint8_t raw[LH_PACKET_SIZE_BYTES * LH_MAX_BATCH_PACKETS];
    ssize_t n = recv(rx, raw, sizeof(raw), 0);
    std::vector<LH_EventPacket> out;
    if (n > 0 && (n % 64) == 0) {
        size_t cnt = static_cast<size_t>(n / 64);
        out.resize(cnt);
        std::memcpy(out.data(), raw, static_cast<size_t>(n));
    }
    return out;
}

static bool has_explicit_ems(uint16_t flags) {
    bool pref = (flags & LH_FLAG_PREFER_EMS) != 0;
    bool supp = (flags & LH_FLAG_SUPPRESS_EMS) != 0;
    return pref != supp; // exactly one bit set!
}

static int run_self_test() {
    using namespace fps_lh;
    int pure_rc = run_pure_math_checks();
    if (pure_rc != 0) return pure_rc;

    Vec3 origin{0, 0, 0};

    // 2. Loopback UDP socket (RAII-guarded)
    ScopedFd rx_guard{ socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP) };
    if (rx_guard.fd < 0) return 20;
    timeval tv{1, 0};
    setsockopt(rx_guard.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(rx_guard.fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) return 21;
    socklen_t alen = sizeof(addr);
    getsockname(rx_guard.fd, reinterpret_cast<sockaddr *>(&addr), &alen);
    uint16_t port = ntohs(addr.sin_port);

    FpsHapticsCore core;
    ScopedCore core_guard{ core };
    if (!core.init("127.0.0.1", port)) return 22;
    auto init_pkt = recv_batch(rx_guard.fd);
    if (init_pkt.size() != 1 || init_pkt[0].payload_type != LH_PAYLOAD_CONTROL) return 23;

    // 3. Weapon-class spread_radius progression + torso_decay >= 92 ms
    core.on_weapon_fire(WeaponClass::Glock18, false, false);
    auto glock = recv_batch(rx_guard.fd);
    core.on_weapon_fire(WeaponClass::MP5Navy, false, true);
    auto mp5 = recv_batch(rx_guard.fd);
    core.on_weapon_fire(WeaponClass::AK47, false, true);
    auto ak = recv_batch(rx_guard.fd);
    core.on_weapon_fire(WeaponClass::AWP, false, true);
    auto awp = recv_batch(rx_guard.fd);

    if (glock.size() != 2 || mp5.size() != 3 || ak.size() != 3 || awp.size() != 3) return 30;
    if (!(glock[1].spread_radius < mp5[1].spread_radius &&
          mp5[1].spread_radius < ak[1].spread_radius &&
          ak[1].spread_radius < awp[1].spread_radius)) return 31;
    if (glock[1].payload.synth.decay_ms < 92.0f || awp[1].payload.synth.decay_ms < 92.0f) return 32;
    if (ak[0].payload.synth.effect_hash != ak[1].payload.synth.effect_hash ||
        ak[1].payload.synth.effect_hash != ak[2].payload.synth.effect_hash) return 33;
    for (const auto &p : ak) if (!has_explicit_ems(p.flags)) return 34;

    // 4. Headshot (2 packets), Flashbang (3 packets), and C.2 Sniper Penetration (1 packet)
    core.on_bullet_damage({100, 0, 10}, origin, 0.0f, 45.0f, 55, true);
    auto hs = recv_batch(rx_guard.fd);
    if (hs.size() != 2 || hs[0].zone_hint != LH_ZONE_HEAD || hs[1].zone_hint != LH_ZONE_TORSO) return 40;

    core.on_flashbang();
    auto fb = recv_batch(rx_guard.fd);
    if (fb.size() != 3 || fb[2].zone_hint != LH_ZONE_TORSO) return 41;

    if (!core.on_sniper_penetration({100, 0, 0}, origin, 0.0f, 0.85f, 1.1f)) return 42;
    auto pen = recv_batch(rx_guard.fd);
    if (pen.size() != 1 || (pen[0].flags & LH_FLAG_PENETRATION) == 0u) return 43;
    if (std::fabs(pen[0].payload.trajectory.exit_dir[2] + 1.0f) > 0.01f) return 44;

    // 5. Independent debouncers: all 4 pickups at t = 1000 ms must pass!
    if (!core.on_pickup(PickupKind::BuyEquip, 1000.0)) return 50;
    if (!core.on_pickup(PickupKind::Armor,    1000.0)) return 51;
    if (!core.on_pickup(PickupKind::Weapon,   1000.0)) return 52;
    if (!core.on_pickup(PickupKind::Ammo,     1000.0)) return 53;
    if (core.on_pickup(PickupKind::Ammo,      1050.0)) return 54; // same pickup < 120 ms -> suppressed
    for (int i = 0; i < 4; ++i) if (recv_batch(rx_guard.fd).size() != 1) return 55;

    // 6. Lethal hit ordering + post-mortem suppression + RoundStart
    core.on_bullet_damage({0, -100, 0}, origin, 0.0f, 60.0f, 0, false);
    auto lethal = recv_batch(rx_guard.fd);
    auto death  = recv_batch(rx_guard.fd);
    if (lethal.size() != 1 || lethal[0].payload.synth.effect_hash != lh_fnv1a_hash("DamageBullet")) return 60;
    if (death.size() != 1  || death[0].payload.synth.effect_hash != lh_fnv1a_hash("PlayerDeath")) return 61;
    if (core.on_bullet_damage({100, 0, 0}, origin, 0.0f, 15.0f, 0, false)) return 62;
    core.on_round_start();
    if (recv_batch(rx_guard.fd).size() != 1) return 63;
    if (!core.on_bullet_damage({100, 0, 0}, origin, 0.0f, 15.0f, 85, false)) return 64;
    recv_batch(rx_guard.fd);

    std::printf("[OK] C++17 FPS self-test PASSED (tx=%llu, all invariants verified)\n",
                static_cast<unsigned long long>(core.tx_packets()));
    return 0;
}
#endif

static void print_hex64(const LH_EventPacket &p) {
    const auto *b = reinterpret_cast<const uint8_t *>(&p);
    for (int i = 0; i < 64; ++i) std::printf("%02x", b[i]);
    std::printf("\n");
}

int main(int argc, char **argv) {
    if (argc >= 2 && std::strcmp(argv[1], "--parity-hex") == 0) {
        print_hex64(build_parity_packet());
        return 0;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--penetration-hex") == 0) {
        print_hex64(build_penetration_parity_packet());
        return 0;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--self-test") == 0) {
#if !defined(_WIN32)
        return run_self_test();
#else
        int rc = run_pure_math_checks();
        if (rc == 0) {
            std::printf("[OK] C++17 pure math self-test PASSED (loopback socket check is POSIX-only)\n");
        }
        return rc;
#endif
    }

    const char *host = (argc >= 3) ? argv[2] : LH_DEFAULT_HOST;
    uint16_t port = (argc >= 4) ? static_cast<uint16_t>(std::atoi(argv[3])) : LH_DEFAULT_PORT;
    fps_lh::FpsHapticsCore core;
    core.init(host, port);
    core.on_weapon_fire(fps_lh::WeaponClass::Glock18, false, false);
    core.on_weapon_fire(fps_lh::WeaponClass::AK47, false, true);
    core.on_weapon_fire(fps_lh::WeaponClass::AWP, false, true);
    core.on_bullet_damage({0, -100, 5}, {0, 0, 0}, 0.0f, 32.0f, 68, false);
    core.on_bullet_damage({100, 0, 12}, {0, 0, 0}, 0.0f, 45.0f, 23, true);
    core.on_sniper_penetration({100, 0, 0}, {0, 0, 0}, 0.0f, 0.85f, 1.1f);
    core.on_flashbang();
    std::printf("[C++17 demo] Sent %llu packet(s) to %s:%u\n",
                static_cast<unsigned long long>(core.tx_packets()), host, port);
    core.shutdown();
    return 0;
}
