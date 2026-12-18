#!/usr/bin/env bash
# LibreHaptics-Modding-Docs: automated verification of all 6 SDKs, examples,
# 64-byte ABI v1.1+ binary parity, Schema v3 manifests, .lhfx assets, and Markdown links/anchors.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

EXPECTED_PARITY_HEX="00000000000000002a0000000000000011000000000000000000003f0000803f0000803e0000803f0000403f00000043000080c20000f04200000000130106e7"
VERIFIED_LANGS=0
SKIPPED_LANGS=0

check_parity() {
    local lang="$1"
    local actual="$2"
    if [[ "$actual" != "$EXPECTED_PARITY_HEX" ]]; then
        echo "[FAIL] 64 B parity mismatch for $lang!" >&2
        echo "  expected: $EXPECTED_PARITY_HEX" >&2
        echo "  actual  : $actual" >&2
        exit 1
    fi
    VERIFIED_LANGS=$((VERIFIED_LANGS + 1))
    echo "[OK]   Parity 64 B ($lang): byte-for-byte match"
}

echo "=== [1/7] Python Tools (FNV-1a & UDP Sniffer) ==="
python3 "$ROOT_DIR/tools/lh_hash.py" --verify
python3 "$ROOT_DIR/tools/lh_udp_sniffer.py" --self-test

echo ""
echo "=== [2/7] C11 (-Wall -Wextra -Werror) ==="
CC_BIN="$(command -v gcc || command -v clang || true)"
if [[ -n "$CC_BIN" ]]; then
    "$CC_BIN" -std=c11 -Wall -Wextra -Werror -O2 -I"$ROOT_DIR/sdk/c" \
        "$ROOT_DIR/examples/01-minimal-c/main.c" -lm -o "$TMP_DIR/lh_min_c"
    "$TMP_DIR/lh_min_c" --self-test
    check_parity "C11" "$("$TMP_DIR/lh_min_c" --parity-hex)"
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
    check_parity "C++17" "$("$TMP_DIR/lh_fps_cpp" --parity-hex)"
else
    echo "[SKIP] g++/clang++ not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [4/7] C# / .NET 8 (isolated build in TMP_DIR) ==="
if command -v dotnet >/dev/null 2>&1; then
    mkdir -p "$TMP_DIR/repo/sdk/csharp" "$TMP_DIR/repo/examples/03-unity-csharp"
    cp "$ROOT_DIR/sdk/csharp/LhClient.cs" "$TMP_DIR/repo/sdk/csharp/"
    cp "$ROOT_DIR/examples/03-unity-csharp/LhUnityExample.csproj" \
       "$ROOT_DIR/examples/03-unity-csharp/Program.cs" \
       "$TMP_DIR/repo/examples/03-unity-csharp/"
    dotnet build "$TMP_DIR/repo/examples/03-unity-csharp/LhUnityExample.csproj" -c Release --nologo -v quiet
    CS_DLL="$TMP_DIR/repo/examples/03-unity-csharp/bin/Release/net8.0/LhUnityExample.dll"
    dotnet "$CS_DLL" --self-test
    check_parity "C#" "$(dotnet "$CS_DLL" --parity-hex)"
else
    echo "[SKIP] dotnet not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [5/7] Java 17 ==="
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
    check_parity "Java 17" "$("$JAVA_BIN" -cp "$TMP_DIR/java_classes" Main --parity-hex)"
else
    echo "[SKIP] javac/java not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [6/7] Python 3 & LuaJIT FFI ==="
python3 "$ROOT_DIR/examples/05-python-telemetry/telemetry_bridge.py" --self-test
check_parity "Python 3" "$(python3 "$ROOT_DIR/examples/05-python-telemetry/telemetry_bridge.py" --parity-hex)"

if command -v luajit >/dev/null 2>&1; then
    luajit "$ROOT_DIR/examples/06-lua-uevr/uevr_example.lua" --self-test
    check_parity "LuaJIT" "$(luajit "$ROOT_DIR/examples/06-lua-uevr/uevr_example.lua" --parity-hex)"
else
    echo "[SKIP] luajit not found in PATH"
    SKIPPED_LANGS=$((SKIPPED_LANGS + 1))
fi

echo ""
echo "=== [7/7] JSON Validation (Schema v3 & LHFX v1.1) + Markdown Links & Anchors ==="
python3 "$ROOT_DIR/tools/lh_validate_manifest.py" \
    "$ROOT_DIR"/examples/08-manifests/*.json \
    "$ROOT_DIR/examples/07-lhfx-override-pack/manifest.json" \
    "$ROOT_DIR"/examples/07-lhfx-override-pack/effects/*.lhfx

python3 - "$ROOT_DIR" <<'PY'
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
    s = re.sub(r"[`*_~]", "", heading.strip()).lower()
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

echo ""
echo "=========================================================="
echo "  ALL CHECKS PASSED (${VERIFIED_LANGS} languages verified, ${SKIPPED_LANGS} skipped)"
echo "=========================================================="
