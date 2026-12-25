# Example 07: `.lhfxpack` Override Pack (LHFX v1.1)

Demonstrates how to package custom `.lhfx` assets that automatically override (or intentionally mute) procedural events sent by any LibreHaptics mod via matching `effect_hash` (`metadata.id`, FNV-1a lowercase).

## Contents
- `manifest.json`: pack metadata (`target_game_id`, `min_lh_version`, `effect_count`, and deterministic `checksum_sha256` over sorted `effects/*.lhfx` contents).
- `effects/shotgun_heavy.lhfx`: multi-zone override for `M3Shotgun` (crisp `ems` kick on `ArmRight` via per-layer `pos_x/y/z` followed 12 ms later by deep `vibro` bass on `Torso`). Sets a non-null `default_position` so `LhfxAssetRegistry` honors per-layer `zone_hint` and coordinates.
- `effects/damage_bullet.lhfx`: directional single-point override for `DamageBullet`. Uses `"default_position": null` in `"tcs_point"` mode so the engine inherits live entry coordinates and zone directly from the game's UDP/SHM packet.
- `effects/footstep_muted.lhfx`: example of an **intentional mute override** for `Footstep` (`"enabled": false`, `"is_muted": true`).

## Building the `.lhfxpack` Archive

```bash
cd examples/07-lhfx-override-pack
zip -r /tmp/standalone-MyGame.lhfxpack manifest.json effects/
```

## Validation

```bash
python3 tools/lh_validate_manifest.py \
  examples/07-lhfx-override-pack/manifest.json \
  examples/07-lhfx-override-pack/effects/*.lhfx
```
