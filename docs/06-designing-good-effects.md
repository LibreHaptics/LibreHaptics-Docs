# 06. Designing Good Haptic Effects

Sending a valid 64-byte packet is only half the job. The other half is making an AWP shot **actually feel different from a Glock**, and ensuring a bullet hit **punches cleanly through rain and heartbeat**. This chapter distills practical tuning lessons from testing on real vests and the current HAL implementation.

---

## 1. Understand Real Hardware Physics

The same `LH_EventPacket` drives hardware with very different physical characteristics:

| Technology / Hardware | Real-World Behavior | What This Means for Your Parameters |
|---|---|---|
| **TrueGear ME02 (40x ERM on torso)** | Eccentric rotating mass (*coin ERM*) motors. Spin-up takes **~30-40 ms**, they ignore `base_freq_hz` (`MaxTextureModulationHz = 0`), and each 20-byte BLE frame carries a **1-bit motor mask + hardware `start -> end` intensity ramp**. HAL assists with `MinErmHoldMs = 55 ms` (`35 ms` with `ActiveBraking`), `VibroGamma = 0.82`, cold-start kickstart (`+28%` for `sharpness >= 0.70`), and a **40% of `peakMax`** activation floor (`DefaultActivationFloorRatio = 0.40`). | 1. On the torso, use **`decay_ms >= 92 ms`** (`115 ms+` for bullet hits) so weapons and impacts feel full and distinct.<br>2. **Differentiate weapons using `spread_radius`**, not just `base_freq_hz`.<br>3. Set `ActiveBraking` on crisp taps/shots and high `attack_sharpness` (`>= 0.70`) to trigger cold-start ERM overdrive. |
| **bHaptics TactSuit X40 / X16 (Air) + Tactosy / Tactosy2 / Tactal** | 40 or 16 torso motors (plus 3/6 arm motors and 6 head motors) with an **independent 4-bit intensity `0..15` per motor**. HAL applies `MinErmHoldMs = 45 ms` (`28 ms` with `ActiveBraking`), `VibroGamma = 0.86`, cold-start kickstart, and **`WaveTextureModulator` (`14 Hz` ceiling)**. | Larger `spread_radius` values produce smooth rings of energy; `wave_shape` (`Triangle`, `Square`, `Noise`, `Impulse`) and `freq_glide_hz` actively modulate texture for voices `>= 80 ms`. |
| **EMS (TrueGear arm cuffs, future OWO)** | Electrical muscle contraction pulse with **zero spin-up latency (0 ms)**; very sharp and distinct. | Great for crisp physical shocks (`PreferEms`), **very unpleasant** for background noise, rain, water, or UI (always set `SuppressEms`!). |
| **LRA / VCM / DIY** | Linear / voice-coil actuators (`250 Hz` texture ceiling) and DIY UDP (`12 Hz` ceiling) responding accurately to Hz, `freq_glide_hz`, `wave_shape`, and `ActiveBraking`. | Always populate realistic `base_freq_hz` (`40-240 Hz`), `freq_glide_hz`, and `wave_shape` so capable hardware benefits automatically. |

> **Topology-aware minimum spread (`ComputeMinSpreadForTopology`):** `LoomLiteEngine` automatically clamps `effectiveSpread` up to a topology floor so point hits never fall into dead gaps between actuators (`0.42 m` on 4x5 vests like TrueGear/X40, `0.62 m` on 2x4 vests like X16/OWO, `0.28 m` on Tactal, `0.16 m` on Tactosy).

---

## 2. Choosing EMS Flags (`PreferEms` / `SuppressEms` / `SuppressVibro`)

Always set **exactly one** of `PreferEms` or `SuppressEms` on every `Parametric` packet:

### Use `LH_FLAG_PREFER_EMS` (sharp, short, physical impacts):
- Firearm recoil on hands / arms (`ArmLeft`, `ArmRight`).
- Bullet impacts (`DamageBullet`), blade/knife cuts, shield parries.
- Electric shock, lightning, laser, plasma, Force Lightning.
- Armor hit (*sharp impact*), but **not** armor shatter.
- Note slice in *Beat Saber* (arm).

### Use `LH_FLAG_SUPPRESS_EMS` (vibration only!):
- Explosions and shockwaves (`Explosion3D`, `DamageExplosion`).
- **Shoulder stock recoil on the torso** (on TrueGear the torso is ERM anyway, but on future full-torso EMS vests this prevents a double chest jolt on every full-auto round).
- Armor shatter (`KevlarBreak`), flashbang stun (`Flashbang`), player death (`PlayerDeath`).
- Falling (`DamageFall`), jump landing, footsteps.
- Environment: rain, wind, swimming, fire, lava, radiation, earthquakes.
- Player vitals: heartbeat (*lub-dub*), hunger, exhaustion, hypothermia.
- UI and light actions: reloads, ammo/item pickups, holstering, flashlight, swinging a knife in air, grenade throw, C4 beep.

### When to use `LH_FLAG_SUPPRESS_VIBRO` (`0x0200`)?
When you want **pure EMS stimulation only** on hybrid hardware without waking torso vibration motors (for example, a subtle forearm electrical tingle while charging a spell: `PreferEms | SuppressVibro`).

---

## 3. Differentiating Weapon Classes (Why `spread_radius` Matters)

Because TrueGear ERM motors cannot distinguish `80 Hz` from `180 Hz`, players feel the difference between a Glock and an AWP through **motor count (`spread_radius`)**, **duration (`decay_ms`)**, and **energy**:

```text
  Pistol (0.36-0.42 m)   SMG (0.58 m)         Rifle (0.82 m)        AWP / Shotgun (1.22 m)
  . . . .                . . # .              . # # #               # # # #  (+ wrap-around
  . . # .                . # # #              . # # #               # # # #   onto back!)
  . . . .                . . . .              . . # .               # # # #
  (1-2 motors)           (3-4 motors)         (6-8 motors)          (entire upper chest + back)
```

---

## 4. Multi-Layer Effects for Vest-Only Players

Most players own **only a vest** (no head strap and no foot trackers). If you send `DamageHeadshot` or `Flashbang` **exclusively** to `LH_ZONE_HEAD (Y = +1.35)`, a vest-only player may barely feel it.

**Proven pattern (from `standalone-CSVR`):** send an **`N × 64 B` batch sharing one `effect_hash`**:
- **2H weapon fire (`M4A1`, `AK47`, `AWP`):**
  1. Dominant arm (`ArmRight`, `PreferEms`, short crisp pulse).
  2. Shoulder on torso (`Torso`, `(+0.48, 0.58, 0.92)`, `SuppressEms`, `decay >= 92 ms`, wide `spread`).
  3. Support arm (`ArmLeft`, `PreferEms`, ~60-75% of dominant arm energy).
- **Headshot (`DamageHeadshot`):**
  1. Head (`Head`, `(0, 1.35, 0.6)`, `Headshot | PreferEms`).
  2. Upper chest / collarbone (`Torso`, `(0, 0.85, 0.85)`, `SuppressEms`, `spread = 0.65`, `decay = 135 ms`).
- **Flashbang (`Flashbang`):**
  1. Left and right temples (`Head`, `±0.45, 1.35, 0.4`, `Headshot | SuppressEms`).
  2. Upper-chest shockwave (`Torso`, `(0, 0.70, 0.70)`, `SuppressEms`, `spread = 0.95`, `decay = 240 ms`).

---

## 5. Continuous Effects (`ReplaceByHash` + `Sustained` + `StopByHash`)

For effects that last as long as an ongoing player action (bow draw, *Beat Saber* walls, *Blade & Sorcery* spells, chainsaw, standing in fire):

1. Send refresh frames roughly every **30-50 ms** (NOT every 120 Hz render frame!) with **`ReplaceByHash | Sustained`** and the **same `effect_hash`**:
   - `ReplaceByHash` replaces the active voice instead of stacking 20 additive copies into the soft-clipper.
   - `Sustained` arms the **`100 ms` `SafetyWatchdog`**: if the game hangs or the player dies suddenly, the engine automatically stops the effect after `100 ms`.
2. As soon as the action ends (bow release, exiting a wall, pause, death), send a canonical **`Control.StopByHash`** packet with the same hash.

---

## 6. Reference Table of 18 Parameter Recipes

Proven starting points from production LibreHaptics mods (tune as needed for your game's feel):

| Event | Bus (`bus_id`) | Zone (`zone_hint`) | `spread` (m) | `energy` | `sharpness` | `freq` (Hz) | `glide` (Hz) | `decay` (ms) | `wave` | Key Flags |
|---|---|---|---:|---:|---:|---:|---:|---:|---|---|
| **Pistol - arm** (Glock/USP) | `WeaponRecoil` | `ArmRight` | `0.25` | `0.62` | `0.88` | `155` | `-50` | `52` | `Sine` | `ActiveBraking \| PreferEms` |
| **Pistol - shoulder** (torso) | `WeaponRecoil` | `Torso` | `0.36` | `0.58` | `0.80` | `110` | `-35` | `95` | `Sine` | `SuppressEms` |
| **Suppressed pistol - arm** | `WeaponRecoil` | `ArmRight` | `0.22` | `0.40` | `0.72` | `210` | `-60` | `38` | `Sine` | `ActiveBraking \| PreferEms` |
| **SMG - shoulder** (MP5/P90) | `WeaponRecoil` | `Torso` | `0.58` | `0.78` | `0.86` | `135` | `-45` | `98` | `Sine` | `SuppressEms` |
| **Rifle - arm** (AK47/M4) | `WeaponRecoil` | `ArmRight` | `0.30` | `0.95` | `0.94` | `95` | `-42` | `72` | `Sine` | `ActiveBraking \| PreferEms` |
| **Rifle - shoulder** (AK47/M4) | `WeaponRecoil` | `Torso` | `0.82` | `0.95` | `0.90` | `85` | `-38` | `120` | `Sine` | `SuppressEms` |
| **Shotgun - shoulder** (M3) | `WeaponRecoil` | `Torso` | `1.08` | `1.06` | `0.94` | `58` | `-28` | `180` | `Sine` | `SuppressEms` |
| **Heavy sniper - shoulder** (AWP) | `WeaponRecoil` | `Torso` | `1.22` | `1.18` | `0.98` | `40` | `-18` | `240` | `Sine` | `BypassLimiter \| SuppressEms` |
| **Bullet hit** (`DamageBullet`) | `CriticalImpact` | `Torso` | `0.38` | `0.55-1.35` | `0.92` | `140` | `-55` | `115` | `Sine` | `ActiveBraking \| PreferEms` |
| **Armor shatter** (`KevlarBreak`) | `CriticalImpact` | `Torso` | `1.15` | `1.15` | `0.95` | `75` | `-40` | `190` | `Noise` | `SuppressEms` |
| **Headshot - head** | `CriticalImpact` | `Head` | `0.50` | `1.15` | `0.98` | `190` | `-80` | `110` | `Triangle` | `Headshot \| PreferEms` |
| **Close explosion** (`Explosion3D`) | `CriticalImpact` | `Torso` | `1.60` | `1.40` | `0.75` | `38` | `-22` | `320` | `Noise` | `SuppressEms` |
| **Sword / knife slash** | `WeaponRecoil` | `ArmRight` | `0.30` | `0.75` | `0.94` | `180` | `-70` | `65` | `Triangle` | `ActiveBraking \| PreferEms` |
| **Shield block / parry** | `WeaponRecoil` | `ArmLeft` | `0.40` | `0.88` | `0.96` | `125` | `-45` | `90` | `Square` | `ActiveBraking \| PreferEms` |
| **Heartbeat - Lub / Dub** | `PlayerVitals` | `Torso` | `0.34` | `0.48 / 0.34` | `0.32` | `48 / 58` | `-12` | `110 / 90` | `Sine` | `SuppressEms` |
| **Rain / wind (ambient)** | `Environment` | `Torso` | `0.50` | `0.15-0.25` | `0.15` | `90` | `0` | `140` | `Noise` | `SuppressEms \| ReplaceByHash` |
| **Reload / pickup** | `UiFeedback` | `Torso` | `0.40` | `0.42` | `0.65` | `160` | `+30` | `95` | `Sine` | `SuppressEms` |
| **Player death** (`PlayerDeath`) | `CriticalImpact` | `Torso` | `2.00` | `1.20` | `0.40` | `35` | `-20` | `480` | `Sine` | `BypassLimiter \| SuppressEms` |

---

## 7. Sidechain Ducking, Soft-Clipper, and `SafetyGuard`

### Sidechain Ducking and Soft-Clipping in `LoomMixer`
- When you send a packet on **`CriticalImpact (0)`** with post-bus-gain energy `> 0.30`, the mixer automatically ducks **`Environment (2)`** and **`PlayerVitals (3)`** down to **`-24 dB` (`×0.0631`)**:
  - **Hold:** `80 ms` of full attenuation.
  - **Release:** `150 ms` smooth recovery back to `1.0`.
  - Very quiet ambient voices (below `0.005` after ducking) are culled before H-VBAP to save Quest CPU cycles.
  - `WeaponRecoil (1)` and `UiFeedback (4)` are **not** ducked.
- **C1 Knee Soft-Clipper (`SoftClip`):** output gains stay completely linear (`1:1`) up to **`0.80`**, then smoothly saturate into `[0.80 .. 1.0)` via `0.80 + 0.20 * tanh((v - 0.80) / 0.20)`.

### Hard `SafetyGuard` Limits (Zero-Trust, Non-Bypassable from Mods)
Software limits inspired by medical standard **IEC 60601-2-10** (values from `SafetyGuard.cs`):
- Maximum single-pulse EMS charge: **`Q <= 25.0 µC`**.
- Maximum EMS current: **`80.0 mA`** (further scaled by the user's `UserMaxCurrentMa` ceiling, default `50.0 mA`).
- EMS pulse width: **`10 .. 450 µs`**; EMS frequency: **`1 .. 150 Hz`**.
- **Anti-Tetanus:** after **`2500 ms`** of continuous EMS stimulation, the engine enforces **`1000 ms` of complete EMS relaxation** (the timer resets after a **`200 ms`** pause). For rapid automatic fire, avoid keeping EMS continuously locked on without pauses.
- **Watchdog:** **`100 ms`** timeout for voices flagged with `Sustained` or `PcmStream`.
- **Kill-Switch:** the `STOP` toggle in LibreHaptics Player immediately zeroes EMS first, then vibration.

---

**Previous:** [<- 05. IPC Transport, Linux/Proton, and Meta Quest](05-ipc-transport-and-android-quest.md) | **Next:** [07. `.lhfx` Effects and Overrides (`effect_hash`) ->](07-lhfx-effects-and-overrides.md)
