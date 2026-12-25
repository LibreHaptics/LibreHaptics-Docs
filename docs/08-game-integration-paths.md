# 08. Game Integration Paths

How you extract gameplay events depends entirely on the game's engine and platform. At the end of **every** path below, you always do the exact same thing: pack 64 bytes and send UDP to `127.0.0.1:19800` (or 3-tier Dual-Transport on Desktop: native Windows/Linux 128 KB SHM -> Steam Proton `Z:\dev\shm\librehaptics_loom_v1` -> non-blocking UDP).

---

## A. Native Open-Source C/C++ Ports (Android NDK / PC)

**Reference examples:** `standalone-CSVR` (GoldSrc), `standalone-Lambda1VR` (Xash3D), `standalone-Doom3Quest` (idTech 4), `standalone-PreyVR`, `standalone-JKXR` (OpenJK / Quake 3), `standalone-GT2VR` (Gran Turismo 2 VR sim racing).

*(For PC Source Engine games that support native addon plugins without replacing game binaries, see `pc-HL2VR`: a clean-room 32-bit Windows `IServerPluginCallbacks` addon DLL in `hlvr/addons/librehaptics.dll` + `librehaptics.vdf` with 3 manifests covering HL2VR Base, Ep1, and Ep2, and 3-tier Windows/Proton SHM + UDP transport.)*

### Recommended Architecture
1. **Avoid modifying engine/server submodules** when possible: hook on the client side (such as `libclient.so` or a native client addon) to preserve multiplayer compatibility and simplify upstream updates.
2. Copy [`sdk/c/lh_client.h`](../sdk/c/lh_client.h) into your game's source tree.
3. Isolate all haptic logic into **one pair of files** (`VrLibreHaptics.h` + `VrLibreHaptics.cpp`):
   - Functions like `LH_MyGame_ProcessDamage(...)` and `LH_MyGame_ProcessWeaponFire(...)` take **plain C / float parameters** (no engine headers!). That lets you compile and run unit tests with plain `g++` on PC in under a second.
   - Thin adapter functions (`LH_MyGame_OnDamageMsg(...)`) read engine structs and forward plain values to `Process*`.
4. On Android (Meta Quest), add [`sdk/android/LoomServiceBinder.java`](../sdk/android/LoomServiceBinder.java) to your main `Activity` and add `<queries>` to `AndroidManifest.xml` (see [Chapter 05](05-ipc-transport-and-android-quest.md#3-meta-quest--android-loombindservice-oom-protection--auto-packs)).
5. Expose diagnostic cvars and console commands (`lh_enable`, `lh_intensity`, `lh_host`, `lh_port`, `lh_debug`, `lh_status`, `lh_test <effect>`).

**Ready-to-copy example:** [`examples/02-fps-shooter-cpp/`](../examples/02-fps-shooter-cpp/README.md).

---

## B. Unity Mono and IL2CPP Games (C#)

**Reference examples:** `mod-BladeAndSorcery` (pure native ThunderRoad game SDK with **zero Harmony**, PCVR + Quest Nomad, 3-tier transport: Win/Proton SHM -> Socket UDP -> Quest IL2CPP `AndroidJavaObject`), and for games without a built-in mod API: **BepInEx** (PCVR), **MelonLoader** (PCVR), **LemonLoader** (Quest).

*(Packaging note for Meta Quest: on Horizon OS v63+, Android restricts SAF writes into `/sdcard/Android/data/`, so both `mod-BladeAndSorcery` and `mod-Minecraft` use `install.mode: "in_game_mod_manager"` on Quest while keeping one-click installation on Desktop PCVR.)*

### Getting Started
1. **Inspect game binaries:**
   - **Unity Mono:** open `*_Data/Managed/Assembly-CSharp.dll` in **ILSpy** or **dnSpyEx**.
   - **Unity IL2CPP:** dump metadata with **Il2CppDumper** (from `GameAssembly.dll` / `libil2cpp.so` + `global-metadata.dat`) and inspect `DummyDll/Assembly-CSharp.dll` in ILSpy.
2. Locate key gameplay methods: `TakeDamage`, `ApplyDamage`, `OnHit`, `Fire`, `Shoot`, `Reload`, `OnDeath`, `OnCollisionEnter`, `OnGrab`.
3. Copy [`sdk/csharp/LhClient.cs`](../sdk/csharp/LhClient.cs) into your mod project (no `unsafe` code required).
4. Split your mod into 2 layers:
   - `Protocol/` + `Spatial/` + `Synthesis/`: pure C# without `using UnityEngine` (fully unit-testable with xUnit/NUnit on PC).
   - `GameBridge/`: thin **Harmony** patches (`[HarmonyPostfix]`) or game SDK event listeners.
5. Call `lh.SendSetActiveGame("mod-MyUnityGame")` on startup.
6. For **Quest IL2CPP**, include the `AndroidJavaObject("java.net.DatagramSocket")` fallback in case managed code stripping removes `System.Net.Sockets`.

**Ready project + Harmony template:** [`examples/03-unity-csharp/`](../examples/03-unity-csharp/README.md).

---

## C. Quest Unity IL2CPP in Native C++ (Scotland2 / QPM)

**Reference example:** `standalone-BeatSaber` (Quest BS `1.45.3`, output `liblibrehaptics_beatsaber-*.so`).

For Quest games modded via **Scotland2** (such as *Beat Saber* or *Gorilla Tag*), mods are written in **C++20 + CMake + Android NDK** using `beatsaber-hook` (`MAKE_HOOK_MATCH`) and QPM (`qpm.json`):

1. Split your repository into **two folders**:
   - `core/`: `lh_client.h` + pure C++ core (`lh_mygame_core.hpp/.cpp`) with **zero** dependencies on `beatsaber-hook` or the Android NDK. Test it natively on Linux/PC!
   - `quest/`: thin `MAKE_HOOK_MATCH(...)` hooks, config, and optional BSML/UI settings.
2. In `late_load()`, initialize `lh_client`, call `lh_client_send_set_active_game(&ctx, "standalone-MyGame")`, and install hooks.
3. Inside hooks (`NoteWasCut`, `HitWall`, `Pause`, `LevelFailed`), call functions in `core/`. On pause or level end, send `lh_client_send_stop_by_hash` for any `Sustained` continuous effects!
4. Built `.so` libraries typically go to `/sdcard/ModData/<package>/Modloader/mods/`. See the ready manifest [`examples/08-manifests/scotland2-so.librehaptics-mod.json`](../examples/08-manifests/scotland2-so.librehaptics-mod.json).

---

## D. Java Games (Minecraft / QuestCraft / Vivecraft / Fabric)

**Reference example:** `mod-Minecraft` (runs on **QuestCraft standalone**, **PCVR Vivecraft**, and **desktop Fabric**, supporting Minecraft 1.20.1-1.21.11 via **Stonecutter**).

1. Copy [`sdk/java/LhClient.java`](../sdk/java/LhClient.java) (Java 17+, zero external dependencies, non-blocking `DatagramChannel`, `ByteOrder.LITTLE_ENDIAN` `ByteBuffer`).
2. Declare `"environment": "client"` in `fabric.mod.json` so the mod works on public multiplayer servers too.
3. In `ClientModInitializer.onInitializeClient()`, create `LhClient`, call `lh.sendSetActiveGame("mod-Minecraft")`, register `ClientTickEvents.END_CLIENT_TICK` (heartbeat, underwater oxygen, rain), and add lightweight **Mixins** for immediate events (directional damage, shield block, bow shot, explosion, lightning).
4. **Never use `synchronized` or blocking network calls on the client render thread**, and prefer calling `LhClient` from the client thread (`MinecraftClient.execute(...)`) so multi-call `beginBatch`/`add*`/`flushBatch` sequences do not interleave (individual send methods are synchronized internally in `sdk/java/LhClient.java`).
5. **Meta Quest packaging (`mod-Minecraft`):** On Horizon OS v63+, Android restricts SAF writes into `/sdcard/Android/data/com.qcxr.qcxr/...`, so `mod-Minecraft` uses `install.mode: "in_game_mod_manager"` (QuestCraft's built-in Modrinth manager or manual GitHub JAR) on Quest while offering one-click `.jar` installs on Desktop PCVR/Flat. For Android 13-14 paths where SAF is still permitted, LibreHaptics Player continues to support `"requiresSaf": true` in `librehaptics-mod.json` (see [Chapter 11](11-packaging-manifest-and-catalog.md)).

**Ready example + Fabric template:** [`examples/04-java-fabric/`](../examples/04-java-fabric/README.md).

---

## E. Lua Scripts (UEVR / LuaJIT FFI)

Ideal for **Unreal Engine 4 / 5 games played in VR via UEVR** (or any **LuaJIT FFI** environment on Windows or Linux):

1. Copy [`sdk/lua/lh_client.lua`](../sdk/lua/lh_client.lua) into your scripts directory.
2. The module uses `ffi.cdef` with strict `#pragma pack(push, 8)` and verifies `ffi.sizeof("LH_EventPacket") == 64` at load time.
3. Uses native non-blocking UDP with zero external libraries (`ws2_32` on Windows, `libc` on Linux).
4. Remember that Unreal Engine uses **centimeters** and a **left-handed `Z-up`** coordinate system (`+X` forward, `+Y` right). Use the exact formula from [Chapter 04](04-tcs-coordinates-and-3d-projection.md#62-unreal-engine-c--lua-uevr-left-handed-z-up-x-forward-y-right-centimeters).

**Runnable example (64 B parity + Unreal Engine projection):** [`examples/06-lua-uevr/`](../examples/06-lua-uevr/README.md).

---

## F. External Telemetry (Without Modifying Game Binaries)

Many games (including titles with **anti-cheat**, where DLL injection is strictly forbidden!) officially expose local telemetry:
- **HTTP Game State Integration (GSI):** e.g. *Counter-Strike 2* (`pc-CS2`), *Dota 2*.
- **UDP Telemetry:** racing and flight simulators (*Assetto Corsa*, *DiRT Rally*, *DCS World*, *MSFS*, *ETS2*).
- **Log / Journal APIs:** e.g. *Elite Dangerous* (Journal JSON).

> **Built-in CS2 GSI Bridge (`LibreHaptics Player Desktop v0.6.0`):** For *Counter-Strike 2*, Desktop Player already bundles a loopback HTTP GSI receiver (`Cs2GsiBridgeService` on `127.0.0.1:3000`, default auth token `LIBREHAPTICS_CS2_TOKEN`, enabled in *Settings -> Auto-start Counter-Strike 2 GSI bridge*). `pc-CS2` deploys `gamestate_integration_librehaptics.cfg` into `game/csgo/cfg` and also ships an optional standalone C# bridge (`LibreHaptics.Cs2Gsi`) using Dual-Transport 128 KB SHM + UDP `127.0.0.1:19800`.

For other telemetry-driven games, write a **small standalone bridge** (Python, C#, or C++) that:
1. Receives game state snapshots (JSON / UDP packets).
2. Diffs current state against the **previous snapshot** (`prevHealth - health = dmg`, `prevAmmo - ammo = shotsFired`, `flashed` spike, reset on new round).
3. Always **updates `prev*` variables at the end of every step** (a classic bug when forgotten!).
4. Sends 64-byte `LH_EventPacket` frames to `127.0.0.1:19800` (or Dual-Transport SHM + UDP on Desktop).

> **Anti-cheat safety:** Official telemetry APIs (GSI, Sim UDP) are 100% safe. **Never** inject DLLs or read process memory in games protected by VAC, EAC, BattlEye, or Vanguard!

**Ready Python example:** [`examples/05-python-telemetry/`](../examples/05-python-telemetry/README.md).

---

## G. Reverse Engineering Native PC Games *(advanced, single-player / no anti-cheat only)*

When an older native C/C++ game has no source code and no mod API:

1. **Binary reconnaissance:** inspect the `.exe` with **Detect It Easy (DiE)** or `dumpbin /headers` to verify **x86 (32-bit)** vs **x64 (64-bit)** (a mismatched DLL causes `0xc000007b`) and identify the engine (UE, Source, CryEngine, custom).
2. **Proxy DLL injection:** many games load `version.dll`, `dinput8.dll`, `dxgi.dll`, or `d3d11.dll` from the game directory before `System32`. Your proxy DLL forwards exports to the original DLL in `System32` and installs hooks from an initializer thread *(warning: never perform heavy initialization or network calls directly inside `DllMain` because of the Windows loader lock!)*. Note that on Linux/Proton, proxy DLLs also require Wine `DllOverrides` (see [Chapter 11](11-packaging-manifest-and-catalog.md)).
3. **Locating gameplay functions:**
   - **Cheat Engine:** find player HP -> *Find out what writes to this address* -> locate the damage function.
   - **Ghidra / IDA Free:** create a byte signature (AOB pattern) so the hook survives ASLR and minor patches.
   - **Unreal Engine (UE2.5-UE5):** gameplay events flow through the virtual dispatcher `UObject::ProcessEvent(UFunction*, void* Parms, void* Result)`.
4. **Hooking (MinHook / SafetyHook):** install a trampoline, call the original function, and send packets via `lh_client.h`. On **32-bit x86**, class methods (`__thiscall`) pass `this` in `ECX`; in MSVC, declare the detour as `__fastcall Hook(void* thisPtr, void* edxUnused, ...)`.
5. **Alternative: Existing Peripheral Proxy DLL (e.g. `ForceTubeVR_API_x64.dll`):** if a game already calls the ForceTube C-API in `UserLibs/`, you can drop in a thin wrapper DLL translating `Kick(power)` / `Rumble(power, time)` directly into `LH_EventPacket` (`WeaponRecoil`) packets.

---

**Previous:** [<- 07. `.lhfx` Effects and Overrides (`effect_hash`)](07-lhfx-effects-and-overrides.md) | **Next:** [09. Defensive Modding and Pitfalls ->](09-defensive-modding-and-pitfalls.md)
