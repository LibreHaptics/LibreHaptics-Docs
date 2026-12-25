# 04. TCS Coordinates and 3D Projection

**TCS** (*Torso Coordinate System*) is a normalized coordinate space anchored at the center of the player's torso (solar plexus = `(0, 0, 0)`). Regardless of whether a game uses centimeters, Quake units, Minecraft blocks, or meters, and regardless of the engine's handedness or up-axis, your mod converts event positions into **one unified TCS language**.

---

## 1. TCS Axis Orientation

TCS is a **left-handed `Y-up`** coordinate system (matching local `Transform` space in Unity), viewed **from the player's perspective**:

```text
          FRONT VIEW (facing the player)                 TOP VIEW (looking down)
                  +Y (Head: +1.35)                            +Z (Front / Chest)
                     │                                                ▲
              ┌──────┴──────┐                                         │
              │    HEAD     │                                    ┌────┴────┐
              └──────┬──────┘                             -X     │  CHEST  │     +X
   -X (Left)   ┌─────┴─────┐   +X (Right)              (Left) ◄──┤ (0,0,0) ├──► (Right)
◄──────────────┤  (0,0,0)  ├──────────────►                      │   BACK  │
 Arm:  -1.40   │   TORSO   │   Arm:  +1.40                       └────┬────┘
 Hand: -1.80   │ [-1 .. 1] │   Hand: +1.80                            │
               └─────┬─────┘                                          ▼
                     │                                         -Z (Back / Spine)
                  -Y (Feet: -1.25..-1.70)
```

- **`X`:** `-1.0` = left torso flank, `0.0` = center, `+1.0` = right torso flank. Peripheral extrapolation: arms `±1.40`, hands `±1.80`.
- **`Y`:** `-1.0` = waist / lower vest edge, `0.0` = mid torso, `+1.0` = collarbone / upper vest edge. Peripheral extrapolation: head `+1.35` (Tactal), feet `< -1.0` (`-1.58` to `-1.70` on Tactosy Feet).
- **`Z`:** **`+1.0` = front (chest)**, `0.0` = body centerline / side flank, **`-1.0` = back (spine)**.

---

## 2. Canonical Reference Points

The table below combines engine constants (`TcsCoordinateSystem.cs`, `TcsVector3.cs`, `HardwareTopologyPresets.cs`) with proven production mod conventions:

| Anatomical Point | Recommended `(X, Y, Z)` | `zone_hint` | Source / Engine Constant & Typical Use |
|---|---|---|---|
| Center chest (front) | `(0.00, 0.20, 1.00)` | `Torso (0)` | Sternum hit / fallback (`TcsVector3.ChestFront` is `(0.0, 0.4, 1.0)`) |
| Upper chest / collarbone | `(0.00, 0.80, 0.90)` | `Torso (0)` | Mod convention: vest torso layer for *Headshot* / *Flashbang* |
| Heart (upper-left chest) | `(-0.30, 0.65, 0.95)` | `Torso (0)` | Mod convention: *Lub-dub* heartbeat on upper rows `R0+R1` (`SemanticAnalyzer` uses `(-0.30, 0.25, 1.0)`) |
| Right shoulder pocket | `(+0.48, 0.58, 0.92)` | `Torso (0)` | Mod convention: rifle stock recoil (right-handed) |
| Left shoulder pocket | `(-0.48, 0.58, 0.92)` | `Torso (0)` | Mod convention: rifle stock recoil (left-handed) |
| Center back | `(0.00, 0.40, -1.00)` | `Torso (0)` | `TcsVector3.SpineBack` (`(0.0, 0.4, -1.0)`): backstab / hit from behind |
| Body center (omnidirectional) | `(0.00, 0.00, 0.00)` | `Torso (0)` | `TcsVector3.SolarPlexus`: `PlayerDeath`, earthquake, fall impact |
| Head / forehead | `(0.00, 1.40, 0.60)` | `Head (1)` | `TcsVector3.Forehead` (`(0.0, 1.4, 0.6)`); `Tactal` actuators sit at `Y = 1.35, Z = 1.0` |
| Left arm (EMS L / Tactosy L) | `(-1.40, 0.35, 0.25)` | `ArmLeft (2)` | `HardwareTopologyPresets`: left-hand recoil / slash / shield block |
| Right arm (EMS R / Tactosy R) | `(+1.40, 0.35, 0.25)` | `ArmRight (3)` | `HardwareTopologyPresets`: right-hand recoil / slash / parry |
| Left hand / controller L | `(-1.80, 0.20, 0.50)` | `HandLeft (4)` | Mod convention (`Tactosy Hands` palm sits at `(-1.80, 0.10, 0.30)`) |
| Right hand / controller R | `(+1.80, 0.20, 0.50)` | `HandRight (5)` | Mod convention (`Tactosy Hands` palm sits at `(+1.80, 0.10, 0.30)`) |
| Feet / floor | `(0.00, -1.25, 0.00)` | `Feet (6)` | Footsteps, jump landing (`Tactosy Feet` actuators sit at `Y = -1.58..-1.70`) |

Default reference torso dimensions (for exact point-contact hits in meters):
- `halfTorsoWidth = 0.25 m` (chest width `50 cm`)
- `halfTorsoHeight = 0.30 m` (torso height `60 cm`)
- `halfTorsoDepth = 0.15 m` (torso depth `30 cm`)

---

## 3. Most Important Rule: Pure Torso Cylinder Projection

For directional damage (gunfire from 20 m away, grenade blast, arrows, enemy strikes), **project the horizontal direction onto the unit circle (cylinder)**:

```text
lenXZ = sqrt(localRight² + localFwd²)
if (lenXZ > 1e-4):
    ux = localRight / lenXZ    // [-1.0 .. +1.0], ux² + uz² = 1
    uz = localFwd   / lenXZ    // [-1.0 .. +1.0]
else:
    ux = 0.0; uz = 1.0         // fallback: hit straight from front (or 0,0 for Z=0)

y = clamp(localUp / halfTorsoHeight, -0.85, +0.85)
```

### What NOT to Do Inside Your Mod

- **Do NOT flatten `Z` to `±1.0`** (e.g. `z = (uz >= 0) ? 1.0 : -1.0`). Doing so destroys the difference between a 10° frontal shot and an 85° side hit!
- **Do NOT duplicate side hits into 2 packets** (one front, one back).

**Why?** Because `LoomLiteEngine` performs consistent spatial projection and zone fallback onto physical hardware topologies automatically:
1. **Side flanks** (`zone == Torso && |x| > 0.70 && |z| < 0.45`): automatically spans energy across the outer front (`+1.0`) and back (`-1.0`) columns using `wFront = clamp(0.5 + z, 0.20, 0.80)`.
2. **Central / omnidirectional effects** (`!isLateralFlank && |z| < 0.25 && zone ∈ {Torso, Head, Feet}`, e.g. `PlayerDeath`, `ScreenShake`, fall): symmetrically projects onto both front and back (clamping `X ∈ [-0.75, 0.75]`, `Y ∈ [-0.80, 0.80]`, normalizing peak to `0.90`, `wFront = clamp(0.5 + z * 1.5, 0.25, 0.75)`). Does **not** trigger for `Arm`/`Hand` packets.
3. **Mid-cylinder hits** (`!isLateralFlank && !isCenterOmni && !isWideTorsoShockwave && zone == Torso && 0.25 <= |z| < 0.90`): snaps `Z` directly onto the corresponding flat vest plane (`Sign(z) * 1.0`).
4. **Wide shockwaves** (`!isLateralFlank && !isCenterOmni && zone == Torso && spread_radius >= 1.0`): delivers full power on the source side (clamping `X, Y ∈ [-0.85, 0.85]`) and wraps energy onto the opposite side (`wrapWeight = clamp(0.42 + (effectiveSpread - 1.0) * 0.40, 0.42, 0.65)`).
5. **Torso bounds guard:** interior torso hits (`|X| <= 0.85 && |Y| <= 0.85`) with weak H-VBAP peak (`0.15 <= peak < 0.55`) are smoothly boosted to `0.55` while preserving L/R symmetry; out-of-bounds torso coordinates are not artificially boosted.
6. **Dedicated accessory isolation:** head-only topologies (`Tactal`) silence packets where `zone_hint != Head`, and arm-only topologies (`Tactosy`) isolate packets targeting that arm.
7. **Peripheral vest fallback:** on vest-only hardware without sleeves/head/foot accessories, `Arm`/`Hand`/`Head`/`Feet` packets gracefully spill onto the nearest torso actuators (with `WeaponRecoil` arm cues clamped to upper-chest `Y ∈ [0.40, 0.85]`).

> If a player later wears a vest with dedicated **side rib actuators**, a pure vector `(ux = 1.0, y = 0.2, uz = 0.0)` fires those side actuators directly without requiring any update to your mod.

---

## 4. Torso vs Head Orientation in VR (The `pitch` Pitfall!)

In VR games you often only know the headset (HMD) transform rather than a physical chest tracker.

- **Mistake:** Rotating the hit delta by the full HMD quaternion (`pitch` + `yaw` + `roll`). When the player looks down at the floor or at ammo pouches and gets shot in the back, the full quaternion turns "back" into "head/top".
- **Correct:** Extract **horizontal `yaw` only** (flatten the HMD `forward` vector onto the horizontal plane and normalize). If the game provides a body/chest transform (such as *Blade & Sorcery*), prefer `bodyTransform` over the HMD.

---

## 5. Universal Vector Formula (Works in EVERY Engine)

Instead of guessing `sin`/`cos` signs for Euler angles, compute three horizontal unit basis vectors for the player in world space:
- `fwd`: direction the chest faces (horizontal, unit length),
- `right`: to the player's right (horizontal, unit length),
- `up`: world up (unit length).

Then, given `delta = hitWorld - playerChestWorld`:

```text
localRight = dot(delta, right)
localUp    = dot(delta, up)
localFwd   = dot(delta, fwd)
```

This formula works identically in Unity, Unreal, Godot, OpenGL, GoldSrc, Source, Quake, idTech 4, and Minecraft, as long as `right` truly points toward the player's **right** hand.

---

## 6. Ready-to-Use Conversions for 4 Engine Families

### 6.1. Unity (C#, left-handed, `Y-up`, `+Z` forward, meters)

```csharp
static (float x, float y, float z) ProjectUnityToTcs(
    Vector3 hitWorld, Vector3 chestWorld, Vector3 hmdForwardWorld, float torsoHalfHeight = 0.30f)
{
    Vector3 fwd = new Vector3(hmdForwardWorld.x, 0f, hmdForwardWorld.z);
    if (fwd.sqrMagnitude < 1e-6f) fwd = Vector3.forward;
    fwd.Normalize();
    Vector3 right = new Vector3(fwd.z, 0f, -fwd.x); // Vector3.Cross(Vector3.up, fwd) in Unity LH

    Vector3 d = hitWorld - chestWorld;
    float localRight = Vector3.Dot(d, right);
    float localFwd   = Vector3.Dot(d, fwd);
    float len = Mathf.Sqrt(localRight * localRight + localFwd * localFwd);

    float ux = len > 1e-4f ? localRight / len : 0f;
    float uz = len > 1e-4f ? localFwd   / len : 1f;
    float ty = Mathf.Clamp(d.y / torsoHalfHeight, -0.85f, 0.85f);
    return (ux, ty, uz);
}
```

### 6.2. Unreal Engine (C++ / Lua UEVR, left-handed, `Z-up`, `+X` forward, `+Y` right, **centimeters!**)

```cpp
// yaw_deg from FRotator.Yaw (0 deg = +X forward, +90 deg = +Y right)
void ProjectUnrealToTcs(float dx_cm, float dy_cm, float dz_cm, float yaw_deg,
                        float* out_x, float* out_y, float* out_z) {
    float rad = yaw_deg * 0.0174532925f;
    float cy = cosf(rad), sy = sinf(rad);
    // fwd = (cy, sy, 0), right = (-sy, cy, 0)
    float local_fwd   =  dx_cm * cy + dy_cm * sy;
    float local_right = -dx_cm * sy + dy_cm * cy;
    float len = sqrtf(local_fwd * local_fwd + local_right * local_right);
    *out_x = (len > 1e-3f) ? (local_right / len) : 0.0f;
    *out_z = (len > 1e-3f) ? (local_fwd   / len) : 1.0f;
    float ty = (dz_cm * 0.01f) / 0.30f; // cm -> m / halfTorsoHeight
    *out_y = (ty < -0.85f) ? -0.85f : (ty > 0.85f ? 0.85f : ty);
}
```

### 6.3. GoldSrc / Source / Quake / idTech 4 (C/C++, right-handed, `Z-up`, `+X` forward, `+Y` left)

*(Used in `standalone-CSVR`, `standalone-Lambda1VR`, `standalone-Doom3Quest`, `standalone-JKXR`, and `pc-HL2VR`.)*

```c
// yaw_deg: 0 deg = +X forward, +90 deg = +Y left (CCW)
// half_torso_units: e.g. 18.0 in GoldSrc/CS 1.6 (~0.45 m)
void project_goldsrc_to_tcs(float dx, float dy, float dz, float yaw_deg,
                            float half_torso_units,
                            float *out_x, float *out_y, float *out_z) {
    float rad = yaw_deg * 0.0174532925f;
    float cy = cosf(rad), sy = sinf(rad);
    // fwd = (cy, sy, 0), right = (sy, -cy, 0) because +Y is left!
    float local_fwd   = dx * cy + dy * sy;
    float local_right = dx * sy - dy * cy;
    float len = sqrtf(local_fwd * local_fwd + local_right * local_right);
    *out_x = (len > 1e-4f) ? (local_right / len) : 0.0f;
    *out_z = (len > 1e-4f) ? (local_fwd   / len) : 1.0f;
    float ty = dz / half_torso_units;
    *out_y = (ty < -0.85f) ? -0.85f : (ty > 0.85f ? 0.85f : ty);
}
```

### 6.4. Minecraft (Java, right-handed, `Y-up`, `yaw = 0°` -> `+Z` South, `yaw = +90°` -> `-X` West)

*(Used in `mod-Minecraft` / QuestCraft / Vivecraft.)*

```java
// 1 block = 1 meter; Minecraft player half-torso height ~= 0.35 m
static float[] projectMinecraftToTcs(double dx, double dy, double dz, float yawDeg) {
    double rad = Math.toRadians(yawDeg);
    double sin = Math.sin(rad), cos = Math.cos(rad);
    // fwd = (-sin, 0, cos), right = fwd x up = (-cos, 0, -sin)
    double localFwd   = -dx * sin + dz * cos;
    double localRight = -dx * cos - dz * sin;
    double len = Math.hypot(localFwd, localRight);
    float ux = (len > 1e-4) ? (float) (localRight / len) : 0.0f;
    float uz = (len > 1e-4) ? (float) (localFwd   / len) : 1.0f;
    float ty = (float) Math.max(-0.85, Math.min(0.85, dy / 0.35));
    return new float[]{ ux, ty, uz };
}
```

### 6.5. How to Verify Signs Instantly in a Unit Test

**Always** write 4 simple assertions for your projection function (at both `yaw = 0°` and `yaw = 90°`):
1. Source **in front of player** -> `x ~= 0`, `z ~= +1.0`.
2. Source **behind player** -> `x ~= 0`, `z ~= -1.0`.
3. Source **to the right** -> `x ~= +1.0`, `z ~= 0`.
4. Source **to the left** -> `x ~= -1.0`, `z ~= 0`.

This eliminates 90% of headset debugging over swapped left/right directions.

---

## 7. Determining `zone_hint` for Exact Point-Contact Hits

When you have an exact contact point on the body (such as a sword strike on an arm in *Blade & Sorcery*), scale `localDelta / (0.25, halfH, 0.15)` (note that `TcsCoordinateSystem.CalculateTCS` pre-clamps `Z` to `[-1.0 .. 1.0]` for all zones before classification) and apply these exact threshold rules (from `TcsVector3.DetermineZoneHint()`):

1. `Y > 1.0` -> `Head (1)`
2. `Y < -1.0` -> `Feet (6)`
3. `X >= 1.8` -> `HandRight (5)`
4. `X > 1.0` -> `ArmRight (3)`
5. `X <= -1.8` -> `HandLeft (4)`
6. `X < -1.0` -> `ArmLeft (2)`
7. otherwise -> `Torso (0)` *(clamp `X` and `Y` to `[-1.0 .. 1.0]`)*

---

**Previous:** [<- 03. Binary Protocol ABI v1.1+](03-binary-protocol-abi-v1-1.md) | **Next:** [05. IPC Transport, Linux/Proton, and Meta Quest ->](05-ipc-transport-and-android-quest.md)
