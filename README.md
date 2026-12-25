# LibreHaptics - Game Modding Guide

> **Documentation version:** ABI v1.1+ / LHFX v1.1 / Manifest Schema v3 *(compatible with `LibreHaptics Player v0.6.0` for Meta Quest, Linux, and Windows)*  
> **Language:** English  
> **License:** Dual-licensed under **[MIT](LICENSE-MIT)** or **[Apache-2.0](LICENSE-APACHE)**. You are free to copy files from `sdk/` into your own mods regardless of the game's license.

[![Discord](https://img.shields.io/badge/Discord-%237289DA.svg?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/kvVzu2A9MP) [![BuyMeACoffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-ffdd00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/weavr) [![License: MIT OR Apache-2.0](https://img.shields.io/badge/License-MIT%20OR%20Apache--2.0-orange?style=for-the-badge)](LICENSE-MIT)

---

## What is LibreHaptics?

**LibreHaptics** is an open, hardware-agnostic haptic standard and engine (**Loom**) that describes sensations in **3D Torso Coordinate Space (TCS)** rather than hardcoding motor indices for a single brand. As a mod author, you do not need heavy vendor SDKs or Bluetooth permissions: your mod simply sends a compact **64-byte binary packet over UDP to `127.0.0.1:19800`** (or via 128 KB Shared Memory on Desktop and Steam Proton). A single integration automatically works across all supported hardware (currently **TrueGear vibro + arm EMS** and **bHaptics TactSuit X40 / X16 (Air) + Tactosy L/R**, with **OWO Wi-Fi** and **DIY UDP** bridges prepared in HAL).

---

## Choose Your Path

You do not need to read everything at once. Pick the scenario that matches your game:

| Your Goal | Recommended Reading Order | Ready Starting Point |
|---|---|---|
| **Send your first pulse in 5 minutes** *(no headset or vest required!)* | [01](docs/01-introduction-and-architecture.md) -> [02](docs/02-quickstart-5-minutes.md) | [`tools/lh_udp_sniffer.py`](tools/lh_udp_sniffer.py) |
| **Port an open-source C/C++ game to Meta Quest (APK / NDK) or PC** | [01](docs/01-introduction-and-architecture.md) -> [03](docs/03-binary-protocol-abi-v1-1.md) -> [04](docs/04-tcs-coordinates-and-3d-projection.md) -> [05](docs/05-ipc-transport-and-android-quest.md) -> [06](docs/06-designing-good-effects.md) -> [08A](docs/08-game-integration-paths.md#a-native-open-source-cc-ports-android-ndk--pc) -> [11](docs/11-packaging-manifest-and-catalog.md) | [`sdk/c/lh_client.h`](sdk/c/lh_client.h) + [`sdk/android/LoomServiceBinder.java`](sdk/android/LoomServiceBinder.java) + [`examples/02-fps-shooter-cpp`](examples/02-fps-shooter-cpp/README.md) |
| **Write a Unity game mod (C#: BepInEx / MelonLoader / LemonLoader / Game SDK)** | [01](docs/01-introduction-and-architecture.md) -> [03](docs/03-binary-protocol-abi-v1-1.md) -> [04](docs/04-tcs-coordinates-and-3d-projection.md) -> [05](docs/05-ipc-transport-and-android-quest.md) -> [06](docs/06-designing-good-effects.md) -> [08B](docs/08-game-integration-paths.md#b-unity-mono-and-il2cpp-games-c) -> [09](docs/09-defensive-modding-and-pitfalls.md) -> [11](docs/11-packaging-manifest-and-catalog.md) | [`sdk/csharp/LhClient.cs`](sdk/csharp/LhClient.cs) + [`examples/03-unity-csharp`](examples/03-unity-csharp/README.md) |
| **Write a Quest Unity IL2CPP mod in native C++ (Scotland2 / QPM)** | [01](docs/01-introduction-and-architecture.md) -> [03](docs/03-binary-protocol-abi-v1-1.md) -> [04](docs/04-tcs-coordinates-and-3d-projection.md) -> [06](docs/06-designing-good-effects.md) -> [08C](docs/08-game-integration-paths.md#c-quest-unity-il2cpp-in-native-c-scotland2--qpm) -> [11](docs/11-packaging-manifest-and-catalog.md) | [`sdk/c/lh_client.h`](sdk/c/lh_client.h) + [`examples/08-manifests/scotland2-so.librehaptics-mod.json`](examples/08-manifests/scotland2-so.librehaptics-mod.json) |
| **Write a Java mod (Minecraft / QuestCraft / Vivecraft / Fabric)** | [01](docs/01-introduction-and-architecture.md) -> [03](docs/03-binary-protocol-abi-v1-1.md) -> [04](docs/04-tcs-coordinates-and-3d-projection.md) -> [06](docs/06-designing-good-effects.md) -> [08D](docs/08-game-integration-paths.md#d-java-games-minecraft--questcraft--vivecraft--fabric) -> [11](docs/11-packaging-manifest-and-catalog.md) | [`sdk/java/LhClient.java`](sdk/java/LhClient.java) + [`examples/04-java-fabric`](examples/04-java-fabric/README.md) |
| **Write a Lua script (UEVR / Unreal Engine VR)** | [01](docs/01-introduction-and-architecture.md) -> [03](docs/03-binary-protocol-abi-v1-1.md) -> [04](docs/04-tcs-coordinates-and-3d-projection.md) -> [06](docs/06-designing-good-effects.md) -> [08E](docs/08-game-integration-paths.md#e-lua-scripts-uevr--luajit-ffi) | [`sdk/lua/lh_client.lua`](sdk/lua/lh_client.lua) + [`examples/06-lua-uevr`](examples/06-lua-uevr/README.md) |
| **Bridge external telemetry (HTTP GSI / simulator UDP)** | [02](docs/02-quickstart-5-minutes.md) -> [03](docs/03-binary-protocol-abi-v1-1.md) -> [06](docs/06-designing-good-effects.md) -> [08F](docs/08-game-integration-paths.md#f-external-telemetry-without-modifying-game-binaries) | [`sdk/python/lh_client.py`](sdk/python/lh_client.py) + [`examples/05-python-telemetry`](examples/05-python-telemetry/README.md) |
| **Create a custom `.lhfxpack` effect pack only (no code)** | [06](docs/06-designing-good-effects.md) -> [07](docs/07-lhfx-effects-and-overrides.md) -> [11](docs/11-packaging-manifest-and-catalog.md) | [`examples/07-lhfx-override-pack`](examples/07-lhfx-override-pack/README.md) |

---

## Table of Contents (`docs/`)

| # | Chapter | What You Will Learn |
|---|---|---|
| 01 | [Introduction and Architecture](docs/01-introduction-and-architecture.md) | How the Loom engine works, *Mod vs Engine* responsibilities, Lite (Quest) vs Desktop/Core (Linux & Windows) profiles |
| 02 | [5-Minute Quickstart](docs/02-quickstart-5-minutes.md) | Running the UDP sniffer, sending your first 64-byte pulse, live preview on Meta Quest & Desktop |
| 03 | [Binary Protocol ABI v1.1+](docs/03-binary-protocol-abi-v1-1.md) | Complete 64-byte `LH_EventPacket` layout, all 4 union variants, enums, flags `0..9`, `Control` frames, reference hexdump |
| 04 | [TCS Coordinates and 3D Projection](docs/04-tcs-coordinates-and-3d-projection.md) | Torso Coordinate System, pure torso cylinder projection, ready-to-use formulas for Unity, Unreal, GoldSrc/Quake/idTech4, and Minecraft |
| 05 | [IPC Transport, Linux/Proton, and Meta Quest](docs/05-ipc-transport-and-android-quest.md) | Non-blocking UDP `19800`, 3-tier Dual-Transport with 128 KB SHM (Windows, Linux, Proton `Z:\dev\shm`, v0.6.0 hardening), Desktop control pipe, `LoomBindService`, IL2CPP JNI fallback |
| 06 | [Designing Good Effects](docs/06-designing-good-effects.md) | ERM physics (TrueGear) vs 4-bit (bHaptics) vs EMS, `FleshEqualizerLite` zone weights, 18 parameter recipes, `-24 dB` sidechain ducking, `SafetyGuard` limits |
| 07 | [`.lhfx` Effects and Overrides (`effect_hash`)](docs/07-lhfx-effects-and-overrides.md) | FNV-1a algorithm + test vectors, override hierarchy & paths, batch deduplication, muting, dynamic packet variables, `.lhfx` / `.lhfxpack` formats |
| 08 | [Game Integration Paths](docs/08-game-integration-paths.md) | Practical blueprints: C/C++ ports, Source Engine addons, Unity C#, Scotland2 C++, Java Fabric, Lua UEVR, built-in & external telemetry (GSI), PC reverse engineering |
| 09 | [Defensive Modding and Pitfalls](docs/09-defensive-modding-and-pitfalls.md) | Lessons from production mods: zero background threads, zero hot-path allocations, independent debouncers, multiplayer filtering, IL2CPP, Watchdog |
| 10 | [Testing and Debugging](docs/10-testing-and-debugging.md) | ABI & FNV-1a tests, loopback UDP tests, Player `DEBUG` tab (`LIVE MATRIX` & JSONL logs), `lh_status` / `lh_test`, `adb logcat`, `dumpsys`, troubleshooting FAQ |
| 11 | [Packaging, Schema v3 Manifest, and Catalog](docs/11-packaging-manifest-and-catalog.md) | `librehaptics-mod.json`, `auto` / `in_game_mod_manager` / `manual`, SAF, `requiredGameDataPaths`, `preservePaths`, Desktop & Proton fields, reusable GitHub workflows, PR to `LibreHaptics-Catalog` |

---

## Single-File Client SDKs (`sdk/`)

Every client in [`sdk/`](sdk/README.md) is **self-contained (zero external dependencies)** and verified with a 64-byte binary parity test:

- **C11 / C++17:** [`sdk/c/lh_client.h`](sdk/c/lh_client.h) *(header-only, POSIX + WinSock2)*
- **C# (.NET / Unity Mono & IL2CPP):** [`sdk/csharp/LhClient.cs`](sdk/csharp/LhClient.cs) *(zero-alloc hot path, Dual-Transport SHM + UDP)*
- **Java 17+ (Fabric / Minecraft / Android):** [`sdk/java/LhClient.java`](sdk/java/LhClient.java) *(non-blocking `DatagramChannel`, Little-Endian `ByteBuffer`)*
- **Android APK (`LoomBindService`):** [`sdk/android/LoomServiceBinder.java`](sdk/android/LoomServiceBinder.java) *(OOM protection + automatic `game_id`)*
- **Python 3 (stdlib):** [`sdk/python/lh_client.py`](sdk/python/lh_client.py)
- **Lua / LuaJIT FFI (e.g., UEVR):** [`sdk/lua/lh_client.lua`](sdk/lua/lh_client.lua)

---

## Runnable Examples (`examples/`)

1. [`examples/01-minimal-c`](examples/01-minimal-c/README.md) - minimal C11 example + `--self-test` loopback UDP
2. [`examples/02-fps-shooter-cpp`](examples/02-fps-shooter-cpp/README.md) - realistic FPS core in C++17 (weapon classes, headshot, flashbang, debouncers, post-mortem suppression)
3. [`examples/03-unity-csharp`](examples/03-unity-csharp/README.md) - .NET 8 project + complete Unity Harmony/BepInEx/MelonLoader template + JNI fallback
4. [`examples/04-java-fabric`](examples/04-java-fabric/README.md) - Java 17 example (Minecraft projection) + Fabric client template
5. [`examples/05-python-telemetry`](examples/05-python-telemetry/README.md) - external telemetry bridge in Python 3
6. [`examples/06-lua-uevr`](examples/06-lua-uevr/README.md) - LuaJIT FFI example (64 B parity verification + Unreal Engine LH Z-up projection)
7. [`examples/07-lhfx-override-pack`](examples/07-lhfx-override-pack/README.md) - sample `.lhfx` v1.1 files (multi-zone override, directional live-inherit override, and mute override) and `manifest.json`
8. [`examples/08-manifests`](examples/08-manifests/README.md) - 5 ready-to-use `librehaptics-mod.json` templates (APK, SAF, Scotland2 `.so`, `in_game_mod_manager`, PC/Steam Proton) + GitHub Actions release workflow

---

## Developer Tools (`tools/`)

- [`tools/lh_udp_sniffer.py`](tools/lh_udp_sniffer.py) - live UDP `19800` sniffer decoding all 64 bytes, rendering an ASCII chest/back map, and flagging common modder mistakes.
- [`tools/lh_hash.py`](tools/lh_hash.py) - canonical 32-bit `FNV-1a` hash calculator with built-in test vector verification.
- [`tools/lh_validate_manifest.py`](tools/lh_validate_manifest.py) - validator for `librehaptics-mod.json` (Schema v3) and `.lhfx` v1.1 files.
- [`tools/verify_all.sh`](tools/verify_all.sh) - compiles and runs all examples (C, C++, C#, Java, Python, LuaJIT), verifies **byte-for-byte parity** across all 6 languages, and validates JSON files and Markdown links.

```bash
./tools/verify_all.sh
```

---

## Production Reference Repositories

- **Runtime and Catalog:** [LibreHaptics](https://github.com/LibreHaptics/LibreHaptics) | [LibreHaptics-Catalog](https://github.com/LibreHaptics/LibreHaptics-Catalog)
- **Open-Source C/C++ Ports (Meta Quest):** `standalone-CSVR`, `standalone-Lambda1VR`, `standalone-Doom3Quest`, `standalone-PreyVR`, `standalone-JKXR`, `standalone-GT2VR`
- **Multi-Platform & PC Mods:** `mod-BladeAndSorcery` (C# Unity PCVR/Nomad), `mod-Minecraft` (Java Fabric QuestCraft/Vivecraft), `standalone-BeatSaber` (C++ Quest Scotland2), `pc-HL2VR` (32-bit Source Engine addon + 3-tier SHM/UDP), `pc-CS2` (standalone GSI bridge; also built into Desktop Player)

---

## License and Disclaimer

This repository (documentation, examples, tools, and all single-file clients in `sdk/`) is dual-licensed under **[MIT](LICENSE-MIT)** or **[Apache-2.0](LICENSE-APACHE)** (at your option).

> **Game & Mod Licensing Note:** The main **LibreHaptics** application itself is licensed under `AGPL-3.0-only` (with additional Section 7 attribution, origin, and trademark terms in its `NOTICE`), whereas games and mods that communicate with LibreHaptics over its local IPC boundary (64-byte UDP packets on `127.0.0.1:19800` or 128 KB Shared Memory) using the `MIT OR Apache-2.0` files in `sdk/` are separate programs and are **not** subject to AGPLv3. Open-source and commercial games and mods of any license may freely integrate LibreHaptics support.
>
> **Disclaimer:** LibreHaptics is an independent, open-source community project. It is not affiliated with, endorsed by, certified by, or officially connected in any way with bHaptics, TrueGear, OWO, Meta, Valve, or any other hardware or game manufacturer. All product names, brands, and trademarks are the property of their respective owners and are used solely for identification and interoperability purposes.
>
> **Hardware & EMS Safety:** You use this software and any connected haptic or Electrical Muscle Stimulation (EMS) hardware at your own risk. Always follow the hardware manufacturer's safety guidelines (do not use EMS if you have a pacemaker, implanted medical devices, heart conditions, epilepsy, or other medical contraindications).
