# Example 08: `librehaptics-mod.json` Manifest Templates (`Schema v3`)

Copy the appropriate file to the root directory of your repository as **`librehaptics-mod.json`**, fill in your mod details, and validate it using `tools/lh_validate_manifest.py`:

| File | Scenario |
|---|---|
| [`apk-port.librehaptics-mod.json`](apk-port.librehaptics-mod.json) | Native APK port on Meta Quest (with `requiredGameDataPaths`, `requiresUninstallOnSignatureMismatch`, and `preservePaths`) |
| [`saf-mod.librehaptics-mod.json`](saf-mod.librehaptics-mod.json) | File-based `.jar`/`.zip` mod targeting protected `/sdcard/Android/data/...` (SAF) + complete multi-platform `standalone` / `pcvr` / `pc` targets |
| [`scotland2-so.librehaptics-mod.json`](scotland2-so.librehaptics-mod.json) | Native C++ `.so` mod for **Scotland2** (e.g. *Beat Saber* Quest) |
| [`ingame-manager.librehaptics-mod.json`](ingame-manager.librehaptics-mod.json) | `install.mode: "in_game_mod_manager"` on Quest + automatic `.zip` with Steam Desktop metadata on PCVR (modeled after *Blade & Sorcery*) |
| [`pc-proton.librehaptics-mod.json`](pc-proton.librehaptics-mod.json) | Desktop PC / Steam Proton proxy-DLL plugin (`steamAppId`, `protonSupport`, `proton.dllOverrides`, `proton.requiredLoader`, `stripTopDirectory`) |
| [`release-workflow.yml`](release-workflow.yml) | Sample `.github/workflows/release.yml` workflow (`v*` tag + `workflow_dispatch`) publishing a GitHub Release with `.sha256` checksum files |

## Validate All Templates

```bash
python3 tools/lh_validate_manifest.py examples/08-manifests/*.json
```
