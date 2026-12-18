# 11. Packaging, `Schema v3` Manifest, and Catalog Publishing

To let players **install, update, and uninstall your mod in one click** directly inside **LibreHaptics Player Lite** on Meta Quest and **LibreHaptics Player Desktop** (Linux & Windows), simply add a **`librehaptics-mod.json`** file to your GitHub repository and publish binaries as **GitHub Releases**.

---

## 1. How `LibreHaptics-Catalog` Works

```mermaid
flowchart LR
    MOD["Your GitHub Repo<br/>- librehaptics-mod.json (template)<br/>- GitHub Release (.apk/.jar/.so/.zip + .sha256)"]
    SRC["LibreHaptics-Catalog<br/>sources.json (Your PR)"]
    ACT["GitHub Action<br/>(every 30 min: build_catalog.py)"]
    FEED["Generated Inline Feeds (1 HTTP GET):<br/>- standalone-games.json<br/>- pcvr-games.json<br/>- pc-games.json<br/>- catalog.json"]
    APP["LibreHaptics Player<br/>(Meta Quest & Desktop - SHA-256 verified)"]

    MOD --> ACT
    SRC --> ACT
    ACT --> FEED --> APP
```

### Golden Repository Rule
- **NEVER commit binary artifacts (`.apk`, `.jar`, `.so`, `.zip`, `.lhfxpack`) into the Git tree.**
- Publish them exclusively as **GitHub Release assets** (using SemVer tags such as `v1.0.0`, `v1.1.0`).
- In your `librehaptics-mod.json` template, specify a glob **`assetPattern`** (e.g. `"MyGame-*-arm64.apk"`) and leave `downloadUrl` and `sha256` empty (`""`). The `build_catalog.py` generator automatically resolves the asset URL and verifies the SHA-256 checksum (from the GitHub API `digest` field or a companion `<asset>.sha256` file).

---

## 2. `librehaptics-mod.json` Reference (`Schema v3`)

Source of truth in code: `src/LibreHaptics.Player.Core/Models/GameCatalogModels.cs`.

### 2.1. Root Manifest Fields

| Field | Type | Required | Description |
|---|---|---|---|
| `schemaVersion` | `int` | **Yes (`3`)** | Manifest schema version. |
| `id` | `string` | **Yes** | Unique ID (`[A-Za-z0-9._-]`, **recommended `<= 24` chars** due to the UDP `SetActiveGame` 24-byte limit). Naming convention: `mod-<Name>` for multi-platform mods (Standalone + PC), `standalone-<Name>` for Standalone-only mods, `pc-<Name>` for PC-only mods (PCVR and/or PC Flat; legacy `pcvr-<Name>` repositories such as `pcvr-JKXRL` remain valid). |
| `name` | `string` | **Yes** | Display name shown in the Player library. |
| `version` | `string` | **Yes** | **SemVer 2.0** version string (e.g. `"1.0.0"`, `"1.1.0"`). |
| `author` | `string` | Recommended | Author or team name. |
| `description` | `string` | Recommended | Short summary of haptic effects (shown on the game card). |
| `protocols` | `string[]` | Recommended | E.g. `["LH Native"]`. |
| `categories` | `string[]` | **Yes** | Target platforms: `"standalone"`, `"pcvr"`, `"pc"`, `"pc-flat"`. |
| `releaseUrl`, `modPageUrl`, `externalUrl` | `string` | Optional | Root-level fallback HTTP(S) links to GitHub Releases, a mod page, or an external project page (target-level URLs take precedence). |
| `targets` | `object` | **Yes (v3)** | Per-platform target sections: `standalone`, `pcvr`, `pc`. Quest reads only `targets.standalone` and safely ignores `pcvr`/`pc`. |

### 2.2. Fields Inside `targets.standalone` (and Root Fallback)

| Field | Type | Description |
|---|---|---|
| `androidPackageName` | `string` | Android package ID of the game (e.g. `"com.lvonasek.csvr"`). |
| `launchAfterInstall` | `bool` | Whether to offer/launch the game after installation. |
| **`requiredGameDataPaths`** | `string[]` | *(Optional)* Paths to required retail game data (e.g. `["/sdcard/xash/valve", "/sdcard/xash/cstrike"]`). If the mod is installed but any listed path is missing, Player Lite displays a **yellow warning** on the game card. |
| `detection` | `object` | Rules for detecting whether the game/mod is installed and which version is present. |
| `install` | `object` | Installation mode (`mode`) and `steps[]`. |
| `uninstall` | `object` | Safe uninstall rules and protected `preservePaths`. |

### 2.3. `detection` Section

- `matchMode`: `"any"` (at least 1 rule matches) or `"all"` (every rule must match; recommended e.g. for `apk` + `file_prefix`).
- `versionSource`: `"auto"` | `"meta"` | `"apk"` | `"file_name"` | `"version_file"`.
- Supported rule types in `rules[]`:

| `type` | Fields Used | Behavior |
|---|---|---|
| `"apk"` | `packageName` | Queries Android `PackageManager` and reads `versionName`. |
| `"directory"` | `path`, `safRelativeSubPath`, `requiredFiles[]` | Checks directory existence and optional required files inside. |
| `"file"` | `path`, `fileName`, `safRelativeSubPath`, `versionRegex` | Checks an exact file and optionally extracts a version via capture group `(1)`. |
| `"file_prefix"` | `path`, `prefix`, `extension`, `safRelativeSubPath`, `versionRegex` | Scans files matching the prefix and picks the highest SemVer version. |
| `"version_file"` | `path`, `fileName`, `safRelativeSubPath`, `jsonProperty` | Reads the first line of a text file or a JSON property (e.g. `"ModVersion"`). |
| `"lhfxpack"` | `fileName` | Checks for a local `.lhfxpack` inside the Player's packs directory. |

### 2.4. `install` Section: 3 Modes (`mode`) and `steps[]`

| `install.mode` | Behavior in Player UI |
|---|---|
| `"auto"` *(default / omitted)* | Standard one-click installation executing `steps[]`. |
| **`"in_game_mod_manager"`** | For games with a built-in mod manager (e.g. *Blade & Sorcery: Nomad* / mod.io). Hides download buttons and displays `badge` (e.g. `"IN-GAME MOD"`) plus `instructions`. |
| **`"manual"`** | For manual installation: displays `badge` and `instructions`. |

**Fields in `install.steps[]`:**
- `kind`: `"apk"` | `"mod_file"` | `"mod_zip"` | `"lhfxpack"`.
- `fileName`: target filename.
- `assetPattern`: glob pattern resolved by `build_catalog.py` (e.g. `"librehaptics-mygame-*.jar"`).
- `downloadUrl`, `sha256`: leave empty `""` in the template (populated automatically by the catalog generator).
- `targetPath`: destination folder (for `mod_file` / `mod_zip`).
- `requiresSaf`: **`true`** for protected `/sdcard/Android/data/<pkg>/...` paths on Android 13-14. Also provide `safRelativeSubPath` (e.g. `"mods"`, without duplicating `mods/mods`).
- `replacePrefix`: removes older files starting with this prefix before writing the new file (e.g. `"librehaptics-mygame-"`).
- `writeVersionMarker`: writes a lightweight `.lh_mod_<id>.version` marker file.
- `autoActivate`: for `lhfxpack` (`true` = activate automatically after download).
- `requiresUninstallOnSignatureMismatch`: for `apk`. When a signing key conflict occurs (e.g. against a SideQuest build), displays clear uninstall guidance reassuring the user that `preservePaths` data remains safe.
- `stripTopDirectory`: optional `bool` for `mod_zip` artifacts (`true` strips a single common root folder inside the ZIP archive during extraction).

### 2.5. `uninstall` Section and User Data Protection

- `uninstallApk`: set `true` **only** for mods distributing a full `apk` (never for `.jar`/`.so`/`.zip`, so you never uninstall the base game!).
- `removeLocalPack`, `deleteTrackedFiles`, `deleteFiles[]`, `deletePrefixes[]`, `deleteFolders[]`.
- **`preservePaths`:** **hard protected allow-list** (e.g. `["/sdcard/xash"]`, `saves/`, `CustomLevels/`). The Player's uninstaller rejects deleting protected paths, files inside them, system directories (`/`, `/sdcard`, `/sdcard/Android/data`), and any path containing `..` (*Zip-Slip* protection).

### 2.6. Desktop / PCVR Fields (`targets.pcvr`, `targets.pc`)

Naming convention for repository names and manifest `id`:
- `mod-<Name>`: multi-platform mods supporting both Standalone and PC (PCVR and/or PC Flat, e.g. `mod-BladeAndSorcery`, `mod-Minecraft`).
- `standalone-<Name>`: mods targeting Standalone (Meta Quest) only (e.g. `standalone-BeatSaber`, `standalone-CSVR`).
- `pc-<Name>`: mods targeting PC only (PCVR and/or PC Flat, e.g. `pc-BeatSaber`, `pc-HL2VR`, `pc-CS2`).

Desktop clients (`LibreHaptics.Player.Desktop` on Linux and Windows) consume the following optional Schema v3 fields inside `targets.pcvr` and `targets.pc` (Android/Quest clients ignore them):

| Field | Type | Description |
|---|---|---|
| `steamAppId` | `int` | Steam App ID (e.g. `629730` for Blade & Sorcery, `730` for CS2) used for Steam library auto-discovery, Proton prefix discovery, and launching. |
| `steamFolderName` | `string` | Expected folder name inside `steamapps/common/` (fallback when ACF metadata is unavailable). |
| `executableNames` *(alias: `executables`)* | `string[]` | Game process names used for automatic profile switching (e.g. `["BladeAndSorcery.exe"]`, `["cs2", "cs2.exe"]`). **Never include generic runtime processes** (`java`, `java.exe`, `javaw`, `javaw.exe`, `wine`, `wine64`, `python`, `bash`, `sh`, `dotnet`, etc.); omit or leave empty for JVM or script-hosted games. |
| `modLoader` *(alias: `loader`)* | `string` | Mod loader identifier (e.g. `"fabric"`, `"quilt"`, `"forge"`, `"neoforge"`, `"bepinex"`, `"melonloader"`). |
| `installPathHints` | `string[]` | Relative path hints for locating the game installation (e.g. `["steamapps/common/Blade & Sorcery"]`). Must not contain `..`. |
| `protonSupport` | `string` | Linux runtime compatibility hint: `"native"`, `"proton"`, `"none"`, `"supported"`, `"required"`, or `"unknown"`. |
| `releaseUrl` | `string` | Target-specific GitHub Releases URL (e.g. `"https://github.com/LibreHaptics/mod-Minecraft/releases"`). |
| `modPageUrl` | `string` | Optional mod page URL (e.g. Modrinth, Nexus, Thunderstore). |
| `externalUrl` | `string` | Optional external homepage or documentation URL. |
| `targetScope` | `string` | Explicit scope tag for the target entry: `"standalone"`, `"pcvr"`, `"pc"`, or `"pc-flat"`. |
| `proton` *(planned / upcoming)* | `object` | Planned Linux Proton configuration for proxy-DLL mods (see below). |

#### Planned Linux Proton Proxy-DLL Extension (`targets.pc*.proton`)

> **Status: Planned (upcoming Linux Desktop update).** Do not add the `proton` block to live manifests until `GameCatalogModels.cs`, `tools/lh_validate_manifest.py`, and Desktop Player prefix management are released.

Whenever a game engine provides a native plugin/mod directory (`addons/`, `StreamingAssets/Mods`, Fabric, GSI), **prefer it over proxy DLLs** so no Wine/Proton overrides are needed at all.

For Windows games under Proton that require a proxy DLL (`winhttp.dll` for BepInEx, `version.dll` for MelonLoader, `dwmapi.dll`/`dinput8.dll` for UE4SS/custom hooks), the upcoming Desktop Player update will support declarative Proton configuration:

```json
"proton": {
  "dllOverrides": ["winhttp"],
  "requiredLoader": {
    "name": "BepInEx 5",
    "detectPath": "BepInEx/core/BepInEx.Core.dll"
  }
}
```

On Linux, instead of editing Steam's `localconfig.vdf` (which Steam overwrites while running and which could clobber user launch options like `gamemoderun`/`mangohud`), the Desktop Player will write `"<dll>"="native,builtin"` directly into `<ProtonPrefixPath>/user.reg` under `[Software\\Wine\\DllOverrides]` (atomically with a backup, only when the game is not running, and never removing a shared loader if other user mods exist). If the prefix has not been created yet, the UI will offer a one-click copyable fallback: `WINEDLLOVERRIDES="winhttp=n,b" %command%`.

**4 ready-to-copy templates + GitHub Actions workflow:** [`examples/08-manifests/`](../examples/08-manifests/README.md).

---

## 3. Validate Your Manifest Before Publishing

```bash
python3 tools/lh_validate_manifest.py librehaptics-mod.json
```

You can also test **your single `librehaptics-mod.json` directly inside Player Lite before submitting a PR to the official catalog**: paste the raw URL `https://raw.githubusercontent.com/<user>/<repo>/<branch>/librehaptics-mod.json` as the catalog URL in *Settings*, and the parser automatically wraps it as a 1-item list.

---

## 4. Publish a Release (GitHub Releases + `.sha256`)

1. Build your production artifact (`.apk` / `.jar` / `.so` / `.zip` and optionally `.lhfxpack`).
2. Generate a SHA-256 checksum file alongside every artifact:
   ```bash
   sha256sum MyMod-1.0.0.zip > MyMod-1.0.0.zip.sha256
   ```
3. Create a tag and GitHub Release `v1.0.0`, attaching both the artifacts and `.sha256` files *(see the ready workflow [`examples/08-manifests/release-workflow.yml`](../examples/08-manifests/release-workflow.yml))*.

---

## 5. Submit Your Mod to the Official `LibreHaptics-Catalog`

1. Fork [`LibreHaptics/LibreHaptics-Catalog`](https://github.com/LibreHaptics/LibreHaptics-Catalog).
2. Add your entry to the `modRepositories` array in `sources.json`:
   ```json
   {
     "repo": "YourHandle/mod-YourGame",
     "branch": "main",
     "manifestPath": "librehaptics-mod.json"
   }
   ```
3. Open a **Pull Request**. Once merged, the `Sync Catalog` GitHub Action runs automatically every 30 minutes and publishes your mod to:
   - `standalone-games.json` *(default feed in Player Lite on Meta Quest)*,
   - `pcvr-games.json`,
   - `pc-games.json`,
   - `catalog.json`.

---

## 6. Legal and Safety Best Practices

1. **Never bundle original paid game files or assets** (e.g. `valve/`, `cstrike/`, `base/`, `Assembly-CSharp.dll`). Users must supply their own legitimate game files; use `requiredGameDataPaths` to remind them if files are missing.
2. **Write clean-room code:** do not copy code from proprietary/source-available vendor SDKs or decompiled game sources.
3. **Never impersonate vendor package IDs** (such as `com.bhaptics.player`).
4. **Include a `Disclaimer` and EMS safety notice** in your mod's `README.md` (template in the [main `README.md`](../README.md#license-and-disclaimer)).

---

**Previous:** [<- 10. Testing and Debugging](10-testing-and-debugging.md) | **Back to:** [Table of Contents (`README.md`)](../README.md)
