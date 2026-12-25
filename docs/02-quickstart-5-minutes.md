# 02. 5-Minute Quickstart

You do not need a Meta Quest headset or a physical haptic vest to send and verify your first LibreHaptics packet. In this chapter you will run the local UDP sniffer, send a 64-byte pulse, and see how to observe live packets on Desktop and Meta Quest.

---

## Step 1: Start the Local UDP Sniffer (Terminal 1)

From the root directory of this repository, run:

```bash
python3 tools/lh_udp_sniffer.py --port 19800 --names DamageBullet,AK47,Flashlight
```

The sniffer listens on `127.0.0.1:19800` (the same port used by LibreHaptics Player), decodes every 64-byte `LH_EventPacket`, renders a simple ASCII map of the front and back vest grids, and **warns about common mistakes** (missing explicit EMS flags, `NaN` values, invalid datagram size, or `decay_ms` too short for ERM motors).

---

## Step 2: Send Your First Packet (Terminal 2)

Pick your language and run one of the commands below:

### Python 3 (fastest start)

```bash
python3 examples/05-python-telemetry/telemetry_bridge.py --demo
```

Or run a minimal 8-line script:

```python
import sys
sys.path.insert(0, "sdk/python")
from lh_client import LhClient, BusId, ZoneHint, Flags, WaveShape, fnv1a_32

with LhClient("127.0.0.1", 19800) as lh:
    lh.send_set_active_game("my-first-mod")
    lh.send_parametric(
        x=0.30, y=0.45, z=0.95, spread_radius=0.35,
        energy=0.90, sharpness=0.85, base_freq_hz=120.0, freq_glide_hz=-40.0,
        decay_ms=115.0, wave_shape=WaveShape.SINE,
        bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
        flags=Flags.ACTIVE_BRAKING | Flags.PREFER_EMS,
        effect_hash=fnv1a_32("DamageBullet"),
    )
```

### C11

```bash
gcc -std=c11 -Wall -Wextra -Werror -Isdk/c examples/01-minimal-c/main.c -lm -o /tmp/lh_min_c
/tmp/lh_min_c --demo
```

### C++17

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isdk/c examples/02-fps-shooter-cpp/fps_haptics_example.cpp -lm -o /tmp/lh_fps_cpp
/tmp/lh_fps_cpp --demo
```

### C# (.NET 8)

```bash
dotnet run --project examples/03-unity-csharp/LhUnityExample.csproj -- --demo
```

### Java 17

```bash
mkdir -p /tmp/lh_java
javac -d /tmp/lh_java sdk/java/LhClient.java examples/04-java-fabric/Main.java
java -cp /tmp/lh_java Main --demo
```

### LuaJIT (e.g., UEVR)

```bash
luajit examples/06-lua-uevr/uevr_example.lua --demo
```

---

## What You Will See in Terminal 1 (Sniffer)

```text
[13:20:01.104] 127.0.0.1:54312 -> 64 B (1 pkt)
  #0 CONTROL  op=SetActiveGame(1)  game_id="my-first-mod"

[13:20:01.105] 127.0.0.1:54312 -> 64 B (1 pkt)
  #0 PARAM    seq=1  bus=CriticalImpact(0)  zone=Torso(0)  flags=0x0011 [ActiveBraking, PreferEms]
              pos=TCS(+0.30, +0.45, +0.95)  spread=0.35m
              energy=0.90  sharp=0.85  freq=120.0Hz (glide -40.0Hz)  decay=115.0ms  wave=Sine(0)
              hash=0x848F7330 ("DamageBullet")
              FRONT [..../..#./..../..../....]  BACK [..../..../..../..../....]
```

> If no `WARN:` lines appear in the sniffer output, your packet is 100% valid structurally and semantically.

---

## Step 3: Live Preview on Desktop and Meta Quest

You can verify live motor output inside **LibreHaptics Player** even without a physical vest connected by switching to the **`DEBUG`** tab (the app opens on `MODS` by default) and watching **`LIVE MATRIX` (40 torso motors + 2 arm EMS channels)** and **`RECENT PACKETS (LAST 25)`**:

1. **Desktop PC (Linux native, Steam Proton, or Windows):**
   - Launch **LibreHaptics Player Desktop** and open the **`DEBUG`** tab. It listens locally on `127.0.0.1:19800` (and opens 128 KB SHM), so any of the Step 2 `--demo` commands immediately light up `LIVE MATRIX` and append entries to `RECENT PACKETS (LAST 25)`.
2. **Mod running on Meta Quest (with `LibreHaptics Player Lite`):**
   - For security, `UdpEventReceiver` inside Player Lite binds to `127.0.0.1:19800` by default, so any mod deployed onto the headset works immediately over local loopback with no Wi-Fi or firewall setup required.
   - *(Note: `adb forward` forwards TCP only, not UDP.)*
3. **Inspecting live traffic from a Meta Quest mod on your PC over Wi-Fi:**
   - Expose configurable `lh_host` and `lh_port` settings in your mod (default `127.0.0.1:19800`).
   - During debugging, point `lh_host` to `<YOUR_PC_LAN_IP>` and run `python3 tools/lh_udp_sniffer.py --bind 0.0.0.0 --port 19800` on your PC. You will see every packet sent by the game running on the Quest in real time.

---

## Verify All 6 Languages with One Command

```bash
./tools/verify_all.sh
```

This script compiles and executes all 6 languages (`gcc`, `g++`, `dotnet`, `javac`, `python3`, `luajit`) and confirms that **every single one outputs the exact same 64 bytes**.

---

**Previous:** [<- 01. Introduction and Architecture](01-introduction-and-architecture.md) | **Next:** [03. Binary Protocol ABI v1.1+ ->](03-binary-protocol-abi-v1-1.md)
