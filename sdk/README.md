# LibreHaptics Single-File Client SDKs (ABI v1.1+)

Every file in this directory is **self-contained (zero external dependencies)**, dual-licensed under **MIT or Apache-2.0**. All packet clients are verified by an automated binary parity test (`tools/verify_all.sh` verifies that **C11, C++17, C#, Java 17, Python 3, and LuaJIT** emit **identical 64-byte C.1 Parametric and C.2 Penetration packets**).

Simply copy the single file for your language directly into your mod repository.

| Language / Runtime | File | Transport | Notes |
|---|---|---|---|
| **C11 / C++17** | [`c/lh_client.h`](c/lh_client.h) | Non-blocking UDP (POSIX + WinSock2) + optional 3-tier SHM (`-DLH_ENABLE_SHM`) | Header-only, zero heap allocations, compile-time layout asserts, C.1 Parametric & C.2 Penetration builders, auto-chunked batch sends, Windows/Proton/POSIX 128 KB SHM fallback |
| **C# (.NET / Unity)** | [`csharp/LhClient.cs`](csharp/LhClient.cs) | Dual-Transport: Windows / Proton / Linux 128 KB SHM -> UDP (+ optional JNI fallback) | Works on `.NET Framework 4.7.2+`, `.NET 6/8`, and Unity Mono / IL2CPP (no `unsafe` code), C.1 & C.2 builders, preallocated buffer, auto-chunked batch sends |
| **Java 17+** | [`java/LhClient.java`](java/LhClient.java) | Non-blocking `DatagramChannel` (UDP) | Thread-safe, `ByteOrder.LITTLE_ENDIAN`, separate single/batch direct `ByteBuffer`s, C.1 & C.2 builders (ideal for Minecraft Fabric / Vivecraft / QuestCraft) |
| **Android APK** | [`android/LoomServiceBinder.java`](android/LoomServiceBinder.java) | `bindService` -> `LoomBindService` | `ApplicationContext`-backed, handles `onBindingDied`/`onNullBinding`, OOM protection (`BIND_IMPORTANT`) + automatic `game_id` pack switching (`Player Lite v0.5.0+`) |
| **Python 3** | [`python/lh_client.py`](python/lh_client.py) | Non-blocking `socket` (UDP) | Pure Python standard library (`struct`, `socket`), C.1 & C.2 packers, auto-chunked batch sends with automatic `sequence_id` assignment |
| **Lua / LuaJIT FFI** | [`lua/lh_client.lua`](lua/lh_client.lua) | Non-blocking UDP (Windows `ws2_32` / POSIX `libc`) | Ideal for **UEVR** (Unreal Engine VR) scripts; reload-safe `ffi.cdef`, exact 32-bit FNV-1a via FFI `uint64_t`, C.1 & C.2 builders, single & auto-chunked `send_batch` |

## Common Features Across Packet Clients
- Full support for the **64-byte `LH_EventPacket`** layout (Little-Endian, `Pack = 8`): **C.1 Parametric**, **C.2 Ballistic Trajectory (`Penetration`)**, and **C.4 Control** frames.
- All **ABI v1.1+ flags (bits `0..9`)**: `ActiveBraking`, `BypassLimiter`, `Penetration`, `Headshot`, `PreferEms`, `SuppressEms`, `ReplaceByHash`, `StopByHash`, `Sustained`, and `SuppressVibro`.
- **`Control` frames (`payload_type = 3`)**: `SetActiveGame` (max 24 UTF-8 bytes) and canonical `StopByHash` (`control_op = 2`).
- Single `64 B` packet delivery and **multi-packet `N × 64 B` batch delivery** (auto-chunked to `<= 8` packets per datagram) across all 5 packet client files.
- Canonical **FNV-1a 32-bit** hash (UTF-8, ASCII `A..Z` -> `a..z`; test vectors: `"Flashlight" -> 0xE7060113`, `"Shotgun2x" -> 0x850757E7`, `"" -> 0`).
- Zero background threads and silent error isolation when LibreHaptics Player is not running.

## Further Reading
- [Binary Protocol ABI v1.1+ Specification](../docs/03-binary-protocol-abi-v1-1.md)
- [IPC Transport, Linux/Proton, and Meta Quest](../docs/05-ipc-transport-and-android-quest.md)
- [Main Modding Guide](../README.md)
