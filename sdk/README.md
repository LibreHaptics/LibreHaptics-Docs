# LibreHaptics Single-File Client SDKs (ABI v1.1+)

Every file in this directory is **self-contained (zero external dependencies)**, dual-licensed under **MIT or Apache-2.0**, and verified by an automated binary parity test (`tools/verify_all.sh` checks that all 6 languages emit **identical 64-byte packets**).

Simply copy the single file for your language directly into your mod repository.

| Language / Runtime | File | Transport | Notes |
|---|---|---|---|
| **C11 / C++17** | [`c/lh_client.h`](c/lh_client.h) | Non-blocking UDP (POSIX + WinSock2) | Header-only, zero heap allocations, compile-time `static_assert(64)`, single and batch sends |
| **C# (.NET / Unity)** | [`csharp/LhClient.cs`](csharp/LhClient.cs) | Dual-Transport: Windows 128 KB SHM -> UDP (+ optional JNI fallback) | Works on `.NET Framework 4.7.2+`, `.NET 6/8`, and Unity Mono / IL2CPP (no `unsafe` code), preallocated buffer, single and batch sends |
| **Java 17+** | [`java/LhClient.java`](java/LhClient.java) | Non-blocking `DatagramChannel` (UDP) | `ByteOrder.LITTLE_ENDIAN`, single-threaded reusable `ByteBuffer`, single and batch sends (ideal for Minecraft Fabric / Vivecraft / QuestCraft) |
| **Android APK** | [`android/LoomServiceBinder.java`](android/LoomServiceBinder.java) | `bindService` -> `LoomBindService` | OOM protection (`BIND_IMPORTANT`) + automatic `game_id` pack switching and cleanup on exit (`Player Lite v0.5.0+`) |
| **Python 3** | [`python/lh_client.py`](python/lh_client.py) | Non-blocking `socket` (UDP) | Pure Python standard library (`struct`, `socket`), single and batch sends |
| **Lua / LuaJIT FFI** | [`lua/lh_client.lua`](lua/lh_client.lua) | Non-blocking UDP (Windows `ws2_32` / Linux `libc`) | Ideal for **UEVR** (Unreal Engine VR) scripts; exact 32-bit FNV-1a via FFI `uint64_t`; currently sends single `64 B` packets |

## Common Features Across Packet Clients
- Full support for the **64-byte `LH_EventPacket`** layout (Little-Endian, `Pack = 8`).
- All **ABI v1.1+ flags (bits `0..9`)**: `ActiveBraking`, `BypassLimiter`, `Penetration`, `Headshot`, `PreferEms`, `SuppressEms`, `ReplaceByHash`, `StopByHash`, `Sustained`, and `SuppressVibro`.
- **`Control` frames (`payload_type = 3`)**: `SetActiveGame` (max 24 UTF-8 bytes) and canonical `StopByHash` (`control_op = 2`).
- Single `64 B` packet delivery in all clients, plus **multi-packet `N × 64 B` batch delivery** (`N <= 8` recommended) in C, C#, Java, and Python.
- Canonical **FNV-1a 32-bit** hash (UTF-8, ASCII `A..Z` -> `a..z`; test vectors: `"Flashlight" -> 0xE7060113`, `"Shotgun2x" -> 0x850757E7`, `"" -> 0`).
- Zero background threads and silent error isolation when LibreHaptics Player is not running.

## Further Reading
- [Binary Protocol ABI v1.1+ Specification](../docs/03-binary-protocol-abi-v1-1.md)
- [IPC Transport, Linux/Proton, and Meta Quest](../docs/05-ipc-transport-and-android-quest.md)
- [Main Modding Guide](../README.md)
