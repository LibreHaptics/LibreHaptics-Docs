#!/usr/bin/env python3
"""
LibreHaptics local UDP 64-byte packet sniffer and validator (ABI v1.1+).
Lets you test mods on your PC without a VR headset or physical haptic vest.
Zero external dependencies (pure Python 3 stdlib).
License: MIT OR Apache-2.0
"""

from __future__ import annotations

import argparse
import datetime
import math
import socket
import struct
import sys
from pathlib import Path

SDK_DIR = Path(__file__).resolve().parent.parent / "sdk" / "python"
sys.path.insert(0, str(SDK_DIR))

from lh_client import (  # noqa: E402
    BusId,
    Flags,
    WaveShape,
    ZoneHint,
    fnv1a_32,
    pack_parametric,
    pack_penetration,
    pack_set_active_game,
    pack_stop_by_hash,
)

BUS_NAMES = {
    0: "CriticalImpact",
    1: "WeaponRecoil",
    2: "Environment",
    3: "PlayerVitals",
    4: "UiFeedback",
}
ZONE_NAMES = {
    0: "Torso",
    1: "Head",
    2: "ArmLeft",
    3: "ArmRight",
    4: "HandLeft",
    5: "HandRight",
    6: "Feet",
}
WAVE_NAMES = {
    0: "Sine",
    1: "Triangle",
    2: "Square",
    3: "Noise",
    4: "Impulse",
}
FLAG_BITS = [
    (0x0001, "ActiveBraking"),
    (0x0002, "BypassLimiter"),
    (0x0004, "Penetration"),
    (0x0008, "Headshot"),
    (0x0010, "PreferEms"),
    (0x0020, "SuppressEms"),
    (0x0040, "ReplaceByHash"),
    (0x0080, "StopByHash"),
    (0x0100, "Sustained"),
    (0x0200, "SuppressVibro"),
]

HEADER_STRUCT = struct.Struct("<QIBBBBHHffff")  # 36 B (0x00..0x23)
SYNTH_STRUCT = struct.Struct("<fffffBBBB I")    # 28 B (0x24..0x3F)
TRAJ_STRUCT = struct.Struct("<fffff8B")         # 28 B
PCM_STRUCT = struct.Struct("<IIHBB16B")         # 28 B


def format_flags(flags: int) -> str:
    active = [name for bit, name in FLAG_BITS if (flags & bit) != 0]
    unknown = flags & ~0x03FF
    if unknown:
        active.append(f"UNKNOWN=0x{unknown:04X}")
    return ", ".join(active) if active else "None"


def mini_ascii_torso(x: float, y: float, z: float, spread: float) -> str:
    """Renders a compact 5x4 front/back torso preview on one line."""
    if not (math.isfinite(x) and math.isfinite(y) and math.isfinite(z) and math.isfinite(spread)):
        return "FRONT [NaN]  BACK [NaN]"
    cols = (-0.75, -0.25, 0.25, 0.75)
    rows = (0.80, 0.40, 0.00, -0.40, -0.80)
    r_eff = max(0.25, min(2.50, spread))

    def render_face(face_z: float) -> str:
        # Simple estimate accounting for flanks (|z| < 0.45) and wrap-around (spread >= 1.0)
        parts = []
        side_ok = (face_z * z >= -0.05) or abs(z) < 0.45 or spread >= 1.0
        for ry in rows:
            line = ""
            for cx in cols:
                if not side_ok:
                    line += "."
                    continue
                d = math.sqrt((cx - x) ** 2 + (ry - y) ** 2)
                if d <= r_eff * 0.55:
                    line += "#"
                elif d <= r_eff:
                    line += "+"
                else:
                    line += "."
            parts.append(line)
        return "/".join(parts)

    return f"FRONT [{render_face(1.0)}]  BACK [{render_face(-1.0)}]"


def _check_ems_and_suppression_flags(flags: int, idx: int, warns: list[str]) -> None:
    pref = (flags & 0x0010) != 0
    supp = (flags & 0x0020) != 0
    supp_vibro = (flags & 0x0200) != 0
    if not pref and not supp:
        warns.append(f"pkt#{idx}: missing explicit PreferEms (0x10) or SuppressEms (0x20) flag")
    elif pref and supp:
        warns.append(f"pkt#{idx}: both PreferEms and SuppressEms are set (SuppressEms wins)")
    if supp and supp_vibro:
        warns.append(f"pkt#{idx}: both SuppressEms and SuppressVibro are set (hybrid output muted)")


def decode_packet(raw64: bytes, idx: int, hash_lookup: dict[int, str]) -> tuple[list[str], list[str]]:
    lines: list[str] = []
    warns: list[str] = []

    (
        target_ns,
        seq,
        bus_id,
        payload_type,
        zone_hint,
        rsv_byte,
        flags,
        rsv_flags,
        px,
        py,
        pz,
        spread,
    ) = HEADER_STRUCT.unpack_from(raw64, 0)

    if rsv_byte != 0:
        warns.append(f"pkt#{idx}: non-zero reserved_byte=0x{rsv_byte:02X}")
    if rsv_flags != 0:
        warns.append(f"pkt#{idx}: non-zero reserved_flags=0x{rsv_flags:04X}")
    if flags & ~0x03FF:
        warns.append(f"pkt#{idx}: reserved bits set in flags=0x{flags:04X}")

    ts_suffix = f"  ts={target_ns}ns" if target_ns != 0 else ""

    # Variant C.4: Control
    if payload_type == 3:
        op = raw64[0x24]
        if any(b != 0 for b in raw64[0x25:0x28]):
            warns.append(f"pkt#{idx}: non-zero control.reserved bytes at 0x25..0x27")
        if op == 1:
            raw_id = raw64[0x28:0x40].split(b"\x00", 1)[0]
            game_id = raw_id.decode("utf-8", errors="replace")
            lines.append(f'  #{idx} CONTROL  op=SetActiveGame(1)  game_id="{game_id}"{ts_suffix}')
            if not game_id.strip():
                warns.append(f"pkt#{idx}: empty game_id in Control.SetActiveGame")
            elif len(raw_id) == 24:
                warns.append(f"pkt#{idx}: game_id is exactly 24 B (verify it was not truncated)")
        elif op == 2:
            if any(b != 0 for b in raw64[0x28:0x3C]):
                warns.append(f"pkt#{idx}: non-zero padding in Control.StopByHash at 0x28..0x3B")
            eh = struct.unpack_from("<I", raw64, 0x3C)[0]
            if eh == 0:
                warns.append(f"pkt#{idx}: Control.StopByHash has effect_hash=0x00000000 (ignored by LoomMixer)")
            label = f' ("{hash_lookup[eh]}")' if eh in hash_lookup else ""
            lines.append(f"  #{idx} CONTROL  op=StopByHash(2)  hash=0x{eh:08X}{label}{ts_suffix}")
        else:
            lines.append(f"  #{idx} CONTROL  op=Unknown({op}){ts_suffix}")
            warns.append(f"pkt#{idx}: unknown LH_ControlOp={op}")
        return lines, warns

    if payload_type == 1:
        off, cnt, sr, bd, ch, *_ = PCM_STRUCT.unpack_from(raw64, 0x24)
        lines.append(f"  #{idx} PCM      seq={seq}  offset={off}  samples={cnt}  {sr}Hz {bd}-bit {ch}ch{ts_suffix}")
        warns.append(f"pkt#{idx}: PcmStream (payload_type=1) is ignored by Desktop Player v0.6.0")
        return lines, warns

    if payload_type not in (0, 2):
        lines.append(f"  #{idx} UNKNOWN  payload_type={payload_type} (safely ignored per Postel's Law){ts_suffix}")
        warns.append(f"pkt#{idx}: unknown payload_type={payload_type}")
        return lines, warns

    bus_str = f"{BUS_NAMES.get(bus_id, 'Unknown->Env')}({bus_id})"
    zone_str = f"{ZONE_NAMES.get(zone_hint, 'Unknown')}({zone_hint})"
    if bus_id >= 5:
        warns.append(f"pkt#{idx}: unknown bus_id={bus_id} (LoomMixer fallback -> Environment)")
    if zone_hint >= 7:
        warns.append(f"pkt#{idx}: unknown zone_hint={zone_hint} (expected 0..6)")

    # Variant C.2: Ballistic Trajectory (Penetration)
    if (flags & 0x0004) != 0 and payload_type == 0:
        ex, ey, ez, depth, exit_e, *tail8 = TRAJ_STRUCT.unpack_from(raw64, 0x24)
        for name, val in (
            ("entry_x", px),
            ("entry_y", py),
            ("entry_z", pz),
            ("spread", spread),
            ("exit_dir_x", ex),
            ("exit_dir_y", ey),
            ("exit_dir_z", ez),
            ("penetration_depth", depth),
            ("exit_energy", exit_e),
        ):
            if not math.isfinite(val):
                warns.append(f"pkt#{idx}: non-finite C.2 value {name}={val} (NaN/Inf!)")

        if math.isfinite(spread) and not (0.01 <= spread <= 2.50):
            warns.append(f"pkt#{idx}: spread_radius={spread:.3f} outside [0.01..2.50] m")

        if math.isfinite(ex) and math.isfinite(ey) and math.isfinite(ez):
            dir_len = math.sqrt(ex * ex + ey * ey + ez * ez)
            if not (0.05 <= dir_len <= 1.50):
                warns.append(
                    f"pkt#{idx}: C.2 exit_dir length={dir_len:.3f} outside [0.05..1.50] "
                    "(BallisticTrajectorySolver falls back to C.1)"
                )
        if math.isfinite(depth) and not (0.0 < depth <= 2.5):
            warns.append(
                f"pkt#{idx}: C.2 penetration_depth={depth:.3f} outside (0.0..2.5] "
                "(BallisticTrajectorySolver falls back to C.1)"
            )
        if math.isfinite(exit_e) and not (0.0 < exit_e <= 2.5):
            warns.append(
                f"pkt#{idx}: C.2 exit_energy={exit_e:.3f} outside (0.0..2.5] "
                "(BallisticTrajectorySolver falls back to C.1)"
            )
        if any(b != 0 for b in tail8):
            warns.append(
                f"pkt#{idx}: non-zero C.2 reserved bytes at 0x38..0x3F "
                "(BallisticTrajectorySolver rejects C.2 and falls back to C.1)"
            )

        _check_ems_and_suppression_flags(flags, idx, warns)

        lines.append(
            f"  #{idx} TRAJECT  seq={seq}  bus={bus_str}  zone={zone_str}  flags=0x{flags:04X} [{format_flags(flags)}]{ts_suffix}"
        )
        lines.append(
            f"              entry=({px:+.2f},{py:+.2f},{pz:+.2f})  spread={spread:.2f}m  "
            f"exit=({ex:+.2f},{ey:+.2f},{ez:+.2f})  depth={depth:.2f}  exitE={exit_e:.2f}"
        )
        if zone_hint == 0:
            lines.append(f"              {mini_ascii_torso(px, py, pz, spread)}")
        return lines, warns

    # Variant C.1: Parametric (or Legacy payload_type=2)
    energy, sharp, freq, glide, decay, wave, r0, r1, r2, eh = SYNTH_STRUCT.unpack_from(raw64, 0x24)
    if (r0 | r1 | r2) != 0:
        warns.append(f"pkt#{idx}: non-zero synth.reserved=[{r0},{r1},{r2}]")
    if wave >= 5:
        warns.append(f"pkt#{idx}: unknown wave_shape={wave} (expected 0..4)")

    is_stop_flag = (flags & 0x0080) != 0
    is_replace_flag = (flags & 0x0040) != 0
    for name, val in (
        ("x", px),
        ("y", py),
        ("z", pz),
        ("spread", spread),
        ("energy", energy),
        ("sharp", sharp),
        ("freq", freq),
        ("glide", glide),
        ("decay", decay),
    ):
        if not math.isfinite(val):
            warns.append(f"pkt#{idx}: non-finite value {name}={val} (NaN/Inf!)")

    if is_stop_flag and eh == 0:
        warns.append(f"pkt#{idx}: StopByHash flag set with effect_hash=0x00000000 (ignored by LoomMixer)")

    if not is_stop_flag:
        if is_replace_flag and eh == 0:
            warns.append(f"pkt#{idx}: ReplaceByHash flag set with effect_hash=0x00000000 (has no effect)")
        if math.isfinite(spread) and not (0.01 <= spread <= 2.50):
            warns.append(f"pkt#{idx}: spread_radius={spread:.3f} outside [0.01..2.50] m")
        if math.isfinite(energy) and (energy < 0.0 or energy > 2.0):
            warns.append(f"pkt#{idx}: energy={energy:.2f} outside recommended [0.0..2.0]")
        if math.isfinite(sharp) and not (0.0 <= sharp <= 1.0):
            warns.append(f"pkt#{idx}: attack_sharpness={sharp:.2f} outside [0.0..1.0]")
        if math.isfinite(freq) and not (5.0 <= freq <= 500.0):
            warns.append(f"pkt#{idx}: base_freq_hz={freq:.1f} outside [5.0..500.0] Hz")
        if math.isfinite(glide) and not (-450.0 <= glide <= 450.0):
            warns.append(f"pkt#{idx}: freq_glide_hz={glide:+.1f} outside [-450.0..+450.0] Hz")

        _check_ems_and_suppression_flags(flags, idx, warns)

        if math.isfinite(decay) and decay <= 0.0:
            warns.append(f"pkt#{idx}: invalid decay_ms={decay:.1f} ms (must be > 0)")
        elif math.isfinite(decay) and decay < 1.0:
            warns.append(f"pkt#{idx}: decay_ms={decay:.1f} ms < 1.0 ms (LoomLiteEngine fallback replaces with 60 ms)")
        elif math.isfinite(decay) and decay > 10000.0:
            warns.append(f"pkt#{idx}: decay_ms={decay:.1f} ms exceeds recommended max 10000 ms")
        elif zone_hint == 0 and math.isfinite(decay) and decay < 75.0:
            warns.append(f"pkt#{idx}: short decay_ms={decay:.1f} ms on Torso (TrueGear ERM recommends >= 92 ms)")

        if zone_hint == 0 and math.isfinite(px) and math.isfinite(py) and (abs(px) > 1.05 or abs(py) > 1.05):
            warns.append(
                f"pkt#{idx}: peripheral coordinates ({px:+.2f}, {py:+.2f}) sent with zone_hint=Torso(0) "
                "(use Head/Arm/Hand/Feet zone_hint)"
            )

    label = f' ("{hash_lookup[eh]}")' if eh in hash_lookup else ""
    wave_str = f"{WAVE_NAMES.get(wave, 'Unknown')}({wave})"
    tag = "LEGACY" if payload_type == 2 else "PARAM"
    lines.append(
        f"  #{idx} {tag:<7}  seq={seq}  bus={bus_str}  zone={zone_str}  flags=0x{flags:04X} [{format_flags(flags)}]{ts_suffix}"
    )
    if not is_stop_flag:
        lines.append(
            f"              pos=TCS({px:+.2f}, {py:+.2f}, {pz:+.2f})  spread={spread:.2f}m"
        )
        lines.append(
            f"              energy={energy:.2f}  sharp={sharp:.2f}  freq={freq:.1f}Hz (glide {glide:+.1f}Hz)  decay={decay:.1f}ms  wave={wave_str}"
        )
    lines.append(f"              hash=0x{eh:08X}{label}")
    if not is_stop_flag and zone_hint == 0:
        lines.append(f"              {mini_ascii_torso(px, py, pz, spread)}")
    return lines, warns


def run_self_test() -> int:
    lookup = {fnv1a_32("Flashlight"): "Flashlight", fnv1a_32("DamageBullet"): "DamageBullet"}

    # 1. Valid C.1 Parametric packet -> 0 warnings
    ok_pkt = pack_parametric(
        x=0.3, y=0.4, z=0.95, spread_radius=0.38, energy=0.9, sharpness=0.9,
        base_freq_hz=140.0, freq_glide_hz=-50.0, decay_ms=115.0, wave_shape=WaveShape.SINE,
        bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
        flags=Flags.ACTIVE_BRAKING | Flags.PREFER_EMS, effect_hash=fnv1a_32("DamageBullet"), sequence_id=1,
    )
    lines, warns = decode_packet(ok_pkt, 0, lookup)
    assert any("DamageBullet" in l for l in lines), lines
    assert any("FRONT [" in l for l in lines), lines
    assert not warns, f"Unexpected warnings: {warns}"

    # 2. Missing EMS flag + short Torso decay -> 2 warnings
    bad_pkt = pack_parametric(
        x=0.0, y=0.0, z=1.0, spread_radius=0.2, energy=0.8, decay_ms=35.0,
        bus_id=BusId.WEAPON_RECOIL, zone_hint=ZoneHint.TORSO, flags=Flags.NONE,
    )
    _, bad_warns = decode_packet(bad_pkt, 0, lookup)
    assert len(bad_warns) == 2, f"Expected 2 warnings, got: {bad_warns}"

    # 3. Peripheral coordinates with Torso zone_hint -> 1 warning
    mismatch_pkt = pack_parametric(
        x=1.40, y=0.35, z=0.25, spread_radius=0.30, energy=0.8, decay_ms=100.0,
        bus_id=BusId.WEAPON_RECOIL, zone_hint=ZoneHint.TORSO, flags=Flags.PREFER_EMS,
    )
    _, mismatch_warns = decode_packet(mismatch_pkt, 0, lookup)
    assert len(mismatch_warns) == 1, f"Expected 1 zone_hint mismatch warning, got: {mismatch_warns}"

    # 4. Valid C.2 Penetration packet -> 0 warnings
    pen_ok = pack_penetration(
        entry_x=0.25, entry_y=0.25, entry_z=1.0,
        exit_dir_x=0.0, exit_dir_y=0.0, exit_dir_z=-1.0,
        penetration_depth=0.75, exit_energy=1.0, spread_radius=0.25,
        bus_id=BusId.CRITICAL_IMPACT, zone_hint=ZoneHint.TORSO,
        flags=Flags.ACTIVE_BRAKING | Flags.PREFER_EMS, sequence_id=2,
    )
    pen_lines, pen_warns = decode_packet(pen_ok, 0, lookup)
    assert any("TRAJECT" in l for l in pen_lines) and not pen_warns, f"Unexpected C.2 warnings: {pen_warns}"

    # 5. Invalid C.2 Penetration packet (non-zero tail bytes + zero depth) -> warnings
    bad_pen = bytearray(pen_ok)
    struct.pack_into("<f", bad_pen, 0x30, 0.0)   # penetration_depth == 0
    struct.pack_into("<I", bad_pen, 0x3C, 0xDEADBEEF)  # non-zero 0x38..0x3F
    _, bad_pen_warns = decode_packet(bytes(bad_pen), 0, lookup)
    assert len(bad_pen_warns) >= 2, f"Expected >=2 C.2 warnings, got: {bad_pen_warns}"

    # 6. decay_ms < 1.0 fallback + ReplaceByHash with hash==0 + SuppressEms|SuppressVibro
    quirk_pkt = bytearray(pack_parametric(
        x=0.0, y=0.0, z=1.0, spread_radius=0.3, energy=0.8, decay_ms=1.0,
        bus_id=BusId.WEAPON_RECOIL, zone_hint=ZoneHint.ARM_RIGHT,
        flags=Flags.SUPPRESS_EMS | Flags.SUPPRESS_VIBRO | Flags.REPLACE_BY_HASH,
        effect_hash=0,
    ))
    # Bypass SDK clamping so we verify the sniffer warns on raw packets with decay_ms < 1.0
    struct.pack_into("<f", quirk_pkt, 0x34, 0.5)
    _, quirk_warns = decode_packet(bytes(quirk_pkt), 0, lookup)
    assert len(quirk_warns) == 3, f"Expected 3 quirk warnings, got: {quirk_warns}"

    # 6b. decay_ms == 1.0 is accepted cleanly (no fallback warning)
    ok_min_decay = pack_parametric(
        x=1.4, y=0.3, z=0.2, spread_radius=0.3, energy=0.8, decay_ms=1.0,
        bus_id=BusId.WEAPON_RECOIL, zone_hint=ZoneHint.ARM_RIGHT,
        flags=Flags.PREFER_EMS,
        effect_hash=0,
    )
    _, ok_min_decay_warns = decode_packet(ok_min_decay, 0, lookup)
    assert not ok_min_decay_warns, f"Expected 0 warnings for decay_ms=1.0, got: {ok_min_decay_warns}"

    # 7. Control frames: SetActiveGame + StopByHash (valid and hash==0)
    sg_lines, sg_warns = decode_packet(pack_set_active_game("standalone-CSVR"), 0, lookup)
    assert any("standalone-CSVR" in l for l in sg_lines) and not sg_warns
    st_lines, st_warns = decode_packet(pack_stop_by_hash(fnv1a_32("Flashlight")), 0, lookup)
    assert any("Flashlight" in l for l in st_lines) and not st_warns
    _, st0_warns = decode_packet(pack_stop_by_hash(0), 0, lookup)
    assert len(st0_warns) == 1, f"Expected hash==0 warning, got: {st0_warns}"

    print("[OK] lh_udp_sniffer.py self-test PASSED (C.1, C.2 Trajectory, C.4 Control, quirk checks)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="LibreHaptics UDP packet sniffer and validator (ABI v1.1+).")
    ap.add_argument("--bind", default="127.0.0.1", help="Bind address (e.g. 0.0.0.0 for LAN traffic from Quest)")
    ap.add_argument("--port", type=int, default=19800, help="UDP port (default: 19800)")
    ap.add_argument("--names", default="", help="Comma-separated effect names for FNV-1a hash lookup")
    ap.add_argument("--names-file", default="", help="Text file with effect names (1 per line)")
    ap.add_argument("--self-test", action="store_true", help="Run decoder self-test and exit")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    hash_lookup: dict[int, str] = {}
    if args.names:
        for n in args.names.split(","):
            n = n.strip()
            if n:
                hash_lookup[fnv1a_32(n)] = n
    if args.names_file:
        for line in Path(args.names_file).read_text(encoding="utf-8").splitlines():
            n = line.strip()
            if n and not n.startswith("#"):
                hash_lookup[fnv1a_32(n)] = n

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind((args.bind, args.port))
    print(f"LibreHaptics UDP Sniffer (ABI v1.1+) listening on {args.bind}:{args.port} (Ctrl+C to exit)")
    if hash_lookup:
        print(f"Loaded {len(hash_lookup)} effect name(s) for FNV-1a lookup.\n")

    try:
        while True:
            data, addr = sock.recvfrom(4096)
            ts = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
            count = len(data) // 64
            rem = len(data) % 64
            print(f"[{ts}] {addr[0]}:{addr[1]} -> {len(data)} B ({count} pkt)")
            if rem != 0:
                print(f"  WARN: datagram size ({len(data)} B) is not a multiple of 64 B (trailing {rem} B)!")
            for i in range(count):
                lines, warns = decode_packet(data[i * 64 : (i + 1) * 64], i, hash_lookup)
                for l in lines:
                    print(l)
                for w in warns:
                    print(f"  WARN: {w}")
            print()
    except KeyboardInterrupt:
        print("\nStopped.")
    finally:
        sock.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
