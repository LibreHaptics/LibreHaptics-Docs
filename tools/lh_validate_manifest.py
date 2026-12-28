#!/usr/bin/env python3
"""
LibreHaptics validator for librehaptics-mod.json (Schema v3),
.lhfx effect assets (LHFX v1.1), and .lhfxpack manifest.json files.
Aligned with GameCatalogModels.cs, LibreHaptics-Catalog/scripts/build_catalog.py,
and LhfxSerializer.Validate().
License: MIT OR Apache-2.0
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

ID_RE = re.compile(r"^[A-Za-z0-9._-]+$")
SEMVER_RE = re.compile(r"^[vV]?\d+\.\d+(?:\.\d+)?(?:\.\d+)?(?:-[0-9A-Za-z.-]+)?(?:\+[0-9A-Za-z.-]+)?$")
VALID_CATEGORIES = {"standalone", "quest", "pcvr", "pc", "pc-flat"}
VALID_TARGET_KEYS = {"standalone", "pcvr", "pc"}
VALID_TARGET_SCOPES = {"standalone", "pcvr", "pc", "pc-flat"}
VALID_PROTON_SUPPORT = {"native", "proton", "none", "supported", "required", "unknown"}
DLL_OVERRIDE_RE = re.compile(r"^[a-z0-9._-]+$")
SHA256_HEX_RE = re.compile(r"^[0-9a-fA-F]{64}$")
VALID_STEP_KINDS = {"apk", "mod_file", "modfile", "mod_zip", "modzip", "lhfxpack"}
VALID_RULE_TYPES = {
    "apk", "directory", "dir", "folder", "file",
    "file_prefix", "fileprefix", "version_file", "versionfile", "lhfxpack", "pack",
}
VALID_VERSION_SOURCES = {
    "", "auto", "meta", "apk", "file_name", "filename", "version_file", "versionfile",
}
VALID_INSTALL_MODES = {"", "auto", "in_game_mod_manager", "in_game", "ingame", "mod_io", "manual", "external"}
FORBIDDEN_DELETE_PATHS_LOWER = {
    "/", "/sdcard", "/storage", "/storage/emulated", "/storage/emulated/0",
    "/storage/emulated/0/android", "/storage/emulated/0/android/data", "/storage/emulated/0/android/obb",
    "/sdcard/android", "/sdcard/android/data", "/sdcard/android/obb",
    "c:", "c:/", "c:/windows", "c:/program files", "c:/program files (x86)",
    "c:/programdata", "c:/users",
    "/usr", "/etc", "/bin", "/home",
    "/boot", "/dev", "/lib", "/lib64", "/opt", "/proc", "/root", "/run",
    "/sbin", "/sys", "/var", "/var/home", "/mnt", "/media", "/tmp",
    "/applications", "/system", "/users",
    "steamapps", "steamapps/common", ".minecraft",
}
GENERIC_RUNTIME_EXECUTABLES = {
    "java", "java.exe", "javaw", "javaw.exe",
    "wine", "wine64", "wine-preloader", "wine64-preloader", "wineserver",
    "proton", "pressure-vessel", "reaper",
    "sh", "bash", "zsh", "dash", "cmd", "cmd.exe", "powershell", "powershell.exe",
    "python", "python.exe", "python3", "dotnet", "dotnet.exe",
}
DESKTOP_TARGET_ONLY_FIELDS = (
    "steamAppId", "steamFolderName", "executableNames", "executables",
    "protonSupport", "proton",
)
VALID_LHFX_VERSIONS_LOWER = {"1.0-rc1", "1.0", "1.1"}
VALID_MODALITIES = {"vibro", "ems", "thermal", "pressure"}
VALID_SPATIAL_MODES = {"tcs_point", "tcs_path", "tcs_trajectory", "tcs_global"}
VALID_LHFX_BUSES_UPPER = {
    "CRITICAL_IMPACT", "WEAPON_RECOIL", "ENVIRONMENT", "PLAYER_VITALS", "UI_FEEDBACK", "UI_AND_BODY",
}
VALID_LHFX_ZONES_LOWER = {
    "auto", "torso", "head", "armleft", "armright", "handleft", "handright", "feet",
}


def _is_number(v: Any) -> bool:
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _check_safe_path(p: str, field: str, errors: list[str], *, check_forbidden_delete: bool = False) -> None:
    if not p:
        return
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in p):
        errors.append(f"{field}: path contains control characters: {p!r}")
        return
    norm_slash = p.strip().replace("\\", "/")
    if ".." in norm_slash.split("/"):
        errors.append(f"{field}: path contains forbidden '..': {p!r}")
    if check_forbidden_delete or field.startswith("uninstall"):
        norm_root = (norm_slash.rstrip("/") or "/").lower()
        if norm_root in FORBIDDEN_DELETE_PATHS_LOWER:
            errors.append(f"{field}: attempt to delete protected system directory: {p!r}")


def _check_safe_relative_path(p: str, field: str, errors: list[str]) -> None:
    if not p:
        return
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in p):
        errors.append(f"{field}: path contains control characters: {p!r}")
        return
    norm_slash = p.strip().replace("\\", "/")
    if norm_slash.startswith("/") or ":" in norm_slash:
        errors.append(f"{field}: must be a relative path, got {p!r}")
    if ".." in norm_slash.split("/"):
        errors.append(f"{field}: path contains forbidden '..': {p!r}")


def _check_single_filename(name: str, field: str, errors: list[str]) -> None:
    trimmed = name.strip()
    if not trimmed:
        errors.append(f"{field}: must be a non-empty file name")
        return
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in trimmed):
        errors.append(f"{field}: file name contains control characters: {name!r}")
        return
    if "/" in trimmed or "\\" in trimmed or trimmed in (".", ".."):
        errors.append(f"{field}: must be a single file name without path separators: {name!r}")


def _validate_dll_override_name(raw: Any, field: str, errors: list[str]) -> None:
    if not isinstance(raw, str):
        errors.append(f"{field}: must be a string, got {type(raw).__name__}")
        return
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F or ch in ("/", "\\", '"', "'") for ch in raw):
        errors.append(f"{field}: invalid DLL override name {raw!r}")
        return
    cleaned = raw.strip().lower()
    if ".." in cleaned:
        errors.append(f"{field}: DLL override name must not contain '..': {raw!r}")
        return
    if cleaned.endswith(".dll"):
        cleaned = cleaned[:-4]
    if (
        not cleaned
        or len(cleaned) > 64
        or cleaned.startswith(".")
        or cleaned.endswith(".")
        or not DLL_OVERRIDE_RE.fullmatch(cleaned)
    ):
        errors.append(f"{field}: invalid DLL override name {raw!r} (allowed: [a-z0-9._-], optional .dll suffix)")


def _check_optional_url(
    value: Any,
    field: str,
    errors: list[str],
    warns: list[str],
    *,
    invalid_is_error: bool = False,
) -> None:
    if value is None:
        return
    if not isinstance(value, str):
        errors.append(f"{field}: must be a string, got {type(value).__name__}")
        return
    trimmed = value.strip()
    if trimmed and not trimmed.lower().startswith(("http://", "https://")):
        msg = f"{field}: expected an http:// or https:// URL, got {trimmed!r}"
        if invalid_is_error:
            errors.append(msg)
        else:
            warns.append(msg)


def _validate_proton_spec(proton: Any, prefix: str, errors: list[str], warns: list[str]) -> None:
    if proton is None:
        return
    if prefix.endswith("standalone"):
        warns.append(f"{prefix}.proton: proton config is ignored on standalone/Quest targets")
    if not isinstance(proton, dict):
        errors.append(f"{prefix}.proton must be an object, got {type(proton).__name__}")
        return

    if "dllOverrides" in proton and proton["dllOverrides"] is not None:
        overrides = proton["dllOverrides"]
        if not isinstance(overrides, list):
            errors.append(f"{prefix}.proton.dllOverrides must be a list of DLL names")
        else:
            for i, name in enumerate(overrides):
                _validate_dll_override_name(name, f"{prefix}.proton.dllOverrides[{i}]", errors)

    loader = proton.get("requiredLoader")
    if loader is not None:
        if not isinstance(loader, dict):
            errors.append(f"{prefix}.proton.requiredLoader must be an object")
        else:
            name = loader.get("name")
            if not isinstance(name, str) or not name.strip():
                errors.append(f"{prefix}.proton.requiredLoader.name must be a non-empty string")
            detect_path = loader.get("detectPath")
            if not isinstance(detect_path, str) or not detect_path.strip():
                errors.append(f"{prefix}.proton.requiredLoader.detectPath must be a non-empty relative path")
            else:
                _check_safe_relative_path(detect_path, f"{prefix}.proton.requiredLoader.detectPath", errors)
            for opt_rel in ("pluginsPath", "targetPath"):
                val = loader.get(opt_rel)
                if val is not None:
                    if not isinstance(val, str):
                        errors.append(f"{prefix}.proton.requiredLoader.{opt_rel} must be a string")
                    elif val.strip():
                        _check_safe_relative_path(val, f"{prefix}.proton.requiredLoader.{opt_rel}", errors)
            _check_optional_url(
                loader.get("downloadUrl"),
                f"{prefix}.proton.requiredLoader.downloadUrl",
                errors,
                warns,
                invalid_is_error=True,
            )
            sha = loader.get("sha256")
            if sha is not None:
                if not isinstance(sha, str):
                    errors.append(f"{prefix}.proton.requiredLoader.sha256 must be a string")
                elif sha.strip() and not SHA256_HEX_RE.fullmatch(sha.strip()):
                    errors.append(f"{prefix}.proton.requiredLoader.sha256 must be a 64-character hex SHA-256 digest")
            if "stripTopDirectory" in loader and not isinstance(loader["stripTopDirectory"], bool):
                errors.append(f"{prefix}.proton.requiredLoader.stripTopDirectory must be a boolean")


def _validate_artifact_list(
    artifacts: Any,
    field_prefix: str,
    target_prefix: str,
    is_android_target: bool,
    errors: list[str],
    warns: list[str],
) -> bool:
    has_apk_step = False
    if artifacts is None:
        return False
    if not isinstance(artifacts, list):
        errors.append(f"{field_prefix}: must be a list")
        return False

    is_desktop_target = target_prefix.endswith(("pc", "pcvr"))

    for i, step in enumerate(artifacts):
        if not isinstance(step, dict):
            errors.append(f"{field_prefix}[{i}] is not an object")
            continue
        kind = str(step.get("kind", "lhfxpack")).lower()
        if kind not in VALID_STEP_KINDS:
            errors.append(f"{field_prefix}[{i}].kind unknown: {kind!r}")
        if kind == "apk":
            has_apk_step = True

        fn = step.get("fileName")
        if not isinstance(fn, str) or not fn.strip():
            errors.append(f"{field_prefix}[{i}]: missing required 'fileName'")
        else:
            _check_single_filename(fn, f"{field_prefix}[{i}].fileName", errors)

        dl_url = step.get("downloadUrl")
        _check_optional_url(dl_url, f"{field_prefix}[{i}].downloadUrl", errors, warns, invalid_is_error=True)
        if not str(dl_url or "").strip() and not str(step.get("assetPattern") or "").strip():
            warns.append(f"{field_prefix}[{i}]: missing both 'downloadUrl' and 'assetPattern'")

        sha = step.get("sha256")
        if sha is not None:
            if not isinstance(sha, str):
                errors.append(f"{field_prefix}[{i}].sha256 must be a string")
            elif sha.strip() and not SHA256_HEX_RE.fullmatch(sha.strip()):
                errors.append(f"{field_prefix}[{i}].sha256 must be a 64-character hex SHA-256 digest")

        tp = str(step.get("targetPath") or step.get("targetPathTemplate") or "")
        if is_desktop_target and tp.strip():
            _check_safe_relative_path(tp, f"{field_prefix}[{i}].targetPath", errors)
        else:
            _check_safe_path(tp, f"{field_prefix}[{i}].targetPath", errors)

        if "/android/data/" in tp.lower() and is_android_target and not step.get("requiresSaf"):
            warns.append(f"{field_prefix}[{i}]: /Android/data/ path on Quest usually requires requiresSaf: true")

        saf_sub = step.get("safRelativeSubPath")
        if saf_sub is not None:
            if not isinstance(saf_sub, str):
                errors.append(f"{field_prefix}[{i}].safRelativeSubPath must be a string")
            elif saf_sub.strip():
                _check_safe_relative_path(saf_sub, f"{field_prefix}[{i}].safRelativeSubPath", errors)

        if "stripTopDirectory" in step and not isinstance(step["stripTopDirectory"], bool):
            errors.append(f"{field_prefix}[{i}].stripTopDirectory must be a boolean")

        if "variants" in step and step["variants"] is not None:
            variants = step["variants"]
            if not isinstance(variants, list):
                errors.append(f"{field_prefix}[{i}].variants must be a list")
            else:
                for vi, variant in enumerate(variants):
                    vprefix = f"{field_prefix}[{i}].variants[{vi}]"
                    if not isinstance(variant, dict):
                        errors.append(f"{vprefix} is not an object")
                        continue
                    gvs = variant.get("gameVersions")
                    if not isinstance(gvs, list) or not gvs or not all(isinstance(v, str) and v.strip() for v in gvs):
                        errors.append(f"{vprefix}.gameVersions must be a non-empty list of non-empty strings")
                    if "modLoader" in variant and variant["modLoader"] is not None:
                        if not isinstance(variant["modLoader"], str) or not variant["modLoader"].strip():
                            errors.append(f"{vprefix}.modLoader must be a non-empty string")
                    vfn = variant.get("fileName")
                    if not isinstance(vfn, str) or not vfn.strip():
                        errors.append(f"{vprefix}: missing required 'fileName'")
                    else:
                        _check_single_filename(vfn, f"{vprefix}.fileName", errors)
                    vdl = variant.get("downloadUrl")
                    _check_optional_url(vdl, f"{vprefix}.downloadUrl", errors, warns, invalid_is_error=True)
                    if not str(vdl or "").strip() and not str(variant.get("assetPattern") or "").strip():
                        warns.append(f"{vprefix}: missing both 'downloadUrl' and 'assetPattern'")
                    vsha = variant.get("sha256")
                    if vsha is not None:
                        if not isinstance(vsha, str):
                            errors.append(f"{vprefix}.sha256 must be a string")
                        elif vsha.strip() and not SHA256_HEX_RE.fullmatch(vsha.strip()):
                            errors.append(f"{vprefix}.sha256 must be a 64-character hex SHA-256 digest")

    return has_apk_step


def validate_mod_manifest(data: dict[str, Any]) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    warns: list[str] = []

    sv = data.get("schemaVersion")
    if sv not in (1, 2, 3):
        errors.append(f"schemaVersion must be 3 (or legacy 1/2), got: {sv!r}")
    elif sv != 3:
        warns.append(f"older schemaVersion ({sv}) - schemaVersion: 3 is recommended")

    mod_id = str(data.get("id") or "").strip()
    if not mod_id:
        errors.append("missing required field 'id'")
    else:
        if not ID_RE.fullmatch(mod_id):
            errors.append(f"field 'id' contains invalid characters: {mod_id!r} (allowed: A-Za-z0-9._-)")
        if len(mod_id.encode("utf-8")) > 24:
            warns.append(
                f"id={mod_id!r} is {len(mod_id.encode('utf-8'))} B (> 24 B UDP Control.SetActiveGame limit; "
                "LoomBindService supports up to 128 chars)"
            )

    if not str(data.get("name") or "").strip():
        errors.append("missing required field 'name'")

    ver = str(data.get("version") or "").strip()
    if not ver:
        errors.append("missing required field 'version'")
    elif not SEMVER_RE.fullmatch(ver):
        errors.append(f"invalid SemVer version format: {ver!r}")

    cats = data.get("categories")
    if isinstance(cats, list):
        for c in cats:
            if str(c).lower() not in VALID_CATEGORIES:
                warns.append(f"unrecognized platform category: {c!r}")
    else:
        warns.append("missing 'categories' array (recommended e.g. ['standalone'] or ['pcvr', 'pc-flat'])")

    for url_field in ("releaseUrl", "modPageUrl", "externalUrl"):
        _check_optional_url(data.get(url_field), url_field, errors, warns)

    # Root-level requiredGameDataPaths (supported on legacy/root manifests too)
    if "requiredGameDataPaths" in data and data.get("targets") is not None:
        req_paths = data.get("requiredGameDataPaths")
        if req_paths is not None:
            if not isinstance(req_paths, list) or not all(isinstance(p, str) and p.strip() for p in req_paths):
                errors.append("root.requiredGameDataPaths must be a list of non-empty paths")
            else:
                for p in req_paths:
                    _check_safe_path(p, "root.requiredGameDataPaths", errors)

    targets = data.get("targets")
    if isinstance(targets, dict):
        for field in DESKTOP_TARGET_ONLY_FIELDS:
            if field in data and data[field] is not None:
                warns.append(
                    f"root.{field}: Desktop/Proton field should live inside targets.pc or targets.pcvr, not at manifest root"
                )
        for tname in targets:
            if tname not in VALID_TARGET_KEYS:
                warns.append(
                    f"targets.{tname}: unrecognized target key "
                    f"(expected one of {sorted(VALID_TARGET_KEYS)})"
                )
        for tname in ("standalone", "pcvr", "pc"):
            spec = targets.get(tname)
            if not isinstance(spec, dict):
                continue
            _validate_target_spec(spec, f"targets.{tname}", errors, warns)
    else:
        _validate_target_spec(data, "root", errors, warns)

    # Naming convention check:
    # - mod-<Name>: multi-platform (Standalone + PC)
    # - standalone-<Name>: Standalone-only (Meta Quest)
    # - pc-<Name>: PC-only (PCVR and/or PC Flat)
    if mod_id:
        cats_set = {str(c).strip().lower() for c in cats} if isinstance(cats, list) else set()
        target_keys = {k for k, v in targets.items() if isinstance(v, dict)} if isinstance(targets, dict) else set()
        has_standalone = ("standalone" in target_keys) or ("standalone" in cats_set) or ("quest" in cats_set)
        has_pc = (
            ("pcvr" in target_keys)
            or ("pc" in target_keys)
            or ("pcvr" in cats_set)
            or ("pc" in cats_set)
            or ("pc-flat" in cats_set)
        )

        lower_id = mod_id.lower()
        if lower_id.startswith("standalone-") and has_pc:
            warns.append(
                f"id={mod_id!r} uses 'standalone-' prefix but also targets PC (PCVR/Flat); "
                "use 'mod-<Name>' for multi-platform mods"
            )
        elif lower_id.startswith("pc-") and has_standalone:
            warns.append(
                f"id={mod_id!r} uses 'pc-' prefix but also targets standalone; "
                "use 'mod-<Name>' for multi-platform mods"
            )
        elif lower_id.startswith("pcvr-"):
            if has_standalone:
                warns.append(
                    f"id={mod_id!r} uses deprecated 'pcvr-' prefix and also targets standalone; "
                    "use 'mod-<Name>' for multi-platform mods"
                )
            else:
                warns.append(
                    f"id={mod_id!r} uses deprecated 'pcvr-' prefix; "
                    "use unified 'pc-<Name>' for PC-only mods (PCVR and PC Flat)"
                )
        elif lower_id.startswith("mod-"):
            if has_standalone and not has_pc:
                warns.append(
                    f"id={mod_id!r} uses 'mod-' prefix for a standalone-only manifest; "
                    "use 'standalone-<Name>' for standalone-only mods"
                )
            elif has_pc and not has_standalone:
                warns.append(
                    f"id={mod_id!r} uses 'mod-' prefix for a PC-only manifest; "
                    "use 'pc-<Name>' for PC-only mods (PCVR and PC Flat)"
                )

    return errors, warns


def _validate_target_spec(spec: dict[str, Any], prefix: str, errors: list[str], warns: list[str]) -> None:
    is_android_target = prefix.endswith("standalone") or (prefix == "root" and bool(spec.get("androidPackageName")))
    is_desktop_target = prefix in ("targets.pc", "targets.pcvr")

    # Warn on empty target stubs (e.g. only "note" with no detection/install/artifacts/external links)
    if prefix.startswith("targets."):
        has_actionable = any(
            spec.get(k) is not None
            for k in ("detection", "install", "artifacts", "releaseUrl", "modPageUrl", "externalUrl")
        )
        if not has_actionable:
            warns.append(
                f"{prefix}: target stub defines no detection, install, artifacts, or external URL "
                "(Player cannot detect or install this target)"
            )

    # Optional desktop / PCVR Schema v3 metadata fields
    if "steamAppId" in spec and spec["steamAppId"] is not None:
        app_id = spec["steamAppId"]
        if isinstance(app_id, bool) or not isinstance(app_id, int) or app_id <= 0:
            errors.append(f"{prefix}.steamAppId must be a positive integer, got: {app_id!r}")

    if "steamFolderName" in spec and spec["steamFolderName"] is not None:
        sfn = spec["steamFolderName"]
        if not isinstance(sfn, str) or not sfn.strip():
            errors.append(f"{prefix}.steamFolderName must be a non-empty string")
        else:
            _check_safe_path(sfn, f"{prefix}.steamFolderName", errors)

    for exe_field in ("executableNames", "executables"):
        if exe_field in spec and spec[exe_field] is not None:
            exes = spec[exe_field]
            if not isinstance(exes, list) or not all(isinstance(x, str) and x.strip() for x in exes):
                errors.append(f"{prefix}.{exe_field} must be a list of non-empty executable names")
            else:
                for raw_exe in exes:
                    _check_safe_path(raw_exe, f"{prefix}.{exe_field}", errors)
                    base_name = raw_exe.strip().replace("\\", "/").rsplit("/", 1)[-1].lower()
                    if base_name in GENERIC_RUNTIME_EXECUTABLES:
                        errors.append(
                            f"{prefix}.{exe_field} must not contain generic runtime process {raw_exe!r}; "
                            "leave executableNames empty instead so unrelated processes are not matched"
                        )

    for loader_field in ("modLoader", "loader"):
        if loader_field in spec and spec[loader_field] is not None:
            loader = spec[loader_field]
            if not isinstance(loader, str) or not loader.strip():
                errors.append(f"{prefix}.{loader_field} must be a non-empty string")

    if "installPathHints" in spec and spec["installPathHints"] is not None:
        hints = spec["installPathHints"]
        if not isinstance(hints, list) or not all(isinstance(h, str) and h.strip() for h in hints):
            errors.append(f"{prefix}.installPathHints must be a list of non-empty path strings")
        else:
            for hint in hints:
                _check_safe_path(hint, f"{prefix}.installPathHints", errors)

    if "protonSupport" in spec and spec["protonSupport"] is not None:
        ps = spec["protonSupport"]
        if not isinstance(ps, str):
            errors.append(f"{prefix}.protonSupport must be a string, got {type(ps).__name__}")
        else:
            ps_norm = ps.strip().lower()
            if ps_norm and ps_norm not in VALID_PROTON_SUPPORT:
                warns.append(
                    f"{prefix}.protonSupport has unrecognized value {ps!r} "
                    f"(expected one of {sorted(VALID_PROTON_SUPPORT)})"
                )

    if "proton" in spec:
        _validate_proton_spec(spec.get("proton"), prefix, errors, warns)

    for url_field in ("releaseUrl", "modPageUrl", "externalUrl"):
        _check_optional_url(spec.get(url_field), f"{prefix}.{url_field}", errors, warns)

    if "targetScope" in spec and spec["targetScope"] is not None:
        ts = spec["targetScope"]
        if not isinstance(ts, str):
            errors.append(f"{prefix}.targetScope must be a string, got {type(ts).__name__}")
        else:
            ts_norm = ts.strip().lower()
            if ts_norm and ts_norm not in VALID_TARGET_SCOPES:
                warns.append(
                    f"{prefix}.targetScope has unrecognized value {ts!r} "
                    f"(expected one of {sorted(VALID_TARGET_SCOPES)})"
                )

    req_paths = spec.get("requiredGameDataPaths")
    if req_paths is not None:
        if not isinstance(req_paths, list) or not all(isinstance(p, str) and p.strip() for p in req_paths):
            errors.append(f"{prefix}.requiredGameDataPaths must be a list of non-empty paths")
        else:
            for p in req_paths:
                _check_safe_path(p, f"{prefix}.requiredGameDataPaths", errors)

    det = spec.get("detection")
    if isinstance(det, dict):
        mm = str(det.get("matchMode", "any")).lower()
        if mm not in ("any", "all"):
            errors.append(f"{prefix}.detection.matchMode must be 'any' or 'all', got: {mm!r}")
        vs = str(det.get("versionSource", "")).strip().lower()
        if vs not in VALID_VERSION_SOURCES:
            warns.append(f"{prefix}.detection.versionSource unrecognized: {det.get('versionSource')!r}")
        for i, rule in enumerate(det.get("rules") or []):
            if not isinstance(rule, dict):
                errors.append(f"{prefix}.detection.rules[{i}] is not an object")
                continue
            rt = str(rule.get("type", "")).lower()
            if rt not in VALID_RULE_TYPES:
                errors.append(f"{prefix}.detection.rules[{i}].type unknown: {rt!r}")
            rule_path = str(rule.get("path", ""))
            _check_safe_path(rule_path, f"{prefix}.detection.rules[{i}].path", errors)
            if is_desktop_target and rule_path.strip():
                _check_safe_relative_path(rule_path, f"{prefix}.detection.rules[{i}].path", errors)
            saf_sub = rule.get("safRelativeSubPath")
            if saf_sub is not None:
                if not isinstance(saf_sub, str):
                    errors.append(f"{prefix}.detection.rules[{i}].safRelativeSubPath must be a string")
                elif saf_sub.strip():
                    _check_safe_relative_path(saf_sub, f"{prefix}.detection.rules[{i}].safRelativeSubPath", errors)
            rx = rule.get("versionRegex")
            if rx:
                try:
                    compiled = re.compile(rx)
                    if compiled.groups < 1:
                        warns.append(f"{prefix}.detection.rules[{i}].versionRegex has no capturing group (1)")
                except re.error as exc:
                    errors.append(f"{prefix}.detection.rules[{i}].versionRegex regex error: {exc}")

    inst = spec.get("install")
    has_apk_step = False
    if isinstance(inst, dict):
        mode = str(inst.get("mode", "")).strip().lower()
        if mode not in VALID_INSTALL_MODES:
            errors.append(f"{prefix}.install.mode unknown: {mode!r}")
        if mode in ("in_game_mod_manager", "in_game", "ingame", "mod_io", "manual", "external"):
            if not str(inst.get("instructions") or "").strip():
                warns.append(f"{prefix}.install: mode {mode!r} is missing 'instructions'")
        if "steps" in inst:
            if _validate_artifact_list(inst.get("steps"), f"{prefix}.install.steps", prefix, is_android_target, errors, warns):
                has_apk_step = True

    if "artifacts" in spec:
        if _validate_artifact_list(spec.get("artifacts"), f"{prefix}.artifacts", prefix, is_android_target, errors, warns):
            has_apk_step = True

    uninst = spec.get("uninstall")
    if isinstance(uninst, dict):
        if uninst.get("uninstallApk") is True and not has_apk_step:
            warns.append(
                f"{prefix}.uninstall.uninstallApk=true without a kind='apk' step "
                "(risk of uninstalling the base game!)"
            )
        for f in uninst.get("deleteFolders") or []:
            f_str = str(f)
            _check_safe_path(f_str, f"uninstall.{prefix}.deleteFolders", errors, check_forbidden_delete=True)
            if is_desktop_target and f_str.strip():
                _check_safe_relative_path(f_str, f"uninstall.{prefix}.deleteFolders", errors)
        for i, entry in enumerate(uninst.get("deleteFiles") or []):
            if not isinstance(entry, dict):
                errors.append(
                    f"uninstall.{prefix}.deleteFiles[{i}]: must be an object with 'path' and 'fileName', "
                    f"not {type(entry).__name__}"
                )
                continue
            path_val = entry.get("path")
            fn_val = entry.get("fileName")
            if not isinstance(path_val, str) or not path_val.strip():
                errors.append(f"uninstall.{prefix}.deleteFiles[{i}].path must be a non-empty string")
            else:
                _check_safe_path(path_val, f"uninstall.{prefix}.deleteFiles[{i}].path", errors, check_forbidden_delete=True)
                if is_desktop_target:
                    _check_safe_relative_path(path_val, f"uninstall.{prefix}.deleteFiles[{i}].path", errors)
            if not isinstance(fn_val, str) or not fn_val.strip():
                errors.append(f"uninstall.{prefix}.deleteFiles[{i}].fileName must be a non-empty string")
            else:
                _check_single_filename(fn_val, f"uninstall.{prefix}.deleteFiles[{i}].fileName", errors)
            saf_sub = entry.get("safRelativeSubPath")
            if saf_sub is not None:
                if not isinstance(saf_sub, str):
                    errors.append(f"uninstall.{prefix}.deleteFiles[{i}].safRelativeSubPath must be a string")
                elif saf_sub.strip():
                    _check_safe_relative_path(saf_sub, f"uninstall.{prefix}.deleteFiles[{i}].safRelativeSubPath", errors)
        for i, entry in enumerate(uninst.get("deletePrefixes") or []):
            if not isinstance(entry, dict):
                errors.append(
                    f"uninstall.{prefix}.deletePrefixes[{i}]: must be an object with 'path' and 'prefix', "
                    f"not {type(entry).__name__}"
                )
                continue
            path_val = entry.get("path")
            pfx_val = entry.get("prefix")
            if not isinstance(path_val, str) or not path_val.strip():
                errors.append(f"uninstall.{prefix}.deletePrefixes[{i}].path must be a non-empty string")
            else:
                _check_safe_path(path_val, f"uninstall.{prefix}.deletePrefixes[{i}].path", errors, check_forbidden_delete=True)
                if is_desktop_target:
                    _check_safe_relative_path(path_val, f"uninstall.{prefix}.deletePrefixes[{i}].path", errors)
            if not isinstance(pfx_val, str) or not pfx_val.strip():
                errors.append(f"uninstall.{prefix}.deletePrefixes[{i}].prefix must be a non-empty string")
            saf_sub = entry.get("safRelativeSubPath")
            if saf_sub is not None:
                if not isinstance(saf_sub, str):
                    errors.append(f"uninstall.{prefix}.deletePrefixes[{i}].safRelativeSubPath must be a string")
                elif saf_sub.strip():
                    _check_safe_relative_path(saf_sub, f"uninstall.{prefix}.deletePrefixes[{i}].safRelativeSubPath", errors)
        for i, pp in enumerate(uninst.get("preservePaths") or []):
            _check_safe_path(str(pp), f"{prefix}.uninstall.preservePaths[{i}]", errors, check_forbidden_delete=False)


def validate_lhfx(data: dict[str, Any]) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    warns: list[str] = []

    ver = str(data.get("lhfx_version") or "").strip()
    if ver.lower() not in VALID_LHFX_VERSIONS_LOWER:
        errors.append(f"unsupported lhfx_version={ver!r} (expected one of ['1.0-RC1', '1.0', '1.1'])")

    meta = data.get("metadata")
    if not isinstance(meta, dict):
        errors.append("missing 'metadata' section")
    else:
        if not str(meta.get("id") or "").strip():
            errors.append("missing required metadata.id")
        if "priority" in meta and meta["priority"] is not None:
            prio = meta["priority"]
            if isinstance(prio, bool) or not isinstance(prio, int) or not (0 <= prio <= 10):
                errors.append(f"metadata.priority={prio!r} must be an integer in [0..10]")
        bus = str(meta.get("target_bus") or "").strip()
        if not bus:
            errors.append("missing required metadata.target_bus")
        elif bus.upper() not in VALID_LHFX_BUSES_UPPER:
            warns.append(f"unrecognized metadata.target_bus={bus!r}")

    spatial = data.get("spatial")
    if isinstance(spatial, dict):
        sm = str(spatial.get("mode") or "")
        if sm not in VALID_SPATIAL_MODES:
            errors.append(f"unknown spatial.mode={sm!r}")
        sr = spatial.get("spread_radius")
        if not _is_number(sr) or not (0.01 <= float(sr) <= 2.50):
            errors.append(f"spatial.spread_radius={sr!r} out of range [0.01 .. 2.50]")

        keyframes = spatial.get("keyframes")
        if keyframes is not None:
            if not isinstance(keyframes, list):
                errors.append("spatial.keyframes must be a list")
            else:
                prev_t: float | None = None
                for k, kf in enumerate(keyframes):
                    if not isinstance(kf, dict):
                        errors.append(f"spatial.keyframes[{k}] must be an object")
                        continue
                    t = kf.get("time_ms")
                    if not _is_number(t) or float(t) < 0.0:
                        errors.append(f"spatial.keyframes[{k}].time_ms must be a non-negative number")
                    else:
                        ft = float(t)
                        if prev_t is not None and ft < prev_t:
                            errors.append(f"spatial.keyframes[{k}].time_ms ({ft}) is not monotonically non-decreasing")
                        prev_t = ft
        if sm == "tcs_path" and (not isinstance(keyframes, list) or len(keyframes) < 2):
            errors.append("spatial.mode='tcs_path' requires at least 2 keyframes")
    else:
        errors.append("missing 'spatial' section")

    layers = data.get("layers")
    if not isinstance(layers, list) or len(layers) == 0:
        errors.append(
            "empty or missing 'layers' list (LhfxSerializer.Validate requires at least 1 layer; "
            "to mute an effect, add one layer with 'enabled': false)"
        )
    else:
        for i, layer in enumerate(layers):
            if not isinstance(layer, dict):
                errors.append(f"layers[{i}] is not an object")
                continue
            if not str(layer.get("id") or "").strip():
                errors.append(f"layers[{i}]: missing required 'id'")
            mod = str(layer.get("modality") or "")
            if mod not in VALID_MODALITIES:
                errors.append(f"layers[{i}].modality unknown: {mod!r}")
            if "time_offset_ms" in layer and layer["time_offset_ms"] is not None:
                toff = layer["time_offset_ms"]
                if not _is_number(toff) or float(toff) < 0.0:
                    errors.append(f"layers[{i}].time_offset_ms must be >= 0, got {toff!r}")

            env = layer.get("envelope")
            if not isinstance(env, dict):
                errors.append(f"layers[{i}]: missing 'envelope' object")
            else:
                for env_f in ("attack_ms", "decay_ms", "release_ms"):
                    if env_f in env and env[env_f] is not None:
                        v = env[env_f]
                        if not _is_number(v) or float(v) < 0.0:
                            errors.append(f"layers[{i}].envelope.{env_f} must be >= 0, got {v!r}")
                if "sustain_level" in env and env["sustain_level"] is not None:
                    sl = env["sustain_level"]
                    if not _is_number(sl) or not (0.0 <= float(sl) <= 1.0):
                        errors.append(f"layers[{i}].envelope.sustain_level must be in [0..1], got {sl!r}")

            if not isinstance(layer.get("parameters"), dict):
                errors.append(f"layers[{i}]: missing 'parameters' object")

            df = layer.get("device_filter")
            if df is not None:
                if not isinstance(df, list) or not all(isinstance(x, str) and x.strip() for x in df):
                    errors.append(
                        f"layers[{i}].device_filter must be a list of non-empty strings "
                        "(e.g. ['truegear']), not " + type(df).__name__
                    )

            zh = layer.get("zone_hint")
            if zh is not None:
                if not isinstance(zh, str) or zh.strip().lower() not in VALID_LHFX_ZONES_LOWER:
                    warns.append(
                        f"layers[{i}].zone_hint={zh!r} unrecognized "
                        "(expected Auto/Torso/Head/ArmLeft/ArmRight/HandLeft/HandRight/Feet without underscores)"
                    )

    return errors, warns


def validate_pack_manifest(data: dict[str, Any]) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    warns: list[str] = []
    for req in ("pack_id", "name", "version", "target_game_id"):
        if not str(data.get(req) or "").strip():
            errors.append(f"missing required field '{req}' in .lhfxpack manifest.json")
    ver = str(data.get("version") or "").strip()
    if ver and not SEMVER_RE.fullmatch(ver):
        errors.append(f"invalid SemVer version format in .lhfxpack manifest.json: {ver!r}")
    if "min_lh_version" not in data:
        warns.append("missing 'min_lh_version' (recommended e.g. '1.1.0')")
    sha = data.get("checksum_sha256")
    if sha is not None:
        if not isinstance(sha, str):
            errors.append("checksum_sha256 must be a string")
        elif sha.strip() and not SHA256_HEX_RE.fullmatch(sha.strip()):
            errors.append("checksum_sha256 must be a 64-character hex SHA-256 digest (or empty string)")
    ec = data.get("effect_count")
    if ec is not None and (isinstance(ec, bool) or not isinstance(ec, int) or ec < 0):
        errors.append(f"effect_count must be a non-negative integer, got {ec!r}")
    hw = data.get("supported_hardware")
    if hw is not None and (not isinstance(hw, list) or not all(isinstance(x, str) and x.strip() for x in hw)):
        errors.append("supported_hardware must be a list of non-empty hardware identifiers")
    return errors, warns


def validate_file(path: Path, *, strict: bool = False) -> bool:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        print(f"[FAIL] {path}: JSON parse error: {exc}", file=sys.stderr)
        return False

    if not isinstance(data, dict):
        print(f"[FAIL] {path}: JSON root must be an object", file=sys.stderr)
        return False

    if path.suffix.lower() == ".lhfx" or "lhfx_version" in data:
        kind = "LHFX"
        errors, warns = validate_lhfx(data)
    elif "pack_id" in data:
        kind = "LHFXPACK"
        errors, warns = validate_pack_manifest(data)
    else:
        kind = "MOD-V3"
        errors, warns = validate_mod_manifest(data)

    for w in warns:
        print(f"  [WARN] {path.name}: {w}", file=sys.stderr if strict else sys.stdout)
    if errors or (strict and warns):
        for e in errors:
            print(f"  [ERR]  {path.name}: {e}", file=sys.stderr)
        total = len(errors) + (len(warns) if strict else 0)
        suffix = " (strict mode)" if strict and warns and not errors else ""
        print(f"[FAIL] {path} ({kind}): {total} issue(s){suffix}", file=sys.stderr)
        return False

    print(f"[OK]   {path.name} ({kind})")
    return True


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Validate LibreHaptics librehaptics-mod.json (Schema v3), .lhfx (v1.1), and .lhfxpack manifest.json files."
    )
    ap.add_argument("--strict", action="store_true", help="Treat warnings as errors")
    ap.add_argument("files", nargs="+", help="JSON / .lhfx files to validate")
    args = ap.parse_args()

    all_ok = True
    for raw in args.files:
        p = Path(raw)
        if not p.is_file():
            print(f"[FAIL] File not found: {p}", file=sys.stderr)
            all_ok = False
            continue
        if not validate_file(p, strict=args.strict):
            all_ok = False
    return 0 if all_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
