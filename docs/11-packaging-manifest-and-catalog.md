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
| `id` | `string` | **Yes** | Unique ID (`[A-Za-z0-9._-]`, **recommended `<= 24` chars** due to the UDP `SetActiveGame` 24-byte limit). Naming convention: `mod-<Name>` for multi-platform mods (Standalone + PC), `standalone-<Name>` for Standalone-only mods (e.g. `standalone-JKXR`, `standalone-GT2VR`), `pc-<Name>` for PC-only mods (PCVR and/or PC Flat; legacy `pcvr-<Name>` IDs remain supported). |
| `name` | `string` | **Yes** | Display name shown in the Player library. |
| `version` | `string` | **Yes** | **SemVer 2.0** (`"1.0.0"`) or **4-segment version** (`"1.0.7.2"`, used by standalone APK ports; supported by `GameVersionComparer`). |
| `author` | `string` | Recommended | Author or team name. |
| `description` | `string` | Recommended | Short summary of haptic effects (shown on the game card). |
| `protocols` | `string[]` | Recommended | E.g. `["LH Native"]`. |
| `categories` | `string[]` | **Yes** | Target platforms: `"standalone"` (alias `"quest"`), `"pcvr"`, `"pc"`, `"pc-flat"`. |
| `releaseUrl`, `modPageUrl`, `externalUrl` | `string` | Optional | Root-level fallback HTTP(S) links to GitHub Releases, a mod page, or an external project page (target-level URLs take precedence). |
| `manifestUrl` | `string` | Optional | Remote manifest URL for federated catalog entries. |
| `targets` | `object` | **Yes (v3)** | Per-platform target sections: `standalone`, `pcvr`, `pc`. Quest reads only `targets.standalone` and safely ignores `pcvr`/`pc`. |

### 2.2. Fields Inside `targets.standalone` (and Root Fallback)

| Field | Type | Description |
|---|---|---|
| `androidPackageName` | `string` | Android package ID of the game (e.g. `"com.lvonasek.csvr"`). |
| `launchAfterInstall` | `bool` | Whether to offer/launch the game after installation. |
| `note` | `string` | *(Optional)* Short status or setup note rendered directly on the game card (supported on `standalone`, `pcvr`, and `pc`). |
| **`requiredGameDataPaths`** | `string[]` | *(Optional)* Paths to required retail game data (e.g. `["/sdcard/xash/valve", "/sdcard/xash/cstrike"]`). If the mod is installed but any listed path is missing, Player Lite displays a **yellow warning** on the game card. |
| `detection` | `object` | Rules for detecting whether the game/mod is installed and which version is present. |
| `install` | `object` | Installation mode (`mode`) and `steps[]`. |
| `uninstall` | `object` | Safe uninstall rules and protected `preservePaths`. |

### 2.3. `detection` Section

- `matchMode`: `"any"` (at least 1 rule matches) or `"all"` (every rule must match; recommended e.g. for `apk` + `file_prefix`).
- `versionSource`: `"auto"` | `"meta"` | `"apk"` | `"file_name"` (alias `"filename"`) | `"version_file"` (alias `"versionfile"`).
- Supported rule types in `rules[]`:

| `type` | Fields Used | Behavior |
|---|---|---|
| `"apk"` | `packageName` | Queries Android `PackageManager` and reads `versionName`. |
| `"directory"` *(aliases: `"dir"`, `"folder"`)* | `path`, `safRelativeSubPath`, `requiredFiles[]` | Checks directory existence and optional required files inside. |
| `"file"` | `path`, `fileName`, `safRelativeSubPath`, `versionRegex` | Checks an exact file and optionally extracts a version via capture group `(1)`. |
| `"file_prefix"` *(alias: `"fileprefix"`)* | `path`, `prefix`, `extension`, `safRelativeSubPath`, `versionRegex` | Scans files matching the prefix and picks the highest version. |
| `"version_file"` *(alias: `"versionfile"`)* | `path`, `fileName`, `safRelativeSubPath`, `jsonProperty` | Reads a plain-text version or a JSON property (`jsonProperty`). On Meta Quest, `jsonProperty` supports dot-separated nested paths (e.g. `"meta.version"`) and plain text reads the first non-empty line; on Desktop (`DesktopModStorageService`), use a top-level JSON property (e.g. `"ModVersion"`) or a single-line plain-text file (nested dot paths are not currently traversed on Desktop). |
| `"lhfxpack"` *(alias: `"pack"`)* | `fileName` | Checks for a local `.lhfxpack` inside the Player's packs directory. |

### 2.4. `install` Section: 3 Modes (`mode`) and `steps[]`

| `install.mode` | Behavior in Player UI |
|---|---|
| `"auto"` *(default / omitted)* | Standard one-click installation executing `steps[]`. |
| **`"in_game_mod_manager"`** *(aliases: `"in_game"`, `"ingame"`, `"mod_io"`)* | For games with a built-in mod manager (e.g. *Blade & Sorcery: Nomad* / mod.io, or QuestCraft / Modrinth on Horizon OS v63+). Hides download buttons and displays `badge` (e.g. `"IN-GAME MOD"`) plus `instructions`. |
| **`"manual"`** *(alias: `"external"`)* | For manual installation: displays `badge` and `instructions`. |

**Fields in `install.steps[]`:** *(legacy alias: `artifacts[]`)*
- `kind`: `"apk"` | `"mod_file"` (alias `"modfile"`) | `"mod_zip"` (alias `"modzip"`) | `"lhfxpack"`.
- `fileName`: target filename (single filename segment, no slashes or `..`). When `assetPattern` matches a GitHub Release asset, `build_catalog.py` automatically replaces `step["fileName"]` with the matched release asset filename.
- `version`: optional per-step version string (auto-populated by `build_catalog.py`).
- `assetPattern`: glob pattern resolved by `build_catalog.py` (e.g. `"librehaptics-mygame-*.jar"`).
- `downloadUrl`, `sha256`: leave empty `""` in the template (populated automatically by the catalog generator).
- `targetPath` *(legacy alias: `targetPathTemplate`)*: destination folder (for `mod_file` / `mod_zip`). **Important:** on Desktop targets (`targets.pc` / `targets.pcvr`), paths in `detection.rules[].path`, `install.steps[].targetPath`, and `uninstall` (`deleteFiles[].path`, `deletePrefixes[].path`, `deleteFolders[]`) must all be **relative** to the game root (absolute paths or `:` are rejected by `DesktopModStorageService`); on `targets.standalone`, absolute `/sdcard/...` paths are used.
- `requiresSaf`: **`true`** for protected `/sdcard/Android/data/<pkg>/...` paths on Android 13-14 where SAF is permitted. Also provide `safRelativeSubPath` (e.g. `"mods"`, without duplicating `mods/mods`). *(Note: Meta Horizon OS v63+ restricts SAF access to `/sdcard/Android/data/`; prefer `in_game_mod_manager` on Quest when available.)*
- `replacePrefix`: removes older files starting with this prefix before writing the new file (e.g. `"librehaptics-mygame-"`).
- `writeVersionMarker`: writes a lightweight `.lh_mod_<id>.version` marker file.
- `autoActivate`: for `lhfxpack` (defaults to **`true`** - activate automatically after download).
- `requiresUninstallOnSignatureMismatch`: for `apk`. When a signing key conflict occurs (e.g. against a SideQuest build), displays clear uninstall guidance reassuring the user that `preservePaths` data remains safe.
- `stripTopDirectory`: optional `bool` for `mod_zip` artifacts (`true` strips a single common root folder inside the ZIP archive during extraction; **currently implemented on Desktop only**, not on Android/Quest).

### 2.5. `uninstall` Section and User Data Protection

- `uninstallApk`: set `true` **only** for mods distributing a full `apk` (never for `.jar`/`.so`/`.zip`, so you never uninstall the base game!).
- `removeLocalPack` (default `true`), `deleteTrackedFiles` (default `true`).
- `deleteFiles[]`: array of **objects** `{ "path": "...", "fileName": "...", "safRelativeSubPath": "..." }` *(do not pass plain strings - Player strictly deserializes `GameUninstallFileRule` objects!)*.
- `deletePrefixes[]`: array of **objects** `{ "path": "...", "prefix": "...", "safRelativeSubPath": "..." }` *(`GameUninstallPrefixRule` objects)*.
- `deleteFolders[]`: array of folder path strings (`string[]`).
- **`preservePaths`:** **hard protected allow-list** (e.g. `["/sdcard/xash"]`, `saves/`, `CustomLevels/`). The Player's uninstaller rejects deleting protected paths, files inside them, symlink/reparse-point escapes, paths containing `..` (*Zip-Slip* protection), Android system roots (`/`, `/sdcard`, `/sdcard/Android/data`), and Desktop protected roots (`/bin`, `/etc`, `/home`, `/usr`, `C:/Windows`, `C:/Program Files`, user home dir, `steamapps`, `steamapps/common`, `.minecraft`, and the game root itself).

### 2.6. Desktop / PCVR Fields (`targets.pcvr`, `targets.pc`)

Naming convention for repository names and manifest `id`:
- `mod-<Name>`: multi-platform mods supporting both Standalone and PC (PCVR and/or PC Flat, e.g. `mod-BladeAndSorcery`, `mod-Minecraft`).
- `standalone-<Name>`: mods targeting Standalone (Meta Quest) only (e.g. `standalone-BeatSaber`, `standalone-CSVR`, `standalone-GT2VR`).
- `pc-<Name>`: mods targeting PC only (PCVR and/or PC Flat, e.g. `pc-HL2VR`, `pc-CS2`).

> **Important fallback rule (`targets.pc` vs `targets.pcvr`):** In `GameCatalogModels.cs`, Desktop PC Flat resolves `Targets?.Pc ?? Targets?.Pcvr`. Either omit `targets.pc` completely to share `targets.pcvr`, **or** populate full `detection`, `install`, and `uninstall` blocks inside `targets.pc` (never add a `"pc": { "note": "..." }` stub without install steps, or it will override the `pcvr` fallback!).

Desktop clients (`LibreHaptics.Player.Desktop` on Linux and Windows) consume the following optional Schema v3 fields inside `targets.pcvr` and `targets.pc` (Android/Quest clients ignore them):

| Field | Type | Description |
|---|---|---|
| `note` | `string` | Optional short status or setup note shown on the Desktop game card. |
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
| `proton` | `object` | Optional Linux Steam Proton configuration for proxy-DLL mods (see below). |

#### Linux Proton Proxy-DLL Extension (`targets.pc*.proton`)

Whenever a game engine provides a native plugin/mod directory (`addons/`, `StreamingAssets/Mods`, Fabric, GSI), **prefer it over proxy DLLs** so no Wine/Proton overrides are needed at all.

For Windows games under Proton that require a proxy DLL (`winhttp.dll` for BepInEx, `version.dll` for MelonLoader, `dwmapi.dll`/`dinput8.dll` for UE4SS/custom hooks), **LibreHaptics Player Desktop (Linux)** supports declarative Proton configuration (ignored by Quest/Android):

```json
"proton": {
  "dllOverrides": ["winhttp"],
  "requiredLoader": {
    "name": "BepInEx 5",
    "detectPath": "BepInEx/core/BepInEx.Core.dll",
    "pluginsPath": "BepInEx/plugins"
  }
}
```

Optional `requiredLoader` fields:
- `detectPath`: relative path checked during Linux/Proton detection; if missing, Desktop Player displays a yellow missing-loader warning (`MissingModLoaderWarning`) on the game card.
- `pluginsPath`: relative folder inspected on uninstall to avoid removing a shared loader override while other user mods remain installed.
- `downloadUrl`, `sha256`, `targetPath`, `stripTopDirectory`: optional declarative metadata referencing the upstream loader package (currently informational metadata; Desktop Player does not auto-download the loader itself).

On Linux, defining a `proton` block automatically implies `protonSupport: "proton"` if `protonSupport` is omitted, and `SteamLibraryLocator` resolves `compatdata/<appId>/pfx` across all detected Steam libraries (even when the Proton prefix lives in a different Steam library than the game files). Instead of editing Steam's `localconfig.vdf` (which Steam overwrites while running and which could clobber user launch options like `gamemoderun`/`mangohud`), the Desktop Player writes `"<dll>"="native,builtin"` directly into `<ProtonPrefixPath>/user.reg` under `[Software\\Wine\\DllOverrides]`:
- Validated DLL names only (`[a-z0-9._-]`, optional `.dll` suffix stripped, lowercase).
- Never overwrites existing user overrides in `user.reg`, preserves comments/encoding (UTF-8 without BOM)/line endings, creates a one-time `user.reg.lh_bak` backup, rejects symlink escapes, writes atomically, and refuses edits while the game or its `wineserver` is running.
- Applied **automatically during mod installation** when the Proton prefix already exists and the game is closed; if the prefix does not exist yet or the game is running, the card exposes **APPLY PROTON OVERRIDE** (once ready) and **COPY LAUNCH OPTION** (copyable fallback: `WINEDLLOVERRIDES="winhttp=n,b" %command%`).
- On uninstall, reverts only keys recorded in `InstalledGameMeta.AppliedProtonDllOverrides` and preserves shared overrides if other files remain inside `pluginsPath`.

**5 ready-to-copy templates + GitHub Actions workflow:** [`examples/08-manifests/`](../examples/08-manifests/README.md).

---

## 3. Validate Your Manifest Before Publishing

```bash
python3 tools/lh_validate_manifest.py librehaptics-mod.json
```

You can also preview a single manifest directly inside **LibreHaptics Player** (Quest or Desktop) before submitting a PR to the official catalog: paste a raw URL into *Settings -> Catalog URL* (the parser automatically wraps a single manifest object into a 1-item list).
> **Important caveat:** LibreHaptics Player does **not** resolve `assetPattern` via the GitHub Releases API (only `LibreHaptics-Catalog/scripts/build_catalog.py` does). If `downloadUrl` is left empty `""` as in a catalog template, card metadata and detection will work, but clicking **Install** will fail with `Missing GitHub Releases downloadUrl`. To test one-click downloads before merging your catalog PR, either temporarily populate `downloadUrl` (+ `sha256`) in a test copy or run `build_catalog.py` locally to produce a resolved catalog JSON.

---

## 4. Publish a Release (GitHub Releases + `.sha256`)

1. Build your production artifact (`.apk` / `.jar` / `.so` / `.zip` and optionally `.lhfxpack`).
2. Generate a SHA-256 checksum file alongside every artifact:
   ```bash
   sha256sum MyMod-1.0.0.zip > MyMod-1.0.0.zip.sha256
   ```
3. Create a tag (`v*`, e.g. `v1.0.0` or `v1.0.7.2`) and GitHub Release attaching both the artifacts and `.sha256` files *(see the standalone template [`examples/08-manifests/release-workflow.yml`](../examples/08-manifests/release-workflow.yml))*.

### Reusable Organization Workflows (`LibreHaptics/.github`)
For repositories inside (or modeled after) the `LibreHaptics` organization, shared CI workflows handle signing, version consistency checks, `.sha256` generation, and release notes automatically:
- **`LibreHaptics/.github/.github/workflows/reusable-android-mod-release.yml@main`:** used by all 6 standalone Meta Quest APK ports (`standalone-CSVR`, `standalone-Lambda1VR`, `standalone-Doom3Quest`, `standalone-PreyVR`, `standalone-JKXR`, `standalone-GT2VR`). Handles Android SDK/NDK setup, release keystore decoding, strict tag vs APK `versionName` vs `librehaptics-mod.json` validation, `.sha256` generation, AI release notes, and `publish_release: false` dry runs.
- **`LibreHaptics/.github/.github/workflows/ai-changelog.yml@main`** and composite action **`LibreHaptics/.github/actions/ai-changelog@main`**: used by `mod-BladeAndSorcery`, `standalone-BeatSaber`, `mod-Minecraft`, and `pc-CS2`.

---

## 5. Submit Your Mod to the Official `LibreHaptics-Catalog`

`LibreHaptics-Catalog` separates official organization repositories from third-party community mods in `sources.json`:
- **`modRepositories`:** reserved strictly for official repositories under `LibreHaptics/*` (auto-synced from their latest GitHub Release).
- **`communityRepositories`:** third-party mod repositories pinned to an exact release `tag`, a 40-character `commit` SHA (for an immutable `librehaptics-mod.json`), and a `sha256` map for every downloaded release asset.
- **`packRepositories`:** `.lhfxpack` index repositories (for example `LibreHaptics/LibreHaptics-Packs`, default index file `librehaptics-packs.json`).

### How to Submit a Community Mod

1. Publish your mod source code in a **public GitHub repository** with an **OSI-approved license** (required for `install.mode: "auto"`; closed-source or non-OSI mods may use `install.mode: "manual"` or `"in_game_mod_manager"` without auto-downloaded binaries).
2. Publish your release binaries and `.sha256` files as a **GitHub Release** under a version tag (e.g. `v1.0.0` or `v0.1.0-beta`).
3. Generate a pinned `communityRepositories` entry with the read-only catalog helper (run inside your fork of `LibreHaptics-Catalog`):
   ```bash
   python3 -B scripts/build_catalog.py --inspect-community YourHandle/mod-YourGame@v1.0.0
   ```
   *(Pass `--manifest-path path/to/file.librehaptics-mod.json` if your manifest is not at the repository root.)*
4. Add the generated entry to **`communityRepositories`** in `sources.json`:
   ```json
   {
     "repo": "YourHandle/mod-YourGame",
     "tag": "v1.0.0",
     "commit": "<40-character commit SHA>",
     "manifestPath": "librehaptics-mod.json",
     "maturity": "stable",
     "sha256": {
       "YourMod-1.0.0.zip": "<64-character hex SHA-256>"
     }
   }
   ```
   - **Beta releases (`(BETA)` suffix):** entries with `"maturity": "beta"` (or referencing a GitHub pre-release or a version containing `-beta`, `-alpha`, or `-rc`) still appear directly in the main game feeds, with ` (BETA)` appended to their display `name` while keeping `id` unchanged so upgrading to `v1.0.0` later works seamlessly in place.
5. Sign off your commit with DCO (`git commit -s`), modify **only** `sources.json` (never edit generated `catalog.json` / `*-games.json` / `.discord_sync_state.json` files manually), and open a **Pull Request**.
   - PR CI runs DCO verification, blocks manual edits to generated files, runs unit tests, and executes `python3 -B scripts/build_catalog.py --dry-run --strict` (verifying OSI license for `auto`, pinned `tag`/`commit`/`sha256`, `https://github.com/<repo>/releases/download/<tag>/...` URLs, duplicate ID prevention, `uninstall` safety, generic runtime exclusion in `executableNames`, and `proton` metadata).
6. **Updating your mod later:** automated syncs never pull moving branches or `/releases/latest` for third-party repositories. Open a small PR updating `tag`, `commit`, `maturity` (if graduating from `beta` to `stable`), and `sha256` so every new release binary is reviewed. If a previously pinned asset's SHA-256 ever changes unexpectedly, sync preserves the previous verified catalog entry and alerts maintainers immediately.
7. Once merged, the `Sync Catalog` GitHub Action updates the Discord supported-games embed (`scripts/sync_discord.py`, with a dedicated `Community Mods` section) and publishes your mod to:
   - `standalone-games.json` *(default feed in Player Lite on Meta Quest)*,
   - `pc-games.json` *(default feed in Player Desktop on Linux & Windows - includes both `pcvr` and `pc`/`pc-flat` targets)*,
   - `pcvr-games.json`,
   - `catalog.json`.

---

## 6. Legal and Safety Best Practices

1. **Never bundle original paid game files or assets** (e.g. `valve/`, `cstrike/`, `base/`, `Assembly-CSharp.dll`). Users must supply their own legitimate game files; use `requiredGameDataPaths` to remind them if files are missing.
2. **Use an OSI-approved license for auto-installed mods:** repositories using `install.mode: "auto"` in `LibreHaptics-Catalog` must be public and carry an OSI-approved license recognized by GitHub (for example `MIT`, `Apache-2.0`, `BSD-3-Clause`, `MPL-2.0`, `LGPL-3.0`, or `GPL-3.0`).
3. **Write clean-room code:** do not copy code from proprietary/source-available vendor SDKs or decompiled game sources.
4. **Never impersonate vendor or project package IDs** (such as `org.librehaptics.*`, `com.bhaptics.*`, `com.truegear.*`, or `com.owo.*`).
5. **Include a `Disclaimer` and EMS safety notice** in your mod's `README.md` (template in the [main `README.md`](../README.md#license-and-disclaimer)).

---

**Previous:** [<- 10. Testing and Debugging](10-testing-and-debugging.md) | **Back to:** [Table of Contents (`README.md`)](../README.md)
