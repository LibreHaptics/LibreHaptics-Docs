# 05. IPC Transport, Linux/Proton, and Meta Quest (Android)

Your mod never talks directly to vest Bluetooth or Wi-Fi hardware. Instead, it delivers 64-byte `LH_EventPacket` frames to the local **LibreHaptics Player** process.

---

## 1. Primary Transport: Non-Blocking UDP (`127.0.0.1:19800`)

Works out of the box across Meta Quest (Horizon OS / Android), Linux (both native and Steam Proton), Windows, and macOS, with no special permissions required (Android allows `127.0.0.1` loopback even without special grants, though most games already declare `android.permission.INTERNET`).

> **Performance note:** On Linux (including games running under Steam Proton), local loopback UDP `127.0.0.1:19800` has a latency of roughly **20-80 µs**, compared to **7.5-35 ms** for vest BLE transmission. For standard `Parametric` events, UDP is never a bottleneck.

### Mandatory Requirements
1. **Non-blocking mode:**
   - POSIX (Linux / Android NDK / macOS): `fcntl(fd, F_SETFL, O_NONBLOCK)` + `MSG_DONTWAIT` flag on `sendto()`.
   - Windows (WinSock2): `ioctlsocket(sock, FIONBIO, &one)`.
   - C# (`System.Net.Sockets.Socket`): `socket.Blocking = false;` (use `Socket.SendTo` with a preallocated `byte[]`; avoid allocating `UdpClient.Send(new byte[...])` on the hot path!).
   - Java: `DatagramChannel.open()` + `channel.configureBlocking(false)`.
2. **Silent isolation when the Player is closed:** If nothing is listening on port `19800`, the kernel may return `ECONNREFUSED` / `EWOULDBLOCK` / `WSAECONNRESET`. **Swallow these errors silently** and never stall a game frame.
   > On Windows, use `sendto()` without `connect()` (or disable `SIO_UDP_CONNRESET`) to avoid spurious `ICMP Port Unreachable` errors.
3. **Configurable `host` and `port`:** Default to `127.0.0.1:19800`, but allow overriding via config, cvars (`lh_host` / `lh_port`), or environment variables (`LH_UDP_HOST` / `LH_UDP_PORT`). This is invaluable for LAN debugging with `tools/lh_udp_sniffer.py` on a PC.

---

## 2. Dual-Transport: 128 KB Shared Memory (Desktop Windows, Linux, and Planned Proton SHM)

`LibreHaptics Player Desktop` (Windows & Linux) exposes a **128 KB lock-free SPSC Shared Memory segment** for sub-microsecond transport, reverse device telemetry (`LH_DeviceTelemetry`, offset `0x1FF00`), and future `DirectPCM` streams (Track B, `0x10000`).

### Dual-Transport Resolution Order (Windows & Linux / Proton Mods)

Mods running on Desktop (native Windows, native Linux, or Steam Proton/Wine) probe transports in this order (lazily retrying SHM open every ~3 s if the Player starts after the game):

1. **Native OS Shared Memory (live today):**
   - **Windows:** `OpenFileMappingA("Local\\LH_SharedHapticInterface_v1")` *(the legacy name `Local\LibreHaptics_Loom_v1` is deprecated)*.
   - **Native Linux:** POSIX `shm_open("/librehaptics_loom_v1", O_RDWR, 0600)` + `mmap`.
2. **Linux Proton / Wine backing file (`Z:\dev\shm`, *(planned SDK / Linux update)*):**  
   For Windows binaries running under Steam Proton on Linux (where `OpenFileMappingA` stays private to the Wine prefix's `wineserver`), the planned Dual-Transport extension probes `LH_SHM_PATH` (optional env var override) or **`Z:\dev\shm\librehaptics_loom_v1`**:
   - Open the file with `CreateFileA(..., GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)` (in C#: Win32 P/Invoke or `FileStream` with `FileShare.ReadWrite | FileShare.Delete`).
   - Verify file size `>= 131072` bytes before creating the mapping (guards against races while the Player initializes the file).
   - Map via `CreateFileMappingA(hFile, NULL, PAGE_READWRITE, 0, 131072, NULL)` + `MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, 131072)`.
   - Wine maps this directly via Linux `mmap(..., MAP_SHARED, ...)` onto the host's `tmpfs` pages in RAM (`0600` permissions match because the Proton process runs under the same UID).
3. **Automatic UDP fallback (`127.0.0.1:19800`, live today):**  
   If SHM is unavailable (Android/Meta Quest where SELinux blocks `/dev/shm` between APKs, Proton builds prior to Step 2, or strict containers such as Snap that isolate `/dev/shm`), transparently send the exact same 64-byte packets over non-blocking UDP `127.0.0.1:19800`.

### Mandatory SHM Lifecycle & Safety Rules
- **Verify `magic_signature == 0x4D4F4F4C` (`'LOOM'`) on EVERY write, not only on initial open!**  
  When the Linux Player stops or restarts, `ShmEventReceiver` zeroes `magic_signature = 0` before unlinking `/dev/shm/librehaptics_loom_v1`. On POSIX, unlinking leaves the old inode mapped in the game process; checking `magic` on every write (~1 ns L1 cache read) lets the mod immediately unmap the stale inode, fall back to UDP, and re-open the fresh SHM file after ~3 s.
- **Store-release ordering:** Write the full 64-byte packet into slot `256 + (ring_head % ring_capacity) * 64`, execute a memory barrier (`MemoryBarrier()` / `memory_order_release`), and only then publish `ring_head + 1`.
- **Full-ring handling:** If `(ring_head - ring_tail) >= ring_capacity`, do not report false success; fall back to UDP (or increment `dropped_packets`).
- **Single-producer (SPSC) discipline:** If multiple threads inside your game mod can emit haptics concurrently, guard SHM writes with a lightweight client-side mutex (`lock` / `std::mutex`).

### 128 KB SHM Memory Map (`131 072 B`)

- **Windows:** `Local\LH_SharedHapticInterface_v1`
- **Linux / POSIX:** `/librehaptics_loom_v1` (`/dev/shm/librehaptics_loom_v1`; planned Proton path: `Z:\dev\shm\librehaptics_loom_v1`)

| Byte Range | Size | Structure | Description |
|---|---|---|---|
| `0x00000 .. 0x000FF` | 256 B | `LH_IPCHeader` | `protocol_version` (`0x00010000` across the append-only ABI v1.x family), `magic_signature` (`0x4D4F4F4C`), `ring_head`, `ring_tail`, `ring_capacity` (`1020`), `dropped_packets`, `pcm_write_head` |
| `0x00100 .. 0x0FFFF` | 65 280 B | `LH_EventPacket[1020]` | Lock-free SPSC ring: `slot = ring_head % ring_capacity`, write at `256 + slot * 64`, memory barrier, then increment `ring_head` |
| `0x10000 .. 0x1FEFF` | 65 280 B | `byte[65280]` | Track B circular PCM audio-haptic buffer (Direct VCM) |
| `0x1FF00 .. 0x1FFFF` | 256 B | `LH_DeviceTelemetry` | Reverse telemetry: `compositor_version`, `active_hardware_mask`, `mixer_saturation_pct`, `thermal_throttle_pct`, `battery_charge_pct`, `active_actuator_count`, `measured_ipc_latency_us`, `estimated_output_latency_ms` |

See [`sdk/csharp/LhClient.cs`](../sdk/csharp/LhClient.cs) for a reference Dual-Transport implementation in C# *(currently implements Windows named SHM + UDP fallback; Proton `Z:\dev\shm` and per-write `magic` checks are part of the upcoming Linux update)*.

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
    Note over Loom: Loads packs/standalone-MyGame<br/>UI displays [GAME: MyGame]<br/>OOM Priority = FOREGROUND
    Game->>Loom: UDP 127.0.0.1:19800 (64 B LH_EventPacket)
    Game->>Bind: unbindService() or process exit (Quit)
    Bind->>Loom: NotifyExternalGameUnbound()
    Note over Loom: Resets ActiveGameId = "*"<br/>[GAME:] badge disappears immediately
```

> **CRITICAL NOTE (`Player Lite v0.5.0+`):**  
> The public `bindService` endpoint is **`org.librehaptics.player.quest.LoomBindService`** (`android:exported="true"`), **NOT** `LoomForegroundService` (which is `android:exported="false"` to block unauthorized `startService` calls on Android 14).  
> Always target action **`org.librehaptics.player.quest.BIND_LOOM_SERVICE`** with package `org.librehaptics.player.quest` (and `ComponentName` pointing to `LoomBindService`).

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

Mods loaded into an existing game (Minecraft Fabric `.jar`, Beat Saber `.so`, Unity DLL) do not need `bindService()`. Simply send **one 64-byte UDP control frame `Control.SetActiveGame`** when your mod initializes (and optionally when entering a level/world):

```c
lh_client_send_set_active_game(&g_lh, "mod-MyGame"); // max 24 UTF-8 bytes!
```

Player Lite detects the game, switches to `packs/mod-MyGame`, and clears the active game automatically once the player returns to the UI and no packets arrive for >= 2.5 s.

---

## 4. Unity IL2CPP Pitfall on Meta Quest (`AndroidJavaObject` Fallback)

In some Meta Quest Unity games compiled with **IL2CPP** (such as *Blade & Sorcery: Nomad*), aggressive managed code stripping can remove or break parts of `System.Net.Sockets.Socket`, throwing an exception when creating a C# socket.

If you are writing a C# mod for a Quest IL2CPP game, include an **emergency JNI fallback** calling Java's native `java.net.DatagramSocket` via `UnityEngine.AndroidJavaObject` (with a preallocated `sbyte[]`, because JNI `byte[]` is signed). A complete, copy-paste-ready implementation is provided in [`examples/03-unity-csharp/UnityHarmonyTemplate.cs.example`](../examples/03-unity-csharp/UnityHarmonyTemplate.cs.example).

---

**Previous:** [<- 04. TCS Coordinates and 3D Projection](04-tcs-coordinates-and-3d-projection.md) | **Next:** [06. Designing Good Effects ->](06-designing-good-effects.md)
