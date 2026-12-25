# 09. Defensive Modding and Common Pitfalls

A VR game runs at **72 / 90 / 120 FPS** (total frame budget: `8.3-13.8 ms`). A haptic mod must be **invisible to frame pacing and immune to crashing the game**, even when `LibreHaptics Player` is not installed, is restarting, or when the game hands you `null` or `NaN`.

The rules below come directly from debugging real production VR mods.

---

## 1. Golden Architecture Rule: Separate `core` from `bridge`

```text
  [ Game (Unity / NDK / Fabric / Scotland2) ]
                      │  (thin hook: read values + null checks only)
                      ▼
  [ Core (pure logic: TCS, synthesis, debouncers, state) ]  <-- 100% testable on PC!
                      │
                      ▼
  [ Transport (lh_client: 64 B non-blocking UDP / SHM) ]
```

Never mix debouncer state, TCS projection math, and packet assembly directly inside `MAKE_HOOK_MATCH` or `[HarmonyPatch]` bodies. Keeping `core` engine-free lets you run hundreds of unit tests on PC in milliseconds instead of waiting 2 minutes for an APK build and putting on a headset.

---

## 2. Zero Background Threads

- **Legacy mistake:** spawning a `while (true)` background thread with `Thread.Sleep` or a `static ManualResetEvent` for heartbeat or continuous effects. On mod hot-reload (MelonLoader) or scene transitions, orphaned threads stay alive and double or triple haptic pulses.
- **Correct in LibreHaptics:** **zero background threads.**
  - Drive heartbeat (*lub-dub*) and periodic cues from a timer inside the game's existing frame/tick callback (`OnFrame(dt)` / `Update()` / `END_CLIENT_TICK`).
  - Drive continuous effects by refreshing every `30-50 ms` with `ReplaceByHash | Sustained`, and end them with `Control.StopByHash`.

---

## 3. Zero Hot-Path Allocations

- **C / C++:** allocate `LH_EventPacket pkt[8]` on the **stack**; zero `malloc`/`new`/`std::string` inside `ProcessWeaponFire` or `ProcessDamage`.
- **C#:** keep **one preallocated buffer** `byte[64 * 8]` inside the transport object (see `sdk/csharp/LhClient.cs`). Never do `new UdpClient()` or `new byte[64]` per hit; GC spikes in VR cause visible frame drops.
- **Java:** keep preallocated direct ByteBuffers (reuse with `clear()` / `flip()`, see `sdk/java/LhClient.java`), and keep multi-call batch sequences on the client thread to avoid interleaving.

---

## 4. Independent Debouncers (Never Share One Global Timer!)

- **Pitfall:** using one global `lastPickupTimeMs` for all inventory events. When a player in CS 1.6 buys armor, a rifle, and ammo in the same second (or picks up 3 items in Minecraft), a shared timer **drops 2 out of 3 events**.
- **Correct:** maintain a **separate monotonic timestamp per event category**:
  - `lastDamageMs` (e.g. `35-50 ms` for continuous damage like fire/acid, but **0 ms** for distinct bullets or sources),
  - `lastBuyMs`, `lastPickupArmorMs`, `lastPickupWeaponMs`, `lastPickupAmmoMs`, each independent,
  - `lastFootstepMs` (e.g. `220 ms`),
  - `lastLogErrorMs` (e.g. **`30 000 ms`**: never spam `logcat` or console logs when the Player is closed!).
- Always use a **monotonic clock** (`CLOCK_MONOTONIC`, `Stopwatch.GetTimestamp()`, `System.nanoTime()`), **not** wall-clock time (`time()`, `DateTime.Now`), which can jump on NTP sync or suspend/resume.

---

## 5. Local Player Filtering in Multiplayer

In multiplayer titles, hooks like `TakeDamage`, `FireWeapon`, or `PlaySound` frequently fire **for every player and bot on the server**.

- **Unity (Photon PUN / Mirror / Netcode):**
  ```csharp
  if (__instance == null || !__instance.IsLocalPlayer) return;
  ```
- **GoldSrc / Quake / FPS:** verify `entityIndex == localPlayerIndex` and ensure the player is **not in spectator mode**.
- **Minecraft (Fabric):** check `entity == MinecraftClient.getInstance().player`.

---

## 6. Post-Mortem Suppression and Lethal Hit Ordering

- When a hit is lethal (`hp <= 0`):
  1. Send the **damage impact packet** first (`DamageBullet`),
  2. Immediately follow it with **`PlayerDeath`** (`BypassLimiter | SuppressEms`, `pos = (0, 0, 0)`, `spread = 2.0`).
  3. Set `isDead = true` and **suppress** further `Damage*`, `Heartbeat`, and duplicate `PlayerDeath` cues (many engines fire `OnDeath` or `TakeDamage` 2-3 more times on the dead ragdoll!).
  4. Reset `isDead = false` on `RoundStart` or respawn (`hp > 0` after being dead).
- Send `Control.StopByHash` for all active continuous effects on **death, pause, main menu, and map/scene change**.

---

## 7. Guarding Against `NaN`, `Infinity`, and Zero Vectors

Game physics (ragdoll collisions, hits originating at the exact player position `hitPos == playerPos`, or dividing by `maxHp == 0`) regularly produce `NaN` or `Infinity`.

- Always check `len > 1e-4f` before computing `delta / len` (fallback: `(0, 0, 1)` or `(0, 0, 0)` for non-directional damage).
- Check `isfinite(v)` / `float.IsFinite(v)` for `energy`, `spread_radius`, `decay_ms`, and `entry_pos`.
- Clamp `spread_radius` to **`[0.01f .. 2.50f]`**, `energy` to **`[0.0f .. 2.0f]`**, and `attack_sharpness` to **`[0.0f .. 1.0f]`**.

---

## 8. Common Unity / IL2CPP Pitfalls

| Pitfall | Symptom | Defensive Pattern |
|---|---|---|
| **`Nullable<Vector3>.Value`** without `.HasValue` | `InvalidOperationException` crash in IL2CPP when damage has no hit point | Always use `if (hitOrigin.HasValue) ... else fallback` |
| **`Camera.main.transform`** during scene load / cutscene | `NullReferenceException` | `var cam = Camera.main; if (cam == null) { /* fallback or return */ }` |
| **No `try/catch` inside a Harmony hook** | An exception in your mod breaks game logic (e.g. player cannot pick up weapons) | Wrap the `Postfix` body in `try { ... } catch (Exception ex) { LogThrottled(ex); }` |
| **Destroyed Unity object (`fake null`)** | In Unity, `obj == null` differs from `obj is null` (a destroyed `UnityEngine.Object` is not C# `null`) | Always use Unity's `if (obj == null)` operator (never `obj is null` or `obj?.transform`) |
| **IL2CPP stripping `System.Net.Sockets`** on Quest | Exception on `new Socket(AddressFamily.InterNetwork, ...)` | Fallback via `AndroidJavaObject("java.net.DatagramSocket")` (see [Chapter 05](05-ipc-transport-and-android-quest.md#4-unity-il2cpp-pitfall-on-meta-quest-androidjavaobject-fallback)) |
| **No `float.IsFinite` in older `.NET 4.7.2`** | Compilation error in Unity | Use `!float.IsNaN(v) && !float.IsInfinity(v)` (as done in `sdk/csharp/LhClient.cs`) |

---

## 9. `Sustained` Effect Pitfalls (`100 ms` Watchdog)

If you send a packet with `LH_FLAG_SUSTAINED` and fail to send another refresh frame within **`100 ms`**, `SafetyGuard` rightly assumes the mod stalled and **zeroes ALL actuator gains and disables EMS across ALL connected hardware bridges on every tick** (silencing concurrent one-shot effects too!) until either a fresh packet arrives (`NotifyPacketReceived`) or all sustained voices expire.
- Refresh `Sustained` effects every **30-50 ms** (20-33 Hz, giving a comfortable margin below `100 ms`).
- **Always** send `Control.StopByHash` as soon as the continuous action stops, pauses, or ends.
- **Do NOT** set `Sustained` on normal one-shot effects (gunshots, explosions, impacts, heartbeat). One-shot effects have a finite `decay_ms` and expire naturally on their own.

---

**Previous:** [<- 08. Game Integration Paths](08-game-integration-paths.md) | **Next:** [10. Testing and Debugging ->](10-testing-and-debugging.md)
