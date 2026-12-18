# Przykład 02 — Realistyczny rdzeń FPS w C++17

Wzorowany na produkcyjnym modzie `standalone-CSVR` (Counter-Strike 1.6 VR). Pokazuje:
- rozdzielenie czystego rdzenia haptycznego (zero nagłówków silnika gry!) od hooków gry,
- projekcję z układu **prawoskrętnego `Z-up`** (GoldSrc / Quake / Source / idTech4) na **czysty cylinder TCS** (bez spłaszczania `Z` i bez duplikowania boków!),
- progresję `spread_radius` klas broni pod kamizelki ERM (`Glock < MP5 < AK47 < AWP`) oraz `torso_decay >= 92 ms`,
- wielopakietowe batche ze wspólnym `effect_hash`: 2H odrzut broni (3 pakiety), `DamageHeadshot` (2 pakiety: głowa + górna klatka), `Flashbang` (3 pakiety: skronie + fala na klatkę),
- **niezależne debouncery** (zakup / pancerz / broń / amunicja nie tłumią siebie nawzajem!),
- poprawną kolejność śmiertelnego ciosu (`DamageBullet` → `PlayerDeath`) i *post-mortem suppression* aż do `RoundStart`.

## Kompilacja i uruchomienie

```bash
g++ -std=c++17 -Wall -Wextra -Werror -Isdk/c examples/02-fps-shooter-cpp/fps_haptics_example.cpp -lm -o /tmp/lh_fps_cpp
/tmp/lh_fps_cpp --self-test
/tmp/lh_fps_cpp --demo
/tmp/lh_fps_cpp --parity-hex
```
