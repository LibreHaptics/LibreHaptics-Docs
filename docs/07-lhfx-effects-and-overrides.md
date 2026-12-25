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
    CHECK -->|"Yes"| LUT["Lookup in LhfxAssetRegistry:<br/>1. overrides/<br/>2. packs/{gameId}/ + ActivePackPath<br/>3. packs/_global/ + packs/*.lhfxpack<br/>(NO SemanticAnalyzer!)"]
    LUT -->|"No match"| PROC
    LUT -->|"Found .lhfx"| MUTE{"Has active layers<br/>(enabled && !is_muted)?"}
    MUTE -->|"No (all disabled)"| SILENT["Intentional Mute<br/>0 voices (do NOT fall back to procedural!)"]
    MUTE -->|"Yes"| PLAY["Play .lhfx layers<br/>(inherit entry_pos ONLY if mode=='tcs_point' && default_position==null)<br/>+ deduplicate matching hashes in the same UDP/SHM batch"]
```

### Lookup Directories and Reload Behavior (`LhfxAssetRegistry`)
Within the active root directory (`PacksDirectory` configured in *Settings*), `LhfxAssetRegistry` scans both loose `*.lhfx` files and `*.lhfxpack` ZIP archives recursively in strict precedence order:
1. **`{root}/overrides/`** (highest priority - user overrides).
2. **`{root}/packs/{gameId}/`** (recursive, loaded when `ActiveGameId != "*"`) plus any explicit **`ActivePackPath`** selected in *Settings* (when not set to `Auto`).
3. **`{root}/packs/_global/`** (recursive) and top-level **`{root}/packs/*.lhfxpack`** files.

Platform defaults in `v0.6.0`:
- **Meta Quest (`QuestAppPaths`):** default root is `/sdcard/LibreHaptics` (`/sdcard/LibreHaptics/overrides/`, `/sdcard/LibreHaptics/packs/{gameId}/`, `/sdcard/LibreHaptics/packs/_global/`). `LhfxAssetRegistry` also scans `QuestAppPaths.UserOverridesDirectory` (`{FilesDir}/user_overrides`) as the highest-priority override folder alongside `/sdcard/LibreHaptics/overrides/`.
- **Windows / Linux Desktop (`DesktopAppPaths`):** base app data directory is `%LOCALAPPDATA%\LibreHaptics` (Windows) or `${XDG_DATA_HOME:-~/.local/share}/LibreHaptics` (Linux), with `.../LibreHaptics/packs` for packs and `.../LibreHaptics/overrides` for user overrides. `LhfxAssetRegistry` recognizes a `packs`-terminated directory directly (`packs/_global/`, `packs/{gameId}/`, `packs/*.lhfxpack`) without double-nesting `packs/packs/`, and scans the sibling `overrides/` directory as well as `UserOverridesDirectory`.
- **No live `FileSystemWatcher` hot-reload:** Assets are loaded at startup, when switching the active game (`SetActiveGame` / `LoomBindService` / process watcher), or when clicking **SAVE & APPLY** in *Settings*.

---

## 2. Canonical Hash Algorithm: **FNV-1a 32-bit (ASCII Lowercase)**

The algorithm must be **identical in every language** (matching `LH_EffectHash.cs` in `LibreHaptics.Common`):
- `offset_basis = 2166136261u` (`0x811C9DC5`)
- `prime = 16777619u` (`0x01000193`)
- Encoding: **ASCII / UTF-8** bytes of the string, folding ASCII `'A'..'Z'` (`0x41..0x5A`) to `'a'..'z'` (`+32`).
- `null` or empty string `""` -> **`0u`** (skips asset lookup).

> **Important implementation notes (`LhfxAssetRegistry`):**
> - Always use **pure ASCII** for `metadata.id` and mod tags (internally `LhfxAssetRegistry.ComputeFnv1aHash` hashes `ToLowerInvariant()` chars cast to `(byte)`, so parity with `LH_EffectHash.ComputeFnv1a32` is guaranteed for ASCII strings).
> - `LhfxAssetRegistry` indexes each loaded `.lhfx` asset under **both `metadata.id` AND `metadata.name`**. Avoid setting `metadata.name` to a string that collides with another effect's `metadata.id`.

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

## 3. Deduplication of Multi-Packet Batches (`N × 64 B`) and Flag Interactions

When a single game event consists of multiple packets sent **inside one UDP datagram or one SHM ring-drain batch** (for example, an `M4A1` shot: dominant arm + shoulder + support hand):
- Give **all 3 packets the same `effect_hash`** (`fnv1a("M4A1")`).
- When `PacketBatchDispatcher` (shared by `UdpEventReceiver` and `ShmEventReceiver`) matches an `m4a1.lhfx` override (or mute) on the **first** packet, it automatically skips any remaining packets with the same hash **within that same batch**.
- As a result, a player's custom `m4a1.lhfx` fires **once**, not three times.

### How Incoming Packet Flags & Fields Interact With `.lhfx` Overrides
- **`StopByHash` (`0x0080`):** stops matching active and pending voices immediately without triggering `.lhfx` lookup or batch deduplication.
- **`ReplaceByHash` (`0x0040`):** when an `.lhfx` override matches, calls `StopByHash(effect_hash)` across **all zones** (active + pending) before spawning the `.lhfx` layers; every spawned layer inherits `packet.effect_hash`.
- **`Penetration` (`0x0004`, valid C.2 trajectory):** handled by `BallisticTrajectorySolver` **before** `.lhfx` lookup (and requires `effect_hash == 0`), so C.2 packets are never overridden by `.lhfx`.
- **Incoming parameters (static vs dynamic `.lhfx`):**
  - **Static `.lhfx` assets** (no `telemetry_bindings` and no string formulas) skip `TelemetryContext` completely (zero allocations) and use their own `energy`, `decay_ms`, `spread_radius`, `target_bus`, and `base_freq_hz` verbatim.
  - **Dynamic `.lhfx` templates** (declaring `telemetry_bindings` or `$var` string formulas) automatically receive live values from the incoming `LH_EventPacket` (`$energy`, `$sharpness`, `$decay_ms`, `$spread`, `$pos_x/y/z`, and more) so a single file scales, thresholds, and steers layers per hit.
  - `target_display_time_ns` (start delay) always carries over; when `mode == "tcs_point"` and `default_position == null`, both `entry_pos` and `zone_hint` carry over from the incoming packet (if a layer defines dynamic `pos_x/y/z` formulas, that layer uses its explicit `zone_hint` or recomputes `DetermineZoneHint()` from the dynamic position).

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

An `.lhfx` file is a UTF-8 **JSON** document. Accepted `lhfx_version` values: `"1.1"` (plus backward-compatible `"1.0"` and `"1.0-RC1"`).

### Critical Rule: `default_position: null` vs Multi-Zone Effects
- **Directional single-point effects (e.g. `DamageBullet`, `DamageMelee`):** set `"mode": "tcs_point"` and **`"default_position": null`** (or omit `default_position`). `LoomLiteEngine` then passes the incoming packet's live 3D `entry_pos` as `overridePosition`. **Important:** when `overridePosition` is active (and the layer has no dynamic `pos_x/y/z` formula), `LhfxAssetRegistry` overrides **both** position (`pos_x/y/z`) **and** `zone_hint` on every layer using the incoming packet's `zone_hint` (falling back to `DetermineZoneHint()` only when no packet `zone_hint` is supplied), ignoring static per-layer `zone_hint` values.
- **Fixed multi-zone effects (e.g. `M3Shotgun` kicking `ArmRight` + `Torso`):** always set a **non-null `"default_position"`** (and optional per-layer `parameters.pos_x / pos_y / pos_z`) so each layer's explicit `"zone_hint"` (`"ArmRight"`, `"Torso"`, etc.) is honored at runtime!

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
    "default_position": { "x": 0.48, "y": 0.58, "z": 0.92 },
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
        "frequency_hz": 90.0,
        "pos_x": 1.40,
        "pos_y": 0.35,
        "pos_z": 0.25,
        "spread_radius": 0.30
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

### Schema Fields, Valid Enums, and Runtime Ranges (`LhfxAsset.cs` & `LhfxAssetRegistry.cs`)
- **`metadata`:**
  - `id` *(required, ASCII)*, `name`, `author`, `version`, `priority` (`0..10`, default `8`), `tags` (informational only; EMS safety is enforced unconditionally by `SafetyGuard`).
  - `target_bus` (case-insensitive): `"CRITICAL_IMPACT"`, `"WEAPON_RECOIL"`, `"ENVIRONMENT"`, `"PLAYER_VITALS"`, `"UI_FEEDBACK"` (legacy alias `"UI_AND_BODY"`; unknown falls back to `Environment`).
- **`spatial`:**
  - `mode`: `"tcs_point"` (default), `"tcs_path"` (requires `>= 2` monotonically sorted `keyframes` in `LhfxSerializer.Validate`), `"tcs_trajectory"`, `"tcs_global"`.
  - `default_position`: `{ "x", "y", "z" }` or `null` (when `null` and no live `overridePosition` is supplied, falls back to `TcsVector3.ChestFront = (0.0, 0.4, 1.0)`).
  - `spread_radius`: `[0.01 .. 2.50]` m (default `0.08`).
  - `attenuation_curve`: `"gaussian"` (default), `"linear"`, `"inverse_square"` *(metadata field; currently unused at runtime by `LhfxAssetRegistry`)*.
- **`layers[]`** *(must contain at least 1 layer to pass `LhfxSerializer.Validate`; empty `layers: []` is a schema error)*:
  - `id` *(required)*, `enabled` (default `true`), `time_offset_ms` (`>= 0`, default `0`). Optional flags: `is_muted` (honored by `LhfxAssetRegistry` to mute a layer), `is_solo` and `track_id` (ignored at runtime).
  - `modality`: `"vibro"` (default), `"ems"`, `"thermal"`, `"pressure"` (`thermal`/`pressure` currently play as generic vibration without EMS flags).
  - `zone_hint`: `null` / `"Auto"`, `"Torso"`, `"Head"`, `"ArmLeft"`, `"ArmRight"`, `"HandLeft"`, `"HandRight"`, `"Feet"` (case-insensitive; runtime `TryParseZoneHint` strips `_`, `-`, and spaces, though PascalCase like `"ArmRight"` is recommended for consistency and validator compliance).
  - `device_filter`: optional JSON string array (`List<string>`, e.g. `["truegear"]` or `["bhaptics_x16"]`) used **only** to select the actuator topology when decoding `motor_frames` (`*x16*`/`*diy*` -> X16, `*owo*` -> OWO 10, `*truegear*` -> TrueGear 42 with back indices `100..119` auto-mapped to `20..39`, default -> X40 40); it does **not** gate playback on other vests.
  - `envelope`: `attack_ms` (`>= 0`, default `2.0`), `decay_ms` (`>= 1.0` at runtime, default `45.0`), `sustain_level` (`[0..1]`, default `0.0`), `release_ms` (`>= 0`, default `0.0`), `curve_type`: `"exponential_decay"` (default), `"linear"`, `"smoothstep"`, `"logarithmic"`.
  - `parameters`:
    - **Vibro:** `intensity` (default `0.75`), `sharpness` (default `0.6`), `base_freq_hz` / alias `frequency_hz` (default `120.0`), `freq_glide_hz` (default `0.0`, clamped `[-300.0 .. +300.0]` Hz by `LhfxAssetRegistry`), `wave_shape` (`"sine"`, `"triangle"`, `"square"`, `"noise"`, `"impulse"`), `active_braking` (`bool`, default `true`), `allow_ems` (`bool`, default `false` - when `false` on `vibro`, adds `LH_Flags.SuppressEms`), optional per-layer `pos_x`, `pos_y`, `pos_z`, `spread_radius` (`[0.01..2.50]`).
    - **EMS:** `intensity` (mapped to `maxCurrentMa = clamp(intensity * 40.0, 1.0, 80.0)` mA, then capped by `SafetyGuard`), `pulse_width_us` (default `180`, clamped `[20..500]` then `[10..450]` by `SafetyGuard`), `frequency_hz` / `base_freq_hz` (clamped `[1..150]` Hz).

### How to Intentionally Mute an Unwanted Effect
To silence a cue such as `Footstep`, create a schema-valid `.lhfx` file with `"id": "Footstep"` and at least one layer where `"enabled": false` (and optionally `"is_muted": true`). Because the asset matches `effect_hash` with 0 active layers, the engine produces silence instead of falling back to the mod's procedural packet. See [`examples/07-lhfx-override-pack/effects/footstep_muted.lhfx`](../examples/07-lhfx-override-pack/effects/footstep_muted.lhfx).

### Optional LHFX v1.1 Extensions and Current Runtime Caveats
- **`telemetry_bindings` & Dynamic Formulas (`FastFormulaCompiler`):** dictionary of expressions (or inline `"$varName"` strings on layer parameters) evaluated at runtime when overriding a `Parametric` packet with `effect_hash`. Supported functions: `Clamp`, `Lerp`, `SmoothStep`, `If`, `Abs`, `Sqrt`, `Sin`, `Cos`, `Pow`.
  - **Live packet variables injected by `LoomLiteEngine`:** `$energy`, `$sharpness`, `$attack_sharpness`, `$base_freq_hz`, `$freq_glide_hz`, `$decay_ms`, `$spread`, `$spread_radius`, `$pos_x`, `$pos_y`, `$pos_z`, `$zone_hint`, `$bus_id` (in addition to `TelemetryContext` defaults such as `player_hp`, `max_hp`, `last_damage`, `speed_m_s`, `vehicle_rpm`, `weapon_caliber_mm`, `ammo_in_mag`, `stamina_ratio`, `is_underwater`).
  - **Bindable layer parameters** (via inline formula strings or `telemetry_bindings` keys `layers.<layerId>.<param>` / global `<param>`): `intensity` (alias `energy`), `sharpness`, `base_freq_hz` (alias `frequency_hz`), `freq_glide_hz`, `pulse_width_us`, `spread_radius` (alias `spread`), `decay_ms`, `duration_scale`, and `pos_x` / `pos_y` / `pos_z` (dynamic position overrides, e.g. `"pos_z": "-$pos_z"` for an exit-echo layer).
  - **Conditional layer silencing:** any layer whose evaluated energy (`effectiveIntensity * intensityScale`) is `<= 0.001` or non-finite is skipped cleanly without emitting a voice or a `1 mA` EMS floor pulse.

```json
{
  "lhfx_version": "1.1",
  "metadata": { "id": "DamageBullet", "name": "Dynamic Bullet Hit", "target_bus": "CRITICAL_IMPACT" },
  "spatial": { "mode": "tcs_point", "default_position": null, "spread_radius": 0.45 },
  "telemetry_bindings": {
    "layers.vibro_core.intensity": "Clamp($energy * 0.9, 0.0, 1.0)",
    "layers.ems_shock.intensity": "Clamp(($energy - 0.5) * 2.0, 0.0, 1.0)"
  },
  "layers": [
    {
      "id": "vibro_core",
      "modality": "vibro",
      "envelope": { "attack_ms": 1.0, "decay_ms": 80.0, "sustain_level": 0.0, "release_ms": 10.0 },
      "parameters": {
        "intensity": 0.5,
        "sharpness": "$sharpness",
        "base_freq_hz": "80 + $sharpness * 100",
        "spread_radius": "Clamp($spread, 0.30, 1.50)",
        "decay_ms": "Clamp($decay_ms, 50, 220)"
      }
    },
    {
      "id": "ems_shock",
      "modality": "ems",
      "envelope": { "attack_ms": 1.0, "decay_ms": 60.0, "sustain_level": 0.0, "release_ms": 5.0 },
      "parameters": { "intensity": 0.0, "frequency_hz": 90.0, "pulse_width_us": 220.0 }
    }
  ]
}
```
- **`spatial.keyframes`:** animates 3D position and `spread_radius` over time (`time_ms`, `position`, `spread_radius`, `energy_multiplier`). In `LoomLiteEngine`, keyframes schedule discrete timed packets per keyframe.
- **`parameters.motor_frames`:** 2D per-motor frame sequences (`start_ms`, `duration_ms`, `motor_intensities`). Note:
  - `transition_mode` (`"step"` / `"linear"` / `"smoothstep"`) and `transition_ms` (`0..500`, default `60.0`) are optional sibling fields on **`layer.parameters`** (not on individual items inside `motor_frames`); `LhfxAssetRegistry` emits discrete cluster packets per frame.
  - Non-empty `motor_intensities` entries are clamped to `[0.05 .. 1.0]` on deserialization (`0.0` becomes `0.05`), so **omit inactive motors** instead of writing `0.0`. Always keep valid `envelope` and `spatial` fields as a fallback.

---

## 5. `.lhfxpack` Archive Structure

An `.lhfxpack` file is a standard **ZIP archive** with a renamed extension:

```text
standalone-MyGame.lhfxpack (ZIP)
├── manifest.json
├── icon.png                 # optional (256x256)
├── README.md                # optional
└── effects/
    ├── damage_bullet.lhfx
    ├── footstep_muted.lhfx
    └── shotgun_heavy.lhfx
```

Key `manifest.json` fields:
- `pack_id`: unique pack ID (e.g. `"mygame-enhanced-erm"`).
- `name`, `version` (SemVer), `author`, `description`.
- `target_game_id`: game ID matching `id` in `librehaptics-mod.json` (e.g. `"standalone-MyGame"`).
- `min_lh_version`: minimum LibreHaptics version (e.g. `"1.1.0"`).
- `github_repository`: optional `"Owner/Repo"` slug.
- `dependencies`: optional list of pack IDs.
- `created_at`: ISO-8601 UTC timestamp.
- `effect_count`: number of `.lhfx` files included in the pack.
- `supported_hardware`: e.g. `["truegear_vest", "bhaptics_x40", "bhaptics_x16", "bhaptics_tactosy_arms", "owo_skin", "vcm"]`.
- `checksum_sha256`: optional deterministic 64-hex SHA-256 over sorted `effects/*.lhfx` contents (`LhfxAssetRegistry` loads all `*.lhfx` entries inside the ZIP even if built manually with `zip -r`).

A complete example ready to package with `zip -r` is available in [`examples/07-lhfx-override-pack/`](../examples/07-lhfx-override-pack/README.md).

---

**Previous:** [<- 06. Designing Good Effects](06-designing-good-effects.md) | **Next:** [08. Game Integration Paths ->](08-game-integration-paths.md)
