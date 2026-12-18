# 01. Introduction and Architecture

Before writing your first line of code, it helps to understand **how to think about haptics in LibreHaptics**, because this model differs fundamentally from traditional vest vendor SDKs (bHaptics, TrueGear, OWO).

---

## Mental Model: A 3D Audio Engine for Touch

In legacy haptic ecosystems, a modder had to:
1. Integrate a separate SDK for each hardware brand.
2. Author pre-baked animation files (`.tact`, `.asset_json`, `.owo`) that hardcode instructions like: *"turn motor #5 on at 80% for 100 ms"*.
3. Maintain separate mod builds for different vests, sleeves, and platforms.

**LibreHaptics flips this model.** It works just like a modern 3D audio engine (such as FMOD or OpenAL):
- The game **does not know** whether the player wears a 40-motor TrueGear vest with arm EMS cuffs, a bHaptics TactSuit X40 or X16 with Tactosy sleeves, or a custom DIY vest.
- The mod sends a **physical description of the event in 3D body space** (a 64-byte `LH_EventPacket`): *"the player was hit on the front-right chest with energy 0.85, spread radius 0.25 m, on the `CriticalImpact` bus, preferring EMS, tagged `DamageBullet`"*.
- The central **Loom** engine (running in a separate background process) translates that event on the fly into exact BLE/UDP commands for whatever hardware is currently connected.

---

## Data Flow: From Game Event to Vest

```mermaid
flowchart LR
    subgraph GAME["Game Process (Your Mod)"]
        EV["Game Event<br/>(damage, gunshot, slash)"]
        TCS["3D Projection -> TCS<br/>(pure torso cylinder)"]
        PKT["64 B Packet<br/>LH_EventPacket + effect_hash"]
        EV --> TCS --> PKT
    end

    PKT -->|"UDP 127.0.0.1:19800<br/>(or 128 KB SHM on Desktop)"| ING

    subgraph LOOM["LibreHaptics Player (:loom_service / Desktop)"]
        ING["Event Receiver<br/>(UDP batches, SHM, Control)"]
        REG["LhfxAssetRegistry<br/>(optional .lhfx override<br/>by effect_hash)"]
        MIX["LoomMixer (5 buses)<br/>(user gains +<br/>-24 dB sidechain ducking)"]
        HVBAP["H-VBAP 3D Solver<br/>(flanks, Z~=0, wrap >= 1.0 m,<br/>FleshEqualizerLite + tanh)"]
        SAFE["SafetyGuard (Zero-Trust)<br/>(IEC 60601-2-10, Anti-Tetanus,<br/>100 ms Watchdog, Kill-Switch)"]
        HAL["HAL Output Layer<br/>(TrueGear BLE, bHaptics BLE;<br/>ready for OWO / DIY)"]
        ING --> REG --> MIX --> HVBAP --> SAFE --> HAL
    end

    HAL --> HW["Vest / Sleeves<br/>(ERM / LRA Vibration + EMS)"]
```

---

## Division of Responsibilities: Mod vs Loom Engine

One of the most common mistakes new modders make is trying to manually compensate for quirks of a specific vest inside the mod (for example, flattening the `Z` axis or duplicating side hits into front and back packets). **Do not do this.** The engine handles it centrally for every game.

| Task | Owner | Why? |
|---|---|---|
| Detecting the game event and reading 3D coordinates | **Your mod** | Only the mod has access to game state. |
| Filtering the local player (multiplayer) and post-mortem state | **Your mod** | The engine cannot know which network entity is the local player. |
| Independent rate-limiting / debouncing | **Your mod** | Prevents spamming 120 packets/s from a single continuous contact. |
| Transforming coordinates from game space into pure **TCS** | **Your mod** | Every game engine has different axes (Y-up vs Z-up, LH vs RH). |
| Assigning mixer bus (`bus_id`), explicit EMS flags, and `effect_hash` | **Your mod** | Enables mixer control, safety filtering, and `.lhfx` packs. |
| Side flank spanning, central (`Z ~= 0`) projection, and explosion wrap-around | **Loom engine** | Consistent spatial physics across every actuator layout. |
| Soft limiting (`tanh`), `-24 dB` sidechain ducking, and per-bus user sliders | **Loom engine** | Users customize balance themselves (e.g. *Weapon Recoil* at 120%). |
| ERM gamma curve, `MinErmHoldMs` spin-up hold, TrueGear 1-bit mask threshold | **HAL layer** | Depends on connected hardware physics, not the game. |
| Overriding or muting an effect via `.lhfx` / `.lhfxpack` | **Loom engine** | Community can tune effects without recompiling the mod. |
| EMS safety limits (IEC 60601-2-10, Anti-Tetanus, Kill-Switch) | **SafetyGuard** | *Zero-Trust* principle: a mod bug must never harm the player. |

---

## Runtime Profiles: Standalone (`Player Lite`) vs Desktop (`Player Desktop` / `Core`)

LibreHaptics targets both standalone headsets and desktop PCs using the **exact same 64-byte `LH_EventPacket` binary contract**:

| Feature | **Standalone (`LibreHaptics Player Lite v0.5.x`)** | **Desktop (`LibreHaptics Player Desktop` / future `Core` features)** |
|---|---|---|
| **Platform** | Meta Quest 2 / Pro / 3 / 3S (Horizon OS / Android 10-14 ARM64) | Linux (native & Steam Proton) and Windows (PCVR & flatscreen) |
| **Process model** | Standalone APK with `:loom_service` + public `LoomBindService` | Out-of-process desktop application / daemon |
| **Native transport** | **UDP `127.0.0.1:19800`** (`N × 64 B` datagrams) | **128 KB Shared Memory** (Windows & native Linux; Proton `Z:\dev\shm` planned) + **UDP `127.0.0.1:19800`** |
| **DSP tick rate** | Adaptive: `0 Hz` (Idle) / `250 Hz` (Normal) / `500 Hz` (Combat) | High-rate desktop tick (up to `1000 Hz` in Core) |
| **Track B PCM (`PcmStream`)** | Ignored / inactive (no heavy PCM audio mixer) | `65 280 B` (~64 KB) circular PCM buffer for VCM hardware (Core) |
| **Hardware support** | **TrueGear BLE** (40 ERM + arm EMS L/R), **bHaptics BLE** (X40/X16 + Tactosy L/R) | Same core BLE/network bridges + planned dynamic HAL plugins (`OWO`, `DIY`, `ForceTube`, `VCM`, `Buttplug`) |

> **Practical tip:** If you are building a multi-platform mod (Quest + PCVR, like `mod-BladeAndSorcery` or `mod-Minecraft`), use the **Dual-Transport** pattern (try SHM on Desktop, automatically fall back to UDP `127.0.0.1:19800`). On Quest standalone, plain UDP `19800` works out of the box and stays forward-compatible with desktop builds without changing any effect logic.

---

## Production Reference Repositories

If you prefer learning from working production code, check the repositories in the `LibreHaptics` organization:

- **C++ / GoldSrc (Quest APK + Android `BindService`):** `standalone-CSVR` *(Counter-Strike 1.6 VR: 27-weapon arsenal and 486 unit tests)*.
- **C / Xash3D (Quest APK):** `standalone-Lambda1VR` *(Half-Life 1 VR)*.
- **C++ / idTech 4 (Quest APK):** `standalone-Doom3Quest`, `standalone-PreyVR`.
- **C++ / Quake 3 + Dual-Transport SHM/UDP:** `standalone-JKXR` *(Jedi Knight)*.
- **C++ / Unity IL2CPP Scotland2 (Quest `.so`):** `standalone-BeatSaber` *(clean `core/` + `quest/` split)*.
- **C# / Unity (PCVR + Quest Nomad):** `mod-BladeAndSorcery` *(3-tier transport: SHM -> Socket UDP -> AndroidJavaObject JNI fallback)*.
- **Java / Fabric (PCVR Vivecraft + QuestCraft):** `mod-Minecraft` *(Stonecutter multi-version 1.20.1-1.21.11)*.
- **PCVR & PC Flat (Windows / Linux Proton):** `pc-HL2VR` *(native Source addon + Dual-Transport)*, `pc-CS2` *(HTTP GSI telemetry bridge)*.

---

**Next step:** [02. 5-Minute Quickstart ->](02-quickstart-5-minutes.md)
