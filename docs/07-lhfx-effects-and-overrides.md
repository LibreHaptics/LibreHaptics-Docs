# 07. `.lhfx` Effects and Hybrid Overrides (`effect_hash`)

One of the biggest advantages of LibreHaptics is its **hybrid model**:
- Your mod **works immediately with zero external asset files**, because every packet carries full procedural parameters (3D position, energy, spread, frequency, decay).
- At the same time, the last 4 bytes of every `Parametric` packet (`offset 0x3C`) can carry a **32-bit hash of the effect name (`effect_hash`)**.
- If a player or community creator installs a `.lhfxpack` containing an effect whose `metadata.id` matches that hash, **the Loom engine automatically replaces the procedural packet with the hand-tuned `.lhfx` asset** (or mutes it completely) without touching your mod's code.

---

## 1. How the Engine Resolves `effect_hash`

```mermaid
flowchart TD
    PKT["Incoming Parametric Packet<br/>(offset 0x3C = effect_hash)"] --> CHECK{"effect_hash != 0?"}
    CHECK -->|"No (0)"| PROC["Play original<br/>procedural packet"]
    CHECK -->|"Yes"| LUT["Lookup in LhfxAssetRegistry:<br/>1. overrides/<br/>2. packs/{gameId}/<br/>3. packs/_global/<br/>(NO SemanticAnalyzer!)"]
    LUT -->|"No match"| PROC
    LUT -->|"Found .lhfx"| MUTE{"Has active layers<br/>(enabled && !is_muted)?"}
    MUTE -->|"No (all disabled)"| SILENT["Intentional Mute<br/>0 voices (do NOT fall back to procedural!)"]
    MUTE -->|"Yes"| PLAY["Play .lhfx layers<br/>(inherit entry_pos if default_position == null)<br/>+ deduplicate matching hashes in the same datagram"]
```

---

## 2. Canonical Hash Algorithm: **FNV-1a 32-bit (ASCII Lowercase)**

The algorithm must be **identical in every language** (matching `LH_EffectHash.cs` in `LibreHaptics.Common`):
- `offset_basis = 2166136261u` (`0x811C9DC5`)
- `prime = 16777619u` (`0x01000193`)
- Encoding: **UTF-8** bytes of the string, folding only ASCII bytes `'A'..'Z'` (`0x41..0x5A`) to `'a'..'z'` (`+32`).
- `null` or empty string `""` -> **`0u`** (skips asset lookup).

```c
static inline uint32_t lh_fnv1a_hash(const char *name) {
    if (!name || !name[0]) return 0u;
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        hash ^= (uint32_t)c;
        hash *= 16777619u;
    }
    return hash;
}
```

### Mandatory Test Vectors (Always Verify!)

| Input Name | Expected Hash (hex) | Expected Hash (dec) |
|---|---|---|
| `""` or `NULL` | `0x00000000` | `0` |
| `"Flashlight"` / `"flashlight"` / `"FLASHLIGHT"` | **`0xE7060113`** | `3875930387` |
| `"Shotgun2x"` / `"shotgun2x"` | **`0x850757E7`** | `2231850983` |

You can compute and verify any name from the command line:
```bash
python3 tools/lh_hash.py --verify
python3 tools/lh_hash.py DamageBullet AK47 M4A1Silenced
```

---

## 3. Deduplication of Multi-Packet Batches (`N × 64 B`)

When a single game event consists of multiple packets sent **inside one UDP datagram** (for example, an `M4A1` shot: dominant arm + shoulder + support hand):
- Give **all 3 packets the same `effect_hash`** (`fnv1a("M4A1")`).
- When `UdpEventReceiver` matches an `m4a1.lhfx` override (or mute) on the **first** packet, it automatically skips any remaining packets with the same hash **within that same datagram**.
- As a result, a player's custom `m4a1.lhfx` fires **once**, not three times.

### When Should You Assign Separate Hashes?
Every semantically distinct variant should have its **own unique tag** so players can tune or mute it independently:
- **Good:** `USP` and `USPSilenced`, `M4A1` and `M4A1Silenced`
- **Good:** `DamageKevlar` and `KevlarBreak`
- **Good:** `KnifeSwing` (air swing), `KnifeSlash` (light cut), `KnifeStab` (heavy thrust)
- **Good:** `HeartbeatLub` and `HeartbeatDub`
- **Avoid:** using a single generic `"WeaponFire"` hash for every weapon in the game.

### Recommended Tag Naming Convention (`metadata.id`)
- Use **`PascalCase`** (ASCII only, no spaces); the hash folds ASCII letters to lowercase automatically.
- **Always publish a complete tag table** in your mod's `README.md` (see `standalone-CSVR/README_LIBREHAPTICS.md` as a reference) so `.lhfxpack` creators know which `metadata.id` values they can override.
- Common categories:
  - Damage: `DamageBullet`, `DamageKevlar`, `KevlarBreak`, `DamageHeadshot`, `DamageMelee`, `DamageExplosion`, `DamageFall`, `DamageFire`, `Flashbang`, `PlayerDeath`
  - Weapons: specific names (`Glock18`, `AK47`, `M3Shotgun`, `AWP`, `BowDraw`, `BowRelease`, `SwordClash`, `ShieldBlock`)
  - Environment & movement: `Explosion3D`, `Landing`, `Footstep`, `Rain`, `Swimming`, `Thunder`
  - Vitals & UI: `HeartbeatLub`, `HeartbeatDub`, `Flashlight`, `WeaponReload`, `WeaponSwitch`, `PickupAmmo`, `PickupArmor`, `HolsterIn`, `HolsterOut`, `RoundStart`

---

## 4. Anatomy of an `.lhfx` File (LHFX v1.1)

An `.lhfx` file is a UTF-8 **JSON** document. Accepted `lhfx_version` values: `"1.1"` (plus backward-compatible `"1.0"` and `"1.0-RC1"`). Note that `freq_glide_hz` in `.lhfx` layers is clamped to `[-300.0 .. +300.0]` Hz by `LhfxAssetRegistry`.

Key trick for directional effects (such as incoming hits):
- Set `"mode": "tcs_point"` and **`"default_position": null`** (or omit `default_position`). The layer then **inherits the live 3D `entry_pos` from the game's UDP packet**.
- If you specify a concrete `"default_position": { "x": 0.48, "y": 0.58, "z": 0.92 }`, the effect always plays at that fixed location (such as the right shoulder).

```json
{
  "lhfx_version": "1.1",
  "metadata": {
    "id": "M3Shotgun",
    "name": "M3 12-Gauge Heavy Kick",
    "author": "Community Modder",
    "version": "1.0.0",
    "priority": 9,
    "target_bus": "WEAPON_RECOIL",
    "tags": ["weapon", "shotgun", "recoil"]
  },
  "spatial": {
    "mode": "tcs_point",
    "default_position": null,
    "spread_radius": 1.15,
    "attenuation_curve": "gaussian"
  },
  "layers": [
    {
      "id": "arm_kick_ems",
      "modality": "ems",
      "enabled": true,
      "is_muted": false,
      "time_offset_ms": 0.0,
      "zone_hint": "ArmRight",
      "envelope": {
        "attack_ms": 1.0,
        "decay_ms": 65.0,
        "sustain_level": 0.0,
        "release_ms": 10.0,
        "curve_type": "exponential_decay"
      },
      "parameters": {
        "intensity": 1.0,
        "pulse_width_us": 260,
        "frequency_hz": 90.0
      }
    },
    {
      "id": "chest_boom_vibro",
      "modality": "vibro",
      "enabled": true,
      "is_muted": false,
      "time_offset_ms": 12.0,
      "zone_hint": "Torso",
      "envelope": {
        "attack_ms": 2.0,
        "decay_ms": 185.0,
        "sustain_level": 0.0,
        "release_ms": 30.0,
        "curve_type": "exponential_decay"
      },
      "parameters": {
        "intensity": 1.15,
        "sharpness": 0.94,
        "base_freq_hz": 55.0,
        "freq_glide_hz": -28.0,
        "wave_shape": "sine",
        "active_braking": true
      }
    }
  ]
}
```

### How to Intentionally Mute an Unwanted Effect
If a player does not want to feel footsteps (`Footstep`), an `.lhfx` file with `"id": "Footstep"` where every layer has `"enabled": false` (or `"is_muted": true`) silences it cleanly. See the ready example in [`examples/07-lhfx-override-pack/effects/footstep_muted.lhfx`](../examples/07-lhfx-override-pack/effects/footstep_muted.lhfx).

### Optional LHFX v1.1 Extensions
- **`telemetry_bindings`:** dictionary of dynamic formulas (`FastFormulaCompiler`), e.g. `"dynamic_energy": "Clamp(last_damage / 50.0, 0.2, 1.5)"`, referenced in parameters as `"$dynamic_energy"`.
- **`spatial.keyframes`:** animates 3D position and `spread_radius` over time (`time_ms`, `position`, `spread_radius`, `energy_multiplier`).
- **`parameters.motor_frames`:** 2D simple mode (per-motor frame sequences with `start_ms`, `duration_ms`, `motor_intensities`, and `transition_mode`: `step` / `linear` / `smoothstep`). A layer using `motor_frames` should always keep valid `envelope` and `spatial` fields as a fallback for other vests.
- **Legacy converters:** the main `LibreHaptics` repository also includes `LibreHaptics.Creator.Converters` for converting legacy `.tact` / `.owo` / TrueGear assets into `.lhfx`.

---

## 5. `.lhfxpack` Archive Structure

An `.lhfxpack` file is a standard **ZIP archive** with a renamed extension:

```text
standalone-MyGame.lhfxpack (ZIP)
├── manifest.json
└── effects/
    ├── shotgun_heavy.lhfx
    ├── damage_bullet.lhfx
    └── footstep_muted.lhfx
```

Key `manifest.json` fields (matching `LhfxManifest.cs`):
- `pack_id`: unique pack ID (e.g. `"mygame-enhanced-erm"`).
- `name`, `version` (SemVer), `author`, `description`.
- `target_game_id`: game ID matching `id` in `librehaptics-mod.json` (e.g. `"standalone-MyGame"`).
- `min_lh_version`: minimum LibreHaptics version (e.g. `"1.1.0"`).
- `effect_count`: number of `.lhfx` files included in the pack.
- `supported_hardware`: e.g. `["truegear_me02", "bhaptics_x40", "bhaptics_x16"]`.

A complete example ready to package with `zip -r` is available in [`examples/07-lhfx-override-pack/`](../examples/07-lhfx-override-pack/README.md).

---

**Previous:** [<- 06. Designing Good Effects](06-designing-good-effects.md) | **Next:** [08. Game Integration Paths ->](08-game-integration-paths.md)
