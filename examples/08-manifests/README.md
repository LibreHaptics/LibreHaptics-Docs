# Przykład 08 — Szablony manifestów `librehaptics-mod.json` (`Schema v3`)

Skopiuj odpowiedni plik do katalogu głównego swojego repozytorium jako **`librehaptics-mod.json`**, uzupełnij własne dane i zweryfikuj narzędziem `tools/lh_validate_manifest.py`:

| Plik | Scenariusz |
|---|---|
| [`apk-port.librehaptics-mod.json`](apk-port.librehaptics-mod.json) | Natywny port APK na Quest (z `requiredGameDataPaths`, `requiresUninstallOnSignatureMismatch` i `preservePaths`) |
| [`saf-mod.librehaptics-mod.json`](saf-mod.librehaptics-mod.json) | Mod plikowy `.jar`/`.zip` do chronionego `/sdcard/Android/data/...` (SAF) + multiplatform `standalone` / `pcvr` / `pc` |
| [`scotland2-so.librehaptics-mod.json`](scotland2-so.librehaptics-mod.json) | Mod natywny C++ `.so` dla **Scotland2** (np. *Beat Saber* Quest) |
| [`ingame-manager.librehaptics-mod.json`](ingame-manager.librehaptics-mod.json) | Tryb `install.mode: "in_game_mod_manager"` na Quest + automatyczny `.zip` na PCVR (wzór *Blade & Sorcery*) |
| [`release-workflow.yml`](release-workflow.yml) | Przykładowy workflow `.github/workflows/release.yml` publikujący wydanie GitHub wraz z plikami `.sha256` |

## Walidacja wszystkich szablonów

```bash
python3 tools/lh_validate_manifest.py examples/08-manifests/*.json
```
