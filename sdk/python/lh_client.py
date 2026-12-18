"""
LibreHaptics — jednoplikowy, nieblokujący klient UDP (ABI v1.1+, Python 3 stdlib)
Zero zewnętrznych zależności. Licencja: MIT OR Apache-2.0.
"""

from __future__ import annotations

import math
import socket
import struct
from enum import IntEnum, IntFlag

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 19800
PACKET_SIZE_BYTES = 64
MAX_BATCH_PACKETS = 8
MAX_GAME_ID_BYTES = 24

FNV1A_OFFSET_BASIS = 2166136261
FNV1A_PRIME = 16777619

# Układ 64 bajtów Little-Endian dla wariantu C.1 (Parametric)
# 0x00: Q (8B), 0x08: I (4B), 0x0C: BBBB (4B), 0x10: HH (4B),
# 0x14: ffff (16B: x,y,z,spread), 0x24: fffff (20B: energy..decay),
# 0x38: B3x (4B: wave_shape + reserved[3]), 0x3C: I (4B: effect_hash)
_PARAMETRIC_STRUCT = struct.Struct("<QIBBBBHHffff fffff B3x I")
assert _PARAMETRIC_STRUCT.size == PACKET_SIZE_BYTES


class BusId(IntEnum):
    CRITICAL_IMPACT = 0
    WEAPON_RECOIL = 1
    ENVIRONMENT = 2
    PLAYER_VITALS = 3
    UI_FEEDBACK = 4


class PayloadType(IntEnum):
    PARAMETRIC = 0
    PCM_STREAM = 1
    LEGACY = 2
    CONTROL = 3


class ControlOp(IntEnum):
    NONE = 0
    SET_ACTIVE_GAME = 1
    STOP_BY_HASH = 2


class ZoneHint(IntEnum):
    TORSO = 0
    HEAD = 1
    ARM_LEFT = 2
    ARM_RIGHT = 3
    HAND_LEFT = 4
    HAND_RIGHT = 5
    FEET = 6


class WaveShape(IntEnum):
    SINE = 0
    TRIANGLE = 1
    SQUARE = 2
    NOISE = 3
    IMPULSE = 4


class Flags(IntFlag):
    NONE = 0
    ACTIVE_BRAKING = 1 << 0   # 0x0001
    BYPASS_LIMITER = 1 << 1   # 0x0002
    PENETRATION = 1 << 2      # 0x0004
    HEADSHOT = 1 << 3         # 0x0008
    PREFER_EMS = 1 << 4       # 0x0010
    SUPPRESS_EMS = 1 << 5     # 0x0020
    REPLACE_BY_HASH = 1 << 6  # 0x0040
    STOP_BY_HASH = 1 << 7     # 0x0080
    SUSTAINED = 1 << 8        # 0x0100
    SUPPRESS_VIBRO = 1 << 9   # 0x0200


def _clamp_finite(val: float, lo: float, hi: float, fallback: float) -> float:
    f = float(val)
    if not math.isfinite(f):
        return fallback
    if f < lo:
        return lo
    if f > hi:
        return hi
    return f


def fnv1a_32(effect_id: str | None) -> int:
    """Kanoniczny 32-bitowy hash FNV-1a (UTF-8, ASCII A..Z -> a..z).
    Wektory kontrolne: 'Flashlight' -> 0xE7060113, 'Shotgun2x' -> 0x850757E7.
    """
    if not effect_id:
        return 0
    h = FNV1A_OFFSET_BASIS
    for b in effect_id.encode("utf-8"):
        if 65 <= b <= 90:  # 'A'..'Z'
            b += 32
        h ^= b
        h = (h * FNV1A_PRIME) & 0xFFFFFFFF
    return h


def pack_parametric(
    *,
    x: float,
    y: float,
    z: float,
    spread_radius: float,
    energy: float,
    sharpness: float = 0.8,
    base_freq_hz: float = 120.0,
    freq_glide_hz: float = 0.0,
    decay_ms: float = 95.0,
    wave_shape: int = WaveShape.SINE,
    bus_id: int = BusId.CRITICAL_IMPACT,
    zone_hint: int = ZoneHint.TORSO,
    flags: int = Flags.NONE,
    effect_hash: int = 0,
    sequence_id: int = 0,
    target_display_time_ns: int = 0,
) -> bytes:
    """Buduje dokładnie 64-bajtowy pakiet Parametric (wariant C.1)."""
    px = float(x) if math.isfinite(x) else 0.0
    py = float(y) if math.isfinite(y) else 0.0
    pz = float(z) if math.isfinite(z) else 1.0
    return _PARAMETRIC_STRUCT.pack(
        int(target_display_time_ns) & 0xFFFFFFFFFFFFFFFF,
        int(sequence_id) & 0xFFFFFFFF,
        int(bus_id) & 0xFF,
        int(PayloadType.PARAMETRIC),
        int(zone_hint) & 0xFF,
        0,  # reserved_byte
        int(flags) & 0xFFFF,
        0,  # reserved_flags
        px,
        py,
        pz,
        _clamp_finite(spread_radius, 0.01, 2.50, 0.25),
        _clamp_finite(energy, 0.0, 2.0, 0.0),
        _clamp_finite(sharpness, 0.0, 1.0, 0.5),
        _clamp_finite(base_freq_hz, 5.0, 500.0, 120.0),
        _clamp_finite(freq_glide_hz, -450.0, 450.0, 0.0),
        _clamp_finite(decay_ms, 1.0, 10000.0, 95.0),
        int(wave_shape) & 0xFF,
        int(effect_hash) & 0xFFFFFFFF,
    )


def pack_set_active_game(game_id: str) -> bytes:
    """Buduje 64-bajtową ramkę kontrolną SetActiveGame (max 24 bajty UTF-8)."""
    buf = bytearray(PACKET_SIZE_BYTES)
    buf[0x0D] = int(PayloadType.CONTROL)
    buf[0x24] = int(ControlOp.SET_ACTIVE_GAME)
    if game_id:
        raw = game_id.strip().encode("utf-8")[:MAX_GAME_ID_BYTES]
        buf[0x28 : 0x28 + len(raw)] = raw
    return bytes(buf)


def pack_stop_by_hash(effect_hash: int, *, as_control: bool = True) -> bytes:
    """Buduje 64-bajtową ramkę zatrzymania głosów po effect_hash."""
    buf = bytearray(PACKET_SIZE_BYTES)
    if as_control:
        buf[0x0D] = int(PayloadType.CONTROL)
        buf[0x24] = int(ControlOp.STOP_BY_HASH)
    else:
        buf[0x0D] = int(PayloadType.PARAMETRIC)
        struct.pack_into("<H", buf, 0x10, int(Flags.STOP_BY_HASH))
    struct.pack_into("<I", buf, 0x3C, int(effect_hash) & 0xFFFFFFFF)
    return bytes(buf)


class LhClient:
    """Nieblokujący klient UDP LibreHaptics (zero wątków tła, cicha izolacja błędów)."""

    def __init__(self, host: str = DEFAULT_HOST, port: int = DEFAULT_PORT) -> None:
        self.dest = (host.strip() if host else DEFAULT_HOST, int(port) if port else DEFAULT_PORT)
        self._sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._sock.setblocking(False)
        self._next_seq = 1
        self.packets_sent = 0
        self.send_errors = 0

    def send_raw(self, payload: bytes) -> bool:
        if not payload or (len(payload) % PACKET_SIZE_BYTES) != 0:
            self.send_errors += 1
            return False
        try:
            sent = self._sock.sendto(payload, self.dest)
            if sent == len(payload):
                self.packets_sent += len(payload) // PACKET_SIZE_BYTES
                return True
        except OSError:
            pass
        self.send_errors += 1
        return False

    def send_batch(self, packets: list[bytes]) -> bool:
        if not packets:
            return False
        return self.send_raw(b"".join(packets[:MAX_BATCH_PACKETS]))

    def send_parametric(self, **kwargs) -> bool:
        if kwargs.get("sequence_id", 0) == 0:
            kwargs["sequence_id"] = self._next_seq
            self._next_seq = (self._next_seq + 1) & 0xFFFFFFFF
        return self.send_raw(pack_parametric(**kwargs))

    def send_set_active_game(self, game_id: str) -> bool:
        return self.send_raw(pack_set_active_game(game_id))

    def send_stop_by_hash(self, effect_hash: int, *, as_control: bool = True) -> bool:
        return self.send_raw(pack_stop_by_hash(effect_hash, as_control=as_control))

    def close(self) -> None:
        try:
            self._sock.close()
        except OSError:
            pass

    def __enter__(self) -> "LhClient":
        return self

    def __exit__(self, *args) -> None:
        self.close()
