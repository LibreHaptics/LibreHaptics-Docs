# Example 05: External Telemetry Bridge in Python 3

Demonstrates how to turn a **game state stream** (such as CS2 HTTP GSI or racing/flight simulator UDP telemetry) into 64-byte `LH_EventPacket` frames **without modifying game binaries** (100% anti-cheat safe).

Uses [`sdk/python/lh_client.py`](../../sdk/python/lh_client.py) (pure Python 3 standard library, zero external dependencies).

Pay attention to the `TelemetryTracker` pattern in `telemetry_bridge.py`: it tracks the previous `GameSnapshot` (`phase`, `health`, `armor`, `ammo`, `flashed`), **always updates `self._prev = cur` at the end of every step**, suppresses post-mortem cues once dead, and resets state on `"freezetime"`.

## Running

```bash
python3 examples/05-python-telemetry/telemetry_bridge.py --self-test
python3 examples/05-python-telemetry/telemetry_bridge.py --demo
python3 examples/05-python-telemetry/telemetry_bridge.py --parity-hex
python3 examples/05-python-telemetry/telemetry_bridge.py --penetration-hex
```
