#!/usr/bin/env bash
# LibreHaptics-Docs: automated verification of all 6 SDKs (including Android binder),
# examples, 64-byte ABI v1.1+ C.1 & C.2 binary parity, C & C# Linux SHM,
# Schema v3 manifests, .lhfx assets, negative validator checks, and Markdown links/anchors.
set -euo pipefail

export PYTHONDONTWRITEBYTECODE=1

STRICT_MODE=0
for arg in "$@"; do
    case "$arg" in
        --strict) STRICT_MODE=1 ;;
        -h|--help)
            echo "Usage: bash tools/verify_all.sh [--strict]"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 2
            ;;
    esac
done

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

# Canonical 64-byte C.1 Parametric parity vector (seq=42, Flashlight hash 0xE7060113)
EXPECTED_PARITY_HEX="00000000000000002a0000000000000011000000000000000000003f0000803f0000803e0000803f0000403f00000043000080c20000f04200000000130106e7"
# Canonical 64-byte C.2 Ballistic Penetration parity vector (seq=43, flags=0x0015, 0x38..0x3F==0)
EXPECTED_PENETRATION_HEX="00000000000000002b00000000000000150000000000803e0000803e0000803f0000803e0000000000000000000080bf0000403f0000803f0000000000000000"

VERIFIED_LANGS=0
SKIPPED_LANGS=0

check_hex() {
    local label="$1"
    local expected="$2"
    local actual="$3"
    if [[ "$actual" != "$expected" ]]; then
        echo "[FAIL] 64 B parity mismatch for $label!" >&2
        echo "  expected: $expected" >&2
        echo "  actual  : $actual" >&2
        exit 1
    fi
    echo "[OK]   Parity 64 B ($label): byte-for-byte match"
}

echo "=== [1/7] Python Tools (FNV-1a & UDP Sniffer) ==="
python3 -B "$ROOT_DIR/tools/lh_hash.py" --verify
python3 -B "$ROOT_DIR/tools/lh_udp_sniffer.py" --self-test

cat > "$TMP_DIR/test_shm.c" <<'EOF'
#define _POSIX_C_SOURCE 200809L
#include "lh_client.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>

int main(int argc, char **argv) {
    assert(argc >= 2);
    char path[512];
    int n = snprintf(path, sizeof(path), "%s/lh_sdk_c_shm_XXXXXX", argv[1]);
    assert(n > 0 && (size_t)n < sizeof(path));

    int fd = mkstemp(path);
    assert(fd >= 0);
    assert(ftruncate(fd, (off_t)LH_SHM_TOTAL_BYTES) == 0);
    void *map = mmap(NULL, LH_SHM_TOTAL_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    assert(map != MAP_FAILED);
    memset(map, 0, LH_SHM_TOTAL_BYTES);
    LH_IPCHeader *hdr = (LH_IPCHeader *)map;
    hdr->protocol_version = LH_SHM_PROTOCOL_VERSION;
    hdr->magic_signature = LH_SHM_MAGIC;
    hdr->ring_capacity = LH_SHM_RING_CAPACITY;

    int rx = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(rx >= 0);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(rx, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    socklen_t len = sizeof(addr);
    assert(getsockname(rx, (struct sockaddr *)&addr, &len) == 0);
    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(rx, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    /* Ephemeral port WITHOUT LH_SHM_PATH must NOT enable SHM */
    unsetenv("LH_SHM_PATH");
    LH_Client udp_only;
    assert(lh_client_init(&udp_only, "127.0.0.1", ntohs(addr.sin_port)));
    assert(!udp_only.shm_enabled && udp_only.shm_view == NULL);
    lh_client_shutdown(&udp_only);

    /* Ephemeral port WITH LH_SHM_PATH attaches to SHM cleanly */
    assert(setenv("LH_SHM_PATH", path, 1) == 0);
    LH_Client c;
    assert(lh_client_init(&c, "127.0.0.1", ntohs(addr.sin_port)));
    assert(c.shm_enabled && c.shm_view != NULL && c.shm_file_backed);

    LH_EventPacket pkt = lh_make_parametric(
        LH_BUS_CRITICAL_IMPACT, LH_ZONE_TORSO, LH_FLAG_PREFER_EMS,
        0.0f, 0.2f, 1.0f, 0.3f, 0.8f, 0.9f, 140.0f, -20.0f, 80.0f,
        LH_WAVE_IMPULSE, lh_fnv1a_hash("DamageBullet"));
    assert(lh_client_send(&c, pkt));
    assert(c.shm_tx_packets == 1u && hdr->ring_head == 1u);

    /* Full ring must fall back to UDP without overwriting unread slot 0 */
    hdr->ring_tail = 0u;
    hdr->ring_head = LH_SHM_RING_CAPACITY;
    assert(lh_client_send(&c, pkt));
    assert(c.shm_tx_packets == 1u && c.shm_view != NULL && hdr->ring_head == LH_SHM_RING_CAPACITY);
    uint8_t buf[128];
    assert(recv(rx, buf, sizeof(buf), 0) == 64);

    /* Zeroed magic must detach SHM and fall back to UDP */
    hdr->ring_tail = hdr->ring_head;
    __atomic_store_n(&hdr->magic_signature, 0u, __ATOMIC_RELEASE);
    assert(lh_client_send(&c, pkt));
    assert(c.shm_view == NULL);
    assert(recv(rx, buf, sizeof(buf), 0) == 64);

    lh_client_shutdown(&c);
    unsetenv("LH_SHM_PATH");
    munmap(map, LH_SHM_TOTAL_BYTES);
    unlink(path);
    close(rx);
#ifdef __cplusplus
    printf("[OK]   C++17 LH_ENABLE_SHM integration test PASSED\n");
#else
    printf("[OK]   C11 LH_ENABLE_SHM integration test PASSED\n");
#endif
    return 0;
}
EOF

echo ""
echo "=== [2/7] C11 (-Wall -Wextra -Werror) ==="
CC_BIN="$(command -v gcc || command -v clang || true)"
if [[ -n "$CC_BIN" ]]; then
    "$CC_BIN" -std=c11 -Wall -Wextra -Werror -O2 -I"$ROOT_DIR/sdk/c" \
        "$ROOT_DIR/examples/01-minimal-c/main.c" -lm -o "$TMP_DIR/lh_min_c"
    "$TMP_DIR/lh_min_c" --self-test
    check_hex "C11 C.1" "$EXPECTED_PARITY_HEX" "$("$TMP_DIR/lh_min_c" --parity-hex)"
    check_hex "C11 C.2" "$EXPECTED_PENETRATION_HEX" "$("$TMP_DIR/lh_min_c" --penetration-hex)"

    "$CC_BIN" -std=c11 -Wall -Wextra -Werror -O2 -DLH_ENABLE_SHM -I"$ROOT_DIR/sdk/c" \
        "$ROOT_DIR/examples/01-minimal-c/main.c" -lm -o "$TMP_DIR/lh_min_c_shm"
    LH_SHM_PATH="$TMP_DIR/nonexistent_c.shm" "$TMP_DIR/lh_min_c_shm" --self-test
    check_hex "C11+SHM C.1" "$EXPECTED_PARITY_HEX" "$(LH_SHM_PATH="$TMP_DIR/nonexistent_c.shm" "$TMP_DIR/lh_min_c_shm" --parity-hex)"
    check_hex "C11+SHM C.2" "$EXPECTED_PENETRATION_HEX" "$(LH_SHM_PATH="$TMP_DIR/nonexistent_c.shm" "$TMP_DIR/lh_min_c_shm" --penetration-hex)"

    "$CC_BIN" -std=c11 -Wall -Wextra -Werror -O2 -DLH_ENABLE_SHM -I"$ROOT_DIR/sdk/c" \
        "$TMP_DIR/test_shm.c" -lm -o "$TMP_DIR/test_shm_c"
    "$TMP_DIR/test_shm_c" "$TMP_DIR"
    VERIFIED_LANGS=$((VERIFIED_LANGS + 1))
else
    echo "[SKIP] gcc/clang not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [3/7] C++17 (-Wall -Wextra -Werror) ==="
CXX_BIN="$(command -v g++ || command -v clang++ || true)"
if [[ -n "$CXX_BIN" ]]; then
    "$CXX_BIN" -std=c++17 -Wall -Wextra -Werror -O2 -I"$ROOT_DIR/sdk/c" \
        "$ROOT_DIR/examples/02-fps-shooter-cpp/fps_haptics_example.cpp" -lm -o "$TMP_DIR/lh_fps_cpp"
    "$TMP_DIR/lh_fps_cpp" --self-test
    check_hex "C++17 C.1" "$EXPECTED_PARITY_HEX" "$("$TMP_DIR/lh_fps_cpp" --parity-hex)"
    check_hex "C++17 C.2" "$EXPECTED_PENETRATION_HEX" "$("$TMP_DIR/lh_fps_cpp" --penetration-hex)"

    "$CXX_BIN" -std=c++17 -Wall -Wextra -Werror -O2 -DLH_ENABLE_SHM -I"$ROOT_DIR/sdk/c" \
        "$ROOT_DIR/examples/02-fps-shooter-cpp/fps_haptics_example.cpp" -lm -o "$TMP_DIR/lh_fps_cpp_shm"
    LH_SHM_PATH="$TMP_DIR/nonexistent_cpp.shm" "$TMP_DIR/lh_fps_cpp_shm" --self-test
    check_hex "C++17+SHM C.1" "$EXPECTED_PARITY_HEX" "$(LH_SHM_PATH="$TMP_DIR/nonexistent_cpp.shm" "$TMP_DIR/lh_fps_cpp_shm" --parity-hex)"
    check_hex "C++17+SHM C.2" "$EXPECTED_PENETRATION_HEX" "$(LH_SHM_PATH="$TMP_DIR/nonexistent_cpp.shm" "$TMP_DIR/lh_fps_cpp_shm" --penetration-hex)"

    "$CXX_BIN" -std=c++17 -Wall -Wextra -Werror -O2 -DLH_ENABLE_SHM -I"$ROOT_DIR/sdk/c" \
        -x c++ "$TMP_DIR/test_shm.c" -lm -o "$TMP_DIR/test_shm_cpp"
    "$TMP_DIR/test_shm_cpp" "$TMP_DIR"
    VERIFIED_LANGS=$((VERIFIED_LANGS + 1))
else
    echo "[SKIP] g++/clang++ not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [4/7] C# / .NET 8 (isolated build + Linux POSIX SHM test in TMP_DIR) ==="
if command -v dotnet >/dev/null 2>&1; then
    mkdir -p "$TMP_DIR/repo/sdk/csharp" "$TMP_DIR/repo/examples/03-unity-csharp"
    cp "$ROOT_DIR/sdk/csharp/LhClient.cs" "$TMP_DIR/repo/sdk/csharp/"
    cp "$ROOT_DIR/examples/03-unity-csharp/LhUnityExample.csproj" \
       "$ROOT_DIR/examples/03-unity-csharp/Program.cs" \
       "$TMP_DIR/repo/examples/03-unity-csharp/"
    dotnet build "$TMP_DIR/repo/examples/03-unity-csharp/LhUnityExample.csproj" -c Release --nologo -v quiet
    CS_DLL="$TMP_DIR/repo/examples/03-unity-csharp/bin/Release/net8.0/LhUnityExample.dll"
    dotnet "$CS_DLL" --self-test
    check_hex "C# C.1" "$EXPECTED_PARITY_HEX" "$(dotnet "$CS_DLL" --parity-hex)"
    check_hex "C# C.2" "$EXPECTED_PENETRATION_HEX" "$(dotnet "$CS_DLL" --penetration-hex)"

    # Native Linux POSIX SHM integration test for C# LhClient
    mkdir -p "$TMP_DIR/cs_shm_test"
    cat > "$TMP_DIR/cs_shm_test/CsShmTest.csproj" <<EOF
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <OutputType>Exe</OutputType>
    <TargetFramework>net8.0</TargetFramework>
    <ImplicitUsings>disable</ImplicitUsings>
    <Nullable>disable</Nullable>
  </PropertyGroup>
  <ItemGroup>
    <Compile Include="$TMP_DIR/repo/sdk/csharp/LhClient.cs" Link="LhClient.cs" />
  </ItemGroup>
</Project>
EOF
    cat > "$TMP_DIR/cs_shm_test/Program.cs" <<'EOF'
using System;
using System.IO;
using System.Net;
using System.Net.Sockets;
using LibreHaptics.Sdk;

internal static class Program
{
    private static void WriteU32(byte[] buf, int offset, uint val)
    {
        buf[offset] = (byte)(val & 0xFF);
        buf[offset + 1] = (byte)((val >> 8) & 0xFF);
        buf[offset + 2] = (byte)((val >> 16) & 0xFF);
        buf[offset + 3] = (byte)((val >> 24) & 0xFF);
    }

    private static uint ReadU32(byte[] buf, int offset) =>
        (uint)(buf[offset] | (buf[offset + 1] << 8) | (buf[offset + 2] << 16) | (buf[offset + 3] << 24));

    private static int Main(string[] args)
    {
        string shmPath = args[0];
        var init = new byte[131072];
        WriteU32(init, 0, LhClient.ShmProtocolVersion);
        WriteU32(init, 4, LhClient.ShmMagic);
        WriteU32(init, 16, 1020u);
        File.WriteAllBytes(shmPath, init);

        using var rx = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
        rx.Client.ReceiveTimeout = 1000;
        int port = ((IPEndPoint)rx.Client.LocalEndPoint).Port;

        // Without LH_SHM_PATH on ephemeral port, SHM must stay disabled
        Environment.SetEnvironmentVariable("LH_SHM_PATH", null);
        using (var udpOnly = new LhClient("127.0.0.1", port, enableWindowsShm: true))
        {
            if (!udpOnly.SendSetActiveGame("cs-udp-only")) return 10;
            if (udpOnly.IsShmAttached || udpOnly.ShmPacketsSent != 0) return 11;
            IPEndPoint ep = null;
            if (rx.Receive(ref ep).Length != 64) return 12;
        }

        // With LH_SHM_PATH set, native Linux POSIX SHM attaches and pushes slots
        Environment.SetEnvironmentVariable("LH_SHM_PATH", shmPath);
        using (var client = new LhClient("127.0.0.1", port, enableWindowsShm: true))
        {
            var pkt = LhEventPacket.CreateParametric(
                LhBusId.CriticalImpact, LhZoneHint.Torso, LhFlags.PreferEms,
                0f, 0.2f, 1f, 0.3f, 0.8f, 0.9f, 140f, -20f, 80f,
                LhWaveShape.Impulse, LhHash.ComputeFnv1a32("DamageBullet"));

            if (!client.SendSetActiveGame("cs-shm-test")) return 20;
            if (!client.Send(pkt)) return 21;
            if (!client.IsShmAttached || client.ShmPacketsSent != 2) return 22;

            byte[] snap = File.ReadAllBytes(shmPath);
            if (ReadU32(snap, 8) != 2u) return 23;

            // Zero magic in file -> must detach and fall back to UDP
            using (var fs = new FileStream(shmPath, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite))
            {
                fs.Position = 4;
                fs.Write(new byte[4], 0, 4);
                fs.Flush();
            }
            if (!client.Send(pkt)) return 24;
            if (client.IsShmAttached) return 25;
            IPEndPoint ep = null;
            if (rx.Receive(ref ep).Length != 64) return 26;
        }

        Environment.SetEnvironmentVariable("LH_SHM_PATH", null);
        Console.WriteLine("[OK]   C# native Linux POSIX SHM integration test PASSED");
        return 0;
    }
}
EOF
    dotnet build "$TMP_DIR/cs_shm_test/CsShmTest.csproj" -c Release --nologo -v quiet
    dotnet "$TMP_DIR/cs_shm_test/bin/Release/net8.0/CsShmTest.dll" "$TMP_DIR/lh_sdk_cs.shm"
    VERIFIED_LANGS=$((VERIFIED_LANGS + 1))
else
    echo "[SKIP] dotnet not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [5/7] Java 17 + Android LoomServiceBinder Compile Check ==="
JAVAC_BIN="$(command -v javac || true)"
JAVA_BIN="$(command -v java || true)"
if [[ -z "$JAVAC_BIN" && -x "$HOME/Android/Jdk17/bin/javac" ]]; then
    JAVAC_BIN="$HOME/Android/Jdk17/bin/javac"
    JAVA_BIN="$HOME/Android/Jdk17/bin/java"
fi
if [[ -n "$JAVAC_BIN" && -n "$JAVA_BIN" ]]; then
    mkdir -p "$TMP_DIR/java_classes"
    "$JAVAC_BIN" -Xlint:all -Werror -d "$TMP_DIR/java_classes" \
        "$ROOT_DIR/sdk/java/LhClient.java" \
        "$ROOT_DIR/examples/04-java-fabric/Main.java"
    "$JAVA_BIN" -cp "$TMP_DIR/java_classes" Main --self-test
    check_hex "Java 17 C.1" "$EXPECTED_PARITY_HEX" "$("$JAVA_BIN" -cp "$TMP_DIR/java_classes" Main --parity-hex)"
    check_hex "Java 17 C.2" "$EXPECTED_PENETRATION_HEX" "$("$JAVA_BIN" -cp "$TMP_DIR/java_classes" Main --penetration-hex)"

    # Compile-check sdk/android/LoomServiceBinder.java against minimal Android API stubs
    mkdir -p "$TMP_DIR/android_stubs/android/content" "$TMP_DIR/android_stubs/android/os" "$TMP_DIR/android_stubs/android/util" "$TMP_DIR/android_classes"
    cat > "$TMP_DIR/android_stubs/android/content/ComponentName.java" <<'EOF'
package android.content;
public class ComponentName { public ComponentName(String pkg, String cls) {} }
EOF
    cat > "$TMP_DIR/android_stubs/android/content/Intent.java" <<'EOF'
package android.content;
public class Intent {
    public Intent(String action) {}
    public Intent setComponent(ComponentName cn) { return this; }
    public Intent putExtra(String k, String v) { return this; }
}
EOF
    cat > "$TMP_DIR/android_stubs/android/os/IBinder.java" <<'EOF'
package android.os;
public interface IBinder {}
EOF
    cat > "$TMP_DIR/android_stubs/android/content/ServiceConnection.java" <<'EOF'
package android.content;
import android.os.IBinder;
public interface ServiceConnection {
    void onServiceConnected(ComponentName name, IBinder service);
    void onServiceDisconnected(ComponentName name);
    default void onBindingDied(ComponentName name) {}
    default void onNullBinding(ComponentName name) {}
}
EOF
    cat > "$TMP_DIR/android_stubs/android/content/Context.java" <<'EOF'
package android.content;
public abstract class Context {
    public static final int BIND_AUTO_CREATE = 1;
    public static final int BIND_IMPORTANT = 64;
    public abstract Context getApplicationContext();
    public abstract String getPackageName();
    public abstract boolean bindService(Intent intent, ServiceConnection conn, int flags);
    public abstract void unbindService(ServiceConnection conn);
}
EOF
    cat > "$TMP_DIR/android_stubs/android/util/Log.java" <<'EOF'
package android.util;
public final class Log {
    public static int i(String tag, String msg) { return 0; }
    public static int w(String tag, String msg) { return 0; }
}
EOF
    "$JAVAC_BIN" -Xlint:all -Werror -d "$TMP_DIR/android_classes" \
        "$TMP_DIR"/android_stubs/android/content/*.java \
        "$TMP_DIR"/android_stubs/android/os/*.java \
        "$TMP_DIR"/android_stubs/android/util/*.java \
        "$ROOT_DIR/sdk/android/LoomServiceBinder.java"
    echo "[OK]   Android LoomServiceBinder.java compiled cleanly (-Xlint:all -Werror)"
    VERIFIED_LANGS=$((VERIFIED_LANGS + 1))
else
    echo "[SKIP] javac/java not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [6/7] Python 3 & LuaJIT FFI ==="
python3 -B "$ROOT_DIR/examples/05-python-telemetry/telemetry_bridge.py" --self-test
check_hex "Python 3 C.1" "$EXPECTED_PARITY_HEX" "$(python3 -B "$ROOT_DIR/examples/05-python-telemetry/telemetry_bridge.py" --parity-hex)"
check_hex "Python 3 C.2" "$EXPECTED_PENETRATION_HEX" "$(python3 -B "$ROOT_DIR/examples/05-python-telemetry/telemetry_bridge.py" --penetration-hex)"
VERIFIED_LANGS=$((VERIFIED_LANGS + 1))

if command -v luajit >/dev/null 2>&1; then
    luajit "$ROOT_DIR/examples/06-lua-uevr/uevr_example.lua" --self-test
    check_hex "LuaJIT C.1" "$EXPECTED_PARITY_HEX" "$(luajit "$ROOT_DIR/examples/06-lua-uevr/uevr_example.lua" --parity-hex)"
    check_hex "LuaJIT C.2" "$EXPECTED_PENETRATION_HEX" "$(luajit "$ROOT_DIR/examples/06-lua-uevr/uevr_example.lua" --penetration-hex)"
    VERIFIED_LANGS=$((VERIFIED_LANGS + 1))
else
    echo "[SKIP] luajit not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [7/7] JSON Validation (Schema v3 & LHFX v1.1), Negative Checks & Markdown Links ==="
VALIDATOR_FLAGS=()
if [[ "$STRICT_MODE" -eq 1 ]]; then
    VALIDATOR_FLAGS+=(--strict)
fi
python3 -B "$ROOT_DIR/tools/lh_validate_manifest.py" "${VALIDATOR_FLAGS[@]}" \
    "$ROOT_DIR"/examples/08-manifests/*.json \
    "$ROOT_DIR/examples/07-lhfx-override-pack/manifest.json" \
    "$ROOT_DIR"/examples/07-lhfx-override-pack/effects/*.lhfx

# Negative validator checks (ensure broken manifests / LHFX assets are rejected)
python3 -B - "$ROOT_DIR" "$TMP_DIR" <<'PY'
import json
import subprocess
import sys
from pathlib import Path

root = Path(sys.argv[1])
tmp = Path(sys.argv[2])
validator = root / "tools" / "lh_validate_manifest.py"

bad_cases = {
    "empty_layers.lhfx": {
        "lhfx_version": "1.1",
        "metadata": {"id": "BadMute", "priority": 5, "target_bus": "ENVIRONMENT"},
        "spatial": {"mode": "tcs_point", "spread_radius": 0.25},
        "layers": [],
    },
    "tcs_path_one_kf.lhfx": {
        "lhfx_version": "1.1",
        "metadata": {"id": "BadPath", "priority": 5, "target_bus": "ENVIRONMENT"},
        "spatial": {"mode": "tcs_path", "spread_radius": 0.25, "keyframes": [{"time_ms": 0.0}]},
        "layers": [{
            "id": "l1", "modality": "vibro",
            "envelope": {"attack_ms": 1, "decay_ms": 50, "sustain_level": 0, "release_ms": 0},
            "parameters": {"intensity": 0.5},
        }],
    },
    "string_delete_files.json": {
        "schemaVersion": 3,
        "id": "standalone-BadDel",
        "name": "Bad DeleteFiles",
        "version": "1.0.0",
        "categories": ["standalone"],
        "targets": {
            "standalone": {
                "uninstall": {"deleteFiles": ["/sdcard/foo/bar.txt"]},
            }
        },
    },
    "bad_proton_url.json": {
        "schemaVersion": 3,
        "id": "pc-BadProton",
        "name": "Bad Proton",
        "version": "1.0.0",
        "categories": ["pc"],
        "targets": {
            "pc": {
                "proton": {
                    "requiredLoader": {
                        "name": "BepInEx 5",
                        "detectPath": "BepInEx/core/BepInEx.Core.dll",
                        "downloadUrl": "ftp://example.com/loader.zip",
                    }
                }
            }
        },
    },
    "bad_pack_sha.json": {
        "pack_id": "bad-pack",
        "name": "Bad Pack",
        "version": "1.0.0",
        "target_game_id": "standalone-Test",
        "checksum_sha256": "not-a-valid-sha256",
    },
    "string_device_filter.lhfx": {
        "lhfx_version": "1.1",
        "metadata": {"id": "BadDeviceFilter", "priority": 5, "target_bus": "ENVIRONMENT"},
        "spatial": {"mode": "tcs_point", "spread_radius": 0.25},
        "layers": [{
            "id": "l1", "modality": "vibro", "device_filter": "truegear",
            "envelope": {"attack_ms": 1, "decay_ms": 50, "sustain_level": 0, "release_ms": 0},
            "parameters": {"intensity": 0.5},
        }],
    },
    "desktop_abs_detection_path.json": {
        "schemaVersion": 3,
        "id": "pc-BadAbsPath",
        "name": "Bad Abs Detection Path",
        "version": "1.0.0",
        "categories": ["pc"],
        "targets": {
            "pc": {
                "detection": {
                    "matchMode": "all",
                    "rules": [{"type": "file", "path": "/etc/game", "fileName": "mod.dll"}],
                }
            }
        },
    },
}

for fname, payload in bad_cases.items():
    p = tmp / fname
    p.write_text(json.dumps(payload), encoding="utf-8")
    res = subprocess.run([sys.executable, "-B", str(validator), str(p)], capture_output=True, text=True)
    if res.returncode == 0:
        print(f"[FAIL] Validator unexpectedly accepted invalid fixture: {fname}", file=sys.stderr)
        sys.exit(1)

# Warning-as-error check in --strict mode (uninstallApk: true with empty steps)
warn_case = tmp / "warn_uninstall_apk.json"
warn_case.write_text(json.dumps({
    "schemaVersion": 3,
    "id": "standalone-WarnApk",
    "name": "Warn APK",
    "version": "1.0.0",
    "categories": ["standalone"],
    "targets": {
        "standalone": {
            "install": {"mode": "in_game_mod_manager", "instructions": "Install in game.", "steps": []},
            "uninstall": {"uninstallApk": True},
        }
    },
}), encoding="utf-8")
res_strict = subprocess.run([sys.executable, "-B", str(validator), "--strict", str(warn_case)], capture_output=True, text=True)
if res_strict.returncode == 0:
    print("[FAIL] Validator --strict failed to flag uninstallApk=true with empty steps", file=sys.stderr)
    sys.exit(1)

print(f"[OK]   Negative validator suite PASSED ({len(bad_cases) + 1} invalid/strict cases rejected)")
PY

python3 -B - "$ROOT_DIR" <<'PY'
import re
import sys
from pathlib import Path

root = Path(sys.argv[1])
link_re = re.compile(r"\[[^\]]*\]\(([^)]+)\)")
heading_re = re.compile(r"^#{1,6}\s+(.*)$", re.MULTILINE)
broken = []


def strip_code(text: str) -> str:
    text = re.sub(r"````.*?````", "", text, flags=re.DOTALL)
    text = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
    return text


def gfm_slug(heading: str) -> str:
    # Preserve internal underscores in identifiers (e.g. LH_EventPacket, effect_hash)
    s = re.sub(r"[`*~]", "", heading.strip()).lower()
    s = re.sub(r"(?<!\w)_+|_+(?!\w)", "", s)
    s = re.sub(r"[^\w\s-]", "", s)
    return s.replace(" ", "-")


def extract_anchors(path: Path) -> set[str]:
    content = strip_code(path.read_text(encoding="utf-8"))
    counts: dict[str, int] = {}
    anchors: set[str] = set()
    for m in heading_re.finditer(content):
        base = gfm_slug(m.group(1))
        n = counts.get(base, 0)
        slug = base if n == 0 else f"{base}-{n}"
        counts[base] = n + 1
        anchors.add(slug)
    return anchors


anchor_cache: dict[Path, set[str]] = {}

for md in sorted(root.rglob("*.md")):
    content = strip_code(md.read_text(encoding="utf-8"))
    content_no_inline = re.sub(r"`[^`]*`", "", content)
    for match in link_re.finditer(content_no_inline):
        target = match.group(1).strip()
        if not target or target.startswith(("http://", "https://", "mailto:")):
            continue
        if "#" in target:
            file_part, anchor_part = target.split("#", 1)
        else:
            file_part, anchor_part = target, ""

        resolved = md.resolve() if not file_part else (md.parent / file_part).resolve()
        if not resolved.exists():
            broken.append(f"{md.relative_to(root)} -> {target} (missing file)")
            continue
        if anchor_part and resolved.suffix.lower() == ".md":
            if resolved not in anchor_cache:
                anchor_cache[resolved] = extract_anchors(resolved)
            if anchor_part not in anchor_cache[resolved]:
                broken.append(f"{md.relative_to(root)} -> {target} (missing anchor #{anchor_part})")

if broken:
    for b in broken:
        print(f"[FAIL] Broken link: {b}", file=sys.stderr)
    sys.exit(1)
print("[OK]   All internal Markdown links and anchors are valid")
PY

if [[ "$STRICT_MODE" -eq 1 && "$SKIPPED_LANGS" -gt 0 ]]; then
    echo "[FAIL] --strict mode failed: ${SKIPPED_LANGS} language toolchain(s) skipped" >&2
    exit 1
fi

echo ""
echo "=========================================================="
echo "  ALL CHECKS PASSED (${VERIFIED_LANGS} languages verified, ${SKIPPED_LANGS} skipped)"
echo "=========================================================="
