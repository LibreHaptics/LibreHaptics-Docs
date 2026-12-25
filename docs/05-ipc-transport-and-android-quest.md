# 05. IPC Transport, Linux/Proton, and Meta Quest (Android)

Your mod never talks directly to vest Bluetooth or Wi-Fi hardware. Instead, it delivers 64-byte `LH_EventPacket` frames to the local **LibreHaptics Player** process.

---

## 1. Primary Transport: Non-Blocking UDP (`127.0.0.1:19800`)

Works out of the box across all supported LibreHaptics Player platforms - **Meta Quest (Horizon OS / Android 10-14)**, **Linux (native and Steam Proton)**, and **Windows** - with no special permissions required (Android allows `127.0.0.1` loopback even without special grants, though most games already declare `android.permission.INTERNET`). *(Note: there is currently no macOS Player runtime, though POSIX UDP examples can still target a remote sniffer.)*

> **Performance & security note:** On Linux (including games running under Steam Proton), local loopback UDP `127.0.0.1:19800` has a latency of roughly **20-80 µs**, compared to **7.5-35 ms** for vest BLE transmission. For security, `LoomRuntimeHost` binds `UdpEventReceiver` strictly to loopback **`127.0.0.1`** (default port `19800`, configurable via `PlayerConfig.LocalUdpEventPort`). LAN debugging works with `tools/lh_udp_sniffer.py --bind 0.0.0.0`, not directly into Player.

### Mandatory Requirements
1. **Non-blocking mode:**
   - POSIX (Linux / Android NDK): `fcntl(fd, F_SETFL, O_NONBLOCK)` + `MSG_DONTWAIT` flag on `sendto()`.
   - Windows (WinSock2): `ioctlsocket(sock, FIONBIO, &one)`.
   - C# (`System.Net.Sockets.Socket`): `socket.Blocking = false;` (use `Socket.SendTo` with a preallocated `byte[]`; avoid allocating `UdpClient.Send(new byte[...])` on the hot path!).
   - Java: `DatagramChannel.open()` + `channel.configureBlocking(false)`.
2. **Silent isolation when the Player is closed:** If nothing is listening on port `19800`, the kernel may return `ECONNREFUSED` / `EWOULDBLOCK` / `WSAECONNRESET`. **Swallow these errors silently** and never stall a game frame.
   > On Windows, use `sendto()` without `connect()` (and disable `SIO_UDP_CONNRESET`, `0x9800000C`) to avoid spurious `ICMP Port Unreachable` errors.
3. **Configurable `host` and `port`:** Default to `127.0.0.1:19800`, and allow mod users to override via config, cvars (`lh_host` / `lh_port`), or environment variables (`LH_UDP_HOST` / `LH_UDP_PORT` - recommended mod-level convention; note that the minimal reference SDKs in `sdk/` take `host`/`port` as explicit arguments and only read `LH_SHM_PATH` automatically).

---

## 2. Dual-Transport: 128 KB Shared Memory (Desktop Windows, Linux, and Proton)

`LibreHaptics Player Desktop` (Windows & Linux) exposes a **128 KB lock-free SPSC Shared Memory segment** (`LH_IpcConstants` in `LibreHaptics.Common`, enabled by default via `PlayerConfig.EnableSharedMemoryIpc = true`) for sub-microsecond transport, reverse device telemetry (`LH_DeviceTelemetry`, offset `0x1FF00`), and reserved `DirectPCM` space (`0x10000`).

### Dual-Transport Resolution Order (Windows & Linux / Proton Mods)

Mods running on Desktop (native Windows, native Linux, or Steam Proton/Wine) probe transports in this order (lazily retrying SHM open every ~3 s if the Player starts after the game):

1. **Native OS Shared Memory:**
   - **Windows:** `OpenFileMappingA("Local\\LH_SharedHapticInterface_v1")` *(the old `Local\LibreHaptics_Loom_v1` name has been removed; Player only creates `Local\LH_SharedHapticInterface_v1`)*.
   - **Native Linux:** Direct file `/dev/shm/librehaptics_loom_v1` (created by `ShmEventReceiver` with `0600` owner-only permissions and `FileShare.ReadWrite | FileShare.Delete`, or overridden on both Player and client via the `LH_SHM_PATH` environment variable). Clients open it via `open(shm_path, O_RDWR | O_NOFOLLOW)` + `fstat()` + `mmap(..., MAP_SHARED, ...)` (so `LH_SHM_PATH` overrides work cleanly and linking `-lrt` / `shm_open` is not required).
2. **Linux Proton / Wine backing file (`Z:\dev\shm`):**  
   For Windows binaries running under Steam Proton on Linux (where `OpenFileMappingA` stays private to the Wine prefix's `wineserver`), Dual-Transport clients probe `LH_SHM_PATH` (optional env var override) or **`Z:\dev\shm\librehaptics_loom_v1`**:
   - Open the file with `CreateFileA` / `CreateFileW(..., GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)`.
   - Verify file size `>= 131072` bytes before creating the mapping (guards against races while the Player initializes the file).
   - Map via `CreateFileMappingA(hFile, NULL, PAGE_READWRITE, 0, 131072, NULL)` + `MapViewOfFile(hMap, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 131072)`.
   - Wine maps this directly via Linux `mmap(..., MAP_SHARED, ...)` onto the host's `tmpfs` pages in RAM (`0600` permissions match because the Proton process runs under the same UID).
3. **Automatic UDP fallback (`127.0.0.1:19800`):**  
   If SHM is unavailable (Android/Meta Quest where SELinux blocks `/dev/shm` between APKs, or strict containers such as Snap that isolate `/dev/shm`), transparently send the exact same 64-byte packets over non-blocking UDP `127.0.0.1:19800`.

### Mandatory SHM Lifecycle, Safety Rules, and `v0.6.0` Hardening
- **Verify `magic_signature == 0x4D4F4F4C` (`'LOOM'`) on EVERY write, not only on initial open!**  
  When the Player stops or restarts on **both Windows and Linux**, `ShmEventReceiver.Stop()` zeroes `magic_signature = 0` before closing/unlinking. On POSIX, unlinking leaves the old inode mapped in the game process; on Windows, named mappings stay alive while any game holds a handle. Checking `magic` on every write (~1 ns L1 cache read) lets the mod immediately unmap the stale segment, fall back to UDP, and re-open the fresh SHM segment after ~3 s.
- **Exclusive receiver ownership locks (`v0.6.0`):** `ShmEventReceiver` prevents a second Player instance from clobbering an active channel using an exclusive `.lock` file on Linux (`/dev/shm/librehaptics_loom_v1.lock`, mode `0600`) and a named mutex on Windows (`Local\LH_ShmOwner_<sanitizedChannelName>`, e.g. `Local\LH_ShmOwner_Local_LH_SharedHapticInterface_v1`). Both the backing file and `.lock` file reject symlinks (`IOException`).
- **Safe startup & shutdown ordering (`v0.6.0`):** On start, `ShmEventReceiver` zeroes all 128 KB, writes `protocol_version`, `ring_head = 0`, `ring_tail = 0`, `ring_capacity = 1020`, executes a full memory barrier, and publishes `magic_signature = 0x4D4F4F4C` **last**. On stop, if the poll thread does not exit within `1500 ms`, deferred cleanup keeps the view mapped until the thread exits (preventing use-after-free).
- **Store-release ordering & non-power-of-two modulus:** `ring_capacity = 1020` is **not** a power of two - always compute `slot = ring_head % ring_capacity` (never bitmask `&`). Write the full 64-byte packet at `256 + slot * 64`, execute a release memory barrier, and only then publish `ring_head + count` (`uint32` wrapping arithmetic).
- **Full-ring handling & overrun recovery:** If `(uint32)(ring_head - ring_tail) >= ring_capacity` (or insufficient space for the batch), fall back to UDP rather than overwriting unread slots. On the consumer side, `ShmEventReceiver` drains up to `1020` packets per wake-up through `PacketBatchDispatcher` (so `.lhfx` deduplication applies to SHM batches too) and tracks consumer overruns in `dropped_packets`.
- **Single-producer (SPSC) discipline:** If multiple threads inside your game mod can emit haptics concurrently, guard SHM writes with a lightweight client-side mutex (`lock` / `std::mutex`).

### 128 KB SHM Memory Map (`131 072 B`)

- **Windows:** `Local\LH_SharedHapticInterface_v1`
- **Linux / POSIX:** `/dev/shm/librehaptics_loom_v1` (Proton path: `Z:\dev\shm\librehaptics_loom_v1`)

| Byte Range | Size | Structure | Description |
|---|---|---|---|
| `0x00000 .. 0x000FF` | 256 B | `LH_IPCHeader` | All `uint32` (`Pack = 8`): `+0x00 protocol_version` (`0x00010000`), `+0x04 magic_signature` (`0x4D4F4F4C`), `+0x08 ring_head`, `+0x0C ring_tail`, `+0x10 ring_capacity` (`1020`), `+0x14 dropped_packets`, `+0x18 pcm_write_head` |
| `0x00100 .. 0x0FFFF` | 65 280 B | `LH_EventPacket[1020]` | Lock-free SPSC ring: `slot = ring_head % ring_capacity`, write at `256 + slot * 64`, memory barrier, then increment `ring_head` |
| `0x10000 .. 0x1FEFF` | 65 280 B | `byte[65280]` | Track B circular PCM audio-haptic buffer (reserved for future Core VCM) |
| `0x1FF00 .. 0x1FFFF` | 256 B | `LH_DeviceTelemetry` | Reverse telemetry (updated ~20 Hz by Desktop runtime, `Pack = 8`): `+0x00 uint32 compositor_version` (`0x00010000`), `+0x04 uint32 active_hardware_mask` (`0x01` = bHaptics, `0x02` = OWO, `0x04` = TrueGear), `+0x08 uint8 mixer_saturation_pct` (`0..100`), `+0x09 uint8 thermal_throttle_pct` (`0` in `v0.6.0`), `+0x0A uint8 battery_charge_pct`, `+0x0B uint8 active_actuator_count`, `+0x0C float measured_ipc_latency_us` (`0.0` in `v0.6.0`), `+0x10 float estimated_output_latency_ms` |

See [`sdk/csharp/LhClient.cs`](../sdk/csharp/LhClient.cs) *(pass `enableWindowsShm: true`; defaults to `false`)* for the C# Windows, Proton, and native Linux POSIX Dual-Transport implementation, and [`sdk/c/lh_client.h`](../sdk/c/lh_client.h) *(compile with `-DLH_ENABLE_SHM`)* for the equivalent opt-in C11/C++17 header-only implementation (Windows named SHM -> Proton `LH_SHM_PATH` / `Z:\dev\shm\librehaptics_loom_v1` or POSIX `LH_SHM_PATH` / `/dev/shm/librehaptics_loom_v1` with per-write `magic` validation -> non-blocking UDP fallback).

---

## 3. Meta Quest / Android: `LoomBindService` (OOM Protection + Auto Packs!)

On Meta Quest (Android 10-14), the system *Low Memory Killer (OOM Killer)* aggressively terminates background processes during heavy VR titles. If you build a **custom game APK port** (e.g., Team Beef / SDL / OpenXR ports), **bind your main `Activity` to LibreHaptics via `bindService()`**.

### What This Gives You
1. **OOM Protection:** `Context.BIND_AUTO_CREATE | Context.BIND_IMPORTANT` elevates the entire `:loom_service` process to active game priority (`FOREGROUND_APP_ADJ`).
2. **Automatic `packs/{gameId}` Switching:** Passing `game_id` and `package_name` in the `Intent` makes Player Lite load your game's `.lhfxpack` automatically and display the `GAME: ...` badge in the top bar.
3. **Instant Cleanup on Exit:** When the player quits or force-closes the game from the Meta Quest menu, Android invokes `OnUnbind`, and Player Lite **immediately** clears the `GAME:` badge and resets to the default profile.

```mermaid
sequenceDiagram
    participant Game as Your Game APK (Activity)
    participant Bind as LoomBindService (:loom_service, exported=true)
    participant Loom as LoomForegroundService (:loom_service, exported=false)

    Game->>Bind: bindService(BIND_LOOM_SERVICE, game_id="standalone-MyGame")
    Bind->>Loom: NotifyExternalGameBound(intent)
    Note over Loom: Loads packs/standalone-MyGame<br/>UI displays [GAME: MYGAME]<br/>OOM Priority = FOREGROUND
    Game->>Loom: UDP 127.0.0.1:19800 (64 B LH_EventPacket)
    Game->>Bind: unbindService() or process exit (Quit)
    Bind->>Loom: NotifyExternalGameUnbound()
    Note over Loom: Resets ActiveGameId = "*"<br/>[GAME:] badge disappears immediately
```

> **CRITICAL NOTES (`Player Lite v0.5.0+`):**
> - The public `bindService` endpoint is **`org.librehaptics.player.quest.LoomBindService`** (`android:exported="true"`), **NOT** `LoomForegroundService` (which is `android:exported="false"` to block unauthorized `startService` calls on Android 14). Always target action **`org.librehaptics.player.quest.BIND_LOOM_SERVICE`** with package `org.librehaptics.player.quest` and `ComponentName` pointing to `LoomBindService`.
> - **No AIDL / Parcel framing:** `LoomBindService` returns an empty `Binder` stub solely for lifecycle binding and OOM priority. All haptic packets are still sent over UDP `127.0.0.1:19800`.
> - **Does not cold-start the DSP engine:** `OnBind` notifies the running `LoomForegroundService`; if Player Lite has not been started yet, the bind is cached as pending until the user opens Player Lite.
> - **Fallback `package_name` mapping:** If `game_id` is omitted from the `Intent`, `LoomForegroundService` maps known package IDs (`com.lvonasek.csvr` -> `standalone-CSVR`, `com.drbeef.lambda1vr` -> `standalone-Lambda1VR`, `com.drbeef.doom3quest` -> `standalone-Doom3Quest`, `com.drbeef.jkxr` -> `standalone-JKXR`, `com.drbeef.preyvr` -> `standalone-PreyVR`, `com.qcxr.qcxr` / `net.kdt.pojavlaunch.fire` -> `standalone-QuestCraft`) or uses the sanitized `package_name` (up to 128 chars). `OnUnbind` returns `true` so subsequent rebinds are handled cleanly in `OnRebind`. **Always pass an explicit `game_id` extra in the `Intent` (and/or send `Control.SetActiveGame`)**, because some mods use different package names or unified catalog IDs (for instance, `standalone-PreyVR` uses package `com.lvonasek.preyvr`, `mod-Minecraft` uses ID `mod-Minecraft`, and newer ports such as `standalone-GT2VR` are not in the fallback table).

### Step A: Add `<queries>` to Your Game's `AndroidManifest.xml` (Android 11+ / `targetSdk >= 30`)

Without this declaration, Android 11-14 hides `org.librehaptics.player.quest` from your app and `bindService()` silently returns `false`.

```xml
<manifest xmlns:android="http://schemas.android.com/apk/res/android">
    <queries>
        <package android:name="org.librehaptics.player.quest" />
        <intent>
            <action android:name="org.librehaptics.player.quest.BIND_LOOM_SERVICE" />
        </intent>
    </queries>
    ...
</manifest>
```

### Step B: Use the Ready Helper [`sdk/android/LoomServiceBinder.java`](../sdk/android/LoomServiceBinder.java)

```java
private final LoomServiceBinder loomBinder = new LoomServiceBinder("standalone-MyGame");

@Override
protected void onCreate(Bundle savedInstanceState) {
    super.onCreate(savedInstanceState);
    loomBinder.bind(this);
}

@Override
protected void onResume() {
    super.onResume();
    loomBinder.bind(this); // idempotent: no-op if already bound
}

@Override
protected void onDestroy() {
    loomBinder.unbind(this);
    super.onDestroy();
}
```

> **Why do we NOT call `unbind()` in `onPause()` / `onStop()`?**  
> When the player presses the Meta button to adjust a slider in Player Lite's *Settings*, the game enters `onStop()` while still alive in the background. Keeping the binding until `onDestroy()` (or process termination) preserves OOM protection and keeps the `GAME:` badge visible while paused.  
> Also make sure your `ServiceConnection` overrides **`onBindingDied(ComponentName)`** to reset the bound state so `onResume()` can cleanly rebind if Player Lite is updated or restarted mid-session.

### What If My Mod Does NOT Control the `Activity` (DLL / JAR / Scotland2 `.so`)?

Mods loaded into an existing game (Minecraft Fabric `.jar`, Beat Saber `.so`, Unity DLL) do not need `bindService()`. Simply send **one 64-byte UDP/SHM control frame `Control.SetActiveGame`** when your mod initializes (and optionally when entering a level/world):

```c
lh_client_send_set_active_game(&g_lh, "mod-MyGame"); // max 24 UTF-8 bytes!
```

- **On Meta Quest (`Player Lite`):** Player Lite switches to `packs/mod-MyGame` and clears the active game automatically once the user returns to the Player UI and no packets arrive for `>= 2.5 s`.
- **On Desktop (`Player PC`):** `WindowsProcessWatcher` / `LinuxProcessWatcher` automatically tracks known game executables from the catalog (`executableNames`), switching the active game profile on launch and resetting to `"*"` (stopping active voices) when the game process exits.

---

## 4. Unity IL2CPP Pitfall on Meta Quest (`AndroidJavaObject` Fallback)

In some Meta Quest Unity games compiled with **IL2CPP** (such as *Blade & Sorcery: Nomad*), aggressive managed code stripping can remove or break parts of `System.Net.Sockets.Socket`, throwing an exception when creating a C# socket.

If you are writing a C# mod for a Quest IL2CPP game, include an **emergency JNI fallback** calling Java's native `java.net.DatagramSocket` via `UnityEngine.AndroidJavaObject` (with a preallocated `sbyte[]`, because JNI `byte[]` is signed). A complete, copy-paste-ready implementation is provided in [`examples/03-unity-csharp/UnityHarmonyTemplate.cs.example`](../examples/03-unity-csharp/UnityHarmonyTemplate.cs.example).

---

## 5. Desktop Control Pipe, CLI Modes, and Built-In Telemetry Bridges

### Desktop CLI Flags & Local Control Pipe (`DesktopControlPipeServer`)
`LibreHaptics Player Desktop` (Linux & Windows) enforces single-instance execution via `{RuntimeDirectory}/librehaptics.lock` and exposes a local named pipe (`librehaptics-player-ctl-v1`, mapped to `\\.\pipe\librehaptics-player-ctl-v1` on Windows and `${TMPDIR:-/tmp}/CoreFxPipe_librehaptics-player-ctl-v1` on Linux):
- **CLI flags:** `--minimized` (start in system tray), `--headless` (run Loom + SHM/UDP ingress without GUI), `--estop` (send `ESTOP` to the running instance), `-h` / `--help`.
- **Line-delimited UTF-8 pipe commands:** `ESTOP` -> `OK` (triggers Kill-Switch), `SHOW` -> `OK` (brings GUI window forward), `QUIT` -> `OK` (clean shutdown), `PING` -> `PONG`.

### Reserved Loopback Ports & Telemetry Bridges
Native mods **always use ABI v1.1+ (`127.0.0.1:19800` / 128 KB SHM)**. The table below lists the loopback ports used by LibreHaptics Player (monitored for conflicts on the `DEBUG` tab):

| Server / Bridge | Transport & Port(s) | Scope | Purpose |
|---|---|---|---|
| **Native Loom Ingress** | UDP `127.0.0.1:19800` + 128 KB SHM | Quest & Desktop | Native ABI v1.1+ mods |
| **`Cs2GsiBridgeService`** | HTTP `127.0.0.1:3000` | Desktop only | Built-in Valve CS2 Game State Integration receiver (auto-started when `cs2` runs) |
| **LAN Wi-Fi Relay (`LanRelayProtocol`)** | UDP `19801` (relay), UDP `19802` (LAN discovery) | Quest & Desktop | Opt-in authenticated PC-to-Quest forwarding (4-digit PIN, configured in the `RELAY` tab) |

---

**Previous:** [<- 04. TCS Coordinates and 3D Projection](04-tcs-coordinates-and-3d-projection.md) | **Next:** [06. Designing Good Effects ->](06-designing-good-effects.md)
