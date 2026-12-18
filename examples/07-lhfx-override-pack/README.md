# Example 07: `.lhfxpack` Override Pack (LHFX v1.1)

Demonstrates how to package custom `.lhfx` assets that automatically override (or intentionally mute) procedural events sent by any LibreHaptics mod via matching `effect_hash` (`metadata.id`, FNV-1a lowercase).

## Contents
- `manifest.json`: pack metadata matching `LhfxManifest.cs` (`target_game_id`, `min_lh_version`).
- `effects/shotgun_heavy.lhfx`: multi-layer override for `M3Shotgun` (crisp `ems` kick on the right arm followed 12 ms later by deep `vibro` bass on the torso). Uses `"default_position": null` in `"tcs_point"` mode to inherit live coordinates from the game packet.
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
  examples/07-lhfx-override-pack/effects/shotgun_heavy.lhfx \
  examples/07-lhfx-override-pack/effects/footstep_muted.lhfx
```
