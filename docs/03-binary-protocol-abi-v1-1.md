# 03. Binary Protocol ABI v1.1+ (`LH_EventPacket`)

All communication between a game mod and the **Loom** engine is built around a **single, fixed-size 64-byte binary structure** (`LH_EventPacket`).

- **Size:** exactly **64 bytes** (`0x00 .. 0x3F`, one L1 CPU cache line on x86-64 and ARM64).
- **Byte order:** **Little-Endian** (native on x86, x64, and Android ARM64; in Java, always set `ByteOrder.LITTLE_ENDIAN`!).
- **Packing / alignment:** `#pragma pack(push, 8)` / `[StructLayout(LayoutKind.Explicit, Size = 64, Pack = 8)]`.
- **Compatibility:** strictly **append-only**. Reserved bytes and bits must always be zeroed (`0`). The 64-byte size never changes within the ABI v1.x family.

> **Sources of truth in code:** `src/LibreHaptics.Common/ABI/LH_EventPacket.cs`, `LH_Enums.cs`, `LH_EffectHash.cs`, `src/LibreHaptics.Ingress.Lite/PacketBatchDispatcher.cs`, `UdpEventReceiver.cs`, and `ShmEventReceiver.cs` in the `LibreHaptics` repository.

---

## Visual 64-Byte Map

```text
Offset  0x00      0x01      0x02      0x03      0x04      0x05      0x06      0x07
      ┌───────────────────────────────────────────────────────────────────────────────┐
0x00  │                       target_display_time_ns (uint64)                         │
      ├─────────────────────────────────────────┬─────────┬─────────┬─────────┬───────┤
0x08  │          sequence_id (uint32)           │ bus_id  │ payload │ zone    │ rsv=0 │
      ├─────────────────────┬───────────────────┼─────────┴─────────┴─────────┴───────┤
0x10  │   flags (uint16)    │  rsv_flags (u16)  │         entry_pos_x (float)         │
      ├─────────────────────┴───────────────────┼─────────────────────────────────────┤
0x18  │          entry_pos_y (float)            │         entry_pos_z (float)         │
      ├─────────────────────────────────────────┼─────────────────────────────────────┤
0x20  │         spread_radius (float)           │   [0x24..0x3F] 28 B UNION (below)   │
      ├─────────────────────────────────────────┴─────────────────────────────────────┤
0x28  │                                                                               │
0x30  │                         Haptic Payload Union (28 bytes)                       │
0x38  │                                                   ┌───────────────────────────┤
      │                                                   │ [0x3C] effect_hash (u32)* │
      └───────────────────────────────────────────────────┴───────────────────────────┘
      * effect_hash at 0x3C applies to Parametric (C.1) and Control.StopByHash (C.4).
```

---

## 1. Common Header (`0x00 .. 0x23`, 36 bytes)

| Offset | Size | C / C# Type | Field | Range / Description |
|---|---|---|---|---|
| `0x00` | 8 B | `uint64_t` / `ulong` | `target_display_time_ns` | Monotonic nanosecond target time (`0` = play immediately, recommended for UDP). Future timestamps up to `500 ms` ahead are scheduled automatically by `LoomLiteEngine`; when heterogeneous bridges are connected, up to `maxRiseMs - minRiseMs` (capped at `35 ms`) of that headroom is used as automatic Pre-Roll lead time for slower actuators. Past or `> 500 ms` values play immediately. |
| `0x08` | 4 B | `uint32_t` / `uint` | `sequence_id` | Monotonic packet counter incremented by the mod (`1, 2, 3...`). Useful for debugging and detecting packet loss/order. |
| `0x0C` | 1 B | `uint8_t` / `LH_BusID` | `bus_id` | Mixer bus (`0..4`). See `LH_BusID` table. |
| `0x0D` | 1 B | `uint8_t` / `LH_PayloadType` | `payload_type` | Payload union discriminator (`0..3`). See `LH_PayloadType` table. |
| `0x0E` | 1 B | `uint8_t` / `LH_ZoneHint` | `zone_hint` | Anatomical zone hint (`0..6`). See `LH_ZoneHint` table. |
| `0x0F` | 1 B | `uint8_t` / `byte` | `reserved_byte` | Always `0`. |
| `0x10` | 2 B | `uint16_t` / `LH_Flags` | `flags` | Bitmask of modifiers (bits `0..9`). See `LH_Flags` table. |
| `0x12` | 2 B | `uint16_t` / `ushort` | `reserved_flags` | Always `0`. |
| `0x14` | 4 B | `float` | `entry_pos_x` | **X** coordinate in TCS (`-` left, `+` right). Engine `SanitizePacket` clamps `entry_pos` to `[-4.0 .. +4.0]` (non-finite fallback: `0.0`). |
| `0x18` | 4 B | `float` | `entry_pos_y` | **Y** coordinate in TCS (`-` waist/feet, `+` collar/head). Clamped to `[-4.0 .. +4.0]` (non-finite fallback: `0.0`). |
| `0x1C` | 4 B | `float` | `entry_pos_z` | **Z** coordinate in TCS (`-` back, `+` chest). Clamped to `[-4.0 .. +4.0]` (non-finite fallback: `+1.0`). |
| `0x20` | 4 B | `float` | `spread_radius` | Spatial wave spread radius in meters **`[0.01 .. 2.50]`** (non-finite fallback: `0.35`). Values `>= 1.0` automatically wrap energy onto the opposite side of the vest. |

> **Important:** Always **zero the entire 64-byte structure** (`memset(&pkt, 0, 64)`) before setting fields so uninitialized stack bytes never leak into `reserved_*` or unused union fields.

---

## 2. Haptic Payload Union (`0x24 .. 0x3F`, 28 bytes)

Interpretation of bytes `36..63` depends on `payload_type` (and the `Penetration` flag).

### Variant C.1: `Parametric` (`payload_type = 0`, used in 99% of mods)

| Offset | Size | Type | Field | Range / Description |
|---|---|---|---|---|
| `0x24` | 4 B | `float` | `energy` | Normalized stimulus energy `[0.0 .. 2.0]` (engine accepts up to `10.0`). Values above the `0.80` linear knee smoothly saturate toward `1.0` via `LoomMixer`'s C1 `tanh` soft-clipper. |
| `0x28` | 4 B | `float` | `attack_sharpness` | Transient sharpness `[0.0 .. 1.0]`. Shapes attack time (`0.5 ms` at `1.0` up to `70 ms` at `0.0`, capped at `35%` of decay), drives cold-start ERM kickstart (`>= 0.70` gives up to `+28%` initial boost), and maps derived EMS pulse width linearly to `80 .. 240 µs` (`80 + sharpness * 160`). |
| `0x2C` | 4 B | `float` | `base_freq_hz` | Base wave frequency. Recommended / SDK / `WaveTextureModulator` range: `[5.0 .. 500.0]` Hz (engine `SanitizePacket` accepts `[0.0 .. 1000.0]` Hz; derived EMS clamps to `[5.0 .. 150.0]` Hz, `SafetyGuard` `[1.0 .. 150.0]` Hz). Modulated on bHaptics (`14 Hz` ceiling) and DIY (`12 Hz`); TrueGear ERM ignores frequency. |
| `0x30` | 4 B | `float` | `freq_glide_hz` | Frequency glide over duration (`chirp`, e.g. `-40.0` = descending bass kick). SDK / `WaveTextureModulator` range: `[-450.0 .. +450.0]` Hz (engine accepts `[-1000.0 .. +1000.0]` Hz; `.lhfx` layers clamp to `[-300.0 .. +300.0]` Hz). |
| `0x34` | 4 B | `float` | `decay_ms` | Impulse decay duration in milliseconds (`[1.0 .. 10000.0]`; values `< 1.0` or non-finite fall back to `60.0 ms`; total voice duration floor is `5.0 ms`). **For torso ERM vests, `>= 92 ms` is strongly recommended for weapons and impacts.** |
| `0x38` | 1 B | `uint8_t` | `wave_shape` | Base waveform (`0..4`, see `LH_WaveShape` table). On capable vibration bridges (`bHaptics` `14 Hz`, `DIY` `12 Hz`, `LRA/VCM` `250 Hz`), `Impulse (4)` modulates at **all durations**, while `Triangle`/`Square`/`Noise` modulate for voices `>= 80 ms` (with a `10 ms` post-attack ramp-in). `IsEms` channels are never texture-modulated. |
| `0x39` | 3 B | `uint8_t[3]` | `reserved` | Always `0, 0, 0`. |
| `0x3C` | 4 B | `uint32_t` | `effect_hash` | Optional 32-bit **FNV-1a** hash (ASCII lowercase) of the effect name for `.lhfx` overrides. **`0` = skip asset lookup.** |

### Variant C.2: `Trajectory` (`payload_type = 0` and `flags & LH_FLAG_PENETRATION`)

Live in `LoomLiteEngine` via `BallisticTrajectorySolver`. Executes **before** `LhfxAssetRegistry` lookup and `SanitizePacket`, stripping `LH_Flags.Penetration` from the two synthesized child voices (valid C.2 packets require `effect_hash == 0` and therefore cannot be overridden by `.lhfx` packs). Automatically expands a penetrating projectile into **two timed parametric waves**:
- **Entry wave (`0 ms` delay):** tight sharp `Impulse` (`65 ms`, `175 Hz`, `sharpness = 0.95`, `entryEnergy = clamp(max(exitEnergy, exitEnergy * (1 + 0.35 * (1 - depth))), 0.25, 1.80)`).
- **Through-body exit wave (`penetration_depth >= 0.45`):** intersects the ray against the canonical torso box (`[-0.85..0.85, -0.85..0.85, -1.0..1.0]`), delayed `20 + 35 * depth` ms (`Noise`, `85 Hz`, `-35 Hz` glide, `decay = clamp(90 + scaledExitEnergy * 35, 90, 140) ms`, depth gain scales linearly `0.55..1.0` across `[0.45..0.70]`).
- **Shallow arrest wave (`penetration_depth < 0.45`):** same-side attenuated wave after `18 ms` (`Noise`, `95 Hz`, `-25 Hz` glide, `decay = 80 ms`, `energy = clamp(exitEnergy * 0.45, 0.05, 2.0)`).

| Offset | Size | Type | Field | Description |
|---|---|---|---|---|
| `0x24` | 12 B | `float[3]` | `exit_dir` (`x, y, z`) | Normalized exit direction vector in TCS (validator requires vector length in `[0.05 .. 1.50]`). |
| `0x30` | 4 B | `float` | `penetration_depth` | Penetration depth `(0.0 .. 1.0]` (`>= 0.45` = exit wave on opposite side, `>= 0.70` = full exit energy; validator accepts `(0.0 .. 2.5]`). |
| `0x34` | 4 B | `float` | `exit_energy` | Exit wave energy on the opposite side of the body `(0.0 .. 2.0]` (validator accepts `(0.0 .. 2.5]`). |
| `0x38` | 8 B | `uint8_t[8]` | `reserved` | **Must be `0`** (`wave_shape == 0`, `reserved == 0`, `effect_hash == 0`); otherwise the packet safely falls back to C.1 `Parametric` synthesis. |

### Variant C.3: `PcmStream` (`payload_type = 1`, Reserved for Future Core VCM)

References a slice of direct sub-audio PCM samples inside the 128 KB SHM ring buffer (`0x10000 .. 0x1FEFF`). **Safely ignored by `LoomLiteEngine` on both Meta Quest (`Player Lite`) and Desktop (`Player PC v0.6.0`).**

| Offset | Size | Type | Field | Description |
|---|---|---|---|---|
| `0x24` | 4 B | `uint32_t` | `pcm_offset` | Byte offset inside the PCM buffer (`0 .. 65279`). |
| `0x28` | 4 B | `uint32_t` | `sample_count` | Number of samples. |
| `0x2C` | 2 B | `uint16_t` | `sample_rate` | Sample rate in Hz (e.g. `2000`, `4000`). |
| `0x2E` | 1 B | `uint8_t` | `bit_depth` | Bit depth (`16` or `32`). |
| `0x2F` | 1 B | `uint8_t` | `channels` | Channel count (`1` or `2`). |
| `0x30` | 16 B | `uint8_t[16]` | `reserved` | Always `0`. |

### Variant C.4: `Control` (`payload_type = 3`, ABI v1.1+)

Engine control frame. It **never creates a haptic voice**.

Bytes `0x28 .. 0x3F` (24 bytes) form a **nested union selected by `control_op`** (keeping the total union payload at exactly 28 bytes):

| Offset | Size | Type | Field | Description |
|---|---|---|---|---|
| `0x24` | 1 B | `uint8_t` | `control_op` | Operation code `LH_ControlOp`: `0 = None`, `1 = SetActiveGame`, `2 = StopByHash`. |
| `0x25` | 3 B | `uint8_t[3]` | `reserved` | Always `0`. |
| `0x28 .. 0x3F` | 24 B | `uint8_t[24]` | *(when `control_op == 1`)* `game_id` | **UTF-8 / ASCII** string (zero-padded with `0x00`). Switches the asset registry to `packs/{gameId}` and shows the `GAME:` badge in the Player UI. |
| `0x28 .. 0x3B` | 20 B | `uint8_t[20]` | *(when `control_op == 2`)* `pad` | Always `0`. |
| `0x3C .. 0x3F` | 4 B | `uint32_t` | *(when `control_op == 2`)* `effect_hash` | 32-bit FNV-1a hash of active/pending voices to stop immediately. |

> **Canonical `StopByHash` format:** All single-file client SDKs in `sdk/` (`C`, `C#`, `Java`, `Python`, `Lua`) send **`Control` (`payload_type = 3`, `control_op = 2`)** by default for `StopByHash`. Sending a `Parametric` packet with `LH_FLAG_STOP_BY_HASH (0x0080)` is also supported by the engine as an alternative form (note that `LH_EventPacket.CreateStopByHash` inside `LibreHaptics.Common` defaults `asControlPacket = false`, while `Control` frames are parsed by `PacketBatchDispatcher` on the UDP/SHM ingress boundary).
>
> **Note on `gameId` length:** A UDP `Control.SetActiveGame` frame fits **at most 24 UTF-8 bytes** (`0x28..0x3F`). For example, `"standalone-CSVR"` is 15 B, `"mod-BladeAndSorcery"` is 19 B, and `"mod-Minecraft"` is 13 B; all fit comfortably. If your manifest `id` exceeds 24 bytes, UDP truncates it (whereas Android `LoomBindService` supports up to 128 characters). **Best practice: keep `id <= 24` ASCII characters** (`[A-Za-z0-9._-]`).

---

## 3. Enumerations

### `LH_BusID` (offset `0x0C`, `uint8_t`)

| Value | Name | Use Case | Mixer Behavior |
|---|---|---|---|
| `0` | `CriticalImpact` | Gunshots, melee hits, close explosions, critical burns | **Highest priority.** When post-bus-gain energy `> 0.30`, automatically triggers **`-24 dB`** (`×0.0631`) sidechain ducking on buses `2` and `3` (`80 ms` hold + `150 ms` release). |
| `1` | `WeaponRecoil` | Gun recoil, sword swings, shield blocks, bow draw | Mixed additively; **not** ducked by `CriticalImpact`. |
| `2` | `Environment` | Ambient rumbles, distant explosions, rain, wind, water, fire, footsteps | Ducked by `-24 dB` during `CriticalImpact`. |
| `3` | `PlayerVitals` | Heartbeat (*lub-dub*), exhaustion, hunger, hypothermia, drowning | Ducked by `-24 dB` during `CriticalImpact`. |
| `4` | `UiFeedback` | Menu clicks, reloads, pickups, holster, flashlight | Dedicated gain slider in `MIXER BUSES`; not ducked. |
| `5..255` | *(reserved)* | Future ABI buses | **Safe fallback in `LoomMixer`:** mapped to `Environment (2)` (inherits its gain and `-24 dB` ducking). |

### `LH_PayloadType` (offset `0x0D`, `uint8_t`)

| Value | Name | Meaning |
|---|---|---|
| `0` | `Parametric` | Track A: parametric waveform synthesis (variant C.1 / C.2). |
| `1` | `PcmStream` | Track B: direct PCM stream in SHM (variant C.3; safely ignored in Quest & Desktop `v0.6.0`). |
| `2` | `Legacy` | Discrete legacy compatibility trigger (played via basic `Parametric` synthesis without `.lhfx` lookup). |
| `3` | `Control` | Control frame: `SetActiveGame` / `StopByHash` (variant C.4, handled by `PacketBatchDispatcher`). |
| `4..255` | *(unknown)* | **Postel's Law:** older Players safely ignore the packet without errors and continue processing subsequent packets in the same datagram. |

### `LH_ZoneHint` (offset `0x0E`, `uint8_t`)

| Value | Name | Typical TCS Range |
|---|---|---|
| `0` | `Torso` | `X, Y, Z ∈ [-1.0 .. 1.0]` |
| `1` | `Head` | `Y > 1.0` (`TcsVector3.Forehead` is `Y = +1.40`; Tactal actuators sit at `Y = +1.35`) |
| `2` | `ArmLeft` | `X ∈ (-1.8 .. -1.0)` (e.g. `(-1.40, 0.35, 0.25)`) |
| `3` | `ArmRight` | `X ∈ (1.0 .. 1.8)` (e.g. `(+1.40, 0.35, 0.25)`) |
| `4` | `HandLeft` | `X <= -1.8` (e.g. `(-1.80, 0.20, 0.50)`) |
| `5` | `HandRight` | `X >= +1.8` (e.g. `(+1.80, 0.20, 0.50)`) |
| `6` | `Feet` | `Y < -1.0` (e.g. `Y = -1.25` to `-1.70`) |

### `LH_WaveShape` (offset `0x38`, `uint8_t`)

| Value | Name | Character |
|---|---|---|
| `0` | `Sine` | Smooth sine wave (general-purpose, recoil, heartbeat, bullet hits; no extra texture modulation). |
| `1` | `Triangle` | Crisper, slightly rougher (blade slashes, friction, sword parry; `18%` texture modulation on capable bridges). |
| `2` | `Square` | Hard, aggressive rectangular pulse (electric shock, alarm, crisp click; `32%` modulation). |
| `3` | `Noise` | Broadband noise (explosions, rain, fire, ground rumble; `26%` quantized noise texture). |
| `4` | `Impulse` | Single needle spike (short UI click, trigger pull, flashlight; fast post-attack exponential drop). |

### `LH_Flags` Bitmask (offset `0x10`, `uint16_t`, ABI v1.1+)

| Bit | Hex Mask | C# Name | C / ABI Name | Meaning |
|---|---|---|---|---|
| `0` | `0x0001` | `ActiveBraking` | `LH_FLAG_ACTIVE_BRAKING` | Shortens ERM spin-up hold on TrueGear (`55 -> 35 ms`) and bHaptics (`45 -> 28 ms`) for crisper stops, and enables 180° braking on VCM/LRA actuators. |
| `1` | `0x0002` | `BypassLimiter` | `LH_FLAG_BYPASS_LIMITER` | Bypasses `-24 dB` sidechain ducking (and `LoomMixer.ShouldCullBeforeHvbap`). Does **not** bypass user bus gain, C1 `SoftClip`, `SafetyGuard`, or `LoomLiteEngine`'s `effectiveEnergy < 0.005` silence cull. |
| `2` | `0x0004` | `Penetration` | `LH_FLAG_PENETRATION` | Switches the payload union to `C.2 Trajectory` (entry + delayed exit/arrest ballistic synthesis; runs before `.lhfx` lookup). |
| `3` | `0x0008` | `Headshot` | `LH_FLAG_HEADSHOT` | Semantic headshot marker. **Note (`v0.6.0`):** `LoomLiteEngine` does not inspect this bit for routing; to reach head hardware (`Tactal`), you **must** set `zone_hint = Head (1)`. |
| **`4`** | **`0x0010`** | **`PreferEms`** | **`LH_FLAG_PREFER_EMS`** | **Explicitly enables/prefers EMS** on hybrid hardware (gunshot recoil, sharp hits, electric shock, blade cuts). |
| **`5`** | **`0x0020`** | **`SuppressEms`** | **`LH_FLAG_SUPPRESS_EMS`** | **Explicitly forbids EMS on hybrid Vibro+EMS hardware** (vibration only: explosions, rain, heartbeat, fall, UI, flashbang, death). Pure-EMS vests (e.g. OWO) ignore this bit so vibration-only mods remain felt. |
| **`6`** | **`0x0040`** | **`ReplaceByHash`** | **`LH_FLAG_REPLACE_BY_HASH`** | For procedural packets, replaces active voices matching `effect_hash` + `zone_hint` instead of stacking copies additively. When an `.lhfx` override matches, calls `StopByHash(effect_hash)` across **all zones** (active and pending) before spawning the override layers. |
| **`7`** | **`0x0080`** | **`StopByHash`** | **`LH_FLAG_STOP_BY_HASH`** | Alternative `Parametric` flag to stop active/pending voices matching `effect_hash` without creating a voice *(canonical form is `Control.StopByHash`)*. |
| **`8`** | **`0x0100`** | **`Sustained`** | **`LH_FLAG_SUSTAINED`** | Marks a continuous-effect frame and **arms the `100 ms` `SafetyWatchdog`** for `Parametric` voices (if unrefreshed for `>= 100 ms`, `SafetyGuard` zeroes all bridge outputs until a new packet arrives or sustained voices expire). |
| **`9`** | **`0x0200`** | **`SuppressVibro`** | **`LH_FLAG_SUPPRESS_VIBRO`** | Zeroes vibration (`!IsEms`) channels on **hybrid Vibro+EMS** hardware, leaving EMS only. Ignored on vibration-only hardware (bHaptics / DIY). |
| `10..15` | `0xFC00` | *(reserved)* | *(none)* | Always `0`. |

> **SDK naming conventions across languages:**
> - **C (`sdk/c/lh_client.h`):** `LH_BUS_*`, `LH_PAYLOAD_*`, `LH_CONTROL_*`, `LH_ZONE_*`, `LH_WAVE_*`, `LH_FLAG_*`
> - **C# (`sdk/csharp/LhClient.cs`):** `LhBusId.*`, `LhPayloadType.*`, `LhControlOp.*`, `LhZoneHint.*`, `LhWaveShape.*`, `LhFlags.*`
> - **Java (`sdk/java/LhClient.java`):** `LhClient.BUS_*`, `LhClient.PAYLOAD_*`, `LhClient.CONTROL_*`, `LhClient.ZONE_*`, `LhClient.WAVE_*`, `LhClient.FLAG_*`
> - **Python (`sdk/python/lh_client.py`):** `BusId.*`, `PayloadType.*`, `ControlOp.*`, `ZoneHint.*`, `WaveShape.*`, `Flags.*`
> - **Lua (`sdk/lua/lh_client.lua`):** `lh.BUS.*`, `lh.PAYLOAD.*`, `lh.CONTROL_OP.*`, `lh.ZONE.*`, `lh.WAVE.*`, `lh.FLAGS.*`

> **EMS flag precedence on hybrid hardware (`LoomLiteEngine`):**
> 1. If `SuppressEms` is set -> **never** trigger EMS on hybrid Vibro+EMS vests (takes precedence even if both bits are set by mistake).
> 2. Else if `PreferEms` is set -> trigger EMS (subject to `SafetyGuard` limits). On torso hits with EMS enabled, `x <= 0.15` feeds the left arm cuff and `x >= -0.15` feeds the right arm cuff (so central hits `x ∈ [-0.15, +0.15]` fire both cuffs).
> 3. Else (legacy packet with neither bit 4 nor 5 set) -> fallback heuristic (`Arm/Hand`, `WeaponRecoil && energy >= 0.20`, or `attack_sharpness >= 0.65 && energy >= 0.25`).
>
> **Golden rule:** In new mods, **always** explicitly set either `PreferEms` **or** `SuppressEms` on every `Parametric` packet!

---

## 4. Multi-Packet Batches (`N × 64 B`)

A single UDP datagram (or a single SHM ring-drain batch in `ShmEventReceiver`) may contain **1 to N concatenated packets** (each exactly 64 bytes, with no container header or delimiters):

```text
[ LH_EventPacket #0 (64 B) ][ LH_EventPacket #1 (64 B) ][ LH_EventPacket #2 (64 B) ]
\__________________________/ \__________________________/ \__________________________/
  e.g. right arm (EMS)         right shoulder (vibro)       left support hand (EMS)
                       Total: 192 B in a SINGLE sendto() or SHM batch
```

- **Recommended batch limit:** `max 8 packets` (`512 B`, always fits in a single UDP datagram without IP fragmentation).
- If a UDP datagram length is not a multiple of 64, `PacketBatchDispatcher` processes `floor(length / 64)` complete packets and ignores the trailing bytes.
- **Why use batches?**
  1. One `sendto()` syscall (or one atomic SHM `ring_head` update) instead of 3, reducing overhead inside a VR frame.
  2. Guaranteed simultaneous scheduling within the same DSP tick.
  3. **Automatic `.lhfx` deduplication (UDP & SHM):** if all 3 packets of an `M4A1` shot share the same `effect_hash` inside one UDP datagram or SHM drain batch and the player has a custom `m4a1.lhfx` override, `PacketBatchDispatcher` fires `m4a1.lhfx` **exactly once** instead of 3 times! *(Details in [Chapter 07](07-lhfx-effects-and-overrides.md).)*

---

## 5. Reference 64-Byte Hexdump

Below is the exact Little-Endian binary encoding of the canonical test `Parametric` packet:
- `target_display_time_ns = 0`, `sequence_id = 42` (`0x2A`)
- `bus_id = 0` (`CriticalImpact`), `payload_type = 0` (`Parametric`), `zone_hint = 0` (`Torso`)
- `flags = 0x0011` (`ActiveBraking | PreferEms`)
- `entry_pos = (0.0, 0.5, 1.0)`, `spread_radius = 0.25`
- `energy = 1.0`, `attack_sharpness = 0.75`, `base_freq_hz = 128.0`, `freq_glide_hz = -64.0`, `decay_ms = 120.0`
- `wave_shape = 0` (`Sine`), `effect_hash = 0xE7060113` (`fnv1a("Flashlight")`)

```text
0x00: 00 00 00 00 00 00 00 00   # target_display_time_ns = 0
0x08: 2A 00 00 00               # sequence_id = 42
0x0C: 00 00 00 00               # bus=0, payload=0, zone=0, reserved=0
0x10: 11 00 00 00               # flags=0x0011 (LE), reserved_flags=0
0x14: 00 00 00 00               # entry_pos_x = 0.0f
0x18: 00 00 00 3F               # entry_pos_y = 0.5f  (0x3F000000)
0x1C: 00 00 80 3F               # entry_pos_z = 1.0f  (0x3F800000)
0x20: 00 00 80 3E               # spread_radius = 0.25f (0x3E800000)
0x24: 00 00 80 3F               # energy = 1.0f (0x3F800000)
0x28: 00 00 40 3F               # attack_sharpness = 0.75f (0x3F400000)
0x2C: 00 00 00 43               # base_freq_hz = 128.0f (0x43000000)
0x30: 00 00 80 C2               # freq_glide_hz = -64.0f (0xC2800000)
0x34: 00 00 F0 42               # decay_ms = 120.0f (0x42F00000)
0x38: 00 00 00 00               # wave_shape = 0 (Sine), reserved[3] = 0
0x3C: 13 01 06 E7               # effect_hash = 0xE7060113 (LE)
```

> This exact vector is verified automatically by `tools/verify_all.sh` across all 6 SDK languages (`C`, `C++`, `C#`, `Java`, `Python`, `LuaJIT`).

---

**Previous:** [<- 02. 5-Minute Quickstart](02-quickstart-5-minutes.md) | **Next:** [04. TCS Coordinates and 3D Projection ->](04-tcs-coordinates-and-3d-projection.md)
