# 01. Introduction and Architecture

Before writing your first line of code, it helps to understand **how to think about haptics in LibreHaptics**, because this model differs fundamentally from traditional vest vendor SDKs (bHaptics, TrueGear, OWO).

---

## Mental Model: A 3D Audio Engine for Touch

In legacy haptic ecosystems, a modder had to:
1. Integrate a separate SDK for each hardware brand.
2. Author pre-baked animation files (`.tact`, `.asset_json`, `.owo`) that hardcode instructions like: *"turn motor #5 on at 80% for 100 ms"*.
3. Maintain separate mod builds for different vests, sleeves, and platforms.

**LibreHaptics flips this model.** It works just like a modern 3D audio engine (such as FMOD or OpenAL):
- The game **does not know** whether the player wears a 40-motor TrueGear vest with arm EMS cuffs, a bHaptics TactSuit X40 or X16 (Air) with Tactosy sleeves, or a custom DIY vest.
- The mod sends a **physical description of the event in 3D body space** (a 64-byte `LH_EventPacket`): *"the player was hit on the front-right chest with energy 0.85, spread radius 0.25 m, on the `CriticalImpact` bus, preferring EMS, tagged `DamageBullet`"*.
- The central **Loom** engine (running in a separate background process on Quest or Desktop) translates that event on the fly into exact BLE/UDP commands for whatever hardware is currently connected.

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

    PKT -->|"UDP 127.0.0.1:19800<br/>(or 128 KB SHM on Desktop / Proton)"| ING

    subgraph LOOM["LibreHaptics Player (:loom_service / Desktop)"]
        ING["Ingress & Batch Dispatcher<br/>(UDP, 128 KB SHM, Control;<br/>CS2 GSI, ATH v3)"]
        TRAJ["BallisticTrajectorySolver<br/>(C.2 Penetration expansion,<br/>runs before .lhfx lookup)"]
        REG["LhfxAssetRegistry<br/>(optional .lhfx override<br/>by effect_hash)"]
        MIX["LoomMixer (5 buses)<br/>(user gains +<br/>-24 dB sidechain ducking)"]
        HVBAP["H-VBAP 3D Solver<br/>(flanks, Z~=0, wrap >= 1.0 m)<br/>-> WaveTextureModulator<br/>-> FleshEqualizerLite -> SoftClip"]
        SAFE["SafetyGuard (Zero-Trust)<br/>(IEC 60601-2-10-inspired,<br/>Anti-Tetanus, 100 ms Watchdog, Kill-Switch)"]
        HAL["HAL Output Layer<br/>(TrueGear BLE, bHaptics BLE;<br/>OWO / DIY / TrueGear WS in HAL)"]
        ING --> TRAJ --> REG --> MIX --> HVBAP --> SAFE --> HAL
    end

    HAL --> HW["Vest / Sleeves<br/>(ERM / LRA Vibration + EMS)"]
```

---

## Built-In Player Subsystems (Beyond Native Mods)

In addition to native ABI v1.1+ mods, `LibreHaptics Player v0.6.0` includes three built-in subsystems that feed the exact same `LoomLiteEngine` pipeline:
- **Audio-to-Haptics v3 (`AudioToHapticsProcessor`):** converts system or game audio (WASAPI on Windows, PulseAudio loopback on Linux, MediaProjection on Quest) into 3D haptics with 6 modes, front/back balance, a 4-band EQ, output delay sync (`AudioToHapticsDelayMs`), and telemetry logging (`ath_telemetry.jsonl`), automatically pausing whenever native mod telemetry arrives.
- **Built-In Counter-Strike 2 GSI Bridge (`Cs2GsiBridgeService`, Desktop only):** loopback HTTP receiver (`127.0.0.1:3000`) that auto-starts when `cs2` / `cs2.exe` is detected by the process watcher and synthesizes native haptics in-process without needing an external executable.
- **LAN Wi-Fi Relay (`LanRelaySender` / `LanRelayReceiver`, `RELAY` tab):** authenticated PC-to-Quest haptic forwarding over local Wi-Fi (4-digit PIN, UDP `19801` relay + UDP `19802` LAN discovery) so vests paired to Meta Quest work with PCVR mods, CS2 GSI, and PC Audio-to-Haptics even when the PC is out of Bluetooth range.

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
| C.2 ballistic penetration, flank spanning, central (`Z ~= 0`) projection, and explosion wrap-around | **Loom engine** | Consistent spatial physics across every actuator layout. |
| Waveform texture modulation, anatomical `FleshEqualizerLite` scaling, C1 `tanh` soft clipping, `-24 dB` sidechain ducking, and per-bus user sliders (`0..150%` UI) | **Loom engine** | Users customize balance themselves (e.g. *Weapon Recoil* at `120%`). |
| ERM gamma curve, `MinErmHoldMs` spin-up hold, cold-start kickstart, TrueGear 1-bit mask threshold | **HAL layer** | Depends on connected hardware physics, not the game. |
| Overriding or muting an effect via `.lhfx` / `.lhfxpack` | **Loom engine** | Community can tune effects without recompiling the mod. |
| EMS safety limits (IEC 60601-2-10-inspired, Anti-Tetanus, 100 ms Watchdog, Kill-Switch) | **SafetyGuard** | *Zero-Trust* principle: a mod bug must never harm the player. |

---

## Runtime Profiles: Standalone (`Player Lite`) vs Desktop (`Player PC / Desktop`)

LibreHaptics targets both standalone headsets and desktop PCs using the **exact same 64-byte `LH_EventPacket` binary contract** and shared `LoomLiteEngine` runtime (`v0.6.0`):

| Feature | **Standalone (`LibreHaptics Player Lite v0.6.0`)** | **Desktop (`LibreHaptics Player PC v0.6.0`)** |
|---|---|---|
| **Platform** | Meta Quest 2 / Pro / 3 / 3S (Horizon OS / Android 10-14 ARM64) | Linux (native & Steam Proton) and Windows (PCVR & flatscreen) |
| **Process model** | Standalone APK with `:loom_service` ForegroundService + public `LoomBindService` | Desktop app hosting Loom in-process (`--minimized` tray, `--headless` daemon, `--estop` control pipe, `Ctrl+Alt+Shift+Escape` global hotkey) |
| **Native transport** | **UDP `127.0.0.1:19800`** (`N x 64 B` datagrams) | **128 KB Shared Memory** (Windows `Local\LH_SharedHapticInterface_v1`, native Linux `/dev/shm/librehaptics_loom_v1`, and **Steam Proton `Z:\dev\shm\librehaptics_loom_v1`**) + **UDP `127.0.0.1:19800`** |
| **DSP tick rate** | Shared `AdaptiveLoomClock`: defaults `0 Hz` (Idle) / `250 Hz` (Normal) / `500 Hz` (Combat); configurable `60..1000 Hz` (UI Combat dropdown up to `1000 Hz`) | Exact same `AdaptiveLoomClock` (`0 / 250 / 500 Hz` defaults, UI Combat up to `1000 Hz`) |
| **Track B PCM (`PcmStream`)** | Safely ignored by `LoomLiteEngine` | `65 280 B` (~64 KB) SHM region reserved in ABI v1.1; safely ignored by `LoomLiteEngine` in `v0.6.0` (reserved for future VCM Core backend) |
| **Hardware support** | **TrueGear BLE** (40 ERM + arm EMS L/R), **bHaptics BLE** (X40 / X16 Air + Tactosy L/R; Tactal / Tactosy2 encoders in HAL) | Same BLE bridges (`BlueZ` on Linux, `WinRT` on Windows); `OwoUdpBridge` (wired in runtime, gated in UI pending hardware verification), `DiyUdpBridge` (`:19900`), and `TrueGearWebSocketBridge` already implemented in `LibreHaptics.HAL` |

> **Practical tip:** If you are building a multi-platform mod (Quest + PCVR, like `mod-BladeAndSorcery` or `mod-Minecraft`), use the **Dual-Transport** pattern (try SHM on Desktop/Proton, automatically fall back to UDP `127.0.0.1:19800`). On Quest standalone, plain UDP `19800` works out of the box and stays forward-compatible with desktop builds without changing any effect logic.
>
> **Licensing boundary:** The client files in [`sdk/`](../sdk/README.md) are dual-licensed under `MIT OR Apache-2.0`. Communicating with LibreHaptics over UDP or Shared Memory keeps your game or mod completely independent of the main LibreHaptics application's license (`AGPL-3.0-only`).

---

## Production Reference Repositories

If you prefer learning from working production code, check the repositories in the `LibreHaptics` organization:

- **C++ / GoldSrc (Quest APK + Android `LoomBindService`):** `standalone-CSVR` *(Counter-Strike 1.6 VR: 27-weapon arsenal, C.2 penetration, and 600+ unit test assertions)*.
- **C / Xash3D (Quest APK):** `standalone-Lambda1VR` *(Half-Life 1 VR)*.
- **C++ / idTech 4 (Quest APK):** `standalone-Doom3Quest`, `standalone-PreyVR`.
- **C++ / Quake 3 (Quest APK):** `standalone-JKXR` *(Jedi Knight)*.
- **C++ / Sim Racing (Quest APK):** `standalone-GT2VR` *(Gran Turismo 2 VR: telemetry-driven RPM, gear shifts, road rumble, and collisions)*.
- **C++ / Unity IL2CPP Scotland2 (Quest `.so`):** `standalone-BeatSaber` *(clean `core/` + `quest/` split)*.
- **C# / Unity (PCVR + Quest Nomad):** `mod-BladeAndSorcery` *(native ThunderRoad SDK with zero Harmony, 3-tier transport: Win/Proton SHM -> Socket UDP -> `AndroidJavaObject` JNI fallback)*.
- **Java / Fabric (PCVR Vivecraft + QuestCraft + Desktop):** `mod-Minecraft` *(Stonecutter multi-version 1.20.1-1.21.11)*.
- **PCVR & PC Flat (Windows / Linux Proton):** `pc-HL2VR` *(clean-room 32-bit Source Engine `addons/` VDF plugin + 3-tier SHM/Proton/UDP across Base/Ep1/Ep2)*, `pc-CS2` *(standalone HTTP GSI bridge with Dual-Transport SHM+UDP; CS2 GSI is also built directly into Player Desktop `v0.6.0`)*.

---

**Next step:** [02. 5-Minute Quickstart ->](02-quickstart-5-minutes.md)
