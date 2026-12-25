# 10. Testing and Debugging

Around **90% of a haptic mod can be verified automatically on your PC** before you ever sideload a build onto Meta Quest or put on a vest.

---

## 1. Haptic Mod Testing Pyramid

### Level 1: Binary ABI Contract (Compile Time / Startup)
Verify that the packet size and every key field offset match the specification exactly:
- `sizeof(LH_EventPacket) == 64`
- `offsetof(bus_id) == 12 (0x0C)`
- `offsetof(payload_type) == 13 (0x0D)`
- `offsetof(zone_hint) == 14 (0x0E)`
- `offsetof(flags) == 16 (0x10)`
- `offsetof(entry_pos) == 20 (0x14)`
- `offsetof(spread_radius) == 32 (0x20)`
- `offsetof(energy) == 36 (0x24)`
- `offsetof(decay_ms) == 52 (0x34)`
- `offsetof(wave_shape) == 56 (0x38)`
- `offsetof(effect_hash) == 60 (0x3C)`

In `sdk/c/lh_client.h`, these assertions are enforced at compile time (`_Static_assert` / `static_assert`).

### Level 2: FNV-1a Parity
Always test all three canonical vectors:
- `""` / `NULL` -> `0x00000000`
- `"Flashlight"` == `"flashlight"` == `"FLASHLIGHT"` -> **`0xE7060113`**
- `"Shotgun2x"` -> **`0x850757E7`**

### Level 3: TCS Geometry (3D Directions)
Test your projection function at least at `yaw = 0°` and `yaw = 90°`:
- Hit from **front** -> `x ~= 0`, `z ~= +1.0`
- Hit from **back** -> `x ~= 0`, `z ~= -1.0`
- Hit from **right** -> `x ~= +1.0`, `z ~= 0` *(NOT duplicated into 2 packets!)*
- Hit from **left** -> `x ~= -1.0`, `z ~= 0`
- `hitPos == playerPos` (zero delta) -> no `NaN`, safe fallback `(0, 0, 1)` or `(0, 0, 0)`.

### Level 4: UDP Loopback Test (No Player Required!)
Bind a local UDP socket in your test on **`127.0.0.1:0`** (letting the OS pick an ephemeral port), point your mod client at that port, trigger events in `core`, and assert on the received bytes:
- Datagram length is a multiple of `64 B`.
- Every `Parametric` packet explicitly sets `PreferEms` **or** `SuppressEms` (never both, never neither).
- All floats are finite (`isfinite`), `spread_radius ∈ [0.01 .. 2.50]`, `energy ∈ [0.0 .. 2.0]`.
- Weapon progression: `spread(Pistol) < spread(SMG) < spread(Rifle) < spread(Sniper/Shotgun)`, and weapon torso `decay_ms >= 92`.
- Multi-packet batches (2H recoil, `DamageHeadshot`, `Flashbang`) share one `effect_hash`.
- Lethal damage order: `DamageBullet` first, then `PlayerDeath`, followed by post-mortem suppression until `RoundStart`.
- Independent debouncers: 4 distinct pickup categories fired back-to-back emit all 4 packets.

*(Practical examples: [`examples/02-fps-shooter-cpp/fps_haptics_example.cpp`](../examples/02-fps-shooter-cpp/fps_haptics_example.cpp) and `standalone-CSVR/test_lh_csvr.cpp`, which runs 600+ assertions covering ABI, geometry, weapons, C.2 penetration, and Wave 6 invariants.)*

---

## 2. Using `tools/lh_udp_sniffer.py`

```bash
# Local listen (PC)
python3 tools/lh_udp_sniffer.py

# Listen on all interfaces (to receive packets from Meta Quest over Wi-Fi)
python3 tools/lh_udp_sniffer.py --bind 0.0.0.0 --port 19800

# Resolve effect_hash values back to human-readable names
python3 tools/lh_udp_sniffer.py --names DamageBullet,DamageHeadshot,Flashbang,AK47,M4A1,AWP,PlayerDeath

# Or load a list of names from a file (1 name per line)
python3 tools/lh_udp_sniffer.py --names-file tags.txt

# Run the built-in decoder self-test
python3 tools/lh_udp_sniffer.py --self-test
```

The sniffer automatically prints `WARN:` diagnostics for:
- datagram lengths not divisible by `64`,
- non-zero `reserved_*` fields or reserved flag bits (`flags & ~0x03FF`),
- `NaN` / `Infinity` float values,
- `spread_radius` outside `[0.01 .. 2.50]` or `energy` outside `[0.0 .. 2.0]`,
- missing explicit `PreferEms` / `SuppressEms` flags (or both set simultaneously),
- `decay_ms <= 0 ms`, or `decay_ms < 75 ms` on `Torso` (may feel weak on TrueGear ERM motors),
- peripheral coordinates (`|x| > 1.05` or `|y| > 1.05`) sent with `zone_hint = Torso (0)`,
- `Control` frame issues (non-zero `control.reserved` / `StopByHash` padding, `24 B` `game_id` truncation check, unknown `LH_ControlOp`),
- `bus_id >= 5` (falls back to `Environment`),
- unknown `payload_type > 3` (ignored per Postel's Law).

---

## 3. Recommended In-Game Diagnostic Commands

If your game has a developer console, *Mod Options* menu, or config file, exposing this set saves hours of debugging:

| Option / Command | Default | Purpose |
|---|---|---|
| `lh_enable` | `1` | Quickly toggle haptics off without uninstalling the mod |
| `lh_intensity` | `1.0` | Mod-side energy multiplier (`0.0 .. 2.0`) |
| `lh_host` | `127.0.0.1` | Target UDP host (point to your PC LAN IP to inspect with the sniffer) |
| `lh_port` | `19800` | Target UDP port |
| `lh_debug` | `0` | Log emitted packets (`hash=0x...`, `TCS(...)`) |
| `lh_status` | *(command)* | Print socket status, TX/error counters, active transport (`SHM`/`UDP`), `isDead` state |
| `lh_test <effect>` | *(command)* | Fire a single test cue on demand (`front`, `back`, `left`, `right`, `headshot`, `explosion`, `ak47`, ...) without finding an enemy |

---

## 4. Debugging on Real Meta Quest Hardware (`adb`)

### Inspect `:loom_service` and `LoomBindService` Binding State

```bash
adb shell dumpsys activity services org.librehaptics.player.quest
```

What to look for in the output:
- **`isForeground=true`**: the service is running and protected as a Foreground Service.
- While your bound APK game is running with `LoomServiceBinder`:
  ```text
  intent={act=org.librehaptics.player.quest.BIND_LOOM_SERVICE ...}
  hasBound=true
  ```
- After quitting the game:
  ```text
  hasBound=false doRebind=true
  ```
  *(The `GAME:` badge in Player Lite's top bar should disappear immediately.)*

### Live Logs (`adb logcat`)

```bash
adb logcat -s MyModTag:I LibreHapticsBinder:I AndroidRuntime:E
```

*(Note: `sdk/android/LoomServiceBinder.java` logs connection events under the tag `LibreHapticsBinder`.)*

### Built-In Diagnostics in LibreHaptics Player (`DEBUG` Tab)
Switch to the **`DEBUG`** tab in LibreHaptics Player (`MODS` | `ATH` | **`DEBUG`** | `SETTINGS` | `RELAY`) for live diagnostics on both Desktop and Meta Quest:
- **`IPC & ENGINE` card:** live adaptive clock mode/Hz, active voices, UDP port status, **128 KB SHM status & dropped packets** (Desktop), **BLE TX diagnostics** (writes, failures, timeouts, average ms), and **tracked game process** (Desktop).
- **`SAFETY & CONTROLS` card:** `SafetyGuard` clamp / anti-tetanus / watchdog counters, live estimated peak EMS charge (`µC / 25.0 µC`), Desktop Kill-Switch hotkey status, plus **`TEST PULSE`** and **`CLEAR LOGS`** buttons.
- **`PORT CONFLICTS DETECTED` banner:** automatically flags ingress port or IPC issues (e.g. if another process holds UDP `:19800` or if 128 KB SHM is unavailable).
- **`LIVE MATRIX` (2D Vest Matrix Preview):** visualizes all 40 torso motors (20 front + 20 back) and 2 arm EMS channels plus total packet count **even with no physical vest connected**. Clicking any torso motor or Left/Right Arm EMS bar fires a single-channel test pulse (`TestActuatorChannelCommand`).
- **`RECENT PACKETS (LAST 25)` & JSONL disk logging:** streams the last 25 decoded packets live and shows the exact `JSONL:` file path. Enable persistent disk logging under **`Settings -> SYSTEM & DSP CLOCK -> Save packet log to disk (JSONL)`**:
  - **Windows:** `%LOCALAPPDATA%\LibreHaptics\logs\packet_history.jsonl`
  - **Linux:** `${XDG_DATA_HOME:-~/.local/share}/LibreHaptics/logs/packet_history.jsonl`
  - **Meta Quest:** `/sdcard/Android/data/org.librehaptics.player.quest/files/packet_history.jsonl` (pull with `adb pull`)
  - Separately, whenever Audio-to-Haptics is active, ATH telemetry samples are written to `ath_telemetry.jsonl` in the same logs directory (independent of the packet log toggle).
- **`GAME:` badge in the top bar:** confirms that `LoomBindService`, `Control.SetActiveGame`, or Desktop `IProcessWatcher` properly identified your game (strips the `standalone-` prefix and uppercases the ID).

---

## 5. Troubleshooting (FAQ)

| Symptom | Most Common Cause | Fix |
|---|---|---|
| **Packets are sent, but Player counter stays at 0** | 1. Wrong host/port (`127.0.0.1:19800`).<br>2. Wrong packet size (`!= 64 B`).<br>3. Unity IL2CPP stripped `Socket`. | Verify `sizeof == 64`, test against `lh_udp_sniffer.py`, and add the `AndroidJavaObject("java.net.DatagramSocket")` fallback on Quest IL2CPP. |
| **Left and right are swapped** | Wrong handedness (`LH` vs `RH`) or flipped `right` sign. | Check the formula in [Chapter 04](04-tcs-coordinates-and-3d-projection.md#6-ready-to-use-conversions-for-4-engine-families) and add a 4-direction unit test. |
| **Back hit feels like a headshot when looking down** | Used the full HMD quaternion (`pitch`+`roll`) instead of horizontal `yaw`. | Flatten the HMD `forward` vector onto the horizontal plane (`y = 0` or `z = 0`) and normalize. |
| **TrueGear vest feels weak / flat while EMS feels strong** | `decay_ms` too short (`< 70 ms`) or `spread_radius` too small for ERM motors. | Raise torso `decay_ms >= 92 ms` (`DamageBullet >= 115 ms`), differentiate `spread_radius` (`0.36 .. 1.22 m`), and check `MIXER BUSES` sliders. |
| **`bindService()` returns `false` on Quest** | 1. Binding to `LoomForegroundService` (`exported="false"`).<br>2. Missing `<queries>` in `AndroidManifest.xml` (Android 11+). | Target `org.librehaptics.player.quest.BIND_LOOM_SERVICE` / `LoomBindService` and add `<queries>`. |
| **`GAME:` badge does not clear after closing the game** | Unbound Quest mod keeps sending background packets, or Desktop manifest is missing `executableNames`. | Use `LoomServiceBinder` for Quest APKs (clears in `OnUnbind`); for unbound Quest mods stop sending on exit (`v0.5.0+` clears after `2.5 s` on UI return); on Desktop declare `executableNames` in `librehaptics-mod.json` so `IProcessWatcher` clears on process exit. |
| **Custom `.lhfx` file does not override the effect** | Mismatched `effect_hash` (e.g. missing lowercase folding), wrong `packs/{gameId}` folder, or files added without reloading Settings. | Verify the hash with `python3 tools/lh_hash.py <Name>`, check `metadata.id`, confirm *Settings -> Active pack* is **`Auto (follow active game)`**, and click **SAVE & APPLY** (there is no live `FileSystemWatcher` hot-reload). |
| **A 2H weapon shot triggers `.lhfx` 3 times** | 3 packets were sent via 3 separate `sendto()` calls instead of one `192 B` batch (or used different hashes). | Send all layers of one event in **one UDP datagram** with the **same `effect_hash`**. |
| **`INSTALL_FAILED_UPDATE_INCOMPATIBLE` on `adb install`** | An existing APK is signed with a different key (e.g. SideQuest build). | Uninstall the old APK (`adb uninstall <pkg>`; `/sdcard/...` data like `/sdcard/xash` remains untouched) and reinstall. Set `requiresUninstallOnSignatureMismatch: true` in your manifest. |

---

## 6. Pre-Release Checklist

- [ ] `sizeof(LH_EventPacket) == 64` and all `reserved_*` fields are zeroed.
- [ ] FNV-1a vectors (`Flashlight -> 0xE7060113`, `Shotgun2x -> 0x850757E7`) pass tests.
- [ ] Every `Parametric` packet explicitly sets `PreferEms` **or** `SuppressEms`.
- [ ] TCS projection uses a pure torso cylinder (no flattening `Z` to `±1.0`, no duplicating side hits).
- [ ] Zero background threads, zero blocking I/O, zero log spam when the Player is closed.
- [ ] Local player filtering (multiplayer) and post-mortem suppression work properly.
- [ ] All `Sustained` effects emit `Control.StopByHash` on pause, death, and level exit.
- [ ] The mod reports its `game_id` (`LoomBindService` or `Control.SetActiveGame`, ideally `<= 24` chars).
- [ ] `README.md` lists all `effect_hash` tags (`metadata.id`) for `.lhfxpack` creators.
- [ ] `librehaptics-mod.json` passes `python3 tools/lh_validate_manifest.py` with zero errors.

---

**Previous:** [<- 09. Defensive Modding and Pitfalls](09-defensive-modding-and-pitfalls.md) | **Next:** [11. Packaging, `Schema v3` Manifest, and Catalog ->](11-packaging-manifest-and-catalog.md)
