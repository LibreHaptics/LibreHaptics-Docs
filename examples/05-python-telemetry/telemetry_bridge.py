#!/usr/bin/env python3
"""
Przykład 05 — Zewnętrzny mostek telemetryczny (GSI / Sim UDP -> LibreHaptics) w Pythonie 3.
Tryby: --self-test | --demo | --parity-hex
Licencja: MIT OR Apache-2.0
"""

from __future__ import annotations

import argparse
import socket
import sys
from dataclasses import dataclass
from pathlib import Path

SDK_DIR = Path(__file__).resolve().parents[2] / "sdk" / "python"
sys.path.insert(0, str(SDK_DIR))

from lh_client import (  # noqa: E402
    BusId,
    ControlOp,
    Flags,
    LhClient,
    PayloadType,
    WaveShape,
    ZoneHint,
    fnv1a_32,
    pack_parametric,
)


@dataclass
class GameSnapshot:
    phase: str          # "freezetime", "live", "over"
    health: int
    armor: int
    ammo: int
    flashed: int        # 0..255
    weapon_tag: str = "AK47"


class TelemetryTracker:
    """Porównuje kolejne migawki stanu gry i emituje pakiety LibreHaptics."""

    def __init__(self, client: LhClient, game_id: str = "py-telemetry-demo") -> None:
        self.client = client
        self._prev: GameSnapshot | None = None
        self._is_dead = False
        self.client.send_set_active_game(game_id)

    def process(self, cur: GameSnapshot) -> None:
        if cur.phase == "freezetime" and (self._prev is None or self._prev.phase != "freezetime"):
            self._is_dead = False
            self._prev = cur
            return

        if self._prev is None:
            self._prev = cur
            return

        prev = self._prev

        # 1. Wystrzał (spadek amunicji tej samej broni)
        if not self._is_dead and cur.weapon_tag == prev.weapon_tag and 0 <= cur.ammo < prev.ammo:
            h = fnv1a_32(cur.weapon_tag)
            batch = [
                pack_parametric(
                    x=1.40, y=0.35, z=0.25, spread_radius=0.28,
                    energy=0.95, sharpness=0.92, base_freq_hz=88.0, freq_glide_hz=-38.0,
                    decay_ms=72.0, wave_shape=WaveShape.SINE,
                    bus_id=BusId.WEAPON_RECOIL, zone_hint=ZoneHint.ARM_RIGHT,
                    flags=Flags.ACTIVE_BRAKING | Flags.PREFER_EMS, effect_hash=h,
                ),
                pack_parametric(
                    x=0.48, y=0.58, z=0.92, spread_radius=0.82,
                    energy=0.92, sharpness=0.88, base_freq_hz=75.0, freq_glide_hz=-30.0,
                    decay_ms=120.0, wave_shape=WaveShape.SINE,
                    bus_id=BusId.WEAPON_RECOIL, zone_hint=ZoneHint.TORSO,
                    flags=Flags.SUPPRESS_EMS, effect_hash=h,
                ),
            ]
            self.client.send_batch(batch)

        # 2. Obrażenia / rozpad pancerza / śmierć
        if not self._is_dead and cur.health < prev.health:
            dmg = prev.health - cur.health
            energy = min(1.45, 0.45 + dmg / 45.0)
            self.client.send_parametric(
                x=0.0, y=0.25, z=1.0, spread_radius=0.45,
                energy=energy, sharpness=0.92, base_freq_hz=140.0, freq_glide_hz=-55.0,
                decay_ms=115.0, wave_shape=WaveShape.SINE,
                bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
                flags=Flags.ACTIVE_BRAKING | Flags.PREFER_EMS,
                effect_hash=fnv1a_32("DamageBullet"),
            )
            if prev.armor > 0 and cur.armor == 0:
                self.client.send_parametric(
                    x=0.0, y=0.20, z=0.0, spread_radius=1.15,
                    energy=1.15, sharpness=0.95, base_freq_hz=75.0, freq_glide_hz=-40.0,
                    decay_ms=190.0, wave_shape=WaveShape.NOISE,
                    bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
                    flags=Flags.SUPPRESS_EMS, effect_hash=fnv1a_32("KevlarBreak"),
                )
            if cur.health <= 0:
                self._is_dead = True
                self.client.send_parametric(
                    x=0.0, y=0.0, z=0.0, spread_radius=2.00,
                    energy=1.20, sharpness=0.40, base_freq_hz=35.0, freq_glide_hz=-20.0,
                    decay_ms=480.0, wave_shape=WaveShape.SINE,
                    bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
                    flags=Flags.BYPASS_LIMITER | Flags.SUPPRESS_EMS,
                    effect_hash=fnv1a_32("PlayerDeath"),
                )

        # 3. Flashbang (nagły skok oślepienia)
        if not self._is_dead and cur.flashed >= 180 and prev.flashed < 100:
            self.client.send_parametric(
                x=0.0, y=0.72, z=0.75, spread_radius=0.95,
                energy=0.80, sharpness=0.70, base_freq_hz=70.0, freq_glide_hz=-30.0,
                decay_ms=240.0, wave_shape=WaveShape.NOISE,
                bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
                flags=Flags.SUPPRESS_EMS, effect_hash=fnv1a_32("Flashbang"),
            )

        # ZAWSZE aktualizuj poprzedni stan na końcu iteracji!
        self._prev = cur


def build_parity_bytes() -> bytes:
    return pack_parametric(
        x=0.0, y=0.5, z=1.0, spread_radius=0.25,
        energy=1.0, sharpness=0.75, base_freq_hz=128.0, freq_glide_hz=-64.0,
        decay_ms=120.0, wave_shape=WaveShape.SINE,
        bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
        flags=Flags.ACTIVE_BRAKING | Flags.PREFER_EMS,
        effect_hash=fnv1a_32("Flashlight"),
        sequence_id=42,
    )


def run_self_test() -> int:
    assert fnv1a_32("") == 0
    assert fnv1a_32("Flashlight") == 0xE7060113
    assert fnv1a_32("Shotgun2x") == 0x850757E7
    assert len(build_parity_bytes()) == 64

    rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    rx.settimeout(1.0)
    rx.bind(("127.0.0.1", 0))
    port = rx.getsockname()[1]

    received: list[bytes] = []
    with LhClient("127.0.0.1", port) as client:
        tracker = TelemetryTracker(client, "py-test-game")
        tracker.process(GameSnapshot("live", 100, 50, 30, 0))
        tracker.process(GameSnapshot("live", 100, 50, 29, 0))   # strzał (batch 128 B)
        tracker.process(GameSnapshot("live", 60, 0, 29, 0))     # DamageBullet + KevlarBreak
        tracker.process(GameSnapshot("live", 60, 0, 29, 220))   # Flashbang
        tracker.process(GameSnapshot("live", 0, 0, 29, 220))    # DamageBullet + PlayerDeath
        tracker.process(GameSnapshot("live", -10, 0, 29, 220))  # post-mortem -> stłumione!

        for _ in range(7):
            received.append(rx.recv(1024))

    rx.close()
    assert received[0][0x0D] == PayloadType.CONTROL and received[0][0x24] == ControlOp.SET_ACTIVE_GAME
    assert len(received[1]) == 128  # 2-pakietowy strzał AK47
    assert all(len(d) % 64 == 0 for d in received)
    print(f"[OK] Python 3 self-test PASSED (7 datagramow, ABI=64B, port={port})")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--demo", action="store_true")
    ap.add_argument("--parity-hex", action="store_true")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=19800)
    args = ap.parse_args()

    if args.parity_hex:
        print(build_parity_bytes().hex())
        return 0
    if args.self_test:
        return run_self_test()

    with LhClient(args.host, args.port) as client:
        tracker = TelemetryTracker(client, "py-telemetry-demo")
        tracker.process(GameSnapshot("live", 100, 50, 30, 0))
        tracker.process(GameSnapshot("live", 100, 50, 29, 0))
        tracker.process(GameSnapshot("live", 65, 0, 29, 0))
        tracker.process(GameSnapshot("live", 65, 0, 29, 230))
        print(f"[Python demo] Wyslano {client.packets_sent} pakietow na {args.host}:{args.port}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
